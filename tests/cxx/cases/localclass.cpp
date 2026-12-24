// flags: -std=c++20
#include <stdio.h>
int main() {
  static int k = 4;
  enum { N = 3 };
  struct L {
    int a;
    int f() { return a * k + N; }
    static int sf() { return 9; }
    struct M {
      int z = 5;
    } m;
  };
  L l = {2};
  printf("%d %d %d\n", l.f(), L::sf(), l.m.z);
  struct P {
    virtual int v() { return 1; }
    virtual ~P() = default;
  };
  struct Q : P {
    int v() override { return 2; }
  };
  P *p = new Q;
  printf("%d\n", p->v());
  delete p;
}
