// flags: -fabi-compat-version=0
// The names of closures. What they call is not constant, so that g++ calls them.
int g(int);
struct P { int q; };
struct S { int a = 1; int x = [this] { return g(a); }(); int y = [](int k) { return g(k); }(3) + g([] { return g(2); }());
  int m(int p = [] { return g(5); }(), int q = g([](int z) { return g(z); }(6)) + [] { return g(1); }()) { return p + q + [=] { return g(a + p); }(); }
  S() {} };
int f(int p) { return p; }
auto g1 = [] { return g(1); };
auto g2 = [](int a, int b) { return g(a + b); };
inline auto g3 = [](int a) { return g(a); };
static auto g4 = [](int a) { return g(a); };
namespace N { auto n1 = [](char) { return g(1); }; inline auto n2 = [](char) { static int s; return g(++s); };
  void k2(decltype(n1) *, decltype(n1) *, P *, P *) {}
  struct Q { int z = [](Q *, P *, Q *, P *) { return g(2); }(this, 0, 0, 0); }; }
void k(decltype(g1) *, decltype(g1) *, P *, P *) {}
inline auto ret() { struct L { int l; }; return [](L *, L) { return g(5); }; }
void k3(decltype(ret()), decltype(ret())) {}
int h() { auto a = [] { return g(1); }; auto b = [](int) { return g(1); }; auto c = [] { static int cnt; return g(++cnt); };
  auto d = [](S *, S) { return [](S *) { return g(9); }(nullptr); };
  int (*fp)() = a; int (*fq)(int) = b; { auto a = [] { return g(11); }; a(); } S s; return a() + b(1) + c() + d(&s, s) + fp() + fq(1); }
inline int ih(int v) { auto a = [&] { static int q; return g(++q + v); }; int r = a(); return r + [](int) { return g(4); }(2); }
struct V { int v; V(int); };
struct M : virtual V { int a, b;
  M(int k) : b([k] { static int s1; return g(k + ++s1); }()), a([] { static int s2; return g(++s2); }()), V([&](int q) { return g(k * q); }(2)) {
    auto l = [this] { return g(a + b); }; a = l(); } };
struct D : M { D(); }; D::D() : V([] { return g(1); }()), M([] { return g(2); }()) { a = [] { return g(3); }(); }
namespace { auto an = [] { return g(1); }; }
int main() { S s; an(); M m(1); N::Q q; g1(); g2(1, 2); g3(1); g4(1); N::n1('a'); N::n2('b'); f(1); s.m(); int (*fg)(int) = g3; return h() + ih(1); }
