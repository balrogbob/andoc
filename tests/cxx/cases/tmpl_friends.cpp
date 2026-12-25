#include <stdio.h>
template <class T> struct A {
  T v;
  friend A operator+(A x, A y) { return A{x.v + y.v}; }
  friend bool operator==(const A &x, const A &y) { return x.v == y.v; }
  template <class U> friend struct B;
  template <class U> friend int peek(const A<U> &);
  friend void swap(A &x, A &y) {
    T t = x.v;
    x.v = y.v;
    y.v = t;
    puts("swap");
  }

private:
  int secret = 7;

public:
  A(T x) : v(x) {}
};
template <class U> struct B {
  static int f(A<U> &a) { return a.secret; }
};
template <class U> int peek(const A<U> &a) { return a.secret; }
template <class T> class C;
template <class T> int look(C<T> &);
template <class T> class C {
  T x = 4;
  friend int look<T>(C<T> &);
};
template <class T> int look(C<T> &c) { return c.x; }
int main() {
  A<int> a{1}, b{2};
  A<int> c = a + b;
  printf("%d %d %d\n", c.v, a == b, c == A<int>{3});
  printf("%d %d\n", B<int>::f(a), peek(a));
  swap(a, b);
  printf("%d\n", a.v);
  C<int> k;
  printf("%d\n", look(k));
  A<double> d{1.5};
  printf("%g\n", (d + d).v);
}
