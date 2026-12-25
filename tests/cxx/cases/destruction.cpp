#include <stdio.h>
struct L {
  const char *s;
  L(const char *s) : s(s) { printf("+%s ", s); }
  ~L() { printf("-%s ", s); }
};
struct B1 {
  L b{"B1.b"};
  B1() { printf("B1() "); }
  ~B1() { printf("~B1 "); }
};
struct B2 {
  L b{"B2.b"};
  virtual ~B2() { printf("~B2 "); }
};
struct D : B2, virtual B1 {
  L y{"y"}, x{"x"};
  static L st;
  D() : x("X") { printf("D() "); }
  ~D() {
    L loc("loc");
    printf("~D ");
  }
};
L D::st{"st"};
int main() {
  {
    D d;
    puts("");
  }
  puts("");
  B2 *p = new D;
  delete p;
  puts("");
  D arr[2];
  puts("");
}
