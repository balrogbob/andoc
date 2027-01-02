// Braced lists for parameters that are references to arrays.
// flags: -std=c++20
#include <string.h>
struct S {
  static int alive;
  int v;
  S(int v) : v(v) { alive++; }
  S(const S &o) : v(o.v) { alive++; }
  ~S() { alive--; }
};
int S::alive;
int sum(const int (&a)[3]) { return a[0] + a[1] * 10 + a[2] * 100; }
int moved(int (&&a)[2]) { return a[0] - a[1]; }
int objects(const S (&a)[2]) { return a[0].v + a[1].v + S::alive; }
template <class T, int N> constexpr int count(const T (&)[N]) { return N; }
template <class T, int N> constexpr T last(T (&&a)[N]) { return a[N - 1]; }
template <class T, int N, int M> int grid(const T (&a)[N][M]) { return N * 10 + M + a[1][0]; }
int pick(const int (&)[2]) { return 1; }
int pick(int (&&)[2]) { return 2; }
static_assert(count({1, 2, 3, 4}) == 4 && last({1, 2, 9}) == 9);
int main() {
  int x = 7;
  if (sum({1, 2, 3}) != 321 || sum({1}) != 1 || moved({x, 2}) != 5)
    return 1;
  int n = objects({3, 4});
  if (n != 9 || S::alive)
    return 2;
  if (last({x, x + 1}) != 8 || grid({{1, 2, 3}, {4, 5, 6}}) != 27)
    return 3;
  return pick({1, 2}) != 2;
}
