#include <stdio.h>
struct T {
  int i;
  T(int i) : i(i) { printf("+%d ", i); }
  T(const T &o) : i(o.i + 100) { printf("c%d ", i); }
  ~T() { printf("-%d ", i); }
  T &self() { return *this; }
  operator int() { return i; }
};
struct S {
  T b, a;
  int k;
  S(int x) : a(x + 1), b(x), k(a.i) {}
};
T f(const T &t) { return T(t.i * 2); }
const T &g(const T &t) { return t; }
int cnt(T t) { return t.i; }
struct R {
  const T &r;
  R() : r(z) {}
  T z{77};
};
T gl(500);
int main() {
  S s(1);
  puts("");
  int v = f(T(3)).self().i + f(4).i;
  printf("%d\n", v);
  const T &r = f(5);
  puts("|");
  int q = g(T(6)).i;
  puts("|");
  bool b = T(7).i && T(8).i || T(9).i;
  puts("|");
  int c = cnt(T(10)) + cnt(s.a);
  puts("|");
  b ? cnt(11) : cnt(12);
  puts("|");
  for (int i = T(13).i; i < 15; i += T(1).i)
    printf("i%d ", i);
  puts("|");
  switch (T(2).i) {
  case 2:
    puts("two");
  }
  if (T(20).i > 5)
    puts("gt");
  T arr[] = {T(30), 31, r};
  puts("|");
  while (T(q--).i > 5)
    puts("loop");
  T *p = new T(T(40));
  delete p;
  R rr;
  puts("end");
  return T(3).i;
}
