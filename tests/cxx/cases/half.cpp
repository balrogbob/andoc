// _Float16 in templates, constants, exceptions, lambdas and overloads.
#include <cstdio>
#include <cstring>
#ifdef F
typedef __fp16 H;
#else
typedef _Float16 H;
#endif
static unsigned bits(H h) { unsigned short s; memcpy(&s, &h, 2); return s; }
void f(int) { puts("int"); } void f(float) { puts("float"); } void f(double) { puts("double"); } 
#ifndef F
void f(H) { puts("half"); }
#endif
template <class T> struct V { T x, y; V(T a, T b) : x(a), y(b) {} T dot(const V &o) const { return x * o.x + y * o.y; } virtual ~V() {} };
template <class T, class U> struct same { static const bool v = false; }; template <class T> struct same<T, T> { static const bool v = true; };
constexpr H k = 1.0f / 3; constexpr H arr[3] = {1, 2, H(3.3)};
constexpr H sq(H a) { return a * a; } static_assert(sq(H(3)) == 9, "");
constexpr H sum() { H s = 0; for (H a : arr) s += a; return s; }
H thrower(H a) { if (a > 2) throw a; return a; }
H &ref(H &a) { a += 1; return a; }
struct P { H a, b; P operator+(P o) const { return {H(a + o.a), H(b + o.b)}; } };
__attribute__((noinline)) P pp(P a, P b) { return a + b; }
void ext(H, H *, V<H> &) ; void ext(H a, H *b, V<H> &c) { *b = a; c.x = a; }
int main() {
  f(H(1)); f(H(1) + H(2)); f(-H(1)); f(H(1) + 1.0f); f(H(1) + 1.0);
  V<H> v(1.5, 2); printf("%g\n", (double)v.dot(v));
  constexpr H s = sum(); printf("%x %x %x\n", bits(k), bits(s), bits(arr[2]));
  try { thrower(1); thrower(3); } catch (int) { puts("no"); } catch (H h) { printf("%g\n", (double)h); }
  H a = 5; printf("%g\n", (double)ref(ref(a)));
  auto l = [&](H b) { return a * b; }; printf("%g %d\n", (double)l(2), same<decltype(l(2)), H>::v);
  P p = pp({1, 2}, {3, 4}); printf("%g %g\n", (double)p.a, (double)p.b);
  H *n = new H[3]{1, 2, 3}; printf("%g\n", (double)n[2]); delete[] n;
  ext(3, &a, v); printf("%g %g\n", (double)a, (double)v.x);
  H u{}; printf("%x %d\n", bits(u), (bool)a); a++; --a; H o = a--; printf("%g %g\n", (double)o, (double)a);
  printf("%g\n", (double)(a > 1 ? a : H(7))); a = a > 100 ? 1 : 2.5f; printf("%g\n", (double)a);
  void (*g)(H, H *, V<H> &) = ext; g(8, &a, v); printf("%g\n", (double)a);
}
