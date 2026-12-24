// flags: -std=c++20
#include <stdio.h>
#define STR(x) #x
#define CAT(a, b) a##b
#if __cplusplus >= 201703L && defined(__cpp_constexpr)
#define V 17
#endif
#if true && not false
#define T1 1
#endif
struct Op {
  int value;
};
int test(int n) {
  static void *tab[] = {&&a, &&b};
  goto *tab[n];
a:
  return 1;
b:
  return 2;
}
int main() {
  printf("%s %d %d %d\n", STR(a and b), CAT(1, 2), V, T1);
  int class_ = 1, final = 2, override = 3;
  printf("%d %d %d\n", class_, final + override, test(1));
  int i = 10;
  i <<= 1, i |= 1;
  i = i >= 21 ? i : 0;
  printf("%d\n", i);
  struct {
    int a;
  } an = {3};
  printf("%d\n", an.a);
  int m[2][3] = {1, 2, 3, 4};
  printf("%d\n", m[1][0]);
  unsigned u = -1;
  printf("%d %d\n", u > 0, -1 < 1u);
  for (int i = 0, j = 5; i < j; i++, j--)
    printf("%d%d ", i, j);
  int i2(3), i3 = i2;
  {
    int i2 = 5;
    i3 += i2;
  }
  printf("%d\n", i3);
  int k;
  for (k = 0; k < 3; k++) {
    if (k == 1)
      goto next;
    printf("k%d ", k);
  next:;
  }
  printf("%zu\n", sizeof(struct Op));
}
