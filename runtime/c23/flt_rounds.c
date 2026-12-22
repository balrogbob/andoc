/* flt_rounds.c - FLT_ROUNDS of <float.h>: the rounding mode in effect. */
#include "c23.h"
#include "fpctl.h"

int __andoc_flt_rounds(void) {
#if defined(__aarch64__)
  int m = (int)(get_fpcr() >> 22 & 3);    /* nearest, up, down, zero */
  return m == 3 ? 0 : m + 1;
#else
  int m = (int)(get_csr() >> 13 & 3);     /* nearest, down, up, zero */
  return m == 0 ? 1 : m == 1 ? 3 : m == 2 ? 2 : 0;
#endif
}
