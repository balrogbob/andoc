// flags: -std=c++20
extern "C" int printf(const char *, ...);
struct T { int v; T(int v = 7) : v(v) { printf("+%d ", v); } T(const T &o) : v(o.v) { printf("c%d ", v); } ~T() { printf("-%d ", v); } };
struct P { int x; int arr[3]; const char *s = "dflt"; };
struct In { int a = 1, b = 2; };
struct O { In in; T t{4}; In in2; const int &r; };
struct B { int b; };
union U { int i; float f; };
struct A { int a; union { int u; float f; }; int z; };
struct Bits { unsigned a : 3, b : 5; int c; };
int a1[3] = {[0] = 1, [1] = 2};
const char *names[] = {[0] = "a", [1] = "b"};
P p{.x = 1, .arr = {[0] = 5, [1] = 6}};
constexpr P cp{.arr{1, 2}, .s = "z"};
static_assert(cp.x == 0 && cp.arr[1] == 2 && cp.arr[2] == 0);
int take(P p) { return p.x * 100 + p.arr[2]; }
int main() {
  printf("%d %d %d %s %s %d\n", a1[0], a1[1], a1[2], names[1], p.s, p.arr[1]);
  {
    O o{.in = {.b = 5}, .r = 8};
    printf("%d %d %d %d %d %d ", o.in.a, o.in.b, o.t.v, o.in2.a, o.in2.b, o.r);
  }
  printf("\n");
  { O o{.in{3}, .t = 9, .r = o.in.a}; printf("%d %d %d ", o.in.a, o.t.v, o.r); }
  printf("\n");
  U u{.f = 1.5f};
  A a{.a = 1, .f = 2.5f, .z = 3};
  Bits b{.b = 9, .c = -1};
  printf("%g %g %d %u %u %d\n", u.f, a.f, a.z, b.a, b.b, b.c);
  printf("%d %d\n", take({.x = 2}), take({.arr = {1, 2, 3}}));
  P *q = new P{.x = 4};
  printf("%d %s\n", q->x, q->s);
  delete q;
  { T t[3] = {[0] = 1, [1] = T(2)}; printf("| "); }
  printf("\n");
}
