/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* tty_core.c - terminals of the POSIX layer: the termios API, the console as
 * a terminal (mode mapping, canonical and raw input with VMIN/VTIME, echo,
 * SIGWINCH, poll), the terminal ioctls, isatty/ttyname/getpass.
 *
 * The console. A process has one console, so one termios state describes it
 * whatever fd it is reached through (stdin, stdout, /dev/tty). The state
 * starts out as a Linux terminal's default and follows the console mode:
 * ICANON, ECHO and ISIG are read back from the real mode, so a change made
 * behind our back is seen by the next tcgetattr. tcsetattr maps
 *   ISIG   -> ENABLE_PROCESSED_INPUT (Ctrl-C reaches the process as the
 *             console control event, which the signal layer turns into SIGINT)
 *   ICANON -> ENABLE_LINE_INPUT; with ECHO also ENABLE_ECHO_INPUT
 *   !ICANON-> ENABLE_VIRTUAL_TERMINAL_INPUT (keys arrive as the escape
 *             sequences of a Linux terminal) and no line editing; ECHO is
 *             then done here, character by character.
 *   OPOST+ONLCR off -> DISABLE_NEWLINE_AUTO_RETURN on the output.
 * The output always has ENABLE_VIRTUAL_TERMINAL_PROCESSING. The modes found
 * at startup are put back by __px_tty_restore at exit.
 *
 * Reading. Canonical mode reads lines with ReadConsoleW (Windows' own line
 * editor); before it the read waits for a key together with the signal event,
 * so a signal interrupts a read that is still waiting for the first key (once
 * ReadConsoleW has the line it cannot be interrupted). Raw mode reads the
 * input records itself (ReadConsoleInputW) and implements VMIN/VTIME and
 * O_NONBLOCK; window-size records post SIGWINCH.
 *
 * Gaps (also in docs/POSIX.md): the control characters other than VINTR,
 * VQUIT and VSUSP are not interpreted (the console's editor decides in
 * canonical mode); VEOF is Ctrl-Z there; ICRNL cannot be turned off in
 * canonical mode; XON/XOFF flow control, parity and baud rates are recorded
 * only. */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include "tty_internal.h"

#define ENABLE_WINDOW_INPUT_PX 0x0008
#define ENABLE_QUICK_EDIT_PX 0x0040
#define ENABLE_INSERT_PX 0x0020
#define ENABLE_EXTENDED_FLAGS_PX 0x0080
#define ENABLE_VT_INPUT_PX 0x0200
#define DISABLE_NEWLINE_AUTO_RETURN_PX 0x0008
#define LEFT_ALT_PX 0x0002
#define RIGHT_ALT_PX 0x0001
#define LEFT_CTRL_PX 0x0008
#define RIGHT_CTRL_PX 0x0004
#define ENABLE_PROCESSED_OUTPUT_PX 0x0001
#define ENABLE_WRAP_AT_EOL_OUTPUT_PX 0x0002
#define POLLIN_PX 0x001
#define POLLOUT_PX 0x004

extern const px_fdops __px_console_ops;

#define CIN_Q 1024

struct cin {
  int qn, qpos;
  unsigned short hi;           /* a pending high surrogate */
  unsigned char q[CIN_Q];
};

/* ---- the console's state ---- */

static struct {
  SRWLOCK lock;
  int inited;
  struct termios t;
  DWORD orig_in, orig_out;
  int have_in, have_out;       /* orig_* valid */
  int vt_in_failed;            /* ENABLE_VIRTUAL_TERMINAL_INPUT is not supported */
  int exit_registered;
  pid_t pgrp;
  int last_cols, last_rows;    /* for SIGWINCH change detection */
  HANDLE hin, hout;            /* CONIN$ / CONOUT$ opened by us */
} con;

void __px_tty_default_termios(struct termios *t) {
  memset(t, 0, sizeof *t);
  t->c_iflag = ICRNL | IXON | IMAXBEL | IUTF8;
  t->c_oflag = OPOST | ONLCR;
  t->c_cflag = B38400 | CS8 | CREAD;
  t->c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN;
  t->c_cc[VINTR] = 3;
  t->c_cc[VQUIT] = 28;
  t->c_cc[VERASE] = 127;
  t->c_cc[VKILL] = 21;
  t->c_cc[VEOF] = 4;
  t->c_cc[VTIME] = 0;
  t->c_cc[VMIN] = 1;
  t->c_cc[VSWTC] = 0;
  t->c_cc[VSTART] = 17;
  t->c_cc[VSTOP] = 19;
  t->c_cc[VSUSP] = 26;
  t->c_cc[VEOL] = 0;
  t->c_cc[VREPRINT] = 18;
  t->c_cc[VDISCARD] = 15;
  t->c_cc[VWERASE] = 23;
  t->c_cc[VLNEXT] = 22;
  t->c_cc[VEOL2] = 0;
  t->c_ispeed = t->c_ospeed = 38400;
}

static HANDLE con_handle(int out) {
  HANDLE *slot = out ? &con.hout : &con.hin;
  HANDLE h = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
  if (h)
    return h == INVALID_HANDLE_VALUE ? NULL : h;
  h = CreateFileW(out ? u"CONOUT$" : u"CONIN$", GENERIC_READ | GENERIC_WRITE,
                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
  HANDLE none = NULL;
  if (!__atomic_compare_exchange_n(slot, &none, h, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
    if (h != INVALID_HANDLE_VALUE)
      CloseHandle(h);
    h = none;
  }
  return h == INVALID_HANDLE_VALUE ? NULL : h;
}

static HANDLE in_handle(px_file *f) {
  if (f && f->kind == PX_FD_CONSOLE && !f->console_out)
    return f->h;
  return con_handle(0);
}

static HANDLE out_handle(px_file *f) {
  if (f && f->kind == PX_FD_CONSOLE && f->console_out)
    return f->h;
  return con_handle(1);
}

static void register_exit(void) {
  if (!__atomic_exchange_n(&con.exit_registered, 1, __ATOMIC_ACQ_REL))
    atexit(__px_tty_restore);
}

void __px_tty_restore(void) {
  if (!con.exit_registered)
    return;
  HANDLE hi = con.hin ? con.hin : NULL, ho = con.hout ? con.hout : NULL;
  if (hi == INVALID_HANDLE_VALUE)
    hi = NULL;
  if (ho == INVALID_HANDLE_VALUE)
    ho = NULL;
  if (!hi)
    hi = GetStdHandle(STD_INPUT_HANDLE);
  if (!ho)
    ho = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD m;
  if (con.have_in && hi && hi != INVALID_HANDLE_VALUE && GetConsoleMode(hi, &m))
    SetConsoleMode(hi, con.orig_in);
  if (con.have_out && ho && ho != INVALID_HANDLE_VALUE && GetConsoleMode(ho, &m))
    SetConsoleMode(ho, con.orig_out);
}

/* the original modes, remembered the first time a handle is looked at */
static void remember_in(HANDLE h) {
  DWORD m;
  if (!con.have_in && h && GetConsoleMode(h, &m)) {
    con.orig_in = m;
    con.have_in = 1;
  }
}

static void remember_out(HANDLE h) {
  DWORD m;
  if (!con.have_out && h && GetConsoleMode(h, &m)) {
    con.orig_out = m;
    con.have_out = 1;
  }
}

/* con.lock held */
static void con_init_locked(px_file *f) {
  if (con.inited)
    return;
  con.inited = 1;
  __px_tty_default_termios(&con.t);
  HANDLE hi = in_handle(f);
  DWORD m;
  remember_in(hi);
  if (hi && GetConsoleMode(hi, &m)) {
    con.t.c_lflag &= ~(ISIG | ICANON | ECHO);
    if (m & ENABLE_PROCESSED_INPUT)
      con.t.c_lflag |= ISIG;
    if (m & ENABLE_LINE_INPUT)
      con.t.c_lflag |= ICANON;
    if ((m & ENABLE_LINE_INPUT) && (m & ENABLE_ECHO_INPUT))
      con.t.c_lflag |= ECHO;
  }
  remember_out(out_handle(f));
}

/* Brings the console modes in line with con.t (con.lock held). */
static void con_apply_locked(void) {
  HANDLE hi = con_handle(0), ho = con_handle(1);
  const struct termios *t = &con.t;
  if (hi) {
    remember_in(hi);
    DWORD keep = con.have_in ? con.orig_in : 0;
    DWORD mode = ENABLE_WINDOW_INPUT_PX | ENABLE_EXTENDED_FLAGS_PX | (keep & ENABLE_INSERT_PX);
    if (t->c_lflag & ISIG)
      mode |= ENABLE_PROCESSED_INPUT;
    if (t->c_lflag & ICANON) {
      mode |= ENABLE_LINE_INPUT | (keep & ENABLE_QUICK_EDIT_PX);
      if (t->c_lflag & ECHO)
        mode |= ENABLE_ECHO_INPUT;
      SetConsoleMode(hi, mode);
    } else {
      if (!con.vt_in_failed && !SetConsoleMode(hi, mode | ENABLE_VT_INPUT_PX))
        con.vt_in_failed = 1;
      if (con.vt_in_failed)
        SetConsoleMode(hi, mode);
    }
  }
  if (ho) {
    remember_out(ho);
    DWORD mode = (con.have_out ? con.orig_out : ENABLE_PROCESSED_OUTPUT_PX | ENABLE_WRAP_AT_EOL_OUTPUT_PX) |
                 ENABLE_VIRTUAL_TERMINAL_PROCESSING;
    if ((t->c_oflag & OPOST) && (t->c_oflag & ONLCR))
      mode &= ~DISABLE_NEWLINE_AUTO_RETURN_PX;
    else
      mode |= DISABLE_NEWLINE_AUTO_RETURN_PX;
    if (!SetConsoleMode(ho, mode))
      SetConsoleMode(ho, mode & ~DISABLE_NEWLINE_AUTO_RETURN_PX);
  }
  register_exit();
}

/* ISIG/ICANON/ECHO as the console has them now (con.lock held) */
static void con_refresh_locked(px_file *f) {
  HANDLE hi = in_handle(f);
  DWORD m;
  if (!hi || !GetConsoleMode(hi, &m))
    return;
  tcflag_t l = con.t.c_lflag & ~(ISIG | ICANON | ECHO);
  /* a console left in raw mode by someone else (no line input) reads as
   * non-canonical; its ECHO bit is kept as the program set it */
  if (m & ENABLE_PROCESSED_INPUT)
    l |= ISIG;
  if (m & ENABLE_LINE_INPUT) {
    l |= ICANON;
    if (m & ENABLE_ECHO_INPUT)
      l |= ECHO;
  } else {
    l |= con.t.c_lflag & ECHO;
  }
  con.t.c_lflag = l;
}

void __px_tty_console_new(px_file *f) {
  if (f->kind != PX_FD_CONSOLE)
    return;
  if (!f->console_out) {
    f->ops = &__px_console_ops;
    return;
  }
  /* the output: VT processing on, the original mode remembered */
  AcquireSRWLockExclusive(&con.lock);
  DWORD m;
  if (GetConsoleMode(f->h, &m)) {
    remember_out(f->h);
    if (!(m & ENABLE_VIRTUAL_TERMINAL_PROCESSING))
      SetConsoleMode(f->h, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    register_exit();
  }
  ReleaseSRWLockExclusive(&con.lock);
}

/* ---- queries ---- */

int __px_tty_kind(px_file *f) {
  if (f->kind == PX_FD_CONSOLE)
    return 1;
  if (f->kind == PX_FD_OTHER) {
    if (f->ops == &__px_pty_slave_ops)
      return 3;
    if (__px_pty_state(f))
      return 2;
  }
  return 0;
}

int __px_tty_name(px_file *f, char *buf, size_t len) {
  int k = __px_tty_kind(f);
  if (k == 1) {
    if (len < 9)
      return ERANGE;
    memcpy(buf, "/dev/tty", 9);
    return 0;
  }
  if (k == 2 || k == 3)
    return __px_pty_name(f, buf, len);
  return ENOTTY;
}

/* The termios state of f (a console or a pty), or NULL (errno = ENOTTY). For
 * the console con.lock is taken by the caller (con_state). */
static struct termios *state_of(px_file *f, int *is_console) {
  *is_console = 0;
  if (f->kind == PX_FD_CONSOLE) {
    *is_console = 1;
    return &con.t;
  }
  px_tty_state *s = __px_pty_state(f);
  if (s)
    return &s->t;
  errno = ENOTTY;
  return NULL;
}

int tcgetattr(int fd, struct termios *t) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int isc;
  struct termios *s = state_of(f, &isc);
  int r = -1;
  if (s) {
    if (isc) {
      AcquireSRWLockExclusive(&con.lock);
      con_init_locked(f);
      con_refresh_locked(f);
      *t = *s;
      ReleaseSRWLockExclusive(&con.lock);
    } else {
      *t = *s;
    }
    r = 0;
  }
  __px_fdesc_unref(f);
  return r;
}

static void flush_input(px_file *f) {
  if (f->kind == PX_FD_CONSOLE) {
    HANDLE hi = in_handle(f);
    if (hi)
      FlushConsoleInputBuffer(hi);
    if (!f->console_out) {
      AcquireSRWLockExclusive(&f->lock);
      f->inpos = f->inlen = 0;
      if (f->priv) {
        struct cin *c = f->priv;
        c->qn = c->qpos = 0;
        c->hi = 0;
      }
      ReleaseSRWLockExclusive(&f->lock);
    }
  }
}

static int set_state(px_file *f, struct termios *s, int isc, const struct termios *t, int act) {
  if (act < TCSANOW || act > TCSAFLUSH) {
    errno = EINVAL;
    return -1;
  }
  if (isc) {
    AcquireSRWLockExclusive(&con.lock);
    con_init_locked(f);
    *s = *t;
    con_apply_locked();
    ReleaseSRWLockExclusive(&con.lock);
    if (act == TCSAFLUSH)
      flush_input(f);
  } else {
    *s = *t;
  }
  return 0;
}

int tcsetattr(int fd, int act, const struct termios *t) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int isc;
  struct termios *s = state_of(f, &isc);
  int r = s ? set_state(f, s, isc, t, act) : -1;
  __px_fdesc_unref(f);
  return r;
}

/* ---- speeds and cfmakeraw ---- */

#define PX_IBAUD0 020000000000u

speed_t cfgetospeed(const struct termios *t) {
  return t->c_cflag & (CBAUD | CBAUDEX);
}

speed_t cfgetispeed(const struct termios *t) {
  return (t->c_iflag & PX_IBAUD0) ? 0 : t->c_cflag & (CBAUD | CBAUDEX);
}

static int speed_ok(speed_t s) {
  return !(s & ~CBAUD) || (s >= B57600 && s <= __MAX_BAUD);
}

int cfsetospeed(struct termios *t, speed_t s) {
  if (!speed_ok(s)) {
    errno = EINVAL;
    return -1;
  }
  t->c_ospeed = s;
  t->c_cflag = (t->c_cflag & ~(CBAUD | CBAUDEX)) | s;
  return 0;
}

int cfsetispeed(struct termios *t, speed_t s) {
  if (!speed_ok(s)) {
    errno = EINVAL;
    return -1;
  }
  t->c_ispeed = s;
  if (s == 0) {
    t->c_iflag |= PX_IBAUD0;
  } else {
    t->c_iflag &= ~PX_IBAUD0;
    t->c_cflag = (t->c_cflag & ~(CBAUD | CBAUDEX)) | s;
  }
  return 0;
}

int cfsetspeed(struct termios *t, speed_t s) {
  if (cfsetispeed(t, s) < 0)
    return -1;
  return cfsetospeed(t, s);
}

void cfmakeraw(struct termios *t) {
  t->c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
  t->c_oflag &= ~OPOST;
  t->c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
  t->c_cflag &= ~(CSIZE | PARENB);
  t->c_cflag |= CS8;
  t->c_cc[VMIN] = 1;
  t->c_cc[VTIME] = 0;
}

/* ---- tcdrain, tcflush, tcflow, tcsendbreak, process groups ---- */

static px_file *tty_get(int fd) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return NULL;
  if (!__px_tty_kind(f)) {
    __px_fdesc_unref(f);
    errno = ENOTTY;
    return NULL;
  }
  return f;
}

int tcdrain(int fd) {
  px_file *f = tty_get(fd);
  if (!f)
    return -1;
  __px_fdesc_unref(f);
  return 0;
}

int tcflush(int fd, int q) {
  px_file *f = tty_get(fd);
  if (!f)
    return -1;
  int r = 0;
  if (q != TCIFLUSH && q != TCOFLUSH && q != TCIOFLUSH) {
    errno = EINVAL;
    r = -1;
  } else if (q != TCOFLUSH) {
    flush_input(f);
  }
  __px_fdesc_unref(f);
  return r;
}

int tcflow(int fd, int action) {
  px_file *f = tty_get(fd);
  if (!f)
    return -1;
  __px_fdesc_unref(f);
  if (action < TCOOFF || action > TCION) {
    errno = EINVAL;
    return -1;
  }
  return 0;
}

int tcsendbreak(int fd, int duration) {
  (void)duration;
  px_file *f = tty_get(fd);
  if (!f)
    return -1;
  __px_fdesc_unref(f);
  return 0;
}

static pid_t *pgrp_of(px_file *f) {
  if (f->kind == PX_FD_CONSOLE)
    return &con.pgrp;
  px_tty_state *s = __px_pty_state(f);
  return s ? &s->pgrp : NULL;
}

pid_t tcgetpgrp(int fd) {
  px_file *f = tty_get(fd);
  if (!f)
    return -1;
  pid_t *p = pgrp_of(f);
  pid_t r = p && *p ? *p : getpgrp();
  __px_fdesc_unref(f);
  return r;
}

int tcsetpgrp(int fd, pid_t pgrp) {
  px_file *f = tty_get(fd);
  if (!f)
    return -1;
  pid_t *p = pgrp_of(f);
  int r = 0;
  if (pgrp <= 0) {
    errno = EINVAL;
    r = -1;
  } else if (p) {
    *p = pgrp;
  }
  __px_fdesc_unref(f);
  return r;
}

pid_t tcgetsid(int fd) {
  px_file *f = tty_get(fd);
  if (!f)
    return -1;
  __px_fdesc_unref(f);
  return getsid(0);
}

/* ---- window size ---- */

static int console_size(px_file *f, int *cols, int *rows) {
  HANDLE ho = out_handle(f);
  CONSOLE_SCREEN_BUFFER_INFO ci;
  if (!ho || !GetConsoleScreenBufferInfo(ho, &ci))
    return -1;
  *cols = ci.srWindow.Right - ci.srWindow.Left + 1;
  *rows = ci.srWindow.Bottom - ci.srWindow.Top + 1;
  return 0;
}

/* a window-buffer-size record: SIGWINCH when the visible size changed */
static void window_event(px_file *f) {
  int c, r;
  if (console_size(f, &c, &r) < 0)
    return;
  int changed;
  AcquireSRWLockExclusive(&con.lock);
  changed = c != con.last_cols || r != con.last_rows;
  con.last_cols = c;
  con.last_rows = r;
  ReleaseSRWLockExclusive(&con.lock);
  if (changed)
    __px_sig_post((int)GetCurrentProcessId(), SIGWINCH);
}

/* ---- console input ---- */


static struct cin *cin_of(px_file *f) {
  if (!f->priv)
    f->priv = calloc(1, sizeof(struct cin));
  return f->priv;
}

static int enc_utf8(unsigned cp, unsigned char *o) {
  if (cp < 0x80) {
    o[0] = (unsigned char)cp;
    return 1;
  }
  if (cp < 0x800) {
    o[0] = 0xC0 | (cp >> 6);
    o[1] = 0x80 | (cp & 63);
    return 2;
  }
  if (cp < 0x10000) {
    o[0] = 0xE0 | (cp >> 12);
    o[1] = 0x80 | ((cp >> 6) & 63);
    o[2] = 0x80 | (cp & 63);
    return 3;
  }
  o[0] = 0xF0 | (cp >> 18);
  o[1] = 0x80 | ((cp >> 12) & 63);
  o[2] = 0x80 | ((cp >> 6) & 63);
  o[3] = 0x80 | (cp & 63);
  return 4;
}

/* The bytes a key record stands for when the console did not make VT
 * sequences of it (no ENABLE_VIRTUAL_TERMINAL_INPUT): arrows, Home/End,
 * Insert/Delete, Page keys and F1..F12 as a Linux terminal sends them. */
static int key_sequence(unsigned vk, unsigned ctl, unsigned char *o) {
  const char *s = NULL;
  switch (vk) {
  case 0x25: s = "\x1b[D"; break;     /* left */
  case 0x26: s = "\x1b[A"; break;     /* up */
  case 0x27: s = "\x1b[C"; break;     /* right */
  case 0x28: s = "\x1b[B"; break;     /* down */
  case 0x24: s = "\x1b[H"; break;     /* home */
  case 0x23: s = "\x1b[F"; break;     /* end */
  case 0x2D: s = "\x1b[2~"; break;    /* insert */
  case 0x2E: s = "\x1b[3~"; break;    /* delete */
  case 0x21: s = "\x1b[5~"; break;    /* page up */
  case 0x22: s = "\x1b[6~"; break;    /* page down */
  case 0x70: s = "\x1bOP"; break;     /* F1 */
  case 0x71: s = "\x1bOQ"; break;
  case 0x72: s = "\x1bOR"; break;
  case 0x73: s = "\x1bOS"; break;
  case 0x74: s = "\x1b[15~"; break;   /* F5 */
  case 0x75: s = "\x1b[17~"; break;
  case 0x76: s = "\x1b[18~"; break;
  case 0x77: s = "\x1b[19~"; break;
  case 0x78: s = "\x1b[20~"; break;
  case 0x79: s = "\x1b[21~"; break;
  case 0x7A: s = "\x1b[23~"; break;
  case 0x7B: s = "\x1b[24~"; break;   /* F12 */
  }
  (void)ctl;
  if (!s)
    return 0;
  size_t n = strlen(s);
  memcpy(o, s, n);
  return (int)n;
}

/* Echo of one input character in raw mode (the console cannot: ECHO_INPUT
 * needs line input). */
static void echo_char(px_file *f, const struct termios *t, unsigned cp) {
  HANDLE ho = out_handle(f);
  if (!ho)
    return;
  px_wchar w[8];
  int n = 0;
  if (cp == '\n') {
    if (!(t->c_lflag & (ECHO | ECHONL)))
      return;
    w[n++] = '\r';
    w[n++] = '\n';
  } else if (!(t->c_lflag & ECHO)) {
    return;
  } else if ((cp < 0x20 || cp == 0x7f) && cp != '\t') {
    if (!(t->c_lflag & ECHOCTL))
      return;
    w[n++] = '^';
    w[n++] = cp == 0x7f ? '?' : (px_wchar)(cp + '@');
  } else if (cp >= 0x10000) {
    cp -= 0x10000;
    w[n++] = (px_wchar)(0xD800 + (cp >> 10));
    w[n++] = (px_wchar)(0xDC00 + (cp & 0x3ff));
  } else {
    w[n++] = (px_wchar)cp;
  }
  DWORD done;
  WriteConsoleW(ho, w, n, &done, NULL);
}

/* One input character (code point) into the queue, after the c_iflag
 * translations and the signal characters. */
static void cin_char(px_file *f, struct cin *c, const struct termios *t, unsigned cp) {
  if ((t->c_lflag & ISIG) && cp < 0x80 && cp) {
    int sig = 0;
    if (cp == t->c_cc[VINTR])
      sig = SIGINT;
    else if (cp == t->c_cc[VQUIT])
      sig = SIGQUIT;
    else if (cp == t->c_cc[VSUSP])
      sig = SIGTSTP;
    if (sig) {
      echo_char(f, t, cp);
      __px_sig_post((int)GetCurrentProcessId(), sig);
      return;
    }
  }
  if (cp == '\r') {
    if (t->c_iflag & IGNCR)
      return;
    if (t->c_iflag & ICRNL)
      cp = '\n';
  } else if (cp == '\n' && (t->c_iflag & INLCR)) {
    cp = '\r';
  }
  if ((t->c_iflag & ISTRIP) && cp < 0x100)
    cp &= 0x7f;
  echo_char(f, t, cp);
  c->qn += enc_utf8(cp, c->q + c->qn);
}

/* An event record that is not a key: the window size changed. */
static void cin_record(px_file *f, struct cin *c, const struct termios *t, const PX_INPUT_RECORD *r) {
  if (r->type == PX_WINDOW_BUFFER_SIZE_EVENT) {
    window_event(f);
    return;
  }
  if (r->type != PX_KEY_EVENT || !r->ev.key.down)
    return;
  unsigned ch = r->ev.key.ch, ctl = r->ev.key.ctl;
  unsigned reps = r->ev.key.repeat ? r->ev.key.repeat : 1;
  if (reps > 64)
    reps = 64;
  if (ch == 0) {
    unsigned char seq[8];
    int n = con.vt_in_failed ? key_sequence(r->ev.key.vk, ctl, seq) : 0;
    for (unsigned k = 0; k < reps; k++)
      for (int i = 0; i < n; i++)
        cin_char(f, c, t, seq[i]);
    return;
  }
  if (ch >= 0xD800 && ch < 0xDC00) {
    c->hi = (unsigned short)ch;
    return;
  }
  unsigned cp = ch;
  if (ch >= 0xDC00 && ch < 0xE000) {
    if (!c->hi)
      return;
    cp = 0x10000 + (((unsigned)c->hi - 0xD800) << 10) + (ch - 0xDC00);
    c->hi = 0;
  }
  /* Alt+key as ESC + key when the console did not already do so */
  int alt = con.vt_in_failed && (ctl & LEFT_ALT_PX) && !(ctl & (LEFT_CTRL_PX | RIGHT_CTRL_PX));
  for (unsigned k = 0; k < reps; k++) {
    if (alt)
      cin_char(f, c, t, 0x1b);
    cin_char(f, c, t, cp);
  }
}

/* Moves the console's pending input records into c->q (f->lock held). */
static int cin_pump(px_file *f, struct cin *c) {
  HANDLE h = f->h;
  struct termios t;
  AcquireSRWLockExclusive(&con.lock);
  con_init_locked(f);
  t = con.t;
  ReleaseSRWLockExclusive(&con.lock);
  int before = c->qn - c->qpos;
  for (;;) {
    if (c->qpos > 0 && c->qpos == c->qn)
      c->qpos = c->qn = 0;
    if (CIN_Q - c->qn < 400) {
      if (c->qpos > 0) {
        memmove(c->q, c->q + c->qpos, c->qn - c->qpos);
        c->qn -= c->qpos;
        c->qpos = 0;
      }
      if (CIN_Q - c->qn < 400)
        break;
    }
    DWORD cnt = 0;
    if (!GetNumberOfConsoleInputEvents(h, &cnt) || cnt == 0)
      break;
    if (cnt > 32)
      cnt = 32;
    PX_INPUT_RECORD rec[32];
    DWORD got = 0;
    if (!ReadConsoleInputW(h, rec, cnt, &got) || !got)
      break;
    for (DWORD i = 0; i < got; i++)
      cin_record(f, c, &t, &rec[i]);
  }
  return (c->qn - c->qpos) - before;
}

/* Canonical mode: looks at the queued records, throws away the leading ones
 * that are not characters (window changes raise SIGWINCH) and reports whether
 * a character (*any) and a line end (*line) are queued. */
static void canon_scan(px_file *f, int *any, int *line) {
  HANDLE h = f->h;
  *any = *line = 0;
  for (;;) {
    PX_INPUT_RECORD rec[64];
    DWORD got = 0;
    if (!PeekConsoleInputW(h, rec, 64, &got) || !got)
      return;
    DWORD first = got;
    for (DWORD i = 0; i < got; i++) {
      if (rec[i].type == PX_KEY_EVENT && rec[i].ev.key.down && rec[i].ev.key.ch) {
        if (first == got)
          first = i;
        *any = 1;
        if (rec[i].ev.key.ch == '\r')
          *line = 1;
      }
    }
    if (first == 0)
      return;   /* a character is at the head; the rest is scanned already */
    /* consume the leading non-character records */
    PX_INPUT_RECORD tmp[64];
    DWORD n = 0;
    ReadConsoleInputW(h, tmp, first, &n);
    for (DWORD i = 0; i < n; i++)
      if (tmp[i].type == PX_WINDOW_BUFFER_SIZE_EVENT)
        window_event(f);
    if (first < got)
      return;   /* we saw the character and scanned past it */
    *any = *line = 0;
  }
}

/* 1: the console handle is signalled, 2: a signal is pending for this thread,
 * 0: timeout */
static int wait_console(HANDLE h, DWORD ms) {
  HANDLE hs[2] = {h, __px_sig_event()};
  DWORD r = WaitForMultipleObjects(2, hs, FALSE, ms);
  if (r == WAIT_OBJECT_0)
    return 1;
  if (r == WAIT_OBJECT_0 + 1)
    return 2;
  return r == WAIT_TIMEOUT ? 0 : 1;
}

/* After a wake by the signal event: 0 keep waiting, 1 give up with EINTR */
static int sig_wake(void) {
  return __px_sig_check() == 2;
}

/* the console-facing pieces of raw_read, replaceable by the unit tests */
static int (*pump_fn)(px_file *, struct cin *) = cin_pump;
static int (*wait_fn)(HANDLE, DWORD) = wait_console;

static long copy_out(px_file *f, unsigned char *buf, size_t n) {
  size_t take = f->inlen - f->inpos;
  if (take > n)
    take = n;
  memcpy(buf, f->inbuf + f->inpos, take);
  f->inpos += take;
  return (long)take;
}

/* The line read (canonical mode); f->lock held. */
static long line_read(px_file *f, unsigned char *buf, size_t n) {
  while (f->inpos >= f->inlen) {
    free(f->inbuf);
    f->inbuf = NULL;
    f->inlen = f->inpos = 0;
    DWORD mode;
    if (GetConsoleMode(f->h, &mode)) {
      for (;;) {
        int any, line;
        canon_scan(f, &any, &line);
        if (any && (line || !(f->flags & O_NONBLOCK)))
          break;
        if (f->flags & O_NONBLOCK) {
          errno = EAGAIN;
          return -1;
        }
        int r = wait_console(f->h, INFINITE);
        if (r == 2 && sig_wake()) {
          errno = EINTR;
          return -1;
        }
      }
    }
    px_wchar w[1024];
    DWORD got = 0;
    if (!ReadConsoleW(f->h, w, 1024, &got, NULL)) {
      /* not a console: plain read */
      DWORD rd;
      if (!ReadFile(f->h, buf, (DWORD)(n > 0x7fffffff ? 0x7fffffff : n), &rd, NULL)) {
        if (GetLastError() == 109)
          return 0;
        return __px_fail_win32();
      }
      return (long)rd;
    }
    if (got == 0)
      return 0;
    /* Ctrl-Z at the start of a line is end of file; \r\n becomes \n */
    if (w[0] == 26)
      return 0;
    size_t o = 0;
    for (DWORD i = 0; i < got; i++) {
      if (w[i] == '\r' && i + 1 < got && w[i + 1] == '\n')
        continue;
      if (w[i] == 26)
        break;
      w[o++] = w[i];
    }
    f->inbuf = __px_wn_to_utf8(w, o, &f->inlen);
    if (!f->inbuf)
      return -1;
  }
  return copy_out(f, buf, n);
}

/* Raw mode with VMIN/VTIME; f->lock held. */
static long raw_read(px_file *f, struct cin *c, const struct termios *t, unsigned char *buf, size_t n) {
  size_t vmin = t->c_cc[VMIN];
  unsigned long vtime = t->c_cc[VTIME] * 100ul;
  int nonblock = f->flags & O_NONBLOCK;
  size_t want = vmin < n ? vmin : n;
  ULONGLONG start = GetTickCount64(), last = start;
  int prev = -1;
  for (;;) {
    pump_fn(f, c);
    int avail = c->qn - c->qpos;
    if (avail != prev) {
      prev = avail;
      last = GetTickCount64();
    }
    if (nonblock) {
      if (!avail) {
        errno = EAGAIN;
        return -1;
      }
      break;
    }
    if (vmin == 0 && vtime == 0)
      break;
    if (vmin > 0 && (size_t)avail >= want)
      break;
    if (vmin == 0 && avail > 0)
      break;
    DWORD ms = INFINITE;
    ULONGLONG now = GetTickCount64();
    if (vmin == 0) {
      if (now - start >= vtime)
        break;
      ms = (DWORD)(vtime - (now - start));
    } else if (vtime > 0 && avail > 0) {
      if (now - last >= vtime)
        break;
      ms = (DWORD)(vtime - (now - last));
    }
    int r = wait_fn(f->h, ms);
    if (r == 2 && sig_wake()) {
      if (c->qn - c->qpos > 0)
        break;
      errno = EINTR;
      return -1;
    }
    if (r == 0) {
      pump_fn(f, c);
      break;
    }
  }
  size_t avail = (size_t)(c->qn - c->qpos);
  size_t take = avail < n ? avail : n;
  memcpy(buf, c->q + c->qpos, take);
  c->qpos += (int)take;
  return (long)take;
}

long __px_tty_console_read(px_file *f, void *vbuf, size_t n) {
  unsigned char *buf = vbuf;
  if ((f->flags & O_ACCMODE) == O_WRONLY || (f->flags & O_PATH)) {
    errno = EBADF;
    return -1;
  }
  if (n == 0)
    return 0;
  DWORD mode;
  if (!GetConsoleMode(f->h, &mode)) {
    /* redirected after all: plain read */
    DWORD rd;
    if (!ReadFile(f->h, buf, (DWORD)(n > 0x7fffffff ? 0x7fffffff : n), &rd, NULL)) {
      if (GetLastError() == 109)
        return 0;
      return __px_fail_win32();
    }
    return (long)rd;
  }
  AcquireSRWLockExclusive(&con.lock);
  con_init_locked(f);
  struct termios t = con.t;
  /* the real mode tells whether line input is on */
  int canon = (mode & ENABLE_LINE_INPUT) != 0;
  if (!(mode & ENABLE_WINDOW_INPUT_PX))
    SetConsoleMode(f->h, mode | ENABLE_WINDOW_INPUT_PX), register_exit();
  ReleaseSRWLockExclusive(&con.lock);
  AcquireSRWLockExclusive(&f->lock);
  struct cin *c = cin_of(f);
  long r;
  if (!c) {
    r = -1;
    errno = ENOMEM;
  } else if (f->inpos < f->inlen) {
    r = copy_out(f, buf, n);     /* what is left of the last line */
  } else if (c->qn > c->qpos && !canon) {
    r = raw_read(f, c, &t, buf, n);
  } else if (canon) {
    r = line_read(f, buf, n);
  } else {
    r = raw_read(f, c, &t, buf, n);
  }
  ReleaseSRWLockExclusive(&f->lock);
  return r;
}

static int console_poll(px_file *f, int events, HANDLE *wh) {
  int ready = 0;
  DWORD mode;
  if (wh)
    *wh = f->h;
  if (!GetConsoleMode(f->h, &mode))
    return events & (POLLIN_PX | POLLOUT_PX);
  if (!(events & POLLIN_PX))
    return 0;
  AcquireSRWLockExclusive(&f->lock);
  if (f->inpos < f->inlen) {
    ready = POLLIN_PX;
  } else if (mode & ENABLE_LINE_INPUT) {
    int any, line;
    canon_scan(f, &any, &line);
    if (line)
      ready = POLLIN_PX;
  } else {
    struct cin *c = cin_of(f);
    if (c) {
      AcquireSRWLockExclusive(&con.lock);
      con_init_locked(f);
      size_t vmin = con.t.c_cc[VMIN];
      ReleaseSRWLockExclusive(&con.lock);
      cin_pump(f, c);
      size_t avail = (size_t)(c->qn - c->qpos);
      if (avail >= (vmin ? vmin : 1) || (avail && vmin == 0))
        ready = POLLIN_PX;
    }
  }
  ReleaseSRWLockExclusive(&f->lock);
  return ready;
}

static int console_close(px_file *f) {
  free(f->priv);
  f->priv = NULL;
  if (f->h && f->h != INVALID_HANDLE_VALUE && !f->std_handle)
    CloseHandle(f->h);
  return 0;
}

/* read: ops->read is only for descriptions of console input */
const px_fdops __px_console_ops = {
    .read = __px_tty_console_read,
    .close = console_close,
    .poll = console_poll,
};

/* ---- ioctl ---- */

/* the first 36 bytes of struct termios are the kernel's struct termios */
#define KTERMIOS_SIZE 36

int __px_tty_ioctl(px_file *f, unsigned long req, void *arg) {
  int kind = __px_tty_kind(f);
  switch (req) {
  case TCGETS: case TCSETS: case TCSETSW: case TCSETSF:
  case TCFLSH: case TCXONC: case TCSBRK: case TCSBRKP:
  case TIOCGWINSZ: case TIOCSWINSZ:
  case TIOCSCTTY: case TIOCNOTTY: case TIOCGPGRP: case TIOCSPGRP: case TIOCGSID:
  case TIOCOUTQ: case TIOCEXCL: case TIOCNXCL: case TIOCGEXCL:
  case TIOCGPTN: case TIOCSPTLCK: case TIOCGPTPEER:
    break;
  case FIONREAD:
    if (!kind)
      return -2;
    break;
  default:
    return -2;
  }
  if (!kind) {
    errno = ENOTTY;
    return -1;
  }
  int isc;
  switch (req) {
  case TCGETS: {
    struct termios t;
    struct termios *s = state_of(f, &isc);
    if (isc) {
      AcquireSRWLockExclusive(&con.lock);
      con_init_locked(f);
      con_refresh_locked(f);
      t = *s;
      ReleaseSRWLockExclusive(&con.lock);
    } else {
      t = *s;
    }
    memcpy(arg, &t, KTERMIOS_SIZE);
    return 0;
  }
  case TCSETS: case TCSETSW: case TCSETSF: {
    struct termios *s = state_of(f, &isc);
    struct termios t;
    if (isc) {
      AcquireSRWLockExclusive(&con.lock);
      con_init_locked(f);
      t = *s;
      ReleaseSRWLockExclusive(&con.lock);
    } else {
      t = *s;
    }
    memcpy(&t, arg, KTERMIOS_SIZE);
    return set_state(f, s, isc, &t, req == TCSETS ? TCSANOW : req == TCSETSW ? TCSADRAIN : TCSAFLUSH);
  }
  case TCFLSH:
    if (f->kind == PX_FD_CONSOLE && ((intptr_t)arg == TCIFLUSH || (intptr_t)arg == TCIOFLUSH))
      flush_input(f);
    return (intptr_t)arg >= 0 && (intptr_t)arg <= 2 ? 0 : (errno = EINVAL, -1);
  case TCXONC: case TCSBRK: case TCSBRKP: case TIOCSCTTY: case TIOCNOTTY:
  case TIOCEXCL: case TIOCNXCL:
    return 0;
  case TIOCGEXCL:
    *(int *)arg = 0;
    return 0;
  case TIOCOUTQ:
    *(int *)arg = 0;
    return 0;
  case TIOCGPGRP: {
    pid_t *p = pgrp_of(f);
    *(int *)arg = p && *p ? *p : getpgrp();
    return 0;
  }
  case TIOCSPGRP: {
    pid_t *p = pgrp_of(f);
    if (p)
      *p = *(int *)arg;
    return 0;
  }
  case TIOCGSID:
    *(int *)arg = getsid(0);
    return 0;
  case TIOCGWINSZ: {
    struct winsize *ws = arg;
    if (f->kind == PX_FD_CONSOLE) {
      int c, r;
      if (console_size(f, &c, &r) < 0) {
        errno = ENOTTY;
        return -1;
      }
      AcquireSRWLockExclusive(&con.lock);
      if (!con.last_cols) {
        con.last_cols = c;
        con.last_rows = r;
      }
      ReleaseSRWLockExclusive(&con.lock);
      ws->ws_col = (unsigned short)c;
      ws->ws_row = (unsigned short)r;
      ws->ws_xpixel = ws->ws_ypixel = 0;
      return 0;
    }
    return __px_pty_ioctl(f, req, arg);
  }
  case TIOCSWINSZ:
    if (f->kind == PX_FD_CONSOLE) {
      errno = EINVAL;   /* the console's size belongs to its window */
      return -1;
    }
    return __px_pty_ioctl(f, req, arg);
  case FIONREAD:
    if (f->kind == PX_FD_CONSOLE) {
      int avail = 0;
      if (!f->console_out) {
        AcquireSRWLockExclusive(&f->lock);
        avail = (int)(f->inlen - f->inpos);
        DWORD mode;
        struct cin *c = cin_of(f);
        if (c && GetConsoleMode(f->h, &mode) && !(mode & ENABLE_LINE_INPUT)) {
          cin_pump(f, c);
          avail += c->qn - c->qpos;
        }
        ReleaseSRWLockExclusive(&f->lock);
      }
      *(int *)arg = avail;
      return 0;
    }
    *(int *)arg = __px_pty_master_avail(f);
    return 0;
  default:   /* TIOCGPTN, TIOCSPTLCK, TIOCGPTPEER */
    return __px_pty_ioctl(f, req, arg);
  }
}

/* ---- getpass ---- */

char *getpass(const char *prompt) {
  static char buf[130];
  int fd = open("/dev/tty", O_RDONLY | O_NOCTTY);
  int own = fd >= 0;
  if (!own)
    fd = 0;
  struct termios old, t;
  int have = tcgetattr(fd, &old) == 0;
  if (have) {
    t = old;
    t.c_lflag &= ~(tcflag_t)(ECHO | ECHOE | ECHOK | ECHONL);
    tcsetattr(fd, TCSAFLUSH, &t);
  }
  if (prompt) {
    fputs(prompt, stderr);
    fflush(stderr);
  }
  size_t n = 0;
  char ch;
  for (;;) {
    ssize_t r = read(fd, &ch, 1);
    if (r < 0 && errno == EINTR)
      continue;
    if (r <= 0 || ch == '\n')
      break;
    if (ch != '\r' && n < sizeof buf - 1)
      buf[n++] = ch;
  }
  buf[n] = 0;
  if (have) {
    tcsetattr(fd, TCSAFLUSH, &old);
    fputs("\n", stderr);
    fflush(stderr);
  }
  if (own)
    close(fd);
  return buf;
}

/* ---- entry points for the unit tests (tests/posix/tty/raw_logic.c) ---- */

/* c_iflag translations, signal characters and UTF-8 of input characters: the
 * code points cps[0..n) as the console would deliver them; returns the bytes
 * queued. Echo is not done (clear ECHO/ECHONL in t). */
size_t __px_tty_test_translate(const struct termios *t, const unsigned *cps, size_t n,
                               unsigned char *out) {
  struct cin *c = calloc(1, sizeof *c);
  for (size_t i = 0; i < n; i++)
    cin_char(NULL, c, t, cps[i]);
  size_t k = (size_t)c->qn;
  memcpy(out, c->q, k);
  free(c);
  return k;
}

/* raw_read (VMIN/VTIME, O_NONBLOCK) against a fake console: feed(ctx, dst,
 * cap) yields the bytes that "arrived" since the last call, wait(ctx, ms)
 * stands for the wait on the console handle (1: input may be there, 0: the
 * timeout expired, 2: a signal) and is called only when the read would wait. */
static int (*t_feed)(void *, unsigned char *, int);
static int (*t_wait)(void *, unsigned);
static void *t_ctx;

static int t_pump(px_file *f, struct cin *c) {
  (void)f;
  int k = t_feed(t_ctx, c->q + c->qn, CIN_Q - c->qn);
  c->qn += k;
  return k;
}

static int t_waitfn(HANDLE h, DWORD ms) {
  (void)h;
  return t_wait(t_ctx, ms);
}

long __px_tty_test_raw_read(const struct termios *t, int flags, int (*feed)(void *, unsigned char *, int),
                            int (*wait)(void *, unsigned), void *ctx, void *buf, size_t n) {
  px_file f;
  memset(&f, 0, sizeof f);
  f.flags = flags;
  struct cin *c = calloc(1, sizeof *c);
  t_feed = feed;
  t_wait = wait;
  t_ctx = ctx;
  pump_fn = t_pump;
  wait_fn = t_waitfn;
  long r = raw_read(&f, c, t, buf, n);
  pump_fn = cin_pump;
  wait_fn = wait_console;
  free(c);
  return r;
}
