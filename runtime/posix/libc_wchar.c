/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_wchar.c - UTF-8 and UTF-32 conversion, wcs and wmem functions, wide stdio.
 * The multibyte encoding is always UTF-8 and wchar_t is UTF-32. */
#include <wchar.h>
#include <wctype.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <uchar.h>
#include "libc_internal.h"

int __lc_utf8_decode(const char *s, size_t n, unsigned *cp) {
  const unsigned char *p = (const unsigned char *)s;
  if (n == 0) return -2;
  unsigned c = p[0];
  if (c < 0x80) {
    *cp = c;
    return c ? 1 : 0;
  }
  int len;
  unsigned min;
  if (c >= 0xc2 && c <= 0xdf) len = 2, min = 0x80, c &= 0x1f;
  else if (c >= 0xe0 && c <= 0xef) len = 3, min = 0x800, c &= 0x0f;
  else if (c >= 0xf0 && c <= 0xf4) len = 4, min = 0x10000, c &= 0x07;
  else return -1;
  for (int i = 1; i < len; i++) {
    if ((size_t)i >= n) {
      /* a prefix of a valid sequence is incomplete, otherwise invalid */
      return -2;
    }
    if ((p[i] & 0xc0) != 0x80) return -1;
    c = (c << 6) | (p[i] & 0x3f);
  }
  if (c < min || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return -1;
  *cp = c;
  return len;
}

int __lc_utf8_encode(unsigned cp, char *o) {
  if (cp < 0x80) {
    o[0] = (char)cp;
    return 1;
  }
  if (cp < 0x800) {
    o[0] = (char)(0xc0 | (cp >> 6));
    o[1] = (char)(0x80 | (cp & 0x3f));
    return 2;
  }
  if (cp >= 0xd800 && cp <= 0xdfff) return -1;
  if (cp < 0x10000) {
    o[0] = (char)(0xe0 | (cp >> 12));
    o[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
    o[2] = (char)(0x80 | (cp & 0x3f));
    return 3;
  }
  if (cp <= 0x10ffff) {
    o[0] = (char)(0xf0 | (cp >> 18));
    o[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
    o[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
  }
  return -1;
}

static mbstate_t g_mbrtowc_state, g_wcrtomb_state, g_mbrlen_state, g_mbsrtowcs_state, g_wcsrtombs_state;
static mbstate_t g_mblen_state, g_mbtowc_state;

int mbsinit(const mbstate_t *ps) { return !ps || ps->__count == 0; }

size_t mbrtowc(wchar_t *restrict pwc, const char *restrict s, size_t n, mbstate_t *restrict ps) {
  if (!ps) ps = &g_mbrtowc_state;
  if (!s) {
    ps->__count = 0;
    return 0;
  }
  unsigned char buf[4];
  int have = ps->__count;
  for (int i = 0; i < have; i++) buf[i] = (unsigned char)(ps->__value >> (8 * i));
  size_t used = 0;
  unsigned cp = 0;
  for (;;) {
    int l;
    if (have == 0) {
      if (n == 0) {
        return (size_t)-2;
      }
      l = __lc_utf8_decode(s, n, &cp);
      if (l == -2) {
        /* stash the incomplete tail */
        if (n > 3) n = 3;
        ps->__count = (int)n;
        unsigned v = 0;
        for (size_t i = 0; i < n; i++) v |= (unsigned)(unsigned char)s[i] << (8 * i);
        ps->__value = v;
        return (size_t)-2;
      }
      if (l < 0) {
        errno = EILSEQ;
        return (size_t)-1;
      }
      if (pwc) *pwc = (wchar_t)cp;
      ps->__count = 0;
      return l == 0 ? 0 : (size_t)l;
    }
    /* continue a stashed sequence: append bytes one at a time */
    if (used == n) return (size_t)-2;
    buf[have++] = (unsigned char)s[used++];
    l = __lc_utf8_decode((const char *)buf, (size_t)have, &cp);
    if (l == -2) {
      unsigned v = 0;
      for (int i = 0; i < have; i++) v |= (unsigned)buf[i] << (8 * i);
      ps->__count = have;
      ps->__value = v;
      if (used == n) return (size_t)-2;
      continue;
    }
    if (l < 0) {
      ps->__count = 0;
      errno = EILSEQ;
      return (size_t)-1;
    }
    if (pwc) *pwc = (wchar_t)cp;
    ps->__count = 0;
    return used;
  }
}

size_t mbrlen(const char *restrict s, size_t n, mbstate_t *restrict ps) {
  return mbrtowc(NULL, s, n, ps ? ps : &g_mbrlen_state);
}

size_t wcrtomb(char *restrict s, wchar_t wc, mbstate_t *restrict ps) {
  (void)ps;
  if (!s) return 1;
  int n = __lc_utf8_encode((unsigned)wc, s);
  if (n < 0) {
    errno = EILSEQ;
    return (size_t)-1;
  }
  return (size_t)n;
}

size_t mbsnrtowcs(wchar_t *restrict dst, const char **restrict src, size_t nms, size_t len, mbstate_t *restrict ps) {
  if (!ps) ps = &g_mbsrtowcs_state;
  const char *s = *src;
  size_t count = 0;
  while (nms > 0 && (!dst || count < len)) {
    unsigned cp;
    int l = __lc_utf8_decode(s, nms, &cp);
    if (l == -2) {
      /* ran out of input mid-character */
      break;
    }
    if (l < 0) {
      *src = s;
      errno = EILSEQ;
      return (size_t)-1;
    }
    if (l == 0) {
      if (dst) {
        dst[count] = 0;
        *src = NULL;
      }
      return count;
    }
    if (dst) dst[count] = (wchar_t)cp;
    count++;
    s += l;
    nms -= (size_t)l;
  }
  if (dst) *src = s;
  return count;
}
size_t mbsrtowcs(wchar_t *restrict dst, const char **restrict src, size_t len, mbstate_t *restrict ps) {
  return mbsnrtowcs(dst, src, (size_t)-1 >> 1, len, ps);
}

size_t wcsnrtombs(char *restrict dst, const wchar_t **restrict src, size_t nwc, size_t len, mbstate_t *restrict ps) {
  (void)ps;
  const wchar_t *s = *src;
  size_t count = 0;
  char b[8];
  while (nwc > 0) {
    if (*s == 0) {
      if (dst) {
        if (count < len) dst[count] = 0;
        *src = NULL;
      }
      return count;
    }
    int n = __lc_utf8_encode((unsigned)*s, b);
    if (n < 0) {
      *src = s;
      errno = EILSEQ;
      return (size_t)-1;
    }
    if (dst) {
      if (count + (size_t)n > len) break;
      memcpy(dst + count, b, (size_t)n);
    } else if (len && count + (size_t)n > len && 0) {
      break;
    }
    count += (size_t)n;
    s++;
    nwc--;
  }
  if (dst) *src = s;
  return count;
}
size_t wcsrtombs(char *restrict dst, const wchar_t **restrict src, size_t len, mbstate_t *restrict ps) {
  return wcsnrtombs(dst, src, (size_t)-1 >> 1, len, ps);
}

wint_t btowc(int c) { return (c >= 0 && c < 0x80) ? (wint_t)c : WEOF; }
int wctob(wint_t c) { return c < 0x80 ? (int)c : EOF; }

int mblen(const char *s, size_t n) {
  if (!s) {
    g_mblen_state.__count = 0;
    return 0;
  }
  size_t r = mbrtowc(NULL, s, n, &g_mblen_state);
  if (r == (size_t)-2 || r == (size_t)-1) {
    g_mblen_state.__count = 0;
    return -1;
  }
  return (int)r;
}
int mbtowc(wchar_t *restrict pwc, const char *restrict s, size_t n) {
  if (!s) {
    g_mbtowc_state.__count = 0;
    return 0;
  }
  size_t r = mbrtowc(pwc, s, n, &g_mbtowc_state);
  if (r == (size_t)-2 || r == (size_t)-1) {
    g_mbtowc_state.__count = 0;
    return -1;
  }
  return (int)r;
}
int wctomb(char *s, wchar_t wc) {
  if (!s) return 0;
  size_t r = wcrtomb(s, wc, &g_wcrtomb_state);
  return r == (size_t)-1 ? -1 : (int)r;
}
size_t mbstowcs(wchar_t *restrict dst, const char *restrict src, size_t n) {
  const char *s = src;
  return mbsrtowcs(dst, &s, n, NULL);
}
size_t wcstombs(char *restrict dst, const wchar_t *restrict src, size_t n) {
  const wchar_t *s = src;
  return wcsrtombs(dst, &s, n, NULL);
}

/* uchar.h */
size_t mbrtoc32(char32_t *restrict pc, const char *restrict s, size_t n, mbstate_t *restrict ps) {
  wchar_t w;
  size_t r = mbrtowc(&w, s, n, ps);
  if (r < (size_t)-2 && pc) *pc = (char32_t)w;
  return r;
}
size_t c32rtomb(char *restrict s, char32_t c, mbstate_t *restrict ps) { return wcrtomb(s, (wchar_t)c, ps); }
size_t mbrtoc16(char16_t *restrict pc, const char *restrict s, size_t n, mbstate_t *restrict ps) {
  static mbstate_t st;
  if (!ps) ps = &st;
  /* __value's high bit set means a low surrogate is pending (stored in count 0x100+) */
  if (ps->__count == 0x100) {
    if (pc) *pc = (char16_t)ps->__value;
    ps->__count = 0;
    return (size_t)-3;
  }
  wchar_t w;
  size_t r = mbrtowc(&w, s, n, ps);
  if (r >= (size_t)-2) return r;
  if (w >= 0x10000) {
    unsigned v = (unsigned)w - 0x10000;
    if (pc) *pc = (char16_t)(0xd800 + (v >> 10));
    ps->__count = 0x100;
    ps->__value = 0xdc00 + (v & 0x3ff);
  } else if (pc)
    *pc = (char16_t)w;
  return r;
}
size_t c16rtomb(char *restrict s, char16_t c, mbstate_t *restrict ps) {
  static mbstate_t st;
  if (!ps) ps = &st;
  if (!s) {
    ps->__count = 0;
    return 1;
  }
  if (c >= 0xd800 && c <= 0xdbff) {
    ps->__count = 0x200;
    ps->__value = c;
    return 0;
  }
  if (ps->__count == 0x200) {
    if (c < 0xdc00 || c > 0xdfff) {
      errno = EILSEQ;
      return (size_t)-1;
    }
    unsigned cp = 0x10000 + (((ps->__value - 0xd800) << 10) | (c - 0xdc00));
    ps->__count = 0;
    return wcrtomb(s, (wchar_t)cp, NULL);
  }
  if (c >= 0xdc00 && c <= 0xdfff) {
    errno = EILSEQ;
    return (size_t)-1;
  }
  return wcrtomb(s, (wchar_t)c, NULL);
}

/* ---- wcs* and wmem* ---- */

size_t wcslen(const wchar_t *s) {
  const wchar_t *p = s;
  while (*p) p++;
  return (size_t)(p - s);
}
size_t wcsnlen(const wchar_t *s, size_t n) {
  size_t i = 0;
  while (i < n && s[i]) i++;
  return i;
}
wchar_t *wcscpy(wchar_t *restrict d, const wchar_t *restrict s) {
  wchar_t *r = d;
  while ((*d++ = *s++)) {}
  return r;
}
wchar_t *wcpcpy(wchar_t *restrict d, const wchar_t *restrict s) {
  while ((*d = *s)) d++, s++;
  return d;
}
wchar_t *wcsncpy(wchar_t *restrict d, const wchar_t *restrict s, size_t n) {
  size_t i = 0;
  for (; i < n && s[i]; i++) d[i] = s[i];
  for (; i < n; i++) d[i] = 0;
  return d;
}
wchar_t *wcpncpy(wchar_t *restrict d, const wchar_t *restrict s, size_t n) {
  size_t i = 0;
  for (; i < n && s[i]; i++) d[i] = s[i];
  wchar_t *e = d + i;
  for (; i < n; i++) d[i] = 0;
  return e;
}
wchar_t *wcscat(wchar_t *restrict d, const wchar_t *restrict s) {
  wcscpy(d + wcslen(d), s);
  return d;
}
wchar_t *wcsncat(wchar_t *restrict d, const wchar_t *restrict s, size_t n) {
  wchar_t *e = d + wcslen(d);
  size_t i = 0;
  for (; i < n && s[i]; i++) e[i] = s[i];
  e[i] = 0;
  return d;
}
int wcscmp(const wchar_t *a, const wchar_t *b) {
  while (*a && *a == *b) a++, b++;
  return *a < *b ? -1 : *a > *b;
}
int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n) {
  while (n && *a && *a == *b) a++, b++, n--;
  if (!n) return 0;
  return *a < *b ? -1 : *a > *b;
}
int wcscasecmp(const wchar_t *a, const wchar_t *b) {
  for (;; a++, b++) {
    wint_t x = towlower((wint_t)*a), y = towlower((wint_t)*b);
    if (x != y || !x) return x < y ? -1 : x > y;
  }
}
int wcsncasecmp(const wchar_t *a, const wchar_t *b, size_t n) {
  for (; n; a++, b++, n--) {
    wint_t x = towlower((wint_t)*a), y = towlower((wint_t)*b);
    if (x != y || !x) return x < y ? -1 : x > y;
  }
  return 0;
}
int wcscoll(const wchar_t *a, const wchar_t *b) { return wcscmp(a, b); }
size_t wcsxfrm(wchar_t *restrict d, const wchar_t *restrict s, size_t n) {
  size_t l = wcslen(s);
  if (n) {
    size_t c = l >= n ? n - 1 : l;
    wmemcpy(d, s, c);
    d[c] = 0;
  }
  return l;
}
wchar_t *wcschr(const wchar_t *s, wchar_t c) {
  for (;; s++) {
    if (*s == c) return (wchar_t *)s;
    if (!*s) return NULL;
  }
}
wchar_t *wcsrchr(const wchar_t *s, wchar_t c) {
  const wchar_t *r = NULL;
  for (;; s++) {
    if (*s == c) r = s;
    if (!*s) return (wchar_t *)r;
  }
}
size_t wcsspn(const wchar_t *s, const wchar_t *set) {
  const wchar_t *p = s;
  while (*p && wcschr(set, *p)) p++;
  return (size_t)(p - s);
}
size_t wcscspn(const wchar_t *s, const wchar_t *set) {
  const wchar_t *p = s;
  while (*p && !wcschr(set, *p)) p++;
  return (size_t)(p - s);
}
wchar_t *wcspbrk(const wchar_t *s, const wchar_t *set) {
  s += wcscspn(s, set);
  return *s ? (wchar_t *)s : NULL;
}
wchar_t *wcsstr(const wchar_t *h, const wchar_t *n) {
  size_t nl = wcslen(n);
  if (!nl) return (wchar_t *)h;
  for (; *h; h++)
    if (*h == *n && wcsncmp(h, n, nl) == 0) return (wchar_t *)h;
  return NULL;
}
wchar_t *wcstok(wchar_t *restrict s, const wchar_t *restrict delim, wchar_t **restrict save) {
  if (!s) s = *save;
  if (!s) return NULL;
  s += wcsspn(s, delim);
  if (!*s) {
    *save = NULL;
    return NULL;
  }
  wchar_t *e = s + wcscspn(s, delim);
  if (*e) {
    *e = 0;
    *save = e + 1;
  } else
    *save = NULL;
  return s;
}
wchar_t *wcsdup(const wchar_t *s) {
  size_t n = wcslen(s) + 1;
  wchar_t *p = malloc(n * sizeof(wchar_t));
  return p ? wmemcpy(p, s, n) : NULL;
}
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n) {
  for (; n; n--, s++)
    if (*s == c) return (wchar_t *)s;
  return NULL;
}
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n) {
  for (; n; n--, a++, b++)
    if (*a != *b) return *a < *b ? -1 : 1;
  return 0;
}
wchar_t *wmemcpy(wchar_t *restrict d, const wchar_t *restrict s, size_t n) {
  memcpy(d, s, n * sizeof(wchar_t));
  return d;
}
wchar_t *wmempcpy(wchar_t *restrict d, const wchar_t *restrict s, size_t n) { return wmemcpy(d, s, n) + n; }
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n) {
  memmove(d, s, n * sizeof(wchar_t));
  return d;
}
wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n) {
  for (size_t i = 0; i < n; i++) d[i] = c;
  return d;
}

/* ---- wcsto*: parse the ASCII prefix with the narrow functions ---- */

static char *narrow_prefix(const wchar_t *w, char *small, size_t cap) {
  size_t n = 0;
  while (w[n] && (unsigned)w[n] < 128) n++;
  char *b = n + 1 <= cap ? small : malloc(n + 1);
  if (!b) return NULL;
  for (size_t i = 0; i < n; i++) b[i] = (char)w[i];
  b[n] = 0;
  return b;
}
#define WCSTO(name, rettype, call)                                                          \
  rettype name(const wchar_t *restrict w, wchar_t **restrict end CALLEXTRA) {              \
    char small[128];                                                                       \
    char *b = narrow_prefix(w, small, sizeof small);                                       \
    if (!b) return 0;                                                                      \
    char *e;                                                                               \
    rettype r = call;                                                                      \
    if (end) *end = (wchar_t *)w + (e - b);                                                \
    if (b != small) free(b);                                                               \
    return r;                                                                              \
  }
#define CALLEXTRA , int base
WCSTO(wcstol, long, strtol(b, &e, base))
WCSTO(wcstoul, unsigned long, strtoul(b, &e, base))
WCSTO(wcstoll, long long, strtoll(b, &e, base))
WCSTO(wcstoull, unsigned long long, strtoull(b, &e, base))
intmax_t wcstoimax(const wchar_t *restrict w, wchar_t **restrict e, int b) { return wcstoll(w, e, b); }
uintmax_t wcstoumax(const wchar_t *restrict w, wchar_t **restrict e, int b) { return wcstoull(w, e, b); }
#undef CALLEXTRA
#define CALLEXTRA
WCSTO(wcstod, double, strtod(b, &e))
WCSTO(wcstof, float, strtof(b, &e))
long double wcstold(const wchar_t *restrict w, wchar_t **restrict e) { return wcstod(w, e); }

size_t wcsftime(wchar_t *restrict ws, size_t n, const wchar_t *restrict wfmt, const struct tm *restrict tm) {
  size_t fl = wcslen(wfmt);
  char *fmt = malloc(fl * 4 + 1);
  if (!fmt) return 0;
  size_t k = 0;
  for (size_t i = 0; i < fl; i++) {
    int m = __lc_utf8_encode((unsigned)wfmt[i], fmt + k);
    if (m < 0) {
      free(fmt);
      return 0;
    }
    k += (size_t)m;
  }
  fmt[k] = 0;
  char *out = malloc(n * 4 + 1);
  if (!out) {
    free(fmt);
    return 0;
  }
  size_t r = strftime(out, n * 4, fmt, tm);
  free(fmt);
  if (r == 0) {
    free(out);
    return 0;
  }
  size_t cnt = 0;
  const char *p = out;
  size_t left = r;
  while (left) {
    unsigned cp;
    int l = __lc_utf8_decode(p, left, &cp);
    if (l <= 0 || cnt + 1 >= n) {
      free(out);
      return 0;
    }
    ws[cnt++] = (wchar_t)cp;
    p += l;
    left -= (size_t)l;
  }
  ws[cnt] = 0;
  free(out);
  return cnt;
}

/* ---- wide stdio: UTF-8 on the wire ---- */

wint_t fgetwc(FILE *f) {
  flockfile(f);
  int c = __lc_fgetc_u(f);
  if (c == EOF) {
    funlockfile(f);
    return WEOF;
  }
  unsigned char b[4];
  b[0] = (unsigned char)c;
  int need = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
  for (int i = 1; i < need; i++) {
    int d = __lc_fgetc_u(f);
    if (d == EOF) {
      funlockfile(f);
      errno = EILSEQ;
      return WEOF;
    }
    b[i] = (unsigned char)d;
  }
  funlockfile(f);
  unsigned cp;
  if (__lc_utf8_decode((const char *)b, (size_t)need, &cp) < 0) {
    errno = EILSEQ;
    return WEOF;
  }
  return cp;
}
wint_t getwc(FILE *f) { return fgetwc(f); }
wint_t getwchar(void) { return fgetwc(stdin); }
wint_t fputwc(wchar_t wc, FILE *f) {
  char b[8];
  int n = __lc_utf8_encode((unsigned)wc, b);
  if (n < 0) {
    errno = EILSEQ;
    return WEOF;
  }
  return fwrite(b, 1, (size_t)n, f) == (size_t)n ? (wint_t)wc : WEOF;
}
wint_t putwc(wchar_t wc, FILE *f) { return fputwc(wc, f); }
wint_t putwchar(wchar_t wc) { return fputwc(wc, stdout); }
wint_t ungetwc(wint_t wc, FILE *f) {
  if (wc == WEOF) return WEOF;
  char b[8];
  int n = __lc_utf8_encode((unsigned)wc, b);
  if (n < 0) return WEOF;
  for (int i = n - 1; i >= 0; i--)
    if (ungetc((unsigned char)b[i], f) == EOF) return WEOF;
  return wc;
}
wchar_t *fgetws(wchar_t *restrict ws, int n, FILE *restrict f) {
  int i = 0;
  while (i < n - 1) {
    wint_t c = fgetwc(f);
    if (c == WEOF) break;
    ws[i++] = (wchar_t)c;
    if (c == L'\n') break;
  }
  if (i == 0) return NULL;
  ws[i] = 0;
  return ws;
}
int fputws(const wchar_t *restrict ws, FILE *restrict f) {
  for (; *ws; ws++)
    if (fputwc(*ws, f) == WEOF) return -1;
  return 1;
}
int fwide(FILE *f, int mode) {
  if (mode > 0) f->orient = 1;
  else if (mode < 0 && f->orient == 0) f->orient = -1;
  return f->orient;
}

int vfwprintf(FILE *restrict f, const wchar_t *restrict wfmt, va_list ap) {
  size_t fl = wcslen(wfmt);
  char *fmt = malloc(fl * 4 + 1);
  if (!fmt) return -1;
  size_t k = 0;
  for (size_t i = 0; i < fl; i++) {
    int m = __lc_utf8_encode((unsigned)wfmt[i], fmt + k);
    if (m < 0) {
      free(fmt);
      errno = EILSEQ;
      return -1;
    }
    k += (size_t)m;
  }
  fmt[k] = 0;
  char *out;
  int r = vasprintf(&out, fmt, ap);
  free(fmt);
  if (r < 0) return -1;
  size_t w = fwrite(out, 1, (size_t)r, f);
  free(out);
  if (w != (size_t)r) return -1;
  /* the return value counts wide characters */
  int chars = 0;
  for (int i = 0; i < r; i++)
    if (((unsigned char)out[i] & 0xc0) != 0x80) chars++;
  return chars;
}
int fwprintf(FILE *restrict f, const wchar_t *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vfwprintf(f, fmt, ap);
  va_end(ap);
  return r;
}
int vwprintf(const wchar_t *restrict fmt, va_list ap) { return vfwprintf(stdout, fmt, ap); }
int wprintf(const wchar_t *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vfwprintf(stdout, fmt, ap);
  va_end(ap);
  return r;
}
