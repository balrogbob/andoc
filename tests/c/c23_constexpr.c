/* C23 constexpr objects and compound literals, and storage-class specifiers
 * in compound literals. */
#include "test.h"

struct inner { short s; unsigned bits : 5; int neg : 6; };
struct outer { int a; struct inner in[2]; double d; const char *p; union { int i; float f; } u; };

constexpr int n = 3;
constexpr int table[] = {10, 20, 30, [5] = 60};
constexpr struct outer obj = {1, {{2, 3, -4}, {5, 6, -7}}, 0.5, nullptr, {.f = 1.5f}};
constexpr struct outer copy = obj;
constexpr struct inner part = obj.in[1];
constexpr char text[] = "text";
constexpr long double wide = 1.25L;
constexpr float third = 1.0f / 3.0f;
constexpr double tiny = 0x1p-1074;
constexpr bool yes = true;
constexpr unsigned long long big = 0xfedcba9876543210ull;

static_assert(table[5] == 60 && table[4] == 0 && sizeof table == 6 * sizeof(int));
static_assert(obj.in[1].bits == 6 && obj.in[0].neg == -4 && obj.in[1].neg == -7);
static_assert(copy.d == 0.5 && copy.u.f == 1.5f && copy.p == nullptr);
static_assert(part.s == 5 && text[3] == 't' && sizeof text == 5);
static_assert(wide * 4 == 5 && tiny > 0 && third < 0.34f && yes);
static_assert((constexpr struct inner){7, 8, 9}.bits == 8);

int by_size[table[0] / n];
struct { int field : n; } narrow;
enum { FROM_CONST = table[1] + n };
const struct outer plain = obj;             /* a static initializer */
int first = (constexpr int){table[2]};

static int classify(int x) {
  switch (x) {
  case table[0]: return 1;
  case table[1]: return 2;
  case obj.in[1].neg: return 3;
  default: return 0;
  }
}

static int *counter(void) { return &(static int){40}; }
static int *fresh(void) {
  int *p = (static int[4]){1, 2};
  p[2]++;
  return p;
}
static const int *lit(void) { return (static constexpr int[]){7, 8, 9}; }

static int local_use(int i) {
  constexpr int m[] = {3, 1, 4, 1, 5};
  constexpr struct inner s = {9, 1, -1};
  static const int st = m[2] + s.neg;
  register constexpr int r = m[4];
  int vla_free[m[0]] = {};
  return m[i] + s.s + st + r + (int)(sizeof vla_free / sizeof *vla_free) + *(&m[1]);
}

/* a wide value goes through the target's own long double format */
constexpr struct { long double v[2]; } ld = {{0.1L, -3.5L}};
constexpr long double ld0 = ld.v[0];

int main(void) {
  ASSERT_TRUE(sizeof by_size == 3 * sizeof(int));
  ASSERT_TRUE(FROM_CONST == 23);
  ASSERT_TRUE(plain.in[1].neg == -7 && plain.d == 0.5 && plain.u.f == 1.5f && !plain.p);
  ASSERT_TRUE(first == 30);
  ASSERT_TRUE(classify(10) == 1 && classify(20) == 2 && classify(-7) == 3 && classify(4) == 0);
  narrow.field = 3;
  ASSERT_TRUE(narrow.field == 3);
  ++*counter();
  ASSERT_TRUE(++*counter() == 42);
  fresh();
  ASSERT_TRUE(fresh()[2] == 2 && fresh()[1] == 2 && fresh()[3] == 0);
  ASSERT_TRUE(lit()[2] == 9);
  ASSERT_TRUE(local_use(2) == 4 + 9 + 3 + 5 + 3 + 1);
  volatile int ix = 1;
  ASSERT_TRUE(table[ix] == 20 && text[ix] == 'e');
  ASSERT_TRUE(big >> 60 == 15);
  volatile long double tenth = 0.1L;
  ASSERT_TRUE(ld0 == tenth && ld.v[ix] == -3.5L);
  (int){5} = 6;
  int *q = &(int){5};
  ASSERT_TRUE(++*q == 6 && (struct inner){.s = 3}.s == 3);
  printf("OK\n");
  return 0;
}
