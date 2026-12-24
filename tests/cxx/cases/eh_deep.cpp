#include "exceptions.h"
int fac(int n) {
  N x(n);
  if (!n)
    throw 0;
  return n * fac(n - 1);
}
struct Big {
  char c[200];
  N n;
  Big() : n(7) { c[5] = 9; }
};
Big mk(int i) {
  Big b;
  if (i)
    throw b;
  return b;
}
int main() {
  try {
    fac(5);
  } catch (int) {
  }
  try {
    printf("%d\n", mk(0).c[5]);
    mk(1);
  } catch (Big b) {
    printf("%d %d\n", b.c[5], b.n.id);
  }
  printf("%d\n", N::live);
}
