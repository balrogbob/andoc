// Storage that is used as one type and then as another (C11 6.5p6): what the
// optimizer must keep in order although the types differ.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define NI __attribute__((noinline))
// read as int, then the storage becomes a pointer / float / int64_t: legal (6.5)
NI int a(void *p, void *q) { int x = *(int *)p; *(void **)p = q; return x + 1; }
NI int b(void *p, float f, int y) { int x = *(int *)p; *(float *)p = f; return y - x; }
NI int c(void *p, int64_t l, int *arr) { int x = *(int *)p; *(int64_t *)p = l; return arr[x]; }
NI int cmp(void *p, double d, int y) { int x = *(int *)p; *(double *)p = d; return x < y; }
NI double d(void *p, int64_t l, double z) { double x = *(double *)p; *(int64_t *)p = l; return z * x; }
NI double cv(void *p, float f) { int x = *(int *)p; *(float *)p = f; return x; }
// loops: storage changes type in each round
struct node { struct node *next; };
NI int64_t pool(int n) { struct node *fr = 0; int64_t s = 0;
  for (int i = 0; i < 4; i++) { struct node *k = malloc(16); k->next = fr; fr = k; }
  for (int i = 0; i < n; i++) { int64_t *v = (int64_t *)fr; fr = fr->next; *v = i; int64_t w = *v * 3; s += w; struct node *k = (struct node *)v; k->next = fr; fr = k; }
  return s; }
NI int lp(void *p, int n) { int s = 0; for (int i = 0; i < n; i++) { *(int *)p = i; s += *(int *)p; *(float *)p = 1.5f; s += (int)*(float *)p; } return s; }
NI int inv(int *p, float *f, int n) { int s = 0; for (int i = 0; i < n; i++) { s += *p; f[i] = i; } return s; }
NI void *swp(void **x, int64_t *y) { void *t = *x; *y = 7; return t; }
// allocated storage via memcpy
NI unsigned mc(float f) { unsigned u; memcpy(&u, &f, 4); return u; }
NI int st(void *p) { *(int *)p = 1; *(float *)p = 2.0f; int r = *(float *)p == 2.0f; *(int *)p = 9; return r + *(int *)p; }
NI float two(void *p, void *q) { *(int *)p = 5; *(float *)q = 3.0f; return *(float *)q; }
NI int last(void *p, int k) { if (k) *(int *)p = 3; *(float *)p = 1; *(int *)p = 4; return 0; }
int main(void) { static char out[400]; char *o = out;
  union { double d; int64_t l; void *v; int i; float f; } *u = malloc(64); int arr[] = {10, 20, 30, 40}; float fs[8]; int seven = 7;
  u->i = 41; o += sprintf(o, "%d ", a(u, 0)); u->i = 3; o += sprintf(o, "%d ", b(u, 1.f, 10)); u->i = 2; o += sprintf(o, "%d ", c(u, 77, arr)); u->i = 5; o += sprintf(o, "%d ", cmp(u, 1e9, 6));
  u->d = 2.5; o += sprintf(o, "%g ", d(u, -1, 4)); u->i = 12; o += sprintf(o, "%g ", cv(u, 9.f)); o += sprintf(o, "%d %d %d ", (int)pool(100), lp(u, 10), inv(&seven, fs, 8));
  u->v = arr; o += sprintf(o, "%d ", swp((void **)u, (int64_t *)u) == arr); o += sprintf(o, "%x %d %g ", mc(1.f), st(u), two(u, u)); last(u, 1); o += sprintf(o, "%d\n", u->i); 
  if (strcmp(out, "42 7 30 1 10 12 14850 55 56 1 3f800000 10 3 4\n")) { printf("%sFAIL\n", out); return 1; }
  puts("OK"); return 0; }
