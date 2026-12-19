// exe.c - PIE executable for the crt-linked test.
#include <stdio.h>

static int table[3] = {1, 2, 3};
int global_value = 40;

int main(void) {
  printf("exe = %d\n", table[2] + global_value + 0 * (int)sizeof(table));
  return 0;
}
