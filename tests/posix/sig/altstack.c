/* sigaltstack + SA_ONSTACK: a SIGSEGV from a stack overflow is handled on
 * the alternate stack (left with siglongjmp); an asynchronous signal with
 * SA_ONSTACK runs there too and sees SS_ONSTACK; sigaltstack errors. */
#include <errno.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "sig_check.h"

static sigjmp_buf jb;
static char *alt;
static volatile int on_alt, ss_onstack, overflowed;

static void on_segv(int s, siginfo_t *si, void *uc) {
  (void)s;
  (void)si;
  (void)uc;
  char here;
  on_alt = &here >= alt && &here < alt + SIGSTKSZ * 4;
  stack_t cur;
  sigaltstack(NULL, &cur);
  ss_onstack = (cur.ss_flags & SS_ONSTACK) != 0;
  overflowed = 1;
  siglongjmp(jb, 1);
}

static int recurse(volatile char *p, int n) {
  volatile char buf[48];
  buf[0] = (char)n;
  buf[47] = p ? p[0] : 0;
  return recurse(buf, n + 1) + buf[5];
}

static volatile int usr_on_alt, usr_done;
static void on_usr(int s) {
  (void)s;
  char here;
  usr_on_alt = &here >= alt && &here < alt + SIGSTKSZ * 4;
  usr_done = 1;
}

static pthread_t main_thread;
static void *killer(void *arg) {
  (void)arg;
  usleep(50000);
  pthread_kill(main_thread, SIGUSR1);
  return NULL;
}

static void *overflow_thread(void *arg) {
  (void)arg;
  stack_t ss;
  memset(&ss, 0, sizeof ss);
  ss.ss_sp = alt;
  ss.ss_size = SIGSTKSZ * 4;
  CHECK(sigaltstack(&ss, NULL) == 0, "sigaltstack");
  if (sigsetjmp(jb, 1) == 0)
    recurse(NULL, 0);
  return NULL;
}

int main(void) {
  alt = malloc(SIGSTKSZ * 4);
  stack_t ss, old;
  memset(&ss, 0, sizeof ss);
  ss.ss_sp = alt;
  ss.ss_size = 100;
  CHECK(sigaltstack(&ss, NULL) == -1 && errno == ENOMEM, "too small");
  ss.ss_flags = 77;
  ss.ss_size = SIGSTKSZ;
  CHECK(sigaltstack(&ss, NULL) == -1 && errno == EINVAL, "bad flags");
  CHECK(sigaltstack(NULL, &old) == 0 && (old.ss_flags & SS_DISABLE), "disabled at first");

  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = on_segv;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigaction(SIGSEGV, &sa, NULL);
  /* in a thread with its own (smallish) stack */
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 256 * 1024);
  pthread_t th;
  pthread_create(&th, &at, overflow_thread, NULL);
  pthread_join(th, NULL);
  CHECK(overflowed, "stack overflow caught");
  CHECK(on_alt, "handler on the alternate stack");
  CHECK(ss_onstack, "SS_ONSTACK reported in the handler");

  /* asynchronous signal with SA_ONSTACK in this thread */
  ss.ss_flags = 0;
  ss.ss_size = SIGSTKSZ * 4;
  CHECK(sigaltstack(&ss, NULL) == 0, "sigaltstack main");
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = on_usr;
  sa.sa_flags = SA_ONSTACK;
  sigaction(SIGUSR1, &sa, NULL);
  raise(SIGUSR1);
  CHECK(usr_done && !usr_on_alt, "raise runs on the current stack");
  usr_done = 0;
  main_thread = pthread_self();
  pthread_t k;
  pthread_create(&k, NULL, killer, NULL);
  for (volatile long i = 0; !usr_done && i < 4000000000l; i++)
    ;
  pthread_join(k, NULL);
  CHECK(usr_done && usr_on_alt, "asynchronous handler on the alternate stack");
  DONE();
}
