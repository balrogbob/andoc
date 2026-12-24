// flags: -std=c++20
#include <stdio.h>
struct A {
  int v;
  bool operator==(const A &o) const {
    printf("eq ");
    return v == o.v;
  }
  bool operator==(int k) const { return v == k; }
};
struct B {
  int v;
};
bool operator==(const B &a, const A &b) { return a.v == b.v; }
struct DB {
  int q = 1;
  bool operator==(const DB &) const = default;
};
struct D : DB {
  int x, y;
  A z{1};
  int w[2][2] = {{1, 2}, {3, 4}};
  D(int x, int y, int k = 4) : x(x), y(y) { w[1][1] = k; }
  bool operator==(const D &) const = default;
};
struct F {
  int a;
  friend bool operator==(const F &, const F &) = default;
};
int main() {
  A a{1}, b{2};
  printf("%d %d %d %d %d\n", a == b, a != b, 1 == a, 2 != a, a == B{1});
  D d{1, 2}, e{1, 2}, f{1, 3};
  printf("%d %d %d\n", d == D(1, 2, 5), F{1} == F{1}, F{1} != F{1});
  printf("%d %d %d\n", d == e, d != f, d == f);
}
