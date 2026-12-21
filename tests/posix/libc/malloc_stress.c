/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <malloc.h>
static unsigned long long rs = 88172645463325252ull;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (unsigned)(rs >> 11); }
#define N 512
int main(void) {
  static unsigned char *p[N]; static size_t sz[N]; static unsigned char tag[N];
  long bad = 0;
  for (int it = 0; it < 200000; it++) {
    int i = rnd() % N;
    if (p[i]) {
      for (size_t k = 0; k < sz[i]; k += 1 + sz[i] / 8) if (p[i][k] != tag[i]) bad++;
      if (sz[i] && p[i][sz[i] - 1] != tag[i]) bad++;
    }
    int op = rnd() % 4; size_t n = (rnd() % 8 == 0) ? rnd() % 20000 : rnd() % 300;
    if (op == 0 || !p[i]) { free(p[i]); p[i] = malloc(n); sz[i] = n; tag[i] = rnd(); if (n && !p[i]) bad++; if (p[i]) memset(p[i], tag[i], n); if (((uintptr_t)p[i] & 15) && n) bad++; }
    else if (op == 1) { free(p[i]); p[i] = NULL; sz[i] = 0; }
    else if (op == 2) { n++; size_t keep = n < sz[i] ? n : sz[i]; unsigned char *q = realloc(p[i], n); if (n && !q) bad++; if (q) { for (size_t k = 0; k < keep; k++) if (q[k] != tag[i]) { bad++; break; } p[i] = q; sz[i] = n; memset(q, tag[i], n); } }
    else { free(p[i]); p[i] = calloc(n, 1); sz[i] = n; tag[i] = 0; for (size_t k = 0; k < n; k++) if (p[i][k]) { bad++; break; } }
  }
  for (int i = 0; i < N; i++) free(p[i]);
  printf("bad=%ld\n", bad);
  /* growth */
  { unsigned char *g = NULL; size_t n = 1; int ok = 1; for (int i = 0; i < 20; i++) { g = realloc(g, n); if (!g) { ok = 0; break; } memset(g + n / 2, 0x5a, n - n / 2); n *= 2; } printf("growth %d\n", ok); free(g); }
  /* alignment */
  { int ok = 1; for (size_t a = sizeof(void *); a <= 65536; a *= 2) for (size_t n = 1; n < 3000; n += 331) { void *m; if (posix_memalign(&m, a, n)) { ok = 0; continue; } if ((uintptr_t)m % a) ok = 0; memset(m, 1, n); free(m); }
    printf("memalign %d\n", ok);
    void *m = aligned_alloc(256, 1024); printf("aligned_alloc %d\n", ((uintptr_t)m & 255) == 0); free(m);
    m = memalign(4096, 10); printf("memalign %d\n", ((uintptr_t)m & 4095) == 0); free(m);
    printf("bad align rc=%d\n", posix_memalign(&m, 3, 10) == EINVAL); }
  { void *z = malloc(0); free(z); free(NULL); void *r = realloc(NULL, 10); printf("%d\n", r != NULL); r = realloc(r, 0); free(r); }
  { void *h = malloc((size_t)1 << 62); printf("huge %d %d\n", h == NULL, errno == ENOMEM); void *c = calloc((size_t)1 << 40, (size_t)1 << 40); printf("calloc ovf %d\n", c == NULL); }
  { void *big = malloc(100 << 20); printf("big %d\n", big != NULL); if (big) { memset(big, 7, 100 << 20); free(big); } }
  { char *s = malloc(100); printf("usable %d\n", malloc_usable_size(s) >= 100); free(s); }
  { void *r = reallocarray(NULL, 10, 10); printf("reallocarray %d\n", r != NULL); free(r); errno = 0; r = reallocarray(NULL, (size_t)1 << 62, 16); printf("%d %d\n", r == NULL, errno == ENOMEM); }
  printf("OK\n");
  return 0;
}
