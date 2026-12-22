/* setjmp.h - the C library's header and the C23 version macro. */
#include_next <setjmp.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L && !defined(_ANDOC_C23_SETJMP_H)
#define _ANDOC_C23_SETJMP_H
#ifndef __STDC_VERSION_SETJMP_H__
#define __STDC_VERSION_SETJMP_H__ 202311L
#endif
#endif
