/* time.h - date and time (C11 7.27) over ucrt's 64-bit time functions.
 *
 * time_t is 64 bits on Windows (ucrt's __time64_t). The plain names (time,
 * localtime, ...) are real functions in runtime/windows/posix.c that call the
 * *64 exports, so they take the 64-bit time_t. */
#ifndef _ANDOC_WIN_TIME_H
#define _ANDOC_WIN_TIME_H

#include "_mscrt.h"
#include <stddef.h>

typedef long long time_t;
typedef long clock_t;

#define CLOCKS_PER_SEC 1000
#define TIME_UTC 1

struct tm {
  int tm_sec;
  int tm_min;
  int tm_hour;
  int tm_mday;
  int tm_mon;
  int tm_year;
  int tm_wday;
  int tm_yday;
  int tm_isdst;
};

struct timespec {
  time_t tv_sec;
  long tv_nsec;
};

#ifdef __cplusplus
extern "C" {
#endif

/* The 64-bit ucrt exports */
time_t _time64(time_t *timer);
struct tm *_localtime64(const time_t *timer);
struct tm *_gmtime64(const time_t *timer);
time_t _mktime64(struct tm *timeptr);
double _difftime64(time_t time1, time_t time0);
char *_ctime64(const time_t *timer);
int _localtime64_s(struct tm *tmDest, const time_t *sourceTime);
int _gmtime64_s(struct tm *tmDest, const time_t *sourceTime);
int _ctime64_s(char *buf, size_t sizeInBytes, const time_t *sourceTime);
int _timespec64_get(struct timespec *ts, int base);
int _tzset(void);

char *asctime(const struct tm *timeptr);
clock_t clock(void);
size_t strftime(char *s, size_t maxsize, const char *format, const struct tm *timeptr);
size_t wcsftime(wchar_t *s, size_t maxsize, const wchar_t *format, const struct tm *timeptr);

/* Real functions in runtime/windows/posix.c */
time_t time(time_t *timer);
double difftime(time_t time1, time_t time0);
time_t mktime(struct tm *timeptr);
struct tm *gmtime(const time_t *timer);
struct tm *localtime(const time_t *timer);
char *ctime(const time_t *timer);
struct tm *gmtime_r(const time_t *timer, struct tm *result);
struct tm *localtime_r(const time_t *timer, struct tm *result);
int timespec_get(struct timespec *ts, int base);

#ifdef __cplusplus
}
#endif

#endif
