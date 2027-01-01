// windows: skip <link.h> is about ELF
// Typedefs of vector types, for members that nobody uses, as in <link.h>.
#include <link.h>
typedef float V4 __attribute__((vector_size(16)));
typedef __attribute__((__vector_size__(8))) int V2;
struct S { char c; V4 v; char d; V2 w[3]; };
union U { V4 *p; double d; };
static_assert(sizeof(V4) == 16 && alignof(V4) == 16 && sizeof(struct S) == 64 && alignof(struct S) == 16 &&
              __builtin_offsetof(struct S, w) == 40 && alignof(V2[3]) == 8, "");
int main() {
  S a = {}, b;
  a.d = 7;
  b = a;
  return b.d == 7 && sizeof(*U().p) == 16 ? 0 : 1;
}
