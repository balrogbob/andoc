/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_chan.c - BX's transport: the connect hook, the startup constructor and
 * an in-process stream connection.
 *
 * A connection is a `bx_chan`: two in-memory byte queues under one SRW lock.
 * The client end is an ordinary fd (kind PX_FD_SOCKET with its own ops), so
 * read/write/send/recv/poll/select/fcntl(O_NONBLOCK)/ioctl(FIONREAD)/close
 * work as on a Unix socket. The server end is used directly by the BX thread.
 *
 *   client -> server: `cs`, bounded (BX_CS_MAX); a writer blocks while it is
 *     full. Every write sets the server's wake event (__bx_wake). The server
 *     takes all of it at once (__bx_chan_take), swapping buffers when it can,
 *     so a PutImage is copied once (client buffer -> queue).
 *   server -> client: `sc`, unbounded up to BX_SC_MAX; beyond that the client
 *     is considered stuck and is disconnected (the server never blocks).
 *
 * Manual-reset events per connection tell the client when it can read
 * (`ev_rd`) and write (`ev_wr`), a third (`ev_any`) when either is true, for
 * a poll() that asks for both; blocking waits also wait for the signal
 * event, so signals interrupt them as on a socket. */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include "bx_internal.h"

int __px_wait_sig(const HANDLE *h, int n, long ms, int restart_ok);

#define BX_CS_MAX (4u << 20)
#define BX_SC_MAX (256u << 20)

struct bx_chan {
  SRWLOCK lock;
  volatile LONG refs;
  unsigned char *cs;
  size_t cs_len, cs_cap;
  unsigned char *sc;
  size_t sc_pos, sc_len, sc_cap;
  HANDLE ev_rd, ev_wr, ev_any;
  int client_closed, server_closed;
};

HANDLE __bx_wake;

/* the linker pulls this file in through net_sock.c's reference */
char __bx_link_anchor;

/* lock held, after any change of what the client can do */
static void set_events(bx_chan *ch) {
  int rd = ch->sc_len > ch->sc_pos || ch->server_closed;
  int wr = ch->cs_len < BX_CS_MAX || ch->server_closed;
  (rd ? SetEvent : ResetEvent)(ch->ev_rd);
  (wr ? SetEvent : ResetEvent)(ch->ev_wr);
  (rd || wr ? SetEvent : ResetEvent)(ch->ev_any);
}

static void chan_unref(bx_chan *ch) {
  if (InterlockedDecrement(&ch->refs) == 0) {
    CloseHandle(ch->ev_rd);
    CloseHandle(ch->ev_wr);
    CloseHandle(ch->ev_any);
    free(ch->cs);
    free(ch->sc);
    free(ch);
  }
}

/* ---- the client end (fd ops) ---- */

static long ch_recv(px_file *f, void *buf, size_t n, int flags) {
  bx_chan *ch = f->priv;
  int nb = (f->flags & O_NONBLOCK) || (flags & MSG_DONTWAIT);
  size_t got = 0;
  if (n == 0)
    return 0;
  for (;;) {
    AcquireSRWLockExclusive(&ch->lock);
    size_t avail = ch->sc_len - ch->sc_pos;
    if (avail) {
      size_t k = n - got < avail ? n - got : avail;
      memcpy((char *)buf + got, ch->sc + ch->sc_pos, k);
      if (!(flags & MSG_PEEK)) {
        ch->sc_pos += k;
        if (ch->sc_pos == ch->sc_len) {
          ch->sc_pos = ch->sc_len = 0;
          set_events(ch);
        }
      }
      got += k;
    }
    int closed = ch->server_closed;
    ReleaseSRWLockExclusive(&ch->lock);
    if (got == n || (got && !(flags & MSG_WAITALL)) || (flags & MSG_PEEK && got))
      return (long)got;
    if (closed)
      return (long)got;   /* end of file */
    if (nb) {
      if (got)
        return (long)got;
      errno = EAGAIN;
      return -1;
    }
    __px_sig_nointr++;
    int w = __px_wait_sig(&ch->ev_rd, 1, 100, 1);
    __px_sig_nointr--;
    if (w == -2) {
      if (got)
        return (long)got;
      return -1;
    }
  }
}

static long ch_send(px_file *f, const void *buf, size_t n, int flags) {
  bx_chan *ch = f->priv;
  int nb = (f->flags & O_NONBLOCK) || (flags & MSG_DONTWAIT);
  size_t done = 0;
  while (done < n) {
    AcquireSRWLockExclusive(&ch->lock);
    if (ch->server_closed) {
      ReleaseSRWLockExclusive(&ch->lock);
      if (done)
        return (long)done;
      errno = EPIPE;
      if (!(flags & MSG_NOSIGNAL))
        __px_sigpipe();
      return -1;
    }
    size_t room = ch->cs_len < BX_CS_MAX ? BX_CS_MAX - ch->cs_len : 0;
    size_t k = n - done < room ? n - done : room;
    if (k) {
      if (ch->cs_len + k > ch->cs_cap) {
        size_t nc = ch->cs_cap ? ch->cs_cap : 65536;
        while (nc < ch->cs_len + k)
          nc *= 2;
        unsigned char *nb2 = realloc(ch->cs, nc);
        if (!nb2) {
          ReleaseSRWLockExclusive(&ch->lock);
          if (done)
            return (long)done;
          errno = ENOBUFS;
          return -1;
        }
        ch->cs = nb2;
        ch->cs_cap = nc;
      }
      memcpy(ch->cs + ch->cs_len, (const char *)buf + done, k);
      ch->cs_len += k;
      done += k;
      if (ch->cs_len >= BX_CS_MAX)
        set_events(ch);
    }
    ReleaseSRWLockExclusive(&ch->lock);
    if (k)
      SetEvent(__bx_wake);
    if (done == n)
      break;
    if (nb) {
      if (done)
        return (long)done;
      errno = EAGAIN;
      return -1;
    }
    __px_sig_nointr++;
    int w = __px_wait_sig(&ch->ev_wr, 1, 100, 1);
    __px_sig_nointr--;
    if (w == -2) {
      if (done)
        return (long)done;
      return -1;
    }
  }
  return (long)done;
}

static long ch_read(px_file *f, void *buf, size_t n) { return ch_recv(f, buf, n, 0); }
static long ch_write(px_file *f, const void *buf, size_t n) { return ch_send(f, buf, n, 0); }

static int ch_close(px_file *f) {
  bx_chan *ch = f->priv;
  if (!ch)
    return 0;
  AcquireSRWLockExclusive(&ch->lock);
  ch->client_closed = 1;
  ReleaseSRWLockExclusive(&ch->lock);
  SetEvent(__bx_wake);
  chan_unref(ch);
  f->priv = NULL;
  return 0;
}

static int ch_fstat(px_file *f, void *stp) {
  (void)f;
  struct stat *st = stp;
  memset(st, 0, sizeof *st);
  st->st_mode = S_IFSOCK | 0777;
  st->st_nlink = 1;
  st->st_blksize = 65536;
  return 0;
}

static int ch_poll(px_file *f, int events, HANDLE *wh) {
  bx_chan *ch = f->priv;
  int rev = 0;
  AcquireSRWLockExclusive(&ch->lock);
  if (ch->sc_len > ch->sc_pos)
    rev |= POLLIN | POLLRDNORM;
  if (ch->server_closed)
    rev |= POLLIN | POLLHUP | POLLRDHUP;
  else if (ch->cs_len < BX_CS_MAX)
    rev |= POLLOUT | POLLWRNORM;
  ReleaseSRWLockExclusive(&ch->lock);
  int in = (events & (POLLIN | POLLRDNORM)) != 0, out = (events & (POLLOUT | POLLWRNORM)) != 0;
  *wh = in && out ? ch->ev_any : out ? ch->ev_wr : ch->ev_rd;
  return rev & (events | POLLHUP | POLLERR);
}

static int ch_ioctl(px_file *f, unsigned long req, void *arg) {
  bx_chan *ch = f->priv;
  if (req == FIONREAD) {
    AcquireSRWLockExclusive(&ch->lock);
    *(int *)arg = (int)(ch->sc_len - ch->sc_pos);
    ReleaseSRWLockExclusive(&ch->lock);
    return 0;
  }
  if (req == FIONBIO) {
    if (*(int *)arg)
      f->flags |= O_NONBLOCK;
    else
      f->flags &= ~O_NONBLOCK;
    return 0;
  }
  errno = ENOSYS;
  return -1;
}

static const px_fdops ch_ops = {
  .read = ch_read,
  .write = ch_write,
  .close = ch_close,
  .fstat = ch_fstat,
  .poll = ch_poll,
  .ioctl = ch_ioctl,
  .send = ch_send,
  .recv = ch_recv,
};

/* ---- the server end ---- */

bx_chan *__bx_chan_new(int *client_fd) {
  bx_chan *ch = calloc(1, sizeof *ch);
  if (!ch) {
    errno = ENOMEM;
    return NULL;
  }
  InitializeSRWLock(&ch->lock);
  ch->refs = 2;
  ch->ev_rd = CreateEventW(NULL, TRUE, FALSE, NULL);
  ch->ev_wr = CreateEventW(NULL, TRUE, TRUE, NULL);
  ch->ev_any = CreateEventW(NULL, TRUE, TRUE, NULL);
  px_file *f = ch->ev_rd && ch->ev_wr && ch->ev_any ? __px_fdesc_new(PX_FD_SOCKET, INVALID_HANDLE_VALUE, O_RDWR) : NULL;
  if (!f) {
    if (ch->ev_rd)
      CloseHandle(ch->ev_rd);
    if (ch->ev_wr)
      CloseHandle(ch->ev_wr);
    if (ch->ev_any)
      CloseHandle(ch->ev_any);
    free(ch);
    errno = ENOMEM;
    return NULL;
  }
  f->std_handle = 1;   /* no handle to close */
  f->ops = &ch_ops;
  f->priv = ch;
  int fd = __px_fd_install(f, 0, 0);
  if (fd < 0) {
    ch->refs = 1;
    __px_fdesc_unref(f);   /* closes the client end */
    chan_unref(ch);
    return NULL;
  }
  *client_fd = fd;
  return ch;
}

int __bx_chan_take(bx_chan *ch, unsigned char **buf, size_t *len, size_t *cap, int *client_gone) {
  int moved = 0;
  AcquireSRWLockExclusive(&ch->lock);
  if (ch->cs_len) {
    if (*len == 0 && ch->cs_cap >= *cap) {
      /* swap buffers: no copy */
      unsigned char *t = *buf;
      size_t tc = *cap;
      *buf = ch->cs;
      *cap = ch->cs_cap;
      *len = ch->cs_len;
      ch->cs = t;
      ch->cs_cap = tc;
      ch->cs_len = 0;
      moved = 1;
    } else {
      size_t need = *len + ch->cs_len;
      if (need > *cap) {
        size_t nc = *cap ? *cap : 65536;
        while (nc < need)
          nc *= 2;
        unsigned char *nb = realloc(*buf, nc);
        if (nb) {
          *buf = nb;
          *cap = nc;
        }
      }
      if (need <= *cap) {
        memcpy(*buf + *len, ch->cs, ch->cs_len);
        *len = need;
        ch->cs_len = 0;
        moved = 1;
      }
    }
    set_events(ch);
  }
  *client_gone = ch->client_closed;
  ReleaseSRWLockExclusive(&ch->lock);
  return moved;
}

int __bx_chan_put(bx_chan *ch, const void *p, size_t n) {
  int r = 0;
  AcquireSRWLockExclusive(&ch->lock);
  if (ch->client_closed || ch->server_closed) {
    r = -1;
    goto out;
  }
  if (ch->sc_pos && ch->sc_pos == ch->sc_len)
    ch->sc_pos = ch->sc_len = 0;
  if (ch->sc_len + n > ch->sc_cap && ch->sc_pos > ch->sc_cap / 2) {
    memmove(ch->sc, ch->sc + ch->sc_pos, ch->sc_len - ch->sc_pos);
    ch->sc_len -= ch->sc_pos;
    ch->sc_pos = 0;
  }
  if (ch->sc_len - ch->sc_pos + n > BX_SC_MAX) {
    r = -1;
    goto out;
  }
  if (ch->sc_len + n > ch->sc_cap) {
    size_t nc = ch->sc_cap ? ch->sc_cap : 16384;
    while (nc < ch->sc_len + n)
      nc *= 2;
    unsigned char *nb = realloc(ch->sc, nc);
    if (!nb) {
      r = -1;
      goto out;
    }
    ch->sc = nb;
    ch->sc_cap = nc;
  }
  memcpy(ch->sc + ch->sc_len, p, n);
  ch->sc_len += n;
  set_events(ch);
out:
  ReleaseSRWLockExclusive(&ch->lock);
  return r;
}

size_t __bx_chan_backlog(bx_chan *ch) {
  AcquireSRWLockExclusive(&ch->lock);
  size_t n = ch->sc_len - ch->sc_pos;
  ReleaseSRWLockExclusive(&ch->lock);
  return n;
}

void __bx_chan_close(bx_chan *ch) {
  AcquireSRWLockExclusive(&ch->lock);
  ch->server_closed = 1;
  set_events(ch);
  ReleaseSRWLockExclusive(&ch->lock);
  chan_unref(ch);
}

/* The client end is finished although its fd is still open (bx_share.c). The
 * caller holds that fd, so ch is alive. */
void __bx_chan_hangup(bx_chan *ch) {
  AcquireSRWLockExclusive(&ch->lock);
  ch->client_closed = 1;
  ReleaseSRWLockExclusive(&ch->lock);
  SetEvent(__bx_wake);
}

/* ---- activation ---- */

/* "/tmp/.X11-unix/X<n>" -> n, else -1 */
static int display_number(const char *path) {
  static const char pre[] = "/tmp/.X11-unix/X";
  if (strncmp(path, pre, sizeof pre - 1) != 0)
    return -1;
  const char *s = path + sizeof pre - 1;
  if (!*s)
    return -1;
  long n = 0;
  for (; *s; s++) {
    if (*s < '0' || *s > '9' || n > 100000)
      return -1;
    n = n * 10 + (*s - '0');
  }
  return (int)n;
}

static int bx_connect(const char *path, int abstract_ns) {
  int display = display_number(path);
  const char *mode = getenv("ANDOC_BX");
  if (display < 0 || (mode && !strcmp(mode, "0"))) {
    errno = ENOENT;
    return -1;
  }
  if (mode && !strcmp(mode, "shared")) {
    int s = abstract_ns ? -2 : __bx_share_connect(path, display);
    if (s == -2)
      errno = ENOENT;   /* the normal way */
    if (s != -1)
      return s;
  } else if (!abstract_ns) {
    /* a server that listens on a real (emulated) AF_UNIX socket at that path
     * wins; a file left behind by one that crashed does not */
    px_wchar *w = __px_path_w(path);
    int real = w && __px_is_unix_socket_file(w);
    free(w);
    if (real) {
      int s = __bx_share_join(path);
      if (s == -2)
        errno = ENOENT;
      if (s != -1)
        return s;
    }
  }
  int fd;
  bx_chan *ch = __bx_chan_new(&fd);
  if (!ch)
    return -1;
  __bx_server_connect(ch);
  return fd;
}

__attribute__((constructor)) static void bx_init(void) {
  const char *d = getenv("DISPLAY");
  if (!d || !*d)
    setenv("DISPLAY", ":0", 1);
  __px_unix_set_connect_hook(bx_connect);
}
