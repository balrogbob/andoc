// main.c - host program for the shared library test.
#include <stdio.h>

int lib_run(void);

int main(void) {
  printf("lib_run = %d\n", lib_run());
  return 0;
}
