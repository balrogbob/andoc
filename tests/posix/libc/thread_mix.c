#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <errno.h>
#define T 8
static int bad[T]; static char res[T][64];
static void *work(void *arg) {
  long id = (long)arg; unsigned s = 12345 + id; void *p[64] = {0}; int n[64] = {0};
  for (int it = 0; it < 40000; it++) {
    s = s * 1103515245 + 12345; int i = (s >> 16) % 64; size_t sz = (s >> 8) % 2000 + 1;
    if (p[i]) { unsigned char *c = p[i]; for (int k = 0; k < n[i]; k += 7) if (c[k] != (unsigned char)id) bad[id]++; free(p[i]); }
    p[i] = malloc(sz); n[i] = sz; memset(p[i], (int)id, sz);
    if (it % 5000 == 0) { snprintf(res[id], 64, "t%ld %.3f %s", id, id * 1.5, "x"); errno = (int)id; if (errno != (int)id) bad[id]++; }
  }
  for (int i = 0; i < 64; i++) free(p[i]);
  FILE *f = tmpfile(); for (int i = 0; i < 100; i++) fprintf(f, "%ld-%d\n", id, i); fclose(f);
  return NULL;
}
int main(void) {
  pthread_t th[T];
  for (long i = 0; i < T; i++) pthread_create(&th[i], 0, work, (void *)i);
  for (int i = 0; i < T; i++) pthread_join(th[i], 0);
  int tot = 0; for (int i = 0; i < T; i++) tot += bad[i];
  printf("bad=%d\n", tot); for (int i = 0; i < T; i++) printf("%s\n", res[i]);
  printf("OK\n");
  return 0;
}
