// threads_win.h - the functions of include/c++/__ac/threads.h, and the clocks,
// over Win32. Part of thread.cpp.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cerrno>
#include <process.h>

namespace std { inline namespace __ac {

namespace {

SRWLOCK* srw(void** lock) { return reinterpret_cast<SRWLOCK*>(lock); }
CONDITION_VARIABLE* cv(pthread_cond_t* c) { return reinterpret_cast<CONDITION_VARIABLE*>(&c->__c); }

long long ticks_to_ns(long long n, long long per_second) {
  return n / per_second * 1000000000 + n % per_second * 1000000000 / per_second;
}
long long real_ns() {
  FILETIME t;                       // 100 ns units since 1601
  GetSystemTimePreciseAsFileTime(&t);
  unsigned long long n = static_cast<unsigned long long>(t.dwHighDateTime) << 32 | t.dwLowDateTime;
  return static_cast<long long>(n - 116444736000000000ull) * 100;
}
long long monotonic_ns() {
  static long long frequency;       // fixed while the system runs
  long long f = __atomic_load_n(&frequency, __ATOMIC_RELAXED);
  LARGE_INTEGER n;
  if (!f) {
    QueryPerformanceFrequency(&n);
    __atomic_store_n(&frequency, f = n.QuadPart, __ATOMIC_RELAXED);
  }
  QueryPerformanceCounter(&n);
  return ticks_to_ns(n.QuadPart, f);
}
long long ns_of(const timespec* t) { return t->tv_sec * 1000000000ll + t->tv_nsec; }

// Milliseconds for the system to wait, rounded up.
DWORD wait_ms(long long ns) {
  if (ns <= 0)
    return 0;
  long long ms = (ns + 999999) / 1000000;
  return ms > 0x7fffffff ? 0x7fffffff : static_cast<DWORD>(ms);
}

// The system's locks have no timed form: this tries, at first often.
template<class Try> int timed(Try attempt, const timespec* at) {
  for (int i = 0; attempt(); i++) {
    if (real_ns() >= ns_of(at))
      return ETIMEDOUT;
    if (i < 32)
      SwitchToThread();
    else
      Sleep(1);
  }
  return 0;
}

bool again(pthread_mutex_t* m) {
  if (!m->__recursive || __atomic_load_n(&m->__owner, __ATOMIC_RELAXED) != GetCurrentThreadId())
    return false;
  m->__count++;
  return true;
}
void own(pthread_mutex_t* m) {
  if (m->__recursive)
    __atomic_store_n(&m->__owner, GetCurrentThreadId(), __ATOMIC_RELAXED);
}

thread_local pthread_t self;

struct start {
  void* (*f)(void*);
  void* arg;
  pthread_t id;
};
unsigned run(void* p) {
  start s = *static_cast<start*>(p);
  delete static_cast<start*>(p);
  self = s.id;
  s.f(s.arg);
  return 0;
}

int pthread_create(pthread_t* t, const void*, void* (*f)(void*), void* arg) {
  start* s = new start{f, arg, 0};
  unsigned id;
  uintptr_t h = _beginthreadex(nullptr, 0, run, s, CREATE_SUSPENDED, &id);
  if (!h) {
    delete s;
    return EAGAIN;
  }
  *t = s->id = static_cast<pthread_t>(id) << 32 | h;
  ResumeThread(reinterpret_cast<HANDLE>(h));
  return 0;
}
HANDLE handle(pthread_t t) { return reinterpret_cast<HANDLE>(t & 0xffffffff); }
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
int pthread_detach(pthread_t t) { return CloseHandle(handle(t)) ? 0 : ESRCH; }
int pthread_join(pthread_t t, void**) {
  if (WaitForSingleObject(handle(t), INFINITE) != WAIT_OBJECT_0)
    return ESRCH;
  return pthread_detach(t);
}

}

int pthread_mutex_lock(pthread_mutex_t* m) noexcept {
  if (!again(m)) {
    AcquireSRWLockExclusive(srw(&m->__lock));
    own(m);
  }
  return 0;
}
int pthread_mutex_trylock(pthread_mutex_t* m) noexcept {
  if (!again(m)) {
    if (!TryAcquireSRWLockExclusive(srw(&m->__lock)))
      return EBUSY;
    own(m);
  }
  return 0;
}
int pthread_mutex_timedlock(pthread_mutex_t* m, const timespec* at) noexcept {
  return timed([m] { return pthread_mutex_trylock(m); }, at);
}
int pthread_mutex_unlock(pthread_mutex_t* m) noexcept {
  if (m->__recursive) {
    if (m->__count) {
      m->__count--;
      return 0;
    }
    __atomic_store_n(&m->__owner, 0u, __ATOMIC_RELAXED);
  }
  ReleaseSRWLockExclusive(srw(&m->__lock));
  return 0;
}

int pthread_cond_wait(pthread_cond_t* c, pthread_mutex_t* m) noexcept {
  SleepConditionVariableSRW(cv(c), srw(&m->__lock), INFINITE, 0);
  return 0;
}
int pthread_cond_timedwait(pthread_cond_t* c, pthread_mutex_t* m, const timespec* at) noexcept {
  long long left = ns_of(at) - monotonic_ns();
  if (SleepConditionVariableSRW(cv(c), srw(&m->__lock), wait_ms(left), 0))
    return 0;
  return monotonic_ns() >= ns_of(at) ? ETIMEDOUT : 0;
}
int pthread_cond_signal(pthread_cond_t* c) noexcept {
  WakeConditionVariable(cv(c));
  return 0;
}
int pthread_cond_broadcast(pthread_cond_t* c) noexcept {
  WakeAllConditionVariable(cv(c));
  return 0;
}

int pthread_rwlock_rdlock(pthread_rwlock_t* l) noexcept {
  AcquireSRWLockShared(srw(&l->__lock));
  return 0;
}
int pthread_rwlock_wrlock(pthread_rwlock_t* l) noexcept {
  AcquireSRWLockExclusive(srw(&l->__lock));
  l->__written = true;
  return 0;
}
int pthread_rwlock_tryrdlock(pthread_rwlock_t* l) noexcept {
  return TryAcquireSRWLockShared(srw(&l->__lock)) ? 0 : EBUSY;
}
int pthread_rwlock_trywrlock(pthread_rwlock_t* l) noexcept {
  if (!TryAcquireSRWLockExclusive(srw(&l->__lock)))
    return EBUSY;
  l->__written = true;
  return 0;
}
int pthread_rwlock_timedrdlock(pthread_rwlock_t* l, const timespec* at) noexcept {
  return timed([l] { return pthread_rwlock_tryrdlock(l); }, at);
}
int pthread_rwlock_timedwrlock(pthread_rwlock_t* l, const timespec* at) noexcept {
  return timed([l] { return pthread_rwlock_trywrlock(l); }, at);
}
int pthread_rwlock_unlock(pthread_rwlock_t* l) noexcept {
  if (l->__written) {               // then no one else has it
    l->__written = false;
    ReleaseSRWLockExclusive(srw(&l->__lock));
  } else {
    ReleaseSRWLockShared(srw(&l->__lock));
  }
  return 0;
}

pthread_t pthread_self() noexcept {
  if (!self)
    self = static_cast<pthread_t>(GetCurrentThreadId()) << 32;
  return self;
}
int sched_yield() noexcept {
  SwitchToThread();
  return 0;
}

}}
