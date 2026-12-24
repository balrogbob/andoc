#include "exceptions.h"

struct A {
  int n;
  A(int n) : n(n) { printf("A%d\n", n); }
  A(const A &a) : n(a.n + 10) { printf("cA%d\n", n); }
  ~A() { printf("~A%d\n", n); }
};
void g() {
  try {
    throw A(1);
  } catch (A &a) {
    a.n = 5;
    printf("in %d\n", a.n);
    throw;
  }
}
void h() {
  A l(50);
  try {
    g();
  } catch (A a) {
    printf("h %d\n", a.n);
    throw a;
  }
}
int main() {
  try {
    h();
  } catch (const A &a) {
    printf("m %d\n", a.n);
  }
  puts("end");
}
