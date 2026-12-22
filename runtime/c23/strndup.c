/* strndup.c - for the C libraries without it (ucrt). */
#include "c23.h"

C23_EXTERN void *malloc(size_t);

char *strndup(const char *s, size_t n) {
  size_t len = 0;
  while (len < n && s[len])
    len++;
  char *p = malloc(len + 1);
  if (!p)
    return NULL;
  for (size_t i = 0; i < len; i++)
    p[i] = s[i];
  p[len] = 0;
  return p;
}
