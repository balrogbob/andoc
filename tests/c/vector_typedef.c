/* Typedefs of vector types, for members that nobody uses, as in <link.h>. */
#include "test.h"
#include <link.h>

typedef float V4 __attribute__((vector_size(16)));
typedef __attribute__((__vector_size__(8))) int V2;
struct S { char c; V4 v; char d; V2 w[3]; };
union U { V4 *p; double d; };
_Static_assert(sizeof(V4) == 16 && _Alignof(V4) == 16 && sizeof(struct S) == 64 && _Alignof(struct S) == 16 &&
               __builtin_offsetof(struct S, w) == 40 && _Alignof(V2[3]) == 8, "");

int main(void) {
  struct S a = {0}, b;
  a.d = 7;
  b = a;
  ASSERT(7, b.d);
  ASSERT(16, sizeof(*((union U *)0)->p));
  printf("OK\n");
  return 0;
}
