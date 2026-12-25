// Closures of inline functions, whose code and layout two compilers share.
extern "C" int printf(const char *, ...);
struct T { int v; T(int v) : v(v) {} T(const T &o) : v(o.v) { printf("copy %d\n", v); } ~T() { printf("~%d\n", v); } };
inline auto counter(int start, char c, T t) { return [=, n = 0L]() mutable { n++; printf("%c %d %d\n", c, t.v, start); return start + (int)n + t.v; }; }
inline auto refs(int &a, long b, char &c) { return [&, b](int k) { c = 'z'; a += k; return a + b; }; }
inline auto nested(int a, T t, char c) { return [&, a]() { auto in = [=](char d) { return t.v * 10 + a + c + d; }; return in(1); }(); }
struct S { int m = 4; auto get(char k) { return [this, k] { return m + k; }; } auto copy(char k) { return [k, *this](int z) { return m * k + z; }; }
  int x = [this] { static int st = 10; return st += m; }(); };
inline int (*fptr())(int) { return [](int q) { static int calls; return q * ++calls; }; }
inline auto glob = [](int q) { static int calls; return q + ++calls; };
using C = decltype(counter(1, 'a', T(1))); using R = decltype(refs(*(int *)0, 1L, *(char *)0));
using G = decltype(S().get('a')); using H = decltype(S().copy('a'));
int use_counter(void *c); long use_refs(void *c, int k); int use_get(void *g, void *c);
int other(int);
#if PART == 1
int use_counter(void *p) { C c = *(C *)p; return c() + (*(C *)p)(); }
long use_refs(void *c, int k) { return (*(R *)c)(k); }
int use_get(void *g, void *c) { return (*(G *)g)() * 1000 + (*(H *)c)(3); }
int other(int k) { S s; return fptr()(k) + glob(k) + nested(k, T(3), 5) + s.x; }
#else
int main() {
  auto c = counter(5, 'q', T(8));
  printf("%d\n", use_counter(&c)); auto d = c; printf("%d\n", use_counter(&d)); printf("%d\n", c());
  int a = 1; char ch = 'a';
  auto r = refs(a, 7, ch); printf("%ld\n", use_refs(&r, 3)); printf("%d %c\n", a, ch); printf("%ld\n", r(1));
  S s; auto g = s.get('b'); auto h = s.copy('c'); printf("%d %d\n", s.x, use_get(&g, &h));
  for (int i = 1; i < 4; i++) { printf("%d ", other(i)); printf("%d ", fptr()(i)); printf("%d ", glob(i)); printf("%d\n", nested(i, T(3), 5)); }
  S t; printf("%d\n", t.x);
}
#endif
