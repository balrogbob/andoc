/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bits/pthreadtypes.h - pthread types for the andoc POSIX layer (x86_64-windows-posix).
 *
 * Layouts are chosen so that every object is zero-initialisable and the
 * static initialisers (PTHREAD_MUTEX_INITIALIZER and friends) are all-zero
 * bit patterns, which the Win32 SRWLOCK / CONDITION_VARIABLE / INIT_ONCE
 * objects inside them accept as their initial state. The fields named __...
 * are private to runtime/posix/pthread_*.c. */
#ifndef _ANDOC_BITS_PTHREADTYPES_H
#define _ANDOC_BITS_PTHREADTYPES_H

typedef unsigned long pthread_t;          /* address of the runtime's thread record */

typedef union {
  char __size[64];
  long __align;
} pthread_attr_t;

typedef struct __pthread_mutex_s {
  void *__srw;                 /* SRWLOCK (one pointer, zero = unlocked) */
  unsigned int __type;         /* 0 normal, 1 recursive, 2 errorcheck */
  unsigned int __count;        /* recursion depth (recursive, errorcheck) */
  unsigned long __owner;       /* owning pthread_t while locked (recursive, errorcheck) */
} pthread_mutex_t;

typedef union {
  char __size[4];
  int __align;
} pthread_mutexattr_t;

typedef struct __pthread_cond_s {
  void *__cv;                  /* CONDITION_VARIABLE (one pointer, zero = initial) */
  unsigned int __clock;        /* clock for timedwait: 0 CLOCK_REALTIME, 1 CLOCK_MONOTONIC */
  unsigned int __pad;
} pthread_cond_t;

typedef union {
  char __size[4];
  int __align;
} pthread_condattr_t;

typedef struct __pthread_rwlock_s {
  void *__srw;                 /* SRWLOCK */
  unsigned long __writer;      /* owning pthread_t of the write lock, 0 when none */
  unsigned int __kind;         /* 0 default */
  unsigned int __pad;
} pthread_rwlock_t;

typedef union {
  char __size[8];
  long __align;
} pthread_rwlockattr_t;

typedef struct __pthread_barrier_s {
  void *__srw;                 /* SRWLOCK guarding the counters */
  void *__cv;                  /* CONDITION_VARIABLE for the phase change */
  unsigned int __count;        /* threads per phase */
  unsigned int __waiting;      /* threads waiting in this phase */
  unsigned int __phase;        /* incremented when a phase completes */
  unsigned int __pad;
} pthread_barrier_t;

typedef union {
  char __size[4];
  int __align;
} pthread_barrierattr_t;

typedef struct __pthread_spinlock_s {
  volatile int __lock;         /* 0 unlocked, 1 locked */
  unsigned int __pad;
} pthread_spinlock_t;

typedef unsigned int pthread_key_t;

typedef struct __pthread_once_s {
  void *__ptr;                 /* INIT_ONCE (zero = not run) */
} pthread_once_t;

#endif
