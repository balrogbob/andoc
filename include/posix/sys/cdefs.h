/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/cdefs.h - declaration helpers. */
#ifndef _SYS_CDEFS_H
#define _SYS_CDEFS_H 1
#ifdef __cplusplus
#define __BEGIN_DECLS extern "C" {
#define __END_DECLS }
#else
#define __BEGIN_DECLS
#define __END_DECLS
#endif
#define __THROW
#define __THROWNL
#define __NTH(f) f
#define __P(args) args
#define __PMT(args) args
#define __CONCAT(x, y) x ## y
#define __STRING(x) #x
#define __ptr_t void *
#define __long_double_t long double
#define __restrict_arr
#define __attribute_malloc__
#define __attribute_pure__
#define __attribute_const__
#define __attribute_unused__ __attribute__((unused))
#define __attribute_used__ __attribute__((used))
#define __attribute_noinline__ __attribute__((noinline))
#define __attribute_warn_unused_result__
#define __wur
#define __nonnull(params)
#define __always_inline inline
#define __extern_inline extern inline
#define __glibc_unlikely(c) (c)
#define __glibc_likely(c) (c)
#define __flexarr []
#define __REDIRECT(name, proto, alias) name proto
#define __BIONIC__UNUSED
#endif
