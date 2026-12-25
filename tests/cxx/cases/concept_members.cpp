// flags: -std=c++20
#include <cstdio>
#include <type_traits>
template <class T>
concept small = sizeof(T) <= 4;
template <class T> struct V {
  T t;
  V()
    requires small<T>
      : t(1) {}
  V() : t(2) {}
  int f()
    requires small<T>
  {
    return 1;
  }
  int f() { return 2; }
  void bad()
    requires small<T>
  {
    static_assert(sizeof(T) <= 4);
  }
  friend int h(V)
    requires small<T>
  {
    return 7;
  }
  ~V()
    requires small<T>
  {
    printf("small\n");
  }
  ~V() { printf("big\n"); }
};
template struct V<double>;
template <class T> struct W {
  T t;
  W(const W &) = default;
  W() = default;
  template <class U>
    requires(!small<U>)
  W(U u) : t(u) {}
  bool operator==(const W &) const
    requires small<T>
  = default;
};
template <class T>
concept eq = requires(T a) { a == a; };
int main() {
  V<int> a;
  V<double> b;
  printf("%g %g %d %d %d\n", a.t + 0., b.t, a.f(), b.f(), h(a));
  a.bad();
  W<int> w(2.0), v;
  v.t = 2;
  printf("%d %d %d\n", w == v, eq<W<int>>, eq<W<double>>);
}
