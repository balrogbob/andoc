/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_malloc.c - malloc family over the process heap. Every block carries a
 * 16-byte header {base, size}: `base` is what the heap handed out (aligned
 * blocks start later), so free() works on any block, aligned or not. */
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "libc_internal.h"

typedef struct {
  void *base;
  size_t size;
} px_hdr;

static void *finish(void *base, size_t n) {
  px_hdr *h = base;
  h->base = base;
  h->size = n;
  return h + 1;
}

void *malloc(size_t n) {
  if (n > (size_t)PTRDIFF_MAX - 64) {
    errno = ENOMEM;
    return NULL;
  }
  void *b = __lc_sys_alloc(n + sizeof(px_hdr));
  if (!b) {
    errno = ENOMEM;
    return NULL;
  }
  return finish(b, n);
}

void free(void *p) {
  if (!p) return;
  px_hdr *h = (px_hdr *)p - 1;
  __lc_sys_free(h->base);
}
void cfree(void *p) { free(p); }

void *calloc(size_t a, size_t b) {
  size_t n;
  if (__builtin_mul_overflow(a, b, &n)) {
    errno = ENOMEM;
    return NULL;
  }
  void *p = malloc(n);
  if (p) memset(p, 0, n);
  return p;
}

void *realloc(void *p, size_t n) {
  if (!p) return malloc(n);
  px_hdr *h = (px_hdr *)p - 1;
  if (n == 0) {
    free(p);
    return NULL;
  }
  if (n > (size_t)PTRDIFF_MAX - 64) {
    errno = ENOMEM;
    return NULL;
  }
  if (h->base == (void *)h) {
    void *b = __lc_sys_realloc(h, n + sizeof(px_hdr));
    if (!b) {
      errno = ENOMEM;
      return NULL;
    }
    return finish(b, n);
  }
  void *q = malloc(n);
  if (!q) return NULL;
  memcpy(q, p, h->size < n ? h->size : n);
  free(p);
  return q;
}

void *reallocarray(void *p, size_t a, size_t b) {
  size_t n;
  if (__builtin_mul_overflow(a, b, &n)) {
    errno = ENOMEM;
    return NULL;
  }
  return realloc(p, n);
}

static void *aligned(size_t align, size_t n) {
  if (align <= 16) return malloc(n);
  if (n > (size_t)PTRDIFF_MAX - 64 - align) {
    errno = ENOMEM;
    return NULL;
  }
  char *b = __lc_sys_alloc(n + align + sizeof(px_hdr));
  if (!b) {
    errno = ENOMEM;
    return NULL;
  }
  uintptr_t a = ((uintptr_t)b + sizeof(px_hdr) + align - 1) & ~(uintptr_t)(align - 1);
  px_hdr *h = (px_hdr *)a - 1;
  h->base = b;
  h->size = n;
  return (void *)a;
}

int posix_memalign(void **out, size_t align, size_t n) {
  if (align < sizeof(void *) || (align & (align - 1))) return EINVAL;
  void *p = aligned(align, n);
  if (!p) return ENOMEM;
  *out = p;
  return 0;
}

void *aligned_alloc(size_t align, size_t n) {
  if (!align || (align & (align - 1))) {
    errno = EINVAL;
    return NULL;
  }
  return aligned(align, n);
}

void *memalign(size_t align, size_t n) {
  if (!align || (align & (align - 1))) {
    errno = EINVAL;
    return NULL;
  }
  return aligned(align, n);
}

void *valloc(size_t n) { return aligned(4096, n); }
void *pvalloc(size_t n) { return aligned(4096, (n + 4095) & ~(size_t)4095); }

size_t malloc_usable_size(void *p) { return p ? ((px_hdr *)p - 1)->size : 0; }

struct mallinfo mallinfo(void) {
  struct mallinfo m;
  memset(&m, 0, sizeof m);
  return m;
}
int malloc_trim(size_t pad) {
  (void)pad;
  return 0;
}
int mallopt(int param, int value) {
  (void)param;
  (void)value;
  return 1;
}
