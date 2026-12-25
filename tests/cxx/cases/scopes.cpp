// What may be declared again, and `auto` with several variables.
#include <stdio.h>
struct S { S(int i) try { int j = i; printf("%d ", j); } catch (int j) { int k = j; (void)k; } };
int f(int i) { { int i = 5; (void)i; } for (int j = 0; j < 1; j++) { { int j = 7; i += j; } if (j == 0) { int j = 9; i += j; } } return i; }
int main() {
  int i = 1;
  while (i < 3) { int i = 40; printf("%d ", i); break; }
  do { int i = 41; printf("%d ", i); } while (0);
  for (int i = 0; i < 2; i++) for (int i = 5; i < 6; i++) { printf("%d ", i); }
  if (i) { int i = 42; printf("%d ", i); } else int i = 2;
  if (int i = 3) { for (int i = 8; i < 9; i++) printf("%d ", i); { int i = 4; printf("%d ", i); } }
  while (int i = 0) {}
  switch (i) { case 1: int i = 43; printf("%d ", i); }
  try { throw 5; } catch (int e) { { int e = 6; printf("%d ", e); } try { throw 7; } catch (int e) { printf("%d ", e); } }
  auto a = 1, *p = &a, &r = a; const auto c = 2, *q = &c; auto &&u = a, &w = r; auto l = [](int i) { { int i = 2; return i; } };
  *p += 5; printf("%d %d %d %d %d %d %d\n", a, r, c, *q, u, w, l(1) + f(1)); S s(3); printf("\n");
}
