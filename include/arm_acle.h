/* arm_acle.h - Arm's C Language Extensions for arm64: CRC32, bits, rounding,
   hints, barriers, system registers and small extensions. What needs an
   extension of the processor is there without -march; ask the system first. */
#ifndef __ARM_ACLE_H
#define __ARM_ACLE_H

#ifndef __aarch64__
#error "arm_acle.h is for arm64"
#endif

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define __ARM_ACLE_FN static __inline __attribute__((__always_inline__, __artificial__, __unused__))

/* CRC32: polynomial 0x04c11db7, and 0x1edc6f41 for those with a c. */
__ARM_ACLE_FN uint32_t __crc32b(uint32_t __a, uint8_t __b) { return __builtin_andoc_insn(uint32_t, "crc32b %w0, %w1, %w2", __a, __b); }
__ARM_ACLE_FN uint32_t __crc32h(uint32_t __a, uint16_t __b) { return __builtin_andoc_insn(uint32_t, "crc32h %w0, %w1, %w2", __a, __b); }
__ARM_ACLE_FN uint32_t __crc32w(uint32_t __a, uint32_t __b) { return __builtin_andoc_insn(uint32_t, "crc32w %w0, %w1, %w2", __a, __b); }
__ARM_ACLE_FN uint32_t __crc32d(uint32_t __a, uint64_t __b) { return __builtin_andoc_insn(uint32_t, "crc32x %w0, %w1, %x2", __a, __b); }
__ARM_ACLE_FN uint32_t __crc32cb(uint32_t __a, uint8_t __b) { return __builtin_andoc_insn(uint32_t, "crc32cb %w0, %w1, %w2", __a, __b); }
__ARM_ACLE_FN uint32_t __crc32ch(uint32_t __a, uint16_t __b) { return __builtin_andoc_insn(uint32_t, "crc32ch %w0, %w1, %w2", __a, __b); }
__ARM_ACLE_FN uint32_t __crc32cw(uint32_t __a, uint32_t __b) { return __builtin_andoc_insn(uint32_t, "crc32cw %w0, %w1, %w2", __a, __b); }
__ARM_ACLE_FN uint32_t __crc32cd(uint32_t __a, uint64_t __b) { return __builtin_andoc_insn(uint32_t, "crc32cx %w0, %w1, %x2", __a, __b); }

/* Bits. A count of 0 or of the width is allowed everywhere. */
__ARM_ACLE_FN unsigned int __clz(uint32_t __x) { return __builtin_andoc_insn(uint32_t, "clz %w0, %w1", __x); }
__ARM_ACLE_FN unsigned int __clzll(uint64_t __x) { return (unsigned int)__builtin_andoc_insn(uint64_t, "clz %x0, %x1", __x); }
__ARM_ACLE_FN unsigned int __clzl(unsigned long __x) { return __clzll(__x); }
__ARM_ACLE_FN unsigned int __cls(uint32_t __x) { return __builtin_andoc_insn(uint32_t, "cls %w0, %w1", __x); }
__ARM_ACLE_FN unsigned int __clsll(uint64_t __x) { return (unsigned int)__builtin_andoc_insn(uint64_t, "cls %x0, %x1", __x); }
__ARM_ACLE_FN unsigned int __clsl(unsigned long __x) { return __clsll(__x); }
__ARM_ACLE_FN uint32_t __rbit(uint32_t __x) { return __builtin_andoc_insn(uint32_t, "rbit %w0, %w1", __x); }
__ARM_ACLE_FN uint64_t __rbitll(uint64_t __x) { return __builtin_andoc_insn(uint64_t, "rbit %x0, %x1", __x); }
__ARM_ACLE_FN unsigned long __rbitl(unsigned long __x) { return __rbitll(__x); }
__ARM_ACLE_FN uint32_t __rev(uint32_t __x) { return __builtin_bswap32(__x); }
__ARM_ACLE_FN uint64_t __revll(uint64_t __x) { return __builtin_bswap64(__x); }
__ARM_ACLE_FN unsigned long __revl(unsigned long __x) { return __builtin_bswap64(__x); }
__ARM_ACLE_FN uint32_t __rev16(uint32_t __x) { return __builtin_andoc_insn(uint32_t, "rev16 %w0, %w1", __x); }
__ARM_ACLE_FN uint64_t __rev16ll(uint64_t __x) { return __builtin_andoc_insn(uint64_t, "rev16 %x0, %x1", __x); }
__ARM_ACLE_FN unsigned long __rev16l(unsigned long __x) { return __rev16ll(__x); }
__ARM_ACLE_FN int16_t __revsh(int16_t __x) { return (int16_t)__builtin_bswap16((uint16_t)__x); }
__ARM_ACLE_FN uint32_t __ror(uint32_t __x, uint32_t __n) { return __x >> (__n & 31) | __x << (-__n & 31); }
__ARM_ACLE_FN uint64_t __rorll(uint64_t __x, uint32_t __n) { return __x >> (__n & 63) | __x << (-__n & 63); }
__ARM_ACLE_FN unsigned long __rorl(unsigned long __x, uint32_t __n) { return __rorll(__x, __n); }

/* Rounding: to nearest even; and to a whole number that fits in 32 or 64 bits
   (Armv8.5), toward zero (z) or in the current mode (x). */
__ARM_ACLE_FN double __rintn(double __a) { return __builtin_andoc_insn(double, "frintn %d0, %d1", __a); }
__ARM_ACLE_FN double __fma(double __a, double __b, double __c) { return __builtin_andoc_insn(double, "fmadd %d0, %d1, %d2, %d3", __a, __b, __c); }
__ARM_ACLE_FN float __fmaf(float __a, float __b, float __c) { return __builtin_andoc_insn(float, "fmadd %s0, %s1, %s2, %s3", __a, __b, __c); }
__ARM_ACLE_FN float __rintnf(float __a) { return __builtin_andoc_insn(float, "frintn %s0, %s1", __a); }
__ARM_ACLE_FN double __rint32z(double __a) { return __builtin_andoc_insn(double, "frint32z %d0, %d1", __a); }
__ARM_ACLE_FN float __rint32zf(float __a) { return __builtin_andoc_insn(float, "frint32z %s0, %s1", __a); }
__ARM_ACLE_FN double __rint32x(double __a) { return __builtin_andoc_insn(double, "frint32x %d0, %d1", __a); }
__ARM_ACLE_FN float __rint32xf(float __a) { return __builtin_andoc_insn(float, "frint32x %s0, %s1", __a); }
__ARM_ACLE_FN double __rint64z(double __a) { return __builtin_andoc_insn(double, "frint64z %d0, %d1", __a); }
__ARM_ACLE_FN float __rint64zf(float __a) { return __builtin_andoc_insn(float, "frint64z %s0, %s1", __a); }
__ARM_ACLE_FN double __rint64x(double __a) { return __builtin_andoc_insn(double, "frint64x %d0, %d1", __a); }
__ARM_ACLE_FN float __rint64xf(float __a) { return __builtin_andoc_insn(float, "frint64x %s0, %s1", __a); }
/* JavaScript's conversion to int32 (Armv8.3). */
__ARM_ACLE_FN int32_t __jcvt(double __a) {
  int32_t __r;
  __asm__("fjcvtzs %w0, %d1" : "=r"(__r) : "w"(__a) : "cc");
  return __r;
}

/* Random numbers (Armv8.5): 0 if there is one. */
__ARM_ACLE_FN int __rndr(uint64_t *__p) {
  uint64_t __v;
  int __r;
  __asm__ volatile("mrs %0, s3_3_c2_c4_0\n\tcset %w1, eq" : "=r"(__v), "=r"(__r) : : "cc");
  *__p = __v;
  return __r;
}
__ARM_ACLE_FN int __rndrrs(uint64_t *__p) {
  uint64_t __v;
  int __r;
  __asm__ volatile("mrs %0, s3_3_c2_c4_1\n\tcset %w1, eq" : "=r"(__v), "=r"(__r) : : "cc");
  *__p = __v;
  return __r;
}

/* Hints and barriers. */
__ARM_ACLE_FN void __wfi(void) { __asm__ volatile("wfi"); }
__ARM_ACLE_FN void __wfe(void) { __asm__ volatile("wfe"); }
__ARM_ACLE_FN void __sev(void) { __asm__ volatile("sev"); }
__ARM_ACLE_FN void __sevl(void) { __asm__ volatile("sevl"); }
__ARM_ACLE_FN void __yield(void) { __asm__ volatile("yield"); }
__ARM_ACLE_FN void __nop(void) { __asm__ volatile("nop"); }
#define __dmb(__i) __extension__({ __asm__ volatile("dmb %0" : : "i"(__i) : "memory"); })
#define __dsb(__i) __extension__({ __asm__ volatile("dsb %0" : : "i"(__i) : "memory"); })
#define __isb(__i) __extension__({ __asm__ volatile("isb %0" : : "i"(__i) : "memory"); })

/* Prefetches. __pldx(write, level, for one use, address), __plix(level, one use, address) */
#define __pld(__p) __pldx(0, 0, 0, __p)
#define __pli(__p) __plix(0, 0, __p)
#define __pldx(__w, __l, __s, __p) \
  __extension__({ __asm__ volatile("prfm %0, [%1]" : : "i"((__w) * 16 + (__l) * 2 + (__s)), "r"(__p)); })
#define __plix(__l, __s, __p) \
  __extension__({ __asm__ volatile("prfm %0, [%1]" : : "i"(8 + (__l) * 2 + (__s)), "r"(__p)); })

__ARM_ACLE_FN uint32_t __swp(uint32_t __x, volatile uint32_t *__p) { return __atomic_exchange_n(__p, __x, __ATOMIC_RELAXED); }

/* System registers, by the name that the assembler knows ("cntvct_el0", "s3_3_c14_c0_2"). */
#define __arm_rsr64(__n) __extension__({ uint64_t __r; __asm__ volatile("mrs %0, " __n : "=r"(__r)); __r; })
#define __arm_rsr(__n) ((uint32_t)__arm_rsr64(__n))
#define __arm_rsrp(__n) ((void *)__arm_rsr64(__n))
#define __arm_rsrf(__n) __extension__({ union { uint32_t __i; float __f; } __u; __u.__i = __arm_rsr(__n); __u.__f; })
#define __arm_rsrf64(__n) __extension__({ union { uint64_t __i; double __f; } __u; __u.__i = __arm_rsr64(__n); __u.__f; })
#define __arm_wsr64(__n, __v) __extension__({ __asm__ volatile("msr " __n ", %0" : : "r"((uint64_t)(__v))); })
#define __arm_wsr(__n, __v) __arm_wsr64(__n, (uint32_t)(__v))
#define __arm_wsrp(__n, __v) __arm_wsr64(__n, __v)
#define __arm_wsrf(__n, __v) __extension__({ union { float __f; uint32_t __i; } __u; __u.__f = (__v); __arm_wsr64(__n, __u.__i); })
#define __arm_wsrf64(__n, __v) __extension__({ union { double __f; uint64_t __i; } __u; __u.__f = (__v); __arm_wsr64(__n, __u.__i); })

/* Memory tags (Armv8.5). */
#define __arm_mte_create_random_tag(__p, __m) \
  __extension__({ void *__r; __asm__ volatile("irg %0, %1, %2" : "=r"(__r) : "r"(__p), "r"((uint64_t)(__m))); (__typeof__(__p))__r; })
#define __arm_mte_exclude_tag(__p, __m) \
  __builtin_andoc_insn(uint64_t, "gmi %x0, %x1, %x2", (uint64_t)(__p), (uint64_t)(__m))
#define __arm_mte_increment_tag(__p, __o) \
  ((__typeof__(__p))__builtin_andoc_insn(uint64_t, "addg %x0, %x1, #0, %2", (uint64_t)(__p), __o))
#define __arm_mte_get_tag(__p) \
  __extension__({ void *__r = (void *)(__p); __asm__ volatile("ldg %0, [%0]" : "+r"(__r) : : "memory"); (__typeof__(__p))__r; })
#define __arm_mte_set_tag(__p) __extension__({ __asm__ volatile("stg %0, [%0]" : : "r"(__p) : "memory"); })
#define __arm_mte_ptrdiff(__a, __b) \
  __builtin_andoc_insn(int64_t, "subp %x0, %x1, %x2", (uint64_t)(__a), (uint64_t)(__b))

#ifdef __cplusplus
}
#endif
#endif
