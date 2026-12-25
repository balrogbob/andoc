// flags: -std=c++20
#include <cstdio>
#include <type_traits>
template <class T>
concept big = sizeof(T) > 4;
template <class T> struct S {
  T v;
  S() = default;
  S(const S &)
    requires big<T>
  = default;
  S(const S &o)
    requires(!big<T>)
      : v(o.v + 1) {}
  ~S()
    requires big<T>
  = default;
  ~S()
    requires(!big<T>)
  {
    printf("~%d\n", (int)v);
  }
};
template <class T> struct Q {
  friend int hid(Q, int)
    requires big<T>
  {
    return 1;
  }
  friend int hid(Q, long) { return 2; }
  explicit(sizeof(T) > 4) operator int() const { return 7; }
};
int main() {
  {
    S<int> a;
    a.v = 3;
    S<int> b(a);
    printf("%d\n", b.v);
  }
  {
    S<double> a;
    a.v = 4;
    S<double> b(a);
    printf("%g\n", b.v);
  }
  printf("%d %d\n", std::is_trivially_destructible_v<S<double>>, std::is_trivially_copyable_v<S<int>>);
  printf("%d %d\n", hid(Q<int>(), 1), hid(Q<long>(), 1));
  int x = Q<int>();
  printf("%d %d\n", x, std::is_convertible_v<Q<long>, int>);
}
