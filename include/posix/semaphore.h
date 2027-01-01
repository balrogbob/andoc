/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* semaphore.h - POSIX semaphores for the andoc x86_64-windows-posix target.
 * Unnamed semaphores are user-mode (SRW lock + condition variable); named
 * semaphores (sem_open) are Win32 semaphores in the Local\ namespace. */
#ifndef _ANDOC_SEMAPHORE_H
#define _ANDOC_SEMAPHORE_H

#include <stddef.h>
#include <time.h>

#define SEM_VALUE_MAX 0x7fffffff
#define SEM_FAILED ((sem_t *)0)

typedef struct __sem_s {
  void *__srw;           /* SRWLOCK (unnamed) */
  void *__cv;            /* CONDITION_VARIABLE (unnamed) */
  unsigned int __value;  /* count (unnamed) */
  unsigned int __kind;   /* 0 unnamed, 1 named */
  void *__handle;        /* Win32 semaphore (named) */
} sem_t;

#ifdef __cplusplus
extern "C" {
#endif

int sem_init(sem_t *sem, int pshared, unsigned int value);
int sem_destroy(sem_t *sem);
sem_t *sem_open(const char *name, int oflag, ...);
int sem_close(sem_t *sem);
int sem_unlink(const char *name);
int sem_wait(sem_t *sem);
int sem_trywait(sem_t *sem);
int sem_timedwait(sem_t *sem, const struct timespec *abstime);
int sem_post(sem_t *sem);
int sem_getvalue(sem_t *sem, int *sval);

#ifdef __cplusplus
}
#endif

#endif
