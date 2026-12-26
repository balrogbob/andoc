// Vectors: 16 bytes go by pointer and come back in xmm0, 8 bytes are integers.
// The cases are those of the other systems.
#include "common.h"

static void xor_bytes(void *dst, const void *src, int n) {
  for (int i = 0; i < n; i++)
    ((unsigned char *)dst)[i] ^= ((const unsigned char *)src)[i];
}
#include "../../abi/cases/vectors.c"
