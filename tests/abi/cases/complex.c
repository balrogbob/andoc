// Complex arguments, results, structure members and variable arguments.
// flags: -ffp-contract=off
#include "../common.h"
#include <stdarg.h>

typedef float _Complex fc;
typedef double _Complex dc;
#ifdef _WIN32   // long double is double there, but not in mingw gcc
typedef double _Complex lc;
#define LA "%.17g"
#else
typedef long double _Complex lc;
#define LA "%.21Lg"
#endif
#define RE(z) (__real__ (z))
#define IM(z) (__imag__ (z))

struct one { fc z; };
struct two { fc a, b; };
struct mix { int n; fc z; };
struct dbl { dc z; };
struct tail { double d; fc z; };
struct lng { lc z; };
struct big { char c; dc z[2]; };
struct ints { int _Complex z; };

fc ret_f(fc z);
dc ret_d(dc z);
lc ret_l(lc z);
fc swap_f(fc a, fc b);
dc swap_d(dc a, float f, dc b, int i);
lc swap_l(lc a, lc b, double d);
// The vector registers run out at different points.
dc many_d(dc a, dc b, dc c, dc d, dc e, double f, dc g);
dc odd_d(double x, dc a, dc b, dc c, dc d, dc e, double y, double z);
fc many_f(fc a, fc b, fc c, fc d, fc e, fc f, fc g, fc h, fc i, float j, fc k);
fc mixed(int a, fc b, long c, dc d, char e, lc f, int g, fc h, int i, int j, int k, fc l);
lc many_l(lc a, lc b, lc c, lc d, lc e, int i, lc f);
struct one s_one(struct one a, int k);
struct two s_two(struct two a, fc b);
struct mix s_mix(struct mix a, struct mix b);
struct dbl s_dbl(double x, struct dbl a, struct dbl b, struct dbl c, struct dbl d);
struct tail s_tail(struct tail a, fc b);
struct lng s_lng(struct lng a, lc b);
struct big s_big(struct big a, dc b);
int _Complex ret_i(int _Complex a, short _Complex b);
struct ints s_ints(struct ints a);
void va(int n, ...);
dc call_back(dc (*fn)(dc, fc), dc z);

#ifdef ABI_CALLEE
static void pf(const char *t, fc z) { printf("%s %.17g %.17g\n", t, RE(z), IM(z)); }
static void pd(const char *t, dc z) { printf("%s %.17g %.17g\n", t, RE(z), IM(z)); }
static void pl(const char *t, lc z) { printf("%s " LA " " LA "\n", t, RE(z), IM(z)); }

fc ret_f(fc z) { pf("ret_f", z); return z + 1; }
dc ret_d(dc z) { pd("ret_d", z); return z + 1; }
lc ret_l(lc z) { pl("ret_l", z); return z + 1; }
fc swap_f(fc a, fc b) { fc r; __real__ r = IM(b); __imag__ r = RE(a); pf("swap_f", a); pf("", b); return r; }
dc swap_d(dc a, float f, dc b, int i) { pd("swap_d", a); pd("", b); return b - a * f + i; }
lc swap_l(lc a, lc b, double d) { pl("swap_l", a); pl("", b); return b - a * d; }
dc many_d(dc a, dc b, dc c, dc d, dc e, double f, dc g) {
  pd("many_d", a); pd("", b); pd("", c); pd("", d); pd("", e); pd("", g);
  return a + b + c + d + e + f + g;
}
dc odd_d(double x, dc a, dc b, dc c, dc d, dc e, double y, double z) {
  pd("odd_d", a); pd("", b); pd("", c); pd("", d); pd("", e);
  printf("%.17g %.17g %.17g\n", x, y, z);
  return a - b + c - d + e * x + y * 2 + z;
}
fc many_f(fc a, fc b, fc c, fc d, fc e, fc f, fc g, fc h, fc i, float j, fc k) {
  pf("many_f", a); pf("", b); pf("", c); pf("", d); pf("", e); pf("", f); pf("", g); pf("", h);
  pf("", i); pf("", k);
  return a + b + c + d + e + f + g + h + i + j + k;
}
fc mixed(int a, fc b, long c, dc d, char e, lc f, int g, fc h, int i, int j, int k, fc l) {
  pf("mixed", b); pd("", d); pl("", f); pf("", h); pf("", l);
  printf("%d %ld %d %d %d %d %d\n", a, c, e, g, i, j, k);
  return b + (fc)d + (fc)f + h + l + a + k;
}
lc many_l(lc a, lc b, lc c, lc d, lc e, int i, lc f) {
  pl("many_l", a); pl("", b); pl("", c); pl("", d); pl("", e); pl("", f);
  return a + b + c + d + e + f + i;
}
struct one s_one(struct one a, int k) { pf("s_one", a.z); a.z *= k; return a; }
struct two s_two(struct two a, fc b) { pf("s_two", a.a); pf("", a.b); a.a += b; return a; }
struct mix s_mix(struct mix a, struct mix b) { pf("s_mix", a.z); pf("", b.z); a.z -= b.z; a.n += b.n; return a; }
struct dbl s_dbl(double x, struct dbl a, struct dbl b, struct dbl c, struct dbl d) {
  pd("s_dbl", a.z); pd("", b.z); pd("", c.z); pd("", d.z); a.z = a.z + b.z + c.z + d.z + x; return a;
}
struct tail s_tail(struct tail a, fc b) { pf("s_tail", a.z); pf("", b); a.d += RE(b); a.z = ~a.z; return a; }
struct lng s_lng(struct lng a, lc b) { pl("s_lng", a.z); pl("", b); a.z += b; return a; }
struct big s_big(struct big a, dc b) { pd("s_big", a.z[1]); pd("", b); a.z[0] = b; a.c++; return a; }
int _Complex ret_i(int _Complex a, short _Complex b) {
  printf("ret_i %d %d %d %d\n", RE(a), IM(a), RE(b), IM(b));
  return a + b;
}
struct ints s_ints(struct ints a) { a.z = ~a.z; return a; }
void va(int n, ...) {
  va_list ap, aq;
  va_start(ap, n);
  va_copy(aq, ap);
  for (int i = 0; i < n; i++) {
    pd("va", va_arg(ap, dc));
    pf("", va_arg(ap, fc));
    printf("%d\n", va_arg(ap, int));
    pl("", va_arg(ap, lc));
    printf("%.17g\n", va_arg(ap, double));
    pd("", va_arg(ap, struct dbl).z);
  }
  va_end(ap);
  pd("copy", va_arg(aq, dc));
  va_end(aq);
}
dc call_back(dc (*fn)(dc, fc), dc z) { dc r = fn(z, 3.5f - 2.0if); pd("call_back", r); return r; }
#else
static void pf(const char *t, fc z) { printf("%s %.17g %.17g\n", t, RE(z), IM(z)); }
static void pd(const char *t, dc z) { printf("%s %.17g %.17g\n", t, RE(z), IM(z)); }
static void pl(const char *t, lc z) { printf("%s " LA " " LA "\n", t, RE(z), IM(z)); }
static dc back(dc a, fc b) { pd("back", a); pf("", b); return a + b; }

int main(void) {
  fc f = 1.5f - 2.25if;
  dc d = 0.1 + 0.7i;
  lc l = 1.0L / 3 - 0.3Li;
  pf("=", ret_f(f));
  pd("=", ret_d(d));
  pl("=", ret_l(l));
  pf("=", swap_f(f, 2 * f));
  pd("=", swap_d(d, 3, d + 1, 7));
  pl("=", swap_l(l, l + 1, 4));
  pd("=", many_d(d, d + 1, d + 2, d + 3, d + 4, 0.5, d + 5));
  pd("=", odd_d(2, d, d + 1, d + 2, d + 3, d + 4, 0.25, 0.75));
  pf("=", many_f(f, f + 1, f + 2, f + 3, f + 4, f + 5, f + 6, f + 7, f + 8, 0.5f, f + 9));
  pf("=", mixed(1, f, 2, d, 3, l, 4, f + 1, 5, 6, 7, f + 2));
  pl("=", many_l(l, l + 1, l + 2, l + 3, l + 4, 5, l + 6));
  pf("=", s_one((struct one){f}, 3).z);
  struct two t = s_two((struct two){f, f + 1}, f + 2);
  pf("=", t.a); pf("", t.b);
  struct mix m = s_mix((struct mix){1, f}, (struct mix){2, f - 1});
  pf("=", m.z); printf("%d\n", m.n);
  struct dbl a = {d};
  pd("=", s_dbl(1.5, a, a, a, a).z);
  struct tail u = s_tail((struct tail){0.5, f}, f + 1);
  pf("=", u.z); printf("%.17g\n", u.d);
  pl("=", s_lng((struct lng){l}, l + 1).z);
  struct big g = s_big((struct big){'a', {d, d + 1}}, d + 2);
  pd("=", g.z[0]); pd("", g.z[1]); printf("%c\n", g.c);
  int _Complex i = ret_i(3 - 4i, 5 + 6i);
  printf("%d %d\n", RE(i), IM(i));
  i = s_ints((struct ints){i}).z;
  printf("%d %d\n", RE(i), IM(i));
  va(3, d, f, 1, l, 0.5, a, d + 1, f + 1, 2, l + 1, 1.5, a, d + 2, f + 2, 3, l + 2, 2.5, a);
  pd("=", call_back(back, d));
  return 0;
}
#endif
