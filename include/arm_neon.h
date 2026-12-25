/* arm_neon.h - the Advanced SIMD (Neon) intrinsics of Arm's C Language Extensions.
   Written by tools/gen_arm_neon.py: change that, not this file.

   The functions, macros and vector types are in arm_neon.tab, of which only
   what a program uses is read (docs/components/preprocessor.md). */
#ifndef __ARM_NEON_H
#define __ARM_NEON_H

#ifndef __aarch64__
#error "arm_neon.h is for arm64"
#endif

#include <stdint.h>

#define __A64 __extension__ static __inline __attribute__((__always_inline__, __artificial__, __unused__))

typedef float float32_t;
typedef double float64_t;
typedef uint8_t poly8_t;
typedef uint16_t poly16_t;
typedef uint64_t poly64_t;
__extension__ typedef unsigned __int128 poly128_t;
/* There is no arithmetic with these yet; pointers to them work. */
typedef struct { uint16_t __bits; } float16_t;
typedef struct { uint16_t __bits; } bfloat16_t;

#pragma andoc table "arm_neon.tab"

#endif
