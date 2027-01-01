/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_dtoa.c - exact binary <-> decimal conversion with a small bignum.
 *
 *  __lc_dtoa_sig   a double's exact decimal digits
 *  __lc_round_sig  correctly rounded (to nearest, ties to even) decimal digits
 *  __lc_strtod / __lc_strtof   correctly rounded decimal and hex float parsing
 *
 * Nothing here approximates: values are held as big integers and rounded once. */
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include "libc_internal.h"

#define BN 160
typedef struct {
  uint32_t w[BN];
  int n;
} big;

static void b_set(big *b, uint64_t v) {
  b->n = 0;
  while (v) {
    b->w[b->n++] = (uint32_t)v;
    v >>= 32;
  }
}
static void b_mul_small(big *b, uint32_t m) {
  if (m == 0) {
    b->n = 0;
    return;
  }
  uint64_t c = 0;
  for (int i = 0; i < b->n; i++) {
    uint64_t t = (uint64_t)b->w[i] * m + c;
    b->w[i] = (uint32_t)t;
    c = t >> 32;
  }
  if (c) b->w[b->n++] = (uint32_t)c;
}
static void b_add_small(big *b, uint32_t a) {
  uint64_t c = a;
  for (int i = 0; i < b->n && c; i++) {
    uint64_t t = (uint64_t)b->w[i] + c;
    b->w[i] = (uint32_t)t;
    c = t >> 32;
  }
  if (c) b->w[b->n++] = (uint32_t)c;
}
static void b_shl(big *b, int bits) {
  if (b->n == 0 || bits <= 0) return;
  int ws = bits / 32, bs = bits % 32, n = b->n;
  if (bs == 0) {
    for (int i = n - 1; i >= 0; i--) b->w[i + ws] = b->w[i];
  } else {
    b->w[n + ws] = b->w[n - 1] >> (32 - bs);
    for (int i = n - 1; i > 0; i--) b->w[i + ws] = (b->w[i] << bs) | (b->w[i - 1] >> (32 - bs));
    b->w[ws] = b->w[0] << bs;
  }
  for (int i = 0; i < ws; i++) b->w[i] = 0;
  b->n = n + ws + (bs ? 1 : 0);
  while (b->n && b->w[b->n - 1] == 0) b->n--;
}
static void b_shr1(big *b) {
  uint32_t c = 0;
  for (int i = b->n - 1; i >= 0; i--) {
    uint32_t nc = b->w[i] & 1;
    b->w[i] = (b->w[i] >> 1) | (c << 31);
    c = nc;
  }
  while (b->n && b->w[b->n - 1] == 0) b->n--;
}
static int b_cmp(const big *a, const big *b) {
  if (a->n != b->n) return a->n < b->n ? -1 : 1;
  for (int i = a->n - 1; i >= 0; i--)
    if (a->w[i] != b->w[i]) return a->w[i] < b->w[i] ? -1 : 1;
  return 0;
}
static void b_sub(big *a, const big *b) { /* a >= b */
  int64_t borrow = 0;
  for (int i = 0; i < a->n; i++) {
    int64_t t = (int64_t)a->w[i] - borrow - (i < b->n ? b->w[i] : 0);
    if (t < 0) {
      t += (int64_t)1 << 32;
      borrow = 1;
    } else
      borrow = 0;
    a->w[i] = (uint32_t)t;
  }
  while (a->n && a->w[a->n - 1] == 0) a->n--;
}
static int b_bitlen(const big *b) {
  if (!b->n) return 0;
  return (b->n - 1) * 32 + (32 - __builtin_clz(b->w[b->n - 1]));
}
static uint32_t b_divmod_small(big *b, uint32_t d) {
  uint64_t r = 0;
  for (int i = b->n - 1; i >= 0; i--) {
    uint64_t cur = (r << 32) | b->w[i];
    b->w[i] = (uint32_t)(cur / d);
    r = cur % d;
  }
  while (b->n && b->w[b->n - 1] == 0) b->n--;
  return (uint32_t)r;
}
static void b_mul_pow(big *b, uint32_t base, int chunk_digits, uint32_t chunk, int k) {
  (void)base;
  while (k >= chunk_digits) {
    b_mul_small(b, chunk);
    k -= chunk_digits;
  }
  if (k) {
    uint32_t m = 1;
    while (k--) m *= base;
    b_mul_small(b, m);
  }
}
static void b_mul_pow10(big *b, int k) { b_mul_pow(b, 10, 9, 1000000000u, k); }
static void b_mul_pow5(big *b, int k) { b_mul_pow(b, 5, 13, 1220703125u, k); }

/* ---- exact digits of a positive finite double ---- */

int __lc_dtoa_sig(double v, char *sig, int *dp) {
  uint64_t bits;
  memcpy(&bits, &v, 8);
  int e = (int)((bits >> 52) & 0x7ff);
  uint64_t m = bits & 0xfffffffffffffull;
  int e2;
  if (e == 0) e2 = -1074;
  else {
    m |= 1ull << 52;
    e2 = e - 1075;
  }
  if (m == 0) {
    *dp = 0;
    return 0;
  }
  while ((m & 1) == 0 && e2 < 0) {
    m >>= 1;
    e2++;
  }
  big b;
  b_set(&b, m);
  int k = 0;
  if (e2 >= 0) b_shl(&b, e2);
  else {
    b_mul_pow5(&b, -e2);
    k = -e2;
  }
  /* base 1e9 limbs, least significant first */
  uint32_t limb[BN * 4 / 3 + 4];
  int nl = 0;
  while (b.n) limb[nl++] = b_divmod_small(&b, 1000000000u);
  int L = 0;
  char *o = sig;
  for (int i = nl - 1; i >= 0; i--) {
    uint32_t x = limb[i];
    char t[9];
    for (int j = 8; j >= 0; j--) {
      t[j] = (char)('0' + x % 10);
      x /= 10;
    }
    int start = 0;
    if (i == nl - 1)
      while (start < 8 && t[start] == '0') start++;
    for (int j = start; j < 9; j++) o[L++] = t[j];
  }
  *dp = L - k;
  while (L > 0 && sig[L - 1] == '0') L--;
  return L;
}

/* Round sig[0..n) (value 0.sig * 10^dp) keeping `keep` digits; returns the new
 * digit count. Digits beyond `keep` decide: > half up, < half down, exactly
 * half goes to the even neighbour. */
int __lc_round_sig(char *sig, int n, int *dp, int keep) {
  if (keep >= n) return n;
  if (keep < 0) return 0;
  int up;
  if (keep == 0) {
    up = sig[0] > '5' || (sig[0] == '5' && n > 1);
    if (!up) return 0;
    sig[0] = '1';
    *dp += 1;
    return 1;
  }
  char d = sig[keep];
  if (d > '5') up = 1;
  else if (d < '5') up = 0;
  else if (keep + 1 < n) up = 1;
  else up = (sig[keep - 1] - '0') & 1;
  n = keep;
  if (up) {
    int i = n - 1;
    while (i >= 0 && sig[i] == '9') i--;
    if (i < 0) {
      sig[0] = '1';
      *dp += 1;
      return 1;
    }
    sig[i]++;
    n = i + 1;
  }
  while (n > 0 && sig[n - 1] == '0') n--;
  return n;
}

/* ---- binary rounding ---- */

/* value = (q + frac) * 2^-s with frac in [0,1) (sticky: frac > 0), q != 0.
 * Rounds to `mb` significant bits (to nearest, ties to even) honouring the
 * smallest normal exponent `emin`. Result = mant * 2^ulp. */
static void round_bin(uint64_t q, int s, int sticky, int mb, int emin, uint64_t *mant, int *ulp_out, int *inexact) {
  int lenq = 64 - __builtin_clzll(q);
  int ee = lenq - 1 - s;
  int ulp = ee - (mb - 1);
  int ulpmin = emin - (mb - 1);
  if (ulp < ulpmin) ulp = ulpmin;
  int drop = ulp + s;
  uint64_t m;
  *inexact = sticky;
  if (drop <= 0) m = q << (-drop);
  else if (drop >= 64) {
    m = 0;
    *inexact = 1;
  } else {
    m = q >> drop;
    uint64_t rem = q & ((1ull << drop) - 1);
    uint64_t half = 1ull << (drop - 1);
    if (rem) *inexact = 1;
    if (rem > half || (rem == half && (sticky || (m & 1)))) m++;
  }
  if (m >> mb) {
    m >>= 1;
    ulp++;
  }
  /* range error (as glibc reports it): inexact, and still below the smallest
   * normal number after rounding to full precision with unbounded exponent */
  {
    int tiny = 0;
    if (ee < emin) {
      int dropf = lenq - mb;
      uint64_t mf = dropf > 0 ? q >> dropf : q << -dropf;
      if (dropf > 0) {
        uint64_t rem = q & ((1ull << dropf) - 1), half = 1ull << (dropf - 1);
        if (rem > half || (rem == half && (sticky || (mf & 1)))) mf++;
      }
      tiny = (ee + ((mf >> mb) ? 1 : 0)) < emin;
    }
    *inexact = *inexact && tiny;
  }
  *mant = m;
  *ulp_out = ulp;
}

static uint64_t pack(uint64_t mant, int ulp, int isfloat, int *overflow) {
  *overflow = 0;
  if (!isfloat) {
    if (mant == 0) return 0;
    if (mant >> 52) {
      int e = ulp + 52;
      if (e > 1023) {
        *overflow = 1;
        return 0x7ff0000000000000ull;
      }
      return ((uint64_t)(e + 1023) << 52) | (mant & 0xfffffffffffffull);
    }
    return mant;
  }
  if (mant == 0) return 0;
  if (mant >> 23) {
    int e = ulp + 23;
    if (e > 127) {
      *overflow = 1;
      return 0x7f800000u;
    }
    return ((uint64_t)(e + 127) << 23) | (mant & 0x7fffffu);
  }
  return mant;
}

/* D (nd decimal digits, no leading zeros) * 10^E, correctly rounded. */
static uint64_t dec_to_bits(const char *dig, int nd, long E, int sticky, int isfloat, int *overflow) {
  *overflow = 0;
  int mb = isfloat ? 24 : 53, emin = isfloat ? -126 : -1022;
  long M = nd + E;
  if (M > 400) {
    *overflow = 1;
    return isfloat ? 0x7f800000u : 0x7ff0000000000000ull;
  }
  if (M < -400) return 0;
  big dl, tl, rl;
  big *d = &dl, *t = &tl, *r = &rl;
  d->n = 0;
  for (int i = 0; i < nd;) {
    uint32_t chunk = 0;
    int cnt = 0;
    while (cnt < 9 && i < nd) {
      chunk = chunk * 10 + (uint32_t)(dig[i] - '0');
      i++;
      cnt++;
    }
    uint32_t mul = 1;
    for (int j = 0; j < cnt; j++) mul *= 10;
    b_mul_small(d, mul);
    b_add_small(d, chunk);
  }
  b_set(t, 1);
  if (E >= 0) b_mul_pow10(d, (int)E);
  else b_mul_pow10(t, (int)-E);
  int bl_d = b_bitlen(d), bl_t = b_bitlen(t);
  int a = bl_t + 56 - bl_d, b = 0;
  if (a >= 0) b_shl(d, a);
  else {
    b = -a;
    a = 0;
    b_shl(t, b);
  }
  int s = a - b;
  b_shl(t, 56);
  *r = *d;
  uint64_t q = 0;
  for (int i = 56; i >= 0; i--) {
    if (b_cmp(r, t) >= 0) {
      b_sub(r, t);
      q |= 1ull << i;
    }
    b_shr1(t);
  }
  if (r->n) sticky = 1;
  uint64_t mant;
  int ulp, inexact;
  round_bin(q, s, sticky, mb, emin, &mant, &ulp, &inexact);
  uint64_t res = pack(mant, ulp, isfloat, overflow);
  if (!*overflow && inexact) *overflow = 2; /* subnormal/zero, inexact: ERANGE */
  return res;
}

static int hexval(int c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int match_ci(const char *s, const char *w) {
  while (*w) {
    if (((unsigned char)*s | 32) != (unsigned char)*w) return 0;
    s++, w++;
  }
  return 1;
}

#define NDMAX 800

/* Core parser. Returns raw IEEE bits (double, or float in the low 32 bits). */
static uint64_t parse_float(const char *s0, char **end, int isfloat) {
  const char *s = s0;
  while (isspace((unsigned char)*s)) s++;
  int neg = 0;
  if (*s == '-' || *s == '+') {
    neg = *s == '-';
    s++;
  }
  uint64_t signbit = isfloat ? 0x80000000ull : 0x8000000000000000ull;
  uint64_t result;
  int ovf = 0;
  if (match_ci(s, "inf")) {
    s += 3;
    if (match_ci(s, "inity")) s += 5;
    if (end) *end = (char *)s;
    return (isfloat ? 0x7f800000ull : 0x7ff0000000000000ull) | (neg ? signbit : 0);
  }
  if (match_ci(s, "nan")) {
    s += 3;
    if (*s == '(') {
      const char *p = s + 1;
      while (isalnum((unsigned char)*p) || *p == '_') p++;
      if (*p == ')') s = p + 1;
    }
    if (end) *end = (char *)s;
    return (isfloat ? 0x7fc00000ull : 0x7ff8000000000000ull) | (neg ? signbit : 0);
  }
  if (s[0] == '0' && (s[1] | 32) == 'x') {
    const char *p = s + 2;
    uint64_t q = 0;
    int sticky = 0, any = 0, seenpt = 0;
    long e2 = 0;
    for (;; p++) {
      if (*p == '.' && !seenpt) {
        seenpt = 1;
        continue;
      }
      int h = hexval((unsigned char)*p);
      if (h < 0) break;
      any = 1;
      if (q >> 58) { /* enough bits: the rest only matters as sticky */
        if (h) sticky = 1;
        if (!seenpt) e2 += 4;
      } else {
        q = (q << 4) | (uint64_t)h;
        if (seenpt) e2 -= 4;
      }
    }
    if (!any) {
      if (end) *end = (char *)s0 + 0;
      /* "0x" with no digits parses as "0" and stops after the 0 */
      if (end) *end = (char *)(s + 1);
      return neg ? signbit : 0;
    }
    if ((*p | 32) == 'p') {
      const char *r = p + 1;
      int eneg = 0;
      if (*r == '+' || *r == '-') eneg = *r++ == '-';
      if (isdigit((unsigned char)*r)) {
        long ev = 0;
        while (isdigit((unsigned char)*r)) {
          if (ev < 100000) ev = ev * 10 + (*r - '0');
          r++;
        }
        e2 += eneg ? -ev : ev;
        p = r;
      }
    }
    if (end) *end = (char *)p;
    if (q == 0) return neg ? signbit : 0;
    if (e2 > 100000 || e2 < -100000) {
      if (e2 > 0) result = isfloat ? 0x7f800000ull : 0x7ff0000000000000ull, ovf = 1;
      else result = 0;
    } else {
      uint64_t mant;
      int ulp, inexact;
      round_bin(q, (int)-e2, sticky, isfloat ? 24 : 53, isfloat ? -126 : -1022, &mant, &ulp, &inexact);
      result = pack(mant, ulp, isfloat, &ovf);
      if (!ovf && inexact) ovf = 2;
    }
    if (ovf || (result == 0)) errno = ERANGE;
    return result | (neg ? signbit : 0);
  }
  /* decimal */
  char dig[NDMAX + 2];
  int nd = 0, sticky = 0, any = 0, seenpt = 0;
  long E = 0;
  const char *p = s;
  for (;; p++) {
    if (*p == '.' && !seenpt) {
      seenpt = 1;
      continue;
    }
    if (!isdigit((unsigned char)*p)) break;
    any = 1;
    if (*p == '0' && nd == 0) {
      if (seenpt) E--;
    } else if (nd < NDMAX) {
      dig[nd++] = *p;
      if (seenpt) E--;
    } else {
      if (*p != '0') sticky = 1;
      if (!seenpt) E++;
    }
  }
  if (!any) {
    if (end) *end = (char *)s0;
    return 0;
  }
  if ((*p | 32) == 'e') {
    const char *r = p + 1;
    int eneg = 0;
    if (*r == '+' || *r == '-') eneg = *r++ == '-';
    if (isdigit((unsigned char)*r)) {
      long ev = 0;
      while (isdigit((unsigned char)*r)) {
        if (ev < 100000) ev = ev * 10 + (*r - '0');
        r++;
      }
      E += eneg ? -ev : ev;
      p = r;
    }
  }
  if (end) *end = (char *)p;
  if (nd == 0) return neg ? signbit : 0;
  while (nd > 0 && dig[nd - 1] == '0') nd--, E++;
  /* exact fast path (Clinger): both D and 10^|E| exactly representable */
  if (!isfloat && !sticky && nd <= 15 && E >= -22 && E <= 22) {
    static const double p10[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
    uint64_t D = 0;
    for (int i = 0; i < nd; i++) D = D * 10 + (uint64_t)(dig[i] - '0');
    double d = (double)D;
    d = E < 0 ? d / p10[-E] : d * p10[E];
    uint64_t bits;
    memcpy(&bits, &d, 8);
    return bits | (neg ? signbit : 0);
  }
  result = dec_to_bits(dig, nd, E, sticky, isfloat, &ovf);
  if (ovf || result == 0) errno = ERANGE;
  return result | (neg ? signbit : 0);
}

double __lc_strtod(const char *s, char **end) {
  uint64_t b = parse_float(s, end, 0);
  double d;
  memcpy(&d, &b, 8);
  return d;
}
float __lc_strtof(const char *s, char **end) {
  uint32_t b = (uint32_t)parse_float(s, end, 1);
  float f;
  memcpy(&f, &b, 4);
  return f;
}

double strtod(const char *restrict s, char **restrict end) { return __lc_strtod(s, end); }
float strtof(const char *restrict s, char **restrict end) { return __lc_strtof(s, end); }
long double strtold(const char *restrict s, char **restrict end) { return __lc_strtod(s, end); }
double atof(const char *s) { return __lc_strtod(s, 0); }
