/* bionic.c - C11 functions that Bionic has only from API level 28 or 29:
 * aligned_alloc and timespec_get. */
#ifdef __ANDROID__
#include "c23.h"

struct timespec { __INT64_TYPE__ tv_sec; long tv_nsec; };
C23_EXTERN int clock_gettime(int, struct timespec *);
C23_EXTERN int posix_memalign(void **, size_t, size_t);

void *aligned_alloc(size_t alignment, size_t size) {
  void *p;
  if (alignment < sizeof(void *) && alignment && !(alignment & (alignment - 1)))
    alignment = sizeof(void *);
  int err = posix_memalign(&p, alignment, size);
  if (err) {
    RT_ERRNO = err;
    return NULL;
  }
  return p;
}

int timespec_get(struct timespec *ts, int base) {
  return base == 1 && clock_gettime(0, ts) == 0 ? base : 0;
}
#endif
