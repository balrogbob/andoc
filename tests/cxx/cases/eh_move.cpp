#include "exceptions.h"

void a() {
  N n(1);
  throw n;
}
void b() {
  N n(2);
  try {
    throw n;
  } catch (N &m) {
    printf("%d\n", m.id);
  }
  printf("n %d\n", n.id);
}
void c(N n) { throw n; }
void d(const N &n) { throw n; }
void e() {
  N x(4);
  try {
    N n(3);
    throw n;
  } catch (N m) {
    printf("%d\n", m.id);
    throw m;
  }
}
void w(void (*f)()) {
  try {
    f();
  } catch (N &n) {
    printf("got %d\n", n.id);
  }
}
void f() {
  w(a);
  w(b);
  w(e);
  try {
    c(N(7));
  } catch (N &n) {
    printf("%d\n", n.id);
  }
  try {
    d(N(8));
  } catch (N &n) {
    printf("%d\n", n.id);
  }
}
int main() { sweep(f, 3); }
