// stdexcept.c - std::exception and the exceptions that the runtime throws.
#include "cxxabi.h"

static void keep(void *p) { (void)p; }

// Everything of class std::<name> but its type_info. m: the mangled name.
#define MEMBERS(m, name)                                                      \
  void _ZN##m##D1Ev(void *) __attribute__((alias("keep")));                   \
  void _ZN##m##D2Ev(void *) __attribute__((alias("keep")));                   \
  void _ZN##m##D0Ev(void *p) { free(p); }                                     \
  const char *_ZNK##m##4whatEv(const void *p) { (void)p; return name; }       \
  const char _ZTS##m[] = #m;                                                  \
  void *const _ZTV##m[5] = {NULL, (void *)&_ZTI##m, _ZN##m##D1Ev, _ZN##m##D0Ev, _ZNK##m##4whatEv}
#define DERIVED(m, name, base)                                                \
  MEMBERS(m, name);                                                           \
  const SiClass _ZTI##m = {{&_ZTVN10__cxxabiv120__si_class_type_infoE[2], _ZTS##m}, base}

MEMBERS(St9exception, "std::exception");
const TypeInfo _ZTISt9exception = {&_ZTVN10__cxxabiv117__class_type_infoE[2], _ZTSSt9exception};
DERIVED(St9bad_alloc, "std::bad_alloc", &_ZTISt9exception);
DERIVED(St20bad_array_new_length, "std::bad_array_new_length", &_ZTISt9bad_alloc.t);
DERIVED(St8bad_cast, "std::bad_cast", &_ZTISt9exception);
DERIVED(St10bad_typeid, "std::bad_typeid", &_ZTISt9exception);
DERIVED(St13bad_exception, "std::bad_exception", &_ZTISt9exception);
