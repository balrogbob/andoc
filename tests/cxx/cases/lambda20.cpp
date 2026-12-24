// flags: -std=c++20
extern "C" int printf(const char *, ...);
struct P { int x, y; constexpr int sum() const { return x + y; } };
struct VB { int i; VB(int i) : i(i) {} };
int calls;
struct M : virtual VB {
  int a;
  M() : VB([] { calls++; return 3; }()), a([this] { static int st; calls++; return i + ++st; }()) {}
  M(int k) : M() { a += [=] { return k + a; }(); }
  ~M() { auto l = [this] { printf("~M %d\n", a); }; l(); }
  int operator()(int q) const { return [this, q] { return a * q; }(); }
};
int glob = 3;
int glob2 = [] { return glob * 2; }();
int arr[] = {[] { return 1; }(), [](int k) { return k; }(2)};
P pp = {.x = [] { return 4; }(), .y = 5};
constexpr P cp = [] { P p{}; p.x = 1; p.y = 2; return p; }();
static_assert(cp.x == 1 && cp.sum() == 3);
constexpr int fact(int n) { auto f = [=] { int r = 1; for (int i = 2; i <= n; i++) r *= i; return r; }; return f(); }
static_assert(fact(5) == 120);
constexpr int addr(int n) { auto f = [&n](int k) { n += k; }; f(2); f(3); return n; }
static_assert(addr(5) == 10);
using Fn = decltype([](int a) { return a + 1; });
Fn fobj;
int use(Fn f) { return f(1); }
int dflt(int x = [y = 3] { return y; }()) { return x; }
struct Q { int v = [] { return [] { return 8; }(); }(); int w = [this](int z) { return v + z; }(2); };
consteval int cev(int x) { return x * 3; }
enum E { A, B };
int main() {
  M m; printf("%d %d\n", m.a, calls); M m2(4); printf("%d %d %d\n", m2.a, calls, m2(2));
  printf("%d %d %d %d %d\n", glob2, arr[0], arr[1], pp.x, pp.sum());
  printf("%d %d %d\n", use(fobj), use(Fn{}), (int)sizeof(Fn));
  printf("%d %d\n", dflt(), dflt());
  Q q1, q2; printf("%d %d\n", q1.v + q1.w, q2.w);
  auto a = [] { return 1; }; decltype(a) b; b = a; printf("%d\n", b());
  constexpr int c = [] { return cev(4); }(); printf("%d\n", c);
  auto ce = [](int x) consteval { return x + 1; }; static_assert(ce(1) == 2); printf("%d\n", ce(5));
  int i = 1; int &r = i; int *p = &i; volatile int vi = 3;
  auto l = [r, p, vi, e = B]() mutable { r++; ++*p; vi++; return r * 100 + *p * 10 + vi + e; };
  printf("%d\n", l()); printf("%d\n", l()); printf("%d\n", i);
  auto cap = [&] { return [&] { return [&] { return ++i; }(); }(); }; printf("%d\n", cap()); printf("%d\n", i);
  P ps{1, 2}; auto lp = [ps] { return ps.sum(); }; auto lpr = [&ps] { ps.x = 50; return &ps.x; }; printf("%d\n", lp()); *lpr() += 1; printf("%d\n", ps.x);
  bool t = true; auto la = [&](bool z) { return z && t ? i : -i; }; printf("%d %d\n", la(true), la(false));
  int n = 0; do { n += [n] { return n + 1; }(); } while ([&] { return n < 20; }()); printf("%d\n", n);
  char buf[sizeof([] { return 1; }())]; printf("%d\n", (int)sizeof buf);
  auto un = [] () { return 1; };
  long double ld = 1.5L; auto ll = [ld] { return (double)(ld * 2); }; printf("%g\n", ll());
  goto skip; skip: ;
  auto g = [&] { if (i) goto out; i = 7; out: return i; }; printf("%d\n", g());
}
