// flags: -std=c++20
extern "C" int printf(const char *, ...);
struct T { int v; T(int v = 7) : v(v) { printf("+%d ", v); } T(const T &o) : v(o.v) { printf("c%d ", v); } ~T() { printf("-%d ", v); } };
struct P { int x; int arr[3]; const char *s = "dflt"; };
struct B { int b; }; struct D : B { int d; T t; };
struct G { T a, b; int n = 5; };
struct R { const T &r; };
union U { int i; float f; };
struct E { int a; double b; char c; };
struct An { int a; union { int u; float f; }; };
int a1[3] = {[0] = 1, [1] = 2};
const char *names[] = {[0] = "a", [1] = "b"};
int par[4](1, 2); int un[](4, 5, 6.7);
P p{.x = 1, .arr = {[0] = 5, [1] = 6}};
constexpr E ce(1, 2.5, 'x'); static_assert(ce.b == 2.5 && ce.c == 'x');
int f(E e) { return e.a + (int)e.b + e.c; }
int main() {
  printf("%d %d %d %s %s\n", a1[0], a1[1], a1[2], names[1], p.s);
  printf("%d %d %d %d|%d %d %zu|%d %d %d\n", par[0], par[1], par[2], par[3], un[0], un[2], sizeof un, p.x, p.arr[1], p.arr[2]);
  { D d(B{1}, 2); printf("%d %d %d ", d.b, d.d, d.t.v); } printf("\n");
  { D d(B{1}, 2, 3); printf("%d %d %d ", d.b, d.d, d.t.v); } printf("\n");
  { G g(1); printf("%d %d %d ", g.a.v, g.b.v, g.n); } printf("\n");
  { G *g = new G(1, 2); printf("%d ", g->n); delete g; } printf("\n");
  { R r(T(4)); printf("body "); } printf("\n");
  { U u(3); printf("%d ", u.i); An a(1, {2}); printf("%d %d\n", a.a, a.u); }
  int big = 300; E e(3.9, big, 'a'); printf("%d %g %c %d\n", e.a, e.b, e.c, f(E(1, 2)));
  { T *t = new T[3](1, 2); printf("| "); delete[] t; } printf("\n");
  { int *q = new int[](1, 2, 3); printf("%d\n", q[2]); delete[] q; }
  { T ar[3](1, 2); printf("| "); } printf("\n");
  printf("%d\n", static_cast<E>(9).a);
  char s[]("hey"); printf("%s %zu\n", s, sizeof s);
}
