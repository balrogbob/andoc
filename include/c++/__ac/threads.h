// The thread functions that the library is written with: those of POSIX, and on
// Windows as much of them as it needs, over Win32 (runtime/cxx/threads_win.h).
#ifndef _AC_THREADS_H
#define _AC_THREADS_H

#include <__ac/config.h>

#ifndef _WIN32

#include <pthread.h>
#include <sched.h>
#define __AC_MUTEX_INIT PTHREAD_MUTEX_INITIALIZER
#define __AC_COND_INIT PTHREAD_COND_INITIALIZER
#define __AC_RWLOCK_INIT PTHREAD_RWLOCK_INITIALIZER

#else

#include <time.h>

__AC_BEGIN

struct pthread_mutex_t {
  void* __lock;             // SRWLOCK
  unsigned __owner, __count;
  bool __recursive;
};
struct pthread_cond_t {
  void* __c;                // CONDITION_VARIABLE
};
struct pthread_rwlock_t {
  void* __lock;             // SRWLOCK
  bool __written;           // locked by a writer
};
#define __AC_MUTEX_INIT {}
#define __AC_COND_INIT {}
#define __AC_RWLOCK_INIT {}

// The number of the thread in the upper half, its handle in the lower one. The
// latter is 0 in a thread that the library did not start.
using pthread_t = unsigned long long;

int pthread_mutex_lock(pthread_mutex_t*) noexcept;
int pthread_mutex_trylock(pthread_mutex_t*) noexcept;
int pthread_mutex_timedlock(pthread_mutex_t*, const timespec*) noexcept;
int pthread_mutex_unlock(pthread_mutex_t*) noexcept;
int pthread_cond_wait(pthread_cond_t*, pthread_mutex_t*) noexcept;
int pthread_cond_timedwait(pthread_cond_t*, pthread_mutex_t*, const timespec*) noexcept;
int pthread_cond_signal(pthread_cond_t*) noexcept;
int pthread_cond_broadcast(pthread_cond_t*) noexcept;
inline int pthread_cond_destroy(pthread_cond_t*) noexcept { return 0; }
int pthread_rwlock_rdlock(pthread_rwlock_t*) noexcept;
int pthread_rwlock_wrlock(pthread_rwlock_t*) noexcept;
int pthread_rwlock_tryrdlock(pthread_rwlock_t*) noexcept;
int pthread_rwlock_trywrlock(pthread_rwlock_t*) noexcept;
int pthread_rwlock_timedrdlock(pthread_rwlock_t*, const timespec*) noexcept;
int pthread_rwlock_timedwrlock(pthread_rwlock_t*, const timespec*) noexcept;
int pthread_rwlock_unlock(pthread_rwlock_t*) noexcept;
pthread_t pthread_self() noexcept;
int sched_yield() noexcept;

__AC_END

#endif
#endif
