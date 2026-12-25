#include <stdio.h>
int glob = 4;
void fun() { puts("fun"); }
struct S {
  int a, b;
  int m() { return a; }
};
enum E { e1, e2 };
enum class F : char { x = 'x' };
template <int *P> int deref() { return *P; }
template <void (*F)()> void call() { F(); }
template <int S::*M> int mem(S &s) { return s.*M; }
template <int (S::*M)()> int memf(S &s) { return (s.*M)(); }
template <E e> int en() { return e; }
template <F f> int en2() { return (int)f; }
template <int &R> void inc() { R++; }
template <auto V> auto val() { return V; }
template <class T, T v> struct C {
  static constexpr T value = v;
};
template <bool B> struct Bo {
  static int f() { return B; }
};
template <unsigned char c> int uc() { return c; }
template <void *p> int isnull() { return p == nullptr; }
int main() {
  printf("%d\n", deref<&glob>());
  call<fun>();
  call<&fun>();
  S s = {5, 6};
  printf("%d %d %d %d %d\n", mem<&S::a>(s), mem<&S::b>(s), memf<&S::m>(s), en<e2>(), en2<F::x>());
  inc<glob>();
  printf("%d %d %c\n", glob, val<7>(), val<'c'>());
  printf("%d %ld %d %d %d %d\n", C<int, 3>::value, C<long, -4>::value, Bo<(3 > 2)>::f(), Bo<!1>::f(),
         uc<200>(), isnull<nullptr>());
}
