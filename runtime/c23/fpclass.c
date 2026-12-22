/* fpclass.c - issignaling and iseqsig of <math.h>. */
#include "c23.h"

int __andoc_issignalingf(float x) {
  union { float f; uint32_t u; } v = {.f = x};
  return (v.u & 0x7fffffff) > 0x7f800000 && !(v.u >> 22 & 1);
}
int __andoc_issignaling(double x) {
  union { double f; uint64_t u; } v = {.f = x};
  return (v.u & INT64_MAX) > 0x7ffULL << 52 && !(v.u >> 51 & 1);
}
int __andoc_issignalingl(long double x) {
#if __LDBL_MANT_DIG__ == 53
  return __andoc_issignaling((double)x);
#else
  union { long double f; uint64_t u[2]; } v = {.f = x};
#if __LDBL_MANT_DIG__ == 113
  uint64_t hi = v.u[1] & INT64_MAX;
  return (hi > 0x7fffULL << 48 || (hi == 0x7fffULL << 48 && v.u[0])) && !(hi >> 47 & 1);
#else
  return (v.u[1] & 0x7fff) == 0x7fff && v.u[0] << 1 && !(v.u[0] >> 62 & 1);
#endif
#endif
}

static int invalid(void) {
  volatile double inf = __builtin_huge_val();
  inf -= inf;
  return 0;
}
int __andoc_iseqsig(double x, double y) {
  return x != x || y != y ? invalid() : x == y;
}
int __andoc_iseqsigl(long double x, long double y) {
  return x != x || y != y ? invalid() : x == y;
}
