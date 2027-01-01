// Masked values as indexes, and masks in general.
#include "test.h"
#define NI __attribute__((noinline))
static const int tab[1024] = {[0] = 5, [1] = 7, [15] = 9, [200] = 11, [255] = 13, [256] = 17, [1023] = 19};
static unsigned char wide[65536];
NI long idx8(int a, int b) { return tab[(a * b) & 255] + 1L; }
NI long idx10(int a, int b) { return tab[(a * b) & 1023]; }
NI long idx16(unsigned a) { return wide[(a >> 3) & 0xffff]; }
NI long ext(int a, int m) { long r = a & 255; r = r * 1000 + (a & 0xffff); r = r * 1000 + (a & 0x7fffffff); return r + (a & m); }
NI long neg(int a) { return (long)(a & -256) + (long)(a & (int)0x80000000); }
NI unsigned long uneg(int a) { return (unsigned)(a & -256); }
NI long both(int a) { int x = a & 255; a += 1000; return x + (long)x * a; }
NI int flag(int a) { int x = a & 0xff; if (!x) return 1; return x; }
NI int flag16(unsigned long a) { unsigned x = (unsigned)a & 0xffff; return x ? tab[x & 15] : -1; }
NI long loop(int k) { long n = 0; for (int i = 0; i < 3000; i++) n += tab[(i * k) & 255] + tab[(i ^ k) & 1023] * 3L; return n; }
NI int pressure(int a, int b, int c, int d, int e, int f) {
  int s = 0;
  for (int i = 0; i < 50; i++) {
    int x = (a + i) & 255, y = (b ^ i) & 255, z = (c * i) & 0xffff, w = (d - i) & 15, v = (e + i) & 255, u = (f ^ i) & 255;
    s += tab[x] * tab[y] + wide[z] + tab[w] + tab[v] * tab[u] + x * y - z * w + v * u;
    a = b + (x & y); b = c ^ z; c = d + w; d = e; e = f; f = s & 0xffff;
  }
  return s;
}
int main(void) {
  for (int i = 0; i < 65536; i++) wide[i] = i * 7;
  ASSERT(14, idx8(-1, 1));
  ASSERT(12, idx8(456, 1));
  ASSERT(19, idx10(-1, 1));
  ASSERT(17, idx10(16, 80));
  ASSERT((unsigned char)(0x1fff * 7), idx16(0xffff));
  ASSERT((unsigned char)(65535 * 7), idx16(0xffffffff));
  ASSERT(1, ext(-2, -1) == ((254L * 1000 + 65534) * 1000 + 0x7ffffffe) - 2);
  ASSERT(1, neg(-1) == -256 - 2147483648L);
  ASSERT(1, neg(0x7fffffff) == 0x7fffff00);
  ASSERT(1, uneg(-1) == 0xffffff00ul);
  ASSERT(1, both(-1) == 255 + 255L * 999);
  ASSERT(1, flag(0x100));
  ASSERT(44, flag(0xffffff2c));
  ASSERT(-1, flag16(0xffffffff0000ul));
  ASSERT(9, flag16(0xf0000000fful));
  ASSERT(1212, loop(37));
  ASSERT(-10097449, pressure(1, -2, 300, -4000, 50000, 6));
  printf("OK\n");
  return 0;
}
