#include <cstdio>
void *f();
void *f() {
  static int x;
  return &x;
}
int main() {
  auto *p = f();
  auto **q = &p;
  const auto *r = p;
  const auto &s = p;
  auto l = [](auto *z) { return sizeof(z); };
  printf("%d%d%d\n", p == r, s == *q, (int)l(p));
}
