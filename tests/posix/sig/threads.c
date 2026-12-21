/* pthread_kill reaches the thread it names (busy or blocked), sigwait in a
 * dedicated thread collects process signals blocked everywhere, a new
 * thread inherits its creator's mask, pthread_sigmask is per thread,
 * sigtimedwait times out, sigwaitinfo carries sigqueue's value. */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sig_check.h"

static volatile pthread_t who[16];
static volatile int nwho;
static volatile int stop;
static void rec(int s) {
  (void)s;
  who[nwho++] = pthread_self();
}

static void *busy(void *a) {
  (void)a;
  volatile unsigned long x = 0;
  while (!stop)
    x++;
  return NULL;
}
static void *sleeper(void *a) {
  (void)a;
  while (!stop) {
    struct timespec ts = {0, 20000000};
    nanosleep(&ts, NULL);
  }
  return NULL;
}

static volatile int waited[8], nwaited, inherit_blocked;
static void *waiter(void *a) {
  sigset_t *set = a;
  for (int i = 0; i < 3; i++) {
    int s = 0;
    if (sigwait(set, &s) == 0)
      waited[nwaited++] = s;
  }
  return NULL;
}
static void *check_inherit(void *a) {
  (void)a;
  sigset_t cur;
  pthread_sigmask(SIG_BLOCK, NULL, &cur);
  inherit_blocked = sigismember(&cur, SIGUSR2);
  return NULL;
}

static void wait_for(volatile int *v, int n) {
  for (int i = 0; i < 5000 && *v < n; i++)
    usleep(1000);
}

int main(void) {
  signal(SIGUSR1, rec);
  pthread_t b, s;
  pthread_create(&b, NULL, busy, NULL);
  pthread_create(&s, NULL, sleeper, NULL);
  usleep(20000);
  CHECK(pthread_kill(b, SIGUSR1) == 0, "pthread_kill busy");
  wait_for(&nwho, 1);
  CHECK(nwho == 1 && pthread_equal(who[0], b), "handler ran in the busy thread");
  CHECK(pthread_kill(s, SIGUSR1) == 0, "pthread_kill sleeper");
  wait_for(&nwho, 2);
  CHECK(nwho == 2 && pthread_equal(who[1], s), "handler ran in the sleeping thread");
  CHECK(pthread_kill(b, 0) == 0, "pthread_kill 0");
  CHECK(pthread_kill(b, 99) == EINVAL, "pthread_kill invalid");
  stop = 1;
  pthread_join(b, NULL);
  pthread_join(s, NULL);

  /* masks are per thread and inherited */
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGUSR2);
  sigaddset(&set, SIGTERM);
  sigaddset(&set, SIGRTMIN);
  pthread_sigmask(SIG_BLOCK, &set, NULL);
  pthread_t c;
  pthread_create(&c, NULL, check_inherit, NULL);
  pthread_join(c, NULL);
  CHECK(inherit_blocked == 1, "mask inherited by a new thread");

  /* sigwait thread: the signals are blocked in every thread */
  pthread_t w;
  pthread_create(&w, NULL, waiter, &set);
  usleep(20000);
  kill(getpid(), SIGUSR2);
  wait_for(&nwaited, 1);
  kill(getpid(), SIGTERM);
  wait_for(&nwaited, 2);
  union sigval v;
  v.sival_int = 5;
  sigqueue(getpid(), SIGRTMIN, v);
  pthread_join(w, NULL);
  CHECK(nwaited == 3 && waited[0] == SIGUSR2 && waited[1] == SIGTERM && waited[2] == SIGRTMIN, "sigwait");

  /* sigwaitinfo / sigtimedwait in this thread */
  sigqueue(getpid(), SIGRTMIN, v);
  sigqueue(getpid(), SIGRTMIN, v);
  siginfo_t si;
  CHECK(sigwaitinfo(&set, &si) == SIGRTMIN && si.si_value.sival_int == 5 && si.si_code == SI_QUEUE,
        "sigwaitinfo value");
  CHECK(sigwaitinfo(&set, &si) == SIGRTMIN, "real-time signals queue");
  struct timespec ts = {0, 50000000};
  CHECK(sigtimedwait(&set, &si, &ts) == -1 && errno == EAGAIN, "sigtimedwait timeout");
  raise(SIGUSR2);
  sigset_t p;
  sigpending(&p);
  CHECK(sigismember(&p, SIGUSR2) == 1, "pending in this thread");
  CHECK(sigtimedwait(&set, &si, &ts) == SIGUSR2, "sigtimedwait takes it");
  DONE();
}
