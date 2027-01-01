/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_scanf.c - the scanf family over FILE and string readers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <limits.h>
#include <errno.h>
#include <ctype.h>
#include <wchar.h>
#include "libc_internal.h"

typedef struct rd {
  int (*get)(struct rd *);
  void (*unget)(struct rd *, int);
  void *ctx;
  const unsigned char *sp; /* string reader */
  int back[8];
  int nback;
  size_t nread;
  int hit_eof;
  int c23;                 /* %i accepts 0b */
} rd;

static int rd_get(rd *r) {
  int c;
  if (r->nback) c = r->back[--r->nback];
  else {
    c = r->get(r);
    if (c == EOF) {
      r->hit_eof = 1;
      return EOF;
    }
  }
  r->nread++;
  return c;
}
static void rd_unget(rd *r, int c) {
  if (c == EOF) return;
  r->back[r->nback++] = c;
  r->nread--;
}
static void rd_finish(rd *r) {
  while (r->nback) r->unget(r, r->back[--r->nback]);
}

static int file_get(rd *r) { return __lc_fgetc_u((FILE *)r->ctx); }
static void file_unget(rd *r, int c) {
  FILE *f = r->ctx;
  if (f->rpos > f->buf - PX_UNGET && (f->flags & F_RSTATE)) {
    *--f->rpos = (unsigned char)c;
    f->flags &= ~F_EOF;
  }
}
static int str_get(rd *r) {
  if (!*r->sp) return EOF;
  return *r->sp++;
}
static void str_unget(rd *r, int c) {
  (void)c;
  r->sp--;
}

#define SF_SUPPRESS 1
#define SF_ALLOC 2

/* width-limited reads: *avail counts the characters still allowed */
static int gw(rd *r, long *avail) {
  if (*avail <= 0) return EOF;
  int c = rd_get(r);
  if (c != EOF) (*avail)--;
  return c;
}
static void ugw(rd *r, int c, long *avail) {
  if (c == EOF) return;
  rd_unget(r, c);
  (*avail)++;
}

static int skip_ws(rd *r) {
  int c;
  do c = rd_get(r);
  while (c != EOF && isspace(c));
  rd_unget(r, c);
  return c;
}

static int dval(int c, int base) {
  int d;
  if (c >= '0' && c <= '9') d = c - '0';
  else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
  else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
  else return -1;
  return d < base ? d : -1;
}

static int scan_wchar_in(rd *r, int first, unsigned *cp, int *used) {
  /* decode one UTF-8 character whose first byte is `first` */
  unsigned char b[4];
  b[0] = (unsigned char)first;
  int need = first < 0x80 ? 1 : first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
  for (int i = 1; i < need; i++) {
    int c = rd_get(r);
    if (c == EOF) return -1;
    b[i] = (unsigned char)c;
  }
  *used = need;
  return __lc_utf8_decode((const char *)b, (size_t)need, cp) > 0 ? 0 : -1;
}

static int vscan(rd *r, const char *fmt, va_list ap) {
  int assigned = 0;
  int conv_done = 0;
  int failed_input = 0;
  const char *p = fmt;
  while (*p) {
    if (isspace((unsigned char)*p)) {
      while (isspace((unsigned char)*p)) p++;
      skip_ws(r);
      continue;
    }
    if (*p != '%') {
      int c = rd_get(r);
      if (c == EOF) {
        failed_input = 1;
        break;
      }
      if (c != (unsigned char)*p) {
        rd_unget(r, c);
        break;
      }
      p++;
      continue;
    }
    p++;
    if (*p == '%') {
      skip_ws(r);
      int c = rd_get(r);
      if (c != '%') {
        if (c == EOF) failed_input = 1;
        else rd_unget(r, c);
        break;
      }
      p++;
      continue;
    }
    int flags = 0;
    if (*p == '*') {
      flags |= SF_SUPPRESS;
      p++;
    }
    long width = 0;
    int have_width = 0;
    while (*p >= '0' && *p <= '9') {
      width = width * 10 + (*p++ - '0');
      have_width = 1;
      if (width > INT_MAX) width = INT_MAX;
    }
    if (*p == 'm') {
      flags |= SF_ALLOC;
      p++;
    }
    static const signed char lens[] = {0, -2, -1, 1, 2}; /* of LEN_NONE to LEN_LL */
    int len = 0; /* -2 hh, -1 h, 0, 1 l, 2 ll, 3 L */
    for (;;) {
      if (*p == 'h') len = len == -1 ? -2 : -1, p++;
      else if (*p == 'l') len = len == 1 ? 2 : 1, p++;
      else if (*p == 'L') len = 3, p++;
      else if (*p == 'w') len = lens[__lc_width_modifier(&p)];
      else if (*p == 'j' || *p == 'z' || *p == 't' || *p == 'q') len = 2, p++;
      else break;
    }
    int conv = (unsigned char)*p;
    if (!conv) break;
    p++;
    if (!have_width) width = INT_MAX;
    int ok = 0;
    switch (conv) {
      case 'n':
        if (!(flags & SF_SUPPRESS)) {
          void *dst = va_arg(ap, void *);
          size_t n = r->nread;
          if (len == -2) *(signed char *)dst = (signed char)n;
          else if (len == -1) *(short *)dst = (short)n;
          else if (len >= 1) *(long *)dst = (long)n;
          else *(int *)dst = (int)n;
        }
        continue;
      case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': case 'p': case 'b': {
        int base = conv == 'b' ? 2 : conv == 'd' || conv == 'u' ? 10 : conv == 'o' ? 8 : conv == 'i' ? 0 : 16;
        if (skip_ws(r) == EOF) {
          failed_input = 1;
          goto out;
        }
        int neg = 0, ndig = 0, ovf = 0;
        unsigned long long v = 0;
        long avail = width;
        int c = gw(r, &avail);
        if (c == '-' || c == '+') {
          neg = c == '-';
          c = gw(r, &avail);
        }
        if (c == '0' && (base == 0 || base == 16 || base == 2)) {
          int c2 = gw(r, &avail);
          int prefix = (c2 == 'x' || c2 == 'X') && base != 2 ? 16
                     : (c2 == 'b' || c2 == 'B') && (base == 2 || (base == 0 && r->c23)) ? 2 : 0;
          if (prefix) {
            int c3 = gw(r, &avail);
            if (dval(c3, prefix) >= 0) {
              base = prefix;
              c = c3;
            } else {
              ugw(r, c3, &avail);
              ugw(r, c2, &avail);
              if (base == 0) base = 8;
            }
          } else {
            ugw(r, c2, &avail);
            if (base == 0) base = 8;
          }
        } else if (base == 0)
          base = c == '0' ? 8 : 10;
        while (c != EOF && dval(c, base) >= 0) {
          unsigned d = (unsigned)dval(c, base);
          if (v > (ULLONG_MAX - d) / (unsigned)base) ovf = 1;
          v = v * (unsigned)base + d;
          ndig++;
          c = gw(r, &avail);
        }
        ugw(r, c, &avail);
        if (ndig == 0) goto out;
        int is_signed = conv == 'd' || conv == 'i';
        if (ovf) v = is_signed ? (neg ? (unsigned long long)LLONG_MIN : (unsigned long long)LLONG_MAX) : ULLONG_MAX;
        else if (neg) v = 0ull - v;
        if (!(flags & SF_SUPPRESS)) {
          void *dst = va_arg(ap, void *);
          if (conv == 'p') *(void **)dst = (void *)(uintptr_t)v;
          else if (len == -2) *(char *)dst = (char)v;
          else if (len == -1) *(short *)dst = (short)v;
          else if (len >= 1) *(long long *)dst = (long long)v;
          else *(int *)dst = (int)v;
          assigned++;
        }
        ok = 1;
        break;
      }
      case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': case 'a': case 'A': {
        if (skip_ws(r) == EOF) {
          failed_input = 1;
          goto out;
        }
        size_t cap = 64, n = 0;
        char *buf = malloc(cap);
        if (!buf) goto out;
        long avail = width;
        int c = gw(r, &avail);
        int digits = 0, special = 0;
#define PUSH(ch)                                                           \
  do {                                                                     \
    if (n + 2 > cap) {                                                     \
      cap *= 2;                                                            \
      char *nb = realloc(buf, cap);                                        \
      if (!nb) {                                                           \
        free(buf);                                                         \
        goto out;                                                          \
      }                                                                    \
      buf = nb;                                                            \
    }                                                                      \
    buf[n++] = (char)(ch);                                                 \
  } while (0)
        if (c == '+' || c == '-') {
          PUSH(c);
          c = gw(r, &avail);
        }
        if (c != EOF && ((c | 32) == 'i' || (c | 32) == 'n')) {
          const char *w = (c | 32) == 'i' ? "infinity" : "nan";
          size_t k = 0;
          while (w[k] && c != EOF && (c | 32) == w[k]) {
            PUSH(c);
            k++;
            c = gw(r, &avail);
            if (w[0] == 'i' && k == 3 && (c == EOF || (c | 32) != 'i')) break;
          }
          if ((w[0] == 'i' && (k == 3 || k == 8)) || (w[0] == 'n' && k == 3)) special = 1;
          else {
            ugw(r, c, &avail);
            while (k-- > 0) ugw(r, (unsigned char)buf[--n], &avail);
            free(buf);
            goto out;
          }
          if (w[0] == 'n' && c == '(') {
            PUSH(c);
            c = gw(r, &avail);
            while (c != EOF && c != ')' && (isalnum(c) || c == '_')) {
              PUSH(c);
              c = gw(r, &avail);
            }
            if (c == ')') {
              PUSH(c);
              c = gw(r, &avail);
            }
          }
        } else {
          int hex = 0;
          if (c == '0') {
            PUSH(c);
            digits = 1;
            c = gw(r, &avail);
            if (c == 'x' || c == 'X') {
              int c2 = gw(r, &avail);
              if (dval(c2, 16) >= 0 || c2 == '.') {
                PUSH(c);
                hex = 1;
                digits = 0;
                c = c2;
              } else
                ugw(r, c2, &avail);
            }
          }
          int base = hex ? 16 : 10;
          while (c != EOF && dval(c, base) >= 0) {
            PUSH(c);
            digits++;
            c = gw(r, &avail);
          }
          if (c == '.') {
            PUSH(c);
            c = gw(r, &avail);
            while (c != EOF && dval(c, base) >= 0) {
              PUSH(c);
              digits++;
              c = gw(r, &avail);
            }
          }
          if (digits && ((!hex && (c == 'e' || c == 'E')) || (hex && (c == 'p' || c == 'P')))) {
            int e1 = c, e2 = gw(r, &avail), e3 = EOF;
            if (e2 == '+' || e2 == '-') e3 = gw(r, &avail);
            int d = e3 != EOF ? e3 : e2;
            if (d != EOF && d >= '0' && d <= '9') {
              PUSH(e1);
              if (e3 != EOF) PUSH(e2);
              c = d;
              while (c != EOF && c >= '0' && c <= '9') {
                PUSH(c);
                c = gw(r, &avail);
              }
            } else {
              if (e3 != EOF) ugw(r, e3, &avail);
              if (e2 != EOF) ugw(r, e2, &avail);
              c = e1;
              ugw(r, c, &avail);
              c = EOF;
            }
          }
        }
        ugw(r, c, &avail);
        if (!special && !digits) {
          free(buf);
          goto out;
        }
        buf[n] = 0;
        if (!(flags & SF_SUPPRESS)) {
          void *dst = va_arg(ap, void *);
          int saved = errno;
          if (len == 0) *(float *)dst = __lc_strtof(buf, NULL);
          else *(double *)dst = __lc_strtod(buf, NULL);
          errno = saved;
          assigned++;
        }
        free(buf);
        ok = 1;
        break;
      }
      case 's': case 'c': case '[': {
        unsigned char set[256];
        int negset = 0;
        if (conv == '[') {
          memset(set, 0, sizeof set);
          if (*p == '^') {
            negset = 1;
            p++;
          }
          const char *start = p;
          if (*p == ']') {
            set[']'] = 1;
            p++;
          }
          while (*p && *p != ']') {
            if (*p == '-' && p != start && p[1] && p[1] != ']' && p > start) {
              unsigned char lo = (unsigned char)p[-1], hi = (unsigned char)p[1];
              for (unsigned ch = lo; ch <= hi; ch++) set[ch] = 1;
              p += 2;
            } else
              set[(unsigned char)*p++] = 1;
          }
          if (*p == ']') p++;
        }
        if (conv == 's') {
          if (skip_ws(r) == EOF) {
            failed_input = 1;
            goto out;
          }
        }
        if (conv == 'c' && !have_width) width = 1;
        int wide = len == 1;
        char *dst = NULL;
        wchar_t *wdst = NULL;
        size_t cap = 0, n = 0, wn = 0;
        if (!(flags & SF_SUPPRESS)) {
          if (flags & SF_ALLOC) {
            cap = 32;
            if (wide) {
              wdst = malloc(cap * sizeof(wchar_t));
              if (!wdst) goto out;
            } else {
              dst = malloc(cap);
              if (!dst) goto out;
            }
          } else {
            void *a = va_arg(ap, void *);
            if (wide) wdst = a;
            else dst = a;
          }
        }
        long left = width;
        int c;
        int got = 0;
        while (left > 0) {
          c = rd_get(r);
          if (c == EOF) break;
          if (conv == 's' && isspace(c)) {
            rd_unget(r, c);
            break;
          }
          if (conv == '[' && ((set[c] != 0) == negset)) {
            rd_unget(r, c);
            break;
          }
          if (wide) {
            unsigned cp;
            int used;
            if (scan_wchar_in(r, c, &cp, &used) < 0) goto out;
            if (!(flags & SF_SUPPRESS)) {
              if (flags & SF_ALLOC && wn + 2 > cap) {
                cap *= 2;
                wchar_t *nw = realloc(wdst, cap * sizeof(wchar_t));
                if (!nw) goto out;
                wdst = nw;
              }
              wdst[wn++] = (wchar_t)cp;
            }
          } else if (!(flags & SF_SUPPRESS)) {
            if ((flags & SF_ALLOC) && n + 2 > cap) {
              cap *= 2;
              char *nd = realloc(dst, cap);
              if (!nd) goto out;
              dst = nd;
            }
            dst[n++] = (char)c;
          }
          got++;
          left--;
        }
        if (got == 0) {
          if (flags & SF_ALLOC) {
            free(dst);
            free(wdst);
          }
          if (r->hit_eof && conv != 'c') failed_input = 1;
          else if (r->hit_eof) failed_input = 1;
          goto out;
        }
        if (!(flags & SF_SUPPRESS)) {
          if (conv != 'c') {
            if (wide) wdst[wn] = 0;
            else dst[n] = 0;
          }
          if (flags & SF_ALLOC) *va_arg(ap, void **) = wide ? (void *)wdst : (void *)dst;
          assigned++;
        }
        ok = 1;
        break;
      }
      default:
        goto out;
    }
    if (!ok) break;
    conv_done = 1;
  }
out:
  rd_finish(r);
  if (failed_input && assigned == 0 && !conv_done) return EOF;
  if (failed_input && assigned == 0) return conv_done ? 0 : EOF;
  return assigned;
}

static int file_scan(FILE *f, const char *fmt, va_list ap0, int c23) {
  va_list ap;
  va_copy(ap, ap0);
  rd r;
  memset(&r, 0, sizeof r);
  r.get = file_get;
  r.unget = file_unget;
  r.ctx = f;
  r.c23 = c23;
  flockfile(f);
  if (!(f->flags & F_RSTATE) && __lc_setup_read(f)) {
    funlockfile(f);
    va_end(ap);
    return EOF;
  }
  int n = vscan(&r, fmt, ap);
  funlockfile(f);
  va_end(ap);
  return n;
}
int vfscanf(FILE *restrict f, const char *restrict fmt, va_list ap) {
  return file_scan(f, fmt, ap, 0);
}
int fscanf(FILE *restrict f, const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vfscanf(f, fmt, ap);
  va_end(ap);
  return r;
}
int vscanf(const char *restrict fmt, va_list ap) { return vfscanf(stdin, fmt, ap); }
int scanf(const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vfscanf(stdin, fmt, ap);
  va_end(ap);
  return r;
}
static int string_scan(const char *s, const char *fmt, va_list ap0, int c23) {
  va_list ap;
  va_copy(ap, ap0);
  rd r;
  memset(&r, 0, sizeof r);
  r.get = str_get;
  r.unget = str_unget;
  r.sp = (const unsigned char *)s;
  r.c23 = c23;
  int n = vscan(&r, fmt, ap);
  va_end(ap);
  return n;
}
int vsscanf(const char *restrict s, const char *restrict fmt, va_list ap) {
  return string_scan(s, fmt, ap, 0);
}
int sscanf(const char *restrict s, const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsscanf(s, fmt, ap);
  va_end(ap);
  return r;
}

static char *w2u(const wchar_t *w) {
  size_t n = wcslen(w);
  char *s = malloc(n * 4 + 1);
  if (!s) return NULL;
  size_t k = 0;
  for (size_t i = 0; i < n; i++) {
    int m = __lc_utf8_encode((unsigned)w[i], s + k);
    if (m < 0) {
      free(s);
      return NULL;
    }
    k += (size_t)m;
  }
  s[k] = 0;
  return s;
}
static int wide_scan(const wchar_t *ws, const wchar_t *wfmt, va_list ap, int c23) {
  char *s = w2u(ws), *f = w2u(wfmt);
  int r = EOF;
  if (s && f) r = string_scan(s, f, ap, c23);
  free(s);
  free(f);
  return r;
}
int vswscanf(const wchar_t *restrict ws, const wchar_t *restrict wfmt, va_list ap) {
  return wide_scan(ws, wfmt, ap, 0);
}
int swscanf(const wchar_t *restrict ws, const wchar_t *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vswscanf(ws, fmt, ap);
  va_end(ap);
  return r;
}
/* The bytes of a file are those of its wide characters in UTF-8. */
static int wide_file_scan(FILE *f, const wchar_t *wfmt, va_list ap) {
  char *fmt = w2u(wfmt);
  int r = fmt ? file_scan(f, fmt, ap, 0) : EOF;
  free(fmt);
  return r;
}
int vfwscanf(FILE *restrict f, const wchar_t *restrict fmt, va_list ap) {
  return wide_file_scan(f, fmt, ap);
}
int vwscanf(const wchar_t *restrict fmt, va_list ap) { return wide_file_scan(stdin, fmt, ap); }
int fwscanf(FILE *restrict f, const wchar_t *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = wide_file_scan(f, fmt, ap);
  va_end(ap);
  return r;
}
int wscanf(const wchar_t *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = wide_file_scan(stdin, fmt, ap);
  va_end(ap);
  return r;
}

/* The functions that programs compiled as C23 use: %i accepts the 0b prefix. */
#define FORWARD(call)  \
  va_list ap;          \
  va_start(ap, fmt);   \
  int r = call;        \
  va_end(ap);          \
  return r;
int __andoc_c23_vfscanf(FILE *f, const char *fmt, va_list ap) { return file_scan(f, fmt, ap, 1); }
int __andoc_c23_vscanf(const char *fmt, va_list ap) { return file_scan(stdin, fmt, ap, 1); }
int __andoc_c23_vsscanf(const char *s, const char *fmt, va_list ap) {
  return string_scan(s, fmt, ap, 1);
}
int __andoc_c23_vswscanf(const wchar_t *s, const wchar_t *fmt, va_list ap) {
  return wide_scan(s, fmt, ap, 1);
}
int __andoc_c23_fscanf(FILE *f, const char *fmt, ...) { FORWARD(file_scan(f, fmt, ap, 1)) }
int __andoc_c23_scanf(const char *fmt, ...) { FORWARD(file_scan(stdin, fmt, ap, 1)) }
int __andoc_c23_sscanf(const char *s, const char *fmt, ...) { FORWARD(string_scan(s, fmt, ap, 1)) }
int __andoc_c23_swscanf(const wchar_t *s, const wchar_t *fmt, ...) {
  FORWARD(wide_scan(s, fmt, ap, 1))
}
