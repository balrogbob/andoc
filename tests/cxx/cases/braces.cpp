// flags: -std=c++20
#include <stdio.h>
struct P {
  int x, y;
};
struct R {
  P a, b;
  int c[3];
  const char *s;
};
struct C {
  C(int a, int b) { printf("C(%d,%d) ", a, b); }
  C(const P &p) { printf("C(P%d) ", p.x); }
};
void f(P p) { printf("%d,%d ", p.x, p.y); }
P g() { return {7, 8}; }
int h(int a = 1, P p = {2, 3}) { return a + p.x + p.y; }
int main() {
  R r = {1, 2, 3, 4, 5, 6};
  R q{{1}, {.x = 5, .y = 6}, {9}, "s"};
  printf("%d %d %d %d %s\n", r.b.y, r.c[1], q.b.y, q.c[2], q.s);
  f({1, 2});
  f({});
  f(g());
  C c{1, 2};
  C d = {3, 4};
  printf("%d\n", h());
  int a[]{1, 2, 3};
  int b[2][2] = {{1, 2}, {3}};
  printf("%zu %d\n", sizeof a, b[1][1]);
  int z{};
  double dd{3};
  P *pp = new P{4, 5};
  printf("%d %g %d\n", z, dd, pp->y);
  delete pp;
  P arr[3] = {{1, 2}, {3}};
  printf("%d %d\n", arr[1].x, arr[2].y);
  int i = {3};
  auto j{4};
  printf("%d\n", i + j);
}
