/* mm_malloc.h - _mm_malloc and _mm_free: memory with a chosen alignment. */
#ifndef _MM_MALLOC_H_INCLUDED
#define _MM_MALLOC_H_INCLUDED
#include <stdlib.h>

#ifdef _WIN32
#include <malloc.h>

static __inline void *_mm_malloc(size_t __size, size_t __align) { return _aligned_malloc(__size, __align); }
static __inline void _mm_free(void *__p) { _aligned_free(__p); }

#else
#ifndef __cplusplus
/* <stdlib.h> does not declare it with -std=c11. */
extern int posix_memalign(void **, size_t, size_t);
#endif

static __inline void *_mm_malloc(size_t __size, size_t __align) {
  void *__p;
  return posix_memalign(&__p, __align < sizeof(void *) ? sizeof(void *) : __align, __size) ? (void *)0 : __p;
}
static __inline void _mm_free(void *__p) { free(__p); }
#endif

#endif
