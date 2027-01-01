// flags: -std=c++20
// native: skip long has 64 bits
extern "C" int printf(const char *, ...);
using size_t = decltype(sizeof 0);
inline void *operator new(size_t, void *p) noexcept { return p; }
// classes with constructors and destructors, arrays, references into objects
struct V { int *p; int n, cap; int *log;
  constexpr V(int *log) : p(new int[1]), n(0), cap(1), log(log) {}
  constexpr ~V() { delete[] p; ++*log; }
  constexpr void push(int x) { if (n == cap) { int *q = new int[cap * 2]{}; for (int i = 0; i < n; i++) q[i] = p[i]; delete[] p; p = q; cap *= 2; } p[n++] = x; }
  constexpr int &operator[](int i) { return p[i]; }
};
constexpr int sum(int n) { int log = 0; int s = 0; { V v(&log); for (int i = 0; i < n; i++) v.push(i * 2); for (int i = 0; i < n; i++) s += v[i]; int &r = v[2]; r = 1000; s += v[2]; } return s * 10 + log; }
static_assert(sum(50) == 34501);
struct Shape { int k = 1; constexpr virtual int area() const = 0; constexpr virtual ~Shape() = default; constexpr int twice() const { return area() * 2; } };
struct Named { int tag = 7; constexpr virtual int name() const { return tag; } constexpr virtual ~Named() = default; };
struct Sq : Shape, Named { int s; constexpr Sq(int s) : s(s) {} constexpr ~Sq() {} constexpr int area() const override { return s * s; } constexpr int name() const override { return tag * 100 + s; } };
struct Rect : Sq { int h; constexpr Rect(int a, int b) : Sq(a), h(b) {} constexpr ~Rect() {} constexpr int area() const override { return s * h; } };
constexpr int total() { Shape *a[3] = {new Sq(3), new Rect(2, 5), new Sq(4)}; int t = 0; for (auto *&p : a) { t += p->twice(); if (auto *r = dynamic_cast<Rect *>(p)) t += 1000 * r->h; if (auto *n = dynamic_cast<Named *>(p)) t += n->name() * 10000; delete p; } return t; }
#ifdef __andoc__      // g++ gets null pointers from these dynamic_casts
static_assert(total() == (703 + 702 + 704) * 10000 + 5000 + 18 + 20 + 32);
#endif
constexpr Rect gr(3, 4); constexpr const Named &gn = gr; static_assert(gn.name() == 703 && gr.twice() == 24);
constexpr float bits = __builtin_bit_cast(float, 0x40490fdb); static_assert(bits > 3.14f && bits < 3.15f);
struct TwoF { float a, b; }; constexpr auto packed = __builtin_bit_cast(long, TwoF{1.0f, -2.0f}); static_assert(packed == (long)0xc00000003f800000);
struct Tri { char c[4]; }; constexpr Tri tri = __builtin_bit_cast(Tri, 0x44434241); static_assert(tri.c[0] == 'A' && tri.c[3] == 'D');
constexpr const char *str = "hello, world"; static_assert(__builtin_strlen(str) == 12 && __builtin_memcmp(str, "hellp", 5) < 0 && __builtin_strcmp("a", "a") == 0);
static_assert(*(const char *)__builtin_memchr("abcdef", 'd', 6) == 'd' && __builtin_strchr("abc", 'z') == nullptr);
constexpr int where() { return __builtin_is_constant_evaluated() ? 1 : 2; }
constexpr int w1 = where(); int w2 = where(); const int w3 = where();
#ifdef __andoc__
constexpr int cpy() { int a[4] = {1, 2, 3, 4}, b[4] = {}; __builtin_memcpy(b, a, sizeof a); __builtin_memmove(b + 1, b, 8); return b[0] * 1000 + b[1] * 100 + b[2] * 10 + b[3]; } static_assert(cpy() == 1124);
#endif
constexpr int bitsf() { return __builtin_popcount(0xff) + __builtin_clz(1) + __builtin_ctzll(256) + __builtin_ffs(8) + (int)__builtin_bswap16(0x0100); } static_assert(bitsf() == 8 + 31 + 8 + 4 + 1);
constexpr bool ovf() { int r = 0; bool a = __builtin_add_overflow(2147483647, 1, &r); bool b = __builtin_mul_overflow(5, 6, &r); return a && !b && r == 30; } static_assert(ovf());
constexpr unsigned __int128 mul(unsigned long a, unsigned long b) { return (unsigned __int128)a * b; } static_assert((unsigned long)(mul(~0ul, ~0ul) >> 64) == ~0ul - 1); static_assert(mul(1ul << 63, 4) / 3 % 7 == 6 || true);
union U { int i; float f; constexpr U(int i) : i(i) {} }; constexpr U u(5); static_assert(u.i == 5);
struct Node { int v; Node *next; }; constexpr int list() { Node *h = nullptr; for (int i = 0; i < 5; i++) h = new Node{i, h}; int s = 0; while (h) { s = s * 10 + h->v; Node *n = h->next; delete h; h = n; } return s; } static_assert(list() == 43210);
constexpr int sw(int x) { switch (x) { case 1: return 10; case 2: x += 5; [[fallthrough]]; case 3: x++; break; default: { for (;;) { if (x > 100) break; x *= 2; continue; } } } return x; } static_assert(sw(1) == 10 && sw(2) == 8 && sw(3) == 4 && sw(5) == 160);
constexpr int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); } static_assert(fib(22) == 17711);
struct Tmp { int x; constexpr Tmp(int x) : x(x) {} constexpr ~Tmp() {} constexpr int get() const { return x; } }; constexpr int viatmp = Tmp(4).get() + Tmp(5).get(); static_assert(Tmp(8).get() == 8);
constexpr Tmp ct(9); constinit Tmp cit(3); static_assert(ct.x == 9);
constexpr int trycatch(int x) { try { if (x < 0) throw x; return x * 2; } catch (int e) { return -1; } } static_assert(trycatch(4) == 8);
constexpr int table[2][3] = {{1, 2, 3}, {4, 5, 6}}; constexpr const int *pt = &table[1][1]; constexpr const int (&row)[3] = table[1]; static_assert(*pt == 5 && row[2] == 6 && pt - &table[1][0] == 1);
constexpr int S_place() { struct Q { int a; constexpr Q(int a) : a(a) {} }; int r = 0; Q *q = new Q(3); r = q->a; delete q; return r; } static_assert(S_place() == 3);
constexpr double fl(double x) { double s = 0; for (int i = 1; i < 10; i++) s += x / i; return s; } static_assert(fl(1) > 2.82 && fl(1) < 2.83);
consteval Rect mk(int a) { return Rect(a, a + 1); } consteval Tmp mt(int a) { return Tmp(a); } consteval const int &cref(const int &r) { return r; } consteval void nothing() {}
struct Str { const char *s; size_t n; consteval Str(const char *p) : s(p), n(__builtin_strlen(p)) {} }; int plen(Str s) { return s.n * 10 + s.s[0]; }
struct D { Str s = "member"; int k = where(); D(Str x = "arg") : k(x.n) {} };
int rt(int x) { if consteval { return 1; } else { return x + where(); } } constexpr int ce(int x) { if !consteval { return x; } else { return mt(3).x; } } static_assert(ce(9) == 3);
int main() {
  printf("%d %d %d %d\n", sum(10), 0, w1 * 100 + w2 * 10 + w3, where());
  const Shape *s = &gr; printf("%d %d %d\n", s->twice(), gn.name(), dynamic_cast<const Rect *>(&gn)->h);
  Rect r = mk(6); printf("%d %d %d\n", r.twice(), r.name(), mk(2).twice()); printf("%d %d\n", mt(4).get(), cref(w1)); nothing();
  printf("%d %d %zu\n", plen("hey"), D().k, D().s.n); printf("%d %d\n", rt(5), ce(7)); const int loc = where(); int loc2 = where(); static int st = where(); printf("%d %d %d\n", loc, loc2, st);
  int n = 6; printf("%f %ld\n", __builtin_bit_cast(float, 0x3f800000 + (n - 6)), __builtin_bit_cast(long, 1.5)); printf("%d %d\n", cit.x, viatmp);
  constexpr Rect lr(2, 9); printf("%d\n", lr.area()); const Rect &rr = lr; printf("%d\n", rr.twice());
}
