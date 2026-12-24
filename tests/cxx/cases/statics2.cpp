// flags: -std=c++20
#include <stdio.h>
struct T {
  const char *n;
  T(const char *n) : n(n) { printf("+%s ", n); }
  ~T() { printf("-%s ", n); }
};
T g("g");
static T s("s");
inline T il("il");
T arr[2] = {"a0", "a1"};
int dyn = printf("dyn ");
struct H {
  static T st;
  static inline T st2{"st2"};
  static const int K = 5;
  static constexpr double D = 2.5;
};
T H::st("st");
T &once() {
  static T o("once");
  return o;
}
int fib(int n) {
  static int calls = 0;
  ++calls;
  return n < 2 ? calls : fib(n - 1) + 0 * fib(0);
}
const T &ref = T("tmp");
int k = 5;
int &rk = k;
const int ck = k;
extern int late;
int early = late;
int late = 6;
int twice() {
  static int x = printf("init ");
  return x;
}
int main() {
  puts("main");
  once();
  once();
  printf("%d %d %d %g %d %d\n", fib(5), rk, ck, H::D, H::K, early);
  twice();
  twice();
  static T m("m");
  if (k) {
    static T in("in");
  }
  puts("");
}
