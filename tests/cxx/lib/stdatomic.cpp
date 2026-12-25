// <stdatomic.h> in C++. The system's library has it only in C++23.
#include <cstdio>
#include <atomic>
#if __has_include(<__ac/config.h>)
#include <stdatomic.h>
#else
using namespace std;
#define _Atomic(T) atomic<T>
#endif
struct S { _Atomic(int) n; atomic_uint_fast32_t u; atomic_flag f = ATOMIC_FLAG_INIT; };
#if ATOMIC_INT_LOCK_FREE != 2 || ATOMIC_POINTER_LOCK_FREE != 2
#error lock free
#endif
int main() {
  static S s;
  atomic_init(&s.n, 3);
  atomic_fetch_add(&s.n, 4);
  atomic_store_explicit(&s.u, 9u, memory_order_release);
  int e = 7;
  bool ok = atomic_compare_exchange_strong(&s.n, &e, 8);
  printf("%d %d %u %d %d\n", ok, atomic_load(&s.n), (unsigned)atomic_load(&s.u), atomic_flag_test_and_set(&s.f),
         atomic_flag_test_and_set(&s.f));
}
