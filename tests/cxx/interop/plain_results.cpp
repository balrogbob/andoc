// flags: -std=c++17
// Plain classes as results: by the C calling convention, whether or not the
// function makes its variable where the result goes.
#include <stdio.h>
#include <stdarg.h>
struct L3 { long a, b, c; };
struct A16 { char s[16]; };
struct A17 { char s[17]; };
struct D3 { double x, y, z; };                 // arm64: in registers
struct D5 { double v[5]; };
struct FD { float f; double d; long l; };
struct F4 { float v[4]; };
struct M { long a[16]; long sum() const { long s = 0; for (long x : a) s += x; return s; } };
struct Aligned { alignas(32) long a[4]; };
struct Der : L3 { int d; };
struct Two { virtual ~Two() {} virtual L3 l3(int) = 0; int t = 2; };
struct One { virtual ~One() {} virtual M m(int, long) = 0; int o = 1; };
struct Both : One, Two { int k; Both(int k); L3 l3(int) override; M m(int, long) override; };
template <class T> struct Box { T t; int n; };

extern "C" L3 cl3(long); extern "C" M cm(M, int);
A16 a16(int); A17 a17(int); D3 d3(double); D5 d5(double); FD fd(int); F4 f4(float); Aligned al(long); Der der(int);
M var(int n, ...); Box<L3> box(int); L3 rec(int, L3); M cond(int); M early(int); L3 alias(L3 *);
typedef M (*FP)(int); FP pick(int); typedef L3 (Two::*PM)(int); PM pm(); L3 call(Two &, PM, int); M use(FP, int);
Both *make(int);
static void p(const char *n, const void *v, int size) { unsigned h = 7; for (int i = 0; i < size; i++) h = h * 31 + ((const unsigned char *)v)[i]; printf("%s %u\n", n, h); }
#define P(n, e) do { auto v = e; p(n, &v, sizeof v); } while (0)

#if PART == 1
L3 cl3(long x) { L3 r; r.a = x; r.b = x * 2; r.c = x * 3; return r; }
M cm(M m, int k) { for (long &x : m.a) x *= k; return m; }
A16 a16(int x) { A16 r; for (char &c : r.s) c = x++; return r; }
A17 a17(int x) { A17 r; for (char &c : r.s) c = x++; return r; }
D3 d3(double x) { D3 r = {x, x + 1, x + 2}; r.y *= 2; return r; }
D5 d5(double x) { D5 r; for (double &d : r.v) d = x *= 1.5; return r; }
FD fd(int x) { FD r = {}; r.f = x; r.d = x * 2; r.l = x * 3; return r; }
F4 f4(float x) { F4 r; for (float &f : r.v) f = x += 1; return r; }
Aligned al(long x) { Aligned r; for (long &a : r.a) a = x++; return r; }
Der der(int x) { Der r = {}; (L3 &)r = cl3(x); r.d = x; return r; }
M var(int n, ...) { va_list ap; va_start(ap, n); M m = {}; for (int i = 0; i < n; i++) m.a[i] = va_arg(ap, int); va_end(ap); return m; }
Box<L3> box(int n) { Box<L3> b{}; b.t = cl3(n); b.n = n; return b; }
Both::Both(int k) : k(k) {}
L3 Both::l3(int x) { L3 r = {k, x, t}; r.a += o; return r; }
M Both::m(int x, long y) { M r = {}; r.a[3] = x * y + k; r.a[15] = t; return r; }
Both *make(int k) { return new Both(k); }
#else
L3 rec(int n, L3 x) { if (!n) return x; L3 y = rec(n - 1, {x.b, x.c, x.a + 1}); return {y.c, y.a, y.b}; }
M cond(int x) { if (x > 3) { M a = {}; a.a[0] = x; return a; } M b = {}; b.a[1] = x; return b; }
M early(int x) { M r = {}; for (int i = 0; i < 16; i++) { r.a[i] = i; if (i == x) return r; } r.a[0] = 100; return r; }
L3 alias(L3 *q) { L3 r = {1, 2, 3}; r.a = q->c; r.c = q->a; return r; }
FP pick(int x) { return x ? cond : early; }
PM pm() { return &Two::l3; }
L3 call(Two &t, PM q, int x) { L3 r = (t.*q)(x); return r; }
M use(FP f, int x) { M r = f(x); r.a[2] += r.sum(); return r; }
constexpr M squares(int n) { M r = {}; for (int i = 0; i < n; i++) r.a[i] = i * i; return r; }
constexpr M sq = squares(9);
static_assert(sq.a[8] == 64 && sq.a[9] == 0 && squares(3).a[2] == 4);
static M table[2] = {squares(4), squares(5)};
int main() {
  P("cl3", cl3(5)); M m = cm(sq, 3); P("cm", m); m = cm(m, 2); P("cm2", m); P("a16", a16(3)); P("a17", a17(4));
  D3 d = d3(1.5); printf("%g %g %g\n", d.x, d.y, d.z); P("d5", d5(1.25)); FD f = fd(4); printf("%g %g %ld\n", f.f, f.d, f.l); P("f4", f4(2));
  P("al", al(9)); Der e = der(4); printf("%ld %ld %d\n", e.a, e.c, e.d); P("var", var(5, 1, 2, 3, 4, 5));
  Box<L3> b = box(6); printf("%ld %d\n", b.t.c, b.n); P("rec", rec(7, {1, 2, 3})); P("cond", cond(3)); P("cond", cond(4)); P("early", early(5)); P("early", early(50));
  L3 l = {7, 8, 9}; l = alias(&l); printf("%ld %ld %ld\n", l.a, l.b, l.c);
  Both *w = make(40); One &o = *w; Two &t = *w; P("m", o.m(3, 4)); P("l3", t.l3(5)); P("pm", call(t, pm(), 6)); P("use", use(pick(1), 9)); P("use", use(pick(0), 9));
  auto g = [&](int k) { M r = {}; r.a[k] = l.a; return r; }; P("lambda", g(4)); printf("%ld %ld %ld\n", table[0].sum(), table[1].sum(), cl3(8).b + g(2).sum()); delete w;
  const M &ref = cm(table[1], 2); printf("%ld\n", ref.sum() + cond(cond(2).a[1] + 5).a[0]);
}
#endif
