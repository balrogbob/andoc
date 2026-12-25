#include <stdio.h>
struct A {
  A() { v(); }
  virtual ~A() { v(); }
  virtual void v() { printf("A "); }
  void call() { v(); }
};
struct B : A {
  B() {
    v();
    call();
  }
  ~B() { v(); }
  void v() override {
    printf("B ");
    A::v();
  }
};
struct C : B {
  void v() override { printf("C "); }
};
struct Pv {
  virtual int f() = 0;
  int g() { return f() + 1; }
  virtual ~Pv() = default;
};
int Pv::f() { return 10; }
struct Im : Pv {
  int f() override { return Pv::f() * 2; }
};
int main() {
  {
    C c;
    c.call();
    A &a = c;
    a.v();
    a.A::v();
  }
  puts("");
  Im i;
  Pv *p = &i;
  printf("%d %d\n", p->g(), p->f());
  auto m = &A::v;
  C c;
  (c.*m)();
  puts("");
}
