// Threads, their synchronization, and the clocks.
#include <atomic>
#include <cstdlib>
#include <ctime>
#include <future>
#include <new>
#include <shared_mutex>
#ifdef _WIN32
#include "threads_win.h"
#else
#include <sched.h>
#include <unistd.h>
#endif

namespace std { inline namespace __ac {

namespace chrono {
#ifdef _WIN32
system_clock::time_point system_clock::now() noexcept {
  return time_point(nanoseconds(real_ns()));
}
steady_clock::time_point steady_clock::now() noexcept {
  return time_point(nanoseconds(monotonic_ns()));
}
#else
namespace {
nanoseconds read(clockid_t clock) noexcept {
  timespec t;
  clock_gettime(clock, &t);
  return seconds(t.tv_sec) + nanoseconds(t.tv_nsec);
}
}
system_clock::time_point system_clock::now() noexcept {
  return time_point(read(CLOCK_REALTIME));
}
steady_clock::time_point steady_clock::now() noexcept {
  return time_point(read(CLOCK_MONOTONIC));
}
#endif
}

#ifdef _WIN32
recursive_mutex::recursive_mutex() { __m.__recursive = true; }
recursive_mutex::~recursive_mutex() {}
condition_variable::condition_variable() : __c() {}
#else
recursive_mutex::recursive_mutex() {
  pthread_mutexattr_t a;
  pthread_mutexattr_init(&a);
  pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
  pthread_mutex_destroy(&__m);
  pthread_mutex_init(&__m, &a);
  pthread_mutexattr_destroy(&a);
}
recursive_mutex::~recursive_mutex() { pthread_mutex_destroy(&__m); }

condition_variable::condition_variable() {
  pthread_condattr_t a;
  pthread_condattr_init(&a);
  pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
  pthread_cond_init(&__c, &a);
  pthread_condattr_destroy(&a);
}
#endif

// Those who wait at an address are in the bucket that it hashes to.
namespace __detail {
namespace {
struct Bucket {
  mutex m;
  condition_variable changed;
  atomic<int> waiting{0};
};
Bucket& bucket_of(const void* p) {
  static Bucket* all = new Bucket[16];   // never destroyed: threads may outlive main
  uintptr_t h = reinterpret_cast<uintptr_t>(p);
  return all[(h >> 4 ^ h >> 9 ^ h >> 14) % 16];
}
}
bool __wait_at(const void* address, bool (*blocked)(void*), void* ctx, const long long* until) noexcept {
  Bucket& b = bucket_of(address);
  unique_lock<mutex> l(b.m);
  b.waiting.fetch_add(1);
  atomic_thread_fence(memory_order_seq_cst);
  bool is_blocked;
  while ((is_blocked = blocked(ctx)))
    if (!until)
      b.changed.wait(l);
    else if (b.changed.wait_until(l, chrono::steady_clock::time_point(chrono::nanoseconds(*until))) == cv_status::timeout) {
      is_blocked = blocked(ctx);
      break;
    }
  b.waiting.fetch_sub(1);
  return !is_blocked;
}
void __notify_at(const void* address) noexcept {
  Bucket& b = bucket_of(address);
  atomic_thread_fence(memory_order_seq_cst);
  if (b.waiting.load()) {
    lock_guard<mutex> l(b.m);
    b.changed.notify_all();
  }
}
}

void thread::__start(void* (*f)(void*), void* arg) {
  if (int e = pthread_create(&__t, nullptr, f, arg)) {
    __t = pthread_t();
    __throw_system_error(e, "thread");
  }
}
void thread::join() {
  int e = !joinable() ? EINVAL
          : pthread_equal(__t, pthread_self()) ? EDEADLK
                                               : pthread_join(__t, nullptr);
  if (e)
    __throw_system_error(e, "thread::join");
  __t = pthread_t();
}
void thread::detach() {
  int e = joinable() ? pthread_detach(__t) : EINVAL;
  if (e)
    __throw_system_error(e, "thread::detach");
  __t = pthread_t();
}
unsigned thread::hardware_concurrency() noexcept {
#ifdef _WIN32
  long n = static_cast<long>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
#else
  long n = sysconf(_SC_NPROCESSORS_ONLN);
#endif
  return n > 0 ? static_cast<unsigned>(n) : 0;
}

namespace __detail {

void __sleep(chrono::nanoseconds d) noexcept {
#ifdef _WIN32
  long long end = monotonic_ns() + d.count(), left = d.count();
  for (; left > 0; left = end - monotonic_ns())
    Sleep(wait_ms(left));
#else
  timespec t = __to_timespec(d);
  while (nanosleep(&t, &t) && errno == EINTR)
    continue;
#endif
}

// One lock and condition for all once_flags: calls are rare.
namespace {
pthread_mutex_t once_mutex = __AC_MUTEX_INIT;
pthread_cond_t once_done = __AC_COND_INIT;

// Sets the flag back to 0 unless the call returns.
struct once_call {
  int* state;
  int result = 0;
  ~once_call() {
    pthread_mutex_lock(&once_mutex);
    __atomic_store_n(state, result, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&once_done);
    pthread_mutex_unlock(&once_mutex);
  }
};
}

void __call_once(int* state, void (*f)(void*), void* arg) {
  pthread_mutex_lock(&once_mutex);
  while (*state == 1)
    pthread_cond_wait(&once_done, &once_mutex);
  if (*state == 2) {
    pthread_mutex_unlock(&once_mutex);
    return;
  }
  *state = 1;
  pthread_mutex_unlock(&once_mutex);
  once_call call{state};
  f(arg);
  call.result = 2;
}

__state::~__state() {
  // The last reference can be the thread's own.
  if (__worker.joinable())
    __worker.detach();
}
void __state::__claim() {
  lock_guard<mutex> g(__m);
  if (__satisfied)
    __throw_future_error(future_errc::promise_already_satisfied);
  __satisfied = true;
}
void __state::__publish() noexcept {
  lock_guard<mutex> g(__m);
  __ready = true;
  __cv.notify_all();
}
void __state::__set_exception(exception_ptr e) {
  __claim();
  __error = __ac::move(e);
  __publish();
}
void __state::__abandon() noexcept {
  {
    lock_guard<mutex> g(__m);
    if (__satisfied || !__retrieved)
      return;
  }
#if defined(__cpp_exceptions)
  __set_exception(__ac::make_exception_ptr(future_error(future_errc::broken_promise)));
#endif
}
void __state::__release_future() noexcept {
  if (__atomic_sub_fetch(&__futures, 1, __ATOMIC_ACQ_REL) == 0 && __worker.joinable())
    __worker.join();
  __release();
}
void __state::__wait() {
  unique_lock<mutex> l(__m);
  if (__deferred) {
    __deferred = false;
    l.unlock();
    __execute();
    l.lock();
  }
  while (!__ready)
    __cv.wait(l);
}
void __state::__check() {
  __wait();
  if (__error)
    rethrow_exception(__error);
}
future_status __state::__wait_for(chrono::nanoseconds d) {
  unique_lock<mutex> l(__m);
  if (__deferred)
    return future_status::deferred;
  return __cv.wait_for(l, d, [this] { return __ready; }) ? future_status::ready
                                                        : future_status::timeout;
}

void __throw_future_error(future_errc e) {
#if defined(__cpp_exceptions)
  throw future_error(e);
#else
  (void)e;
  abort();
#endif
}

}

namespace {
struct future_cat : error_category {
  constexpr future_cat() noexcept = default;
  const char* name() const noexcept override { return "future"; }
  string message(int ev) const override {
    switch (future_errc(ev)) {
    case future_errc::future_already_retrieved: return "Future already retrieved";
    case future_errc::promise_already_satisfied: return "Promise already satisfied";
    case future_errc::no_state: return "No associated state";
    case future_errc::broken_promise: return "Broken promise";
    }
    return "Unknown error";
  }
};
union immortal_future_cat {
  future_cat object;
  constexpr immortal_future_cat() : object() {}
  ~immortal_future_cat() {}
} future_object;
}

const error_category& future_category() noexcept { return future_object.object; }

future_error::future_error(future_errc e)
    : logic_error(__ac::make_error_code(e).message()), __code(__ac::make_error_code(e)) {}
future_error::~future_error() noexcept {}

}}
