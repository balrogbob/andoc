// When temporaries and variables are destroyed.
#include <stdio.h>
struct N {
  int n;
  N(int n) : n(n) { printf("+%d ", n); }
  N(const N &o) : n(o.n + 100) { printf("c%d ", n); }
  ~N() { printf("-%d ", n); }
  int val() const { return n; }
  N &self() { return *this; }
  operator bool() const { return n; }
};
N make(int i) { return N(i); }
int use(const N &a, int b) { return a.n + b; }
struct Two { N a, b; Two(int x) : b(x + 1), a(x) { printf("Two "); } ~Two() { printf("~Two "); } };
struct Hold { const N &r; int k; };
int test(int k) {
  N a(1);
  if (k == 0) return a.n;
  N b(2);
  for (int i = 0; i < 4; i++) {
    N c(10 + i);
    if (i == 1) continue;
    if (i == k) break;
    if (i == k - 1) return c.n;
  }
  while (N w = N(k - 2)) { k--; N in(50); }
  switch (N s(3); k) { case 2: { N t(4); break; } default: printf("def "); }
  if (N z(0); z.n) printf("no "); else { N y(5); }
again:
  N g(60);
  if (k++ < 3) goto again;
  return use(N(7), k);
}
N chain(int d) { if (!d) return N(1000); return chain(d - 1); }
N named(bool b) { N r(500); if (b) { r.n++; } return r; }
N either(bool b) { N x(600), y(700); if (b) return x; return y; }
N param(N p) { return p; }
static N global(9000);
N &stat() { static N s(8000); return s; }
int main() {
  for (int k = 0; k < 6; k++) { printf("\n%d: ", k); printf("=%d", test(k)); }
  puts("");
  { const N &r = make(20); N &&m = N(21); printf("bound %d %d ", r.n, m.n); }
  puts("");
  { const N &r = N(22).self(); printf("dangling? "); }
  puts("");
  { Hold h = {N(23), 1}; printf("agg %d ", h.r.n); }
  puts("");
  { Two t(30); }
  puts("");
  int v = N(40).val() * 2; printf("v=%d\n", v);
  bool c = N(1) && N(0) || N(2); printf("c=%d\n", c);
  int t = v ? N(42).val() : N(43).val(); printf("t=%d\n", t);
  N cond = v ? N(44) : N(45); puts("");
  N ref = c ? cond : cond; puts("");
  chain(3); puts("");
  { N q = named(true); printf("q%d ", q.n); } puts("");
  { N q = either(true); N s = either(false); } puts("");
  { N q = param(N(70)); } puts("");
  { N arr[3] = {1, 2, 3}; printf("arr "); } puts("");
  { N *p = new N[2]{4, 5}; delete[] p; N *q = new N(6); delete q; } puts("");
  stat(); stat(); puts("");
  { N x(1), y(2); (N(3), N(4)); } puts("");
  for (N i(0); i.n < 2; i.n++) printf("loop "); puts("");
  N(5), printf("end\n");
}
