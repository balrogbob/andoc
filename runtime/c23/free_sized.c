/* free_sized.c - free with the size (and alignment) of the allocation, which
 * the allocators under us do not need. */
#include "c23.h"

C23_EXTERN void free(void *);

void free_sized(void *ptr, size_t size) {
  (void)size;
  free(ptr);
}
void free_aligned_sized(void *ptr, size_t alignment, size_t size) {
  (void)alignment;
  (void)size;
  free(ptr);
}
