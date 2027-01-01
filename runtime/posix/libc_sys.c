/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_sys.c - the platform layer under the C library: heap, thread id, yield,
 * spin lock. On Windows these are kernel32 calls (declared here with their real
 * 32-bit DWORD/BOOL types: this is LP64, so `long` would be wrong). On a Linux
 * host (tests/posix/libc/dev.sh) they use glibc's allocator and a TLS address. */
#include "libc_internal.h"

#ifdef __ANDOC_WINDOWS__
void *GetProcessHeap(void);
void *HeapAlloc(void *heap, unsigned int flags, size_t n);
void *HeapReAlloc(void *heap, unsigned int flags, void *p, size_t n);
int HeapFree(void *heap, unsigned int flags, void *p);
size_t HeapSize(void *heap, unsigned int flags, const void *p);
unsigned int GetCurrentThreadId(void);
int SwitchToThread(void);
void Sleep(unsigned int ms);
void ExitProcess(unsigned int code) __attribute__((noreturn));

static void *px_heap;
static void *heap(void) {
  if (!px_heap) px_heap = GetProcessHeap();
  return px_heap;
}
void *__lc_sys_alloc(size_t n) { return HeapAlloc(heap(), 0, n); }
void *__lc_sys_realloc(void *p, size_t n) { return HeapReAlloc(heap(), 0, p, n); }
void __lc_sys_free(void *p) { HeapFree(heap(), 0, p); }
size_t __lc_sys_size(void *p) { return HeapSize(heap(), 0, p); }
unsigned long __lc_sys_tid(void) { return GetCurrentThreadId(); }
void __lc_sys_yield(void) {
  static int spins;
  if ((++spins & 63) == 0) Sleep(1);
  else SwitchToThread();
}
void __lc_sys_exit(int status) { _exit(status); }
#else
extern void *__libc_malloc(size_t);
extern void *__libc_realloc(void *, size_t);
extern void __libc_free(void *);
extern size_t malloc_usable_size_host(void *) __attribute__((weak));
void *__lc_sys_alloc(size_t n) { return __libc_malloc(n); }
void *__lc_sys_realloc(void *p, size_t n) { return __libc_realloc(p, n); }
void __lc_sys_free(void *p) { __libc_free(p); }
size_t __lc_sys_size(void *p) { (void)p; return 0; }
static _Thread_local char px_tid_mark;
unsigned long __lc_sys_tid(void) { return (unsigned long)&px_tid_mark; }
extern int sched_yield(void);
void __lc_sys_yield(void) { sched_yield(); }
void __lc_sys_exit(int status) { _exit(status); }
#endif

void __lc_lock(px_lock *l) {
  unsigned long me = __lc_sys_tid();
  if (l->owner == me) {
    l->count++;
    return;
  }
  for (;;) {
    unsigned long expect = 0;
    if (__atomic_compare_exchange_n(&l->owner, &expect, me, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) break;
    __lc_sys_yield();
  }
  l->count = 1;
}

int __lc_trylock(px_lock *l) {
  unsigned long me = __lc_sys_tid();
  if (l->owner == me) {
    l->count++;
    return 0;
  }
  unsigned long expect = 0;
  if (!__atomic_compare_exchange_n(&l->owner, &expect, me, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return -1;
  l->count = 1;
  return 0;
}

void __lc_unlock(px_lock *l) {
  if (--l->count == 0) __atomic_store_n(&l->owner, 0, __ATOMIC_RELEASE);
}
