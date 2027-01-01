// guard.c - initialization of static locals, and destruction of thread_local
// variables. The first byte of a guard tells that the variable is ready (the
// compiler tests it); the second that a thread is at it, which the last four
// identify.
#include "cxxabi.h"

typedef struct { unsigned char ready, busy, pad[2]; uint32_t owner; } Guard;

#if defined(__ANDOC_WINDOWS__) && !defined(__ANDOC_POSIX__)
// SRWLOCK and CONDITION_VARIABLE
static void *mutex, *changed;
void AcquireSRWLockExclusive(void **);
void ReleaseSRWLockExclusive(void **);
int SleepConditionVariableSRW(void **, void **, unsigned ms, unsigned flags);
void WakeAllConditionVariable(void **);
#define pthread_mutex_lock AcquireSRWLockExclusive
#define pthread_mutex_unlock ReleaseSRWLockExclusive
#define pthread_cond_wait(c, m) SleepConditionVariableSRW(c, m, ~0u, 0)
#define pthread_cond_broadcast WakeAllConditionVariable
#else
// All guards share a mutex and a condition variable, in memory that is large
// enough for any C library's (all zero: the static initializer on glibc and
// bionic).
static union { long align; char size[64]; } mutex, changed;
int pthread_mutex_lock(void *);
int pthread_mutex_unlock(void *);
int pthread_cond_wait(void *, void *);
int pthread_cond_broadcast(void *);
#endif

static uint32_t this_thread(void) { return (uint32_t)((uintptr_t)__cxa_get_globals() >> 3); }

int __cxa_guard_acquire(Guard *g) {
  if (__atomic_load_n(&g->ready, __ATOMIC_ACQUIRE))
    return 0;
  pthread_mutex_lock(&mutex);
  while (g->busy) {
    if (g->owner == this_thread()) {
      static const char msg[] = "a static variable's initialization uses the variable\n";
      write(2, msg, sizeof msg - 1);
      abort();
    }
    pthread_cond_wait(&changed, &mutex);
  }
  bool ready = g->ready;
  if (!ready) {
    g->busy = 1;
    g->owner = this_thread();
  }
  pthread_mutex_unlock(&mutex);
  return !ready;
}

static void finish(Guard *g, bool ready) {
  pthread_mutex_lock(&mutex);
  g->busy = 0;
  __atomic_store_n(&g->ready, ready, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&mutex);
  pthread_cond_broadcast(&changed);
}
void __cxa_guard_release(Guard *g) { finish(g, true); }
void __cxa_guard_abort(Guard *g) { finish(g, false); }

#ifndef __ANDOC_WINDOWS__   // there it is in exit_win.c
int __cxa_thread_atexit_impl(Destructor, void *, void *);
int __cxa_thread_atexit(Destructor d, void *obj, void *module) {
  return __cxa_thread_atexit_impl(d, obj, module);
}
#endif
