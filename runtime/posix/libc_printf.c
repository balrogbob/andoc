/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_printf.c - the printf formatting engine (all conversions, flags, widths,
 * precisions, positional arguments, exact %f/%e/%g/%a) and the string/fd based
 * members of the printf family. FILE based ones are in libc_stdio.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <limits.h>
#include <errno.h>
#include <wchar.h>
#include "libc_internal.h"

int __lc_dtoa_sig(double v, char *sig, int *dp);
int __lc_round_sig(char *sig, int n, int *dp, int keep);

#define FL_MINUS 1
#define FL_PLUS 2
#define FL_SPACE 4
#define FL_HASH 8
#define FL_ZERO 16
#define FL_QUOTE 32

enum { LEN_NONE, LEN_HH, LEN_H, LEN_L, LEN_LL, LEN_BIGL };
enum { T_NONE, T_INT, T_LONG, T_DBL, T_PTR };

typedef struct {
  int flags, width, prec; /* width/prec: -1 when absent */
  int wpos, ppos, pos;    /* positional indexes (0: next arg) */
  int len;
  int conv;
  const char *start, *end;
  int wstar, pstar;
} spec;

typedef union {
  unsigned long long i;
  double d;
  void *p;
} pxarg;

static int emit(struct px_out *o, const char *s, size_t n) {
  if (!n) return 0;
  if (o->put(o, s, n) < 0) {
    o->err = 1;
    return -1;
  }
  o->count += n;
  return 0;
}
static int pad(struct px_out *o, char c, long n) {
  char buf[64];
  if (n <= 0) return 0;
  memset(buf, c, n < 64 ? (size_t)n : 64);
  while (n > 0) {
    long k = n < 64 ? n : 64;
    if (emit(o, buf, (size_t)k)) return -1;
    n -= k;
  }
  return 0;
}

/* The C23 modifiers wN and wfN at *pp: LEN_HH, LEN_H, LEN_NONE or LEN_LL. */
int __lc_width_modifier(const char **pp) {
  const char *p = *pp + 1;
  int fast = *p == 'f', n = 0;
  p += fast;
  while (*p >= '0' && *p <= '9' && n < 1000) n = n * 10 + (*p++ - '0');
  *pp = p;
  size_t size = n == 8 ? 1 : n == 64 ? 8 : n == 16 ? (fast ? sizeof(int_fast16_t) : 2)
                                           : (fast ? sizeof(int_fast32_t) : 4);
  return size == 1 ? LEN_HH : size == 2 ? LEN_H : size == 4 ? LEN_NONE : LEN_LL;
}

/* Parse one conversion starting after '%'. Returns 0 on success. */
static void parse_spec(const char *p, spec *sp) {
  memset(sp, 0, sizeof *sp);
  sp->width = sp->prec = -1;
  sp->start = p - 1;
  const char *q = p;
  int n = 0;
  while (*q >= '0' && *q <= '9') n = n * 10 + (*q++ - '0');
  if (q != p && *q == '$') {
    sp->pos = n;
    p = q + 1;
  }
  for (;; p++) {
    switch (*p) {
      case '-': sp->flags |= FL_MINUS; continue;
      case '+': sp->flags |= FL_PLUS; continue;
      case ' ': sp->flags |= FL_SPACE; continue;
      case '#': sp->flags |= FL_HASH; continue;
      case '0': sp->flags |= FL_ZERO; continue;
      case '\'': sp->flags |= FL_QUOTE; continue;
    }
    break;
  }
  if (*p == '*') {
    p++;
    sp->wstar = 1;
    q = p;
    n = 0;
    while (*q >= '0' && *q <= '9') n = n * 10 + (*q++ - '0');
    if (q != p && *q == '$') {
      sp->wpos = n;
      p = q + 1;
    }
  } else if (*p >= '0' && *p <= '9') {
    long w = 0;
    while (*p >= '0' && *p <= '9') {
      if (w < INT_MAX / 10) w = w * 10 + (*p - '0');
      p++;
    }
    sp->width = (int)w;
  }
  if (*p == '.') {
    p++;
    if (*p == '*') {
      p++;
      sp->pstar = 1;
      q = p;
      n = 0;
      while (*q >= '0' && *q <= '9') n = n * 10 + (*q++ - '0');
      if (q != p && *q == '$') {
        sp->ppos = n;
        p = q + 1;
      }
    } else {
      long pr = 0;
      while (*p >= '0' && *p <= '9') {
        if (pr < INT_MAX / 10) pr = pr * 10 + (*p - '0');
        p++;
      }
      sp->prec = (int)pr;
    }
  }
  for (;;) {
    switch (*p) {
      case 'h': sp->len = sp->len == LEN_H ? LEN_HH : LEN_H; p++; continue;
      case 'l': sp->len = sp->len == LEN_L ? LEN_LL : LEN_L; p++; continue;
      case 'L': sp->len = LEN_BIGL; p++; continue;
      case 'q': case 'j': case 'z': case 'Z': case 't': sp->len = LEN_LL; p++; continue;
      case 'w': sp->len = __lc_width_modifier(&p); continue;
    }
    break;
  }
  sp->conv = (unsigned char)*p;
  sp->end = *p ? p + 1 : p;
}

static int arg_type(const spec *sp) {
  switch (sp->conv) {
    case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': case 'b': case 'B':
      return sp->len >= LEN_L ? T_LONG : T_INT;
    case 'c': case 'C': return T_INT;
    case 's': case 'S': case 'p': case 'n': return T_PTR;
    case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': return T_DBL;
  }
  return T_NONE;
}

#define MAXPOS 128

static int emit_utf8_wc(struct px_out *o, unsigned wc) {
  char b[8];
  int n = __lc_utf8_encode(wc, b);
  if (n < 0) {
    errno = EILSEQ;
    o->err = 1;
    return -1;
  }
  return emit(o, b, (size_t)n);
}

/* integer conversions */
static int fmt_int(struct px_out *o, const spec *sp, unsigned long long v, int is_signed) {
  char tmp[64];
  int i = sizeof tmp;
  int neg = 0;
  const char *prefix = "";
  size_t plen = 0;
  int base = 10;
  int upper = 0;
  switch (sp->conv) {
    case 'o': base = 8; break;
    case 'x': base = 16; break;
    case 'X': base = 16; upper = 1; break;
    case 'b': base = 2; break;
    case 'B': base = 2; upper = 1; break;
  }
  if (is_signed) {
    long long sv = (long long)v;
    if (sv < 0) {
      neg = 1;
      v = 0ull - v;
    }
  }
  unsigned long long u = v;
  const char *digs = upper ? "0123456789ABCDEF" : "0123456789abcdef";
  if (u == 0) tmp[--i] = '0';
  while (u) {
    tmp[--i] = digs[u % (unsigned)base];
    u /= (unsigned)base;
  }
  int nd = (int)sizeof tmp - i;
  int prec = sp->prec;
  int zeros = 0;
  if (prec >= 0 && prec > nd) zeros = prec - nd;
  if (prec == 0 && v == 0) nd = 0;
  if (sp->flags & FL_HASH) {
    if (base == 8 && zeros == 0 && (nd == 0 || tmp[i] != '0')) zeros = 1;
    if ((base == 16 || base == 2) && v != 0) {
      prefix = base == 2 ? upper ? "0B" : "0b" : upper ? "0X" : "0x";
      plen = 2;
    }
  }
  char sign = 0;
  if (is_signed) {
    if (neg) sign = '-';
    else if (sp->flags & FL_PLUS) sign = '+';
    else if (sp->flags & FL_SPACE) sign = ' ';
  }
  long total = (sign ? 1 : 0) + (long)plen + zeros + nd;
  long padn = sp->width > total ? sp->width - total : 0;
  int zp = (sp->flags & FL_ZERO) && !(sp->flags & FL_MINUS) && prec < 0;
  if (!(sp->flags & FL_MINUS) && !zp && pad(o, ' ', padn)) return -1;
  if (sign && emit(o, &sign, 1)) return -1;
  if (plen && emit(o, prefix, plen)) return -1;
  if (zp && pad(o, '0', padn)) return -1;
  if (pad(o, '0', zeros)) return -1;
  if (nd && emit(o, tmp + i, (size_t)nd)) return -1;
  if ((sp->flags & FL_MINUS) && pad(o, ' ', padn)) return -1;
  return 0;
}

/* Padding wrapper for already-built text: sign/prefix first, then body. */
static int emit_num_text(struct px_out *o, const spec *sp, const char *pre, size_t prelen,
                         const char *body, size_t blen, int allow_zero) {
  long total = (long)(prelen + blen);
  long padn = sp->width > total ? sp->width - total : 0;
  int zp = allow_zero && (sp->flags & FL_ZERO) && !(sp->flags & FL_MINUS);
  if (!(sp->flags & FL_MINUS) && !zp && pad(o, ' ', padn)) return -1;
  if (prelen && emit(o, pre, prelen)) return -1;
  if (zp && pad(o, '0', padn)) return -1;
  if (blen && emit(o, body, blen)) return -1;
  if ((sp->flags & FL_MINUS) && pad(o, ' ', padn)) return -1;
  return 0;
}

/* %f body: integer part, optional point, prec fraction digits */
static size_t build_f(char *o, const char *sig, int n, int dp, int prec, int hash) {
  char *p = o;
  if (dp <= 0) *p++ = '0';
  else
    for (int i = 0; i < dp; i++) *p++ = i < n ? sig[i] : '0';
  if (prec > 0 || hash) *p++ = '.';
  for (int j = 0; j < prec; j++) {
    int idx = dp + j;
    *p++ = (idx >= 0 && idx < n) ? sig[idx] : '0';
  }
  return (size_t)(p - o);
}

static size_t build_e(char *o, const char *sig, int n, int dp, int prec, int hash, int upper) {
  char *p = o;
  *p++ = n ? sig[0] : '0';
  if (prec > 0 || hash) *p++ = '.';
  for (int j = 1; j <= prec; j++) *p++ = j < n ? sig[j] : '0';
  int x = n ? dp - 1 : 0;
  *p++ = upper ? 'E' : 'e';
  *p++ = x < 0 ? '-' : '+';
  if (x < 0) x = -x;
  char t[8];
  int k = 0;
  do t[k++] = (char)('0' + x % 10), x /= 10; while (x);
  if (k < 2) t[k++] = '0';
  while (k) *p++ = t[--k];
  return (size_t)(p - o);
}

static int fmt_hexfloat(struct px_out *o, const spec *sp, double v, int neg) {
  int upper = sp->conv == 'A';
  uint64_t bits;
  memcpy(&bits, &v, 8);
  int e = (int)((bits >> 52) & 0x7ff);
  uint64_t m = bits & 0xfffffffffffffull;
  int lead, exp2;
  if (e == 0) {
    lead = 0;
    exp2 = m ? -1022 : 0;
  } else {
    lead = 1;
    exp2 = e - 1023;
  }
  int prec = sp->prec;
  int nh = 13;
  if (prec >= 0 && prec < 13) {
    int drop = (13 - prec) * 4;
    uint64_t rem = m & ((1ull << drop) - 1);
    uint64_t half = 1ull << (drop - 1);
    m >>= drop;
    if (rem > half || (rem == half && ((m & 1) || (prec == 0 && (lead & 1))))) m++;
    if (prec == 0) {
      lead += (int)m;
      m = 0;
    } else if (m >> (prec * 4)) {
      m &= (1ull << (prec * 4)) - 1;
      lead++;
    }
    nh = prec;
  } else {
    if (prec < 0)
      while (nh > 0 && (m & 0xf) == 0) m >>= 4, nh--;
  }
  char body[64];
  char *p = body;
  const char *digs = upper ? "0123456789ABCDEF" : "0123456789abcdef";
  *p++ = '0';
  *p++ = upper ? 'X' : 'x';
  *p++ = (char)('0' + lead);
  if (nh > 0 || prec > 0 || (sp->flags & FL_HASH)) *p++ = '.';
  for (int i = nh - 1; i >= 0; i--) *p++ = digs[(m >> (i * 4)) & 0xf];
  int extra = prec > nh ? prec - nh : 0;
  *p++ = upper ? 'P' : 'p';
  int x = exp2;
  *p++ = x < 0 ? '-' : '+';
  if (x < 0) x = -x;
  char t[8];
  int k = 0;
  do t[k++] = (char)('0' + x % 10), x /= 10; while (x);
  while (k) *p++ = t[--k];
  /* assemble with zero extension inserted before the exponent */
  char sign = neg ? '-' : (sp->flags & FL_PLUS) ? '+' : (sp->flags & FL_SPACE) ? ' ' : 0;
  size_t blen = (size_t)(p - body);
  size_t expstart = blen;
  for (size_t i = 0; i < blen; i++)
    if (body[i] == 'p' || body[i] == 'P') expstart = i;
  long total = (sign ? 1 : 0) + (long)blen + extra;
  long padn = sp->width > total ? sp->width - total : 0;
  int zp = (sp->flags & FL_ZERO) && !(sp->flags & FL_MINUS);
  if (!(sp->flags & FL_MINUS) && !zp && pad(o, ' ', padn)) return -1;
  if (sign && emit(o, &sign, 1)) return -1;
  if (emit(o, body, 2)) return -1;
  if (zp && pad(o, '0', padn)) return -1;
  if (emit(o, body + 2, expstart - 2)) return -1;
  if (pad(o, '0', extra)) return -1;
  if (emit(o, body + expstart, blen - expstart)) return -1;
  if ((sp->flags & FL_MINUS) && pad(o, ' ', padn)) return -1;
  return 0;
}

static int fmt_float(struct px_out *o, const spec *sp, double v) {
  uint64_t bits;
  memcpy(&bits, &v, 8);
  int neg = (int)(bits >> 63);
  int conv = sp->conv;
  int upper = conv == 'F' || conv == 'E' || conv == 'G' || conv == 'A';
  char sign = neg ? '-' : (sp->flags & FL_PLUS) ? '+' : (sp->flags & FL_SPACE) ? ' ' : 0;
  if (((bits >> 52) & 0x7ff) == 0x7ff) {
    const char *t = (bits & 0xfffffffffffffull) ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
    return emit_num_text(o, sp, sign ? &sign : "", sign ? 1 : 0, t, 3, 0);
  }
  if (conv == 'a' || conv == 'A') return fmt_hexfloat(o, sp, v, neg);
  if (neg) v = -v;
  char sig_small[800];
  char *sig = sig_small;
  int dp = 0;
  int n = __lc_dtoa_sig(v, sig, &dp);
  int prec = sp->prec < 0 ? 6 : sp->prec;
  int hash = (sp->flags & FL_HASH) != 0;
  int style; /* 'f' or 'e' */
  int eprec = prec;
  switch (conv) {
    case 'f': case 'F':
      style = 'f';
      n = __lc_round_sig(sig, n, &dp, dp + prec);
      break;
    case 'e': case 'E':
      style = 'e';
      n = __lc_round_sig(sig, n, &dp, prec + 1);
      break;
    default: { /* g */
      int P = sp->prec < 0 ? 6 : sp->prec == 0 ? 1 : sp->prec;
      n = __lc_round_sig(sig, n, &dp, P);
      int X = n ? dp - 1 : 0;
      if (P > X && X >= -4) {
        style = 'f';
        prec = P - 1 - X;
        if (!hash) {
          int used = n - dp;
          prec = used > 0 ? used : 0;
        }
      } else {
        style = 'e';
        eprec = P - 1;
        if (!hash) eprec = n > 1 ? n - 1 : 0;
      }
    }
  }
  size_t cap = (size_t)(style == 'f' ? (dp > 0 ? dp : 1) + prec + 4 : (eprec + 16));
  char stackbuf[1024];
  char *buf = cap <= sizeof stackbuf ? stackbuf : malloc(cap);
  if (!buf) {
    errno = ENOMEM;
    o->err = 1;
    return -1;
  }
  size_t len = style == 'f' ? build_f(buf, sig, n, dp, prec, hash)
                            : build_e(buf, sig, n, dp, eprec, hash, upper);
  int rc = emit_num_text(o, sp, sign ? &sign : "", sign ? 1 : 0, buf, len, 1);
  if (buf != stackbuf) free(buf);
  return rc;
}

static int fmt_str(struct px_out *o, const spec *sp, const char *s, int wide) {
  size_t len = 0;
  int prec = sp->prec;
  if (!wide) {
    if (!s) {
      if (prec < 0 || prec >= 6) s = "(null)";
      else s = "";
    }
    if (prec >= 0) {
      while (len < (size_t)prec && s[len]) len++;
    } else
      len = strlen(s);
    long padn = sp->width > (long)len ? sp->width - (long)len : 0;
    if (!(sp->flags & FL_MINUS) && pad(o, ' ', padn)) return -1;
    if (emit(o, s, len)) return -1;
    if ((sp->flags & FL_MINUS) && pad(o, ' ', padn)) return -1;
    return 0;
  }
  const wchar_t *w = (const wchar_t *)s;
  if (!w) {
    return fmt_str(o, sp, NULL, 0);
  }
  /* convert to UTF-8, honouring the byte precision without splitting a char */
  size_t cap = 0;
  for (const wchar_t *q = w; *q; q++) cap += 4;
  char *tmp = malloc(cap + 1);
  if (!tmp) {
    errno = ENOMEM;
    o->err = 1;
    return -1;
  }
  size_t k = 0;
  for (; *w; w++) {
    char b[8];
    int n = __lc_utf8_encode((unsigned)*w, b);
    if (n < 0) {
      free(tmp);
      errno = EILSEQ;
      o->err = 1;
      return -1;
    }
    if (prec >= 0 && k + (size_t)n > (size_t)prec) break;
    memcpy(tmp + k, b, (size_t)n);
    k += (size_t)n;
  }
  long padn = sp->width > (long)k ? sp->width - (long)k : 0;
  int rc = 0;
  if (!(sp->flags & FL_MINUS) && pad(o, ' ', padn)) rc = -1;
  if (!rc && emit(o, tmp, k)) rc = -1;
  if (!rc && (sp->flags & FL_MINUS) && pad(o, ' ', padn)) rc = -1;
  free(tmp);
  return rc;
}

static int fmt_char(struct px_out *o, const spec *sp, unsigned wc, int wide) {
  char b[8];
  int n;
  if (wide) {
    n = __lc_utf8_encode(wc, b);
    if (n < 0) {
      errno = EILSEQ;
      o->err = 1;
      return -1;
    }
  } else {
    b[0] = (char)wc;
    n = 1;
  }
  long padn = sp->width > n ? sp->width - n : 0;
  if (!(sp->flags & FL_MINUS) && pad(o, ' ', padn)) return -1;
  if (emit(o, b, (size_t)n)) return -1;
  if ((sp->flags & FL_MINUS) && pad(o, ' ', padn)) return -1;
  return 0;
}

int __lc_vformat(struct px_out *o, const char *fmt, va_list ap0) {
  va_list ap;
  va_copy(ap, ap0);
  pxarg posargs[MAXPOS + 1];
  int types[MAXPOS + 1];
  int positional = 0;
  memset(types, 0, sizeof types);
  /* pre-pass: positional? */
  for (const char *p = fmt; *p; p++) {
    if (*p != '%') continue;
    if (p[1] == '%') {
      p++;
      continue;
    }
    spec sp;
    parse_spec(p + 1, &sp);
    if (sp.pos || sp.wpos || sp.ppos) {
      positional = 1;
      if (sp.pos > MAXPOS || sp.wpos > MAXPOS || sp.ppos > MAXPOS) {
        errno = EINVAL;
        va_end(ap);
        return -1;
      }
      if (sp.wpos) types[sp.wpos] = T_INT;
      if (sp.ppos) types[sp.ppos] = T_INT;
      if (sp.pos) {
        int t = arg_type(&sp);
        if (t && !types[sp.pos]) types[sp.pos] = t;
      }
    }
    p = sp.end - 1;
    if (!*p) break;
  }
  if (positional) {
    for (int i = 1; i <= MAXPOS; i++) {
      switch (types[i]) {
        case T_INT: posargs[i].i = (unsigned long long)(long long)va_arg(ap, int); break;
        case T_LONG: posargs[i].i = va_arg(ap, unsigned long long); break;
        case T_DBL: posargs[i].d = va_arg(ap, double); break;
        case T_PTR: posargs[i].p = va_arg(ap, void *); break;
        default: posargs[i].i = 0; break;
      }
    }
  }
#define NEXT_INT() (positional ? (int)posargs[cur_pos].i : va_arg(ap, int))
  int rc = 0;
  const char *p = fmt;
  while (*p) {
    const char *lit = p;
    while (*p && *p != '%') p++;
    if (p > lit && emit(o, lit, (size_t)(p - lit))) {
      rc = -1;
      break;
    }
    if (!*p) break;
    if (p[1] == '%') {
      if (emit(o, "%", 1)) {
        rc = -1;
        break;
      }
      p += 2;
      continue;
    }
    spec sp;
    parse_spec(p + 1, &sp);
    const char *next = sp.end;
    int cur_pos;
    if (sp.wstar) {
      cur_pos = sp.wpos;
      int w = NEXT_INT();
      if (w < 0) {
        sp.flags |= FL_MINUS;
        w = -w;
      }
      sp.width = w;
    }
    if (sp.pstar) {
      cur_pos = sp.ppos;
      int pr = NEXT_INT();
      sp.prec = pr < 0 ? -1 : pr;
    }
    if (sp.flags & FL_MINUS) sp.flags &= ~FL_ZERO;
    cur_pos = sp.pos;
    int conv = sp.conv;
    int res = 0;
    switch (conv) {
      case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': case 'b': case 'B': {
        unsigned long long v;
        int is_signed = conv == 'd' || conv == 'i';
        if (arg_type(&sp) == T_LONG) v = positional ? posargs[cur_pos].i : va_arg(ap, unsigned long long);
        else {
          int iv = positional ? (int)posargs[cur_pos].i : va_arg(ap, int);
          if (sp.len == LEN_HH) v = is_signed ? (unsigned long long)(long long)(signed char)iv : (unsigned char)iv;
          else if (sp.len == LEN_H) v = is_signed ? (unsigned long long)(long long)(short)iv : (unsigned short)iv;
          else v = is_signed ? (unsigned long long)(long long)iv : (unsigned int)iv;
        }
        res = fmt_int(o, &sp, v, is_signed);
        break;
      }
      case 'c': case 'C': {
        int iv = positional ? (int)posargs[cur_pos].i : va_arg(ap, int);
        res = fmt_char(o, &sp, (unsigned)iv, conv == 'C' || sp.len == LEN_L);
        break;
      }
      case 's': case 'S': {
        const char *s = positional ? (const char *)posargs[cur_pos].p : va_arg(ap, const char *);
        res = fmt_str(o, &sp, s, conv == 'S' || sp.len == LEN_L);
        break;
      }
      case 'p': {
        void *v = positional ? posargs[cur_pos].p : va_arg(ap, void *);
        if (!v) {
          spec s2 = sp;
          s2.prec = -1;
          s2.flags &= ~FL_ZERO;
          res = fmt_str(&*o, &s2, "(nil)", 0);
        } else {
          spec s2 = sp;
          s2.conv = 'x';
          s2.flags |= FL_HASH;
          res = fmt_int(o, &s2, (unsigned long long)(uintptr_t)v, 0);
        }
        break;
      }
      case 'n': {
        void *v = positional ? posargs[cur_pos].p : va_arg(ap, void *);
        size_t c = o->count;
        if (v) {
          if (sp.len == LEN_HH) *(signed char *)v = (signed char)c;
          else if (sp.len == LEN_H) *(short *)v = (short)c;
          else if (sp.len >= LEN_L) *(long *)v = (long)c;
          else *(int *)v = (int)c;
        }
        break;
      }
      case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
        double d = positional ? posargs[cur_pos].d : va_arg(ap, double);
        res = fmt_float(o, &sp, d);
        break;
      }
      case '%':
        res = emit(o, "%", 1);
        break;
      case 'm': {
        spec s2 = sp;
        res = fmt_str(o, &s2, strerror(errno), 0);
        break;
      }
      default:
        /* unknown conversion: print it as written */
        res = emit(o, sp.start, (size_t)(next - sp.start));
        break;
    }
    if (res < 0) {
      rc = -1;
      break;
    }
    p = next;
    if (!*sp.end && conv == 0) break;
  }
  va_end(ap);
  if (rc < 0 || o->err) return -1;
  if (o->count > (size_t)INT_MAX) {
    errno = EOVERFLOW;
    return -1;
  }
  return (int)o->count;
}

/* ---- string and fd sinks ---- */

struct sbuf {
  char *buf;
  size_t cap, pos;
};

static int put_str(struct px_out *o, const char *s, size_t n) {
  struct sbuf *b = o->ctx;
  if (b->pos < b->cap) {
    size_t k = b->cap - b->pos;
    if (k > n) k = n;
    memcpy(b->buf + b->pos, s, k);
  }
  b->pos += n;
  return 0;
}

int vsnprintf(char *restrict s, size_t n, const char *restrict fmt, va_list ap) {
  struct sbuf b = {s, n ? n - 1 : 0, 0};
  struct px_out o = {put_str, &b, 0, 0};
  int r = __lc_vformat(&o, fmt, ap);
  if (n) s[b.pos < b.cap ? b.pos : b.cap] = 0;
  return r;
}
int vsprintf(char *restrict s, const char *restrict fmt, va_list ap) {
  return vsnprintf(s, (size_t)INT_MAX + 1, fmt, ap);
}
int snprintf(char *restrict s, size_t n, const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(s, n, fmt, ap);
  va_end(ap);
  return r;
}
int sprintf(char *restrict s, const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(s, (size_t)INT_MAX + 1, fmt, ap);
  va_end(ap);
  return r;
}

struct gbuf {
  char *buf;
  size_t cap, len;
};
static int put_grow(struct px_out *o, const char *s, size_t n) {
  struct gbuf *b = o->ctx;
  if (b->len + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap * 2 : 128;
    while (nc < b->len + n + 1) nc *= 2;
    char *nb = realloc(b->buf, nc);
    if (!nb) {
      errno = ENOMEM;
      return -1;
    }
    b->buf = nb;
    b->cap = nc;
  }
  memcpy(b->buf + b->len, s, n);
  b->len += n;
  b->buf[b->len] = 0;
  return 0;
}

int vasprintf(char **restrict out, const char *restrict fmt, va_list ap) {
  struct gbuf b = {0, 0, 0};
  struct px_out o = {put_grow, &b, 0, 0};
  int r = __lc_vformat(&o, fmt, ap);
  if (r < 0) {
    free(b.buf);
    *out = NULL;
    return -1;
  }
  if (!b.buf) {
    b.buf = malloc(1);
    if (!b.buf) return -1;
    b.buf[0] = 0;
  }
  *out = b.buf;
  return r;
}
int asprintf(char **restrict out, const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vasprintf(out, fmt, ap);
  va_end(ap);
  return r;
}
int vdprintf(int fd, const char *restrict fmt, va_list ap) {
  char *s;
  int r = vasprintf(&s, fmt, ap);
  if (r < 0) return -1;
  size_t done = 0;
  while (done < (size_t)r) {
    ssize_t w = write(fd, s + done, (size_t)r - done);
    if (w < 0) {
      free(s);
      return -1;
    }
    done += (size_t)w;
  }
  free(s);
  return r;
}
int dprintf(int fd, const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vdprintf(fd, fmt, ap);
  va_end(ap);
  return r;
}

/* ---- wide-character printf: format as UTF-8, then widen ---- */

static char *wide_to_utf8(const wchar_t *w, size_t n) {
  char *s = malloc(n * 4 + 1);
  if (!s) return NULL;
  size_t k = 0;
  for (size_t i = 0; i < n && w[i]; i++) {
    int m = __lc_utf8_encode((unsigned)w[i], s + k);
    if (m < 0) {
      free(s);
      errno = EILSEQ;
      return NULL;
    }
    k += (size_t)m;
  }
  s[k] = 0;
  return s;
}

int vswprintf(wchar_t *restrict ws, size_t n, const wchar_t *restrict wfmt, va_list ap) {
  size_t fl = 0;
  while (wfmt[fl]) fl++;
  char *fmt = wide_to_utf8(wfmt, fl);
  if (!fmt) return -1;
  char *out;
  int r = vasprintf(&out, fmt, ap);
  free(fmt);
  if (r < 0) return -1;
  size_t k = 0;
  const char *p = out;
  size_t left = (size_t)r;
  while (left) {
    unsigned cp;
    int l = __lc_utf8_decode(p, left, &cp);
    if (l <= 0) {
      free(out);
      errno = EILSEQ;
      return -1;
    }
    if (k + 1 >= n) {
      free(out);
      if (n) ws[n - 1] = 0;
      return -1;
    }
    ws[k++] = (wchar_t)cp;
    p += l;
    left -= (size_t)l;
  }
  if (n) ws[k] = 0;
  free(out);
  return (int)k;
}
int swprintf(wchar_t *restrict ws, size_t n, const wchar_t *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vswprintf(ws, n, fmt, ap);
  va_end(ap);
  return r;
}
