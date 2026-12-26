// Vectors of one element of 16 bytes: long double and __int128. The hash is that of
// what gcc's program prints.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
static unsigned hash;
static void print(char *fmt, ...) {
  char buf[200];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  for (char *p = buf; *p; p++)
    hash = hash * 31 + *p;
}

typedef long double v __attribute__((vector_size(16)));
typedef __int128 q __attribute__((vector_size(16)));
typedef unsigned __int128 uq __attribute__((vector_size(16)));
void f(v *c, long double x) { c[0] *= x; }
v g(v a, v b) { return a + b * a - b / a; }
q h(q a, q b) { return ((a + b) * b - (a << 70)) ^ (a / b) ^ -(b >> 3) ^ (a < b) ^ ~a; }
static v G = {2.5L}; static q Q = {(__int128)5 << 80};
void pq(q x) { print("%llx %llx\n", (unsigned long long)(x[0] >> 64), (unsigned long long)x[0]); }
int main(void) { v a = {1.5L}; f(&a, 3);
  v b = g(a, a); a[0] += 1; print("%Lf %Lf %Lf\n", a[0], b[0], (-(a + G))[0]); 
 int i = 0; q x = {((__int128)7 << 64) + 9}, y = {123456789}; pq(h(x, y)); pq(Q); pq(x + 1); x[i] += 5; pq(x); uq z = (uq)x; z[0]++; pq((q)z); pq((q)(a == a));
  if (hash != 0x94e0d803) {
    printf("hash %#x\n", hash);
    return 1;
  }
  printf("OK\n");
  return 0;
}
