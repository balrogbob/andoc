/* setjmp.h - jmp_buf layout shared with runtime/windows/setjmp.c (256 bytes, 16-aligned). */
#ifndef _SETJMP_H
#define _SETJMP_H 1
#include <features.h>
typedef struct {
  _Alignas(16) unsigned char _b[256];
} jmp_buf[1];
typedef jmp_buf sigjmp_buf;
__BEGIN_DECLS
int _setjmp(jmp_buf, void *);
void longjmp(jmp_buf, int) __attribute__((noreturn));
void siglongjmp(sigjmp_buf, int) __attribute__((noreturn));
__END_DECLS
#define setjmp(b) _setjmp((b), 0)
#define sigsetjmp(b, m) _setjmp((b), 0)
#define _longjmp longjmp
#endif
