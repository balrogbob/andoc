// T{...} of an array type is a temporary: every element is evaluated and destroyed.
#include <cstdio>
#include <utility>
void p(int &a, int v) { a += v; printf("p%d ", v); }
template<class... T> constexpr bool any() { return sizeof...(T) > 5; }
template<class... T> int f(T&&... v) {
  int n = 0;
  using expander = int[];
  if (any<T...>()) { (void) expander{0, (p(n, std::forward<T>(v)), 0)...}; }
  else { (void) expander{0, (p(n, std::forward<T>(v)), 0)...}; }
  (void) expander{0, (p(n, 10 * v), 0)...};
  (void) (int[]){0, (p(n, 100 * v), 0)...};
  expander{(p(n, 3), 0)};
  return n;
}
struct G { G(int x) { printf("G%d ", x); } ~G() { printf("~G "); } };
struct N { int n = 0; template<class... T> explicit N(T&&... v) { using e = int[]; (void)e{0, (q(n, std::forward<T>(v)), 0)...}; }
  template<class T> void q(int &a, T &&v) { a += v; } void q(int &a, G v) { a += 1000; } };
int main() { printf("%d\n", f(1, 2)); using g = G[]; (void)g{1, 2}; printf("|\n"); printf("%d\n", N(1, 2, G(1)).n);
 }
int sum(const int (&a)[3]) { return a[0] + a[1] + a[2]; }
int sum2(int (&&a)[3]) { return a[0] * a[1] * a[2]; }
int sum3(const int *p, int n) { int s = 0; while (n--) s += *p++; return s; }
struct M { static int k; int a = 3; int *p; M() { using t = int[3]; p = &a; k = sum(t{1, 2, 3}) + sum2(t{4, 5, 6}); } };
int M::k = 0;
struct Late { ~Late() { using t = int[]; using g = G[]; for (int i : t{5, 6, 7}) printf("%d ", i); for (const G &x : g{8, 9}) printf("in "); printf("%d %zu\n", t{4, 5, 6}[1], sizeof(t{1, 2})); } } late;
M m;
int k2 = printf("%d %d\n", M::k, sum3((int[]){1, 2, 3, 4}, 4));
constexpr int ce = [] { using t = const int[]; return t{1, 2, 3}[2]; }();
static_assert(ce == 3);
