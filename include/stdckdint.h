/* stdckdint.h - checked integer arithmetic (C23 7.20), via the overflow builtins. */
#ifndef _ANDOC_STDCKDINT_H
#define _ANDOC_STDCKDINT_H

#define ckd_add(R, A, B) __builtin_add_overflow((A), (B), (R))
#define ckd_sub(R, A, B) __builtin_sub_overflow((A), (B), (R))
#define ckd_mul(R, A, B) __builtin_mul_overflow((A), (B), (R))

#endif
