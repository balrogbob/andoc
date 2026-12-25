// flags: -std=c++20
#include <stdio.h>
struct G {
  int n;
  G(int n) : n(n) { printf("(%d", n); }
  ~G() { printf(")%d ", n); }
  explicit operator bool() const { return n > 0; }
};
int f(int k) {
  G a(1);
  for (int i = 0; i < 5; i++) {
    G b(10 + i);
    if (i == 1)
      continue;
    if (i == k)
      break;
    if (k == 9)
      return i;
    if (k == 8)
      goto out;
  }
  { G c(20); }
  switch (k) {
  case 2: {
    G d(30);
    break;
  }
  case 3:
    G(40);
  default:
    return -1;
  }
out:
  G e(50);
  return 7;
}
int main() {
  for (int k = 0; k < 10; k++) {
    int r = f(k);
    printf("=%d\n", r);
  }
  while (G g = G(1)) {
    break;
  }
  int n = 3;
  while (G g{n--}) {
    printf("w");
  }
  if (G g(0); !g)
    puts("no");
  if (G g{5})
    printf("yes%d", g.n);
  else
    printf("else%d", g.n);
  do {
    G g(3);
    if (n < 0)
      continue;
  } while (n++ < 0);
  for (G g(6); g.n < 8; g.n++)
    G h(g.n);
again: {
  G x(9);
  if (n++ < 2)
    goto again;
}
  puts("");
}
