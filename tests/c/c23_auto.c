/* Type inference with auto; typeof and typeof_unqual. */
#include "test.h"

struct pt { int x, y; };
static int seven(void) { return 7; }

auto g = 5;
static auto gd = 2.5;
const auto gs = "abc";
auto gp = &g;

static_assert(_Generic(gd, double: 1) && _Generic(&gs, char *const *: 1) && _Generic(gp, int *: 1));

static int vla(int n) {
  int m[n][n + 1];
  auto row = m[0];
  auto pm = &m;
  static_assert(_Generic(row, int *: 1));
  row[n] = 9;
  typeof(m) other;
  other[n - 1][n] = 4;
  return (int)(sizeof *pm / sizeof(int)) + m[0][n] + other[n - 1][n];
}

int main(void) {
  auto s = (short)3;
  auto c = 'c';
  auto b = true;
  auto f = 1.5f;
  auto fn = seven;
  auto pt = (struct pt){1, 2};
  const auto k = pt.y;
  static auto st = 4;
  auto np = nullptr;
  static_assert(_Generic(s, short: 1) && _Generic(c, int: 1) && _Generic(b, bool: 1) && _Generic(f, float: 1));
  static_assert(_Generic(&k, const int *: 1) && _Generic(np, typeof(nullptr): 1));
  pt.x = 10;
  st++;
  ASSERT_TRUE(s == 3 && c == 'c' && b && f == 1.5f && fn() == 7 && pt.x == 10 && k == 2 && st == 5 && !np);
  ASSERT_TRUE(g == 5 && gd == 2.5 && gs[1] == 'b' && *gp == 5);
  int total = 0;
  for (auto i = 0; i < 4; i++)
    total += i;
  ASSERT_TRUE(total == 6);
  ASSERT_TRUE(vla(3) == 12 + 9 + 4);

  const volatile int cv = 1;
  auto plain = cv;
  plain++;
  const int arr[3] = {1, 2, 3};
  typeof_unqual(arr) copy;
  copy[1] = 5;
  typeof_unqual(cv) u = 2;
  u++;
  typeof(int *) p1, p2 = &u;
  p1 = p2;
  static_assert(_Generic(&copy[0], int *: 1) && _Generic(&u, int *: 1) && sizeof copy == sizeof arr);
  static_assert(_Generic((typeof(cv) *)0, const volatile int *: 1));
  ASSERT_TRUE(plain == 2 && copy[1] == 5 && *p1 == 3);
  printf("OK\n");
  return 0;
}
