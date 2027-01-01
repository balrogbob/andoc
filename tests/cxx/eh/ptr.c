// ptr.c - the functions below std::exception_ptr, guards of static variables
// used by several threads, and destructors of thread_local objects.
// native: skip needs pthreads
#include "eh.h"
#include <pthread.h>
#include <unistd.h>

extern void *__cxa_current_primary_exception(void);
extern void __cxa_rethrow_primary_exception(void *);
extern void __cxa_increment_exception_refcount(void *);
extern void __cxa_decrement_exception_refcount(void *);
extern int __cxa_guard_acquire(long *);
extern void __cxa_guard_release(long *);
extern void __cxa_guard_abort(long *);
extern int __cxa_thread_atexit(void (*)(void *), void *, void *);
extern int uncaught(void) __asm__("_ZSt19uncaught_exceptionsv");
extern void *__dso_handle;

static void destroy(void *p) { printf("destroyed %d\n", *(int *)p); }
static NOINLINE void throw_object(int v) {
  int *p = __cxa_allocate_exception(sizeof(int));
  *p = v;
  __cxa_throw(p, _ZTIi, destroy);
}

static void *kept;
static void *other_thread(void *arg) {
  TRY { __cxa_rethrow_primary_exception(kept); } CATCH(_ZTIi, printf("other thread: %d\n", *(int *)e);)
  return NULL;
}

static long guard;
static int runs, value;
static void *once(void *arg) {
  if (!(__atomic_load_n((char *)&guard, __ATOMIC_ACQUIRE)) && __cxa_guard_acquire(&guard)) {
    usleep(2000);
    if (__atomic_add_fetch(&runs, 1, __ATOMIC_SEQ_CST) < 3) {
      __cxa_guard_abort(&guard);    // as for an initializer that throws
      return once(arg);
    }
    value = 42;
    __cxa_guard_release(&guard);
  }
  return (void *)(long)value;
}

static void bye(void *p) { printf("thread_local %s\n", (char *)p); }
static void *with_local(void *arg) {
  __cxa_thread_atexit(bye, "first", &__dso_handle);
  __cxa_thread_atexit(bye, "second", &__dso_handle);
  return NULL;
}

int main(void) {
  pthread_t t[8];
  TRY { throw_object(1); } CATCH(_ZTIi, kept = __cxa_current_primary_exception(); puts("kept");)
  puts("handler left");
  for (int i = 0; i < 2; i++)
    TRY { __cxa_rethrow_primary_exception(kept); } CATCH(_ZTIi, printf("again %d, %d in flight\n", *(int *)e, uncaught());)
  pthread_create(&t[0], NULL, other_thread, NULL);
  pthread_join(t[0], NULL);
  __cxa_increment_exception_refcount(kept);
  __cxa_decrement_exception_refcount(kept);
  puts("last reference");
  __cxa_decrement_exception_refcount(kept);
  printf("none: %d\n", __cxa_current_primary_exception() == NULL);

  long sum = 0;
  for (int i = 0; i < 8; i++)
    pthread_create(&t[i], NULL, once, NULL);
  for (int i = 0; i < 8; i++) {
    void *r;
    pthread_join(t[i], &r);
    sum += (long)r;
  }
  printf("initialized after %d runs, sum %ld\n", runs, sum);
  pthread_create(&t[0], NULL, with_local, NULL);
  pthread_join(t[0], NULL);
}
