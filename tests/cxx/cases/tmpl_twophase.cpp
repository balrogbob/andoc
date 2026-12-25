#include <stdio.h>
void f(double) { puts("f(double)"); }
template <class T> void g(T t) {
  f(t);
  f(1);
}
namespace N {
struct X {};
void f(X) { puts("N::f"); }
} // namespace N
void f(int) { puts("f(int)"); }
struct Base0 {
  int z = 9;
};
template <class T> struct Base {
  int m = 3;
  int foo() { return 4; }
  typedef int type;
  template <class U> int tm(U) { return 5; }
};
template <class T> struct Der : Base<T> {
  using Base<T>::foo;
  typename Base<T>::type q = 8;
  int f() { return this->m + foo() + Base<T>::m + this->template tm<int>(1) + q; }
};
int m = 100;
template <class T> struct Der2 : Base<T> {
  int f() { return m; }
};
int main() {
  g(1);
  g(N::X());
  Der<int> d;
  printf("%d %d\n", d.f(), Der2<int>().f());
}
