/* x86gprintrin.h - instructions that need no vector registers. */
#ifndef _X86GPRINTRIN_H_INCLUDED
#define _X86GPRINTRIN_H_INCLUDED
#include <ia32intrin.h>
#include <adxintrin.h>
#include <bmiintrin.h>
#include <bmi2intrin.h>
#include <lzcntintrin.h>
#include <popcntintrin.h>

__x86_fn void _wbinvd(void) { __asm__ __volatile__("wbinvd" : : : "memory"); }

/* Random numbers. The result is 0 if there was none in time. */
__x86_fn int _rdrand16_step(unsigned short *__p) { unsigned char __c; __asm__ __volatile__("rdrand %0; setc %1" : "=r"(*__p), "=qm"(__c) : : "cc"); return __c; }
__x86_fn int _rdrand32_step(unsigned *__p) { unsigned char __c; __asm__ __volatile__("rdrand %0; setc %1" : "=r"(*__p), "=qm"(__c) : : "cc"); return __c; }
__x86_fn int _rdrand64_step(unsigned long long *__p) { unsigned char __c; __asm__ __volatile__("rdrand %0; setc %1" : "=r"(*__p), "=qm"(__c) : : "cc"); return __c; }
__x86_fn int _rdseed16_step(unsigned short *__p) { unsigned char __c; __asm__ __volatile__("rdseed %0; setc %1" : "=r"(*__p), "=qm"(__c) : : "cc"); return __c; }
__x86_fn int _rdseed32_step(unsigned *__p) { unsigned char __c; __asm__ __volatile__("rdseed %0; setc %1" : "=r"(*__p), "=qm"(__c) : : "cc"); return __c; }
__x86_fn int _rdseed64_step(unsigned long long *__p) { unsigned char __c; __asm__ __volatile__("rdseed %0; setc %1" : "=r"(*__p), "=qm"(__c) : : "cc"); return __c; }

__x86_fn unsigned _rdpid_u32(void) { unsigned long long __r; __asm__ __volatile__("rdpid %0" : "=r"(__r)); return (unsigned)__r; }
__x86_fn unsigned _readfsbase_u32(void) { unsigned __r; __asm__ __volatile__("rdfsbase %0" : "=r"(__r)); return __r; }
__x86_fn unsigned long long _readfsbase_u64(void) { unsigned long long __r; __asm__ __volatile__("rdfsbase %0" : "=r"(__r)); return __r; }
__x86_fn unsigned _readgsbase_u32(void) { unsigned __r; __asm__ __volatile__("rdgsbase %0" : "=r"(__r)); return __r; }
__x86_fn unsigned long long _readgsbase_u64(void) { unsigned long long __r; __asm__ __volatile__("rdgsbase %0" : "=r"(__r)); return __r; }
__x86_fn void _writefsbase_u32(unsigned __a) { __asm__ __volatile__("wrfsbase %0" : : "r"(__a)); }
__x86_fn void _writefsbase_u64(unsigned long long __a) { __asm__ __volatile__("wrfsbase %0" : : "r"(__a)); }
__x86_fn void _writegsbase_u32(unsigned __a) { __asm__ __volatile__("wrgsbase %0" : : "r"(__a)); }
__x86_fn void _writegsbase_u64(unsigned long long __a) { __asm__ __volatile__("wrgsbase %0" : : "r"(__a)); }
__x86_fn void _ptwrite32(unsigned __a) { __asm__ __volatile__("ptwrite %0" : : "r"(__a)); }
__x86_fn void _ptwrite64(unsigned long long __a) { __asm__ __volatile__("ptwrite %0" : : "r"(__a)); }

/* What the operating system saves of the extended state. */
__x86_fn unsigned long long _xgetbv(unsigned __n) {
  unsigned __a, __d;
  __asm__ __volatile__("xgetbv" : "=a"(__a), "=d"(__d) : "c"(__n));
  return (unsigned long long)__d << 32 | __a;
}

#endif
