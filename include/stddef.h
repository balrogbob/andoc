/* stddef.h - AndoC's freestanding <stddef.h>.
 *
 * Supports the __need_* protocol used by glibc and Bionic: defining one of
 * __need_size_t, __need_ptrdiff_t, __need_wchar_t, __need_NULL,
 * __need_wint_t, __need_max_align_t or __need_offsetof before including
 * this header defines only that part. */

#if !defined(__need_size_t) && !defined(__need_ptrdiff_t) && !defined(__need_wchar_t) && \
    !defined(__need_NULL) && !defined(__need_wint_t) && !defined(__need_max_align_t) && \
    !defined(__need_offsetof)
#define _ANDOC_STDDEF_ALL 1
#endif

#if defined(_ANDOC_STDDEF_ALL) || defined(__need_size_t)
#ifndef _ANDOC_SIZE_T_DEFINED
#define _ANDOC_SIZE_T_DEFINED
typedef __SIZE_TYPE__ size_t;
#endif
#undef __need_size_t
#endif

#if defined(_ANDOC_STDDEF_ALL) || defined(__need_ptrdiff_t)
#ifndef _ANDOC_PTRDIFF_T_DEFINED
#define _ANDOC_PTRDIFF_T_DEFINED
typedef __PTRDIFF_TYPE__ ptrdiff_t;
#endif
#undef __need_ptrdiff_t
#endif

#if defined(_ANDOC_STDDEF_ALL) || defined(__need_wchar_t)
#ifndef _ANDOC_WCHAR_T_DEFINED
#define _ANDOC_WCHAR_T_DEFINED
#ifndef __cplusplus
typedef __WCHAR_TYPE__ wchar_t;
#endif
#endif
#undef __need_wchar_t
#endif

#if defined(_ANDOC_STDDEF_ALL) || defined(__need_wint_t)
#ifndef _ANDOC_WINT_T_DEFINED
#define _ANDOC_WINT_T_DEFINED
typedef __WINT_TYPE__ wint_t;
#endif
#undef __need_wint_t
#endif

#if defined(_ANDOC_STDDEF_ALL) || defined(__need_NULL)
#undef NULL
#ifdef __cplusplus
#define NULL __null
#else
#define NULL ((void *)0)
#endif
#undef __need_NULL
#endif

#if defined(_ANDOC_STDDEF_ALL) || defined(__need_max_align_t)
#ifndef _ANDOC_MAX_ALIGN_T_DEFINED
#define _ANDOC_MAX_ALIGN_T_DEFINED
typedef struct {
  long long __max_align_ll;
  long double __max_align_ld;
} max_align_t;
#endif
#undef __need_max_align_t
#endif

#if defined(_ANDOC_STDDEF_ALL) || defined(__need_offsetof)
#undef offsetof
#define offsetof(type, member) __builtin_offsetof(type, member)
#undef __need_offsetof
#endif

#if defined(_ANDOC_STDDEF_ALL) && defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L
#ifndef __STDC_VERSION_STDDEF_H__
#define __STDC_VERSION_STDDEF_H__ 202311L
typedef typeof(nullptr) nullptr_t;
#define unreachable() (__builtin_unreachable())
#endif
#endif

#undef _ANDOC_STDDEF_ALL
