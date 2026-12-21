/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
int main(void) {
  int a, b, n; unsigned u; long l; long long ll; char s[64], c; double d; float f; short sh; char cs[8];
  printf("%d\n", sscanf("12 34", "%d %d", &a, &b)); printf("%d %d\n", a, b);
  printf("%d\n", sscanf("  -17abc", "%d%s", &a, s)); printf("%d [%s]\n", a, s);
  printf("%d\n", sscanf("0x1f 017 99", "%i %i %i", &a, &b, &n)); printf("%d %d %d\n", a, b, n);
  printf("%d\n", sscanf("ff 777", "%x %o", &u, &b)); printf("%u %d\n", u, b);
  printf("%d\n", sscanf("123456789012 -5", "%ld %lld", &l, &ll)); printf("%ld %lld\n", l, ll);
  printf("%d\n", sscanf("3.25 1e3 -0.5e-2", "%lf %f %lf", &d, &f, &d)); printf("%g %g\n", f, d);
  printf("%d\n", sscanf("abc def", "%3c%n", cs, &n)); printf("%.3s %d\n", cs, n);
  printf("%d\n", sscanf("hello world", "%5s", s)); printf("[%s]\n", s);
  printf("%d\n", sscanf("a-b-c", "%[a-c]-%[a-c]", s, cs)); printf("%s %s\n", s, cs);
  printf("%d\n", sscanf("abc123", "%[^0-9]%d", s, &a)); printf("%s %d\n", s, a);
  printf("%d\n", sscanf("x", "%d", &a));
  printf("%d\n", sscanf("", "%d", &a));
  printf("%d\n", sscanf("5 6", "%*d %d", &a)); printf("%d\n", a);
  printf("%d\n", sscanf("100%", "%d%%", &a)); printf("%d\n", a);
  printf("%d\n", sscanf("12345", "%2d%3d", &a, &b)); printf("%d %d\n", a, b);
  printf("%d\n", sscanf("1 2", "%hd %c", &sh, &c)); printf("%d [%c]\n", sh, c);
  printf("%d\n", sscanf("inf nan -inf", "%lf %lf %lf", &d, &d, &d)); printf("%g\n", d);
  printf("%d\n", sscanf("0x1.8p3", "%lf", &d)); printf("%g\n", d);
  printf("%d\n", sscanf("key=val", "%[^=]=%s", s, cs)); printf("%s %s\n", s, cs);
  { char *p; printf("%d\n", sscanf("dynamic str", "%ms", &p)); printf("%s\n", p); free(p); }
  { void *p; printf("%d\n", sscanf("0x1234", "%p", &p)); printf("%p\n", p); }
  printf("%d\n", sscanf("12 ", "%d %n", &a, &n)); printf("%d\n", n);
  { /* round trip of doubles through printf/scanf */
    double vals[] = {0.1, 1.0/3, 1e300, 5e-324, 123456789.125, -2.5e-10, 1.7976931348623157e308};
    for (int i = 0; i < 7; i++) { char t[64]; double r; snprintf(t, sizeof t, "%.17g", vals[i]); sscanf(t, "%lf", &r); printf("%s %d\n", t, r == vals[i]); } }
  { FILE *fp = tmpfile(); fprintf(fp, "10 20\nword 3.5\nlast"); rewind(fp);
    int x, y; fscanf(fp, "%d %d", &x, &y); char w[16]; double q; fscanf(fp, "%15s %lf", w, &q); char t[16]; int r = fscanf(fp, "%15s", t); int r2 = fscanf(fp, "%15s", t);
    printf("%d %d %s %g %d %s %d\n", x, y, w, q, r, t, r2); fclose(fp); }
  printf("OK\n");
  return 0;
}
