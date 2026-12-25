#include <stdio.h>
constexpr int sq(int x) { return x * x; }
constexpr int fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }
struct P {
  int x, y;
  constexpr P(int a, int b) : x(a), y(b) {}
  constexpr int sum() const { return x + y; }
  constexpr P operator*(int k) const { return P(x * k, y * k); }
};
constexpr P p(3, 4);
constexpr int N = p.sum();
int arr[N * sq(2)];
enum { E = fact(5) };
static_assert(E == 120, "x");
constexpr P q = p * 2;
static_assert(q.x == 6 && q.sum() == 14, "");
struct B {
  unsigned a : sq(2);
};
constexpr int tab[] = {1, 2, 3, sq(4)};
static_assert(tab[3] == 16, "");
constexpr const char *s = "hey";
static_assert(s[1] == 'e', "");
constexpr double half = 1 / 2.0;
static_assert(half * 2 == 1, "");
const int ci = 9;
char buf[ci];
constexpr bool lt(int a, int b) { return a < b; }
int sw(int k) {
  switch (k) {
  case sq(3):
    return 1;
  case ci + 1:
    return 2;
  }
  return 0;
}
constexpr int cond(int x) {
  if (x > 2)
    return 1;
  else
    return 2;
}
constexpr int ce = cond(3);
int main() {
  printf("%zu %d %zu %d %d %d\n", sizeof arr, E, sizeof buf, sw(9), sw(10), lt(1, 2));
  constexpr int loc = sq(7);
  static_assert(loc == 49, "");
  int z[loc];
  printf("%zu %g %d\n", sizeof z, half, ce);
  if constexpr (sizeof(int) == 4)
    puts("4");
  else
    puts("n");
}
