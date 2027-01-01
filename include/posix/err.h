/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* err.h - BSD diagnostics. */
#ifndef _ERR_H
#define _ERR_H 1
#include <features.h>
#define __need___va_list
#include <stdarg.h>
__BEGIN_DECLS
void warn(const char *, ...);
void vwarn(const char *, __gnuc_va_list);
void warnx(const char *, ...);
void vwarnx(const char *, __gnuc_va_list);
void err(int, const char *, ...) __attribute__((noreturn));
void verr(int, const char *, __gnuc_va_list) __attribute__((noreturn));
void errx(int, const char *, ...) __attribute__((noreturn));
void verrx(int, const char *, __gnuc_va_list) __attribute__((noreturn));
__END_DECLS
#endif
