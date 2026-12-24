// Exceptions in C, with the test-only syntax of -fandoc-eh-test (see
// eh_test_stmt in src/parse.c).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void *__cxa_allocate_exception(unsigned long);
extern void __cxa_throw(void *, void *, void (*)(void *)) __attribute__((noreturn));
extern void *__cxa_begin_catch(void *);
extern void __cxa_end_catch(void);
extern void __cxa_rethrow(void) __attribute__((noreturn));

// std::type_info objects of the C++ runtime
extern void *_ZTIi[], *_ZTIl[], *_ZTId[], *_ZTIc[], *_ZTIPKc[], *_ZTIj[];

#define NOINLINE __attribute__((noinline))

static NOINLINE __attribute__((noreturn)) void throw_int(int v) {
  int *p = __cxa_allocate_exception(sizeof(int));
  *p = v;
  __cxa_throw(p, _ZTIi, 0);
}
static NOINLINE __attribute__((noreturn)) void throw_long(long v) {
  long *p = __cxa_allocate_exception(sizeof(long));
  *p = v;
  __cxa_throw(p, _ZTIl, 0);
}
static NOINLINE __attribute__((noreturn)) void throw_double(double v) {
  double *p = __cxa_allocate_exception(sizeof(double));
  *p = v;
  __cxa_throw(p, _ZTId, 0);
}

// Statements: TRY body CATCH(type) handler, the caught object's address is e.
// Exceptions of other types go on.
#define TRY { void *eh_p_; int eh_s_; __andoc_try
#define CATCH(type, body) \
  __andoc_catch(eh_p_, eh_s_; type;) { void *e = __cxa_begin_catch(eh_p_); (void)e; { body } __cxa_end_catch(); } }
#define CLEANUP(body) \
  __andoc_catch(eh_p_, eh_s_; ; cleanup) { { body } __andoc_resume; } }
