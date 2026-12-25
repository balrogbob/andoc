#include <stdio.h>
template <class T = int, int N = sizeof(T)> struct D {
  static int n() { return N; }
};
template <class T, class U = T *> struct E {
  U u;
};
template <class T, class = int> struct Fw;
template <class T, class U> struct Fw {
  static int f() { return sizeof(U); }
};
template <class T = double> T zero() { return T(); }
template <class A, class B = A> B conv(A a) { return a; }
template <class T> void deflt(T a, T b = T(), int c = sizeof(T)) { printf("%d %d\n", (int)(a + b), c); }
int main() {
  printf("%d %d %d %zu %d\n", D<>::n(), D<char>::n(), D<char, 9>::n(), sizeof(E<char>), Fw<char>::f());
  printf("%g %d %g\n", zero(), zero<int>(), conv<int, double>(3));
  deflt(3);
  deflt(2.5, 1.5);
}
