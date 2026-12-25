// vec.c - construction and destruction of arrays (__cxa_vec_*). An array on
// the heap may have a cookie before it, whose last word is the count.
#include "cxxabi.h"

void *_Znam(size_t);
void _ZdaPv(void *);
void __cxa_throw_bad_array_new_length(void) __attribute__((noreturn));

typedef void (*Construct)(void *);
typedef void (*Copy)(void *, void *);

// Destroys elements after an exception; another one is the end.
void __cxa_vec_cleanup(void *array, size_t n, size_t size, Destructor d) {
  void *e;
  int sel;
  if (!d)
    return;
  __andoc_try {
    for (char *p = (char *)array + n * size; p != array;)
      d(p -= size);
  } __andoc_catch(e, sel; 0;) {
    __cxa_begin_catch(e);
    _ZSt9terminatev();
  }
}

static void construct(char *to, char *from, size_t n, size_t size, Construct c, Copy copy, Destructor d) {
  size_t i = 0;
  void *e;
  int sel;
  __andoc_try {
    for (; i < n; i++)
      if (c)
        c(to + i * size);
      else if (copy)
        copy(to + i * size, from + i * size);
  } __andoc_catch(e, sel; ; cleanup) {
    __cxa_vec_cleanup(to, i, size, d);
    __andoc_resume;
  }
}

void __cxa_vec_ctor(void *array, size_t n, size_t size, Construct c, Destructor d) {
  construct(array, NULL, n, size, c, NULL, d);
}
void __cxa_vec_cctor(void *to, void *from, size_t n, size_t size, Copy copy, Destructor d) {
  construct(to, from, n, size, NULL, copy, d);
}

void __cxa_vec_dtor(void *array, size_t n, size_t size, Destructor d) {
  size_t i = n;
  void *e;
  int sel;
  if (!d)
    return;
  __andoc_try {
    while (i > 0) {
      i--;
      d((char *)array + i * size);
    }
  } __andoc_catch(e, sel; ; cleanup) {
    __cxa_vec_cleanup(array, i, size, d);
    __andoc_resume;
  }
}

// dealloc or dealloc_sized frees the memory if a constructor throws.
static void *new_array(size_t n, size_t size, size_t cookie, Construct c, Destructor d,
                       void *(*alloc)(size_t), void (*dealloc)(void *),
                       void (*dealloc_sized)(void *, size_t)) {
  size_t total;
  void *e;
  int sel;
  if (__builtin_mul_overflow(n, size, &total) || __builtin_add_overflow(total, cookie, &total))
    __cxa_throw_bad_array_new_length();
  char *p = alloc(total);
  if (!p)
    return NULL;
  char *array = p + cookie;
  if (cookie)
    ((size_t *)array)[-1] = n;
  __andoc_try {
    __cxa_vec_ctor(array, n, size, c, d);
  } __andoc_catch(e, sel; ; cleanup) {
    if (dealloc)
      dealloc(p);
    else if (dealloc_sized)
      dealloc_sized(p, total);
    __andoc_resume;
  }
  return array;
}

void *__cxa_vec_new2(size_t n, size_t size, size_t cookie, Construct c, Destructor d,
                     void *(*alloc)(size_t), void (*dealloc)(void *)) {
  return new_array(n, size, cookie, c, d, alloc, dealloc, NULL);
}
void *__cxa_vec_new3(size_t n, size_t size, size_t cookie, Construct c, Destructor d,
                     void *(*alloc)(size_t), void (*dealloc)(void *, size_t)) {
  return new_array(n, size, cookie, c, d, alloc, NULL, dealloc);
}
void *__cxa_vec_new(size_t n, size_t size, size_t cookie, Construct c, Destructor d) {
  return new_array(n, size, cookie, c, d, _Znam, _ZdaPv, NULL);
}

static void delete_array(char *array, size_t size, size_t cookie, Destructor d,
                         void (*dealloc)(void *), void (*dealloc_sized)(void *, size_t)) {
  if (!array)
    return;
  size_t n = cookie ? ((size_t *)array)[-1] : 0;
  void *e;
  int sel;
  __andoc_try {
    if (cookie)
      __cxa_vec_dtor(array, n, size, d);
  } __andoc_catch(e, sel; ; cleanup) {
    if (dealloc)
      dealloc(array - cookie);
    else
      dealloc_sized(array - cookie, n * size + cookie);
    __andoc_resume;
  }
  if (dealloc)
    dealloc(array - cookie);
  else
    dealloc_sized(array - cookie, n * size + cookie);
}

void __cxa_vec_delete2(void *array, size_t size, size_t cookie, Destructor d, void (*dealloc)(void *)) {
  delete_array(array, size, cookie, d, dealloc, NULL);
}
void __cxa_vec_delete3(void *array, size_t size, size_t cookie, Destructor d,
                       void (*dealloc)(void *, size_t)) {
  delete_array(array, size, cookie, d, NULL, dealloc);
}
void __cxa_vec_delete(void *array, size_t size, size_t cookie, Destructor d) {
  delete_array(array, size, cookie, d, _ZdaPv, NULL);
}
