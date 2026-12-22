/* Attributes, labels before declarations and at the end of blocks, unnamed
 * parameters, () as (void), functions with only `...`, static_assert. */
#include <stdarg.h>
#include <stdint.h>
#include "test.h"

[[]];
[[nodiscard("result")]] static int must(void) { return 1; }
[[maybe_unused]] static int unused_fn(void) { return 0; }
struct [[maybe_unused]] at { int a [[maybe_unused]]; [[deprecated]] int old; static_assert(sizeof(int) >= 2); };
enum [[nodiscard]] en { EA [[deprecated("x")]], EB [[]] = 4 };
[[gnu::aligned(32)]] static int aligned_obj;
[[__noreturn__, vendor::anything(1, "a", (b))]] void leave(int);
static int arr[3] [[]] = {1, 2, 3}, *[[]] ptr = arr;
[[unsequenced]] static int square(int x [[maybe_unused]]) { return x * x; }
static_assert(true);
static_assert(sizeof(char) == 1, "with a message");

static int unnamed(int, int b, char *) { return b; }
static int none() { return 3; }
static_assert(_Generic(none, int (*)(void): 1));

static int only_dots(...) {
  va_list ap;
  va_start(ap);
  int a = va_arg(ap, int);
  double d = va_arg(ap, double);
  va_end(ap);
  return a + (int)d;
}
static int last_is_register(int n, ...) {
  va_list ap;
  va_start(ap, n);
  int r = n;
  while (n--)
    r += va_arg(ap, int);
  va_end(ap);
  return r;
}

static int flow_r;
static void flow(int x) {
  int r = 0;
  switch (x) {
    int skipped;
  case 0:
    int a = 1;
    r += a;
    [[fallthrough]];
  case 1:
    static_assert(1);
    r += 10;
    if (r > 100) {
      [[fallthrough]];
    } else
      [[fallthrough]];
  [[maybe_unused]] case 2:
    skipped = 100;
    r += skipped;
    break;
  case 3:
    typedef int local;
    local q = 7;
    r = q;
    goto end;
  default:
  }
  [[]] if (r) {
    r++;
    goto inner;
  inner:
  }
  int count = 0;
again:
  int fresh = 0;
  fresh++;
  if (++count < 3)
    goto again;
  r += fresh + count;
end:
  flow_r = r;
}

static int flow2(int x) {
  for (int i = 0; i < 3; i++) {
    if (i == x)
      goto next;
    x += 2;
  next:
  }
  return x;
}

int main(void) {
  ASSERT_TRUE(must() == 1);
  ASSERT_TRUE((uintptr_t)&aligned_obj % 32 == 0 && alignof(aligned_obj) == 32);
  ASSERT_TRUE(ptr[2] == 3 && square(5) == 25 && EB == 4);
  ASSERT_TRUE(unnamed(1, 2, nullptr) == 2 && none() == 3);
  ASSERT_TRUE(only_dots(4, 2.5) == 6 && last_is_register(3, 1, 2, 3) == 9);
  ASSERT_TRUE(flow2(1) == 7);
  flow(0);
  ASSERT_TRUE(flow_r == 1 + 10 + 100 + 1 + 4);
  flow(2);
  ASSERT_TRUE(flow_r == 105);
  flow(3);
  ASSERT_TRUE(flow_r == 7);
  printf("OK\n");
  return 0;
}
