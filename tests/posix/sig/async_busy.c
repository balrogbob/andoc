/* Asynchronous delivery: the main thread runs a CPU-bound floating-point
 * loop while another thread sends it 10,000 signals (pthread_kill, then
 * kill() to the process with the sender blocking the signal). Every handler
 * must run, and the interrupted computation must give exactly the reference
 * results (integer, SSE and x87 state preserved). */
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sig_check.h"

#define N 10000
static volatile int handled, done, sender_fail;
static volatile double hsink;
static pthread_t main_thread;

static double work(int n, long double *ld) {
  double a = 1.0, b = 0.0;
  long double c = 1.0L;
  long acc = 7;
  for (int i = 0; i < n; i++) {
    a = a * 1.0000001 + 0.5 / (i + 1);
    b += a * 0.25 - (double)i * 1e-9;
    c = c * 1.0000000001L + (long double)i * 1e-12L;
    acc = acc * 6364136223846793005l + 1442695040888963407l + i;
  }
  *ld = c;
  return a + b + (double)(acc & 0xffff);
}

static void handler(int s) {
  (void)s;
  /* clobber xmm registers and the x87 stack */
  double x = handled * 1.5;
  for (int i = 0; i < 20; i++)
    x = x / 3.0 + 1.25;
  long double y = (long double)x * 3.0L;
  hsink = x + (double)y;
  handled++;
}

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000ll + ts.tv_nsec / 1000000;
}

static void wait_handled(int want) {
  long long t0 = now_ms();
  while (handled < want) {
    if (now_ms() - t0 > 5000) {
      sender_fail = want;
      return;
    }
    sched_yield();
  }
}

static void *sender(void *arg) {
  (void)arg;
  for (int i = 0; i < N / 2 && !sender_fail; i++) {
    pthread_kill(main_thread, SIGUSR1);
    wait_handled(i + 1);
  }
  sigset_t s;
  sigemptyset(&s);
  sigaddset(&s, SIGUSR1);
  pthread_sigmask(SIG_BLOCK, &s, NULL);
  for (int i = N / 2; i < N && !sender_fail; i++) {
    kill(getpid(), SIGUSR1);
    wait_handled(i + 1);
  }
  done = 1;
  return NULL;
}

int main(void) {
  long double ref_ld, ld;
  double ref = work(20000, &ref_ld);
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = handler;
  sa.sa_flags = SA_RESTART;
  sigaction(SIGUSR1, &sa, NULL);
  main_thread = pthread_self();
  pthread_t th;
  pthread_create(&th, NULL, sender, NULL);
  long iters = 0, bad = 0;
  while (!done) {
    double r = work(20000, &ld);
    if (r != ref || ld != ref_ld)
      bad++;
    iters++;
  }
  pthread_join(th, NULL);
  CHECK(!sender_fail, "every signal handled");
  if (sender_fail)
    printf("stopped waiting for signal %d\n", sender_fail);
  CHECK(handled == N, "handler count");
  CHECK(bad == 0, "results unchanged");
  printf("handled %d, %ld loops, %ld wrong\n", handled, iters, bad);
  DONE();
}
