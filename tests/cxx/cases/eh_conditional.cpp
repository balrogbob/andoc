#include "exceptions.h"

int f(int x) { return x > 0 ? x : throw x; }
int g(int x) {
  int y = 1;
  int &r = x ? y : throw 'c';
  r = 9;
  return y;
}
struct S {
  int v;
  S(int v) : v(v) {}
  S(const S &s) : v(s.v + 1) { puts("copy"); }
};
S h(bool b) {
  S s(4);
  return b ? s : throw s;
}
S k(bool b) { return b ? throw 1.5 : S(8); }
void v(bool b) {
  b ? throw 1L : (void)0;
  b ? (void)0 : throw 2L;
}
const char *z(int i) { return i ? "abc" : throw i; }
int main() {
  try {
    printf("%d\n", f(3));
    f(-2);
  } catch (int e) {
    printf("%d\n", e);
  }
  try {
    printf("%d\n", g(1));
    g(0);
  } catch (char c) {
    printf("%c\n", c);
  }
  try {
    printf("%d\n", h(1).v);
    h(0);
  } catch (S &s) {
    printf("%d\n", s.v);
  }
  try {
    printf("%d\n", k(0).v);
    k(1);
  } catch (double d) {
    printf("%g\n", d);
  }
  try {
    v(0);
  } catch (long l) {
    printf("%ld\n", l);
  }
  try {
    v(1);
  } catch (long l) {
    printf("%ld\n", l);
  }
  puts(z(1));
}
