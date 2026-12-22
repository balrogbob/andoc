/* time.h - the C library's header and what C23 adds to it. */
#include_next <time.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_TIME_H)
#define _ANDOC_C23_TIME_H
#ifndef __STDC_VERSION_TIME_H__
#define __STDC_VERSION_TIME_H__ 202311L
#endif

/* In libandoc_c23 when the C library has none. */
struct tm *gmtime_r(const time_t *, struct tm *);
struct tm *localtime_r(const time_t *, struct tm *);
time_t timegm(struct tm *);
#ifndef TIME_UTC
#define TIME_UTC 1
#endif
int timespec_get(struct timespec *, int);
int timespec_getres(struct timespec *, int);
#endif
