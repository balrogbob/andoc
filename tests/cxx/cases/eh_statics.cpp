#include "exceptions.h"

int g() {
  static N s(3);
  return s.id;
}
void f() { printf("%d\n", g()); }
int main() { sweep(f, 3); }
