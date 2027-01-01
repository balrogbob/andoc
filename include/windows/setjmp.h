/* setjmp.h - non-local jumps. ucrt's longjmp is ucrtbase's; _setjmp is the
 * vcruntime140.dll entry (ucrt provides no setjmp). The jump buffer is the
 * 256-byte, 16-aligned block the MS x64 ABI stores the register state in.
 *
 * The frame argument is 0 for setjmp: longjmp does not unwind. */
#ifndef _ANDOC_WIN_SETJMP_H
#define _ANDOC_WIN_SETJMP_H

#include "_mscrt.h"

typedef struct {
  unsigned char _b[256] __attribute__((__aligned__(16)));
} jmp_buf[1];

#ifdef __cplusplus
extern "C" {
#endif
int _setjmp(jmp_buf env, void *frame);
void longjmp(jmp_buf env, int val);
#ifdef __cplusplus
}
#endif

#define setjmp(b) _setjmp((b), 0)

#endif
