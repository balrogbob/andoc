// flags: -std=c++20
#include <stdio.h>
#include <string.h>
union U {
  int i;
  float f;
  U() : f(1.5f) {}
  U(int x) : i(x) {}
  int get() const { return i; }
};
struct T {
  int tag;
  union {
    int a;
    struct {
      short x, y;
    } s;
  };
  T(int v) : tag(1), a(v) {}
};
struct D {
  union {
    int a = 3;
    long b;
  };
  int c = 4;
};
union V {
  struct N {
    int q;
  } n;
  char c[8];
  V() : c{"abc"} {}
};
int main() {
  U u;
  U w = 7;
  printf("%d %d %g\n", w.get(), sizeof(U), u.f);
  T t(65537);
  printf("%d %d %d\n", t.a, t.s.x, t.s.y);
  D d;
  printf("%d %d %s\n", d.a, d.c, V().c);
  static union {
    int za;
    char zc;
  };
  za = 5;
  union {
    int q;
    char r;
  };
  q = 65;
  printf("%c %d\n", r, zc);
}
