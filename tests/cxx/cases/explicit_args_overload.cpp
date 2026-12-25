// The address of a function template with explicit arguments: a template that
// takes fewer of them is not a candidate.
#include <cstdio>
int odd(int x) { return x & 1; }
template<typename T> bool test(T x) { return x > 10; }
template<typename T, int (*F)(T)> bool test(T x) { return F(x); }
template<typename T, bool (*A)(T) = nullptr, bool (*B)(double) = nullptr>
int count() { return A(T(3)) + B(11.5); }
int main() {
  bool (*p)(int) = test<int, odd>, (*q)(int) = test<int>;
  printf("%d %d %d\n", p(3), q(3), count<int, test<int, odd>, test<double>>());
}
