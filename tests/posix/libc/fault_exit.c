/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <setjmp.h>
#include <assert.h>
#include <string.h>
static sigjmp_buf jb;
static void onsegv(int s) { siglongjmp(jb, s); }
static void a1(void) {}
static void a2(void) {}
int main(void) {
  signal(SIGSEGV, onsegv);
  volatile int *vp = (volatile int *)8; int r = sigsetjmp(jb, 1);
  if (r == 0) { *vp = 1; printf("not reached\n"); } else printf("segv caught %d\n", r);
  r = sigsetjmp(jb, 1);
  if (r == 0) { int x = *vp; (void)x; printf("not reached\n"); } else printf("segv caught again %d\n", r);
  assert(1 == 1);
  atexit(a1); atexit(a2);
  printf("OK\n");
  fflush(stdout);
  exit(0);
}
