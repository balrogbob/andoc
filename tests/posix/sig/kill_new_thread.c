/* A signal sent to a thread right after pthread_create, before it has run,
 * is delivered once it starts. The thread makes no call that would look for
 * signals itself. Both thread- and process-directed signals. */
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sig_check.h"

static volatile sig_atomic_t got;
static volatile int wrong_thread;
static pthread_t target;

static void handler(int s) {
  (void)s;
  if (!pthread_equal(pthread_self(), target))
    wrong_thread = 1;
  got = 1;
}

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + t.tv_nsec / 1e9;
}

static void *spin(void *arg) {
  double end = now() + 3;
  while (!got && now() < end)
    ;
  return arg;
}

int main(void) {
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = handler;
  sigaction(SIGUSR1, &sa, NULL);
  sigset_t s;
  sigemptyset(&s);
  sigaddset(&s, SIGUSR1);
  int lost[2] = {0, 0};
  for (int i = 0; i < 400 && lost[0] + lost[1] < 3; i++) {
    got = 0;
    pthread_create(&target, NULL, spin, NULL);
    pthread_sigmask(SIG_BLOCK, &s, NULL);   /* only the new thread can take it */
    if (i & 1)
      kill(getpid(), SIGUSR1);
    else
      pthread_kill(target, SIGUSR1);
    pthread_join(target, NULL);
    lost[i & 1] += !got;
    pthread_sigmask(SIG_UNBLOCK, &s, NULL);
  }
  CHECK(lost[0] == 0, "pthread_kill to a new thread");
  CHECK(lost[1] == 0, "kill with only a new thread to take it");
  CHECK(!wrong_thread, "the handler ran on the new thread");
  DONE();
}
