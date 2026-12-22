/* aligned_alloc.c - for ucrt, whose aligned blocks free() cannot release. The
 * alignments supported are those that malloc gives; others fail, as C allows. */
#ifdef _WIN32
#include "c23.h"

C23_EXTERN void *malloc(size_t);

void *aligned_alloc(size_t alignment, size_t size) {
  if (alignment == 0 || alignment > 16 || (alignment & (alignment - 1))) {
    RT_ERRNO = RT_EINVAL;
    return NULL;
  }
  return malloc(size);
}
#endif
