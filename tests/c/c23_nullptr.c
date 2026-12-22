/* nullptr and nullptr_t; true and false; empty initializers. */
#include "test.h"

typedef typeof(nullptr) null_type;
static_assert(sizeof(null_type) == sizeof(char *) && alignof(null_type) == alignof(char *));
static_assert(_Generic(nullptr, void *: 0, int: 0, null_type: 1));
static_assert(_Generic(1 ? nullptr : (int *)0, int *: 1));
static_assert(_Generic(1 ? nullptr : nullptr, null_type: 1));
static_assert(_Generic(true, bool: 1) && _Generic(false + 0, int: 1));
static_assert(true == 1 && !false && nullptr == nullptr && !nullptr);

static int *global = nullptr;
static bool gb = nullptr;
struct s { int a; int *p; int v[3]; };
static struct s empty = {};

static int which(null_type n) { return n == nullptr ? 1 : 2; }
static int takes(int *p) { return p == nullptr; }
static null_type give(void) { return nullptr; }
static int *as_ptr(null_type n) { return n; }

static int sum(int n) {
  int v[n] = {};
  struct s w[n][2] = {};
  int r = 0;
  for (int i = 0; i < n; i++) {
    r += v[i] + w[i][1].a + w[i][0].v[2] + (w[i][1].p != nullptr);
    v[i] = 77;
    w[i][1].a = 77;
  }
  return r;
}

int main(void) {
  null_type n = nullptr, zero = 0, vp = (void *)0, dflt = {};
  int x = 1, *p = &x;
  void (*f)(void) = nullptr;
  ASSERT_TRUE(global == nullptr && !gb && !f);
  ASSERT_TRUE(which(nullptr) == 1 && which(0) == 1 && which(n) == 1);
  ASSERT_TRUE(takes(nullptr) && takes(n) && !takes(p));
  ASSERT_TRUE(give() == n && as_ptr(give()) == 0 && zero == vp && dflt == n);
  ASSERT_TRUE(p != nullptr && nullptr != p);
  p = n;
  ASSERT_TRUE(!p && !n && (n || 1) && !(n && 1) && (n ? 0 : 1));
  ASSERT_TRUE((bool)nullptr == false);
  ASSERT_TRUE(!empty.a && !empty.p && !empty.v[2]);
  for (int i = 0; i < 4; i++)
    ASSERT_TRUE(sum(5 + i * 40) == 0);
  int i = {};
  double d = {};
  struct s e = {}, a[2] = {{}, {1}};
  bool b = {};
  ASSERT_TRUE(i == 0 && d == 0 && e.p == nullptr && a[1].a == 1 && a[0].a == 0 && !b && (int){} == 0);
  printf("OK\n");
  return 0;
}
