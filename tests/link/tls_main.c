// tls_main.c - local-exec TLS in an executable (aarch64 test).
#include <stdio.h>
__thread int tv_le = 3;
extern int get_ie(void);
extern void set_ie(int);
int main(void) {
  tv_le = 4;
  set_ie(20);
  printf("%d %d\n", get_ie(), tv_le);
  return 0;
}
