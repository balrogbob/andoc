// flags: -std=c++20
// Structured bindings to arrays and classes.
extern "C" int printf(const char *, ...);
struct T { int v; T(int v = 0) : v(v) { printf("T%d ", v); } T(const T &o) : v(o.v) { printf("c%d ", v); } T(T &&o) : v(o.v) { o.v = -1; printf("m%d ", v); } ~T() { printf("~%d ", v); } };
struct P { int a; double b; };
struct R { int &r; const int c; mutable int m; long l; };
struct B { int x, y; }; struct D : B { int f() const { return x; } }; struct D2 : D { static int st; };
struct Bits { unsigned a : 3; int : 4; int b : 5; unsigned long long c : 40; };
struct TT { T t; int k; T u[2]; };
struct S { int a = 1, b = 2; int sum() { auto &[p, q] = *this; p++; return p + q; } };
class C { int p = 3, q = 4; friend int fr(); }; int fr() { auto [x, y] = C(); return x * y; }
P mk(int k) { printf("mk%d ", k); return {k, k + 0.5}; }
int garr[3] = {7, 8, 9};
auto [ga, gb, gc] = garr;
static auto &[ra, rb, rc] = garr;
const auto [gx, gy] = mk(4);
namespace N { auto [nt, nk, nu] = TT{T(1), 2, {3, 4}}; auto &&[ex, ey] = mk(6); }
int stat() { static auto [a, b] = mk(9); return a++; }
T first() { auto [t, k, u] = TT{T(5), 6, {7, 8}}; return t; }
int main() {
  auto [a, b] = mk(1); a++; b *= 2; printf("%d %g\n", a, b);
  const auto &[c, d] = mk(2); printf("%d %g\n", c, d);
  auto &&[e, f] = mk(3); e = 30; printf("%d %g\n", e, f);
  { int arr[3] = {1, 2, 3}; auto [x, y, z] = arr; x = 10; printf("%d %d %d %d\n", arr[0], x, y, z); auto &[p, q, r] = arr; p = 10; q += p; printf("%d %d %d\n", arr[0], arr[1], r);
    const auto [cx, cy, cz](arr); static_assert(__is_same(decltype(cx), const int)); printf("%d\n", cx + cy + cz); auto [bx, by, bz]{arr}; printf("%d\n", bx + by + bz); }
  { T ts[2] = {1, 2}; printf("\n"); auto [x, y] = ts; printf("\n"); x.v = 5; printf("%d %d %d\n", ts[0].v, x.v, y.v); auto [mx, my] = static_cast<T (&&)[2]>(ts); printf("\n"); }
  printf("\n");
  int i = 1; R r{i, 2, 3, 4}; { const auto [rr, rc, rm, rl] = r; rr = 5; rm = 6; printf("%d %d %d %ld %d\n", i, rc, rm, rl, r.m);
    static_assert(__is_same(decltype(rr), int &)); static_assert(__is_same(decltype(rc), const int)); static_assert(__is_same(decltype(rl), const long)); static_assert(__is_same(decltype((rm)), int &)); static_assert(__is_same(decltype(rm), int)); }
  D2 dd; dd.x = 1; dd.y = 2; auto &[dx, dy] = dd; dx = 11; printf("%d %d\n", dd.f(), dy);
  Bits bi{1, -2, 1ull << 35}; auto &[ba, bb, bc] = bi; ba = 9; bb--; printf("%d %d %llu\n", (int)ba, (int)bb, (unsigned long long)bc); printf("%d\n", (int)(bi.a + bi.b));
  { auto [t, k, u] = TT{T(1), 2, {3, 4}}; printf("\n%d %d %d\n", t.v, k, u[1].v); auto l = [t, &u] { return t.v + u[0].v; }; printf("%d\n", l()); }
  printf("\n");
  S s; printf("%d ", s.sum()); printf("%d\n", s.a); printf("%d\n", fr());
  P ps[3] = {{1, 2}, {3, 4}, {5, 6}}; for (auto &[x, y] : ps) { x *= 2; if (x == 6) continue; y += x; } for (const auto &[x, y] : ps) printf("%d %g ", x, y); for (auto [x, y] : ps) printf("%d %g ", x, y); printf("\n");
  int m[2][2] = {{1, 2}, {3, 4}}; for (auto &[x, y] : m) { x += y; } auto &[r0, r1] = m; printf("%d %d\n", r0[0], r1[0]);
  for (auto [x, y] = mk(0); x < 3; x++) printf("%g ", x + y); printf("\n");
  if (auto [x, y] = mk(5); x > y) printf("no\n"); else printf("%d\n", x);
  switch (auto [x, y] = mk(2); x) { case 2: printf("two %g\n", y); }
  auto big = [&] { return a + e + [=] { return b + f; }(); }; printf("%g\n", big()); auto cp = [a, z = b] { return a + z; }; printf("%g\n", cp());
  printf("%d %d %d %d %d\n", ga, gb, gc, ra, gx); rb = 80; printf("%d %d\n", garr[1], gb); printf("%d %d %d %g\n", N::nt.v, N::nk, N::nu[1].v, N::ey);
  printf("%d ", stat()); printf("%d\n", stat()); T f1 = first(); printf("%d\n", f1.v);
  auto [pa, pb] = P{1, 2}; int *ip = &pa; *ip = 4; printf("%d\n", pa); try { auto [q1, q2] = mk(8); throw q1; } catch (int x) { printf("%d\n", x); }
}
