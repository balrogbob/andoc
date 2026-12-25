/* cpuid.h - asks an x86 processor what it can do. The answers are about the
   processor; andoc itself has no headers for its vector instructions. */
#ifndef _CPUID_H_INCLUDED
#define _CPUID_H_INCLUDED

#ifndef __x86_64__
#error "<cpuid.h> is only for x86"
#endif

/* Leaf 1, ecx. */
#define bit_SSE3 (1 << 0)
#define bit_PCLMUL (1 << 1)
#define bit_SSSE3 (1 << 9)
#define bit_FMA (1 << 12)
#define bit_CMPXCHG16B (1 << 13)
#define bit_SSE4_1 (1 << 19)
#define bit_SSE4_2 (1 << 20)
#define bit_MOVBE (1 << 22)
#define bit_POPCNT (1 << 23)
#define bit_AES (1 << 25)
#define bit_XSAVE (1 << 26)
#define bit_OSXSAVE (1 << 27)
#define bit_AVX (1 << 28)
#define bit_F16C (1 << 29)
#define bit_RDRND (1 << 30)

/* Leaf 1, edx. */
#define bit_CMPXCHG8B (1 << 8)
#define bit_CMOV (1 << 15)
#define bit_MMX (1 << 23)
#define bit_FXSAVE (1 << 24)
#define bit_SSE (1 << 25)
#define bit_SSE2 (1 << 26)

/* Leaf 0x80000001, ecx. */
#define bit_LAHF_LM (1 << 0)
#define bit_ABM (1 << 5)
#define bit_LZCNT (1 << 5)
#define bit_SSE4a (1 << 6)
#define bit_PRFCHW (1 << 8)
#define bit_XOP (1 << 11)
#define bit_LWP (1 << 15)
#define bit_FMA4 (1 << 16)
#define bit_TBM (1 << 21)

/* Leaf 0x80000001, edx. */
#define bit_MMXEXT (1 << 22)
#define bit_LM (1 << 29)
#define bit_3DNOWP (1 << 30)
#define bit_3DNOW 0x80000000u

/* Leaf 7, ebx. */
#define bit_FSGSBASE (1 << 0)
#define bit_SGX (1 << 2)
#define bit_BMI (1 << 3)
#define bit_HLE (1 << 4)
#define bit_AVX2 (1 << 5)
#define bit_BMI2 (1 << 8)
#define bit_RTM (1 << 11)
#define bit_AVX512F (1 << 16)
#define bit_AVX512DQ (1 << 17)
#define bit_RDSEED (1 << 18)
#define bit_ADX (1 << 19)
#define bit_AVX512IFMA (1 << 21)
#define bit_CLFLUSHOPT (1 << 23)
#define bit_CLWB (1 << 24)
#define bit_AVX512CD (1 << 28)
#define bit_SHA (1 << 29)
#define bit_AVX512BW (1 << 30)
#define bit_AVX512VL 0x80000000u

/* Leaf 7, ecx. */
#define bit_AVX512VBMI (1 << 1)
#define bit_PKU (1 << 3)
#define bit_WAITPKG (1 << 5)
#define bit_AVX512VBMI2 (1 << 6)
#define bit_GFNI (1 << 8)
#define bit_VAES (1 << 9)
#define bit_VPCLMULQDQ (1 << 10)
#define bit_AVX512VNNI (1 << 11)
#define bit_AVX512BITALG (1 << 12)
#define bit_AVX512VPOPCNTDQ (1 << 14)
#define bit_RDPID (1 << 22)

/* Leaf 7, edx. */
#define bit_AVX512VP2INTERSECT (1 << 8)
#define bit_SERIALIZE (1 << 14)
#define bit_AMX_BF16 (1 << 22)
#define bit_AVX512FP16 (1 << 23)
#define bit_AMX_TILE (1 << 24)
#define bit_AMX_INT8 (1 << 25)

/* The vendor, from leaf 0. */
#define signature_INTEL_ebx 0x756e6547u
#define signature_INTEL_ecx 0x6c65746eu
#define signature_INTEL_edx 0x49656e69u
#define signature_AMD_ebx 0x68747541u
#define signature_AMD_ecx 0x444d4163u
#define signature_AMD_edx 0x69746e65u
#define signature_HYGON_ebx 0x6f677948u
#define signature_HYGON_ecx 0x656e6975u
#define signature_HYGON_edx 0x6e65476eu
#define signature_CENTAUR_ebx 0x746e6543u
#define signature_CENTAUR_ecx 0x736c7561u
#define signature_CENTAUR_edx 0x48727561u

#define __cpuid(level, a, b, c, d) \
  __asm__ __volatile__("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "0"(level))

#define __cpuid_count(level, count, a, b, c, d) \
  __asm__ __volatile__("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "0"(level), "2"(count))

/* The highest leaf of the basic (0) or extended (0x80000000) range. */
static __inline unsigned int __get_cpuid_max(unsigned int __ext, unsigned int *__sig) {
  unsigned int __a, __b, __c, __d;
  __cpuid(__ext, __a, __b, __c, __d);
  if (__sig)
    *__sig = __b;
  return __a;
}

/* These return 0 if the processor does not have the leaf. */
static __inline int __get_cpuid(unsigned int __leaf, unsigned int *__a, unsigned int *__b,
                                unsigned int *__c, unsigned int *__d) {
  unsigned int __max = __get_cpuid_max(__leaf & 0x80000000u, 0);
  if (__max == 0 || __max < __leaf)
    return 0;
  __cpuid(__leaf, *__a, *__b, *__c, *__d);
  return 1;
}

static __inline int __get_cpuid_count(unsigned int __leaf, unsigned int __subleaf, unsigned int *__a,
                                      unsigned int *__b, unsigned int *__c, unsigned int *__d) {
  unsigned int __max = __get_cpuid_max(__leaf & 0x80000000u, 0);
  if (__max == 0 || __max < __leaf)
    return 0;
  __cpuid_count(__leaf, __subleaf, *__a, *__b, *__c, *__d);
  return 1;
}

static __inline void __cpuidex(int __info[4], int __leaf, int __subleaf) {
  __cpuid_count(__leaf, __subleaf, __info[0], __info[1], __info[2], __info[3]);
}

#endif
