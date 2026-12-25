#include <cstdio>
struct A {
  static const int &f() {
    static int x = 3;
    return x;
  }
  void AN(const int &(*p)() = 0) { printf("%d\n", p ? p() : -1); }
  void g(bool b) {
    AN(b ? &A::f : 0);
    AN(b ? A::f : nullptr);
  }
};
int main() {
  A().g(true);
  A().g(false);
}
