#include "exceptions.h"

struct P {
  N a;
  N b[2];
  N c;
};
struct Q : P {
  N d;
};
void f() {
  Q q{{1, {2, 3}, 4}, 5};
  Q r(q);
  Q s(static_cast<Q &&>(q));
  r = s;
}
int main() { sweep(f, 22); }
