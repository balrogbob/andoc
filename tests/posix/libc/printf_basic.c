/* posix-test: compare-host */
#include <stdio.h>
#include <stddef.h>
#include <sys/types.h>
#include <string.h>
#include <float.h>
#include <math.h>
#include <limits.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdlib.h>
#include <wchar.h>
#include <locale.h>

int main(void) {
  setlocale(LC_ALL, "C.UTF-8");
  printf("%d %i %u %o %x %X\n", -42, 42, 42u, 42u, 255u, 255u);
  printf("[%5d] [%-5d] [%05d] [%+d] [% d] [%.3d] [%8.3d] [%-8.3d]\n", 42, 42, 42, 42, 42, 7, 7, 7);
  printf("[%#x] [%#X] [%#o] [%#o] [%#x]\n", 255, 255, 8, 0, 0);
  printf("[%.0d] [%.0d] [%5.0d] [%#.0o]\n", 0, 1, 0, 0);
  printf("%ld %lld %zd %jd %hd %hhd %td\n", LONG_MIN, LLONG_MIN, (ssize_t)-5, (intmax_t)7, (short)-3, (signed char)-4, (ptrdiff_t)9);
  printf("%lu %llu %zu %ju %hu %hhu\n", ULONG_MAX, ULLONG_MAX, (size_t)5, (uintmax_t)7, (unsigned short)65535, (unsigned char)255);
  printf("%hx %hhx %lx %llx\n", 0x12345, 0x1234, -1L, -1LL);
  printf("%c|%5c|%-5c|\n", 'a', 'b', 'c');
  printf("%s|%10s|%-10s|%.3s|%10.3s|%.0s|\n", "hello", "hello", "hello", "hello", "hello", "hello");
  printf("%s %.2s|\n", (char *)NULL, (char *)NULL);
  printf("%p %p\n", (void *)0, (void *)0x1234);
  printf("[%10p] [%-10p]\n", (void *)0, (void *)0x1234);
  printf("%%|%5%|\n");
  printf("%*d|%-*d|%.*f|%*.*f\n", 6, 12, 6, 12, 2, 3.14159, 10, 3, 2.71828);
  printf("%*d|\n", -6, 12);
  printf("%2$s %1$s %2$s\n", "a", "b");
  printf("%1$d %1$x %2$.3f\n", 255, 1.5);
  int n = 0;
  printf("abc%n def%hhn\n", &n, (signed char *)&n);
  printf("n=%d\n", n);
  printf("%f %f %f %f\n", 0.0, -0.0, 1.0, -1.5);
  printf("%e %E %g %G\n", 123456.789, 0.000123, 123456789.0, 0.0000123);
  printf("%.0f %.0f %.0f %.0f %.0f\n", 0.5, 1.5, 2.5, 3.5, 4.5);
  printf("%.1f %.1f %.1f\n", 0.05, 0.15, 0.25);
  printf("%.2f %.2f\n", 1.005, 2.675);
  printf("%10.3f|%-10.3f|%+.3f|%010.3f|% .3f\n", 3.14159, 3.14159, 3.14159, 3.14159, 3.14159);
  printf("%#.0f %#.0e %#g %#.3g\n", 3.0, 3.0, 3.0, 3.0);
  printf("%g %g %g %g %g %g\n", 100000.0, 1000000.0, 0.0001, 0.00001, 1e100, 1e-100);
  printf("%.10g %.17g %.17g %.17g\n", 0.1, 0.1, 1.0/3, 2.0/3);
  printf("%.20f\n", 0.1);
  printf("%.30e\n", 1.0/3);
  printf("%f\n", 1e300);
  printf("%f\n", DBL_MAX);
  printf("%e\n", DBL_MAX);
  printf("%g %g\n", DBL_MIN, 5e-324);
  printf("%.20g\n", 5e-324);
  printf("%.760f\n", 5e-324);
  printf("%f %e %g\n", 123456789.125, 123456789.125, 123456789.125);
  printf("%.0f %.0e\n", 1e23, 1e23);
  printf("%.30f\n", 1e23);
  printf("%a %a %a %a %a\n", 1.0, 0.5, 0.1, -3.75, 0.0);
  printf("%A %.3a %.0a %.1a %#a\n", 255.5, 1.99999, 1.5, 1.96875, 1.0);
  printf("%a %a\n", DBL_MIN, 5e-324);
  printf("%20a|%-20a|%020a\n", 1.5, 1.5, 1.5);
  double inf = INFINITY, nn = NAN;
  printf("%f %F %e %g %a %5.1f|%-6f|%06f|%+f\n", inf, -inf, inf, inf, inf, inf, inf, inf, inf);
  printf("%f %F %e %g %a %5.1f|%-6f|%06f\n", nn, nn, nn, nn, nn, nn, nn, nn);
  printf("%f %f\n", -nn, copysign(nn, -1.0));
  printf("%5.2s|%-5.2s|\n", "abcdef", "abcdef");
  printf("%ls|%lc|%5lc|%.2ls\n", L"w\u00e9ide\u4e2d", L'\u00e9', L'x', L"\u00e9\u00e9\u00e9");
  char buf[64];
  int r = snprintf(buf, sizeof buf, "%d-%s", 5, "x");
  printf("%d [%s]\n", r, buf);
  r = snprintf(buf, 5, "%s", "abcdefgh");
  printf("%d [%s]\n", r, buf);
  r = snprintf(NULL, 0, "%10d", 5);
  printf("%d\n", r);
  r = sprintf(buf, "%08.3f|%x", -3.14159, 48879);
  printf("%d [%s]\n", r, buf);
  char *as = NULL;
  r = asprintf(&as, "%s-%d", "as", 99);
  printf("%d [%s]\n", r, as);
  free(as);
  { int a = printf("xx"); int b = printf("\n"); printf("%d %d\n", a, b); }
  printf("%'d\n", 1234567);
  printf("%-+8d|%+-8d|\n", 5, 5);
  printf("%.3x|%#.3x|%#10.4x\n", 5, 5, 5);
  printf("%lld %llx\n", 9223372036854775807LL, 0xdeadbeefcafeLL);
  printf("%5s|%-5s|\n", "toolongstring", "toolongstring");
  printf("%.*s|\n", 3, "abcdef");
  printf("%.*s|\n", -1, "abcdef");
  printf("%e %e\n", 0.0, 1e-5);
  printf("%g %g %g\n", 0.0, 1e5, 123456.0);
  printf("%g %g\n", 1234567.0, 0.000099999);
  printf("%.3g %.3g %.3g\n", 99999.0, 999.5, 0.0009995);
  printf("%.0g %.1g\n", 0.5, 15.0);
  printf("%#g %#.0g\n", 0.5, 15.0);
  printf("%s\n", "end");
  printf("OK\n");
  return 0;
}
