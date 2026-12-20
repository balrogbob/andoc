/* sys/timeb.h - ftime() and the timeb structure (64-bit time form). */
#ifndef _ANDOC_WIN_SYS_TIMEB_H
#define _ANDOC_WIN_SYS_TIMEB_H

#include "../_mscrt.h"

struct __timeb64 {
  long long time;
  unsigned short millitm;
  short timezone;
  short dstflag;
};

#ifdef __cplusplus
extern "C" {
#endif

int _ftime64_s(struct __timeb64 *timeptr);
void _ftime64(struct __timeb64 *timeptr);

#ifdef __cplusplus
}
#endif

#endif
