/* libc_signal.c - in-process signals: signal/sigaction/raise, sigset functions,
 * a blocked mask, console control events (SIGINT, SIGQUIT, SIGHUP, SIGTERM) and
 * hardware exceptions (SIGSEGV, SIGFPE, SIGILL, SIGBUS, SIGTRAP) on Windows.
 * Signals from other processes are not delivered (kill() to another pid is
 * P-CORE's TerminateProcess emulation). */
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "libc_internal.h"

/* core_proc.c: terminate as killed by sig (the parent sees WIFSIGNALED). */
_Noreturn void __px_exit_signal(int sig);

static struct sigaction actions[NSIG];
static sigset_t blocked, pending;
static px_lock sig_lock;
static int sys_hooks_installed_ctrl, sys_hooks_installed_veh;
static stack_t alt_stack;

#ifdef __ANDOC_WINDOWS__
typedef int (*ctrl_fn)(unsigned int);
int SetConsoleCtrlHandler(ctrl_fn, int);
typedef struct {
  unsigned int code, flags;
  void *record;
  void *address;
  unsigned int nparams;
  unsigned long long info[15];
} px_exc_record;
typedef struct {
  px_exc_record *rec;
  void *ctx;
} px_exc_ptrs;
void *AddVectoredExceptionHandler(unsigned int first, int (*h)(px_exc_ptrs *));

static int ctrl_handler(unsigned int ev) {
  int sig;
  switch (ev) {
    case 0: sig = SIGINT; break;
    case 1: sig = SIGQUIT; break;
    case 2: sig = SIGHUP; break;
    case 5: case 6: sig = SIGTERM; break;
    default: return 0;
  }
  if (actions[sig].sa_handler == SIG_DFL) return 0; /* default: let the system terminate us */
  raise(sig);
  return 1;
}

static int veh(px_exc_ptrs *p) {
  int sig = 0;
  switch (p->rec->code) {
    case 0xC0000005: case 0xC0000006: case 0xC00000FD: sig = SIGSEGV; break;
    case 0xC000001D: case 0xC0000096: sig = SIGILL; break;
    case 0xC0000094: case 0xC0000095: case 0xC000008D: case 0xC000008E: case 0xC000008F:
    case 0xC0000090: case 0xC0000091: case 0xC0000092: case 0xC0000093: sig = SIGFPE; break;
    case 0x80000002: sig = SIGBUS; break;
    case 0x80000003: case 0x80000004: sig = SIGTRAP; break;
    default: return 0;
  }
  if (actions[sig].sa_handler == SIG_DFL || actions[sig].sa_handler == SIG_IGN) return 0;
  /* run the handler; if it returns, resume (which re-executes the faulting instruction) */
  blocked.__bits[0] &= ~(1ul << (sig - 1));
  raise(sig);
  return -1;
}
static void install_ctrl(void) {
  if (!sys_hooks_installed_ctrl) {
    sys_hooks_installed_ctrl = 1;
    SetConsoleCtrlHandler(ctrl_handler, 1);
  }
}
static void install_veh(void) {
  if (!sys_hooks_installed_veh) {
    sys_hooks_installed_veh = 1;
    AddVectoredExceptionHandler(1, veh);
  }
}
#else
static void install_ctrl(void) {}
static void install_veh(void) {}
#endif

static void install_hooks(int sig) {
  switch (sig) {
    case SIGINT: case SIGQUIT: case SIGHUP: case SIGTERM: install_ctrl(); break;
    case SIGSEGV: case SIGFPE: case SIGILL: case SIGBUS: case SIGTRAP: install_veh(); break;
  }
}

#define BIT(sig) (1ul << ((sig) - 1))
#define VALID(sig) ((sig) >= 1 && (sig) < NSIG)

int sigemptyset(sigset_t *s) {
  s->__bits[0] = 0;
  return 0;
}
int sigfillset(sigset_t *s) {
  s->__bits[0] = ~0ul;
  return 0;
}
int sigaddset(sigset_t *s, int sig) {
  if (!VALID(sig)) {
    errno = EINVAL;
    return -1;
  }
  s->__bits[0] |= BIT(sig);
  return 0;
}
int sigdelset(sigset_t *s, int sig) {
  if (!VALID(sig)) {
    errno = EINVAL;
    return -1;
  }
  s->__bits[0] &= ~BIT(sig);
  return 0;
}
int sigismember(const sigset_t *s, int sig) {
  if (!VALID(sig)) {
    errno = EINVAL;
    return -1;
  }
  return (s->__bits[0] & BIT(sig)) != 0;
}
int sigisemptyset(const sigset_t *s) { return s->__bits[0] == 0; }

static void deliver(int sig);

int sigaction(int sig, const struct sigaction *restrict act, struct sigaction *restrict old) {
  if (!VALID(sig) || (act && (sig == SIGKILL || sig == SIGSTOP))) {
    errno = EINVAL;
    return -1;
  }
  __lc_lock(&sig_lock);
  if (old) *old = actions[sig];
  if (act) {
    actions[sig] = *act;
    if (act->sa_handler != SIG_DFL && act->sa_handler != SIG_IGN) install_hooks(sig);
  }
  __lc_unlock(&sig_lock);
  return 0;
}

__sighandler_t signal(int sig, __sighandler_t h) {
  struct sigaction sa, old;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = h;
  sa.sa_flags = SA_RESTART;
  if (sigaction(sig, &sa, &old) < 0) return SIG_ERR;
  return old.sa_handler;
}
__sighandler_t sysv_signal(int sig, __sighandler_t h) { return signal(sig, h); }
__sighandler_t bsd_signal(int sig, __sighandler_t h) { return signal(sig, h); }
int siginterrupt(int sig, int flag) {
  (void)sig;
  (void)flag;
  return 0;
}

int sigprocmask(int how, const sigset_t *restrict set, sigset_t *restrict old) {
  __lc_lock(&sig_lock);
  if (old) *old = blocked;
  if (set) {
    unsigned long m = set->__bits[0] & ~(BIT(SIGKILL) | BIT(SIGSTOP));
    switch (how) {
      case SIG_BLOCK: blocked.__bits[0] |= m; break;
      case SIG_UNBLOCK: blocked.__bits[0] &= ~m; break;
      case SIG_SETMASK: blocked.__bits[0] = m; break;
      default:
        __lc_unlock(&sig_lock);
        errno = EINVAL;
        return -1;
    }
  }
  unsigned long ready = pending.__bits[0] & ~blocked.__bits[0];
  __lc_unlock(&sig_lock);
  /* newly unblocked pending signals are delivered now */
  while (ready) {
    int sig = __builtin_ctzl(ready) + 1;
    ready &= ready - 1;
    __lc_lock(&sig_lock);
    pending.__bits[0] &= ~BIT(sig);
    __lc_unlock(&sig_lock);
    deliver(sig);
  }
  return 0;
}
int sigpending(sigset_t *s) {
  *s = pending;
  return 0;
}
int sigaltstack(const stack_t *ss, stack_t *old) {
  if (old) *old = alt_stack;
  if (ss) alt_stack = *ss;
  return 0;
}

static void default_action(int sig) {
  switch (sig) {
    case SIGCHLD: case SIGURG: case SIGWINCH: case SIGCONT: case SIGSTOP: case SIGTSTP:
    case SIGTTIN: case SIGTTOU:
      return;
  }
  __px_exit_signal(sig);
}

static void deliver(int sig) {
  struct sigaction sa;
  __lc_lock(&sig_lock);
  sa = actions[sig];
  if (sa.sa_handler == SIG_IGN) {
    __lc_unlock(&sig_lock);
    return;
  }
  if (sa.sa_handler == SIG_DFL) {
    __lc_unlock(&sig_lock);
    default_action(sig);
    return;
  }
  if (sa.sa_flags & SA_RESETHAND) memset(&actions[sig], 0, sizeof actions[sig]);
  sigset_t saved = blocked;
  blocked.__bits[0] |= sa.sa_mask.__bits[0];
  if (!(sa.sa_flags & SA_NODEFER)) blocked.__bits[0] |= BIT(sig);
  __lc_unlock(&sig_lock);
  if (sa.sa_flags & SA_SIGINFO) {
    siginfo_t si;
    memset(&si, 0, sizeof si);
    si.si_signo = sig;
    si.si_code = SI_TKILL;
    sa.sa_sigaction(sig, &si, NULL);
  } else
    sa.sa_handler(sig);
  __lc_lock(&sig_lock);
  blocked = saved;
  __lc_unlock(&sig_lock);
}

int raise(int sig) {
  if (sig == 0) return 0;
  if (!VALID(sig)) {
    errno = EINVAL;
    return -1;
  }
  __lc_lock(&sig_lock);
  if (blocked.__bits[0] & BIT(sig) && sig != SIGKILL && sig != SIGSTOP) {
    pending.__bits[0] |= BIT(sig);
    __lc_unlock(&sig_lock);
    return 0;
  }
  __lc_unlock(&sig_lock);
  if (sig == SIGKILL) __px_exit_signal(SIGKILL);
  deliver(sig);
  return 0;
}

int sigsuspend(const sigset_t *mask) {
  (void)mask;
  errno = EINTR;
  return -1;
}
int sigwait(const sigset_t *set, int *sig) {
  for (;;) {
    __lc_lock(&sig_lock);
    unsigned long ready = pending.__bits[0] & set->__bits[0];
    if (ready) {
      int s = __builtin_ctzl(ready) + 1;
      pending.__bits[0] &= ~BIT(s);
      __lc_unlock(&sig_lock);
      *sig = s;
      return 0;
    }
    __lc_unlock(&sig_lock);
    __lc_sys_yield();
  }
}

void psignal(int sig, const char *s) {
  if (s && *s) fprintf(stderr, "%s: %s\n", s, strsignal(sig));
  else fprintf(stderr, "%s\n", strsignal(sig));
}
void psiginfo(const siginfo_t *si, const char *s) { psignal(si->si_signo, s); }

void siglongjmp(sigjmp_buf env, int val) { longjmp(env, val); }
