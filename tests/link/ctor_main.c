// ctor_main.c - records the constructor order and prints it.
#include <stdio.h>
static int order[64], nord;
void ctor_order_log(int i) { if (nord < 64) order[nord++] = i; }
int main(void) {
  for (int i = 0; i < nord; i++)
    printf(i ? " %d" : "%d", order[i]);
  printf("\n");
  return 0;
}
