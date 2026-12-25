#include "exceptions.h"

struct B {
  N x;
  B(int i) : x(i) {}
  ~B() { puts("~B"); }
};
struct V {
  N v;
  V() : v(77) {}
  ~V() { puts("~V"); }
};
struct M : B, virtual V {
  N a;
  N b;
  N arr[3];
  N d = 8;
  M() : B(1), a(2), b(3) {
    N l(4);
    puts("body");
  }
  M(int) : M() { N q(9); }
  ~M() { puts("~M"); }
};
struct Z : M {
  N z;
  Z() : M(1), z(33) {}
};
void f() {
  Z m;
  puts("made");
}
int main() { sweep(f, 14); }
