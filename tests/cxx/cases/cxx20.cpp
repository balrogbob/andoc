// flags: -std=c++20
extern "C" int printf(const char *, ...);
enum class C { red, green = 5, blue }; enum Old { o1 = 3, o2 }; struct S { enum In { i1 = 8, i2 }; enum class K { a, b = 2 }; using enum K; };
namespace N { enum class F { f1, f2 }; }
consteval int sq(int x) { return x * x; }
consteval int sq2(int x) { return sq(x) + 1; }
constexpr int maybe(int x) { return x + sq(3); }
struct Q { int v; consteval Q(int x) : v(x * 2) {} constexpr int get() const { return v; } consteval int twice() const { return v * 2; } };
int use(Q q) { return q.v; }
int glob = 9;
consteval int *addr() { return &glob; }
constinit int ci = sq(4); constinit thread_local int tci = 4; extern constinit int later; constinit int later = 3;
int f(int x) { if (x > 0) [[likely]] return 1; else [[unlikely]] return 2; }
int g(int x) { switch (x) { [[likely]] case 1: return 5; [[unlikely]] case 2: return 6; default: [[likely]] return 7; } }
int n(C c) { using enum C; switch (c) { case red: return 1; case green: return 2; case blue: return 3; } return 0; }
char8_t u8c = u8'a'; const char8_t *u8s = u8"h\u00e9"; void ov(char8_t) { printf("c8 "); } void ov(char) { printf("c "); } void ov(unsigned char) { printf("uc "); }
void p(const char8_t *) { printf("p8 "); } void p(const char *) { printf("p "); }
int main() {
  using enum N::F; using enum Old;
  printf("%d %d %d %d\n", (int)f1, (int)f2, o2, (int)S::b);
  printf("%d %d %d %d %d\n", sq(3), sq2(4), maybe(2), use(5), Q(4).twice());
  *addr() = 11; printf("%d %d %d %d\n", glob, ci, tci, later);
  printf("%d %d %d %d %d %d\n", f(1), f(-1), g(1), g(2), g(3), n(C::blue));
  ov(u8'x'); ov(u8c); ov(*u8s); ov('a'); p(u8"q"); p("q"); printf("%d %zu %d\n", (unsigned)u8s[1], sizeof(u8"h\u00e9"), (int)sizeof(char8_t)); char8_t arr[] = u8"abc"; printf("%zu\n", sizeof arr);
  int q3[] = {1, 2, 3}; for (int k = 10; int v : q3) printf("%d ", k + v); for (struct W { int a[2]; } w{{5, 6}}; auto &e : w.a) printf("%d ", e); for (using T = long; T v : q3) printf("%zu ", sizeof v); printf("\n");
  while (glob-- > 9) [[likely]] { printf("w"); } printf("\n");
  constexpr auto l = [](int x) consteval { return x + 1; }; printf("%d\n", l(2));
}
