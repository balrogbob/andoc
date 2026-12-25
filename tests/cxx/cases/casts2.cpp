// flags: -std=c++20
#include <stdio.h>
#include <stdint.h>
struct B {
  int b = 1;
  virtual ~B() {}
};
struct C {
  int c = 2;
  virtual void f() {}
};
struct D : B, C {
  int d = 3;
};
struct I {
  int i;
};
struct J : I {
  int j;
};
enum class E { X = 2 };
void fn(int) {}
int main() {
  D d;
  C *c = &d;
  D *p = static_cast<D *>(c);
  printf("%d %d\n", p->d, (void *)c == (void *)p);
  B *b = &d;
  printf("%d %d %d\n", dynamic_cast<C *>(b)->c, dynamic_cast<D &>(*c).d,
         dynamic_cast<J *>((J *)0) == nullptr);
  const int k = 5;
  const int *kp = &k;
  int *np = const_cast<int *>(kp);
  printf("%d\n", *np);
  uintptr_t u = reinterpret_cast<uintptr_t>(&d);
  printf("%d\n", reinterpret_cast<D *>(u) == &d);
  float f = 1.0f;
  printf("%x\n", reinterpret_cast<unsigned &>(f));
  printf("%d %d %g\n", static_cast<int>(E::X), (int)3.9, double(7) / 2);
  void *v = &d;
  printf("%d\n", static_cast<D *>(v)->d);
  auto fp = reinterpret_cast<void (*)()>(fn);
  printf("%d\n", reinterpret_cast<void (*)(int)>(fp) == fn);
  B b2;
  printf("%d %d\n", dynamic_cast<D *>(&b2) == nullptr,
         dynamic_cast<const D *>(static_cast<const B *>(&d)) != nullptr);
  unsigned char uc = (unsigned char)300;
  printf("%d %d\n", uc, static_cast<bool>(0.5));
  J j;
  I &i = j;
  static_cast<J &>(i).j = 4;
  printf("%d\n", j.j);
  C *nc = nullptr;
  printf("%d\n", static_cast<D *>(nc) == nullptr);
  typedef unsigned long ul;
  printf("%lu %d\n", ul(3), int('a'));
  D &&dr = static_cast<D &&>(d);
  printf("%d\n", dr.d);
}
