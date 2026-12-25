// Lambdas in initializers, default arguments, constructors and in each other.
extern "C" int printf(const char *, ...);
extern "C" void *memset(void *, int, unsigned long);
int live;
struct T {
  int v;
  T(int v = 0) : v(v) { live++; }
  T(const T &o) : v(o.v) { live++; printf("copy %d\n", v); }
  T(T &&o) : v(o.v) { o.v = -1; live++; printf("move %d\n", v); }
  T &operator=(const T &o) { v = o.v; return *this; }
  ~T() { live--; printf("~T(%d)\n", v); }
  int plus(int k) const { return v + k; }
  int plus(int k) { return v - k; }
};
// default arguments, namespace scope, static initializers
int def(int a, int b = [](int k) { return k * 2; }(4), int (*f)(int) = [](int q) { return q + 100; }) { return a + b + f(a); }
static int once = [] { printf("once\n"); return 6; }();
namespace N { inline int two = [](int z) { static int calls; return z + ++calls; }(1); T glob = [] { T t(31); return t; }(); auto keep = [t = T(8)](int k) { return t.v + k; }; }
struct Base { int b; Base(int b) : b(b) {} virtual int f() { return b; } virtual ~Base() {} };
struct D : virtual Base {
  int x = 4;
  int y = [this] { return x * 2; }();
  int z = [&] { return x + y; }();
  int w;
  D(int k) : Base([&] { return k + 1; }()), w([k, this] { return k + x; }()) {
    auto l = [this, k]() mutable { k++; w += k; return f() + Base::f(); };
    printf("D %d %d\n", l(), l());
  }
  int f() override { return 1000 + x; }
  int viaprot(T t) { return [t, this] { return t.v + x; }(); }
};
int byptr(T t, T &r, T &&rr) {
  auto a = [=] { return t.v + r.v + rr.v; };
  auto b = [&] { t.v++; r.v++; rr.v++; return t.plus(1) + r.plus(1); };
  int q = a();
  q += b();
  printf("byptr %d %d %d %d\n", q, t.v, r.v, rr.v);
  return a();
}
T ret_named(bool c) {
  auto l = [] { T other(50); return other; };
  T res(c ? 1 : 2); T &rq = res;
  T o = l();
  return T(res.v + o.v);
}
struct Node { Node *next; int v; };
int walk(Node *n) {
  int sum = 0;
  auto add = [&sum](const Node &x) { sum += x.v; };
  for (; n; n = n->next) add(*n);
  return sum;
}
int nested(int a) {
  int b = 2;
  auto l1 = [a, &b](int c) {
    int d = 7;
    auto l2 = [=, &b](int e) mutable {
      a += 1; b += d;
      return [&, k = a * 2] { return a + b + c + d + e + k; }();
    };
    return l2(1) + l2(2);
  };
  int r = l1(3);
  return r + b;
}
struct Arr { int a[4]; T t[2]; };
void more() {
  Arr ar = {{1, 2, 3, 4}, {5, 6}};
  auto l = [ar] { return ar.a[2] + ar.t[1].v; };
  auto m = [&ar = ar.a] { return ar[3]; };
  auto n = [&f = def] { return f(1, 2, [](int) { return 5; }); };
  printf("%d\n", l()); printf("%d\n", m()); printf("%d\n", n());
  int i = 0;
  auto sw = [&](int k) { switch (k) { case 1: return 10; case 2: i = 5; break; default: return -1; } return i; };
  printf("%d ", sw(1)); printf("%d ", sw(2)); printf("%d\n", sw(3));
  auto lo = [](int n) { int r = 1; while (n > 1) { if (n == 3) { n--; continue; } r *= n--; if (r > 1000) break; } return r; };
  printf("%d\n", lo(6));
  auto v = [] {}; v(); (void)v;
  auto dbl = [](bool b) -> double { if (b) return 1; return 2.5f; };
  printf("%g %g\n", dbl(true), dbl(false));
  bool c = i > 2;
  int (*pick)(int) = c ? +[](int a) { return a; } : +[](int a) { return -a; };
  printf("%d\n", pick(4));
  if (auto q = [=] { return i; }; q() == 5) printf("five\n");
  const auto cl = [i] { return i; };
  printf("%d\n", cl());
  auto cp = cl; auto *pcl = &cp; printf("%d %d\n", (*pcl)(), cp.operator()());
  auto h = [k = [&i] { return i++; }] { return k() + k(); };
  printf("%d", h()); printf(" %d\n", i);
  auto br = [s = "abc", ch = 'x', d{3.5}, e(4)] { return s[1] + ch + d + e; };
  printf("%g %d\n", br(), (int)sizeof br);
}
int tryit(int k) try { return [=] { T t(k); if (k == 2) throw T(k + 1); return t.v; }(); } catch (T &t) { return t.v * 100; }
int main() {
  printf("%d %d\n", def(1), once);
  printf("%d %d %d\n", N::two, N::glob.v, N::keep(1));
  D d(5); printf("%d %d %d %d\n", d.x, d.y, d.z, d.w);
  printf("%d\n", d.viaprot(T(3)));
  T t(1), u(2);
  printf("%d\n", byptr(t, u, T(3)));
  printf("%d\n", ret_named(true).v);
  Node n2 = {0, 5}, n1 = {&n2, 6}; printf("%d\n", walk(&n1));
  printf("%d\n", nested(1));
  more();
  printf("%d ", tryit(1)); printf("%d\n", tryit(2));
  printf("live %d\n", live);
}
