// Constant expressions of the type long double have all of its digits.
// flags: -std=c++17
#include <float.h>
#include <stdio.h>
#define PI 3.14159265358979323846264338327950288419716939937510L
template<class T> constexpr T pi = static_cast<T>(PI);
struct Num { long double v; constexpr Num(long double v) : v(v) {} constexpr Num operator-() const { return Num(-v); } };
constexpr long double third = 1 / 3.0L;
constexpr long double sum(int n) { long double s = 0; for (int i = 1; i <= n; i++) s += 1.0L / i; return s; }
constexpr Num num = -Num(PI * 2);
constexpr long double table[] = {pi<long double>, third, sum(20), 1 + LDBL_EPSILON, __builtin_fabsl(num.v)};
static_assert(1 + LDBL_EPSILON != 1 && 1 + LDBL_EPSILON > 1 && !(1 + LDBL_EPSILON <= 1));
static_assert(pi<double> == 3.14159265358979323846);
constexpr float small = pi<long double>;
int main() {
  volatile long double one = 1, three = 3, s = 0;
  for (int i = 1; i <= 20; i++)
    s = s + one / i;
  long double a = pi<long double>, b = third;
  printf("%d %d %d\n", a == PI, b == one / three, table[2] == s);
  printf("%d %d %d\n", table[0] == PI, table[3] - one == LDBL_EPSILON, table[4] == 2 * PI);
  printf("%d %d\n", num.v == -2 * PI, small == 3.14159265f);
}
