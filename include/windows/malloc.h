/* malloc.h - ucrt's extended allocator. The aligned functions return memory
 * that only _aligned_free may release. */
#ifndef _ANDOC_WIN_MALLOC_H
#define _ANDOC_WIN_MALLOC_H

#include "_mscrt.h"
#include <stddef.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

void *_aligned_malloc(size_t size, size_t alignment);
void *_aligned_realloc(void *memblock, size_t size, size_t alignment);
void _aligned_free(void *memblock);
size_t _msize(void *memblock);

#ifdef __cplusplus
}
#endif

#define alloca(size) __builtin_alloca(size)

#endif
