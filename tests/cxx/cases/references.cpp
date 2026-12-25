// flags: -std=c++20
#include <stdio.h>
struct S {
  int &r;
  const int &c;
  S(int &a, const int &b) : r(a), c(b) {}
};
int gi = 1;
int &rf() { return gi; }
const int &cf() { return gi; }
int &&xf() { return static_cast<int &&>(gi); }
struct H {
  int arr[3] = {1, 2, 3};
  int m = 4;
};
H hf() { return H(); }
int (&af(int (&a)[2]))[2] { return a; }
int main() {
  rf() = 5;
  printf("%d %d\n", gi, cf());
  int x = 1;
  S s(x, x);
  s.r = 7;
  printf("%d %d %zu\n", s.c, x, sizeof(S));
  const int &l = 3.7;
  printf("%d\n", l);
  double d = 1.5;
  const int &t = d;
  d = 9;
  printf("%d\n", t);
  int &&rr = 5;
  rr++;
  printf("%d\n", rr);
  const int &mm = hf().m;
  int &&am = hf().arr[1];
  printf("%d %d\n", mm, am);
  int a[2] = {1, 2};
  af(a)[1] = 8;
  int(&ra)[2] = a;
  printf("%d %zu\n", ra[1], sizeof ra);
  int &&z = xf();
  z = 10;
  printf("%d\n", gi);
  int *p = &x;
  int *&rp = p;
  rp = a;
  printf("%d\n", *p);
}
