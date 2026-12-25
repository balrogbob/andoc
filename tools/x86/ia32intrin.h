/* ia32intrin.h - counters, bit scans, byte swaps and rotations. */
#ifndef _IA32INTRIN_H_INCLUDED
#define _IA32INTRIN_H_INCLUDED
#include <andoc_x86.h>

__x86_fn unsigned long long __rdtsc(void) {
  unsigned __a, __d;
  __asm__ __volatile__("rdtsc" : "=a"(__a), "=d"(__d));
  return (unsigned long long)__d << 32 | __a;
}
__x86_fn unsigned long long __rdtscp(unsigned *__p) {
  unsigned __a, __d, __c;
  __asm__ __volatile__("rdtscp" : "=a"(__a), "=d"(__d), "=c"(__c));
  *__p = __c;
  return (unsigned long long)__d << 32 | __a;
}
__x86_fn unsigned long long __rdpmc(int __n) {
  unsigned __a, __d;
  __asm__ __volatile__("rdpmc" : "=a"(__a), "=d"(__d) : "c"(__n));
  return (unsigned long long)__d << 32 | __a;
}
__x86_fn void __pause(void) { __asm__ __volatile__("pause"); }

/* The position of the lowest and of the highest bit; a is not 0. */
__x86_fn int __bsfd(int __a) { return __builtin_ctz((unsigned)__a); }
__x86_fn int __bsrd(int __a) { return 31 ^ __builtin_clz((unsigned)__a); }
__x86_fn int __bsfq(long long __a) { return __builtin_ctzll((unsigned long long)__a); }
__x86_fn int __bsrq(long long __a) { return 63 ^ __builtin_clzll((unsigned long long)__a); }
__x86_fn int __bswapd(int __a) { return (int)__builtin_bswap32((unsigned)__a); }
__x86_fn long long __bswapq(long long __a) { return (long long)__builtin_bswap64((unsigned long long)__a); }
__x86_fn int __popcntd(unsigned __a) { return __builtin_andoc_insn(int, "popcntl %1, %0", __a); }
__x86_fn long long __popcntq(unsigned long long __a) { return __builtin_andoc_insn(long long, "popcntq %1, %0", __a); }
__x86_fn unsigned __crc32b(unsigned __c, unsigned char __v) { return __builtin_andoc_insn(unsigned, "crc32b %b2, %0", __c, __v); }
__x86_fn unsigned __crc32w(unsigned __c, unsigned short __v) { return __builtin_andoc_insn(unsigned, "crc32w %w2, %0", __c, __v); }
__x86_fn unsigned __crc32d(unsigned __c, unsigned __v) { return __builtin_andoc_insn(unsigned, "crc32l %2, %0", __c, __v); }
__x86_fn unsigned long long __crc32q(unsigned long long __c, unsigned long long __v) { return __builtin_andoc_insn(unsigned long long, "crc32q %2, %0", __c, __v); }

__x86_fn unsigned char __rolb(unsigned char __a, int __n) { return (unsigned char)(__a << (__n & 7) | __a >> (-__n & 7)); }
__x86_fn unsigned char __rorb(unsigned char __a, int __n) { return (unsigned char)(__a >> (__n & 7) | __a << (-__n & 7)); }
__x86_fn unsigned short __rolw(unsigned short __a, int __n) { return (unsigned short)(__a << (__n & 15) | __a >> (-__n & 15)); }
__x86_fn unsigned short __rorw(unsigned short __a, int __n) { return (unsigned short)(__a >> (__n & 15) | __a << (-__n & 15)); }
__x86_fn unsigned __rold(unsigned __a, int __n) { return __a << (__n & 31) | __a >> (-__n & 31); }
__x86_fn unsigned __rord(unsigned __a, int __n) { return __a >> (__n & 31) | __a << (-__n & 31); }
__x86_fn unsigned long long __rolq(unsigned long long __a, int __n) { return __a << (__n & 63) | __a >> (-__n & 63); }
__x86_fn unsigned long long __rorq(unsigned long long __a, int __n) { return __a >> (__n & 63) | __a << (-__n & 63); }

/* The code around may keep something in the 128 bytes below the stack pointer. */
__x86_fn unsigned long long __readeflags(void) {
  unsigned long long __r;
  __asm__ __volatile__("lea -128(%%rsp), %%rsp; pushfq; popq %0; lea 128(%%rsp), %%rsp" : "=r"(__r) : : "memory");
  return __r;
}
__x86_fn void __writeeflags(unsigned long long __a) {
  __asm__ __volatile__("lea -128(%%rsp), %%rsp; pushq %0; popfq; lea 128(%%rsp), %%rsp" : : "r"(__a) : "memory", "cc");
}

#define _rdtsc() __rdtsc()
#define _rdtscp(p) __rdtscp(p)
#define _rdpmc(n) __rdpmc(n)
#define _bit_scan_forward(a) __bsfd(a)
#define _bit_scan_reverse(a) __bsrd(a)
#define _bswap(a) __bswapd(a)
#define _bswap64(a) __bswapq(a)
#define _popcnt32(a) __popcntd(a)
#define _popcnt64(a) __popcntq(a)
#define _rotwl(a, n) __rolw((a), (n))
#define _rotwr(a, n) __rorw((a), (n))
#define _rotl(a, n) __rold((a), (n))
#define _rotr(a, n) __rord((a), (n))
/* Those of long, which has 32 bits on Windows. */
#define _lrotl(a, n) ((unsigned long)(sizeof(long) == 8 ? __rolq((a), (n)) : __rold((unsigned)(a), (n))))
#define _lrotr(a, n) ((unsigned long)(sizeof(long) == 8 ? __rorq((a), (n)) : __rord((unsigned)(a), (n))))

#endif
