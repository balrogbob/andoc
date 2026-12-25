/* adxintrin.h - sums and differences with a carry. */
#ifndef _ADXINTRIN_H_INCLUDED
#define _ADXINTRIN_H_INCLUDED
#include <andoc_x86.h>

__x86_fn unsigned char _addcarry_u32(unsigned char __c, unsigned __a, unsigned __b, unsigned *__p) {
  unsigned long long __r = (unsigned long long)__a + __b + (__c != 0);
  *__p = (unsigned)__r;
  return (unsigned char)(__r >> 32);
}
__x86_fn unsigned char _subborrow_u32(unsigned char __c, unsigned __a, unsigned __b, unsigned *__p) {
  unsigned long long __r = (unsigned long long)__a - __b - (__c != 0);
  *__p = (unsigned)__r;
  return (unsigned char)(__r >> 63);
}
__x86_fn unsigned char _addcarry_u64(unsigned char __c, unsigned long long __a, unsigned long long __b, unsigned long long *__p) {
  unsigned __int128 __r = (unsigned __int128)__a + __b + (__c != 0);
  *__p = (unsigned long long)__r;
  return (unsigned char)(__r >> 64);
}
__x86_fn unsigned char _subborrow_u64(unsigned char __c, unsigned long long __a, unsigned long long __b, unsigned long long *__p) {
  unsigned __int128 __r = (unsigned __int128)__a - __b - (__c != 0);
  *__p = (unsigned long long)__r;
  return (unsigned char)(__r >> 127);
}
#define _addcarryx_u32 _addcarry_u32
#define _addcarryx_u64 _addcarry_u64

#endif
