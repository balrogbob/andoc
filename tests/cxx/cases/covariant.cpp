// flags: -std=c++20
#include <stdio.h>
struct X {
  int x = 1;
  virtual ~X() {}
};
struct Y {
  int y = 2;
  virtual ~Y() {}
};
struct Z : Y, virtual X {
  int z = 3;
};
struct A {
  virtual X *get() = 0;
  virtual const X &cr() const = 0;
};
struct B : A {
  Z q;
  Z *get() override { return &q; }
  const Z &cr() const override { return q; }
};
struct C : B {
  Z *get() override { return nullptr; }
};
int main() {
  B b;
  A &a = b;
  printf("%d %d %d\n", a.get()->x, b.get()->z, a.cr().x);
  C c;
  A *p = &c;
  printf("%d\n", p->get() == nullptr);
}
