/* memset_explicit.c - a memset that is never removed as a dead store: the
 * call goes through a volatile pointer. */
#include "c23.h"

C23_EXTERN void *memset(void *, int, size_t);
static void *(*volatile set)(void *, int, size_t) = memset;

void *memset_explicit(void *s, int c, size_t n) { return set(s, c, n); }
