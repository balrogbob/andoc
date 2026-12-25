#include <stdio.h>
struct S {
  int a;
  void f() volatile { a++; }
  int g() const volatile { return a; }
};
volatile S vs = {1};
const volatile int cvi = 4;
int main() {
  vs.f();
  vs.a = 5;
  vs.f();
  printf("%d %d\n", vs.g(), cvi);
  volatile int arr[3] = {1, 2, 3};
  int t = 0;
  for (volatile int &v : arr)
    t += v;
  volatile int *p = arr;
  *p = 3;
  (void)*p;
  p[1]++;
  printf("%d %d %d\n", t, arr[0], arr[1]);
  int vi = 2;
  volatile int &r = vi;
  const volatile int &cr = r;
  r = 6;
  printf("%d\n", cr);
}
