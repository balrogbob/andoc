/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* thrd_c11.c - C11 <threads.h> on the POSIX threads of this layer.
 * thrd_t is pthread_t, mtx_t is pthread_mutex_t, cnd_t is pthread_cond_t and
 * tss_t is pthread_key_t. Return values map pthread errors to the C11 codes:
 * EBUSY -> thrd_busy, ETIMEDOUT -> thrd_timedout, ENOMEM/EAGAIN -> thrd_nomem,
 * anything else -> thrd_error. */
#include "pthread_internal.h"

typedef struct thrd_start_block {
  thrd_start_t func;
  void *arg;
} thrd_start_block;

int nanosleep(const struct timespec *req, struct timespec *rem);

static int thrd_code(int err) {
  switch (err) {
  case 0: return thrd_success;
  case EBUSY: return thrd_busy;
  case ETIMEDOUT: return thrd_timedout;
  case ENOMEM: case EAGAIN: return thrd_nomem;
  }
  return thrd_error;
}

/* The start routine of a C11 thread: runs the int-returning function. */
static void *thrd_trampoline(void *p) {
  thrd_start_block *b = (thrd_start_block *)p;
  thrd_start_t f = b->func;
  void *a = b->arg;
  free(b);
  int r = f(a);
  return (void *)(intptr_t)r;
}

void call_once(once_flag *flag, void (*func)(void)) {
  pthread_once(flag, func);
}

int cnd_broadcast(cnd_t *cond) { return thrd_code(pthread_cond_broadcast(cond)); }
void cnd_destroy(cnd_t *cond) { pthread_cond_destroy(cond); }
int cnd_init(cnd_t *cond) { return thrd_code(pthread_cond_init(cond, NULL)); }
int cnd_signal(cnd_t *cond) { return thrd_code(pthread_cond_signal(cond)); }
int cnd_timedwait(cnd_t *cond, mtx_t *mtx, const struct timespec *ts) {
  return thrd_code(pthread_cond_timedwait(cond, mtx, ts));
}
int cnd_wait(cnd_t *cond, mtx_t *mtx) { return thrd_code(pthread_cond_wait(cond, mtx)); }

void mtx_destroy(mtx_t *mtx) { pthread_mutex_destroy(mtx); }

int mtx_init(mtx_t *mtx, int type) {
  if (!mtx)
    return thrd_error;
  if ((type & ~(mtx_recursive | mtx_timed | mtx_try)) != 0)
    return thrd_error;
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  pthread_mutexattr_settype(&attr, (type & mtx_recursive) ? PTHREAD_MUTEX_RECURSIVE : PTHREAD_MUTEX_NORMAL);
  int r = pthread_mutex_init(mtx, &attr);
  pthread_mutexattr_destroy(&attr);
  return thrd_code(r);
}

int mtx_lock(mtx_t *mtx) { return thrd_code(pthread_mutex_lock(mtx)); }
int mtx_timedlock(mtx_t *mtx, const struct timespec *ts) {
  return thrd_code(pthread_mutex_timedlock(mtx, ts));
}
int mtx_trylock(mtx_t *mtx) { return thrd_code(pthread_mutex_trylock(mtx)); }
int mtx_unlock(mtx_t *mtx) { return thrd_code(pthread_mutex_unlock(mtx)); }

int thrd_create(thrd_t *thr, thrd_start_t func, void *arg) {
  if (!thr || !func)
    return thrd_error;
  thrd_start_block *b = (thrd_start_block *)malloc(sizeof *b);
  if (!b)
    return thrd_nomem;
  b->func = func;
  b->arg = arg;
  int r = pthread_create(thr, NULL, thrd_trampoline, b);
  if (r) {
    free(b);
    return thrd_code(r);
  }
  return thrd_success;
}

thrd_t thrd_current(void) { return pthread_self(); }
int thrd_detach(thrd_t thr) { return thrd_code(pthread_detach(thr)); }
int thrd_equal(thrd_t a, thrd_t b) { return pthread_equal(a, b); }

_Noreturn void thrd_exit(int res) {
  pthread_exit((void *)(intptr_t)res);
}

int thrd_join(thrd_t thr, int *res) {
  void *v = NULL;
  int r = pthread_join(thr, &v);
  if (r)
    return thrd_code(r);
  if (res)
    *res = (int)(intptr_t)v;
  return thrd_success;
}

int thrd_sleep(const struct timespec *duration, struct timespec *remaining) {
  return nanosleep(duration, remaining);
}

void thrd_yield(void) { sched_yield(); }

int tss_create(tss_t *key, tss_dtor_t dtor) {
  return pthread_key_create(key, dtor) ? thrd_error : thrd_success;
}
void tss_delete(tss_t key) { pthread_key_delete(key); }
void *tss_get(tss_t key) { return pthread_getspecific(key); }
int tss_set(tss_t key, void *val) {
  return pthread_setspecific(key, val) ? thrd_error : thrd_success;
}
