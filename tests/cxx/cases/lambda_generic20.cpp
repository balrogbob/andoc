// flags: -std=c++20
#include <stdio.h>
int main() {
#if __cplusplus >= 202002L
  auto t = []<class T, int N>(T(&a)[N], auto x) { return N + sizeof(T) + x; };
  long a[4];
  printf("%d\n", (int)t(a, 1));
  auto u = []<class T>(T *p) { return sizeof(T); };
  char c;
  printf("%zu\n", u(&c));
#endif
}
