#include <stdio.h>
struct T {
  int v;
  T() : v(0) {}
  T(int a) : v(a) {}
  T(int a, int b) : v(a * b) {}
  T &operator()(int k) {
    v += k;
    return *this;
  }
  int operator*(int k) { return v * k; }
};
int g = 3;
int f1(T()) { return 1; }
struct Tm {
  Tm(T) {}
  int r = 6;
};
int main() {
  T a(2);
  T(b);
  T(c)(3);
  T(4);
  T d((T()));
  T(e) = T(5);
  T *p = &a;
  T(*q) = p;
  a(1), b(2);
  printf("%d %d %d %d %d\n", a.v, b.v, c.v, e.v, q->v);
  T(6)(1).v;
  int i = int(3.5) + (int)2.5 + int(g);
  printf("%d\n", i);
  T decl(int);
  (void)sizeof(T(1));
  g *i;
  T x(g), y(g * 2), z(T(1));
  printf("%d %d %d\n", x.v, y.v, z.v);
  Tm m((T(x)));
  printf("%d\n", m.r);
  int (*fp)(T (*)()) = f1;
  printf("%d\n", fp(0));
  unsigned(w) = 3;
  printf("%u\n", w);
  int(*pa)[2], (*pf)(int), arr[2] = {4, 5};
  pa = &arr;
  printf("%d\n", (*pa)[1]);
  (g) + 1;
  (T)(g);
  T *(*pp) = &p;
  printf("%d\n", (*pp)->v);
  if ((g) < 5 && g > (2))
    puts("cmp");
  int s = (g)-1;
  int n = -(g);
  printf("%d %d %d\n", s, n, (int)-1 + (g));
}
