#include <stdio.h>
struct S {
  S() { puts("S"); }
  ~S() { puts("~S"); }
};
S a;
int f() {
  try {
    throw 1;
  } catch (int i) {
    return i;
  }
}
int x = f();
int &r = x;
int main() { printf("%d\n", r); }
