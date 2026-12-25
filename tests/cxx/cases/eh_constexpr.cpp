#include <stdio.h>
constexpr int sq(int x) { return x < 0 ? throw "neg" : x * x; }
constexpr int cu(int x) {
  if (x < 0)
    throw x;
  return x * x * x;
}
static_assert(sq(3) == 9 && cu(2) == 8, "");
int arr[sq(2)];
int main(int c, char **) {
  printf("%zu\n", sizeof arr);
  try {
    sq(-c);
  } catch (const char *s) {
    puts(s);
  }
  try {
    cu(-c);
  } catch (int i) {
    printf("%d\n", i);
  }
}
