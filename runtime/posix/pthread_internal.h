/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* pthread_internal.h - private declarations of the POSIX threads runtime
 * (runtime/posix/pthread_*.c, thrd_*.c). Not installed. Declares the Win32
 * and ucrt functions used, so the runtime does not depend on windows.h
 * (whose integer types are LLP64 in include/windows). */
#ifndef ANDOC_PTHREAD_INTERNAL_H
#define ANDOC_PTHREAD_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
#include <semaphore.h>
#include <threads.h>

/* errno values come from <errno.h> (P-LIBC), as in every other file. */
#include <errno.h>
int *__errno_location(void);
#define PX_SET_ERRNO(e) (*__errno_location() = (e))

/* Win32 types (kernel32 / ucrtbase) as the runtime uses them. */
typedef void *PX_HANDLE;
typedef unsigned int PX_DWORD;
typedef int PX_BOOL;
typedef unsigned char PX_BOOLEAN;   /* Windows leaves the rest of the register as it was */
typedef struct { void *Ptr; } PX_SRWLOCK;
typedef struct { void *Ptr; } PX_CONDITION_VARIABLE;
typedef struct { void *Ptr; } PX_INIT_ONCE;

#define PX_INFINITE 0xffffffffu
#define PX_WAIT_OBJECT_0 0u
#define PX_WAIT_TIMEOUT 258u
#define PX_CREATE_SUSPENDED 0x4u
#define PX_FALSE 0
#define PX_TRUE 1

void AcquireSRWLockExclusive(PX_SRWLOCK *);
void ReleaseSRWLockExclusive(PX_SRWLOCK *);
PX_BOOLEAN TryAcquireSRWLockExclusive(PX_SRWLOCK *);
void AcquireSRWLockShared(PX_SRWLOCK *);
void ReleaseSRWLockShared(PX_SRWLOCK *);
PX_BOOLEAN TryAcquireSRWLockShared(PX_SRWLOCK *);
PX_BOOL SleepConditionVariableSRW(PX_CONDITION_VARIABLE *, PX_SRWLOCK *, PX_DWORD ms, unsigned long flags);
void WakeConditionVariable(PX_CONDITION_VARIABLE *);
void WakeAllConditionVariable(PX_CONDITION_VARIABLE *);
PX_BOOL InitOnceBeginInitialize(PX_INIT_ONCE *, unsigned long flags, PX_BOOL *pending, void **context);
PX_BOOL InitOnceComplete(PX_INIT_ONCE *, unsigned long flags, void *context);

PX_DWORD FlsAlloc(void (*callback)(void *));
PX_BOOL FlsFree(PX_DWORD index);
void *FlsGetValue(PX_DWORD index);
PX_BOOL FlsSetValue(PX_DWORD index, void *value);

PX_DWORD GetCurrentThreadId(void);
PX_HANDLE GetCurrentThread(void);
PX_DWORD WaitForSingleObject(PX_HANDLE, PX_DWORD ms);
PX_DWORD WaitForSingleObjectEx(PX_HANDLE, PX_DWORD ms, PX_BOOL alertable);
PX_BOOL CloseHandle(PX_HANDLE);
PX_DWORD ResumeThread(PX_HANDLE);
void Sleep(PX_DWORD ms);
PX_BOOL SwitchToThread(void);
void ExitThread(PX_DWORD code);
PX_DWORD GetCurrentProcessorNumber(void);
PX_BOOL SetThreadAffinityMask(PX_HANDLE, unsigned long long mask);
PX_BOOL GetProcessAffinityMask(PX_HANDLE, unsigned long long *process, unsigned long long *system);
PX_HANDLE GetCurrentProcess(void);
PX_BOOL GetExitCodeThread(PX_HANDLE, PX_DWORD *code);
long SetThreadDescription(PX_HANDLE, const unsigned short *name);
void GetSystemTimePreciseAsFileTime(uint64_t *filetime);
PX_HANDLE CreateSemaphoreW(void *attrs, long initial, long max, const unsigned short *name);
PX_HANDLE OpenSemaphoreW(unsigned long access, PX_BOOL inherit, const unsigned short *name);
PX_BOOL ReleaseSemaphore(PX_HANDLE, long count, long *previous);

/* ucrtbase: thread creation (the CRT's per-thread state is set up by _beginthreadex). */
uintptr_t _beginthreadex(void *security, unsigned stack_size, unsigned (*start)(void *),
                         void *arg, unsigned initflag, unsigned *thrdaddr);
void _endthreadex(unsigned code);

/* Other runtime pieces (POSIX layer, P-CORE / P-LIBC). */
int clock_gettime(int clock_id, struct timespec *ts);
void *malloc(size_t n);
void *calloc(size_t n, size_t m);
void free(void *p);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
size_t strlen(const char *s);
void abort(void);
/* Signals (sig_core.c): a record for a new thread before it runs (it
 * inherits the creator's mask), attaching at thread start, pthread_kill. */
void __px_sig_thread_prep(unsigned int tid);
void __px_sig_attach(void);
int __px_sig_thread_kill(unsigned int tid, int sig, int code, const union sigval *val);

/* CLOCK ids as on Linux. */
#define PX_CLOCK_REALTIME 0
#define PX_CLOCK_MONOTONIC 1
#define PX_CLOCK_THREAD_CPUTIME_ID 3

/* Per-thread record. A pthread_t is the address of one of these; the record
 * exists from pthread_create (or from the first pthread call of a foreign
 * thread) until the thread has exited and been joined or detached. */
struct px_keyval {
  void *value;
  unsigned int gen;
  unsigned int pad;
};
struct px_thread {
  PX_HANDLE handle;                   /* thread handle, NULL for foreign threads */
  void *(*start)(void *);
  void *arg;
  void *retval;
  unsigned int detached;              /* 1 when detached (or foreign) */
  unsigned int exited;
  unsigned int joining;               /* join in progress or done */
  unsigned int cancel_state;          /* PTHREAD_CANCEL_ENABLE / DISABLE */
  unsigned int cancel_type;
  unsigned int cancel_pending;
  struct __pthread_cleanup_frame *cleanup;
  struct px_keyval *keyvals;          /* PTHREAD_KEYS_MAX entries, allocated on first setspecific */
  char name[16];
  unsigned int tid;                   /* Windows thread id (signals) */
};
typedef struct px_thread px_thread;

/* Helpers shared by the pthread_*.c files. */
px_thread *px_self(void);                 /* the calling thread's record, created if foreign */
px_thread *px_from_pthread(pthread_t t);
unsigned long px_owner_id(px_thread *t);  /* value stored in mutex owner fields */
void px_thread_finish(px_thread *t, void *retval);   /* runs cleanup handlers and key destructors */
uint64_t px_now_ns(int clock_id);         /* current time on a POSIX clock, in ns */
PX_DWORD px_ms_until(const struct timespec *abstime, int clock_id);  /* 0 when already past */
int px_abs_past(const struct timespec *abstime, int clock_id);       /* 1 when abstime <= now */
int px_timespec_valid(const struct timespec *ts);
extern PX_DWORD px_fls_index;             /* FLS slot holding the thread record */

#endif
