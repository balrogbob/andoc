#include "exceptions.h"

int use(const N &a, const N &b) { return a.id + b.id; }
N val(N a, int b) { return a.id * b; }
N mk(int i) { return N(i); }
void f() {
  N k(0);
  int r = use(N(1), k);
  r += val(k, 0).id;
  r += val(N(3), 1).id;
  r += mk(4).id;
  printf("%d\n", r);
  const N &x = mk(5);
  N y = x;
  printf("%d\n", r > 0 ? N(6).id : N(7).id);
  bool b = r && N(8).id && use(N(9), k);
  printf("%d\n", b);
}
int main() { sweep(f, 14); }
