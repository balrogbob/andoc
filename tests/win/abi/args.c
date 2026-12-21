// Scalar arguments of every type, 0 to 10 of them, with integer and floating
// values mixed in every position (the slot decides the register, not the
// count of each kind), and scalar results of every type.
#include "common.h"

#ifdef ABI_CALLEE
int f0(void) { return 42; }
signed char fc(signed char a, unsigned char b) { printf("fc %d %d\n", a, b); return (signed char)(a - b); }
unsigned char fuc(int a) { return (unsigned char)(a * 3); }
short fs(short a, unsigned short b, short c) { printf("fs %d %u %d\n", a, b, c); return (short)(a + c); }
unsigned short fus(unsigned short a) { return (unsigned short)(a ^ 0xF0F0); }
int fi4(int a, int b, int c, int d) { printf("fi4 %d %d %d %d\n", a, b, c, d); return a - b + c - d; }
unsigned fu(unsigned a) { return a * 7u; }
i64 fll(i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
  printf("fll %lld %lld %lld %lld %lld %lld\n", a, b, c, d, e, f);
  return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f;
}
u64 full(u64 a) { return a * 3 + 1; }
float ff(float a, float b) { printf("ff %.9g %.9g\n", a, b); return a * b; }
double fd(double a, double b, double c, double d, double e, double f) {
  printf("fd %.17g %.17g %.17g %.17g %.17g %.17g\n", a, b, c, d, e, f);
  return a - b + c - d + e - f;
}
// Mixed positions: an int in slot 2 goes in r8 even after two doubles.
double mix1(double a, double b, int c, float d) {
  printf("mix1 %.17g %.17g %d %.9g\n", a, b, c, d);
  return a + b + c + d;
}
int mix2(int a, double b, int c, double d, int e, double f, char g, float h, short i, void *p) {
  printf("mix2 %d %.17g %d %.17g %d %.17g %d %.9g %d %d\n", a, b, c, d, e, f, g, h, i, p != 0);
  return a + c + e + g + i;
}
float mix3(float a, i64 b, float c, i64 d, float e, i64 f, float g) {
  printf("mix3 %.9g %lld %.9g %lld %.9g %lld %.9g\n", a, b, c, d, e, f, g);
  return a + c + e + g;
}
const char *fp(const char *s, int k) { return s + k; }
i64 many(int a, i64 b, double c, float d, char e, unsigned short f, double g, i64 h, float i, int j) {
  printf("many %d %lld %.17g %.9g %d %u %.17g %lld %.9g %d\n", a, b, c, d, e, f, g, h, i, j);
  return a + b + e + f + h + j;
}
_Bool fb(_Bool a, int b) { return a && b; }
// long is 4 bytes (LLP64); the l builtins work on 32 bits.
long flong(long a, unsigned long b, long c, double d, long e) {
  printf("flong %ld %lu %ld %.17g %ld %d\n", a, b, c, d, e, (int)sizeof(long));
  return a + (long)b + c + e;
}
int fbits(unsigned long a, unsigned long long b) {
  return __builtin_clzl(a) * 1000000 + __builtin_ctzl(a) * 10000 + __builtin_popcountl(a) * 100 +
         __builtin_clzll(b) + __builtin_popcountll(b);
}
#else
int f0(void);
signed char fc(signed char, unsigned char);
unsigned char fuc(int);
short fs(short, unsigned short, short);
unsigned short fus(unsigned short);
int fi4(int, int, int, int);
unsigned fu(unsigned);
i64 fll(i64, i64, i64, i64, i64, i64);
u64 full(u64);
float ff(float, float);
double fd(double, double, double, double, double, double);
double mix1(double, double, int, float);
int mix2(int, double, int, double, int, double, char, float, short, void *);
float mix3(float, i64, float, i64, float, i64, float);
const char *fp(const char *, int);
i64 many(int, i64, double, float, char, unsigned short, double, i64, float, int);
_Bool fb(_Bool, int);
long flong(long, unsigned long, long, double, long);
int fbits(unsigned long, unsigned long long);

int main(void) {
  printf("f0 %d\n", f0());
  printf("fc %d\n", fc(-100, 200));
  printf("fuc %d\n", fuc(200));
  printf("fs %d\n", fs(-30000, 65000, 1234));
  printf("fus %u\n", fus(0x1234));
  printf("fi4 %d\n", fi4(1, -2, 3, -4));
  printf("fu %u\n", fu(0x40000000u));
  printf("fll %lld\n", fll(1, -2, 3000000000000ll, -4, 5, 6));
  printf("full %llu\n", full(0xF000000000000000ull));
  printf("ff %.9g\n", ff(1.5f, -2.25f));
  printf("fd %.17g\n", fd(0.1, 0.2, 0.3, 0.4, 0.5, 0.6));
  printf("mix1 %.17g\n", mix1(1.25, 2.5, -7, 3.75f));
  int x = 0;
  printf("mix2 %d\n", mix2(1, 2.5, 3, 4.5, 5, 6.5, 7, 8.5f, -9, &x));
  printf("mix3 %.9g\n", mix3(1.5f, -2, 3.5f, 4000000000ll, 5.5f, -6, 7.5f));
  printf("fp %s\n", fp("hello", 2));
  printf("many %lld\n", many(1, -2, 3.5, 4.5f, 'e', 60000, -7.25, 1ll << 40, 9.5f, -10));
  printf("fb %d %d\n", fb(1, 2), fb(0, 3));
  printf("flong %ld\n", flong(-2000000000l, 4000000000ul, 7, 0.5, -1));
  printf("fbits %d %d\n", fbits(0x00F0F000ul, 0x0000F00000000001ull), fbits(1ul, ~0ull));
  return 0;
}
#endif
