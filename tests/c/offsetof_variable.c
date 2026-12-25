/* offsetof(T, member[i]) with an index that is not constant, as GCC takes it. */
#include "test.h"

struct In { short s; int v[3]; };
struct Flex { long n; struct In in[2]; void *aux[]; };
#define OFF(t, m) __builtin_offsetof(t, m)

static int calls;
static int next(void) { return ++calls; }

int main(void) {
  volatile int n = 5;
  ASSERT(1, OFF(struct Flex, aux[n]) == OFF(struct Flex, aux) + 5 * sizeof(void *));
  ASSERT(1, OFF(struct Flex, in[n - 4].v[n]) == OFF(struct Flex, in[1].v[0]) + 5 * sizeof(int));
  ASSERT(1, OFF(struct Flex, aux[next()]) == OFF(struct Flex, aux) + sizeof(void *));
  ASSERT(1, calls);
  n = -1;
  ASSERT(1, OFF(struct Flex, in[1].v[n]) == OFF(struct Flex, in[1].v) - sizeof(int));
  static int fixed[OFF(struct Flex, in[1].v[2])];
  ASSERT(36, sizeof(fixed) / sizeof(int));
  printf("OK\n");
  return 0;
}
