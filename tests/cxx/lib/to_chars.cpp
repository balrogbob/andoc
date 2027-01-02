// Digits of many numbers: a hash for each kind of them. An argument shows the
// texts behind one of the hashes.
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
using F = std::chars_format;
static uint64_t h = 1469598103934665603ull;
static bool show;
static void add(const char *b, std::to_chars_result r, const char *what, long double v) {
  if (r.ec != std::errc()) {
    b = "TOO LARGE";
    r.ptr = (char *)b + 9;
  }
  for (const char *p = b; p != r.ptr; p++)
    h = (h ^ (unsigned char)*p) * 1099511628211ull;
  h *= 31;
  if (show)
    printf("%s %La %.*s\n", what, v, int(r.ptr - b), b);
}
template <class T> void one(T v, int p) {
  static char b[40000];
  char *e = b + sizeof b;
  add(b, std::to_chars(b, e, v), "short", v);
  add(b, std::to_chars(b, e, v, F::fixed), "short f", v);
  add(b, std::to_chars(b, e, v, F::scientific), "short e", v);
  add(b, std::to_chars(b, e, v, F::fixed, p), "f", v);
  add(b, std::to_chars(b, e, v, F::scientific, p), "e", v);
  add(b, std::to_chars(b, e, v, F::general, p), "g", v);
  add(b, std::to_chars(b, b + 12, v), "room", v);
  add(b, std::to_chars(b, b + 12, v, F::fixed, p), "room f", v);
}
int main(int c, char **a) {
  int block = c > 1 ? atoi(a[1]) : -1;
  std::mt19937_64 g(5);
  const int N = 100;
  for (int k = 0; k < 54; k++) {
    h = 1469598103934665603ull;
    show = k == block;
    for (int i = 0; i < N; i++) {
      uint64_t r = g();
      int p = int(g() % 24);
      if (g() % 50 == 0)
        p = int(g() % 1200);
      double d;
      float f;
      if (k < 15) {
        memcpy(&d, &r, 8);
        uint32_t q = uint32_t(r);
        memcpy(&f, &q, 4);
        if (k % 2)
          one(d, p);
        else
          one(f, p);
      } else if (k < 25)
        one(double(int64_t(r % 2000000) - 1000000) / 1000, p);
      else if (k < 30)
        one(double(int64_t(r % 20000) - 10000) / 32, p % 5); // ties
      else if (k < 35)
        one(std::ldexp(1.0, int(r % 2098) - 1074), p);
      else if (k < 40)
        one(std::ldexp(1.0f, int(r % 277) - 149), p);
      else if (k < 45)
        one(double(r), p);
      else if (k < 50) {
        uint64_t z = g() & 0x000fffffffffffff;
        z |= uint64_t(1023 + int(r % 140) - 70) << 52;
        memcpy(&d, &z, 8);
        one(d, p);
      } else if (k < 54) {
        uint64_t z = g() % 5000000;
        memcpy(&d, &z, 8);
        one(d, p);
        uint32_t y = uint32_t(z);
        memcpy(&f, &y, 4);
        one(f, p);
      }
    }
    printf("%d %016llx\n", k, (unsigned long long)h);
  }
}
