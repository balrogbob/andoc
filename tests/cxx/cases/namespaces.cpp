// flags: -std=c++20
#include <stdio.h>
namespace a {
int x = 1;
namespace b {
int x = 2;
struct T {};
int f(T) { return 3; }
void g() { printf("a::b::g "); }
} // namespace b
inline namespace v1 {
int y = 4;
struct Q {};
int h(Q) { return 5; }
} // namespace v1
using namespace b;
int z() { return b::x; }
} // namespace a
namespace c = a::b;
namespace a::b::d {
int deep = 9;
}
namespace {
int hidden = 7;
}
using a::y;
namespace u {
using a::b::f;
using c::T;
int q(T t) { return f(t); }
} // namespace u
int x = 100;
int main() {
  using namespace a;
  g();
  printf("%d %d %d %d %d %d\n", ::x, a::x, c::x, y, a::v1::y, z());
  c::T t;
  printf("%d %d %d %d\n", f(t), h(a::Q()), c::d::deep, hidden);
  int f = 3;
  printf("%d %d\n", f, a::b::f(t));
  {
    using a::b::x;
    printf("%d\n", x);
  }
  namespace z = c::d;
  printf("%d %d\n", z::deep, u::q(t));
}
