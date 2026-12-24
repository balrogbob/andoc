// Lambda-expressions: captures, copies of closures, conversions, exceptions.
extern "C" int printf(const char *, ...);
int live, total;
struct T {
  int v;
  T(int v) : v(v) { live++; total++; printf("T(%d)\n", v); }
  T(const T &o) : v(o.v) { live++; total++; printf("copy %d\n", v); }
  T(T &&o) : v(o.v) { o.v = -1; live++; total++; printf("move %d\n", v); }
  ~T() { live--; printf("~T(%d)\n", v); }
};
struct Thrower { int k; Thrower(int k) : k(k) {} Thrower(const Thrower &o) : k(o.k) { if (k > 5) throw k; } ~Thrower() { printf("~Th\n"); } };
int apply(int (*f)(int), int x) { return f(x); }
struct S {
  int a = 3, arr[3] = {1, 2, 3};
  int get() const { return a; }
  int get(int k) { return a += k; }
  static int st() { return 77; }
  int run() {
    auto f = [this](int k) { a += k; return get(k); };
    auto g = [=]() { return a + get() + this->arr[1] + st(); };
    auto h = [&] { a = 10; return [&] { a++; return get(1); }(); };
    auto c = [*this]() mutable { a = 100; return a + get(); };
    auto st1 = [] { return st(); };
    int r = f(1); printf("%d\n", r); r += g(); printf("%d\n", r); r += c(); printf("%d\n", r); r += h(); printf("%d %d\n", r, a);
    return r + st1();
  }
};
int counter() { static int n; return ++n; }
void excs() {
  T t(1); Thrower th(7);
  try { auto l = [t, th] { return t.v; }; printf("no %d\n", l()); } catch (int e) { printf("caught %d live %d\n", e, live); }
  auto f = [&](int k) { T u(k); if (k > 2) throw u.v; return k; };
  try { printf("%d\n", f(1)); printf("%d\n", f(3)); } catch (int e) { printf("caught %d live %d\n", e, live); }
}
int main() {
  int x = 5; const int k = 9; constexpr int ck = 12; static int s = 4; const int &rk = k; int arr[3] = {1, 2, 3};
  auto a = [x](int y) { return x + y; };
  auto b = [&x](int y) { return x += y; };
  auto c = [=] { return x + k + ck + s + arr[2]; };
  auto d = [&] { x++; s++; arr[0] = 8; return x; };
  auto e = [] { return k + ck; };
  printf("%d\n", a(1)); printf("%d\n", b(2)); printf("%d\n", c()); printf("%d\n", d()); printf("%d\n", e());
  printf("%d %d %d %d %d\n", (int)sizeof a, (int)sizeof b, (int)sizeof c, (int)sizeof d, (int)sizeof e);
  auto m = [x, n = x * 2, &r = x]() mutable { x++; n++; r++; return x + n; };
  printf("%d\n", m()); printf("%d\n", m()); printf("%d\n", x);
  printf("%d %d\n", apply([](int z) { return z * z; }, 7), apply(+[](int z) { return -z; }, 7));
  int (*fp)(int) = [](int v) -> int { return v + 1; };
  printf("%d\n", fp(3));
  { T t(10); auto l = [t] { return t.v; }; auto l2 = l; auto l3 = static_cast<decltype(l) &&>(l); printf("%d %d %d\n", l(), l2(), l3()); 
    auto mv = [q = static_cast<T &&>(t)] { return q.v; }; printf("%d %d\n", mv(), t.v); }
  printf("live %d\n", live);
  { T ts[2] = {1, 2}; auto l = [ts] { return ts[0].v + ts[1].v; }; printf("%d\n", l()); auto z = l; printf("%d\n", z()); }
  S o; printf("run %d\n", o.run());
  excs();
  printf("live %d\n", live);
  auto nest = [&](int i) { return [=, &x](int j) { x += j; return i * j + k; }; };
  printf("%d\n", nest(3)(4)); printf("%d\n", x);
  auto cls = [](int i) { T t(i); return t; };
  printf("%d\n", cls(5).v);
  auto rf = [&]() -> int & { return x; }; rf() = 99; printf("%d\n", x);
  auto dr = [&]() -> decltype(auto) { return (x); }; dr()++; printf("%d\n", x);
  T (*tp)(T, T &) = [](T a, T &b) { b.v++; return T(a.v + b.v); };
  { T q(2); printf("%d\n", tp(T(1), q).v); printf("%d\n", q.v); }
  constexpr auto sq = [](int n) { return n * n; }; static_assert(sq(5) == 25); int big[sq(3)]; printf("%d\n", (int)sizeof big);
  constexpr int cc = [](int a, int b) { int r = 0; for (int i = a; i < b; i++) r += i; return r; }(1, 10); printf("%d\n", cc);
  auto va = [](const char *f, ...) { __builtin_va_list ap; __builtin_va_start(ap, f); int r = __builtin_va_arg(ap, int); __builtin_va_end(ap); return r; };
  printf("%d\n", va("x", 42));
  auto ne = []() noexcept { return 1; }; static_assert(noexcept(ne())); static_assert(!noexcept(e()));
  void (*nep)() noexcept = []() noexcept {}; nep();
  for (int i = 0; i < 3; i++) { auto w = [i, t = T(i)] { return t.v + i; }; printf("w %d\n", w()); }
}
