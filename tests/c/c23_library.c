/* The library side of C23: what <string.h>, <stdlib.h>, <stdio.h>, <wchar.h>,
 * <inttypes.h>, <time.h>, <uchar.h>, <fenv.h>, <math.h>, <tgmath.h> and
 * <assert.h> have since C23, whether the C library or andoc's runtime library
 * provides it. Also run for both Windows targets (tests/win/c23_check.sh,
 * tests/posix/libc/c23_library.c), so it only needs a hosted C library. */
#include <assert.h>
#include <errno.h>
#include <fenv.h>
#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <stdalign.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbit.h>
#include <stdbool.h>
#include <stdckdint.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <uchar.h>
#include <wchar.h>
#include <tgmath.h>

static int failures;
#define CHECK(...) \
  ((__VA_ARGS__) ? (void)0 : (void)(printf("%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__), failures++))
#define IS(e, T) _Generic(&(typeof(e)){0}, T *: 1, default: 0)

static_assert(__STDC_VERSION_STDDEF_H__ >= 202311 && __STDC_VERSION_STDINT_H__ >= 202311 &&
              __STDC_VERSION_LIMITS_H__ >= 202311 && __STDC_VERSION_FLOAT_H__ >= 202311 &&
              __STDC_VERSION_STDARG_H__ >= 202311 && __STDC_VERSION_STDATOMIC_H__ >= 202311 &&
              __STDC_VERSION_STDBIT_H__ >= 202311 && __STDC_VERSION_STDCKDINT_H__ >= 202311 &&
              __STDC_VERSION_STRING_H__ >= 202311 && __STDC_VERSION_STDLIB_H__ >= 202311 &&
              __STDC_VERSION_STDIO_H__ >= 202311 && __STDC_VERSION_TIME_H__ >= 202311 &&
              __STDC_VERSION_UCHAR_H__ >= 202311 && __STDC_VERSION_WCHAR_H__ >= 202311 &&
              __STDC_VERSION_FENV_H__ >= 202311 && __STDC_VERSION_MATH_H__ >= 202311 &&
              __STDC_VERSION_TGMATH_H__ >= 202311 && __STDC_VERSION_INTTYPES_H__ >= 202311);

/* ---- headers ---- */

#define W(T, w) static_assert(sizeof(T) * CHAR_BIT == (w))
W(char, CHAR_WIDTH); W(signed char, SCHAR_WIDTH); W(unsigned char, UCHAR_WIDTH);
W(short, SHRT_WIDTH); W(int, INT_WIDTH); W(unsigned, UINT_WIDTH); W(long, LONG_WIDTH);
W(unsigned long, ULONG_WIDTH); W(long long, LLONG_WIDTH);
W(int8_t, INT8_WIDTH); W(uint16_t, UINT16_WIDTH); W(int32_t, INT32_WIDTH); W(uint64_t, UINT64_WIDTH);
W(int_least16_t, INT_LEAST16_WIDTH); W(int_fast8_t, INT_FAST8_WIDTH);
W(int_fast16_t, INT_FAST16_WIDTH); W(uint_fast32_t, UINT_FAST32_WIDTH);
W(int_fast64_t, INT_FAST64_WIDTH); W(intptr_t, INTPTR_WIDTH); W(uintmax_t, UINTMAX_WIDTH);
W(ptrdiff_t, PTRDIFF_WIDTH); W(size_t, SIZE_WIDTH); W(wchar_t, WCHAR_WIDTH); W(wint_t, WINT_WIDTH);
static_assert(BOOL_WIDTH == 1 && BOOL_MAX == 1 && BITINT_MAXWIDTH >= ULLONG_WIDTH);
static_assert(IS(nullptr, nullptr_t));
#if defined(ATOMIC_VAR_INIT) || defined(alignas) || defined(bool) || defined(static_assert)
#error "a macro that C23 does not have"
#endif

static int first_of(...) {
  va_list ap;
  va_start(ap);
  int r = va_arg(ap, int);
  va_end(ap);
  return r;
}

[[maybe_unused]] static int sign(int x) {
  if (x < 0) return -1;
  if (x >= 0) return 1;
  unreachable();
}

static void test_headers(void) {
  CHECK(first_of(7, 8) == 7);
  CHECK(sign(-4) == -1);
  int r;
  CHECK(ckd_add(&r, INT_MAX, 1) && r == INT_MIN);
  CHECK(!ckd_mul(&r, 6, 7) && r == 42);
  CHECK(stdc_count_ones(0xf0u) == 4 && stdc_bit_ceil(5u) == 8);
  atomic_flag f = ATOMIC_FLAG_INIT;
  bool (*tas)(volatile atomic_flag *) = &atomic_flag_test_and_set;
  CHECK(!tas(&f) && tas(&f));
  (atomic_flag_clear)(&f);
  CHECK(!atomic_flag_test_and_set(&f));
  atomic_char8_t c8 = 5;
  CHECK(atomic_fetch_add(&c8, 1) == 5 && c8 == 6);
  assert((struct { int a, b; }){1, 2}.b == 2);
}
#undef assert

/* ---- string.h, stdlib.h, wchar.h ---- */

static int compare(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int calls;
static void once(void) { calls++; }

static void test_strings(void) {
  char buf[8] = "abcdefg";
  const char *cs = "hello";
  CHECK(memset_explicit(buf, 0, 4) == buf && buf[0] == 0 && buf[3] == 0 && buf[4] == 'e');
  CHECK(memccpy(buf, "xyz", 'y', 4) == buf + 2 && memccpy(buf, "xy", 'q', 2) == nullptr);
  char *d = strdup("copy"), *n = strndup("copying", 4), *s = strndup("ab", 9);
  CHECK(!strcmp(d, n) && !strcmp(s, "ab"));
  free(d);
  free(n);
  free(s);

  CHECK(IS(strchr(cs, 'l'), const char *) && IS(strchr(buf, 'l'), char *));
  CHECK(IS(strrchr(cs, 'l'), const char *) && IS(strpbrk(buf, "l"), char *));
  CHECK(IS(strstr(cs, "l"), const char *) && IS(strstr((char *)cs, "l"), char *));
  CHECK(IS(memchr(cs, 'l', 5), const void *) && IS(memchr(buf, 'l', 5), void *));
  CHECK(IS(strchr("literal", 'l'), char *) && IS((strchr)(cs, 'l'), char *));
  CHECK(strchr(cs, 'l') == cs + 2 && strrchr(cs, 'l') == cs + 3 && !strstr(cs, "lx"));
  const wchar_t *cw = L"wide";
  wchar_t w[] = L"wide";
  CHECK(IS(wcschr(cw, L'd'), const wchar_t *) && IS(wcschr(w, L'd'), wchar_t *));
  CHECK(IS(wmemchr(cw, L'd', 4), const wchar_t *) && wcsstr(w, L"de") == w + 2);
  static const int sorted[] = {1, 3, 5, 7};
  int key = 5, some[] = {1, 5};
  CHECK(IS(bsearch(&key, sorted, 4, sizeof key, compare), const void *));
  CHECK(IS(bsearch(&key, some, 2, sizeof key, compare), void *));
  CHECK(bsearch(&key, sorted, 4, sizeof key, compare) == sorted + 2);
}

static void test_stdlib(void) {
  void *p = malloc(10);
  free_sized(p, 10);
  free_sized(nullptr, 0);
  p = aligned_alloc(16, 32);
  CHECK(p && memalignment(p) >= 16);
  free_aligned_sized(p, 16, 32);
  CHECK(memalignment(nullptr) == 0 && memalignment((void *)24) == 8);
  static once_flag flag = ONCE_FLAG_INIT;
  call_once(&flag, once);
  call_once(&flag, once);
  CHECK(calls == 1);

  char *end;
  const char *t = "  -0b1012";
  CHECK(strtol(t, &end, 0) == -5 && end == t + 8);
  CHECK(strtoul("0B11", nullptr, 2) == 3 && strtoull("0b", &end, 0) == 0 && *end == 'b');
  CHECK(strtol("0b1", &end, 10) == 0 && *end == 'b' && strtol("0x1f", nullptr, 0) == 31);
  CHECK(strtoll("0b1", &end, 16) == 0xb1 && strtol("101", nullptr, 2) == 5);
  errno = 0;
  CHECK(strtoll("0b1000000000000000000000000000000000000000000000000000000000000000", nullptr, 0) ==
        LLONG_MAX && errno == ERANGE);
  errno = 0;
  CHECK(strtoll("-0b1000000000000000000000000000000000000000000000000000000000000000", nullptr, 0) ==
        LLONG_MIN && errno == 0);
  CHECK(strtoimax("0b110", nullptr, 0) == 6 && wcstol(L" +0b111z", nullptr, 0) == 7);
  CHECK(wcstoull(L"0b10", nullptr, 2) == 2 && wcstoumax(L"0b1", nullptr, 0) == 1);

  char b[40];
  CHECK(strfromd(b, sizeof b, "%.3f", 2.5) == 5 && !strcmp(b, "2.500"));
  CHECK(strfromf(b, sizeof b, "%g", 0.5f) == 3 && !strcmp(b, "0.5"));
  CHECK(strfroml(b, 3, "%.2e", 1.0L) == 8 && !strcmp(b, "1."));
}

/* ---- stdio.h ---- */

static bool prints(const char *want, const char *format, ...) {
  char buf[200], small[6];
  va_list ap, aq;
  va_start(ap);
  va_copy(aq, ap);
  int n = vsnprintf(buf, sizeof buf, format, ap);
  int m = vsnprintf(small, sizeof small, format, aq);
  va_end(aq);
  va_end(ap);
  bool ok = n == (int)strlen(want) && !strcmp(buf, want) && m == n && !strncmp(small, want, 5);
  if (!ok)
    printf("\"%s\" gives \"%s\" (%d, %d), not \"%s\"\n", format, buf, n, m, want);
  return ok;
}

static void test_printf(void) {
  CHECK(prints("101 0b101 0B101 0", "%b %#b %#B %#b", 5, 5, 5, 0));
  CHECK(prints("|00000101|     101|101     |", "|%08b|%8b|%-8b|", 5, 5, 5));
  CHECK(prints("|0b000101|   0b101|0b101   |", "|%#08b|%#8b|%-#8b|", 5, 5, 5));
  CHECK(prints("|  00101||", "|%7.5b|%.0b|", 5, 0));
  CHECK(prints("|  00101|101  |", "|%*.*b|%*b|", 7, 5, 5, -5, 5));
  CHECK(prints("11111111 1111111111111111", "%hhb %hb", -1, -1));
  CHECK(prints("1000000000000000000000000000000000000000000000000000000000000000", "%llb", 1ULL << 63));
  CHECK(prints("-1 255 -2 65535 -3 -4", "%w8d %w8u %w16d %w16u %w32d %w64d", -1, 255, -2, 65535, -3,
               (int64_t)-4));
  CHECK(prints("ff 1010 7", "%w64x %w8b %wf64d", (uint64_t)255, 10, (int_fast64_t)7));
  CHECK(prints("-8 -9", "%wf16d %wf32d", (int_fast16_t)-8, (int_fast32_t)-9));
  /* with the other conversions in the same format */
  CHECK(prints("a% x 1.50   -7 101 str c 0x1.0p+0 12345678901", "a%% %s %.2f %4d %b %.3s %c %.1a %lld", "x",
               1.5, -7, 5, "string", 'c', 1.0, 12345678901LL));
  CHECK(prints("2.5 10 00042 +3", "%Lg %b %05d %+d", 2.5L, 2, 42, 3));
  CHECK(prints("11 101 1000", "%" PRIb8 " %" PRIbMAX " %" PRIbFAST16, 3, (uintmax_t)5, (uint_fast16_t)8));
  wchar_t w[40];
  CHECK(swprintf(w, 40, L"%#b|%5b|%ls|%w64d", 5, 2, L"wide", (int64_t)-1) == 19 &&
        !wcscmp(w, L"0b101|   10|wide|-1"));
}

static void test_scanf(void) {
  int a = 0, b = 0, n = 0;
  long long q = 0;
  CHECK(sscanf("0b101 0x1f -017", "%i%i%n%lli", &a, &b, &n, &q) == 3 && a == 5 && b == 31 && n == 10 &&
        q == -15);
  unsigned u = 0;
  CHECK(sscanf("1011 0b11", "%b %b", &u, (unsigned *)&a) == 2 && u == 11 && a == 3);
  CHECK(sscanf("10110", "%3b%b", &u, (unsigned *)&a) == 2 && u == 5 && a == 2);
  int8_t w8 = 0;
  int64_t w64 = 0;
  uint16_t w16[2] = {0, 7};
  CHECK(sscanf("-5 -6 9", "%w8d%w64d%w16u", &w8, &w64, &w16[0]) == 3 && w8 == -5 && w64 == -6 &&
        w16[0] == 9 && w16[1] == 7);
  char s[8] = "", set[8] = "";
  double d = 0;
  CHECK(sscanf("x:42 word 2.5 abcz", "x:%i %7s %lf %7[a-c]", &a, s, &d, set) == 4 && a == 42 &&
        !strcmp(s, "word") && d == 2.5 && !strcmp(set, "abc"));
  CHECK(sscanf("", "%i", &a) == EOF && sscanf("z", "%i", &a) == 0 && sscanf("1 z", "%i%i", &a, &b) == 1);
  CHECK(sscanf("0b1 5", "%*i%i", &a) == 1 && a == 5);
  CHECK(swscanf(L"0b11 11", L"%i %b", &a, &u) == 2 && a == 3 && u == 3);
  FILE *f = tmpfile();
  if (f) {
    fprintf(f, "%#b;%d", 9, 10);
    rewind(f);
    CHECK(fscanf(f, "%i;%i", &a, &b) == 2 && a == 9 && b == 10);
    fclose(f);
  }
}

/* ---- time.h, uchar.h, fenv.h ---- */

static void test_time(void) {
  time_t t = 951782400;    /* 2000-02-29 */
  struct tm tm, lt;
  CHECK(gmtime_r(&t, &tm) == &tm && tm.tm_year == 100 && tm.tm_mon == 1 && tm.tm_mday == 29);
  CHECK(timegm(&tm) == t);
  CHECK(localtime_r(&t, &lt) == &lt);
  tm = (struct tm){.tm_year = 100, .tm_mon = 13, .tm_mday = 1};
  CHECK(timegm(&tm) == 980985600 && tm.tm_mon == 1 && tm.tm_year == 101);
  struct timespec ts = {-1, -1};
  CHECK(timespec_get(&ts, TIME_UTC) == TIME_UTC && ts.tv_sec > 1700000000);
  CHECK(timespec_getres(&ts, TIME_UTC) == TIME_UTC && ts.tv_sec == 0 && ts.tv_nsec > 0);
  CHECK(timespec_getres(nullptr, TIME_UTC) == TIME_UTC && timespec_getres(&ts, 12345) == 0);
}

static void test_char8(void) {
  static_assert(IS(u8'a', char8_t) && IS(u8""[0], char8_t));
  mbstate_t st = {0};
  char8_t c = 0;
  char out[8];
  CHECK(mbrtoc8(&c, "A", 1, &st) == 1 && c == 'A');
  CHECK(mbrtoc8(&c, "", 1, &st) == 0 && c == 0 && mbsinit(&st));
  CHECK(c8rtomb(out, u8'x', &st) == 1 && out[0] == 'x' && c8rtomb(nullptr, 0, &st) == 1);
#if defined(__ANDOC_WINDOWS__) || defined(__ANDROID__)
  static const char8_t u[] = u8"\U0001F600";
  CHECK(mbrtoc8(&c, (const char *)u, 2, &st) == (size_t)-2 && !mbsinit(&st));
  CHECK(mbrtoc8(&c, (const char *)u + 2, 2, &st) == 2 && c == u[0]);
  for (int i = 1; i < 4; i++)
    CHECK(mbrtoc8(&c, "", 0, &st) == (size_t)-3 && c == u[i]);
  CHECK(mbsinit(&st));
  for (int i = 0; i < 4; i++)
    CHECK(c8rtomb(out, u[i], &st) == (i == 3 ? 4 : 0));
  CHECK(!memcmp(out, u, 4) && mbsinit(&st));
  errno = 0;
  CHECK(mbrtoc8(&c, "\xed\xa0\x80", 3, &st) == (size_t)-1 && errno == EILSEQ);
#endif
}

static void test_fenv(void) {
  volatile double one = 1, three = 3;
  volatile double r;
  CHECK(FLT_ROUNDS == 1 && fegetround() == FE_TONEAREST);
  femode_t mode;
  CHECK(fegetmode(&mode) == 0);
  CHECK(fesetround(FE_UPWARD) == 0 && fegetround() == FE_UPWARD && FLT_ROUNDS == 2);
  double up = one / three;
  CHECK(fesetround(FE_DOWNWARD) == 0 && FLT_ROUNDS == 3);
  double down = one / three;
  CHECK(up > down && fesetround(FE_TOWARDZERO) == 0 && FLT_ROUNDS == 0);
  CHECK(fesetmode(&mode) == 0 && FLT_ROUNDS == 1);
  fesetround(FE_UPWARD);
  CHECK(fesetmode(FE_DFL_MODE) == 0 && fegetround() == FE_TONEAREST);

  feclearexcept(FE_ALL_EXCEPT);
  r = one / three;
  CHECK(fetestexcept(FE_ALL_EXCEPT) == FE_INEXACT);
  fexcept_t f;
  fegetexceptflag(&f, FE_ALL_EXCEPT);
  CHECK(fetestexceptflag(&f, FE_INEXACT | FE_INVALID) == FE_INEXACT);
  feclearexcept(FE_ALL_EXCEPT);
  CHECK(fesetexcept(FE_DIVBYZERO) == 0 && fetestexcept(FE_ALL_EXCEPT) == FE_DIVBYZERO);
  fenv_t env;
  feholdexcept(&env);
  CHECK(fetestexcept(FE_ALL_EXCEPT) == 0);
  feraiseexcept(FE_INVALID);
  CHECK(fetestexcept(FE_ALL_EXCEPT) == FE_INVALID);
  feupdateenv(&env);
  CHECK(fetestexcept(FE_ALL_EXCEPT) == (FE_INVALID | FE_DIVBYZERO));
  fesetenv(FE_DFL_ENV);
  CHECK(fetestexcept(FE_ALL_EXCEPT) == 0);
  (void)r;
}

/* ---- math.h, tgmath.h ---- */

static bool near(long double x, long double y) {
  long double d = x - y, e = (y < 0 ? -y : y) * 4e-7L;
  return x == y || (d < 0 ? -d : d) <= e;
}

/* Every function for the three types, at a point with a known result. */
#define ALL1(fn, x, want)                                                        \
  CHECK(near((fn)(x), want)); CHECK(near((fn##f)((float)(x)), want));             \
  CHECK(near((fn##l)((long double)(x)), want))
#define ALL2(fn, x, y, want)                                                     \
  CHECK(near((fn)(x, y), want)); CHECK(near((fn##f)((float)(x), (float)(y)), want)); \
  CHECK(near((fn##l)((long double)(x), (long double)(y)), want))
#define ALLN(fn, x, n, want)                                                     \
  CHECK(near((fn)(x, n), want)); CHECK(near((fn##f)((float)(x), n), want));       \
  CHECK(near((fn##l)((long double)(x), n), want))
#define ALLFP(fn, x, r, w, want)                                                 \
  CHECK(near(fn(x, r, w), want)); CHECK(near(fn((float)(x), r, w), want));        \
  CHECK(near(fn((long double)(x), r, w), want))

static void test_math(void) {
  ALL1(acospi, 0.5, 1 / 3.0L); ALL1(asinpi, 0.5, 1 / 6.0L); ALL1(atanpi, 1.0, 0.25L);
  ALL1(cospi, 1.0, -1); ALL1(sinpi, 1.5, -1); ALL1(tanpi, 0.25, 1); ALL2(atan2pi, 1.0, -1.0, 0.75L);
  ALL1(exp10, 2.0, 100); ALL1(exp2m1, 3.0, 7); ALL1(exp10m1, 1.0, 9);
  ALL1(logp1, 0.0, 0); ALL1(log2p1, 7.0, 3); ALL1(log10p1, 99.0, 2);
  ALL1(rsqrt, 16.0, 0.25L); ALL2(powr, 2.0, 0.5, 1.41421356237309504880L);
  ALLN(pown, -2.0, 3, -8); ALLN(rootn, -27.0, 3, -3); ALLN(compoundn, 0.5, 2, 2.25L);
  ALL1(roundeven, 2.5, 2); ALL1(roundeven, -3.5, -4);
  ALL2(fmaximum, 1.0, 2.0, 2); ALL2(fminimum, 1.0, 2.0, 1);
  ALL2(fmaximum_mag, 1.0, -2.0, -2); ALL2(fminimum_mag, 1.0, -2.0, 1);
  ALL2(fmaximum_num, 1.0, NAN, 1); ALL2(fminimum_num, NAN, 2.0, 2);
  ALL2(fmaximum_mag_num, -3.0, NAN, -3); ALL2(fminimum_mag_num, NAN, -2.0, -2);
  ALLFP(fromfp, -2.5, FP_INT_TONEAREST, 8, -2); ALLFP(fromfpx, 2.5, FP_INT_UPWARD, 8, 3);
  ALLFP(ufromfp, 2.5, FP_INT_TONEARESTFROMZERO, 8, 3); ALLFP(ufromfpx, 2.5, FP_INT_DOWNWARD, 2, 2);
  CHECK(isnan((fmaximum)(1.0, NAN)) && !signbit((fmaximum)(-0.0, 0.0)) && signbit((fminimum)(0.0, -0.0)));
  CHECK(IS(fromfp(1.0, 0, 8), double) && isnan(fromfp(200.0, FP_INT_UPWARD, 8)));
  CHECK(llogb(8.0) == 3 && llogbf(0.25f) == -2 && llogbl(2.0L) == 1);
  CHECK(llogb(0.0) == FP_LLOGB0 && llogb(NAN) == FP_LLOGBNAN);
  CHECK((nextup)(1.0) == 1 + DBL_EPSILON && (nextupf)(1.0f) == 1 + FLT_EPSILON &&
        (nextupl)(1.0L) == 1 + LDBL_EPSILON);
  CHECK((nextdown)(1 + DBL_EPSILON) == 1 && (nextdownf)(FLT_TRUE_MIN) == 0 &&
        (nextupl)(-LDBL_TRUE_MIN) == 0 && (nextdown)(-DBL_MAX) == -INFINITY);
  CHECK(isinf(1 / (volatile double){sinpi(0.0)}) && isnan(acospi(2.0)) && isinf(tanpi(0.5)));

  /* one rounding: the sum rounded to double first would be a tie */
  volatile double one = 1, half_ulp = 0x1p-24, tiny = 0x1p-80;
  CHECK((fadd)(one + half_ulp, tiny) == 1 + 0x1p-23f && (fsub)(one + half_ulp, tiny) == 1.0f);
  CHECK((fmul)(3.0, 0.5) == 1.5f && (fdiv)(1.0, 4.0) == 0.25f && (fsqrt)(2.25) == 1.5f);
  CHECK((ffma)(one, one + half_ulp, tiny) == 1 + 0x1p-23f);
  CHECK((daddl)(1.0L, 2.0L) == 3 && (dsubl)(1.0L, 2.0L) == -1 && (dmull)(3.0L, 2.0L) == 6 &&
        (ddivl)(1.0L, 2.0L) == 0.5 && (dsqrtl)(4.0L) == 2 && (dfmal)(2.0L, 3.0L, 1.0L) == 7);
  CHECK((faddl)(1.0L, 2.0L) == 3 && (fsubl)(1.0L, 2.0L) == -1 && (fmull)(3.0L, 2.0L) == 6 &&
        (fdivl)(1.0L, 2.0L) == 0.5f && (fsqrtl)(4.0L) == 2 && (ffmal)(2.0L, 3.0L, 1.0L) == 7);

  double z = 0, m = DBL_TRUE_MIN, q = NAN, s = DBL_SNAN;
  CHECK(iszero(z) && !iszero(m) && issubnormal(m) && !issubnormal(1.0) && iscanonical(m));
  CHECK(issignaling(s) && !issignaling(q) && !issignaling(1.0) && issignaling(FLT_SNAN) &&
        issignaling(LDBL_SNAN) && !issignaling((long double)NAN));
  CHECK(iseqsig(1.0, 1.0f) && !iseqsig(1.0L, 2.0));
  double a = -0.0, b = 0.0;
  CHECK(totalorder(&a, &b) && !totalorder(&b, &a) && totalordermag(&b, &a));
  float fa = 1, fb = NAN;
  CHECK(totalorderf(&fa, &fb) && !totalorderf(&fb, &fa));
  long double la = -2, lb = 1;
  CHECK(totalorderl(&la, &lb) && !totalordermagl(&la, &lb));
  CHECK(setpayload(&a, 42) == 0 && isnan(a) && !issignaling(a) && getpayload(&a) == 42);
  CHECK(setpayloadsigf(&fa, 7) == 0 && getpayloadf(&fa) == 7 && setpayloadf(&fa, -1) != 0 && fa == 0);
  CHECK(setpayloadsigl(&la, 9) == 0 && issignaling(la) && getpayloadl(&la) == 9);
  CHECK(canonicalize(&b, &s) == 0 && isnan(b) && !issignaling(b));
}

static void test_tgmath(void) {
  float f = 0.25f;
  double d = 0.25;
  long double l = 0.25L;
  CHECK(IS(sqrt(f), float) && IS(sqrt(d), double) && IS(sqrt(l), long double) && IS(sqrt(4), double));
  CHECK(sqrt(f) == 0.5f && sqrt(d) == 0.5 && sqrt(l) == 0.5L && sqrt(4) == 2);
  CHECK(IS(pow(f, f), float) && IS(pow(f, 2), double) && IS(pow(f, l), long double));
  CHECK(IS(fma(f, f, f), float) && IS(fma(f, f, 1), double) && fma(2, 3, 4) == 10);
  CHECK(IS(lrint(f), long) && IS(ldexp(f, 3), float) && ldexp(f, 3) == 2);
  CHECK(IS(sinpi(f), float) && IS(fmaximum(f, l), long double) && IS(pown(f, 2), float));
  CHECK(IS(fadd(f, f), float) && IS(dadd(f, 1), double) && fadd(l, 1) == 1.25f && dmul(d, 4) == 1);
  CHECK(IS(fromfp(f, 0, 9), float) && IS(fmin(f, f), float) && IS(atan2(l, f), long double));
  int e;
  CHECK(frexp(8.0f, &e) == 0.5f && e == 4 && remquo(7.0f, 2, &e) == -1 && (e & 7) == 4);
  CHECK(pow(pow(2, 2), pow(1, 2)) == 4);
}

int main(void) {
  test_headers();
  test_strings();
  test_stdlib();
  test_printf();
  test_scanf();
  test_time();
  test_char8();
  test_fenv();
  test_math();
  test_tgmath();
  if (failures)
    return 1;
  printf("OK\n");
  return 0;
}
