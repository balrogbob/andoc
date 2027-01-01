// new.c - operator new and delete, on malloc. They are weak: a program may
// have its own.
#include "cxxabi.h"

#define WEAK __attribute__((weak))

const char _ZSt7nothrow = 0;      // std::nothrow
static Handler new_handler;

Handler _ZSt15get_new_handlerv(void) { return __atomic_load_n(&new_handler, __ATOMIC_ACQUIRE); }
Handler _ZSt15set_new_handlerPFvvE(Handler h) {
  return __atomic_exchange_n(&new_handler, h, __ATOMIC_ACQ_REL);
}

static void *allocate(size_t size, size_t align) {
  if (!size)
    size = 1;
  for (;;) {
    void *p = NULL;
    if (!align)
      p = malloc(size);
    else if (posix_memalign(&p, align, size) != 0)
      p = NULL;
    if (p)
      return p;
    Handler h = _ZSt15get_new_handlerv();
    if (!h)
      andoc_throw_plain(_ZTVSt9bad_alloc, &_ZTISt9bad_alloc.t);
    h();
  }
}

WEAK void *_Znwm(size_t size) { return allocate(size, 0); }
WEAK void *_Znam(size_t size) { return _Znwm(size); }
WEAK void *_ZnwmSt11align_val_t(size_t size, size_t align) { return allocate(size, align < 16 ? 16 : align); }
WEAK void *_ZnamSt11align_val_t(size_t size, size_t align) { return _ZnwmSt11align_val_t(size, align); }

// The nothrow forms call the others, which a program may have replaced.
#define NOTHROW(call)                  \
  void *p = NULL, *e;                  \
  int sel;                             \
  __andoc_try {                        \
    p = call;                          \
  } __andoc_catch(e, sel; 0;) {        \
    __cxa_begin_catch(e);              \
    __cxa_end_catch();                 \
  }                                    \
  return p

WEAK void *_ZnwmRKSt9nothrow_t(size_t size, const void *t) { (void)t; NOTHROW(_Znwm(size)); }
WEAK void *_ZnamRKSt9nothrow_t(size_t size, const void *t) { (void)t; NOTHROW(_Znam(size)); }
WEAK void *_ZnwmSt11align_val_tRKSt9nothrow_t(size_t size, size_t align, const void *t) {
  (void)t;
  NOTHROW(_ZnwmSt11align_val_t(size, align));
}
WEAK void *_ZnamSt11align_val_tRKSt9nothrow_t(size_t size, size_t align, const void *t) {
  (void)t;
  NOTHROW(_ZnamSt11align_val_t(size, align));
}

WEAK void _ZdlPv(void *p) { free(p); }
WEAK void _ZdaPv(void *p) { _ZdlPv(p); }
WEAK void _ZdlPvm(void *p, size_t size) { (void)size; _ZdlPv(p); }
WEAK void _ZdaPvm(void *p, size_t size) { (void)size; _ZdaPv(p); }
WEAK void _ZdlPvRKSt9nothrow_t(void *p, const void *t) { (void)t; _ZdlPv(p); }
WEAK void _ZdaPvRKSt9nothrow_t(void *p, const void *t) { (void)t; _ZdaPv(p); }
WEAK void _ZdlPvSt11align_val_t(void *p, size_t align) { (void)align; free_aligned(p); }
WEAK void _ZdaPvSt11align_val_t(void *p, size_t align) { _ZdlPvSt11align_val_t(p, align); }
WEAK void _ZdlPvmSt11align_val_t(void *p, size_t size, size_t align) {
  (void)size;
  _ZdlPvSt11align_val_t(p, align);
}
WEAK void _ZdaPvmSt11align_val_t(void *p, size_t size, size_t align) {
  (void)size;
  _ZdaPvSt11align_val_t(p, align);
}
WEAK void _ZdlPvSt11align_val_tRKSt9nothrow_t(void *p, size_t align, const void *t) {
  (void)t;
  _ZdlPvSt11align_val_t(p, align);
}
WEAK void _ZdaPvSt11align_val_tRKSt9nothrow_t(void *p, size_t align, const void *t) {
  (void)t;
  _ZdaPvSt11align_val_t(p, align);
}
