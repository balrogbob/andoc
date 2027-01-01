// __attribute__((ms_struct)) and gcc_struct choose the layout of bit-fields,
// on x86_64. tests/win/bitfield_check.sh has the details of both.
#include <stddef.h>
#include <string.h>
#include "test.h"

#ifdef __x86_64__
struct __attribute__((ms_struct)) M { int f : 4; char buf[10]; };
struct G { int f : 4; char buf[10]; } __attribute__((gcc_struct));
struct N { char c : 3; int i : 5; short s : 2; } __attribute__((ms_struct));
_Static_assert(sizeof(struct M) == 16 && offsetof(struct M, buf) == 4, "");
_Static_assert(sizeof(struct G) == 12 && offsetof(struct G, buf) == 1, "");
_Static_assert(sizeof(struct N) == 12, "");

struct N n = {1, 2, 1};

struct N pass(struct N a) {
  a.i++;
  return a;
}
#endif

int main(void) {
#ifdef __x86_64__
  unsigned char b[sizeof n];
  memcpy(b, &n, sizeof n);
  ASSERT(1, b[0]);
  ASSERT(2, b[4]);
  ASSERT(1, b[8]);
  struct N r = pass(n);
  ASSERT(1, r.c);
  ASSERT(3, r.i);
  ASSERT(1, r.s);
#endif
  printf("OK\n");
  return 0;
}
