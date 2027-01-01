/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* net_poll.c - poll, ppoll, select, pselect and eventfd.
 *
 * Readiness is asked of each fd's kind: files, directories and NUL are always
 * ready; pipes are checked with PeekNamedPipe (they have no wait handle, so
 * waiting with a pipe in the set re-checks in slices of 1..16 ms); console
 * input looks at the queued input records; sockets and other kinds supply
 * f->ops->poll, which may also give a handle that is signalled when readiness
 * may have changed. The wait is a WaitForMultipleObjects over those handles
 * and the signal event, so a signal handler that runs ends the wait with
 * EINTR (any handler, SA_RESTART or not, as on Linux). */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/eventfd.h>
#include "net_priv.h"

#define IN_BITS (POLLIN | POLLRDNORM)
#define OUT_BITS (POLLOUT | POLLWRNORM)

/* ---- console input readiness (used when the tty layer sets no ops->poll) ---- */

typedef BOOL (*console_input_fn)(HANDLE, void *, DWORD, DWORD *);

/* INPUT_RECORD is 20 bytes: WORD EventType; KEY_EVENT_RECORD at offset 4
 * {BOOL down; WORD repeat, vk, vsc; WCHAR ch; DWORD ctrl}. */
static int console_ready(px_file *f, HANDLE *wh, int *slice) {
  static console_input_fn peek, rd;
  if (!peek) {
    HMODULE k = GetModuleHandleW(u"kernel32.dll");
    rd = (console_input_fn)GetProcAddress(k, "ReadConsoleInputW");
    peek = (console_input_fn)GetProcAddress(k, "PeekConsoleInputW");
  }
  if (f->inlen > f->inpos)
    return 1;
  if (!peek || !rd)
    return 1;
  DWORD mode = 0;
  GetConsoleMode(f->h, &mode);
  int line = (mode & ENABLE_LINE_INPUT) != 0;
  unsigned char rec[20 * 64];
  DWORD n = 0;
  if (!peek(f->h, rec, 64, &n))
    return 1;
  /* drop leading records that can never produce a character */
  DWORD lead = 0;
  int ready = 0;
  for (DWORD i = 0; i < n; i++) {
    unsigned char *r = rec + 20 * i;
    unsigned short type = *(unsigned short *)r;
    int down = *(int *)(r + 4);
    unsigned short ch = *(unsigned short *)(r + 14);
    int is_char = type == 1 && down && ch != 0;
    if (!is_char) {
      if (lead == i)
        lead++;
      continue;
    }
    if (!line || ch == '\r' || ch == '\n')
      ready = 1;
  }
  if (lead) {
    DWORD got;
    rd(f->h, rec, lead, &got);
    n -= lead;
  }
  if (!ready && n > 0)
    *slice = 1;   /* the handle stays signalled while records are queued */
  else if (!ready)
    *wh = f->h;
  return ready;
}

/* ---- one fd ---- */

static int ready_one(px_file *f, int events, HANDLE *wh, int *slice) {
  int rev = 0;
  *wh = NULL;
  if (f->ops && f->ops->poll) {
    rev = f->ops->poll(f, events, wh);
    if (!*wh)
      *slice = 1;
    return rev & (events | POLLERR | POLLHUP | POLLNVAL | POLLRDHUP | POLLPRI);
  }
  switch (f->kind) {
  case PX_FD_PIPE: {
    int acc = f->flags & O_ACCMODE;
    DWORD avail = 0;
    int is_read_end = 0, write_ok = 0;
    if (acc != O_WRONLY) {
      if (PeekNamedPipe(f->h, NULL, 0, NULL, &avail, NULL)) {
        is_read_end = 1;
        if (avail)
          rev |= events & IN_BITS;
      } else {
        DWORD e = GetLastError();
        if (e == 109 /*BROKEN_PIPE*/) {
          is_read_end = 1;
          rev |= POLLHUP | (events & IN_BITS);   /* EOF is readable */
        } else if (acc == O_RDONLY) {
          rev |= POLLERR;
        }
      }
    }
    if (acc == O_WRONLY || (acc == O_RDWR && !is_read_end))
      write_ok = 1;
    if (write_ok)
      rev |= events & OUT_BITS;
    *slice = 1;   /* no wait handle for pipes */
    break;
  }
  case PX_FD_CONSOLE:
    if (f->console_out) {
      rev |= events & OUT_BITS;
    } else {
      if (events & IN_BITS) {
        if (console_ready(f, wh, slice))
          rev |= events & IN_BITS;
      }
      if ((f->flags & O_ACCMODE) != O_RDONLY)
        rev |= events & OUT_BITS;
    }
    break;
  default:   /* files, directories, NUL, other kinds without ops */
    rev |= events & (IN_BITS | OUT_BITS);
    break;
  }
  return rev;
}

/* ---- poll ---- */

static int do_poll(struct pollfd *fds, nfds_t nfds, long timeout_ms) {
  px_file **fl = NULL;
  if (nfds > 0) {
    if (!fds) {
      errno = EFAULT;
      return -1;
    }
    fl = calloc(nfds, sizeof *fl);
    if (!fl) {
      errno = ENOMEM;
      return -1;
    }
  }
  int result = -1;
  /* look the descriptions up once; the references keep them alive */
  for (nfds_t i = 0; i < nfds; i++) {
    fds[i].revents = 0;
    if (fds[i].fd >= 0) {
      int saved = errno;
      fl[i] = __px_fd_get(fds[i].fd);
      errno = saved;
    }
  }
  unsigned long long deadline = timeout_ms >= 0 ? __px_now_ms() + (unsigned long long)timeout_ms : 0;
  long slice_ms = 1;
  for (;;) {
    HANDLE hs[64];
    int nh = 0, slice = 0, count = 0;
    for (nfds_t i = 0; i < nfds; i++) {
      if (fds[i].fd < 0) {
        fds[i].revents = 0;
        continue;
      }
      if (!fl[i]) {
        fds[i].revents = POLLNVAL;
        count++;
        continue;
      }
      HANDLE wh = NULL;
      int s2 = 0;
      int rev = ready_one(fl[i], fds[i].events, &wh, &s2);
      fds[i].revents = (short)rev;
      if (rev)
        count++;
      if (s2)
        slice = 1;
      if (wh) {
        if (nh < 63)
          hs[nh++] = wh;
        else
          slice = 1;
      }
    }
    if (count > 0) {
      result = count;
      break;
    }
    if (timeout_ms == 0) {
      result = 0;
      break;
    }
    long ms = -1;
    if (timeout_ms >= 0) {
      unsigned long long now = __px_now_ms();
      if (now >= deadline) {
        result = 0;
        break;
      }
      ms = (long)(deadline - now);
    }
    if (slice) {
      if (ms < 0 || ms > slice_ms)
        ms = slice_ms;
      if (slice_ms < 16)
        slice_ms *= 2;
    }
    int w = __px_wait_sig(hs, nh, ms, 0);
    if (w == -2)
      break;   /* EINTR */
    if (w >= 0)
      slice_ms = 1;
  }
  for (nfds_t i = 0; i < nfds; i++)
    if (fl[i])
      __px_fdesc_unref(fl[i]);
  free(fl);
  return result;
}

int poll(struct pollfd *fds, nfds_t nfds, int timeout) {
  return do_poll(fds, nfds, timeout < 0 ? -1 : timeout);
}

static long ts_to_ms(const struct timespec *ts) {
  if (ts->tv_sec < 0 || ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000L) {
    errno = EINVAL;
    return -2;
  }
  if (ts->tv_sec > 0x7ffffffL)
    return 0x7fffffff;
  return (long)(ts->tv_sec * 1000 + (ts->tv_nsec + 999999) / 1000000);
}

/* Applies mask for the duration of one wait: returns 0, or -1 with errno
 * EINTR when a signal the new mask unblocks was pending (its handler ran). */
static int mask_enter(const sigset_t *mask, sigset_t *old, int *applied) {
  *applied = 0;
  if (!mask)
    return 0;
  /* signals that are pending now and that the new mask lets through run their
   * handlers while the mask is installed: the call then fails with EINTR */
  sigset_t pend;
  int unblocked = 0;
  if (sigpending(&pend) == 0)
    for (int sig = 1; sig < 65 && !unblocked; sig++)
      if (sigismember(&pend, sig) == 1 && sigismember(mask, sig) != 1)
        unblocked = 1;
  if (pthread_sigmask(SIG_SETMASK, mask, old) != 0)
    return 0;
  *applied = 1;
  if (__px_sig_check() || unblocked) {
    pthread_sigmask(SIG_SETMASK, old, NULL);
    *applied = 0;
    errno = EINTR;
    return -1;
  }
  return 0;
}

int ppoll(struct pollfd *fds, nfds_t nfds, const struct timespec *timeout, const sigset_t *sigmask) {
  long ms = -1;
  if (timeout) {
    ms = ts_to_ms(timeout);
    if (ms == -2)
      return -1;
  }
  sigset_t old;
  int applied;
  if (mask_enter(sigmask, &old, &applied) < 0)
    return -1;
  int r = do_poll(fds, nfds, ms);
  if (applied) {
    int saved = errno;
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    errno = saved;
  }
  return r;
}

/* ---- select ---- */

static int do_select(int nfds, fd_set *rd, fd_set *wr, fd_set *ex, long ms, const sigset_t *mask) {
  if (nfds < 0 || nfds > FD_SETSIZE) {
    errno = EINVAL;
    return -1;
  }
  struct pollfd *pf = NULL;
  int n = 0;
  if (nfds > 0) {
    pf = calloc((size_t)nfds, sizeof *pf);
    if (!pf) {
      errno = ENOMEM;
      return -1;
    }
  }
  for (int fd = 0; fd < nfds; fd++) {
    int ev = 0;
    if (rd && FD_ISSET(fd, rd))
      ev |= POLLIN;
    if (wr && FD_ISSET(fd, wr))
      ev |= POLLOUT;
    if (ex && FD_ISSET(fd, ex))
      ev |= POLLPRI;
    if (ev) {
      pf[n].fd = fd;
      pf[n].events = (short)ev;
      n++;
    }
  }
  sigset_t old;
  int applied;
  if (mask_enter(mask, &old, &applied) < 0) {
    free(pf);
    return -1;
  }
  int r = do_poll(pf, (nfds_t)n, ms);
  if (applied) {
    int saved = errno;
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    errno = saved;
  }
  if (r < 0) {
    free(pf);
    return -1;
  }
  for (int i = 0; i < n; i++) {
    if (pf[i].revents & POLLNVAL) {
      free(pf);
      errno = EBADF;
      return -1;
    }
  }
  int count = 0;
  if (rd)
    FD_ZERO(rd);
  if (wr)
    FD_ZERO(wr);
  if (ex)
    FD_ZERO(ex);
  /* the caller's sets were overwritten: rebuild from the results */
  for (int i = 0; i < n; i++) {
    int fd = pf[i].fd, rev = pf[i].revents, ev = pf[i].events;
    if ((ev & POLLIN) && (rev & (POLLIN | POLLHUP | POLLERR)) && rd) {
      FD_SET(fd, rd);
      count++;
    }
    if ((ev & POLLOUT) && (rev & (POLLOUT | POLLERR)) && wr) {
      FD_SET(fd, wr);
      count++;
    }
    if ((ev & POLLPRI) && (rev & POLLPRI) && ex) {
      FD_SET(fd, ex);
      count++;
    }
  }
  free(pf);
  return count;
}

int select(int nfds, fd_set *restrict rd, fd_set *restrict wr, fd_set *restrict ex,
           struct timeval *restrict tv) {
  long ms = -1;
  if (tv) {
    if (tv->tv_sec < 0 || tv->tv_usec < 0 || tv->tv_usec >= 1000000) {
      errno = EINVAL;
      return -1;
    }
    ms = tv->tv_sec > 0x7ffffffL ? 0x7fffffff : (long)(tv->tv_sec * 1000 + (tv->tv_usec + 999) / 1000);
  }
  /* on EINTR the sets must stay untouched: do_select only writes them on success */
  unsigned long long t0 = __px_now_ms();
  int r = do_select(nfds, rd, wr, ex, ms, NULL);
  if (tv && r >= 0) {
    /* Linux updates the timeout with the time left */
    unsigned long long el = __px_now_ms() - t0;
    long left = ms > (long)el ? ms - (long)el : 0;
    tv->tv_sec = left / 1000;
    tv->tv_usec = (left % 1000) * 1000;
  }
  return r;
}

int pselect(int nfds, fd_set *restrict rd, fd_set *restrict wr, fd_set *restrict ex,
            const struct timespec *restrict ts, const sigset_t *restrict mask) {
  long ms = -1;
  if (ts) {
    ms = ts_to_ms(ts);
    if (ms == -2)
      return -1;
  }
  return do_select(nfds, rd, wr, ex, ms, mask);
}

/* ---- eventfd ---- */

typedef struct efd {
  SRWLOCK lk;
  unsigned long long cnt;
  int sem;
  HANDLE ev;     /* set while cnt > 0 */
  HANDLE room;   /* set while cnt < max (writers wait on it) */
} efd;

#define EFD_MAX 0xfffffffffffffffeull

static long efd_read(px_file *f, void *buf, size_t n) {
  efd *e = f->priv;
  if (n < 8) {
    errno = EINVAL;
    return -1;
  }
  for (;;) {
    AcquireSRWLockExclusive(&e->lk);
    if (e->cnt > 0) {
      unsigned long long v = e->sem ? 1 : e->cnt;
      e->cnt -= v;
      if (e->cnt == 0)
        ResetEvent(e->ev);
      SetEvent(e->room);
      ReleaseSRWLockExclusive(&e->lk);
      memcpy(buf, &v, 8);
      return 8;
    }
    ReleaseSRWLockExclusive(&e->lk);
    if (f->flags & O_NONBLOCK) {
      errno = EAGAIN;
      return -1;
    }
    int w = __px_wait_sig(&e->ev, 1, -1, 1);
    if (w == -2)
      return -1;
  }
}

static long efd_write(px_file *f, const void *buf, size_t n) {
  efd *e = f->priv;
  if (n < 8) {
    errno = EINVAL;
    return -1;
  }
  unsigned long long v;
  memcpy(&v, buf, 8);
  if (v == ~0ull) {
    errno = EINVAL;
    return -1;
  }
  for (;;) {
    AcquireSRWLockExclusive(&e->lk);
    if (v <= EFD_MAX - e->cnt) {
      e->cnt += v;
      if (e->cnt > 0)
        SetEvent(e->ev);
      ReleaseSRWLockExclusive(&e->lk);
      return 8;
    }
    ResetEvent(e->room);
    ReleaseSRWLockExclusive(&e->lk);
    if (f->flags & O_NONBLOCK) {
      errno = EAGAIN;
      return -1;
    }
    int w = __px_wait_sig(&e->room, 1, -1, 1);
    if (w == -2)
      return -1;
  }
}

static int efd_poll(px_file *f, int events, HANDLE *wh) {
  efd *e = f->priv;
  int rev = 0;
  AcquireSRWLockShared(&e->lk);
  if (e->cnt > 0)
    rev |= events & IN_BITS;
  if (e->cnt < EFD_MAX)
    rev |= events & OUT_BITS;
  ReleaseSRWLockShared(&e->lk);
  *wh = e->ev;
  if ((events & OUT_BITS) && !(rev & OUT_BITS))
    *wh = NULL;
  return rev;
}

static int efd_close(px_file *f) {
  efd *e = f->priv;
  if (e) {
    CloseHandle(e->ev);
    CloseHandle(e->room);
    free(e);
  }
  f->priv = NULL;
  return 0;
}

static const px_fdops efd_ops = {.read = efd_read, .write = efd_write, .close = efd_close, .poll = efd_poll};

int eventfd(unsigned int count, int flags) {
  if (flags & ~(EFD_SEMAPHORE | EFD_CLOEXEC | EFD_NONBLOCK)) {
    errno = EINVAL;
    return -1;
  }
  efd *e = calloc(1, sizeof *e);
  if (!e) {
    errno = ENOMEM;
    return -1;
  }
  e->ev = CreateEventW(NULL, TRUE, count > 0, NULL);
  e->room = CreateEventW(NULL, TRUE, TRUE, NULL);
  px_file *f = e->ev && e->room ? __px_fdesc_new(PX_FD_OTHER, INVALID_HANDLE_VALUE, O_RDWR | (flags & EFD_NONBLOCK))
                                : NULL;
  if (!f) {
    if (e->ev)
      CloseHandle(e->ev);
    if (e->room)
      CloseHandle(e->room);
    free(e);
    errno = ENOMEM;
    return -1;
  }
  e->cnt = count;
  e->sem = (flags & EFD_SEMAPHORE) != 0;
  f->ops = &efd_ops;
  f->priv = e;
  int fd = __px_fd_install(f, 0, (flags & EFD_CLOEXEC) != 0);
  if (fd < 0)
    __px_fdesc_unref(f);
  return fd;
}

int eventfd_read(int fd, eventfd_t *value) {
  return read(fd, value, 8) == 8 ? 0 : -1;
}

int eventfd_write(int fd, eventfd_t value) {
  return write(fd, &value, 8) == 8 ? 0 : -1;
}
