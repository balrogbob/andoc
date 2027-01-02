// Overloads for const& and && of a pointer, and a class that converts to it.
// flags: -std=c++20
#include <cstdio>
#include <utility>
#include <vector>
struct B {};
struct X : B {};
template <class T> struct P {
  T *p;
  operator bool() const { return p; }
  operator T *() const { return p; }
};
void f(B *const &) { puts("c"); }
void f(B *&&) { puts("m"); }
struct I {
  int v = 3;
  operator int &() { return v; }
};
struct E {
  operator B *() { return nullptr; }
};
int main() {
  X x;
  P<X> p{&x};
  f(p);
  E e;
  f(e);
  std::vector<B *> v;
  v.push_back(p);
  printf("%d\n", v[0] == &x);
  B *b = &x;
  printf("%d%d%d\n", p == b, b != p, nullptr != p);
}
