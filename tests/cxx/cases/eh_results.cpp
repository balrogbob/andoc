#include "exceptions.h"

N r1() {
  N r(1);
  N s(2);
  r.id = 9;
  return r;
}
N r2(bool b) {
  N r(3);
  if (b)
    return r;
  N q(4);
  return q;
}
struct T {
  int x;
  ~T() {}
};
T r3() {
  T t;
  t.x = 4;
  N n(5);
  return t;
}
void f() {
  N a = r1();
  N b = r2(true);
  N c = r2(false);
  printf("%d\n", r3().x);
}
int main() { sweep(f, 12); }
