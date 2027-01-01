/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* pthread_mutex.c - mutexes, condition variables and the clock helpers the
 * timed waits use.
 *
 * Mutex: every type is one SRWLOCK (zero = unlocked, so PTHREAD_MUTEX_INITIALIZER
 * is all zeros). Recursive and errorcheck mutexes also record the owner (the
 * pthread_t of the holder) and a depth; they take the SRWLOCK once, at depth 0->1,
 * and release it at 1->0. Normal mutexes keep no owner, so they can be unlocked
 * from another thread (as POSIX allows for normal mutexes) and cost one call.
 *
 * pthread_mutex_timedlock polls TryAcquireSRWLockExclusive with Sleep(1) between
 * attempts: Win32 has no timed SRWLOCK acquire. It returns as soon as the lock
 * is free, and ETIMEDOUT after the deadline.
 *
 * Condition variables use SleepConditionVariableSRW. Spurious wakeups are
 * allowed by POSIX, so a timed wait that wakes early returns 0 and the caller's
 * predicate loop decides. pthread_cond_wait on a recursive mutex releases the
 * whole recursion (depth saved and restored), as POSIX's "undefined" case allows. */
#include "pthread_internal.h"

/* ---- clock helpers ---------------------------------------------------- */

uint64_t px_now_ns(int clock_id) {
  struct timespec ts;
  if (clock_gettime(clock_id, &ts) != 0)
    return 0;
  return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

int px_timespec_valid(const struct timespec *ts) {
  return ts->tv_sec >= 0 && ts->tv_nsec >= 0 && ts->tv_nsec < 1000000000L;
}

int px_abs_past(const struct timespec *abstime, int clock_id) {
  uint64_t target = (uint64_t)abstime->tv_sec * 1000000000u + (uint64_t)abstime->tv_nsec;
  return target <= px_now_ns(clock_id);
}

/* Milliseconds from now until abstime, rounded up; 0 when already past. */
PX_DWORD px_ms_until(const struct timespec *abstime, int clock_id) {
  uint64_t target = (uint64_t)abstime->tv_sec * 1000000000u + (uint64_t)abstime->tv_nsec;
  uint64_t now = px_now_ns(clock_id);
  if (target <= now)
    return 0;
  uint64_t ms = (target - now + 999999u) / 1000000u;
  if (ms >= PX_INFINITE)
    return PX_INFINITE - 1;
  return (PX_DWORD)ms;
}

/* ---- mutex attributes (4 bytes: type in bits 0-1, pshared bit 2, robust bit 3, protocol bits 4-5) */

#define PX_MATTR(a) (*(int *)(a))

int pthread_mutexattr_init(pthread_mutexattr_t *attr) {
  if (!attr)
    return EINVAL;
  PX_MATTR(attr) = PTHREAD_MUTEX_NORMAL;
  return 0;
}
int pthread_mutexattr_destroy(pthread_mutexattr_t *attr) { (void)attr; return 0; }
int pthread_mutexattr_gettype(const pthread_mutexattr_t *attr, int *type) {
  *type = PX_MATTR(attr) & 3;
  return 0;
}
int pthread_mutexattr_settype(pthread_mutexattr_t *attr, int type) {
  if (type < PTHREAD_MUTEX_NORMAL || type > PTHREAD_MUTEX_ERRORCHECK)
    return EINVAL;
  PX_MATTR(attr) = (PX_MATTR(attr) & ~3) | type;
  return 0;
}
int pthread_mutexattr_getpshared(const pthread_mutexattr_t *attr, int *pshared) {
  *pshared = (PX_MATTR(attr) >> 2) & 1;
  return 0;
}
int pthread_mutexattr_setpshared(pthread_mutexattr_t *attr, int pshared) {
  if (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED)
    return EINVAL;
  /* Mutexes are process-private here: "shared" is accepted, not honoured. */
  PX_MATTR(attr) = (PX_MATTR(attr) & ~4) | (pshared << 2);
  return 0;
}
int pthread_mutexattr_getrobust(const pthread_mutexattr_t *attr, int *robust) {
  *robust = (PX_MATTR(attr) >> 3) & 1;
  return 0;
}
int pthread_mutexattr_setrobust(pthread_mutexattr_t *attr, int robust) {
  if (robust != PTHREAD_MUTEX_STALLED && robust != PTHREAD_MUTEX_ROBUST)
    return EINVAL;
  PX_MATTR(attr) = (PX_MATTR(attr) & ~8) | (robust << 3);
  return 0;
}
int pthread_mutexattr_getprotocol(const pthread_mutexattr_t *attr, int *protocol) {
  *protocol = (PX_MATTR(attr) >> 4) & 3;
  return 0;
}
int pthread_mutexattr_setprotocol(pthread_mutexattr_t *attr, int protocol) {
  if (protocol < PTHREAD_PRIO_NONE || protocol > PTHREAD_PRIO_PROTECT)
    return EINVAL;
  PX_MATTR(attr) = (PX_MATTR(attr) & ~0x30) | (protocol << 4);
  return 0;
}
/* Priority ceilings are not applied; the value is accepted and reads back as 0. */
int pthread_mutexattr_getprioceiling(const pthread_mutexattr_t *attr, int *ceiling) {
  (void)attr;
  *ceiling = 0;
  return 0;
}
int pthread_mutexattr_setprioceiling(pthread_mutexattr_t *attr, int ceiling) {
  (void)attr; (void)ceiling;
  return 0;
}

/* ---- mutexes ---------------------------------------------------------- */

static unsigned long px_load_owner(const pthread_mutex_t *m) {
  return __atomic_load_n(&m->__owner, __ATOMIC_RELAXED);
}

int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *attr) {
  if (!m)
    return EINVAL;
  int type = attr ? (PX_MATTR(attr) & 3) : PTHREAD_MUTEX_NORMAL;
  m->__srw = NULL;
  m->__type = (unsigned int)type;
  m->__count = 0;
  m->__owner = 0;
  return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *m) {
  if (!m)
    return EINVAL;
  if (px_load_owner(m) != 0)
    return EBUSY;
  if (!TryAcquireSRWLockExclusive((PX_SRWLOCK *)&m->__srw))
    return EBUSY;
  ReleaseSRWLockExclusive((PX_SRWLOCK *)&m->__srw);
  return 0;
}

int pthread_mutex_lock(pthread_mutex_t *m) {
  if (!m)
    return EINVAL;
  if (m->__type == PTHREAD_MUTEX_NORMAL) {
    AcquireSRWLockExclusive((PX_SRWLOCK *)&m->__srw);
    return 0;
  }
  unsigned long self = px_owner_id(px_self());
  if (px_load_owner(m) == self) {
    if (m->__type == PTHREAD_MUTEX_ERRORCHECK)
      return EDEADLK;
    m->__count++;
    return 0;
  }
  AcquireSRWLockExclusive((PX_SRWLOCK *)&m->__srw);
  __atomic_store_n(&m->__owner, self, __ATOMIC_RELAXED);
  m->__count = 1;
  return 0;
}

int pthread_mutex_trylock(pthread_mutex_t *m) {
  if (!m)
    return EINVAL;
  if (m->__type == PTHREAD_MUTEX_NORMAL)
    return TryAcquireSRWLockExclusive((PX_SRWLOCK *)&m->__srw) ? 0 : EBUSY;
  unsigned long self = px_owner_id(px_self());
  if (px_load_owner(m) == self) {
    if (m->__type == PTHREAD_MUTEX_RECURSIVE) {
      m->__count++;
      return 0;
    }
    return EBUSY;
  }
  if (!TryAcquireSRWLockExclusive((PX_SRWLOCK *)&m->__srw))
    return EBUSY;
  __atomic_store_n(&m->__owner, self, __ATOMIC_RELAXED);
  m->__count = 1;
  return 0;
}

int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *abstime) {
  if (!m || !abstime || !px_timespec_valid(abstime))
    return EINVAL;
  unsigned long self = px_owner_id(px_self());
  if (m->__type != PTHREAD_MUTEX_NORMAL && px_load_owner(m) == self) {
    if (m->__type == PTHREAD_MUTEX_ERRORCHECK)
      return EDEADLK;
    m->__count++;
    return 0;
  }
  for (;;) {
    if (TryAcquireSRWLockExclusive((PX_SRWLOCK *)&m->__srw))
      break;
    if (px_abs_past(abstime, PX_CLOCK_REALTIME))
      return ETIMEDOUT;
    Sleep(1);
  }
  if (m->__type != PTHREAD_MUTEX_NORMAL) {
    __atomic_store_n(&m->__owner, self, __ATOMIC_RELAXED);
    m->__count = 1;
  }
  return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *m) {
  if (!m)
    return EINVAL;
  if (m->__type == PTHREAD_MUTEX_NORMAL) {
    ReleaseSRWLockExclusive((PX_SRWLOCK *)&m->__srw);
    return 0;
  }
  if (px_load_owner(m) != px_owner_id(px_self()))
    return EPERM;
  if (m->__type == PTHREAD_MUTEX_RECURSIVE && --m->__count > 0)
    return 0;
  m->__count = 0;
  __atomic_store_n(&m->__owner, 0, __ATOMIC_RELAXED);
  ReleaseSRWLockExclusive((PX_SRWLOCK *)&m->__srw);
  return 0;
}

int pthread_mutex_consistent(pthread_mutex_t *m) {
  (void)m;
  return EINVAL;   /* robust mutexes are not implemented: no owner death is detected */
}

int pthread_mutex_getprioceiling(const pthread_mutex_t *m, int *ceiling) {
  (void)m;
  *ceiling = 0;
  return 0;
}

int pthread_mutex_setprioceiling(pthread_mutex_t *m, int ceiling, int *old) {
  (void)m; (void)ceiling;
  if (old)
    *old = 0;
  return 0;
}

/* ---- condition variable attributes (4 bytes: clock in bits 0-7, pshared bit 8) */

#define PX_CATTR(a) (*(int *)(a))

int pthread_condattr_init(pthread_condattr_t *attr) {
  if (!attr)
    return EINVAL;
  PX_CATTR(attr) = PX_CLOCK_REALTIME;
  return 0;
}
int pthread_condattr_destroy(pthread_condattr_t *attr) { (void)attr; return 0; }
int pthread_condattr_getclock(const pthread_condattr_t *attr, int *clock_id) {
  *clock_id = PX_CATTR(attr) & 0xff;
  return 0;
}
int pthread_condattr_setclock(pthread_condattr_t *attr, int clock_id) {
  if (clock_id != PX_CLOCK_REALTIME && clock_id != PX_CLOCK_MONOTONIC)
    return EINVAL;
  PX_CATTR(attr) = (PX_CATTR(attr) & ~0xff) | clock_id;
  return 0;
}
int pthread_condattr_getpshared(const pthread_condattr_t *attr, int *pshared) {
  *pshared = (PX_CATTR(attr) >> 8) & 1;
  return 0;
}
int pthread_condattr_setpshared(pthread_condattr_t *attr, int pshared) {
  if (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED)
    return EINVAL;
  PX_CATTR(attr) = (PX_CATTR(attr) & ~0x100) | (pshared << 8);
  return 0;
}

/* ---- condition variables ---------------------------------------------- */

int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *attr) {
  if (!c)
    return EINVAL;
  c->__cv = NULL;
  c->__clock = attr ? (unsigned int)(PX_CATTR(attr) & 0xff) : PX_CLOCK_REALTIME;
  return 0;
}

int pthread_cond_destroy(pthread_cond_t *c) {
  if (!c)
    return EINVAL;
  return 0;
}

int pthread_cond_signal(pthread_cond_t *c) {
  if (!c)
    return EINVAL;
  WakeConditionVariable((PX_CONDITION_VARIABLE *)&c->__cv);
  return 0;
}

int pthread_cond_broadcast(pthread_cond_t *c) {
  if (!c)
    return EINVAL;
  WakeAllConditionVariable((PX_CONDITION_VARIABLE *)&c->__cv);
  return 0;
}

/* Sleeps on the condition with the mutex released (the whole recursion for a
 * recursive or errorcheck mutex). Returns FALSE on timeout. */
static PX_BOOL px_cond_sleep(pthread_cond_t *c, pthread_mutex_t *m, PX_DWORD ms) {
  unsigned int saved = 0;
  int tracked = m->__type != PTHREAD_MUTEX_NORMAL;
  if (tracked) {
    saved = m->__count;
    m->__count = 0;
    __atomic_store_n(&m->__owner, 0, __ATOMIC_RELAXED);
  }
  PX_BOOL ok = SleepConditionVariableSRW((PX_CONDITION_VARIABLE *)&c->__cv,
                                         (PX_SRWLOCK *)&m->__srw, ms, 0);
  if (tracked) {
    __atomic_store_n(&m->__owner, px_owner_id(px_self()), __ATOMIC_RELAXED);
    m->__count = saved;
  }
  return ok;
}

/* Errorcheck and recursive mutexes must be owned by the caller to wait on. */
static int px_cond_check_owner(pthread_mutex_t *m) {
  if (m->__type != PTHREAD_MUTEX_NORMAL && px_load_owner(m) != px_owner_id(px_self()))
    return EPERM;
  return 0;
}

int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
  if (!c || !m)
    return EINVAL;
  int r = px_cond_check_owner(m);
  if (r)
    return r;
  pthread_testcancel();
  px_cond_sleep(c, m, PX_INFINITE);
  return 0;
}

int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                           const struct timespec *abstime) {
  if (!c || !m || !abstime || !px_timespec_valid(abstime))
    return EINVAL;
  int r = px_cond_check_owner(m);
  if (r)
    return r;
  pthread_testcancel();
  int clock_id = (int)c->__clock;
  if (px_abs_past(abstime, clock_id))
    return ETIMEDOUT;
  PX_DWORD ms = px_ms_until(abstime, clock_id);
  if (!px_cond_sleep(c, m, ms) && px_abs_past(abstime, clock_id))
    return ETIMEDOUT;
  /* A wakeup before the deadline is a spurious one, which POSIX allows: 0. */
  return 0;
}
