#include "exceptions.h"

struct A {
  ~A() noexcept(false) {
    puts("~A");
    throw 2;
  }
};
struct B {
  ~B() { puts("~B"); }
};
struct C : A {
  B b;
  ~C() noexcept(false) { puts("~C"); }
};
struct D {
  A a;
  B b;
};
struct F {
  int i;
  F(int i) : i(i) {}
  ~F() noexcept(false) {
    printf("~F%d\n", i);
    if (i == 2)
      throw i;
  }
};
int g(int k) {
  F a(1);
  F b(k);
  F c(3);
  if (k == 2)
    return 5;
  return 6;
}
int main() {
  try {
    C c;
  } catch (int e) {
    printf("%d\n", e);
  }
  try {
    D d;
  } catch (int e) {
    printf("%d\n", e);
  }
  printf("%d%d%d\n", noexcept(C().~C()), noexcept(D().~D()), noexcept(B().~B()));
  try {
    printf("%d\n", g(1));
    printf("%d\n", g(2));
  } catch (int e) {
    printf("%d\n", e);
  }
  try {
    C *c = new C;
    delete c;
  } catch (int e) {
    printf("%d\n", e);
  }
  for (int i = 0; i < 4; i++)
    try {
      F f(i);
      if (i == 1)
        continue;
      if (i == 2)
        break;
      puts("x");
    } catch (int e) {
      printf("loop %d\n", e);
    }
}
