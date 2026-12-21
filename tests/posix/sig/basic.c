/* posix-test: compare-host */
/* Handlers via raise, SA_SIGINFO fields, masks and pending signals,
 * SA_RESETHAND / SA_NODEFER, sigset_t / siginfo_t / struct sigaction layout. */
#define _GNU_SOURCE
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <setjmp.h>

static volatile int got, depth, maxdepth, order[8], norder, calls;
static siginfo_t last_si;
static int last_mask_has_self;

static void h(int s) { got = s; }
static void hinfo(int s, siginfo_t *si, void *uc) {
  last_si = *si;
  sigset_t cur;
  sigprocmask(SIG_BLOCK, NULL, &cur);
  last_mask_has_self = sigismember(&cur, s);
  (void)uc;
}
static void nest(int s) {
  depth++;
  if (depth > maxdepth) maxdepth = depth;
  if (++calls < 3) raise(s);
  depth--;
}
static void rec(int s) { order[norder++] = s; }

int main(void) {
  printf("sizes %zu %zu %zu %zu\n", sizeof(sigset_t), sizeof(siginfo_t), sizeof(struct sigaction), sizeof(stack_t));
  printf("offsets %zu %zu %zu %zu\n", offsetof(siginfo_t, si_pid), offsetof(siginfo_t, si_value),
         offsetof(siginfo_t, si_status), offsetof(siginfo_t, si_addr));
  printf("sa %zu %zu %zu\n", offsetof(struct sigaction, sa_mask), offsetof(struct sigaction, sa_flags),
         offsetof(struct sigaction, sa_restorer));
  printf("ucontext %zu %zu %zu\n", sizeof(ucontext_t), offsetof(ucontext_t, uc_mcontext), offsetof(ucontext_t, uc_sigmask));
  printf("flags %x %x %x %x %x\n", SA_RESTART, SA_SIGINFO, SA_NODEFER, SA_RESETHAND, SA_ONSTACK);

  signal(SIGUSR1, h);
  raise(SIGUSR1);
  printf("raise %d\n", got);

  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = hinfo;
  sa.sa_flags = SA_SIGINFO;
  sigaction(SIGUSR2, &sa, NULL);
  raise(SIGUSR2);
  printf("info signo=%d code=%d pid_ok=%d self_masked=%d\n", last_si.si_signo, last_si.si_code,
         last_si.si_pid == getpid(), last_mask_has_self);
  kill(getpid(), SIGUSR2);
  printf("kill signo=%d code=%d pid_ok=%d\n", last_si.si_signo, last_si.si_code, last_si.si_pid == getpid());
  union sigval v;
  v.sival_int = 42;
  sigqueue(getpid(), SIGUSR2, v);
  printf("queue code=%d value=%d\n", last_si.si_code, last_si.si_value.sival_int);

  /* blocked signals stay pending and are delivered on unblock, lowest first */
  sigset_t s, old, p;
  signal(SIGUSR1, rec);
  signal(SIGTERM, rec);
  signal(SIGHUP, rec);
  sigemptyset(&s);
  sigaddset(&s, SIGUSR1);
  sigaddset(&s, SIGTERM);
  sigaddset(&s, SIGHUP);
  sigprocmask(SIG_BLOCK, &s, &old);
  raise(SIGTERM);
  raise(SIGUSR1);
  raise(SIGHUP);
  raise(SIGUSR1);
  sigpending(&p);
  printf("pending %d %d %d %d n=%d\n", sigismember(&p, SIGUSR1), sigismember(&p, SIGTERM),
         sigismember(&p, SIGHUP), sigismember(&p, SIGUSR2), norder);
  sigprocmask(SIG_SETMASK, &old, NULL);
  /* (Linux runs them nested, highest first; the order is not specified) */
  printf("delivered n=%d sum=%d\n", norder, order[0] + order[1] + order[2]);

  /* SA_NODEFER allows nesting; without it the signal is deferred */
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = nest;
  sigaction(SIGUSR1, &sa, NULL);
  raise(SIGUSR1);
  printf("deferred depth %d\n", maxdepth);
  printf("deferred calls %d\n", calls);
  maxdepth = 0;
  calls = 0;
  sa.sa_flags = SA_NODEFER;
  sigaction(SIGUSR1, &sa, NULL);
  raise(SIGUSR1);
  printf("nodefer depth %d\n", maxdepth);

  /* SA_RESETHAND */
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = h;
  sa.sa_flags = SA_RESETHAND;
  sigaction(SIGUSR1, &sa, NULL);
  got = 0;
  raise(SIGUSR1);
  struct sigaction q;
  sigaction(SIGUSR1, NULL, &q);
  printf("resethand got=%d now_dfl=%d\n", got, q.sa_handler == SIG_DFL);

  /* SIG_IGN discards, sa_mask is applied in the handler */
  signal(SIGUSR2, SIG_IGN);
  raise(SIGUSR2);
  sigpending(&p);
  printf("ignored pending=%d\n", sigismember(&p, SIGUSR2));

  /* sigsetjmp(…, 1) restores the mask */
  sigjmp_buf jb;
  sigemptyset(&s);
  sigaddset(&s, SIGINT);
  if (sigsetjmp(jb, 1) == 0) {
    sigprocmask(SIG_BLOCK, &s, NULL);
    siglongjmp(jb, 1);
  }
  sigprocmask(SIG_BLOCK, NULL, &old);
  printf("siglongjmp restored=%d\n", !sigismember(&old, SIGINT));

  /* errors */
  printf("errors %d %d %d\n", sigaction(SIGKILL, &sa, NULL), sigaction(65, NULL, NULL), sigaddset(&s, 0));
  printf("strsignal %s\n", strsignal(SIGALRM));
  printf("OK\n");
  return 0;
}
