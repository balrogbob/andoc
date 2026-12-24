#include "exceptions.h"

struct A {
  N a;
  N b;
  A(int i) try : a(i), b(i + 1) { N c(i + 2); } catch (int e) {
    printf("A handler %d\n", e);
  }
  ~A() try { N d(50); } catch (int e) {
    printf("never %d\n", e);
  }
};
int t(int k) try {
  N z(k);
  return z.id;
} catch (int e) {
  printf("t handler %d %d\n", e, k);
  return -1;
}
void f() {
  printf("%d\n", t(8));
  A a(1);
}
int main() { sweep(f, 4); }
