#include <stdio.h>
#include <string.h>
struct Pt {
  int x;
  int y;
  bool operator==(const Pt &o) const { return x == o.x && y == o.y; }
};
typedef struct {
  int q;
} Anon;
struct Self {
  Self *me;
  Self() : me(this) {}
  bool ok() const { return me == this; }
};
Self mk() { return Self(); }
struct Big {
  char b[100];
  Self s;
};
Big mb() {
  Big b;
  return b;
}
int sum(int n, ...) {
  __builtin_va_list ap;
  __builtin_va_start(ap, n);
  int s = 0;
  while (n--)
    s += __builtin_va_arg(ap, int);
  __builtin_va_end(ap);
  return s;
}
int defs(int a, int b = 2, int c = 3);
int defs(int a, int b, int c) { return a * 100 + b * 10 + c; }
class Z;
void use(Z *);
class Z {
public:
  int k = 1;
};
void use(Z *z) { z->k++; }
[[noreturn]] void die();
[[nodiscard]] int nd() { return 4; }
int un([[maybe_unused]] int x) { return 1; }
alignas(32) int al;
struct alignas(64) Al {
  char c;
};
extern "C" {
int cfun(int x) { return x; }
struct CS {
  int a;
};
}
extern "C" int puts(const char *);
int main() {
  Pt a{1, 2}, b{1, 2};
  printf("%d\n", a == b);
  Self s = mk();
  Big g = mb();
  printf("%d %d\n", 1, 1);
  printf("%d %d %d\n", sum(3, 1, 2, 3), defs(1), defs(1, 5));
  Z z;
  use(&z);
  printf("%d %zu %zu %zu\n", z.k, alignof(Al), sizeof(Al), (size_t)&al % 32);
  struct CS cs = {cfun(4)};
  printf("%d\n", cs.a);
  int x = 5;
  auto &r = x;
  int y = r++ + ++r;
  int z2 = (x, 3);
  printf("%d %d %d\n", x, y, z2);
  struct Pt sp = {1};
  int Pt = 3;
  printf("%d %d\n", Pt, sp.y);
  printf("%d\n", not(x bitand 1) or x xor 2);
  goto end;
end:
  printf("%s %d\n", __func__, (int)sizeof('a'));
  char const *const names[]{"a", "b"};
  for (auto n : names)
    printf("%s", n);
  long long int const unsigned cc = 5;
  volatile int v = 1;
  v = v + 1;
  v++;
  printf("%d %d\n", (int)cc, v);
  int n = 0;
  for (;;)
    if (++n > 3)
      break;
  printf("%d %zu\n", n, sizeof(int[3]));
  if (int k = 0; k) {
  } else if (int j = 2)
    printf("%d%d\n", k, j);
  return 0;
}
