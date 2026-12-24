#include "exceptions.h"

struct A {
  int a = 1;
  virtual ~A() {}
};
struct B {
  int b = 2;
  virtual ~B() {}
};
struct C : A, B {
  int c = 3;
};
struct D;
struct P : private A {};
int main() {
  C c;
  try {
    throw &c;
  } catch (B *b) {
    printf("%d\n", b->b);
  }
  try {
    throw &c;
  } catch (B *const &b) {
    printf("%d\n", b->b);
  }
  try {
    throw C();
  } catch (B &b) {
    printf("%d\n", b.b);
  }
  try {
    throw C();
  } catch (B b) {
    printf("%d\n", b.b);
  }
  const C *k = &c;
  try {
    throw k;
  } catch (C *) {
    puts("bad");
  } catch (const void *p) {
    printf("%d\n", p == k);
  }
  try {
    throw &c;
  } catch (void *p) {
    printf("%d\n", p == &c);
  }
  try {
    throw P();
  } catch (A &) {
    puts("bad");
  } catch (P &) {
    puts("P");
  }
  try {
    throw nullptr;
  } catch (int *p) {
    printf("%d\n", p == nullptr);
  }
  int C::*m = &C::c;
  try {
    throw m;
  } catch (int C::*q) {
    printf("%d\n", c.*q);
  }
  int arr[3] = {4, 5, 6};
  try {
    throw arr;
  } catch (const int *p) {
    printf("%d\n", p[1]);
  }
  try {
    throw main;
  } catch (int (*f)()) {
    printf("%d\n", f == main);
  }
  enum E { x, y };
  try {
    throw y;
  } catch (int) {
    puts("bad");
  } catch (E e) {
    printf("%d\n", e);
  }
}
