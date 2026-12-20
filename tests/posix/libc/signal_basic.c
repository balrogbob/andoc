/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <setjmp.h>
#include <string.h>
static volatile int got, got2;
static void h(int s) { got = s; }
static void h2(int s) { got2 += s; }
static void hi(int s, siginfo_t *si, void *u) { got = s * 100; }
int main(void) {
  signal(SIGUSR1, h); raise(SIGUSR1); printf("%d\n", got);
  got = 0; signal(SIGTERM, SIG_IGN); raise(SIGTERM); printf("ign %d\n", got);
  { void (*old)(int) = signal(SIGUSR1, SIG_DFL); printf("old=%d\n", old == h); }
  { struct sigaction sa, old; memset(&sa, 0, sizeof sa); sa.sa_handler = h2; sigemptyset(&sa.sa_mask); sigaction(SIGUSR2, &sa, &old); printf("%d\n", old.sa_handler == SIG_DFL); raise(SIGUSR2); raise(SIGUSR2); printf("%d\n", got2);
    struct sigaction q; sigaction(SIGUSR2, NULL, &q); printf("%d\n", q.sa_handler == h2); }
  { struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = hi; sa.sa_flags = SA_SIGINFO; sigaction(SIGUSR1, &sa, NULL); got = 0; raise(SIGUSR1); printf("%d\n", got); }
  { sigset_t s, o, p; sigemptyset(&s); sigaddset(&s, SIGUSR2); printf("%d %d\n", sigismember(&s, SIGUSR2), sigismember(&s, SIGUSR1));
    got2 = 0; sigprocmask(SIG_BLOCK, &s, &o); raise(SIGUSR2); printf("blocked %d\n", got2); sigpending(&p); printf("pending %d\n", sigismember(&p, SIGUSR2));
    sigprocmask(SIG_UNBLOCK, &s, NULL); printf("delivered %d\n", got2 != 0); }
  { sigjmp_buf jb; volatile int n = 0; if (sigsetjmp(jb, 1) == 0) { n = 1; siglongjmp(jb, 5); } else n += 10; printf("%d\n", n); }
  { jmp_buf jb; volatile int k = 0; int r = setjmp(jb); if (r == 0) { k = 1; longjmp(jb, 3); } printf("%d %d\n", r, k); }
  printf("%d %d\n", raise(0) == 0, signal(65, h) == SIG_ERR);
  printf("%s\n", strsignal(SIGSEGV));
  printf("OK\n");
  return 0;
}
