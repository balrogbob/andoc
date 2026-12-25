#include <stdio.h>
template <int N> struct Fib {
  enum { v = Fib<N - 1>::v + Fib<N - 2>::v };
};
template <> struct Fib<1> {
  enum { v = 1 };
};
template <> struct Fib<0> {
  enum { v = 0 };
};
template <class T> constexpr T pw(T b, int e) { return e ? b * pw(b, e - 1) : T(1); }
template <class T> int kind(T t) {
  if constexpr (sizeof(T) == 1)
    return t.size();
  else if constexpr (sizeof(T) == 4) {
    return 4;
  } else {
    return 8;
  }
}
template <class T, int N> struct Arr {
  T d[N];
  constexpr int size() const { return N; }
  constexpr T operator[](int i) const { return d[i]; }
};
constexpr Arr<int, 3> ar{{1, 2, 3}};
template <class T> constexpr int depth(T) { return 0; }
template <class T> constexpr int depth(T *p) { return 1 + depth(T()); }
int main() {
  printf("%d\n", Fib<20>::v);
  constexpr long q = pw(3L, 5);
  int a[pw(2, 3)];
  static_assert(ar[1] == 2 && ar.size() == 3);
  printf("%ld %zu %d %d %d\n", q, sizeof a, kind(1), kind(1.0), depth((int ***)0));
}
