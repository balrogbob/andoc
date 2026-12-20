/* sys/utime.h - file access and modification times (64-bit form). */
#ifndef _ANDOC_WIN_SYS_UTIME_H
#define _ANDOC_WIN_SYS_UTIME_H

#include "../_mscrt.h"

struct __utimbuf64 {
  long long actime;
  long long modtime;
};

#ifdef __cplusplus
extern "C" {
#endif

int _utime64(const char *filename, struct __utimbuf64 *times);

#ifdef __cplusplus
}
#endif

#endif
