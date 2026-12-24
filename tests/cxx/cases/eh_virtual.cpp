#include "exceptions.h"
struct V {
  N v;
  V() : v(1) {}
  virtual int m() { return 1; }
  virtual ~V() {}
};
struct A : virtual V {
  N a;
  A(int i) : a(2) {
    if (i == 1)
      throw 1;
  }
  int m() override { throw 'm'; }
};
struct B : virtual V {
  N b;
  B(int i) : b(3) {
    if (i == 2)
      throw 2;
  }
  virtual int k() { throw 'k'; }
};
struct C : A, B {
  N c;
  C(int i) : A(i), B(i), c(4) {
    if (i == 3)
      throw 3;
  }
  int k() override { return m(); }
  ~C() { puts("~C"); }
};
int main() {
  for (int i = 0; i < 5; i++)
    try {
      C c(i);
      B &b = c;
      V &v = c;
      if (i == 4)
        printf("%d\n", b.k());
      printf("%d\n", v.m());
    } catch (int e) {
      printf("int %d\n", e);
    } catch (char e) {
      printf("char %c\n", e);
    }
  printf("%d\n", N::live);
}
