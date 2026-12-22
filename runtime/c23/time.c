/* time.c - timegm and timespec_getres. */
#include "c23.h"

typedef __INT64_TYPE__ rt_time_t;

#ifdef _WIN32

struct timespec { rt_time_t tv_sec; long tv_nsec; };
C23_EXTERN rt_time_t _mkgmtime64(void *);

rt_time_t timegm(void *tm) { return _mkgmtime64(tm); }

int timespec_getres(struct timespec *ts, int base) {
  if (base != 1)
    return 0;
  if (ts)
    *ts = (struct timespec){0, 100};    /* the unit of FILETIME */
  return base;
}

#else

struct timespec { rt_time_t tv_sec; long tv_nsec; };
C23_EXTERN int clock_getres(int, struct timespec *);

int timespec_getres(struct timespec *ts, int base) {
  if (base != 1)
    return 0;
  struct timespec t;
  if (clock_getres(0, &t) < 0)
    return 0;
  if (ts)
    *ts = t;
  return base;
}

#endif
