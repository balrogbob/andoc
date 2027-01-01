/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* pthread_thread.c - thread lifecycle, thread-specific data, once, attributes,
 * cleanup handlers and cancellation for the POSIX layer.
 *
 * A pthread_t is the address of a `px_thread` record. Threads made by
 * pthread_create are started suspended with _beginthreadex, so the record's
 * handle is in place before the thread runs. Foreign threads (ones not made
 * by pthread_create) get a detached record the first time they call a
 * pthread function; its FLS slot's callback retires it at thread exit, so
 * their key destructors run too.
 *
 * Thread exit (return from the start routine, or pthread_exit) runs the
 * pending cleanup handlers, then the key destructors (up to
 * PTHREAD_DESTRUCTOR_ITERATIONS rounds), then retires the record. pthread_exit
 * does not unwind the C frames above it: andoc C has no unwinding, so code
 * after the call is never reached and locals are simply abandoned. */
#include "pthread_internal.h"
#include <signal.h>

/* Set once FlsAlloc has been done; the index is read without a lock after that. */
PX_DWORD px_fls_index;
static unsigned int px_fls_ready;
static PX_INIT_ONCE px_fls_once;

/* Guards the joinable/detached/exited transitions of every record. */
static PX_SRWLOCK px_thr_lock;

/* Key table. gen changes on every create and delete, so values left in a
 * thread from an earlier use of the same index are ignored. */
static struct {
  unsigned int used;
  unsigned int gen;
  void (*dtor)(void *);
} px_keys[PTHREAD_KEYS_MAX];
static PX_SRWLOCK px_keys_lock;

static void px_thread_retire(px_thread *t, void *retval);

static void px_fls_callback(void *value) {
  if (value)
    px_thread_retire((px_thread *)value, NULL);
}

static void px_ensure_fls(void) {
  if (__atomic_load_n(&px_fls_ready, __ATOMIC_ACQUIRE))
    return;
  PX_BOOL pending = 0;
  void *ctx = NULL;
  if (InitOnceBeginInitialize(&px_fls_once, 0, &pending, &ctx) && pending) {
    px_fls_index = FlsAlloc(px_fls_callback);
    __atomic_store_n(&px_fls_ready, 1, __ATOMIC_RELEASE);
    InitOnceComplete(&px_fls_once, 0, NULL);
  } else {
    /* Another thread is initialising; InitOnceBeginInitialize waited for it. */
    while (!__atomic_load_n(&px_fls_ready, __ATOMIC_ACQUIRE))
      SwitchToThread();
  }
}

px_thread *px_from_pthread(pthread_t t) { return (px_thread *)(uintptr_t)t; }

unsigned long px_owner_id(px_thread *t) { return (unsigned long)(uintptr_t)t; }

px_thread *px_self(void) {
  px_ensure_fls();
  px_thread *t = (px_thread *)FlsGetValue(px_fls_index);
  if (!t) {
    t = (px_thread *)calloc(1, sizeof *t);
    if (!t)
      abort();
    t->detached = 1;
    t->tid = GetCurrentThreadId();
    FlsSetValue(px_fls_index, t);
  }
  return t;
}

/* The destructors of C++ thread_local objects, if the program has any. */
void __andoc_thread_dtors(void) __attribute__((weak));

/* Cleanup handlers, those destructors, then key destructors, for the calling
 * thread. */
static void px_run_cleanup_and_keys(px_thread *t) {
  while (t->cleanup) {
    struct __pthread_cleanup_frame *f = t->cleanup;
    t->cleanup = f->__prev;
    f->__routine(f->__arg);
  }
  if (__andoc_thread_dtors)
    __andoc_thread_dtors();
  if (!t->keyvals)
    return;
  for (int round = 0; round < PTHREAD_DESTRUCTOR_ITERATIONS; round++) {
    int any = 0;
    for (unsigned int k = 0; k < PTHREAD_KEYS_MAX; k++) {
      struct px_keyval *e = &t->keyvals[k];
      void (*dtor)(void *) = px_keys[k].dtor;
      if (e->value && dtor && e->gen == __atomic_load_n(&px_keys[k].gen, __ATOMIC_ACQUIRE)) {
        void *v = e->value;
        e->value = NULL;
        any = 1;
        dtor(v);
      }
    }
    if (!any)
      break;
  }
}

/* Marks the thread exited and frees its record if nobody will join it.
 * The FLS slot is cleared under the lock so the FLS callback, which runs
 * after this for pthread-created threads, finds nothing to free. */
static void px_thread_retire(px_thread *t, void *retval) {
  if (retval)
    t->retval = retval;
  px_run_cleanup_and_keys(t);
  AcquireSRWLockExclusive(&px_thr_lock);
  FlsSetValue(px_fls_index, NULL);
  t->exited = 1;
  unsigned int detached = t->detached;
  PX_HANDLE h = t->handle;
  ReleaseSRWLockExclusive(&px_thr_lock);
  if (detached) {
    if (h)
      CloseHandle(h);
    free(t);
  }
}

void px_thread_finish(px_thread *t, void *retval) { px_thread_retire(t, retval); }

static unsigned px_thread_main(void *arg) {
  px_thread *t = (px_thread *)arg;
  FlsSetValue(px_fls_index, t);
  __px_sig_attach();
  void *r = t->start(t->arg);
  px_thread_retire(t, r);
  return 0;
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg) {
  if (!thread || !start_routine)
    return EINVAL;
  struct px_attr {
    unsigned int detachstate, inherit, scope;
    int policy, priority;
    size_t stacksize, guardsize;
    void *stackaddr;
  };
  unsigned int detached = 0;
  unsigned int stack = 0;
  if (attr) {
    const struct px_attr *a = (const struct px_attr *)attr;
    detached = a->detachstate == PTHREAD_CREATE_DETACHED;
    if (a->stacksize > 0xffffffffu)
      return EINVAL;
    stack = (unsigned int)a->stacksize;
  }
  px_thread *t = (px_thread *)calloc(1, sizeof *t);
  if (!t)
    return EAGAIN;
  px_ensure_fls();
  t->start = start_routine;
  t->arg = arg;
  t->detached = detached;
  unsigned int tid = 0;
  /* Suspended until the handle is stored: the thread may finish (and free
   * the record, if detached) as soon as it runs. */
  uintptr_t h = _beginthreadex(NULL, stack, px_thread_main, t, PX_CREATE_SUSPENDED, &tid);
  if (!h) {
    free(t);
    return EAGAIN;
  }
  t->handle = (PX_HANDLE)h;
  t->tid = tid;
  __px_sig_thread_prep(tid);
  *thread = (pthread_t)(uintptr_t)t;
  ResumeThread((PX_HANDLE)h);   /* last use of h by this function */
  return 0;
}

int pthread_join(pthread_t thread, void **retval) {
  px_thread *t = px_from_pthread(thread);
  px_thread *self = px_self();
  if (t == self)
    return EDEADLK;
  if (self->cancel_pending && self->cancel_state == PTHREAD_CANCEL_ENABLE)
    pthread_testcancel();
  AcquireSRWLockExclusive(&px_thr_lock);
  if (t->detached || t->joining) {
    ReleaseSRWLockExclusive(&px_thr_lock);
    return EINVAL;
  }
  t->joining = 1;
  ReleaseSRWLockExclusive(&px_thr_lock);
  WaitForSingleObject(t->handle, PX_INFINITE);
  if (retval)
    *retval = t->retval;
  CloseHandle(t->handle);
  free(t);
  return 0;
}

int pthread_detach(pthread_t thread) {
  px_thread *t = px_from_pthread(thread);
  AcquireSRWLockExclusive(&px_thr_lock);
  if (t->detached || t->joining) {
    ReleaseSRWLockExclusive(&px_thr_lock);
    return EINVAL;
  }
  t->detached = 1;
  int exited = (int)t->exited;
  PX_HANDLE h = t->handle;
  ReleaseSRWLockExclusive(&px_thr_lock);
  if (exited) {   /* the thread already retired; nobody else holds the record */
    if (h)
      CloseHandle(h);
    free(t);
  }
  return 0;
}

pthread_t pthread_self(void) { return (pthread_t)(uintptr_t)px_self(); }

int pthread_equal(pthread_t a, pthread_t b) { return a == b; }

_Noreturn void pthread_exit(void *retval) {
  px_thread_retire(px_self(), retval);
  _endthreadex(0);
  for (;;)
    ;
}

int pthread_kill(pthread_t thread, int sig) {
  return __px_sig_thread_kill(px_from_pthread(thread)->tid, sig, -6 /* SI_TKILL */, NULL);
}

int pthread_sigqueue(pthread_t thread, int sig, const union sigval value) {
  return __px_sig_thread_kill(px_from_pthread(thread)->tid, sig, -1 /* SI_QUEUE */, &value);
}

int pthread_cancel(pthread_t thread) {
  px_from_pthread(thread)->cancel_pending = 1;
  return 0;
}

void pthread_testcancel(void) {
  px_thread *t = px_self();
  if (t->cancel_pending && t->cancel_state == PTHREAD_CANCEL_ENABLE) {
    t->cancel_pending = 0;
    pthread_exit(PTHREAD_CANCELED);
  }
}

int pthread_setcancelstate(int state, int *oldstate) {
  if (state != PTHREAD_CANCEL_ENABLE && state != PTHREAD_CANCEL_DISABLE)
    return EINVAL;
  px_thread *t = px_self();
  if (oldstate)
    *oldstate = (int)t->cancel_state;
  t->cancel_state = (unsigned int)state;
  return 0;
}

int pthread_setcanceltype(int type, int *oldtype) {
  if (type != PTHREAD_CANCEL_DEFERRED && type != PTHREAD_CANCEL_ASYNCHRONOUS)
    return EINVAL;
  px_thread *t = px_self();
  if (oldtype)
    *oldtype = (int)t->cancel_type;
  t->cancel_type = (unsigned int)type;
  return 0;
}

/* fork() is vfork-style in this layer (see core_*.c), so the callbacks are
 * accepted and never run. */
int pthread_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void)) {
  (void)prepare; (void)parent; (void)child;
  return 0;
}

int pthread_getcpuclockid(pthread_t thread, int *clock_id) {
  (void)thread;
  if (!clock_id)
    return EINVAL;
  *clock_id = PX_CLOCK_THREAD_CPUTIME_ID;
  return 0;
}

/* Thread names: ASCII/UTF-8 in, UTF-16 for SetThreadDescription. */
static size_t px_utf8_to_utf16(const char *s, unsigned short *w, size_t n) {
  size_t i = 0;
  const unsigned char *p = (const unsigned char *)s;
  while (*p && i + 1 < n) {
    unsigned int c = *p++;
    if (c >= 0x80) {
      int extra = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
      c &= (0x3f >> extra);
      while (extra-- && (*p & 0xc0) == 0x80)
        c = (c << 6) | (*p++ & 0x3f);
    }
    if (c >= 0x10000) {
      if (i + 2 >= n)
        break;
      c -= 0x10000;
      w[i++] = (unsigned short)(0xd800 + (c >> 10));
      w[i++] = (unsigned short)(0xdc00 + (c & 0x3ff));
    } else {
      w[i++] = (unsigned short)c;
    }
  }
  w[i] = 0;
  return i;
}

int pthread_setname_np(pthread_t thread, const char *name) {
  px_thread *t = px_from_pthread(thread);
  if (!name || strlen(name) > 15)
    return ERANGE;
  for (size_t i = 0; i <= strlen(name); i++)
    t->name[i] = name[i];
  unsigned short w[64];
  px_utf8_to_utf16(name, w, 64);
  SetThreadDescription(t->handle ? t->handle : GetCurrentThread(), w);
  return 0;
}

int pthread_getname_np(pthread_t thread, char *name, size_t len) {
  px_thread *t = px_from_pthread(thread);
  if (!name)
    return EINVAL;
  if (len < strlen(t->name) + 1)
    return ERANGE;
  for (size_t i = 0; i <= strlen(t->name); i++)
    name[i] = t->name[i];
  return 0;
}

int pthread_getattr_np(pthread_t thread, pthread_attr_t *attr) {
  if (!attr)
    return EINVAL;
  if (pthread_attr_init(attr))
    return ENOMEM;
  px_thread *t = px_from_pthread(thread);
  pthread_attr_setdetachstate(attr, t->detached ? PTHREAD_CREATE_DETACHED : PTHREAD_CREATE_JOINABLE);
  pthread_attr_setstacksize(attr, 1024 * 1024);
  return 0;
}

/* Attributes. The struct overlays pthread_attr_t's 64 bytes. */
struct px_attr {
  unsigned int detachstate, inherit, scope;
  int policy, priority;
  size_t stacksize, guardsize;
  void *stackaddr;
};
#define PX_ATTR(a) ((struct px_attr *)(a))

int pthread_attr_init(pthread_attr_t *attr) {
  if (!attr)
    return EINVAL;
  memset(attr, 0, sizeof *attr);
  PX_ATTR(attr)->detachstate = PTHREAD_CREATE_JOINABLE;
  PX_ATTR(attr)->inherit = PTHREAD_INHERIT_SCHED;
  PX_ATTR(attr)->scope = PTHREAD_SCOPE_SYSTEM;
  return 0;
}
int pthread_attr_destroy(pthread_attr_t *attr) { (void)attr; return 0; }
int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *state) {
  *state = (int)PX_ATTR(attr)->detachstate;
  return 0;
}
int pthread_attr_setdetachstate(pthread_attr_t *attr, int state) {
  if (state != PTHREAD_CREATE_JOINABLE && state != PTHREAD_CREATE_DETACHED)
    return EINVAL;
  PX_ATTR(attr)->detachstate = (unsigned int)state;
  return 0;
}
int pthread_attr_getstacksize(const pthread_attr_t *attr, size_t *size) {
  *size = PX_ATTR(attr)->stacksize ? PX_ATTR(attr)->stacksize : 1024 * 1024;
  return 0;
}
int pthread_attr_setstacksize(pthread_attr_t *attr, size_t size) {
  if (size < PTHREAD_STACK_MIN)
    return EINVAL;
  PX_ATTR(attr)->stacksize = size;
  return 0;
}
/* Caller-supplied stacks are not supported: the Win32 thread API allocates them. */
int pthread_attr_getstackaddr(const pthread_attr_t *attr, void **addr) {
  *addr = PX_ATTR(attr)->stackaddr;
  return 0;
}
int pthread_attr_setstackaddr(pthread_attr_t *attr, void *addr) {
  (void)attr; (void)addr;
  return ENOTSUP;
}
int pthread_attr_getstack(const pthread_attr_t *attr, void **addr, size_t *size) {
  *addr = PX_ATTR(attr)->stackaddr;
  return pthread_attr_getstacksize(attr, size);
}
int pthread_attr_setstack(pthread_attr_t *attr, void *addr, size_t size) {
  (void)attr; (void)addr; (void)size;
  return ENOTSUP;
}
int pthread_attr_getguardsize(const pthread_attr_t *attr, size_t *size) {
  *size = PX_ATTR(attr)->guardsize;
  return 0;
}
int pthread_attr_setguardsize(pthread_attr_t *attr, size_t size) {
  PX_ATTR(attr)->guardsize = size;
  return 0;
}
int pthread_attr_getinheritsched(const pthread_attr_t *attr, int *inherit) {
  *inherit = (int)PX_ATTR(attr)->inherit;
  return 0;
}
int pthread_attr_setinheritsched(pthread_attr_t *attr, int inherit) {
  if (inherit != PTHREAD_INHERIT_SCHED && inherit != PTHREAD_EXPLICIT_SCHED)
    return EINVAL;
  PX_ATTR(attr)->inherit = (unsigned int)inherit;
  return 0;
}
int pthread_attr_getschedparam(const pthread_attr_t *attr, struct sched_param *param) {
  param->sched_priority = PX_ATTR(attr)->priority;
  return 0;
}
int pthread_attr_setschedparam(pthread_attr_t *attr, const struct sched_param *param) {
  PX_ATTR(attr)->priority = param->sched_priority;
  return 0;
}
int pthread_attr_getschedpolicy(const pthread_attr_t *attr, int *policy) {
  *policy = PX_ATTR(attr)->policy;
  return 0;
}
int pthread_attr_setschedpolicy(pthread_attr_t *attr, int policy) {
  PX_ATTR(attr)->policy = policy;
  return 0;
}
int pthread_attr_getscope(const pthread_attr_t *attr, int *scope) {
  *scope = (int)PX_ATTR(attr)->scope;
  return 0;
}
int pthread_attr_setscope(pthread_attr_t *attr, int scope) {
  if (scope != PTHREAD_SCOPE_SYSTEM)
    return ENOTSUP;
  PX_ATTR(attr)->scope = (unsigned int)scope;
  return 0;
}

/* Scheduling is recorded only (see sched.h). */
int pthread_setschedparam(pthread_t thread, int policy, const struct sched_param *param) {
  (void)thread; (void)policy; (void)param;
  return 0;
}
int pthread_getschedparam(pthread_t thread, int *policy, struct sched_param *param) {
  (void)thread;
  *policy = SCHED_OTHER;
  param->sched_priority = 0;
  return 0;
}
int pthread_setschedprio(pthread_t thread, int prio) {
  (void)thread; (void)prio;
  return 0;
}
static int px_concurrency;
int pthread_setconcurrency(int level) {
  if (level < 0)
    return EINVAL;
  px_concurrency = level;
  return 0;
}
int pthread_getconcurrency(void) { return px_concurrency; }

/* pthread_once: InitOnce makes the other callers wait until the first one
 * returns. A recursive pthread_once on the same flag deadlocks (undefined in
 * POSIX). */
int pthread_once(pthread_once_t *once_control, void (*init_routine)(void)) {
  if (!once_control || !init_routine)
    return EINVAL;
  PX_INIT_ONCE *io = (PX_INIT_ONCE *)once_control;
  PX_BOOL pending = 0;
  void *ctx = NULL;
  if (!InitOnceBeginInitialize(io, 0, &pending, &ctx))
    return EINVAL;
  if (pending) {
    init_routine();
    InitOnceComplete(io, 0, NULL);
  }
  return 0;
}

int pthread_key_create(pthread_key_t *key, void (*destructor)(void *)) {
  if (!key)
    return EINVAL;
  AcquireSRWLockExclusive(&px_keys_lock);
  for (unsigned int i = 0; i < PTHREAD_KEYS_MAX; i++) {
    if (!px_keys[i].used) {
      px_keys[i].used = 1;
      px_keys[i].gen++;
      px_keys[i].dtor = destructor;
      __atomic_thread_fence(__ATOMIC_RELEASE);
      ReleaseSRWLockExclusive(&px_keys_lock);
      *key = i;
      return 0;
    }
  }
  ReleaseSRWLockExclusive(&px_keys_lock);
  return EAGAIN;
}

int pthread_key_delete(pthread_key_t key) {
  if (key >= PTHREAD_KEYS_MAX)
    return EINVAL;
  AcquireSRWLockExclusive(&px_keys_lock);
  if (!px_keys[key].used) {
    ReleaseSRWLockExclusive(&px_keys_lock);
    return EINVAL;
  }
  px_keys[key].used = 0;
  px_keys[key].gen++;     /* stale per-thread values no longer match */
  px_keys[key].dtor = NULL;
  ReleaseSRWLockExclusive(&px_keys_lock);
  return 0;
}

void *pthread_getspecific(pthread_key_t key) {
  if (key >= PTHREAD_KEYS_MAX)
    return NULL;
  px_thread *t = px_self();
  if (!t->keyvals)
    return NULL;
  struct px_keyval *e = &t->keyvals[key];
  if (e->gen != __atomic_load_n(&px_keys[key].gen, __ATOMIC_ACQUIRE))
    return NULL;
  return e->value;
}

int pthread_setspecific(pthread_key_t key, const void *value) {
  if (key >= PTHREAD_KEYS_MAX)
    return EINVAL;
  unsigned int gen = __atomic_load_n(&px_keys[key].gen, __ATOMIC_ACQUIRE);
  if (!__atomic_load_n(&px_keys[key].used, __ATOMIC_ACQUIRE))
    return EINVAL;
  px_thread *t = px_self();
  if (!t->keyvals) {
    t->keyvals = (struct px_keyval *)calloc(PTHREAD_KEYS_MAX, sizeof *t->keyvals);
    if (!t->keyvals)
      return ENOMEM;
  }
  t->keyvals[key].value = (void *)value;
  t->keyvals[key].gen = gen;
  return 0;
}

/* Cleanup handlers (the macros are in pthread.h). */
void __pthread_cleanup_push(struct __pthread_cleanup_frame *frame,
                            void (*routine)(void *), void *arg) {
  px_thread *t = px_self();
  frame->__routine = routine;
  frame->__arg = arg;
  frame->__prev = t->cleanup;
  t->cleanup = frame;
}

void __pthread_cleanup_pop(struct __pthread_cleanup_frame *frame, int execute) {
  px_thread *t = px_self();
  t->cleanup = frame->__prev;
  if (execute)
    frame->__routine(frame->__arg);
}
