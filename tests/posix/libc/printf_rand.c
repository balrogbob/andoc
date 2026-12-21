/* posix-test: compare-host */
/* Random doubles through every float conversion (output must equal glibc's). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

static uint64_t st = 88172645463325252ull;
static uint64_t rnd(void) {
  st ^= st << 13;
  st ^= st >> 7;
  st ^= st << 17;
  return st;
}
static double from_bits(uint64_t b) {
  double d;
  memcpy(&d, &b, 8);
  return d;
}

int main(void) {
  static const char *fmts[] = {"%.17g", "%e", "%.0e", "%.3e", "%.20e", "%g", "%.12g", "%a", "%.5a", "%.0a"};
  for (int i = 0; i < 3000; i++) {
    uint64_t b = rnd();
    double d = from_bits(b);
    if (d != d) continue; /* nan payloads differ in sign printing only; covered elsewhere */
    for (size_t k = 0; k < sizeof fmts / sizeof fmts[0]; k++) {
      printf(fmts[k], d);
      putchar(' ');
    }
    putchar('\n');
  }
  /* moderate magnitudes through %f with many precisions */
  for (int i = 0; i < 3000; i++) {
    int e = (int)(rnd() % 80) - 40;
    double d = ((double)(rnd() >> 11) / 9007199254740992.0 + 0.001) * pow(10.0, e);
    if (rnd() & 1) d = -d;
    printf("%f %.0f %.1f %.3f %.10f %.25f %10.2f %-12.4f| %g %.3g\n", d, d, d, d, d, d, d, d, d, d);
  }
  /* exact halfway cases */
  for (int i = 0; i < 200; i++) {
    double d = (double)(rnd() % 100000) / 8.0; /* multiples of 1/8 are exact ties at some precision */
    printf("%.0f %.1f %.2f %.0e %.1e %.2g\n", d, d, d, d, d, d);
  }
  /* integers and powers */
  for (int e = -330; e <= 310; e += 7) {
    double d = pow(10.0, e);
    printf("%.0f|%g|%.17g|%e\n", d < 1e22 ? d : 0.0, d, d, d);
  }
  for (int e = -1074; e <= 1023; e += 53) {
    double d = ldexp(1.0, e);
    printf("%g %.17g %a\n", d, d, d);
  }
  printf("OK\n");
  return 0;
}
