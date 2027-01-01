/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* pthread_sem.c - POSIX semaphores (semaphore.h).
 *
 * Unnamed (sem_init): a count under an SRW lock with a condition variable.
 * Named (sem_open): a Win32 semaphore in the Local\ namespace, named
 * "andoc-sem-<name without the leading slash>". Named semaphores are the
 * kernel object: sem_unlink only checks that the name exists, and the object
 * goes away when its last handle is closed. sem_getvalue is not available
 * for named semaphores (ENOSYS).
 *
 * Waits are cancellation points (pthread_testcancel). sem_timedwait uses
 * CLOCK_REALTIME. */
#include "pthread_internal.h"
#include <stdarg.h>
#include <fcntl.h>
char *strchr(const char *s, int c);

#define PX_SEM_UNNAMED 0u
#define PX_SEM_NAMED 1u
#define PX_ERROR_ALREADY_EXISTS 183u
#define PX_SEMAPHORE_ALL_ACCESS 0x1f0003ul

PX_DWORD GetLastError(void);

static PX_SRWLOCK *px_sem_srw(sem_t *s) { return (PX_SRWLOCK *)&s->__srw; }
static PX_CONDITION_VARIABLE *px_sem_cv(sem_t *s) { return (PX_CONDITION_VARIABLE *)&s->__cv; }

int sem_init(sem_t *sem, int pshared, unsigned int value) {
  if (!sem || value > SEM_VALUE_MAX)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (pshared != 0 && pshared != 1)
    return (PX_SET_ERRNO(EINVAL), -1);
  sem->__srw = NULL;
  sem->__cv = NULL;
  sem->__value = value;
  sem->__kind = PX_SEM_UNNAMED;
  sem->__handle = NULL;
  return 0;
}

int sem_destroy(sem_t *sem) {
  if (!sem || sem->__kind != PX_SEM_UNNAMED)
    return (PX_SET_ERRNO(EINVAL), -1);
  return 0;
}

static void px_name_to_w(const char *name, unsigned short *w, size_t n) {
  static const char prefix[] = "Local\\andoc-sem-";
  size_t i = 0;
  for (; prefix[i] && i + 1 < n; i++)
    w[i] = (unsigned short)prefix[i];
  for (const char *p = name + 1; *p && i + 1 < n; p++)
    w[i++] = (unsigned char)(*p == '/' ? '_' : *p);
  w[i] = 0;
}

sem_t *sem_open(const char *name, int oflag, ...) {
  if (!name || name[0] != '/' || name[1] == 0 || strchr(name + 1, '/')) {
    PX_SET_ERRNO(EINVAL);
    return SEM_FAILED;
  }
  unsigned int value = 0;
  if (oflag & O_CREAT) {
    va_list ap;
    va_start(ap, oflag);
    (void)va_arg(ap, unsigned int);      /* mode: ignored */
    value = va_arg(ap, unsigned int);
    va_end(ap);
    if (value > SEM_VALUE_MAX) {
      PX_SET_ERRNO(EINVAL);
      return SEM_FAILED;
    }
  }
  unsigned short w[128];
  px_name_to_w(name, w, 128);
  PX_HANDLE h;
  if (oflag & O_CREAT) {
    h = CreateSemaphoreW(NULL, (long)value, SEM_VALUE_MAX, w);
    if (h && (oflag & O_EXCL) && GetLastError() == PX_ERROR_ALREADY_EXISTS) {
      CloseHandle(h);
      PX_SET_ERRNO(EEXIST);
      return SEM_FAILED;
    }
  } else {
    h = OpenSemaphoreW(PX_SEMAPHORE_ALL_ACCESS, 0, w);
  }
  if (!h) {
    PX_SET_ERRNO(ENOENT);
    return SEM_FAILED;
  }
  sem_t *s = (sem_t *)calloc(1, sizeof *s);
  if (!s) {
    CloseHandle(h);
    PX_SET_ERRNO(ENOMEM);
    return SEM_FAILED;
  }
  s->__kind = PX_SEM_NAMED;
  s->__handle = h;
  return s;
}

int sem_close(sem_t *sem) {
  if (!sem || sem->__kind != PX_SEM_NAMED)
    return (PX_SET_ERRNO(EINVAL), -1);
  CloseHandle(sem->__handle);
  free(sem);
  return 0;
}

int sem_unlink(const char *name) {
  if (!name || name[0] != '/' || name[1] == 0) {
    PX_SET_ERRNO(EINVAL);
    return -1;
  }
  unsigned short w[128];
  px_name_to_w(name, w, 128);
  PX_HANDLE h = OpenSemaphoreW(PX_SEMAPHORE_ALL_ACCESS, 0, w);
  if (!h) {
    PX_SET_ERRNO(ENOENT);
    return -1;
  }
  CloseHandle(h);
  return 0;   /* the object is removed when its last handle closes */
}

int sem_wait(sem_t *sem) {
  if (!sem)
    return (PX_SET_ERRNO(EINVAL), -1);
  pthread_testcancel();
  if (sem->__kind == PX_SEM_NAMED) {
    if (WaitForSingleObjectEx(sem->__handle, PX_INFINITE, 0) != PX_WAIT_OBJECT_0)
      return (PX_SET_ERRNO(EINVAL), -1);
    return 0;
  }
  AcquireSRWLockExclusive(px_sem_srw(sem));
  while (sem->__value == 0)
    SleepConditionVariableSRW(px_sem_cv(sem), px_sem_srw(sem), PX_INFINITE, 0);
  sem->__value--;
  ReleaseSRWLockExclusive(px_sem_srw(sem));
  return 0;
}

int sem_trywait(sem_t *sem) {
  if (!sem)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (sem->__kind == PX_SEM_NAMED) {
    if (WaitForSingleObject(sem->__handle, 0) != PX_WAIT_OBJECT_0)
      return (PX_SET_ERRNO(EAGAIN), -1);
    return 0;
  }
  AcquireSRWLockExclusive(px_sem_srw(sem));
  int ok = sem->__value > 0;
  if (ok)
    sem->__value--;
  ReleaseSRWLockExclusive(px_sem_srw(sem));
  if (!ok)
    return (PX_SET_ERRNO(EAGAIN), -1);
  return 0;
}

int sem_timedwait(sem_t *sem, const struct timespec *abstime) {
  if (!sem || !abstime || !px_timespec_valid(abstime))
    return (PX_SET_ERRNO(EINVAL), -1);
  pthread_testcancel();
  if (sem->__kind == PX_SEM_NAMED) {
    PX_DWORD ms = px_ms_until(abstime, PX_CLOCK_REALTIME);
    if (WaitForSingleObjectEx(sem->__handle, ms, 0) != PX_WAIT_OBJECT_0)
      return (PX_SET_ERRNO(ETIMEDOUT), -1);
    return 0;
  }
  AcquireSRWLockExclusive(px_sem_srw(sem));
  for (;;) {
    if (sem->__value > 0) {
      sem->__value--;
      ReleaseSRWLockExclusive(px_sem_srw(sem));
      return 0;
    }
    if (px_abs_past(abstime, PX_CLOCK_REALTIME)) {
      ReleaseSRWLockExclusive(px_sem_srw(sem));
      return (PX_SET_ERRNO(ETIMEDOUT), -1);
    }
    SleepConditionVariableSRW(px_sem_cv(sem), px_sem_srw(sem),
                              px_ms_until(abstime, PX_CLOCK_REALTIME), 0);
  }
}

int sem_post(sem_t *sem) {
  if (!sem)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (sem->__kind == PX_SEM_NAMED) {
    if (!ReleaseSemaphore(sem->__handle, 1, NULL))
      return (PX_SET_ERRNO(EOVERFLOW), -1);
    return 0;
  }
  AcquireSRWLockExclusive(px_sem_srw(sem));
  if (sem->__value >= SEM_VALUE_MAX) {
    ReleaseSRWLockExclusive(px_sem_srw(sem));
    return (PX_SET_ERRNO(EOVERFLOW), -1);
  }
  sem->__value++;
  WakeConditionVariable(px_sem_cv(sem));
  ReleaseSRWLockExclusive(px_sem_srw(sem));
  return 0;
}

int sem_getvalue(sem_t *sem, int *sval) {
  if (!sem || !sval)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (sem->__kind == PX_SEM_NAMED)
    return (PX_SET_ERRNO(ENOSYS), -1);
  AcquireSRWLockExclusive(px_sem_srw(sem));
  *sval = (int)sem->__value;
  ReleaseSRWLockExclusive(px_sem_srw(sem));
  return 0;
}
