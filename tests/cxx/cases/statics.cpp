// Static storage: dynamic initialization, guards, inline variables.
#include <stdio.h>
struct S { const char *n; S(const char *n) : n(n) { printf("+%s\n", n); } ~S() { printf("-%s\n", n); } };
static S a("a");
S b = "b";
int f() { puts("f"); return 5; }
int gi = f();
const int gc = f() + 1;
inline S inl("inline");
struct T { static inline int count = f() * 2; static const int k = 7; static S s; static constexpr double d = 1.25; static constexpr int arr[3] = {1, 2, 3}; int m = ++count; };
S T::s("T::s");
const int T::k;
namespace { S hid("hid"); }
S arr[2] = {"arr0", "arr1"};
const S &ref = S("ref");
int &alias = gi;
extern S ext;
S &once() { static S s("once"); return s; }
int counter() { static int n; return ++n; }
int lazy(int v) { static int n = v * 2; return n; }
inline int inl_static() { static int q = f(); return q++; }
struct M { int get() { static int calls = 100; return calls++; } };
struct Local { Local() { static S in_ctor("in_ctor"); } };
struct NoDtor { int x; constexpr NoDtor(int x) : x(x) {} };
constexpr NoDtor cnd(4);
static NoDtor nd(cnd.x + 1);
S ext("ext");
thread_local int tl = 3;
int main() {
  puts("main");
  printf("%d %d %d %d\n", gi, gc, T::k, alias);
  T t, u;
  printf("%d %d %g %d\n", T::count, u.m, T::d, T::arr[2]);
  once(); once();
  counter(); counter();
  printf("%d\n", counter()); printf("%d\n", lazy(3)); printf("%d\n", lazy(4));
  inl_static(); printf("%d\n", inl_static());
  M m, n; m.get(); printf("%d\n", n.get());
  Local l1, l2;
  static const char *const tab[] = {"x", "y"};
  printf("%s %s %d %d\n", tab[1], ref.n, nd.x, ++tl);
  const int &kr = T::k; printf("%d\n", kr);
  for (int i = 0; i < 2; i++) { static S loop("loop"); static int z = i + 10; printf("%d\n", z); }
}
