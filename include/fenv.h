/* fenv.h - the C library's header and what C23 adds to it. */
#include_next <fenv.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_FENV_H)
#define _ANDOC_C23_FENV_H
#ifndef __STDC_VERSION_FENV_H__
#define __STDC_VERSION_FENV_H__ 202311L
#endif

#ifndef FE_DFL_MODE
typedef unsigned int femode_t;
#define FE_DFL_MODE ((const femode_t *)-1)
#endif
/* In libandoc_c23 when the C library has none. */
int fesetexcept(int);
int fetestexceptflag(const fexcept_t *, int);
int fegetmode(femode_t *);
int fesetmode(const femode_t *);
#endif
