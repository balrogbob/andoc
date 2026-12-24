// flags: -std=c++20
#include <stdio.h>
struct B {
  unsigned a : 3;
  int b : 5;
  bool c : 1;
  enum E { X, Y, Z } e : 2;
  long long l : 40;
  unsigned : 0;
  int z : 4 = 3;
  B() : a(5), b(-3), c(true), e(Z), l(1LL << 38) {}
};
int main() {
  B b;
  printf("%d %d %d %d %lld %d %zu\n", b.a, b.b, b.c, b.e, b.l, b.z, sizeof(B));
  b.a += 5;
  b.b--;
  ++b.z;
  b.e = B::Y;
  int r = b.a;
  const int &cr = b.a;
  b.a = 0;
  printf("%d %d %d %d %d\n", r, cr, b.b, b.z, b.e);
  auto x = b.c ? b.z : b.b;
  printf("%d\n", x);
}
