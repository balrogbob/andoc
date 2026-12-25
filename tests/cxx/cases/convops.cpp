// flags: -std=c++20
#include <stdio.h>
struct S {
  operator int() { return 1; }
  operator double() const { return 2.5; }
  explicit operator bool() const { return true; }
};
int main() {
  S s;
  const S c;
  int i = s;
  double d = c;
  int j = c;
  long l = (long)s;
  if (s && !(!c))
    printf("%d %g %d %ld\n", i, d, j, l);
  float f = static_cast<float>(c);
  printf("%g %d\n", f, s + 1 == 2);
  while (s)
    break;
  bool b(s);
  printf("%d %d\n", b, s ? 3 : 4);
}
