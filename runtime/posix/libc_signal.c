/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_signal.c - the library side of signals: sigset_t operations, signal()
 * and the older interfaces built on sigaction (bsd_signal, sysv_signal,
 * sigset, sighold, sigrelse, sigignore), psignal/psiginfo, sig2str/str2sig.
 * Delivery, masks and sigaction are in sig_core.c. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "libc_internal.h"

#define WORD(sig) (((sig) - 1) / (8 * (int)sizeof(unsigned long)))
#define BIT(sig) (1ul << (((sig) - 1) % (8 * (int)sizeof(unsigned long))))
#define VALID(sig) ((sig) >= 1 && (sig) < NSIG)
#define NWORDS ((int)(sizeof(sigset_t) / sizeof(unsigned long)))

int sigemptyset(sigset_t *s) {
  memset(s, 0, sizeof *s);
  return 0;
}
int sigfillset(sigset_t *s) {
  memset(s, 0, sizeof *s);
  s->__val[0] = ~0ul;   /* signals 1-64 */
  return 0;
}
int sigaddset(sigset_t *s, int sig) {
  if (!VALID(sig)) {
    errno = EINVAL;
    return -1;
  }
  s->__val[WORD(sig)] |= BIT(sig);
  return 0;
}
int sigdelset(sigset_t *s, int sig) {
  if (!VALID(sig)) {
    errno = EINVAL;
    return -1;
  }
  s->__val[WORD(sig)] &= ~BIT(sig);
  return 0;
}
int sigismember(const sigset_t *s, int sig) {
  if (!VALID(sig)) {
    errno = EINVAL;
    return -1;
  }
  return (s->__val[WORD(sig)] & BIT(sig)) != 0;
}
int sigisemptyset(const sigset_t *s) {
  for (int i = 0; i < NWORDS; i++)
    if (s->__val[i])
      return 0;
  return 1;
}
int sigandset(sigset_t *d, const sigset_t *a, const sigset_t *b) {
  for (int i = 0; i < NWORDS; i++)
    d->__val[i] = a->__val[i] & b->__val[i];
  return 0;
}
int sigorset(sigset_t *d, const sigset_t *a, const sigset_t *b) {
  for (int i = 0; i < NWORDS; i++)
    d->__val[i] = a->__val[i] | b->__val[i];
  return 0;
}

int __libc_current_sigrtmin(void) { return SIGRTMIN; }
int __libc_current_sigrtmax(void) { return SIGRTMAX; }

static __sighandler_t set_handler(int sig, __sighandler_t h, int flags) {
  struct sigaction sa, old;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = h;
  sa.sa_flags = flags;
  if (sigaction(sig, &sa, &old) < 0)
    return SIG_ERR;
  return old.sa_handler;
}

/* glibc semantics: BSD-style (handler stays installed, SA_RESTART) */
__sighandler_t signal(int sig, __sighandler_t h) { return set_handler(sig, h, SA_RESTART); }
__sighandler_t bsd_signal(int sig, __sighandler_t h) { return set_handler(sig, h, SA_RESTART); }
/* System V: one-shot, no restart, the signal is not blocked in its handler */
__sighandler_t sysv_signal(int sig, __sighandler_t h) {
  return set_handler(sig, h, (int)(SA_RESETHAND | SA_NODEFER));
}

__sighandler_t sigset(int sig, __sighandler_t h) {
  sigset_t s, old;
  sigemptyset(&s);
  if (sigaddset(&s, sig) < 0)
    return SIG_ERR;
  if (h == SIG_HOLD) {
    struct sigaction cur;
    if (sigaction(sig, NULL, &cur) < 0)
      return SIG_ERR;
    sigprocmask(SIG_BLOCK, &s, &old);
    return sigismember(&old, sig) ? SIG_HOLD : cur.sa_handler;
  }
  __sighandler_t prev = set_handler(sig, h, 0);
  if (prev == SIG_ERR)
    return SIG_ERR;
  sigprocmask(SIG_UNBLOCK, &s, &old);
  return sigismember(&old, sig) ? SIG_HOLD : prev;
}

static int mask_one(int how, int sig) {
  sigset_t s;
  sigemptyset(&s);
  if (sigaddset(&s, sig) < 0)
    return -1;
  return sigprocmask(how, &s, NULL);
}
int sighold(int sig) { return mask_one(SIG_BLOCK, sig); }
int sigrelse(int sig) { return mask_one(SIG_UNBLOCK, sig); }
int sigignore(int sig) { return set_handler(sig, SIG_IGN, 0) == SIG_ERR ? -1 : 0; }

void psignal(int sig, const char *s) {
  if (s && *s)
    fprintf(stderr, "%s: %s\n", s, strsignal(sig));
  else
    fprintf(stderr, "%s\n", strsignal(sig));
}

void psiginfo(const siginfo_t *si, const char *s) {
  if (s && *s)
    fprintf(stderr, "%s: ", s);
  fprintf(stderr, "%s", strsignal(si->si_signo));
  if (si->si_code == SI_USER || si->si_code == SI_QUEUE || si->si_code == SI_TKILL)
    fprintf(stderr, " (Signal sent by %s() %d %u)", si->si_code == SI_QUEUE ? "sigqueue" :
            si->si_code == SI_TKILL ? "tkill" : "kill", (int)si->si_pid, (unsigned)si->si_uid);
  else if (si->si_signo == SIGSEGV || si->si_signo == SIGBUS || si->si_signo == SIGILL ||
           si->si_signo == SIGFPE)
    fprintf(stderr, " (%p)", si->si_addr);
  fputc('\n', stderr);
}

static const char *const abbrev[32] = {
  NULL, "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE", "KILL", "USR1", "SEGV", "USR2",
  "PIPE", "ALRM", "TERM", "STKFLT", "CHLD", "CONT", "STOP", "TSTP", "TTIN", "TTOU", "URG", "XCPU",
  "XFSZ", "VTALRM", "PROF", "WINCH", "POLL", "PWR", "SYS",
};

int sig2str(int sig, char *str) {
  if (sig >= 1 && sig < 32) {
    strcpy(str, abbrev[sig]);
    return 0;
  }
  if (sig == SIGRTMIN) {
    strcpy(str, "RTMIN");
    return 0;
  }
  if (sig == SIGRTMAX) {
    strcpy(str, "RTMAX");
    return 0;
  }
  if (sig > SIGRTMIN && sig < SIGRTMAX) {
    int mid = (SIGRTMIN + SIGRTMAX) / 2;
    if (sig <= mid)
      sprintf(str, "RTMIN+%d", sig - SIGRTMIN);
    else
      sprintf(str, "RTMAX-%d", SIGRTMAX - sig);
    return 0;
  }
  return -1;
}

int str2sig(const char *restrict str, int *restrict sig) {
  for (int i = 1; i < 32; i++) {
    if (!strcmp(str, abbrev[i])) {
      *sig = i;
      return 0;
    }
  }
  if (!strcmp(str, "IO")) {
    *sig = SIGIO;
    return 0;
  }
  if (!strcmp(str, "IOT")) {
    *sig = SIGABRT;
    return 0;
  }
  if (!strcmp(str, "CLD")) {
    *sig = SIGCHLD;
    return 0;
  }
  if (!strncmp(str, "RTMIN", 5) || !strncmp(str, "RTMAX", 5)) {
    int base = str[4] == 'N' ? SIGRTMIN : SIGRTMAX;
    const char *p = str + 5;
    int off = 0;
    if (*p == '+' || *p == '-') {
      int neg = *p == '-';
      p++;
      if (!*p)
        return -1;
      while (*p >= '0' && *p <= '9')
        off = off * 10 + (*p++ - '0');
      if (neg)
        off = -off;
    }
    if (*p)
      return -1;
    int s = base + off;
    if (s < SIGRTMIN || s > SIGRTMAX)
      return -1;
    *sig = s;
    return 0;
  }
  char *end;
  long n = strtol(str, &end, 10);
  if (*str && !*end && n >= 0 && n < NSIG) {
    *sig = (int)n;
    return 0;
  }
  return -1;
}
