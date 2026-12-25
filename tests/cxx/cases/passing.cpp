#include <stdio.h>
#include <stdint.h>
struct W {
  __int128 v;
  W(__int128 v) : v(v) {}
  W operator*(const W &o) const { return W(v * o.v); }
  explicit operator double() const { return (double)v; }
};
long double ld(long double x) { return x / 3; }
struct F {
  float a, b;
};
struct G {
  double x;
  int y;
};
struct H {
  char c[3];
};
F ff(F f, G g, H h) { return {f.a + (float)g.x, f.b + g.y + h.c[2]}; }
struct E {};
int ee(E, int x, E, E) { return x; }
struct Der : E {
  int x;
};
struct Fd : F {
  float c;
};
float fd(Fd f) { return f.a + f.b + f.c; }
struct Dd {
  E e;
  double d;
};
double dd(Dd d) { return d.d; }
int main() {
  W w = W(1LL << 40) * W(1LL << 40);
  printf("%g %d\n", double(w), (int)(w.v >> 80));
  printf("%Lf\n", ld(10));
  F r = ff({1, 2}, {3.5, 4}, {{1, 2, 3}});
  printf("%g %g %d\n", r.a, r.b, ee(E(), 5, E(), {}));
  Fd q;
  q.a = 1;
  q.b = 2;
  q.c = 3;
  Dd z{{}, 2.5};
  printf("%g %g %zu\n", fd(q), dd(z), sizeof(Der));
}
