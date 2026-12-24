// flags: -std=c++20
#include <stdio.h>
struct A {
  virtual ~A() {}
};
struct B : A {};
struct C {
  int q;
};
int f(bool b) { return b ? 1 : 'c'; }
int main() {
  bool t = true;
  const A a;
  B b;
  const A &r = t ? static_cast<const A &>(a) : b;
  printf("%d\n", &r == &a);
  int i = 1;
  long l = 2;
  printf("%zu\n", sizeof(t ? i : l));
  (t ? i : i) = 5;
  printf("%d\n", i);
  const char *s = t ? "yes" : nullptr;
  puts(s);
  int *p = t ? &i : 0;
  printf("%d\n", *p);
  t ? puts("x") : puts("y");
  t ? (void)puts("v") : (void)0;
  C c = {1}, d = {2};
  printf("%d %d\n", (t ? c : d).q, (t ? C{4} : c).q);
  int arr[2] = {1, 2}, arr2[2] = {3, 4};
  printf("%d\n", (t ? arr : arr2)[1]);
  printf("%d\n", f(false));
  struct W {
    operator int() { return 9; }
  } w;
  printf("%d\n", t ? w : 3);
}
