#include "exceptions.h"

int t() {
  N a(1);
  {
    N b(2);
    N c(3);
  }
  N d(4);
  for (int i = 0; i < 3; i++) {
    N e(10 + i);
    if (i == 1)
      continue;
    N f(20 + i);
    if (i == 2)
      break;
  }
  N g(5);
  return a.id + g.id;
}
void f() { printf("%d\n", t()); }
int main() { sweep(f, 12); }
