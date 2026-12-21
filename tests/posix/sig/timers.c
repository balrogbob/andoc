/* alarm interrupts pause and nanosleep (EINTR with the remaining time),
 * setitimer periodic ticks, getitimer, timer_create with SIGEV_SIGNAL and
 * SIGEV_THREAD, timer_gettime / timer_delete. */
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "sig_check.h"

static volatile int alrm, rt, thr;
static volatile int rt_value, rt_code;
static void on_alrm(int s) { (void)s; alrm++; }
static void on_rt(int s, siginfo_t *si, void *uc) {
  (void)s;
  (void)uc;
  rt++;
  rt_value = si->si_value.sival_int;
  rt_code = si->si_code;
}
static void on_thread(union sigval v) { thr += v.sival_int; }

static double now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(void) {
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = on_alrm;
  sigaction(SIGALRM, &sa, NULL);

  /* alarm + pause */
  double t0 = now();
  CHECK(alarm(1) == 0, "alarm returns 0");
  int r = pause();
  double dt = now() - t0;
  CHECK(r == -1 && errno == EINTR, "pause EINTR");
  CHECK(alrm == 1, "SIGALRM handled");
  CHECK(dt > 0.9 && dt < 3.0, "alarm after about 1 s");

  /* alarm returns the time left of the previous alarm */
  alarm(10);
  unsigned left = alarm(0);
  CHECK(left >= 9 && left <= 10, "alarm(0) returns the time left");

  /* setitimer interrupts nanosleep; rem holds the remaining time */
  struct itimerval iv;
  memset(&iv, 0, sizeof iv);
  iv.it_value.tv_usec = 200000;
  setitimer(ITIMER_REAL, &iv, NULL);
  struct timespec req = {5, 0}, rem = {0, 0};
  t0 = now();
  r = nanosleep(&req, &rem);
  dt = now() - t0;
  CHECK(r == -1 && errno == EINTR, "nanosleep EINTR");
  CHECK(dt > 0.15 && dt < 2.0, "interrupted after about 200 ms");
  CHECK(rem.tv_sec >= 3 && rem.tv_sec <= 4, "remaining time");
  CHECK(alrm == 2, "second SIGALRM");

  /* SA_RESTART does not restart sleeps either (as on Linux) */
  sa.sa_flags = SA_RESTART;
  sigaction(SIGALRM, &sa, NULL);
  iv.it_value.tv_usec = 100000;
  setitimer(ITIMER_REAL, &iv, NULL);
  req.tv_sec = 3;
  r = nanosleep(&req, NULL);
  CHECK(r == -1 && errno == EINTR, "nanosleep EINTR with SA_RESTART");

  /* periodic timer: 5 ticks of 30 ms */
  alrm = 0;
  iv.it_value.tv_usec = 30000;
  iv.it_interval.tv_usec = 30000;
  t0 = now();
  setitimer(ITIMER_REAL, &iv, NULL);
  while (alrm < 5)
    pause();
  dt = now() - t0;
  struct itimerval cur;
  getitimer(ITIMER_REAL, &cur);
  CHECK(cur.it_interval.tv_usec == 30000, "getitimer interval");
  memset(&iv, 0, sizeof iv);
  setitimer(ITIMER_REAL, &iv, NULL);
  CHECK(dt > 0.12 && dt < 1.5, "five ticks in about 150 ms");
  getitimer(ITIMER_REAL, &cur);
  CHECK(cur.it_value.tv_sec == 0 && cur.it_value.tv_usec == 0, "disarmed");

  /* POSIX timer, SIGEV_SIGNAL with a value */
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = on_rt;
  sa.sa_flags = SA_SIGINFO;
  sigaction(SIGRTMIN + 1, &sa, NULL);
  struct sigevent ev;
  memset(&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_SIGNAL;
  ev.sigev_signo = SIGRTMIN + 1;
  ev.sigev_value.sival_int = 77;
  timer_t tid;
  CHECK(timer_create(CLOCK_MONOTONIC, &ev, &tid) == 0, "timer_create");
  struct itimerspec its;
  memset(&its, 0, sizeof its);
  its.it_value.tv_nsec = 50000000;
  CHECK(timer_settime(tid, 0, &its, NULL) == 0, "timer_settime");
  struct itimerspec g;
  timer_gettime(tid, &g);
  CHECK(g.it_value.tv_sec == 0 && g.it_value.tv_nsec > 0 && g.it_value.tv_nsec <= 50000000, "timer_gettime");
  while (!rt)
    pause();
  CHECK(rt == 1 && rt_value == 77 && rt_code == SI_TIMER, "SIGEV_SIGNAL siginfo");
  CHECK(timer_delete(tid) == 0, "timer_delete");

  /* SIGEV_THREAD, periodic */
  memset(&ev, 0, sizeof ev);
  ev.sigev_notify = SIGEV_THREAD;
  ev.sigev_notify_function = on_thread;
  ev.sigev_value.sival_int = 1;
  CHECK(timer_create(CLOCK_REALTIME, &ev, &tid) == 0, "timer_create thread");
  its.it_value.tv_nsec = 20000000;
  its.it_interval.tv_nsec = 20000000;
  timer_settime(tid, 0, &its, NULL);
  t0 = now();
  while (thr < 3 && now() - t0 < 5)
    usleep(5000);
  timer_delete(tid);
  CHECK(thr >= 3, "SIGEV_THREAD ran");
  DONE();
}
