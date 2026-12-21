/* posix-test: compare-host */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include <locale.h>
#include <langinfo.h>
int main(void) {
  printf("%s\n", setlocale(LC_ALL, NULL));
  printf("%s\n", setlocale(LC_ALL, "C.UTF-8") ? "ok" : "fail");
  printf("%s\n", setlocale(LC_ALL, "xx_NOPE") ? "ok" : "fail");
  printf("%s\n", setlocale(LC_CTYPE, "C") ? "ok" : "fail");
  setlocale(LC_ALL, "C.UTF-8");
  { struct lconv *l = localeconv(); printf("[%s] [%s] %d\n", l->decimal_point, l->thousands_sep, l->frac_digits); }
  printf("%s\n", nl_langinfo(CODESET));
  const char *u = "h\xc3\xa9llo \xe2\x82\xac \xf0\x9f\x98\x80";
  wchar_t w[32]; size_t n = mbstowcs(w, u, 32); printf("%zu\n", n);
  for (size_t i = 0; i < n; i++) printf("%x ", (unsigned)w[i]); printf("\n");
  char back[64]; size_t m = wcstombs(back, w, 64); printf("%zu %d\n", m, strcmp(back, u));
  printf("%zu %zu\n", wcslen(w), mbstowcs(NULL, u, 0));
  printf("%zu\n", mbstowcs(w, "\xff", 4));
  { mbstate_t st; memset(&st, 0, sizeof st); wchar_t c; size_t r = mbrtowc(&c, "\xe2\x82", 2, &st); printf("%zd ", (ssize_t)r); r = mbrtowc(&c, "\xac", 1, &st); printf("%zu %x\n", r, (unsigned)c); }
  { char b[8]; mbstate_t st; memset(&st, 0, sizeof st); printf("%zu %zu %zu\n", wcrtomb(b, 0x41, &st), wcrtomb(b, 0xe9, &st), wcrtomb(b, 0x1F600, &st)); }
  printf("%d %d %d %d\n", !!iswalpha(0xe9), !!iswupper(0xc9), !!iswdigit(L'5'), !!iswspace(L' '));
  printf("%x %x\n", (unsigned)towupper(0xe9), (unsigned)towlower(0xc9));
  printf("%d %d\n", wcwidth(L'a'), wcwidth(0x4e2d));
  printf("%d %d\n", wcscmp(L"abc", L"abd") < 0, wcsncmp(L"abc", L"abd", 2));
  { wchar_t d[32]; wcscpy(d, L"foo"); wcscat(d, L"bar"); printf("%zu %ls %ls\n", wcslen(d), d, wcschr(d, L'b')); printf("%ls\n", wcsstr(d, L"oba")); wmemset(d, L'z', 3); d[3] = 0; printf("%ls\n", d); }
  { wchar_t *s = wcsdup(L"a b  c"), *sv; for (wchar_t *t = wcstok(s, L" ", &sv); t; t = wcstok(NULL, L" ", &sv)) printf("[%ls]", t); printf("\n"); free(s); }
  { wchar_t *e; printf("%ld %g %lu\n", wcstol(L"-123x", &e, 10), wcstod(L"2.5e2", &e), wcstoul(L"ff", &e, 16)); }
  printf("%d %d\n", wcsncasecmp(L"ABC", L"abd", 2), wcscasecmp(L"Hello", L"hello"));
  printf("%zu %zu\n", wcsspn(L"aabc", L"a"), wcscspn(L"abc", L"c"));
  { wchar_t b[64]; swprintf(b, 64, L"%d-%ls-%c-%5.2f", 42, L"wide", 'x', 3.14159); printf("%ls\n", b); }
  printf("%d %d\n", mblen("\xc3\xa9", 4), mblen("", 1));
  printf("%d %d\n", btowc('a'), wctob(0x100));
  { printf("%ls|%lc|%S\n", L"w\u00e9", (wint_t)0x20ac, L"S"); }
  { FILE *f = tmpfile(); fputwc(L'\u00e9', f); fputws(L"\u20ac!\n", f); rewind(f); wint_t c = fgetwc(f); wchar_t l[16]; fgetws(l, 16, f); printf("%x %ls", c, l); fclose(f); }
  fflush(stdout);
  printf("OK\n");
  return 0;
}
