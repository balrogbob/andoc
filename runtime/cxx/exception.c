// exception.c - throwing and catching (Itanium C++ ABI, level II).
#include "cxxabi.h"

static _Thread_local Globals globals;
Globals *__cxa_get_globals(void) { return &globals; }
Globals *__cxa_get_globals_fast(void) { return &globals; }

// --- Memory --------------------------------------------------------------------

// Used when malloc fails: std::bad_alloc must still be thrown.
enum { SPARE = 8, SPARE_SIZE = 1024 };
static _Alignas(16) char spare[SPARE][SPARE_SIZE];
static unsigned spare_used;        // one bit each

static void release_malloc(Exception *x) { free(x); }
static void release_spare(Exception *x) {
  __atomic_fetch_and(&spare_used, ~(1u << (((char *)x - spare[0]) / SPARE_SIZE)), __ATOMIC_RELEASE);
}

static Exception *new_exception(size_t size) {
  size += sizeof(Exception);
  Exception *x = malloc(size);
  void (*release)(Exception *) = release_malloc;
  for (int i = 0; !x && i < SPARE && size <= SPARE_SIZE; i++)
    if (!(__atomic_fetch_or(&spare_used, 1u << i, __ATOMIC_ACQUIRE) >> i & 1)) {
      x = (Exception *)spare[i];
      release = release_spare;
    }
  if (!x)
    _ZSt9terminatev();
  memset(x, 0, sizeof *x);
  x->release = release;
  return x;
}

void *__cxa_allocate_exception(size_t size) { return new_exception(size) + 1; }

void __cxa_free_exception(void *obj) {
  Exception *x = (Exception *)obj - 1;
  x->release(x);
}

void __cxa_increment_exception_refcount(void *obj) {
  if (obj)
    __atomic_fetch_add(&((Exception *)obj - 1)->refs, 1, __ATOMIC_RELAXED);
}

void __cxa_decrement_exception_refcount(void *obj) {
  if (!obj)
    return;
  Exception *x = (Exception *)obj - 1;
  if (__atomic_sub_fetch(&x->refs, 1, __ATOMIC_ACQ_REL) != 0)
    return;
  if (x->destructor)
    x->destructor(obj);
  x->release(x);
}

static void delete_exception(_Unwind_Reason_Code why, struct _Unwind_Exception *e) {
  Exception *x = of_unwind(e);
  if (why != _URC_FOREIGN_EXCEPTION_CAUGHT && why != _URC_NO_REASON)
    andoc_terminate(x->terminate);
  void *obj = object_of(x);
  if (x->primary)
    x->release(x);
  __cxa_decrement_exception_refcount(obj);
}

// --- Handlers ------------------------------------------------------------------

static void default_terminate(void) __attribute__((noreturn));
static Handler terminate_handler = default_terminate;
static Handler unexpected_handler = _ZSt9terminatev;

Handler _ZSt13get_terminatev(void) { return __atomic_load_n(&terminate_handler, __ATOMIC_ACQUIRE); }
Handler _ZSt13set_terminatePFvvE(Handler h) {
  return __atomic_exchange_n(&terminate_handler, h ? h : default_terminate, __ATOMIC_ACQ_REL);
}
Handler _ZSt14get_unexpectedv(void) { return __atomic_load_n(&unexpected_handler, __ATOMIC_ACQUIRE); }
Handler _ZSt14set_unexpectedPFvvE(Handler h) {
  return __atomic_exchange_n(&unexpected_handler, h ? h : _ZSt9terminatev, __ATOMIC_ACQ_REL);
}

void andoc_terminate(Handler h) {
  if (!h)
    h = _ZSt13get_terminatev();
  void *e;
  int sel;
  __andoc_try {
    h();
  } __andoc_catch(e, sel; 0;) {
    __cxa_begin_catch(e);
  }
  abort();
}

void _ZSt9terminatev(void) { andoc_terminate(NULL); }
void _ZSt10unexpectedv(void) {
  _ZSt14get_unexpectedv()();
  _ZSt9terminatev();
}

static void print(const char *s) { write(2, s, strlen(s)); }

char *__cxa_demangle(const char *, char *, size_t *, int *);

static void default_terminate(void) {
  Exception *x = globals.caught;
  print("terminate called");
  if (x && !is_ours(&x->unwind)) {
    print(" after throwing a foreign exception");
  } else if (x) {
    print(" after throwing an instance of '");
    const char *name = x->type->name + (*x->type->name == '*');
    char *type = __cxa_demangle(name, NULL, NULL, NULL);
    print(type ? type : name);
    print("'");
    void *obj = object_of(x);
    if (!andoc_is_pointer(x->type) && andoc_can_catch(&_ZTISt9exception, x->type, &obj)) {
      print("\n  what():  ");
      print((*(const char *(***)(void *))obj)[2](obj));
    }
  }
  print("\n");
  abort();
}

// --- Throw and catch -------------------------------------------------------------

static void raise(Exception *x) __attribute__((noreturn));
static void raise(Exception *x) {
  x->unexpected = _ZSt14get_unexpectedv();
  x->terminate = _ZSt13get_terminatev();
  x->unwind.exception_class = OUR_CLASS;
  x->unwind.exception_cleanup = delete_exception;
  x->uncaught = &globals.uncaught;
  globals.uncaught++;
  _Unwind_RaiseException(&x->unwind);
  __cxa_begin_catch(&x->unwind);   // no handler
  andoc_terminate(x->terminate);
}

void *__cxa_init_primary_exception(void *obj, const TypeInfo *type, Destructor d) {
  Exception *x = (Exception *)obj - 1;
  x->type = type;
  x->destructor = d;
  return x;
}

void __cxa_throw(void *obj, const TypeInfo *type, Destructor d) {
  Exception *x = __cxa_init_primary_exception(obj, type, d);
  x->refs = 1;
  raise(x);
}

void *__cxa_get_exception_ptr(struct _Unwind_Exception *e) { return of_unwind(e)->adjusted; }

void *__cxa_begin_catch(struct _Unwind_Exception *e) {
  Globals *g = &globals;
  Exception *x = of_unwind(e);
  if (!is_ours(e)) {
    if (g->caught)       // it has no place for a link to the others
      _ZSt9terminatev();
    g->caught = x;
    return NULL;
  }
  x->handlers = x->handlers < 0 ? -x->handlers + 1 : x->handlers + 1;
  --*x->uncaught;
  if (g->caught != x) {
    x->next_caught = g->caught;
    g->caught = x;
  }
  return x->adjusted;
}

void __cxa_end_catch(void) {
  Globals *g = &globals;
  Exception *x = g->caught;
  if (!x)
    return;
  if (!is_ours(&x->unwind)) {
    g->caught = NULL;
    _Unwind_DeleteException(&x->unwind);
  } else if (x->handlers < 0) {   // thrown again: it lives on
    if (++x->handlers == 0)
      g->caught = x->next_caught;
  } else if (--x->handlers == 0) {
    g->caught = x->next_caught;
    _Unwind_DeleteException(&x->unwind);
  }
}

void __cxa_rethrow(void) {
  Exception *x = globals.caught;
  if (x) {
    if (is_ours(&x->unwind)) {
      x->handlers = -x->handlers;
      ++*x->uncaught;
    } else {
      globals.caught = NULL;
    }
    _Unwind_Resume_or_Rethrow(&x->unwind);
    __cxa_begin_catch(&x->unwind);
  }
  _ZSt9terminatev();
}

const TypeInfo *__cxa_current_exception_type(void) {
  Exception *x = globals.caught;
  return x && is_ours(&x->unwind) ? x->type : NULL;
}

int _ZSt19uncaught_exceptionsv(void) { return (int)globals.uncaught; }
bool _ZSt18uncaught_exceptionv(void) { return globals.uncaught != 0; }

// noexcept, as gcc compiles it.
void __cxa_call_terminate(struct _Unwind_Exception *e) {
  Handler h = NULL;
  if (e) {
    __cxa_begin_catch(e);
    if (is_ours(e))
      h = of_unwind(e)->terminate;
  }
  andoc_terminate(h);
}

// An exception that a dynamic exception specification does not allow.
void __cxa_call_unexpected(struct _Unwind_Exception *e) {
  __cxa_begin_catch(e);
  if (is_ours(e))
    of_unwind(e)->unexpected();
  andoc_terminate(is_ours(e) ? of_unwind(e)->terminate : NULL);
}

// --- std::exception_ptr -----------------------------------------------------------

// The object of the exception being handled, with a reference to it, or NULL.
void *__cxa_current_primary_exception(void) {
  Exception *x = globals.caught;
  if (!x || !is_ours(&x->unwind))
    return NULL;
  void *obj = object_of(x);
  __cxa_increment_exception_refcount(obj);
  return obj;
}

// Returns only if obj is NULL.
void __cxa_rethrow_primary_exception(void *obj) {
  if (!obj)
    return;
  Exception *x = new_exception(0);
  x->primary = (Exception *)obj - 1;
  x->type = x->primary->type;
  __cxa_increment_exception_refcount(obj);
  raise(x);
}

// --- Errors that the compiler finds at run time -----------------------------------

void andoc_throw_plain(void *const *vtable, const TypeInfo *type) {
  void *const **obj = __cxa_allocate_exception(sizeof *obj);
  *obj = vtable + 2;
  __cxa_throw(obj, type, NULL);
}
void __cxa_bad_cast(void) { andoc_throw_plain(_ZTVSt8bad_cast, &_ZTISt8bad_cast.t); }
void __cxa_bad_typeid(void) { andoc_throw_plain(_ZTVSt10bad_typeid, &_ZTISt10bad_typeid.t); }
void __cxa_throw_bad_array_new_length(void) {
  andoc_throw_plain(_ZTVSt20bad_array_new_length, &_ZTISt20bad_array_new_length.t);
}
void __cxa_pure_virtual(void) {
  print("pure virtual method called\n");
  _ZSt9terminatev();
}
void __cxa_deleted_virtual(void) {
  print("deleted virtual method called\n");
  _ZSt9terminatev();
}
