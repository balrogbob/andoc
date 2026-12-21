/* posix-test: compare-host */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <inttypes.h>
static int cmpi(const void *a, const void *b) { int x = *(const int *)a, y = *(const int *)b; return (x > y) - (x < y); }
int main(void) {
  char *e; long long v; unsigned long long u;
  const char *tests[] = {"123", "  -42xyz", "0x1F", "0X", "077", "9223372036854775807", "9223372036854775808", "-9223372036854775808", "-9223372036854775809", "", "+", "  ", "0b11", "1_0", NULL};
  int bases[] = {10, 0, 16, 8, 2, 36};
  for (int i = 0; tests[i]; i++) for (int j = 0; j < 6; j++) {
    errno = 0; v = strtoll(tests[i], &e, bases[j]);
    printf("%s b%d -> %lld rest=%d errno=%d\n", tests[i], bases[j], v, (int)(e - tests[i]), errno);
    errno = 0; u = strtoull(tests[i], &e, bases[j]);
    printf("  u %llu rest=%d errno=%d\n", u, (int)(e - tests[i]), errno);
  }
  errno = 0; { long x = (long)strtol("99999999999999999999", &e, 10); printf("%ld %d\n", x, errno); }
  errno = 0; { long x = (long)strtoul("-1", &e, 10); printf("%lu %d\n", x, errno); }
  errno = 0; { long x = (long)strtoul("18446744073709551616", &e, 10); printf("%lu %d\n", x, errno); }
  errno = 0; { long x = (long)strtol("1", &e, 1); printf("%ld %d\n", x, errno); }
  errno = 0; { long x = (long)strtol("1", &e, 37); printf("%ld %d\n", x, errno); }
  printf("%d %ld %lld %d\n", atoi("  17abc"), atol("-5"), atoll("123456789012"), atoi("x"));
  printf("%d %ld %lld %jd\n", abs(-5), labs(-6), llabs(-7), imaxabs(-8));
  { div_t d = div(-7, 2); ldiv_t l = ldiv(7, -2); lldiv_t ll = lldiv(-9, 4); printf("%d %d %ld %ld %lld %lld\n", d.quot, d.rem, l.quot, l.rem, ll.quot, ll.rem); }
  printf("%jd %ju\n", strtoimax("-77", 0, 10), strtoumax("77", 0, 10));
  { int a[1000]; srand(12345); for (int i = 0; i < 1000; i++) a[i] = rand() % 500; qsort(a, 1000, sizeof a[0], cmpi);
    int ok = 1; for (int i = 1; i < 1000; i++) if (a[i - 1] > a[i]) ok = 0; printf("sorted %d\n", ok);
    int k = a[500]; int *f = bsearch(&k, a, 1000, sizeof a[0], cmpi); printf("bsearch %d\n", f && *f == k);
    int nk = 1000; printf("bsearch miss %d\n", bsearch(&nk, a, 1000, sizeof a[0], cmpi) == NULL); }
  { int a[3] = {3, 1, 2}; qsort(a, 3, sizeof(int), cmpi); printf("%d%d%d\n", a[0], a[1], a[2]); qsort(a, 0, sizeof(int), cmpi); qsort(a, 1, sizeof(int), cmpi); }
  { char *s[] = {"pear", "apple", "fig", "banana"}; 
    for (int i = 0; i < 4; i++) for (int j = i + 1; j < 4; j++) if (strcmp(s[i], s[j]) > 0) { char *t = s[i]; s[i] = s[j]; s[j] = t; }
    for (int i = 0; i < 4; i++) printf("%s ", s[i]); printf("\n"); }
  srand(1); { int a=rand(),b=rand(),c=rand(); printf("%d %d %d\n",a,b,c); }
  srand(42); { int a=rand(),b=rand(),c=rand(); printf("%d %d %d\n",a,b,c); }
  srandom(7); { long a=random(),b=random(); printf("%ld %ld\n",a,b); }
  { unsigned s = 5; int a=rand_r(&s),b=rand_r(&s); printf("%d %d\n",a,b); }
  srand48(99); { long a=lrand48(),b=mrand48(),c=nrand48((unsigned short[]){1, 2, 3}); printf("%ld %ld %ld\n",a,b,c); }
  { srand48(3); double d = drand48(); printf("%.15f\n", d); }
  { char b1[64], b2[64]; gcvt(3.14159, 4, b1); gcvt(1e10, 4, b2); printf("%s %s\n", b1, b2); }
  printf("%s %s\n", getenv("PX_SURELY_UNSET") ? "set" : "unset", "x");
  { char *r = realpath(".", NULL); printf("%d\n", r != NULL); free(r); }
  printf("OK\n");
  return 0;
}
