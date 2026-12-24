// flags: -std=c++20
#include <stdio.h>
int f(int i) {
  printf("%d ", i);
  return i;
}
struct S {
  int v;
  S &operator<<(int x) {
    printf("<<%d ", x);
    return *this;
  }
  S &operator=(int x) {
    printf("=%d ", x);
    return *this;
  }
  int &operator[](int i) {
    printf("[%d] ", i);
    return v;
  }
};
S s;
S &g(int i) {
  f(i);
  return s;
}
int main() {
  g(1) << f(2) << f(3);
  puts("");
  int a[4] = {};
  a[f(1)] = f(2);
  puts("");
  g(5) = f(6);
  puts("");
  f(1), f(2);
  f(1) && f(0) && f(3);
  f(0) || f(4);
  g(7)[f(8)] += f(9);
  puts("");
  f(1) << f(2);
  int x = 1;
  x = x++ + 2;
  printf("%d\n", x);
}
