#include <stdio.h>
struct G {
  int *p;
  G(int *p) : p(p) {}
  ~G() { ++*p; }
};
struct L {
  L() { puts("lock"); }
  ~L() { puts("unlock"); }
  explicit operator bool() { return true; }
};
int f(int k, int *c) {
  G g(c);
  if (L l; k > 2)
    throw k;
  else if (L m{}) {
    if (k == 1)
      return 10;
  }
  while (L w{}) {
    if (k == 0)
      throw 'c';
    break;
  }
  return 20;
}
int main() {
  int c = 0;
  for (int k = 0; k < 4; k++)
    try {
      printf("%d\n", f(k, &c));
    } catch (char) {
      puts("char");
    } catch (int i) {
      printf("i%d\n", i);
    }
  printf("%d\n", c);
}
