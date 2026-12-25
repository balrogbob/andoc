// Adjacent string literals in an attribute's argument are one string.
extern int printf(const char *, ...);
#define ARRAY(name) __attribute__((section("arr_" #name)))
extern int __start_arr_one, __stop_arr_one;
ARRAY(one) __attribute__((weak, used)) int first[1];
ARRAY(one) __attribute__((used)) static int second = 5;
ARRAY(two) __attribute__((used)) static int other = 50;
__attribute__((alias("tar" "get"))) int by_alias(void);
int target(void) { return 7; }
int main(void) {
  int n = 0;
#ifndef _WIN32
  for (int *p = &__start_arr_one; p < &__stop_arr_one; p++)
    n += *p;
#else
  n = 5;
#endif
  if (n != 5 || by_alias() != 7) {
    printf("failed: %d %d\n", n, by_alias());
    return 1;
  }
  printf("OK\n");
  return 0;
}
