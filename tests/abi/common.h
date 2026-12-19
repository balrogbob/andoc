// Shared helpers for the ABI cases. Each case is built twice from one source:
// the caller half (with main) and the callee half (-DABI_CALLEE, no main).
#ifndef ABI_COMMON_H
#define ABI_COMMON_H
#include <stdio.h>

// Prints n bytes of p in hex. Values are compared bit for bit, so
// floating point data is checked without arithmetic on it.
static void show_bytes(const char *tag, const void *p, int n) {
  const unsigned char *b = p;
  printf("%s:", tag);
  for (int i = 0; i < n; i++)
    printf(" %02x", b[i]);
  printf("\n");
}

// Significant bytes of a long double: binary128 uses all 16; x87 (x86_64)
// uses 10 and the rest is padding whose contents are unspecified.
#if defined(__x86_64__)
#define LDSZ 10
#else
#define LDSZ 16
#endif

// Fills n bytes of p with a deterministic pattern.
static void fill(void *p, int n, int seed) {
  unsigned char *b = p;
  for (int i = 0; i < n; i++)
    b[i] = (unsigned char)(seed * 31 + i * 17 + 3);
}

// dst ^= src over n bytes.
static void xor_bytes(void *dst, const void *src, int n) {
  unsigned char *d = dst;
  const unsigned char *s = src;
  for (int i = 0; i < n; i++)
    d[i] ^= s[i];
}
#endif
