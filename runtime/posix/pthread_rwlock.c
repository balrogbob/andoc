/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* pthread_rwlock.c - read-write locks, spinlocks and barriers.
 *
 * rwlock: one SRWLOCK. The write owner is recorded in __writer (cleared before
 * the write lock is released), so unlock can tell a write from a read without
 * a separate state. Readers are not preferred or queued by this layer: SRW
 * locks are the Win32 policy, so a recursive read lock can deadlock behind a
 * waiting writer (POSIX allows this for a recursive read lock).
 *
 * spinlock: an atomic exchange with SwitchToThread backoff.
 * barrier: an SRW lock guards a counter; a phase number and a condition
 * variable wake the waiters when the count is reached. */
#include "pthread_internal.h"

/* ---- rwlock ----------------------------------------------------------- */

#define PX_RW_SRW(rw) ((PX_SRWLOCK *)&(rw)->__srw)

int pthread_rwlockattr_init(pthread_rwlockattr_t *attr) {
  if (!attr)
    return EINVAL;
  memset(attr, 0, sizeof *attr);
  return 0;
}
int pthread_rwlockattr_destroy(pthread_rwlockattr_t *attr) { (void)attr; return 0; }
int pthread_rwlockattr_getpshared(const pthread_rwlockattr_t *attr, int *pshared) {
  *pshared = ((const int *)attr)[0];
  return 0;
}
int pthread_rwlockattr_setpshared(pthread_rwlockattr_t *attr, int pshared) {
  if (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED)
    return EINVAL;
  ((int *)attr)[0] = pshared;   /* accepted; locks are process-private */
  return 0;
}
int pthread_rwlockattr_getkind_np(const pthread_rwlockattr_t *attr, int *kind) {
  *kind = ((const int *)attr)[1];
  return 0;
}
int pthread_rwlockattr_setkind_np(pthread_rwlockattr_t *attr, int kind) {
  if (kind < 0 || kind > 2)
    return EINVAL;
  ((int *)attr)[1] = kind;
  return 0;
}

int pthread_rwlock_init(pthread_rwlock_t *rw, const pthread_rwlockattr_t *attr) {
  if (!rw)
    return EINVAL;
  rw->__srw = NULL;
  rw->__writer = 0;
  rw->__kind = attr ? (unsigned int)((const int *)attr)[1] : 0;
  rw->__pad = 0;
  return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t *rw) {
  if (!rw)
    return EINVAL;
  if (__atomic_load_n(&rw->__writer, __ATOMIC_RELAXED))
    return EBUSY;
  if (!TryAcquireSRWLockExclusive(PX_RW_SRW(rw)))
    return EBUSY;
  ReleaseSRWLockExclusive(PX_RW_SRW(rw));
  return 0;
}

static unsigned long px_rw_writer(const pthread_rwlock_t *rw) {
  return __atomic_load_n(&rw->__writer, __ATOMIC_RELAXED);
}

int pthread_rwlock_rdlock(pthread_rwlock_t *rw) {
  if (!rw)
    return EINVAL;
  if (px_rw_writer(rw) == px_owner_id(px_self()))
    return EDEADLK;
  AcquireSRWLockShared(PX_RW_SRW(rw));
  return 0;
}

int pthread_rwlock_tryrdlock(pthread_rwlock_t *rw) {
  if (!rw)
    return EINVAL;
  if (px_rw_writer(rw) == px_owner_id(px_self()))
    return EBUSY;
  return TryAcquireSRWLockShared(PX_RW_SRW(rw)) ? 0 : EBUSY;
}

int pthread_rwlock_timedrdlock(pthread_rwlock_t *rw, const struct timespec *abstime) {
  if (!rw || !abstime || !px_timespec_valid(abstime))
    return EINVAL;
  if (px_rw_writer(rw) == px_owner_id(px_self()))
    return EDEADLK;
  for (;;) {
    if (TryAcquireSRWLockShared(PX_RW_SRW(rw)))
      return 0;
    if (px_abs_past(abstime, PX_CLOCK_REALTIME))
      return ETIMEDOUT;
    Sleep(1);
  }
}

int pthread_rwlock_wrlock(pthread_rwlock_t *rw) {
  if (!rw)
    return EINVAL;
  unsigned long self = px_owner_id(px_self());
  if (px_rw_writer(rw) == self)
    return EDEADLK;
  AcquireSRWLockExclusive(PX_RW_SRW(rw));
  __atomic_store_n(&rw->__writer, self, __ATOMIC_RELAXED);
  return 0;
}

int pthread_rwlock_trywrlock(pthread_rwlock_t *rw) {
  if (!rw)
    return EINVAL;
  unsigned long self = px_owner_id(px_self());
  if (px_rw_writer(rw) == self)
    return EBUSY;
  if (!TryAcquireSRWLockExclusive(PX_RW_SRW(rw)))
    return EBUSY;
  __atomic_store_n(&rw->__writer, self, __ATOMIC_RELAXED);
  return 0;
}

int pthread_rwlock_timedwrlock(pthread_rwlock_t *rw, const struct timespec *abstime) {
  if (!rw || !abstime || !px_timespec_valid(abstime))
    return EINVAL;
  unsigned long self = px_owner_id(px_self());
  if (px_rw_writer(rw) == self)
    return EDEADLK;
  for (;;) {
    if (TryAcquireSRWLockExclusive(PX_RW_SRW(rw)))
      break;
    if (px_abs_past(abstime, PX_CLOCK_REALTIME))
      return ETIMEDOUT;
    Sleep(1);
  }
  __atomic_store_n(&rw->__writer, self, __ATOMIC_RELAXED);
  return 0;
}

int pthread_rwlock_unlock(pthread_rwlock_t *rw) {
  if (!rw)
    return EINVAL;
  unsigned long writer = px_rw_writer(rw);
  if (writer) {
    if (writer != px_owner_id(px_self()))
      return EPERM;
    __atomic_store_n(&rw->__writer, 0, __ATOMIC_RELAXED);
    ReleaseSRWLockExclusive(PX_RW_SRW(rw));
    return 0;
  }
  ReleaseSRWLockShared(PX_RW_SRW(rw));
  return 0;
}

/* ---- spinlock --------------------------------------------------------- */

int pthread_spin_init(pthread_spinlock_t *lock, int pshared) {
  if (!lock)
    return EINVAL;
  if (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED)
    return EINVAL;
  __atomic_store_n(&lock->__lock, 0, __ATOMIC_RELEASE);
  return 0;
}

int pthread_spin_destroy(pthread_spinlock_t *lock) {
  if (!lock)
    return EINVAL;
  return 0;
}

int pthread_spin_lock(pthread_spinlock_t *lock) {
  if (!lock)
    return EINVAL;
  unsigned int spins = 0;
  while (__atomic_exchange_n(&lock->__lock, 1, __ATOMIC_ACQUIRE)) {
    /* Spin on a plain read, then give up the time slice: a spinlock held by a
     * thread that is not running would otherwise burn its whole quantum. */
    while (__atomic_load_n(&lock->__lock, __ATOMIC_RELAXED)) {
      if (++spins > 100) {
        SwitchToThread();
        spins = 0;
      }
    }
  }
  return 0;
}

int pthread_spin_trylock(pthread_spinlock_t *lock) {
  if (!lock)
    return EINVAL;
  return __atomic_exchange_n(&lock->__lock, 1, __ATOMIC_ACQUIRE) ? EBUSY : 0;
}

int pthread_spin_unlock(pthread_spinlock_t *lock) {
  if (!lock)
    return EINVAL;
  __atomic_store_n(&lock->__lock, 0, __ATOMIC_RELEASE);
  return 0;
}

/* ---- barriers --------------------------------------------------------- */

int pthread_barrierattr_init(pthread_barrierattr_t *attr) {
  if (!attr)
    return EINVAL;
  ((int *)attr)[0] = PTHREAD_PROCESS_PRIVATE;
  return 0;
}
int pthread_barrierattr_destroy(pthread_barrierattr_t *attr) { (void)attr; return 0; }
int pthread_barrierattr_getpshared(const pthread_barrierattr_t *attr, int *pshared) {
  *pshared = ((const int *)attr)[0];
  return 0;
}
int pthread_barrierattr_setpshared(pthread_barrierattr_t *attr, int pshared) {
  if (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED)
    return EINVAL;
  ((int *)attr)[0] = pshared;
  return 0;
}

int pthread_barrier_init(pthread_barrier_t *b, const pthread_barrierattr_t *attr,
                         unsigned int count) {
  (void)attr;
  if (!b || count == 0)
    return EINVAL;
  b->__srw = NULL;
  b->__cv = NULL;
  b->__count = count;
  b->__waiting = 0;
  b->__phase = 0;
  return 0;
}

int pthread_barrier_destroy(pthread_barrier_t *b) {
  if (!b)
    return EINVAL;
  return 0;
}

int pthread_barrier_wait(pthread_barrier_t *b) {
  if (!b)
    return EINVAL;
  AcquireSRWLockExclusive((PX_SRWLOCK *)&b->__srw);
  if (++b->__waiting == b->__count) {
    b->__waiting = 0;
    b->__phase++;
    WakeAllConditionVariable((PX_CONDITION_VARIABLE *)&b->__cv);
    ReleaseSRWLockExclusive((PX_SRWLOCK *)&b->__srw);
    return PTHREAD_BARRIER_SERIAL_THREAD;
  }
  unsigned int phase = b->__phase;
  while (phase == b->__phase)
    SleepConditionVariableSRW((PX_CONDITION_VARIABLE *)&b->__cv,
                              (PX_SRWLOCK *)&b->__srw, PX_INFINITE, 0);
  ReleaseSRWLockExclusive((PX_SRWLOCK *)&b->__srw);
  return 0;
}
