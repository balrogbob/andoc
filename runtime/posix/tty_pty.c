/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* tty_pty.c - pseudo-terminals on ConPTY: posix_openpt/grantpt/unlockpt/
 * ptsname, openpty/login_tty/forkpty, and the pty master and slave fds.
 *
 * A pty is a pseudoconsole (CreatePseudoConsole, found with GetProcAddress:
 * older Windows lack it and posix_openpt then fails with ENOSYS) with two
 * pipes. The master fd (kind PX_FD_OTHER) reads what the programs on the
 * slave write (the pseudoconsole's output pipe: Windows adds its own VT
 * sequences to it) and writes what they read. The slave fd carries the HPCON
 * (as the first member of its pty object); spawning a program with the slave
 * as fd 0, 1 or 2 gives it the pseudoconsole (__px_pty_attach, used by
 * core_proc.c). Reading or writing the slave in this process is not
 * supported (EIO). The termios state of a pty is only recorded: the program
 * on the slave sees a console and its own mode settings (tty_core.c).
 *
 * Hang-up: a master read fails with EIO when the slave has been opened, no
 * slave description is left in this process and every program started on it
 * has exited (after a short grace period so that the last output arrives);
 * poll reports POLLHUP then.
 *
 * Names: the slave is "/dev/pts/N", the master "/dev/ptmx"; open() accepts
 * both paths (stat and access of them are not supported). */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "tty_internal.h"

#define PX_MAXPTY 256
#define PX_PTY_PROCS 16
#define PX_PTY_HUP_GRACE 150
#define POLLIN_PX 0x001
#define POLLOUT_PX 0x004
#define POLLHUP_PX 0x010

struct px_pty {
  HANDLE hpc;                     /* must stay first (see px_internal.h) */
  volatile long refs;             /* descriptions of master and slaves */
  int index;
  int locked;                     /* unlockpt not called yet */
  HANDLE rd, wr;                  /* master: pseudoconsole output / input pipe ends */
  px_tty_state st;
  SRWLOCK lock;
  int slaves_open, slave_ever;
  int closed;                     /* master closed: the pseudoconsole is gone */
  HANDLE procs[PX_PTY_PROCS];
  int nprocs;
  ULONGLONG hup_at;
};

static SRWLOCK table_lock;
static struct px_pty *table[PX_MAXPTY];

/* ---- ConPTY entry points ---- */

typedef long (*create_fn)(COORD, HANDLE, HANDLE, DWORD, HANDLE *);
typedef long (*resize_fn)(HANDLE, COORD);
typedef void (*close_fn)(HANDLE);
static create_fn p_create;
static resize_fn p_resize;
static close_fn p_close;
static INIT_ONCE api_once;

static BOOL api_init(PINIT_ONCE o, PVOID p, PVOID *ctx) {
  (void)o;
  (void)p;
  (void)ctx;
  HMODULE k = GetModuleHandleW(u"kernel32.dll");
  if (k) {
    p_create = (create_fn)GetProcAddress(k, "CreatePseudoConsole");
    p_resize = (resize_fn)GetProcAddress(k, "ResizePseudoConsole");
    p_close = (close_fn)GetProcAddress(k, "ClosePseudoConsole");
  }
  return TRUE;
}

/* ---- the pty object ---- */

static const px_fdops master_ops;

static void pty_unref(struct px_pty *p) {
  if (InterlockedDecrement64((volatile LONG64 *)&p->refs) != 0)
    return;
  AcquireSRWLockExclusive(&table_lock);
  if (table[p->index] == p)
    table[p->index] = NULL;
  ReleaseSRWLockExclusive(&table_lock);
  for (int i = 0; i < p->nprocs; i++)
    CloseHandle(p->procs[i]);
  free(p);
}

static void pty_ref(struct px_pty *p) {
  InterlockedIncrement64((volatile LONG64 *)&p->refs);
}

static px_tty_state *state_of_pty(struct px_pty *p) { return &p->st; }

px_tty_state *__px_pty_state(px_file *f) {
  if (f->kind != PX_FD_OTHER || !f->priv)
    return NULL;
  if (f->ops == &master_ops || f->ops == &__px_pty_slave_ops)
    return state_of_pty(f->priv);
  return NULL;
}

static struct px_pty *pty_of(px_file *f) {
  return __px_pty_state(f) ? (struct px_pty *)f->priv : NULL;
}

static struct px_pty *pty_new(void) {
  InitOnceExecuteOnce(&api_once, api_init, NULL, NULL);
  if (!p_create || !p_close) {
    errno = ENOSYS;
    return NULL;
  }
  struct px_pty *p = calloc(1, sizeof *p);
  if (!p) {
    errno = ENOMEM;
    return NULL;
  }
  HANDLE in_r = NULL, in_w = NULL, out_r = NULL, out_w = NULL;
  if (!CreatePipe(&in_r, &in_w, NULL, 0) || !CreatePipe(&out_r, &out_w, NULL, 0)) {
    if (in_r) {
      CloseHandle(in_r);
      CloseHandle(in_w);
    }
    free(p);
    errno = EMFILE;
    return NULL;
  }
  COORD sz = {80, 24};
  HANDLE hpc = NULL;
  long hr = p_create(sz, in_r, out_w, 0, &hpc);
  CloseHandle(in_r);
  CloseHandle(out_w);
  if (hr < 0 || !hpc) {
    CloseHandle(in_w);
    CloseHandle(out_r);
    free(p);
    errno = ENOSYS;
    return NULL;
  }
  p->hpc = hpc;
  p->rd = out_r;
  p->wr = in_w;
  p->refs = 1;
  p->locked = 1;
  __px_tty_default_termios(&p->st.t);
  p->st.ws.ws_col = 80;
  p->st.ws.ws_row = 24;
  AcquireSRWLockExclusive(&table_lock);
  int i;
  for (i = 0; i < PX_MAXPTY && table[i]; i++)
    ;
  if (i == PX_MAXPTY) {
    ReleaseSRWLockExclusive(&table_lock);
    p_close(hpc);
    CloseHandle(in_w);
    CloseHandle(out_r);
    free(p);
    errno = ENOSPC;
    return NULL;
  }
  p->index = i;
  table[i] = p;
  ReleaseSRWLockExclusive(&table_lock);
  return p;
}

/* ---- the master ---- */

/* data waiting (0 on error or none); *broken set when the pipe is closed */
static DWORD master_avail(struct px_pty *p, int *broken) {
  DWORD avail = 0;
  *broken = 0;
  if (p->closed || !PeekNamedPipe(p->rd, NULL, 0, NULL, &avail, NULL))
    *broken = 1;
  return avail;
}

/* The slave side is gone: opened once, no slave description in this process
 * and every program started on it has exited. */
static int hung_up(struct px_pty *p) {
  if (!p->slave_ever)
    return 0;
  AcquireSRWLockExclusive(&p->lock);
  int r = p->slaves_open == 0;
  for (int i = 0; r && i < p->nprocs; i++)
    if (WaitForSingleObject(p->procs[i], 0) == WAIT_TIMEOUT)
      r = 0;
  ReleaseSRWLockExclusive(&p->lock);
  return r;
}

/* hung up for longer than the grace period */
static int hup_expired(struct px_pty *p, int have_data) {
  if (have_data || !hung_up(p)) {
    p->hup_at = 0;
    return 0;
  }
  ULONGLONG now = GetTickCount64();
  if (!p->hup_at)
    p->hup_at = now;
  return now - p->hup_at >= PX_PTY_HUP_GRACE;
}

static long master_read(px_file *f, void *buf, size_t n) {
  struct px_pty *p = f->priv;
  if (n == 0)
    return 0;
  DWORD slice = 1;
  for (;;) {
    int broken;
    DWORD avail = master_avail(p, &broken);
    if (avail) {
      DWORD got = 0;
      if (n > avail)
        n = avail;
      if (!ReadFile(p->rd, buf, (DWORD)n, &got, NULL)) {
        errno = EIO;
        return -1;
      }
      p->hup_at = 0;
      return (long)got;
    }
    if (broken || hup_expired(p, 0)) {
      errno = EIO;
      return -1;
    }
    if (f->flags & O_NONBLOCK) {
      errno = EAGAIN;
      return -1;
    }
    HANDLE se = __px_sig_event();
    if (WaitForSingleObject(se, slice) == WAIT_OBJECT_0 && __px_sig_check() == 2) {
      errno = EINTR;
      return -1;
    }
    if (slice < 16)
      slice *= 2;
  }
}

static long master_write(px_file *f, const void *buf, size_t n) {
  struct px_pty *p = f->priv;
  if (p->closed) {
    errno = EIO;
    return -1;
  }
  const char *s = buf;
  size_t done = 0;
  while (done < n) {
    DWORD chunk = n - done > 0x10000 ? 0x10000 : (DWORD)(n - done), wr = 0;
    if (!WriteFile(p->wr, s + done, chunk, &wr, NULL)) {
      if (done)
        break;
      errno = EIO;
      return -1;
    }
    done += wr;
  }
  return (long)done;
}

static void hangup(struct px_pty *p) {
  /* The pipes first, so ClosePseudoConsole cannot wait for output nobody reads. */
  AcquireSRWLockExclusive(&p->lock);
  if (!p->closed) {
    p->closed = 1;
    CloseHandle(p->rd);
    CloseHandle(p->wr);
    if (p->hpc && p_close)
      p_close(p->hpc);
    p->hpc = NULL;
  }
  ReleaseSRWLockExclusive(&p->lock);
}

static int master_close(px_file *f) {
  struct px_pty *p = f->priv;
  hangup(p);
  pty_unref(p);
  f->priv = NULL;
  return 0;
}

static int terminal_fstat(px_file *f, void *vst, int major, int minor) {
  struct stat *st = vst;
  (void)f;
  memset(st, 0, sizeof *st);
  st->st_mode = S_IFCHR | 0620;
  st->st_nlink = 1;
  st->st_uid = getuid();
  st->st_gid = getgid();
  st->st_blksize = 1024;
  st->st_rdev = ((unsigned long)major << 8) | (unsigned)minor;
  return 0;
}

static int master_fstat(px_file *f, void *st) { return terminal_fstat(f, st, 5, 2); }

static int master_poll(px_file *f, int events, HANDLE *wh) {
  struct px_pty *p = f->priv;
  (void)wh;
  int ready = 0, broken;
  DWORD avail = master_avail(p, &broken);
  if (avail && (events & POLLIN_PX))
    ready |= POLLIN_PX;
  if (broken || hup_expired(p, avail != 0))
    ready |= POLLHUP_PX;
  if (events & POLLOUT_PX)
    ready |= POLLOUT_PX;
  return ready;
}

static const px_fdops master_ops = {
    .read = master_read,
    .write = master_write,
    .close = master_close,
    .fstat = master_fstat,
    .poll = master_poll,
};

int __px_pty_master_avail(px_file *f) {
  struct px_pty *p = pty_of(f);
  if (!p || f->ops != &master_ops)
    return 0;
  int broken;
  return (int)master_avail(p, &broken);
}

/* ---- the slave ---- */

static long slave_io(px_file *f, void *buf, size_t n) {
  (void)f;
  (void)buf;
  (void)n;
  errno = EIO;   /* the slave belongs to the programs started on it */
  return -1;
}

static int slave_close(px_file *f) {
  struct px_pty *p = f->priv;
  AcquireSRWLockExclusive(&p->lock);
  p->slaves_open--;
  ReleaseSRWLockExclusive(&p->lock);
  pty_unref(p);
  f->priv = NULL;
  return 0;
}

static int slave_fstat(px_file *f, void *st) {
  struct px_pty *p = f->priv;
  return terminal_fstat(f, st, 136, p->index);
}

static int slave_poll(px_file *f, int events, HANDLE *wh) {
  (void)f;
  (void)wh;
  return events & POLLOUT_PX;
}

const px_fdops __px_pty_slave_ops = {
    .read = (long (*)(px_file *, void *, size_t))slave_io,
    .write = (long (*)(px_file *, const void *, size_t))slave_io,
    .close = slave_close,
    .fstat = slave_fstat,
    .poll = slave_poll,
};

/* a new slave description of p (refs and counters taken) */
static px_file *slave_new(struct px_pty *p, int flags) {
  px_file *f = __px_fdesc_new(PX_FD_OTHER, INVALID_HANDLE_VALUE, (flags & O_NONBLOCK) | O_RDWR);
  if (!f)
    return NULL;
  f->ops = &__px_pty_slave_ops;
  f->priv = p;
  f->std_handle = 1;
  pty_ref(p);
  AcquireSRWLockExclusive(&p->lock);
  p->slaves_open++;
  p->slave_ever = 1;
  ReleaseSRWLockExclusive(&p->lock);
  return f;
}

static int install(px_file *f, int flags) {
  int fd = __px_fd_install(f, 0, flags & O_CLOEXEC);
  if (fd < 0)
    __px_fdesc_unref(f);
  return fd;
}

/* ---- opening ---- */

int posix_openpt(int flags) {
  __px_fd_init();
  struct px_pty *p = pty_new();
  if (!p)
    return -1;
  px_file *f = __px_fdesc_new(PX_FD_OTHER, INVALID_HANDLE_VALUE, (flags & O_NONBLOCK) | O_RDWR);
  if (!f) {
    hangup(p);
    pty_unref(p);
    return -1;
  }
  f->ops = &master_ops;
  f->priv = p;
  f->std_handle = 1;
  return install(f, flags);
}

int getpt(void) { return posix_openpt(O_RDWR | O_NOCTTY); }

static struct px_pty *master_of(int fd, px_file **fp) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return NULL;
  if (f->ops != &master_ops) {
    __px_fdesc_unref(f);
    errno = EINVAL;
    return NULL;
  }
  *fp = f;
  return f->priv;
}

int grantpt(int fd) {
  px_file *f;
  if (!master_of(fd, &f))
    return -1;
  __px_fdesc_unref(f);
  return 0;
}

int unlockpt(int fd) {
  px_file *f;
  struct px_pty *p = master_of(fd, &f);
  if (!p)
    return -1;
  p->locked = 0;
  __px_fdesc_unref(f);
  return 0;
}

int ptsname_r(int fd, char *buf, size_t len) {
  px_file *f;
  struct px_pty *p = master_of(fd, &f);
  if (!p)
    return errno == EBADF ? EBADF : ENOTTY;
  int idx = p->index;
  __px_fdesc_unref(f);
  char tmp[32];
  int n = snprintf(tmp, sizeof tmp, "/dev/pts/%d", idx);
  if ((size_t)n >= len)
    return ERANGE;
  memcpy(buf, tmp, (size_t)n + 1);
  return 0;
}

char *ptsname(int fd) {
  static __thread char name[32];
  int e = ptsname_r(fd, name, sizeof name);
  if (e) {
    errno = e;
    return NULL;
  }
  return name;
}

int __px_pty_name(px_file *f, char *buf, size_t len) {
  struct px_pty *p = pty_of(f);
  if (!p)
    return ENOTTY;
  if (f->ops == &master_ops) {
    if (len < 11)
      return ERANGE;
    memcpy(buf, "/dev/ptmx", 10);
    return 0;
  }
  int n = snprintf(buf, len, "/dev/pts/%d", p->index);
  return (size_t)n >= len ? ERANGE : 0;
}

int __px_pty_open(const char *path, int flags) {
  if (strncmp(path, "/dev/p", 6))
    return -2;
  if (!strcmp(path, "/dev/ptmx"))
    return posix_openpt(flags);
  if (strncmp(path, "/dev/pts/", 9) || path[9] < '0' || path[9] > '9')
    return -2;
  char *end;
  long idx = strtol(path + 9, &end, 10);
  if (*end)
    return -2;
  __px_fd_init();
  struct px_pty *p = NULL;
  AcquireSRWLockShared(&table_lock);
  if (idx >= 0 && idx < PX_MAXPTY && table[idx]) {
    p = table[idx];
    pty_ref(p);
  }
  ReleaseSRWLockShared(&table_lock);
  if (!p) {
    errno = ENOENT;
    return -1;
  }
  if (p->locked || p->closed) {
    pty_unref(p);
    errno = EIO;
    return -1;
  }
  px_file *f = slave_new(p, flags);
  pty_unref(p);
  if (!f)
    return -1;
  return install(f, flags);
}

/* ---- ioctl ---- */

int __px_pty_ioctl(px_file *f, unsigned long req, void *arg) {
  struct px_pty *p = pty_of(f);
  if (!p) {
    errno = ENOTTY;
    return -1;
  }
  switch (req) {
  case TIOCGWINSZ:
    *(struct winsize *)arg = p->st.ws;
    return 0;
  case TIOCSWINSZ: {
    const struct winsize *ws = arg;
    p->st.ws = *ws;
    if (ws->ws_col && ws->ws_row && p_resize) {
      COORD sz = {(SHORT)ws->ws_col, (SHORT)ws->ws_row};
      AcquireSRWLockExclusive(&p->lock);
      if (p->hpc)
        p_resize(p->hpc, sz);
      ReleaseSRWLockExclusive(&p->lock);
    }
    return 0;
  }
  case TIOCGPTN:
    if (f->ops != &master_ops) {
      errno = ENOTTY;
      return -1;
    }
    *(unsigned *)arg = (unsigned)p->index;
    return 0;
  case TIOCSPTLCK:
    if (f->ops != &master_ops) {
      errno = ENOTTY;
      return -1;
    }
    p->locked = *(int *)arg != 0;
    return 0;
  case TIOCGPTPEER: {
    if (f->ops != &master_ops) {
      errno = ENOTTY;
      return -1;
    }
    int flags = (int)(intptr_t)arg;
    px_file *s = slave_new(p, flags);
    return s ? install(s, flags) : -1;
  }
  }
  errno = ENOTTY;
  return -1;
}

/* ---- spawn support ---- */

static struct px_pty *std_slave(px_fdview *v) {
  for (int i = 0; i < 3 && i < v->n; i++) {
    px_file *f = v->files[i];
    if (f && f->ops == &__px_pty_slave_ops && f->priv)
      return f->priv;
  }
  return NULL;
}

int __px_pty_attach(px_fdview *v, void **hpc_out) {
  struct px_pty *p = std_slave(v);
  if (!p || p->closed || !p->hpc)
    return 0;
  *hpc_out = p->hpc;
  return 1;
}

void __px_pty_child_started(px_fdview *v, HANDLE hproc) {
  struct px_pty *p = std_slave(v);
  if (!p)
    return;
  HANDLE self = GetCurrentProcess(), dup = NULL;
  if (!DuplicateHandle(self, hproc, self, &dup, SYNCHRONIZE, FALSE, 0))
    return;
  AcquireSRWLockExclusive(&p->lock);
  if (p->nprocs == PX_PTY_PROCS) {
    CloseHandle(p->procs[0]);
    memmove(p->procs, p->procs + 1, (PX_PTY_PROCS - 1) * sizeof(HANDLE));
    p->nprocs--;
  }
  p->procs[p->nprocs++] = dup;
  ReleaseSRWLockExclusive(&p->lock);
}

/* ---- openpty, login_tty, forkpty ---- */

int openpty(int *amaster, int *aslave, char *name, const struct termios *termp,
            const struct winsize *winp) {
  int m = posix_openpt(O_RDWR | O_NOCTTY);
  if (m < 0)
    return -1;
  char path[32];
  if (unlockpt(m) < 0 || ptsname_r(m, path, sizeof path) != 0) {
    int e = errno;
    close(m);
    errno = e;
    return -1;
  }
  int s = __px_pty_open(path, O_RDWR | O_NOCTTY);
  if (s < 0) {
    int e = errno;
    close(m);
    errno = e;
    return -1;
  }
  if (termp)
    tcsetattr(s, TCSAFLUSH, termp);
  if (winp)
    ioctl(m, TIOCSWINSZ, winp);
  if (name)
    strcpy(name, path);
  *amaster = m;
  *aslave = s;
  return 0;
}

int login_tty(int fd) {
  setsid();
  if (!isatty(fd)) {
    errno = ENOTTY;
    return -1;
  }
  ioctl(fd, TIOCSCTTY, 0);
  for (int i = 0; i < 3; i++)
    if (dup2(fd, i) < 0)
      return -1;
  if (fd > 2)
    close(fd);
  return 0;
}

/* openpty for the forkpty macro: the slave fd goes to *aslave */
int __px_forkpty_open(int *amaster, int *aslave, char *name, const struct termios *termp,
                      const struct winsize *winp) {
  return openpty(amaster, aslave, name, termp, winp);
}

/* forkpty needs fork() in the caller's own frame (see core_fork.c), so
 * <pty.h> makes it a macro; reached through a pointer or without the header
 * it fails. */
pid_t forkpty(int *amaster, char *name, const struct termios *termp, const struct winsize *winp) {
  (void)amaster;
  (void)name;
  (void)termp;
  (void)winp;
  errno = ENOSYS;
  return -1;
}
