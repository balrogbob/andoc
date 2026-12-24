// Statements, with destructors on every way out.
#include <stdio.h>
struct G { int n; G(int n) : n(n) { printf("(%d", n); } ~G() { printf("%d)", n); } };
int g(int k) {
  G a(1);
  if (k == 1) goto out;
  {
    G b(2);
    if (k == 2) goto out;
    for (;;) { G c(3); if (k == 3) goto out; if (k == 4) goto next; break; }
  next:
    G d(4);
  }
out:
  printf(" out%d ", k);
  return k;
}
int back() { int i = 0; again: G a(i); if (++i < 3) goto again; return i; }
int sw(int k) { switch (k) { case 1: { G a(1); return 1; } case 2: case 3: G(7); [[fallthrough]]; case 4: k++; break; default: G d(8); k = 0; } return k; }
struct It { int v; bool operator!=(const It &o) const { return v != o.v; } It &operator++() { ++v; return *this; } int operator*() const { return v * v; } };
struct Rng { int lo, hi; It begin() const { return {lo}; } It end() const { return {hi}; } ~Rng() { printf("~Rng "); } };
namespace N { struct R { int a[3]; }; int *begin(R &r) { return r.a; } int *end(R &r) { return r.a + 3; } }
int nested() { for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { G x(j); if (j == 1) break; if (i == 2) return i * 10 + j; } return -1; }
void vret(int k) { G a(5); if (k) return; printf("vret"); }
int tern(bool b) { return b ? G(1).n : (G(2), 3); }
int main() {
  for (int k = 0; k < 6; k++) { g(k); puts(""); }
  printf("%d\n", back());
  for (int k = 0; k < 6; k++) printf("%d ", sw(k)); puts("");
  for (int x : Rng{1, 5}) { if (x == 9) continue; printf("%d ", x); } puts("");
  N::R r = {{4, 5, 6}}; for (auto &x : r) x++; for (const auto x : r) printf("%d ", x); puts("");
  int m[2][3] = {{1, 2, 3}, {4, 5, 6}}; for (auto &row : m) for (int c : row) printf("%d", c); puts("");
  printf("%d\n", nested());
  vret(0); vret(1); puts("");
  if (int n = 5; n > 3) printf("n%d ", n); else printf("no%d", n);
  if (int z = 0) printf("z"); else printf("else%d ", z);
  while (int w = 3) { printf("w%d ", w); break; }
  int i = 0; do { G q(i); if (i == 1) continue; } while (++i < 3); puts("");
  for (int i = 0, j = 10; i < j; i += 3, j--) printf("%d,%d ", i, j); puts("");
  printf("%d\n", tern(true)); printf("%d\n", tern(false));
  int st = ({ G t(6); t.n * 2; }); printf("%d\n", st);
  switch (int q = 2; q) { case 2: puts("two"); }
  { G a(1); { G b(2); } G c(3); } puts("");
  int k = 0; loop: if (k < 2) { G z(k); k++; goto loop; } puts("");
  for (G a(1); a.n < 3; a.n++) { G b(9); if (a.n == 2) continue; } puts("");
}
