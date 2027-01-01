/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/*
 * sig_fd.c - signalfd: a PX_FD_OTHER description whose read() takes pending
 * signals of its mask (thread-directed ones of the reading thread first, then
 * process-directed ones) as struct signalfd_siginfo records, and whose poll
 * readiness is "one of them is pending". Each signalfd has a manual-reset
 * event that the signal core keeps signalled while a signal of its mask is
 * pending anywhere in the process (__px_sig_sfd_update), which is what poll
 * and select wait on.
 */
#include <signal.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/signalfd.h>
#include "sig_internal.h"

#define PX_POLLIN 0x001

typedef struct px_sfd {
  struct px_sfd *next;
  px_sigbits mask;
  HANDLE ev;
  int ev_on;
} px_sfd;

static px_sfd *sfds;   /* under the signal lock */

/* signal lock held: pp = process pending, tp = union of the threads' pending */
void __px_sig_sfd_update(px_sigbits pp, px_sigbits tp) {
  for (px_sfd *s = sfds; s; s = s->next) {
    int on = ((pp | tp) & s->mask) != 0;
    if (on != s->ev_on) {
      s->ev_on = on;
      if (on)
        SetEvent(s->ev);
      else
        ResetEvent(s->ev);
    }
  }
}

int __px_sig_take(px_sigthr *t, px_sigbits among, siginfo_t *si);

static void to_ssi(const siginfo_t *si, struct signalfd_siginfo *o) {
  memset(o, 0, sizeof *o);
  o->ssi_signo = (uint32_t)si->si_signo;
  o->ssi_errno = si->si_errno;
  o->ssi_code = si->si_code;
  o->ssi_pid = (uint32_t)si->si_pid;
  o->ssi_uid = si->si_uid;
  o->ssi_int = si->si_value.sival_int;
  o->ssi_ptr = (uint64_t)(uintptr_t)si->si_value.sival_ptr;
  if (si->si_signo == SIGCHLD)
    o->ssi_status = si->si_status;
  if (si->si_code == SI_TIMER) {
    o->ssi_tid = (uint32_t)si->si_timerid;
    o->ssi_overrun = (uint32_t)si->si_overrun;
  }
  if (si->si_signo == SIGSEGV || si->si_signo == SIGBUS || si->si_signo == SIGFPE || si->si_signo == SIGILL)
    o->ssi_addr = (uint64_t)(uintptr_t)si->si_addr;
}

static long sfd_read(px_file *f, void *buf, size_t n) {
  px_sfd *s = f->priv;
  if (n < sizeof(struct signalfd_siginfo)) {
    errno = EINVAL;
    return -1;
  }
  px_sigthr *t = __px_sig_self();
  if (!t) {
    errno = ENOMEM;
    return -1;
  }
  size_t got = 0;
  long r;
  __px_sig_nointr++;
  for (;;) {
    while (got + sizeof(struct signalfd_siginfo) <= n) {
      siginfo_t si;
      __px_sig_L();
      int sig = __px_sig_take(t, s->mask, &si);
      __px_sig_U();
      if (!sig)
        break;
      to_ssi(&si, (struct signalfd_siginfo *)((char *)buf + got));
      got += sizeof(struct signalfd_siginfo);
    }
    if (got) {
      r = (long)got;
      break;
    }
    if (f->flags & O_NONBLOCK) {
      errno = EAGAIN;
      r = -1;
      break;
    }
    HANDLE hs[2] = {s->ev, __px_sig_event()};
    DWORD w = WaitForMultipleObjects(2, hs, FALSE, 1000);
    if (w == WAIT_OBJECT_0 + 1 && __px_sig_check() == 2) {
      errno = EINTR;
      r = -1;
      break;
    }
  }
  __px_sig_nointr--;
  return r;
}

static int sfd_poll(px_file *f, int events, HANDLE *wh) {
  px_sfd *s = f->priv;
  px_sigthr *t = __px_sig_self();
  __px_sig_L();
  px_sigbits p = __px_sig_proc_pending | (t ? t->pending : 0);
  __px_sig_U();
  if (wh)
    *wh = s->ev;
  return (p & s->mask) ? (events & PX_POLLIN) : 0;
}

static int sfd_close(px_file *f) {
  px_sfd *s = f->priv;
  __px_sig_L();
  for (px_sfd **pp = &sfds; *pp; pp = &(*pp)->next) {
    if (*pp == s) {
      *pp = s->next;
      break;
    }
  }
  __px_sig_U();
  CloseHandle(s->ev);
  free(s);
  f->priv = NULL;
  return 0;
}

static const px_fdops sfd_ops = {.read = sfd_read, .close = sfd_close, .poll = sfd_poll};

int signalfd(int fd, const sigset_t *mask, int flags) {
  if ((flags & ~(SFD_CLOEXEC | SFD_NONBLOCK)) || !mask) {
    errno = EINVAL;
    return -1;
  }
  px_sigbits m = mask->__val[0] & ~PX_UNBLOCKABLE;
  if (fd != -1) {
    px_file *f = __px_fd_get(fd);
    if (!f)
      return -1;
    if (f->ops != &sfd_ops) {
      __px_fdesc_unref(f);
      errno = EINVAL;
      return -1;
    }
    px_sfd *s = f->priv;
    __px_sig_L();
    s->mask = m;
    __px_sig_update_events();
    __px_sig_U();
    __px_fdesc_unref(f);
    return fd;
  }
  px_sfd *s = calloc(1, sizeof *s);
  if (!s) {
    errno = ENOMEM;
    return -1;
  }
  s->mask = m;
  s->ev = CreateEventW(NULL, TRUE, FALSE, NULL);
  px_file *f = s->ev ? __px_fdesc_new(PX_FD_OTHER, INVALID_HANDLE_VALUE, O_RDONLY | (flags & SFD_NONBLOCK)) : NULL;
  if (!f) {
    if (s->ev)
      CloseHandle(s->ev);
    free(s);
    errno = ENOMEM;
    return -1;
  }
  f->ops = &sfd_ops;
  f->priv = s;
  __px_sig_start_thread();   /* signals from other processes must pend */
  __px_sig_L();
  s->next = sfds;
  sfds = s;
  __px_sig_update_events();
  __px_sig_U();
  int r = __px_fd_install(f, 0, (flags & SFD_CLOEXEC) != 0);
  if (r < 0)
    __px_fdesc_unref(f);
  return r;
}
