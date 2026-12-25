#include <stdio.h>
template <class T> T mx(T a, T b) { return a < b ? b : a; }
template <class T, class U> auto add(T a, U b) { return a + b; }
template <class T> void show(const T &x) { printf("%zu\n", sizeof(x)); }
template <class T> void ptr(T *p) { printf("p%zu\n", sizeof *p); }
template <class T, int N> int len(T (&)[N]) { return N; }
int main() {
  printf("%d %g\n", mx(1, 2), mx(1.5, 0.5));
  printf("%g\n", add(1, 2.5));
  show(1);
  show("abc");
  char c;
  ptr(&c);
  int a[7];
  printf("%d %d\n", len(a), mx<int>(3, 'c'));
}
