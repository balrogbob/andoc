// Constant expressions.
// native: skip bit-fields are not laid out as Microsoft does
#include <stdio.h>
constexpr int sq(int x) { return x * x; }
constexpr int fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }
constexpr int loop(int n) { int s = 0; for (int i = 0; i <= n; i++) { if (i % 2) continue; s += i; } return s; }
struct Pt { int x, y; constexpr Pt(int a, int b) : x(a), y(b) {} constexpr int sum() const { return x + y; } constexpr Pt operator+(Pt o) const { return Pt(x + o.x, y + o.y); } };
constexpr Pt p(3, 4), q = p + Pt(1, 1);
constexpr int tab[] = {1, 4, 9, sq(4)};
constexpr const char *str = "hello";
constexpr int len(const char *s) { int n = 0; while (s[n]) ++n; return n; }
static_assert(sq(5) == 25, "sq");
static_assert(fact(5) == 120);
static_assert(q.sum() == 9);
static_assert(tab[3] == 16);
static_assert(len(str) == 5);
static_assert(loop(10) == 30);
static_assert(sizeof(int[sq(3)]) == 36);
enum { N = sq(3), M = fact(4) };
int arr[N + M];
const int c1 = 10, c2 = c1 * 2;
struct B { int f : sq(2); static constexpr int z = 5; char buf[z * 2]; };
constexpr long long big = 1LL << 40;
constexpr unsigned u = -1;
constexpr double dd = 1.5 * 2;
constexpr bool isp(int n) { if (n < 2) return false; for (int i = 2; i * i <= n; ++i) if (n % i == 0) return false; return true; }
constexpr int sw(int k) { switch (k) { case 1: return 10; case 2: k = 5; [[fallthrough]]; case 3: return k; default: break; } return -1; }
struct Arr { int d[5]; constexpr Arr() : d{} { for (int i = 0; i < 5; i++) d[i] = i * i; } constexpr int operator[](int i) const { return d[i]; } };
constexpr Arr ar;
static_assert(ar[3] == 9);
constexpr int gcd(int a, int b) { while (b) { int t = a % b; a = b; b = t; } return a; }
constexpr const int *pi = &tab[2];
struct Lit { int a; double b; }; constexpr Lit lit = {1, 2.5};
int main() {
  switch (4) { case sq(2): puts("four"); break; case N: break; }
  printf("%d %zu %zu %ld %u %g\n", (int)(sizeof arr / sizeof(int)), sizeof(B), sizeof(B().buf), big, u, dd);
  printf("%d %d %d %d %d\n", isp(97), isp(91), sw(1), sw(2), sw(3));
  constexpr int local = gcd(48, 36); int a[local]; printf("%zu\n", sizeof a);
  const int k = 3; int b[k] = {1, 2, 3}; printf("%d\n", b[k - 1]);
  if constexpr (sizeof(int) == 4) puts("4"); else puts("not 4");
  printf("%d %d %g %s\n", *pi, ar[4], lit.b, str);
  int run = 6; printf("%d %d\n", fact(run), loop(run));
  static_assert(q.x == 4 && noexcept(1 + 1) && !noexcept(printf("")), "x");
}
