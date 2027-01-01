/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/time.h - time types and gettimeofday (POSIX layer). */
#ifndef _SYS_TIME_H
#define _SYS_TIME_H 1
#include <sys/types.h>
#include <time.h>

#ifndef _ANDOC_STRUCT_TIMEVAL
#define _ANDOC_STRUCT_TIMEVAL
struct timeval {
  time_t tv_sec;
  suseconds_t tv_usec;
};
#endif

struct timezone {
  int tz_minuteswest;
  int tz_dsttime;
};

#define ITIMER_REAL 0
#define ITIMER_VIRTUAL 1
#define ITIMER_PROF 2

struct itimerval {
  struct timeval it_interval;
  struct timeval it_value;
};

#define timerisset(t) ((t)->tv_sec || (t)->tv_usec)
#define timerclear(t) ((t)->tv_sec = (t)->tv_usec = 0)
#define timercmp(a, b, CMP) \
  (((a)->tv_sec == (b)->tv_sec) ? ((a)->tv_usec CMP (b)->tv_usec) : ((a)->tv_sec CMP (b)->tv_sec))
#define timeradd(a, b, r)                          \
  do {                                             \
    (r)->tv_sec = (a)->tv_sec + (b)->tv_sec;       \
    (r)->tv_usec = (a)->tv_usec + (b)->tv_usec;    \
    if ((r)->tv_usec >= 1000000) {                 \
      (r)->tv_sec++;                               \
      (r)->tv_usec -= 1000000;                     \
    }                                              \
  } while (0)
#define timersub(a, b, r)                          \
  do {                                             \
    (r)->tv_sec = (a)->tv_sec - (b)->tv_sec;       \
    (r)->tv_usec = (a)->tv_usec - (b)->tv_usec;    \
    if ((r)->tv_usec < 0) {                        \
      (r)->tv_sec--;                               \
      (r)->tv_usec += 1000000;                     \
    }                                              \
  } while (0)
#define TIMEVAL_TO_TIMESPEC(tv, ts) ((ts)->tv_sec = (tv)->tv_sec, (ts)->tv_nsec = (tv)->tv_usec * 1000)
#define TIMESPEC_TO_TIMEVAL(tv, ts) ((tv)->tv_sec = (ts)->tv_sec, (tv)->tv_usec = (ts)->tv_nsec / 1000)

#ifdef __cplusplus
extern "C" {
#endif
int gettimeofday(struct timeval *__restrict tv, void *__restrict tz);
int settimeofday(const struct timeval *tv, const struct timezone *tz);
int utimes(const char *path, const struct timeval times[2]);
int lutimes(const char *path, const struct timeval times[2]);
int futimes(int fd, const struct timeval times[2]);
int getitimer(int which, struct itimerval *value);
int setitimer(int which, const struct itimerval *__restrict value, struct itimerval *__restrict old);
#ifdef __cplusplus
}
#endif
#endif
