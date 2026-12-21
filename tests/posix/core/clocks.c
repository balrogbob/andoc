/* clock_gettime, nanosleep, gettimeofday, time and times. */
#include <sys/time.h>
#include <sys/times.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

static long long ns(struct timespec t) { return t.tv_sec * 1000000000LL + t.tv_nsec; }

int main(void) {
  struct timespec a, b, r;
  CHECK(clock_gettime(CLOCK_MONOTONIC, &a) == 0, "CLOCK_MONOTONIC");
  long long prev = ns(a);
  int mono = 1;
  for (int i = 0; i < 10000; i++) {
    clock_gettime(CLOCK_MONOTONIC, &b);
    if (ns(b) < prev || b.tv_nsec < 0 || b.tv_nsec >= 1000000000L)
      mono = 0;
    prev = ns(b);
  }
  CHECK(mono, "monotonic never goes back");
  CHECK(clock_getres(CLOCK_MONOTONIC, &r) == 0 && ns(r) > 0 && ns(r) <= 1000000, "resolution");

  struct timespec req = {0, 30000000}, rem = {9, 9};
  clock_gettime(CLOCK_MONOTONIC, &a);
  CHECK(nanosleep(&req, &rem) == 0, "nanosleep");
  clock_gettime(CLOCK_MONOTONIC, &b);
  CHECK(ns(b) - ns(a) >= 30000000LL, "nanosleep lasts at least the request");
  CHECK(ns(b) - ns(a) < 2000000000LL, "and not wildly longer");
  struct timespec bad = {0, 1000000000L};
  CHECK(nanosleep(&bad, NULL) < 0 && errno == EINVAL, "nanosleep EINVAL");

  clock_gettime(CLOCK_MONOTONIC, &a);
  CHECK(usleep(20000) == 0, "usleep");
  clock_gettime(CLOCK_MONOTONIC, &b);
  CHECK(ns(b) - ns(a) >= 20000000LL, "usleep lasts at least the request");

  struct timespec abs;
  clock_gettime(CLOCK_MONOTONIC, &abs);
  abs.tv_nsec += 20000000L;
  if (abs.tv_nsec >= 1000000000L) {
    abs.tv_sec++;
    abs.tv_nsec -= 1000000000L;
  }
  CHECK(clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &abs, NULL) == 0, "clock_nanosleep abstime");
  clock_gettime(CLOCK_MONOTONIC, &b);
  CHECK(ns(b) >= ns(abs), "absolute deadline reached");

  struct timespec rt;
  CHECK(clock_gettime(CLOCK_REALTIME, &rt) == 0 && rt.tv_sec > 1700000000, "CLOCK_REALTIME");
  time_t t = time(NULL);
  CHECK(t - rt.tv_sec >= -1 && t - rt.tv_sec <= 1, "time matches CLOCK_REALTIME");
  struct timeval tv;
  CHECK(gettimeofday(&tv, NULL) == 0 && tv.tv_usec >= 0 && tv.tv_usec < 1000000 &&
            tv.tv_sec - t >= -1 && tv.tv_sec - t <= 1,
        "gettimeofday");

  struct timespec c1, c2;
  CHECK(clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1) == 0, "process CPU clock");
  volatile unsigned long long x = 0;
  for (unsigned long long i = 0; i < 100000000ULL; i++)
    x += i;
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c2);
  CHECK(ns(c2) >= ns(c1), "CPU time does not go back");
  CHECK(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c1) == 0, "thread CPU clock");
  struct tms tm;
  CHECK(times(&tm) != (clock_t)-1, "times");
  CHECK(sysconf(_SC_CLK_TCK) == 100, "_SC_CLK_TCK");
  CHECK(clock_gettime((clockid_t)12345, &a) < 0 && errno == EINVAL, "bad clock: EINVAL");
  DONE();
}
