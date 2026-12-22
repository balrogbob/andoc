/* memalignment.c - the largest power of two that divides an address. */
#include "c23.h"

size_t memalignment(const void *p) {
  uintptr_t a = (uintptr_t)p;
  return (size_t)(a & (0 - a));
}
