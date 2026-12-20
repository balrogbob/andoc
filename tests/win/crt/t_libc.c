/* t_libc.c - string, stdlib, ctype, math, time, setjmp, wchar, errno, and the
 * program's argv and environment. */
#include <ctype.h>
#include <errno.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>
#include <fenv.h>
#include <malloc.h>
#include <signal.h>
#include <stdint.h>

static int fails;
#define CHECK(c, label) do { if (!(c)) { fails++; printf("FAIL %s\n", label); } else printf("ok %s\n", label); } while (0)

static int cmp_int(const void *a, const void *b) {
  int x = *(const int *)a, y = *(const int *)b;
  return (x > y) - (x < y);
}

static void at_exit_handler(void) { printf("atexit handler\n"); }

static jmp_buf jb;

int main(int argc, char **argv, char **envp) {
  /* argv and environment */
  CHECK(argc == 3, "argc");
  CHECK(strcmp(argv[1], "first arg") == 0 && strcmp(argv[2], "second") == 0, "argv quoting");
  {
    const char *e = getenv("ANDOC_CRT_TEST");
    CHECK(e && strcmp(e, "yes") == 0, "getenv");
    CHECK(envp && envp[0] != NULL, "envp");
  }

  /* string.h */
  {
    char a[32] = "hello";
    CHECK(strlen(a) == 5 && strcmp(a, "hello") == 0, "strlen strcmp");
    strcat(a, ", world");
    CHECK(strcmp(a, "hello, world") == 0, "strcat");
    CHECK(strchr(a, 'w') == a + 7 && strrchr(a, 'o') == a + 8, "strchr strrchr");
    CHECK(strstr(a, "world") == a + 7, "strstr");
    CHECK(memcmp("abc", "abd", 3) < 0, "memcmp");
    char *d = strdup(a);
    CHECK(d && strcmp(d, a) == 0, "strdup");
    free(d);
    CHECK(strcasecmp("HeLLo", "hello") == 0 && strncasecmp("ABCx", "abcy", 3) == 0, "strcasecmp");
    char tok[] = "a,b;;c";
    char *save = NULL;
    char *t1 = strtok_r(tok, ",;", &save);
    char *t2 = strtok_r(NULL, ",;", &save);
    char *t3 = strtok_r(NULL, ",;", &save);
    CHECK(t1 && t2 && t3 && !strcmp(t1, "a") && !strcmp(t2, "b") && !strcmp(t3, "c"), "strtok_r");
    CHECK(strerror(EDOM) != NULL, "strerror");
  }

  /* stdlib.h */
  {
    char *end = NULL;
    long v = strtol("  -123xyz", &end, 10);
    CHECK(v == -123 && *end == 'x', "strtol with end");
    unsigned long long u = strtoull("18446744073709551615", NULL, 10);
    CHECK(u == UINT64_MAX, "strtoull max");
    CHECK(strtod("1.5e3", NULL) == 1500.0, "strtod");
    errno = 0;
    strtol("99999999999999999999999", NULL, 10);
    CHECK(errno == ERANGE, "ERANGE on overflow");
    int arr[] = {5, 1, 4, 2, 3};
    qsort(arr, 5, sizeof arr[0], cmp_int);
    int key = 4;
    int *found = bsearch(&key, arr, 5, sizeof arr[0], cmp_int);
    CHECK(arr[0] == 1 && arr[4] == 5 && found && *found == 4, "qsort bsearch");
    CHECK(abs(-9) == 9 && labs(-9L) == 9L && llabs(-9LL) == 9LL, "abs");
    div_t dv = div(17, 5);
    CHECK(dv.quot == 3 && dv.rem == 2, "div");
    srand(1);
    int r = rand();
    CHECK(r >= 0 && r <= RAND_MAX, "rand range");
    void *al = _aligned_malloc(100, 64);
    CHECK(al && ((uintptr_t)al % 64) == 0, "_aligned_malloc alignment");
    _aligned_free(al);
    CHECK(atoi("42") == 42 && atol("-7") == -7, "atoi atol");
  }

  /* ctype.h */
  CHECK(isalpha('a') && isdigit('7') && isspace('\t') && isupper('Q') && !isxdigit('g'), "ctype");
  CHECK(toupper('a') == 'A' && tolower('Z') == 'z', "toupper tolower");

  /* math.h, including float variants */
  {
    CHECK(fabs(sqrt(2.0) * sqrt(2.0) - 2.0) < 1e-12, "sqrt");
    CHECK(pow(2.0, 10.0) == 1024.0, "pow");
    CHECK(sin(0.0) == 0.0 && cos(0.0) == 1.0, "sin cos");
    CHECK(floor(-1.5) == -2.0 && ceil(1.2) == 2.0, "floor ceil");
    CHECK(fmod(7.0, 3.0) == 1.0, "fmod");
    CHECK(hypot(3.0, 4.0) == 5.0, "hypot");
    int e = 0;
    double m = frexp(8.0, &e);
    CHECK(m == 0.5 && e == 4 && ldexp(1.0, 4) == 16.0, "frexp ldexp");
    CHECK(sinf(0.0f) == 0.0f && powf(2.0f, 3.0f) == 8.0f, "float variants");
    CHECK(fabsf(-2.5f) == 2.5f && sqrtf(16.0f) == 4.0f, "fabsf sqrtf");
    CHECK(hypotf(3.0f, 4.0f) == 5.0f, "hypotf");
    CHECK(isnan(NAN) && isinf(HUGE_VAL), "nan inf");
    CHECK(round(2.5) == 3.0 && trunc(-2.7) == -2.0, "round trunc");
    /* fesetround is not checked: Wine's ucrt reports failure for the
     * FE_TOWARDZERO encoding, so the mode cannot be verified here. */
    feclearexcept(FE_ALL_EXCEPT);
    CHECK(fetestexcept(FE_ALL_EXCEPT) == 0, "feclearexcept");
    feraiseexcept(FE_DIVBYZERO);
    CHECK(fetestexcept(FE_ALL_EXCEPT) != 0, "feraiseexcept sets a flag");
    feclearexcept(FE_ALL_EXCEPT);
  }

  /* time.h */
  {
    time_t now = time(NULL);
    CHECK(now > 1600000000, "time");
    time_t zero = 0;
    struct tm *g = gmtime(&zero);
    CHECK(g && g->tm_year == 70 && g->tm_mon == 0 && g->tm_mday == 1, "gmtime epoch");
    char out[64];
    size_t len = strftime(out, sizeof out, "%Y-%m-%d %H:%M:%S", g);
    CHECK(len == 19 && strcmp(out, "1970-01-01 00:00:00") == 0, "strftime");
    struct tm tmv;
    CHECK(gmtime_r(&zero, &tmv) == &tmv && tmv.tm_year == 70, "gmtime_r");
    CHECK(difftime(100, 40) == 60.0, "difftime");
    clock_t c = clock();
    CHECK(c != (clock_t)-1, "clock");
    struct timespec ts;
    CHECK(timespec_get(&ts, TIME_UTC) == TIME_UTC && ts.tv_sec > 1600000000, "timespec_get");
    struct tm lt;
    CHECK(localtime_r(&now, &lt) == &lt, "localtime_r");
    CHECK(mktime(&lt) != (time_t)-1, "mktime");
  }

  /* setjmp.h */
  {
    volatile int v = 0;
    if (setjmp(jb) == 0) {
      v = 1;
      longjmp(jb, 42);
    } else {
      CHECK(v == 1, "setjmp/longjmp value");
    }
  }

  /* wchar.h, wctype.h */
  {
    wchar_t w[32];
    CHECK(wcslen(L"hello") == 5 && wcscmp(L"ab", L"ab") == 0, "wcslen wcscmp");
    int n = swprintf(w, 32, L"%d-%ls", 5, L"x");
    CHECK(n == 3 && wcscmp(w, L"5-x") == 0, "swprintf");
    char mb[16];
    size_t k = wcstombs(mb, L"wide", sizeof mb);
    CHECK(k == 4 && strcmp(mb, "wide") == 0, "wcstombs");
    wchar_t back[16];
    CHECK(mbstowcs(back, "narrow", 16) == 6 && back[0] == L'n', "mbstowcs");
    CHECK(iswalpha(L'k') && towupper(L'k') == L'K', "iswalpha towupper");
    long lv = wcstol(L"  77x", NULL, 10);
    CHECK(lv == 77, "wcstol");
    wchar_t *dup = wcsdup(L"dup");
    CHECK(dup && wcscmp(dup, L"dup") == 0, "wcsdup");
    free(dup);
  }

  /* errno */
  {
    errno = 0;
    CHECK(errno == 0 && EDOM == 33 && ERANGE == 34 && EILSEQ == 42, "errno values");
    errno = EINVAL;
    CHECK(_errno() == &errno && *_errno() == EINVAL, "_errno");
  }

  /* exit handlers: run after this function returns, in LIFO order */
  atexit(at_exit_handler);
  printf("failures %d\n", fails);
  return fails ? 1 : 0;
}
