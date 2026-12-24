// auto, decltype and declarators.
#include <stdio.h>
struct S { int a; double d; int f() const { return a; } int &r() { return a; } auto g() { return d; } auto t(int x) -> decltype(x + d) { return x + d; } };
auto add(int a, int b) { return a + b; }
auto fact(int n) -> int { return n < 2 ? 1 : n * fact(n - 1); }
decltype(auto) fwd(S &s) { return s.r(); }
auto &ref(S &s) { return s.a; }
auto *ptr(S &s) { return &s; }
auto str() { return "str"; }
int (*getfn(int k))(int, int) { static int (*t[])(int, int) = {add, nullptr}; return t[k]; }
int (&arrref(int (&a)[3]))[3] { a[0] = 100; return a; }
typedef int (*Op)(int, int);
using Arr = int[3];
using Fun = int(int, int);
Fun *fp = add; Fun fact2; int fact2(int a, int) { return a; }
struct Node { Node *next; int (*cb)(Node *, int); int (S::*pm)() const; };
int cb(Node *n, int k) { return k + (n->next == nullptr); }
const char *const table[3] = {"a", "b"};
unsigned long long int long_name(long unsigned int x) { return x; }
int main() {
  S s = {4, 2.5};
  auto i = 5; auto d = 2.5; auto *p = &i; const auto c = i; auto &r = i; auto &&rr = i; auto &&rv = 7; auto q = p;
  r = 6; rr++; rv++; *q += 1; printf("%d %g %d %d %d\n", i, d, *p, c, rv);
  decltype(i) j = 9; decltype((i)) k = i; k = 10; decltype(s.d) sd = 1.5; decltype(s.f()) sf = 3; decltype(auto) da = (i); da = 11;
  printf("%d %d %g %d\n", j, i, sd, sf);
  fwd(s) = 12; ref(s)++; ptr(s)->d = 4.5; printf("%d %g %g %s\n", s.a, s.g(), s.t(1), str());
  int a[3] = {1, 2, 3}; auto dec = a; auto &ar = a; printf("%d %zu %zu\n", *dec, sizeof ar, sizeof(decltype(ar)));
  arrref(a)[1] = 50; printf("%d %d %d\n", a[0], a[1], getfn(0)(3, 4));
  Op op = add; printf("%d\n", op(2, 2));
  Node n = {nullptr, cb, &S::f}; printf("%d %d %d\n", n.cb(&n, 5), (s.*n.pm)(), fact(5));
  Arr arr2 = {7, 8, 9}; const Arr &car = arr2; printf("%d %s %llu %d\n", car[2], table[1], long_name(5), fp(1, 1));
  auto x1 = 1, *x2 = &x1; const auto *x3 = "chars"; auto f2 = add; auto &f3 = add; printf("%d %s %d %d\n", *x2, x3, f2(1, 2), f3(3, 4));
  int m = 3, *mp = &m, **mpp = &mp, &mr = **mpp; mr = 8; printf("%d\n", m);
  int (*pa)[3] = &a; int *(ap[2]) = {&a[0], &a[1]}; int (*fa[2])(int, int) = {add, add}; printf("%d %d %d\n", (*pa)[1], *ap[1], fa[1](5, 5));
  for (auto it = a, e = a + 3; it != e; ++it) printf("%d ", *it); puts("");
  static_assert(sizeof(decltype(1 ? 1 : 2.0)) == 8); static_assert(sizeof(decltype('a' + 'b')) == sizeof(int));
  if (auto z = add(1, 1); z == 2) printf("z%d\n", z);
  using T = decltype(s); T s2{1, 2}; T s3(s2); printf("%d\n", s3.a);
  extern int later_defined; printf("%d\n", later_defined);
  (void)j; int(paren) = 3; int (*fnp)(int(int), int); fnp = nullptr; printf("%d %d\n", paren, fnp == nullptr);
}
int later_defined = 31;
