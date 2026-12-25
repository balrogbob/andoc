/* bmi2intrin.h - BMI2. */
#ifndef _BMI2INTRIN_H_INCLUDED
#define _BMI2INTRIN_H_INCLUDED
#include <andoc_x86.h>

__x86_fn unsigned _bzhi_u32(unsigned __a, unsigned __n) { return __builtin_andoc_insn(unsigned, "bzhil %2, %1, %0", __a, __n); }
__x86_fn unsigned _pdep_u32(unsigned __a, unsigned __m) { return __builtin_andoc_insn(unsigned, "pdepl %2, %1, %0", __a, __m); }
__x86_fn unsigned _pext_u32(unsigned __a, unsigned __m) { return __builtin_andoc_insn(unsigned, "pextl %2, %1, %0", __a, __m); }
__x86_fn unsigned long long _bzhi_u64(unsigned long long __a, unsigned long long __n) { return __builtin_andoc_insn(unsigned long long, "bzhiq %2, %1, %0", __a, __n); }
__x86_fn unsigned long long _pdep_u64(unsigned long long __a, unsigned long long __m) { return __builtin_andoc_insn(unsigned long long, "pdepq %2, %1, %0", __a, __m); }
__x86_fn unsigned long long _pext_u64(unsigned long long __a, unsigned long long __m) { return __builtin_andoc_insn(unsigned long long, "pextq %2, %1, %0", __a, __m); }
__x86_fn unsigned _mulx_u32(unsigned __a, unsigned __b, unsigned *__hi) {
  unsigned long long __r = (unsigned long long)__a * __b;
  *__hi = (unsigned)(__r >> 32);
  return (unsigned)__r;
}
__x86_fn unsigned long long _mulx_u64(unsigned long long __a, unsigned long long __b, unsigned long long *__hi) {
  unsigned __int128 __r = (unsigned __int128)__a * __b;
  *__hi = (unsigned long long)(__r >> 64);
  return (unsigned long long)__r;
}

#endif
