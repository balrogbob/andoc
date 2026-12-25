// flags: -std=c++20 -isystem @root@/include/c++
// operator<=>, rewritten candidates and defaulted comparisons.
#include <__ac/compare_types.h>
extern "C" int printf(const char *, ...);
extern "C" int strcmp(const char *, const char *);
#define ALL(a, b) printf("%d%d%d%d%d%d ", (a) == (b), (a) != (b), (a) < (b), (a) <= (b), (a) > (b), (a) >= (b))
#define REL(a, b) printf("%d%d%d%d ", (a) < (b), (a) <= (b), (a) > (b), (a) >= (b))
#define BOTH(a, b) (ALL(a, b), ALL(b, a), ALL(a, a), printf("\n"))
int log(int k) { printf("[%d]", k); return k; }
struct T { int v; T(int v) : v(v) { printf("T%d ", v); } T(const T &o) : v(o.v) { printf("c%d ", v); } ~T() { printf("~%d ", v); }
  friend bool operator==(T a, T b) { return a.v == b.v; } friend int operator<=>(const T &a, const T &b) { return a.v - b.v; } };
struct P { int a; double d; auto operator<=>(const P &) const = default; };
struct A { int a, b[3]; char c; const char *s; auto operator<=>(const A &) const = default; };
struct Low { int k; bool operator<(const Low &o) const { return k / 10 < o.k / 10; } bool operator==(const Low &o) const { return k / 10 == o.k / 10; } };
struct UseLow { Low l[2]; int z; std::weak_ordering operator<=>(const UseLow &) const = default; };
struct UsePartial { Low l; std::partial_ordering operator<=>(const UsePartial &) const = default; };
struct Str { const char *s; std::strong_ordering operator<=>(const Str &o) const { return strcmp(s, o.s) <=> 0; } bool operator==(const Str &o) const { return !strcmp(s, o.s); }
  std::strong_ordering operator<=>(const char *o) const { return strcmp(s, o) <=> 0; } bool operator==(const char *o) const { return !strcmp(s, o); } };
struct Base { int x; auto operator<=>(const Base &) const = default; }; struct Mid { long m; friend auto operator<=>(const Mid &, const Mid &) = default; };
struct D : Base, Mid { Str s; auto operator<=>(const D &) const = default; };
struct OnlyEq { int a; Low l; bool operator==(const OnlyEq &) const = default; };
struct Rel { int a; std::strong_ordering operator<=>(const Rel &o) const { return o.a <=> a; } bool operator<(const Rel &) const = default; bool operator==(const Rel &o) const { return log(a) == o.a; } bool operator!=(const Rel &) const = default; };
struct Ne { int a; bool operator==(const Ne &o) const { return a == o.a; } bool operator!=(const Ne &) const { return true; } };
struct Het { int a; bool operator==(int k) const { return a == k; } auto operator<=>(int k) const { return a <=> k; } };
struct V { int a; virtual auto operator<=>(const V &) const -> std::strong_ordering = default; virtual ~V() {} };
struct Conv { int k; operator int() const { return k; } };
struct NoCmp {}; struct Holds { NoCmp n; auto operator<=>(const Holds &) const = default; bool operator==(const Holds &) const = default; };
struct Empty { auto operator<=>(const Empty &) const = default; };
struct Bits { int a : 3; int b : 6; auto operator<=>(const Bits &) const = default; };
struct ByVal { int a; friend bool operator==(ByVal, ByVal) = default; friend std::strong_ordering operator<=>(ByVal, ByVal) = default; };
enum E { e1, e2 }; enum class F : unsigned char { a, b };
constexpr P cp{1, 2}, cq{1, 3}; static_assert(cp < cq && cp != cq && !(cp > cq)); static_assert((cp <=> cq) == std::partial_ordering::less);
static_assert((1 <=> 2) < 0 && (2 <=> 2) == 0 && std::is_gt(3 <=> 2)); static_assert(__is_same(decltype(1 <=> 2), std::strong_ordering));
static_assert(__is_same(decltype(1 <=> 2.0), std::partial_ordering)); static_assert(__is_same(decltype(cp <=> cq), std::partial_ordering));
static_assert(__is_same(decltype(D() <=> D()), std::strong_ordering)); static_assert(sizeof(std::strong_ordering) == 1);
constexpr std::weak_ordering w = std::strong_ordering::less; static_assert(w < 0 && std::partial_ordering(w) != 0);
int main() {
  { T t(1); printf("%d ", T(1) == T(1)); printf("%d ", t == t); printf("%d ", T(3) != T(3)); printf("%d ", T(4) < t); printf("\n"); } printf("\n");
  P p{1, 2}, q{1, 3}, n{1, __builtin_nan("")}; BOTH(p, q); BOTH(p, n);
  const char *names = "xy"; A a{1, {1, 2, 3}, 'a', names}, b{1, {1, 3, 2}, 'b', names}, c{1, {1, 2, 3}, 'a', names + 1}; BOTH(a, b); BOTH(a, c);
  UseLow u{{{11}, {25}}, 3}, v{{{12}, {27}}, 3}, w{{{12}, {33}}, 1}; printf("%d %d %d\n", (u <=> v) == 0, u < w, (w <=> u) > 0); REL(u, w);
  UsePartial up{{5}}, uq{{15}}; printf("%d\n", (up <=> uq) < 0);
  Str s{"abc"}, t{"abd"}; BOTH(s, t); printf("%d %d %d %d %d %d\n", s == "abc", "abc" == s, "abd" != s, "abd" > s, s < "abd", ("abd" <=> s) > 0);
  D d{{1}, {2}, {"x"}}, e{{1}, {2}, {"y"}}, f{{1}, {3}, {"a"}}; BOTH(d, e); BOTH(e, f);
  OnlyEq o1{1, {11}}, o2{1, {12}}, o3{2, {11}}; printf("%d %d %d\n", o1 == o2, o1 != o2, o1 == o3);
  Rel r1{1}, r2{2}; printf("%d ", r1 < r2); printf("%d ", r1 > r2); printf("%d ", r1 != r2); printf("%d\n", r1 == r2);
  Ne n1{1}, n2{1}; printf("%d %d\n", n1 == n2, n1 != n2);
  Het h{5}; printf("%d %d %d %d %d %d\n", h == 5, 5 == h, 6 != h, 6 > h, h < 6, 4 <= h);
  V v1, v2; v1.a = 1; v2.a = 2; printf("%d %d %d\n", v1 < v2, v1 == v2, v1 != v2);
  Conv k1{1}, k2{2}; printf("%d %d %d\n", (k1 <=> k2) < 0, k1 == k2, k1 < k2);
  Empty m1, m2; printf("%d %d\n", m1 == m2, m1 < m2); Bits b1{1, -3}, b2{1, 2}; BOTH(b1, b2); ByVal y1{1}, y2{2}; BOTH(y1, y2);
  int arr[4]; printf("%d %d\n", (&arr[1] <=> &arr[2]) < 0, (&arr[3] <=> arr) > 0); printf("%d %d %d\n", (e1 <=> e2) < 0, (F::b <=> F::a) > 0, (true <=> false) > 0);
  unsigned char uc = 200; signed char sc = -3; printf("%d %d %d\n", (uc <=> 100) > 0, (sc <=> 2l) < 0, (-1.5f <=> 2) < 0);
  auto res = 3 <=> 3; if (res == 0) printf("equal\n"); switch (int z = 1; (z <=> 2) < 0) { case true: printf("less\n"); }
  printf("%d %d\n", log(1) <=> log(2) < 0, std::is_lteq(res)); auto lam = [&](int k) { return k <=> uc; }; printf("%d\n", lam(3) < 0);
  std::partial_ordering po = 0.0 <=> -0.0; printf("%d %d\n", po == 0, po == std::strong_ordering::equal); po = 1 <=> 2; printf("%d\n", po < 0);
}
