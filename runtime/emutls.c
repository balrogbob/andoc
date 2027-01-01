// emutls.c - emulated thread-local storage for Android before API 29.
//
// Bionic's dynamic linker supports ELF TLS only from API 29. For older
// targets compilers emit, for each __thread variable `x`, a control block
// `__emutls_v.x` and (when it has a non-zero initializer) a template
// `__emutls_t.x`, and turn every access into
//   __emutls_get_address(&__emutls_v.x)
// This is the same interface and control-block layout as compiler-rt's
// emutls (libclang_rt.builtins), so objects from andoc and from the NDK's
// clang interoperate.
//
// Compiled only for Android targets; it uses no system headers (the runtime
// is built with andoc's own headers only).
#if defined(__ANDROID__)

typedef __SIZE_TYPE__ size_t;
typedef __UINTPTR_TYPE__ uintptr_t;

typedef struct emutls_control {
  size_t size;       // object size
  size_t align;      // object alignment
  union {
    uintptr_t index; // 1-based slot index, 0 until first use
    void *address;
  } object;
  void *value;       // template (initial bytes), or 0 for zero-filled
} emutls_control;

// Bionic declarations (pthread_key_t and pthread_once_t are int there).
typedef int pthread_key_t;
typedef int pthread_once_t;
int pthread_key_create(pthread_key_t *key, void (*destructor)(void *));
void *pthread_getspecific(pthread_key_t key);
int pthread_setspecific(pthread_key_t key, const void *value);
int pthread_once(pthread_once_t *once, void (*fn)(void));
int posix_memalign(void **out, size_t align, size_t size);
void *realloc(void *p, size_t size);
void free(void *p);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void abort(void);

// Per-thread table of objects, indexed by control->object.index - 1.
typedef struct emutls_array {
  size_t len;
  void *data[];
} emutls_array;

static pthread_key_t emutls_key;
static pthread_once_t emutls_once;
static uintptr_t emutls_next_index;   // last index handed out

static void emutls_destroy(void *p) {
  emutls_array *a = p;
  for (size_t i = 0; i < a->len; i++)
    free(a->data[i]);
  free(a);
}

static void emutls_init(void) {
  if (pthread_key_create(&emutls_key, emutls_destroy) != 0)
    abort();
}

static uintptr_t emutls_index(emutls_control *c) {
  uintptr_t idx = __atomic_load_n(&c->object.index, __ATOMIC_ACQUIRE);
  if (idx)
    return idx;
  // First use of this variable in the process: take the next index. Two
  // threads may race here; the loser adopts the winner's index.
  uintptr_t mine = __atomic_add_fetch(&emutls_next_index, 1, __ATOMIC_ACQ_REL);
  uintptr_t expected = 0;
  if (__atomic_compare_exchange_n(&c->object.index, &expected, mine, 0,
                                  __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    return mine;
  return expected;   // an unused index is simply skipped
}

static void *emutls_new_object(emutls_control *c) {
  size_t align = c->align < sizeof(void *) ? sizeof(void *) : c->align;
  void *p = 0;
  if (posix_memalign(&p, align, c->size ? c->size : 1) != 0)
    abort();
  if (c->value)
    memcpy(p, c->value, c->size);
  else
    memset(p, 0, c->size);
  return p;
}

void *__emutls_get_address(emutls_control *c) {
  uintptr_t idx = emutls_index(c);
  pthread_once(&emutls_once, emutls_init);
  emutls_array *a = pthread_getspecific(emutls_key);
  if (!a || a->len < idx) {
    size_t old = a ? a->len : 0;
    size_t len = old ? old : 16;
    while (len < idx)
      len *= 2;
    emutls_array *b = realloc(a, sizeof(emutls_array) + len * sizeof(void *));
    if (!b)
      abort();
    memset(b->data + old, 0, (len - old) * sizeof(void *));
    b->len = len;
    a = b;
    pthread_setspecific(emutls_key, a);
  }
  void **slot = &a->data[idx - 1];
  if (!*slot)
    *slot = emutls_new_object(c);
  return *slot;
}

#elif defined(_WIN32) || defined(__ANDOC_WINDOWS__)
// Native Windows (x86_64). The same control block and interface as above,
// with the Windows primitives in place of pthreads: FLS slots hold the
// per-thread table, and FlsAlloc's callback frees it when the thread exits.
// The objects come from _aligned_malloc, since their alignment can exceed
// 16 bytes. Declared here rather than from the headers, as above.
typedef __SIZE_TYPE__ size_t;
typedef __UINTPTR_TYPE__ uintptr_t;

typedef struct emutls_control {
  size_t size;       // object size
  size_t align;      // object alignment
  union {
    uintptr_t index; // 1-based slot index, 0 until first use
    void *address;
  } object;
  void *value;       // template (initial bytes), or 0 for zero-filled
} emutls_control;

typedef struct emutls_once {   // INIT_ONCE
  void *ptr;
} emutls_once;

unsigned int FlsAlloc(void (*callback)(void *));
void *FlsGetValue(unsigned int index);
int FlsSetValue(unsigned int index, void *value);
int InitOnceExecuteOnce(emutls_once *once,
                        int (*fn)(emutls_once *, void *, void **),
                        void *parameter, void **context);
void *_aligned_malloc(size_t size, size_t alignment);
void _aligned_free(void *p);
void *realloc(void *p, size_t size);
void free(void *p);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void abort(void);

// The destructors of C++ thread_local objects (runtime/cxx/exit_win.c), if the
// module has any. They may still use all of the thread's variables.
void __andoc_thread_dtors(void) __attribute__((weak));

#define EMUTLS_FLS_OUT_OF_INDEXES 0xFFFFFFFFu

// Per-thread table of objects, indexed by control->object.index - 1.
typedef struct emutls_array {
  size_t len;
  void *data[];
} emutls_array;

static unsigned int emutls_key;
static emutls_once emutls_once_state;
static uintptr_t emutls_next_index;   // last index handed out

static void emutls_destroy(void *p) {
  if (!p)
    return;
  if (__andoc_thread_dtors) {
    FlsSetValue(emutls_key, p);
    __andoc_thread_dtors();
    p = FlsGetValue(emutls_key);
    FlsSetValue(emutls_key, 0);
  }
  emutls_array *a = p;
  for (size_t i = 0; i < a->len; i++)
    _aligned_free(a->data[i]);
  free(a);
}

static int emutls_init_fn(emutls_once *once, void *parameter, void **context) {
  (void)once;
  (void)parameter;
  (void)context;
  emutls_key = FlsAlloc(emutls_destroy);
  return emutls_key != EMUTLS_FLS_OUT_OF_INDEXES;
}

static uintptr_t emutls_index(emutls_control *c) {
  uintptr_t idx = __atomic_load_n(&c->object.index, __ATOMIC_ACQUIRE);
  if (idx)
    return idx;
  // First use of this variable in the process: take the next index. Two
  // threads may race here; the loser adopts the winner's index.
  uintptr_t mine = __atomic_add_fetch(&emutls_next_index, 1, __ATOMIC_ACQ_REL);
  uintptr_t expected = 0;
  if (__atomic_compare_exchange_n(&c->object.index, &expected, mine, 0,
                                  __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    return mine;
  return expected;   // an unused index is simply skipped
}

static void *emutls_new_object(emutls_control *c) {
  size_t align = c->align < sizeof(void *) ? sizeof(void *) : c->align;
  void *p = _aligned_malloc(c->size ? c->size : 1, align);
  if (!p)
    abort();
  if (c->value)
    memcpy(p, c->value, c->size);
  else
    memset(p, 0, c->size);
  return p;
}

void *__emutls_get_address(emutls_control *c) {
  uintptr_t idx = emutls_index(c);
  if (!InitOnceExecuteOnce(&emutls_once_state, emutls_init_fn, 0, 0))
    abort();
  emutls_array *a = FlsGetValue(emutls_key);
  if (!a || a->len < idx) {
    size_t old = a ? a->len : 0;
    size_t len = old ? old : 16;
    while (len < idx)
      len *= 2;
    emutls_array *b = realloc(a, sizeof(emutls_array) + len * sizeof(void *));
    if (!b)
      abort();
    memset(b->data + old, 0, (len - old) * sizeof(void *));
    b->len = len;
    a = b;
    FlsSetValue(emutls_key, a);
  }
  void **slot = &a->data[idx - 1];
  if (!*slot)
    *slot = emutls_new_object(c);
  return *slot;
}

#else
// Neither Android nor Windows: ELF TLS is used; nothing to provide (keeps the
// object non-empty).
typedef int emutls_unused;
#endif
