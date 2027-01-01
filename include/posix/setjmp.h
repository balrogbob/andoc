/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* setjmp.h - jmp_buf: the first 256 bytes have the layout of
 * runtime/windows/setjmp.c (16-aligned); sigsetjmp(b, 1) also saves the
 * calling thread's signal mask after them, and siglongjmp restores it. */
#ifndef _SETJMP_H
#define _SETJMP_H 1
#include <features.h>
typedef struct {
  unsigned char _b[256] __attribute__((__aligned__(16)));
  int __mask_was_saved;
  unsigned long __saved_mask[1024 / (8 * sizeof(unsigned long))];
} jmp_buf[1];
typedef jmp_buf sigjmp_buf;
__BEGIN_DECLS
int _setjmp(jmp_buf, void *);
void longjmp(jmp_buf, int) __attribute__((noreturn));
void siglongjmp(sigjmp_buf, int) __attribute__((noreturn));
void *__px_sigmask_save(sigjmp_buf, int);
__END_DECLS
#define setjmp(b) _setjmp((b), 0)
#define sigsetjmp(b, m) _setjmp((b), __px_sigmask_save((b), (m)))
#define _longjmp longjmp
#endif
