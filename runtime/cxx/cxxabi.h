// cxxabi.h - what the files of the C++ runtime share. They are plain C, so
// C++ entities have their mangled names. Everything is hidden: each module
// that contains C++ code has a copy, and nothing here relies on being the only
// one in the process.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <unwind.h>

// The C library, without its headers: the archive serves Android and glibc.
void abort(void) __attribute__((noreturn));
void *malloc(size_t);
void *calloc(size_t, size_t);
void free(void *);
int posix_memalign(void **, size_t, size_t);
#if defined(__ANDOC_WINDOWS__) && !defined(__ANDOC_POSIX__)
void *_aligned_malloc(size_t, size_t);
void _aligned_free(void *);
#define posix_memalign(p, align, size) (!(*(p) = _aligned_malloc(size, align)))
#define free_aligned _aligned_free
#else
#define free_aligned free
#endif
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
size_t strlen(const char *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
long write(int, const void *, size_t);

// size_t is unsigned long long there, and so are these names.
#if __SIZEOF_LONG__ == 4
#define _Znwm _Znwy
#define _Znam _Znay
#define _ZnwmSt11align_val_t _ZnwySt11align_val_t
#define _ZnamSt11align_val_t _ZnaySt11align_val_t
#define _ZnwmRKSt9nothrow_t _ZnwyRKSt9nothrow_t
#define _ZnamRKSt9nothrow_t _ZnayRKSt9nothrow_t
#define _ZnwmSt11align_val_tRKSt9nothrow_t _ZnwySt11align_val_tRKSt9nothrow_t
#define _ZnamSt11align_val_tRKSt9nothrow_t _ZnaySt11align_val_tRKSt9nothrow_t
#define _ZdlPvm _ZdlPvy
#define _ZdaPvm _ZdaPvy
#define _ZdlPvmSt11align_val_t _ZdlPvySt11align_val_t
#define _ZdaPvmSt11align_val_t _ZdaPvySt11align_val_t
#endif

typedef void (*Handler)(void);
typedef void (*Destructor)(void *);

// A std::type_info. Those made by a compiler have more members (typeinfo.c).
typedef struct TypeInfo {
  const void *vtable;
  const char *name;           // a leading '*': local to a file, so equal only to itself
} TypeInfo;

bool andoc_type_equal(const TypeInfo *a, const TypeInfo *b);
// Whether a handler for `want` catches an object of type `thrown`. *obj is the
// object (for a pointer type: the pointer's value), and becomes what the
// handler gets.
bool andoc_can_catch(const TypeInfo *want, const TypeInfo *thrown, void **obj);
bool andoc_is_pointer(const TypeInfo *t);

// What precedes the object of an exception of ours. One that std::exception_ptr
// throws again has no object of its own but refers to the first one.
typedef struct Exception {
  int64_t refs;
  const TypeInfo *type;
  Destructor destructor;
  Handler unexpected, terminate;   // at the time of the throw
  struct Exception *next_caught;
  struct Exception *primary;       // the one with the object, if it is not this one
  void *adjusted;                  // the object as the handler that was found sees it
  unsigned *uncaught;              // the counter of the module and thread that threw it
  void (*release)(struct Exception *);
  int handlers;                    // handlers it is in; negative once thrown again
  struct _Unwind_Exception unwind; // at the end: the object follows it
} Exception;

#define OUR_CLASS 0x414e444f432b2b00u       // "ANDOC++\0"

static inline bool is_ours(const struct _Unwind_Exception *e) {
  return e->exception_class == OUR_CLASS;
}
static inline Exception *of_unwind(struct _Unwind_Exception *e) {
  return (Exception *)((char *)e - offsetof(Exception, unwind));
}
static inline void *object_of(Exception *x) { return (x->primary ? x->primary : x) + 1; }

typedef struct {
  Exception *caught;               // the innermost one being handled
  unsigned uncaught;
} Globals;
Globals *__cxa_get_globals(void);

void *__cxa_allocate_exception(size_t size);
void __cxa_free_exception(void *obj);
void __cxa_throw(void *obj, const TypeInfo *type, Destructor d) __attribute__((noreturn));
void *__cxa_begin_catch(struct _Unwind_Exception *e);
void __cxa_end_catch(void);
void __cxa_rethrow(void) __attribute__((noreturn));
void andoc_terminate(Handler h) __attribute__((noreturn));

void _ZSt9terminatev(void) __attribute__((noreturn));      // std::terminate()
typedef struct { TypeInfo t; const TypeInfo *base; } SiClass;   // __si_class_type_info
extern void *const _ZTVN10__cxxabiv117__class_type_infoE[4];
extern void *const _ZTVN10__cxxabiv120__si_class_type_infoE[4];
extern const TypeInfo _ZTISt9exception;
extern const SiClass _ZTISt9bad_alloc, _ZTISt20bad_array_new_length;
extern const SiClass _ZTISt8bad_cast, _ZTISt10bad_typeid, _ZTISt13bad_exception;
extern void *const _ZTVSt9bad_alloc[5], *const _ZTVSt20bad_array_new_length[5];
extern void *const _ZTVSt8bad_cast[5], *const _ZTVSt10bad_typeid[5];

// Throws an object that is only a vtable pointer.
void andoc_throw_plain(void *const *vtable, const TypeInfo *type) __attribute__((noreturn));
