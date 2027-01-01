/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/times.h - process times (POSIX layer). Ticks are 1/100 s (_SC_CLK_TCK). */
#ifndef _SYS_TIMES_H
#define _SYS_TIMES_H 1
#include <sys/types.h>

struct tms {
  clock_t tms_utime;
  clock_t tms_stime;
  clock_t tms_cutime;
  clock_t tms_cstime;
};

#ifdef __cplusplus
extern "C" {
#endif
clock_t times(struct tms *buf);
#ifdef __cplusplus
}
#endif
#endif
