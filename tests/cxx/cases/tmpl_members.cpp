#include <stdio.h>
template <class T> struct A {
  T v;
  template <class U> A(U u) : v(u) {}
  A() : v() {}
  template <class U> U as() const { return (U)v; }
  template <class U> A &operator=(const A<U> &o) {
    v = o.v * 2;
    return *this;
  }
  template <class U> struct In {
    U u;
    T t;
    static int sz() { return sizeof(In); }
  };
  operator T() const { return v; }
};
template <class T> struct B {
  template <class U> void put(U u);
  template <class U> static U twice(U u) { return u + u; }
  struct N {
    T x;
    void f();
  };
};
template <class T> template <class U> void B<T>::put(U u) { printf("%zu %zu\n", sizeof(T), sizeof(U)); }
template <class T> void B<T>::N::f() { printf("N%zu\n", sizeof(x)); }
template <class T> int g(T t) {
  A<T> a(t);
  return a.template as<int>() + A<T>::template In<char>::sz();
}
int main() {
  A<int> a(3);
  A<double> d;
  d = a;
  printf("%g %d %g\n", d.v, a.as<int>(), a.as<double>());
  int q = a;
  printf("%d\n", q);
  B<char> b;
  b.put(1.0);
  b.put('c');
  printf("%d %g\n", B<int>::twice(4), b.twice(1.5));
  B<short>::N n;
  n.f();
  printf("%d\n", g(5));
  printf("%d\n", A<int>::In<long>::sz());
}
