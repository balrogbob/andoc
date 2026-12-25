#include <cstdio>
struct A {
  A(int i) { printf("%d\n", i); }
};
A a(3);
__attribute__((init_priority(300))) A b(2);
A c __attribute__((init_priority(200))) (1);
A d(4);
int main() {}
