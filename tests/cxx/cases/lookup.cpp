#include <stdio.h>
// members used before they are declared, default args seeing the whole class
struct A {
  int f() { return g() + K + sizeof(In); }
  int g(int x = dflt()) { return x + mem; }
  static int dflt() { return later; }
  struct In {
    long q;
  };
  enum { K = 10 };
  int mem = later * 2;
  static const int later = 3;
  typedef int T;
  T h(T t) {
    struct L {
      T z;
    };
    L l{t};
    return l.z;
  }
  friend int ff(A &a) { return a.g() + later; }
};
int main() {
  A a;
  printf("%d %d %d %d\n", a.f(), a.g(1), a.h(5), ff(a));
}
