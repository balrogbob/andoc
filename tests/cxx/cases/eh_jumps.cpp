#include "exceptions.h"

int t(int k) {
  N a(1);
again: {
  N b(2);
  try {
    N c(3);
    if (k--)
      goto again;
    if (k < -5)
      return 1;
    switch (k) {
    case -1: {
      N d(4);
      break;
    }
    default:
      puts("def");
    }
    return 7;
  } catch (int e) {
    N x(6);
    if (e == 4)
      return 8;
    goto out;
  }
}
out:
  N z(5);
  return 3;
}
void f() { printf("%d\n", t(1)); }
int main() { sweep(f, 9); }
