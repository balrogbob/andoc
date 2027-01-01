/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_stdlib.c - stdlib.h: integer parsing, sorting, random numbers, exit. */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <limits.h>
#include <ctype.h>
#include <signal.h>
#include <inttypes.h>
#include "libc_internal.h"

/* ---- strto* ---- */

static int digit_val(int c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'z') return c - 'a' + 10;
  if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
  return 99;
}

/* Returns the magnitude; *neg set from the sign; *ovf when it does not fit 64 bits. */
unsigned long long __lc_strtoull_core(const char *s0, char **end, int base, int *neg, int *ovf) {
  const char *s = s0;
  *neg = 0;
  *ovf = 0;
  if (base != 0 && (base < 2 || base > 36)) {
    errno = EINVAL;
    if (end) *end = (char *)s0;
    return 0;
  }
  while (isspace((unsigned char)*s)) s++;
  if (*s == '-' || *s == '+') {
    *neg = *s == '-';
    s++;
  }
  if ((base == 0 || base == 16) && s[0] == '0' && (s[1] | 32) == 'x' && digit_val((unsigned char)s[2]) < 16) {
    s += 2;
    base = 16;
  } else if (base == 0) {
    base = s[0] == '0' ? 8 : 10;
  }
  const char *start = s;
  unsigned long long v = 0;
  unsigned long long cutoff = ULLONG_MAX / (unsigned)base;
  unsigned cutlim = (unsigned)(ULLONG_MAX % (unsigned)base);
  for (;; s++) {
    unsigned d = (unsigned)digit_val((unsigned char)*s);
    if (d >= (unsigned)base) break;
    if (v > cutoff || (v == cutoff && d > cutlim)) *ovf = 1;
    else v = v * (unsigned)base + d;
  }
  if (s == start) {
    if (end) *end = (char *)s0;
    *neg = 0;
    return 0;
  }
  if (end) *end = (char *)s;
  return v;
}

unsigned long long strtoull(const char *restrict s, char **restrict end, int base) {
  int neg, ovf;
  unsigned long long v = __lc_strtoull_core(s, end, base, &neg, &ovf);
  if (ovf) {
    errno = ERANGE;
    return ULLONG_MAX;
  }
  return neg ? 0ull - v : v;
}
long long strtoll(const char *restrict s, char **restrict end, int base) {
  int neg, ovf;
  unsigned long long v = __lc_strtoull_core(s, end, base, &neg, &ovf);
  if (ovf || (!neg && v > (unsigned long long)LLONG_MAX) || (neg && v > (unsigned long long)LLONG_MAX + 1)) {
    errno = ERANGE;
    return neg ? LLONG_MIN : LLONG_MAX;
  }
  return neg ? (long long)(0ull - v) : (long long)v;
}
unsigned long strtoul(const char *restrict s, char **restrict end, int base) { return (unsigned long)strtoull(s, end, base); }
long strtol(const char *restrict s, char **restrict end, int base) { return (long)strtoll(s, end, base); }
long long strtoq(const char *restrict s, char **restrict e, int b) { return strtoll(s, e, b); }
unsigned long long strtouq(const char *restrict s, char **restrict e, int b) { return strtoull(s, e, b); }
intmax_t strtoimax(const char *restrict s, char **restrict e, int b) { return strtoll(s, e, b); }
uintmax_t strtoumax(const char *restrict s, char **restrict e, int b) { return strtoull(s, e, b); }
int atoi(const char *s) { return (int)strtol(s, NULL, 10); }
long atol(const char *s) { return strtol(s, NULL, 10); }
long long atoll(const char *s) { return strtoll(s, NULL, 10); }

static const char a64chars[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
char *l64a(long v) {
  static char buf[8];
  unsigned long u = (unsigned long)v & 0xffffffffu;
  int i = 0;
  while (u && i < 6) {
    buf[i++] = a64chars[u & 63];
    u >>= 6;
  }
  buf[i] = 0;
  return buf;
}
long a64l(const char *s) {
  unsigned long v = 0;
  for (int i = 0; i < 6 && s[i]; i++) {
    const char *p = strchr(a64chars, s[i]);
    if (!p) break;
    v |= (unsigned long)(p - a64chars) << (6 * i);
  }
  return (long)(int32_t)v;
}

/* ---- abs/div ---- */

int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
long long llabs(long long x) { return x < 0 ? -x : x; }
intmax_t imaxabs(intmax_t x) { return x < 0 ? -x : x; }
div_t div(int a, int b) { div_t r = {a / b, a % b}; return r; }
ldiv_t ldiv(long a, long b) { ldiv_t r = {a / b, a % b}; return r; }
lldiv_t lldiv(long long a, long long b) { lldiv_t r = {a / b, a % b}; return r; }
imaxdiv_t imaxdiv(intmax_t a, intmax_t b) { imaxdiv_t r = {a / b, a % b}; return r; }

/* ---- sorting ---- */

static void msort_r(char *a, char *tmp, size_t n, size_t sz, __compar_d_fn_t cmp, void *arg) {
  if (n < 2) return;
  if (n <= 6) {
    for (size_t i = 1; i < n; i++) {
      size_t j = i;
      while (j > 0 && cmp(a + (j - 1) * sz, a + j * sz, arg) > 0) {
        char *x = a + (j - 1) * sz, *y = a + j * sz;
        for (size_t k = 0; k < sz; k++) {
          char t = x[k];
          x[k] = y[k];
          y[k] = t;
        }
        j--;
      }
    }
    return;
  }
  size_t h = n / 2;
  msort_r(a, tmp, h, sz, cmp, arg);
  msort_r(a + h * sz, tmp, n - h, sz, cmp, arg);
  if (cmp(a + (h - 1) * sz, a + h * sz, arg) <= 0) return;
  memcpy(tmp, a, h * sz);
  char *l = tmp, *le = tmp + h * sz, *r = a + h * sz, *re = a + n * sz, *o = a;
  while (l < le && r < re) {
    if (cmp(l, r, arg) <= 0) {
      memcpy(o, l, sz);
      l += sz;
    } else {
      memcpy(o, r, sz);
      r += sz;
    }
    o += sz;
  }
  if (l < le) memcpy(o, l, (size_t)(le - l));
}

static void heapsort_r(char *a, size_t n, size_t sz, __compar_d_fn_t cmp, void *arg) {
  /* fallback when no temporary memory is available */
  char *t = alloca(sz < 4096 ? sz : 1);
  if (sz >= 4096) return;
  for (size_t start = n / 2; start-- > 0;) {
    size_t i = start;
    for (;;) {
      size_t c = 2 * i + 1;
      if (c >= n) break;
      if (c + 1 < n && cmp(a + c * sz, a + (c + 1) * sz, arg) < 0) c++;
      if (cmp(a + i * sz, a + c * sz, arg) >= 0) break;
      memcpy(t, a + i * sz, sz);
      memcpy(a + i * sz, a + c * sz, sz);
      memcpy(a + c * sz, t, sz);
      i = c;
    }
  }
  for (size_t end = n; end-- > 1;) {
    memcpy(t, a, sz);
    memcpy(a, a + end * sz, sz);
    memcpy(a + end * sz, t, sz);
    size_t i = 0;
    for (;;) {
      size_t c = 2 * i + 1;
      if (c >= end) break;
      if (c + 1 < end && cmp(a + c * sz, a + (c + 1) * sz, arg) < 0) c++;
      if (cmp(a + i * sz, a + c * sz, arg) >= 0) break;
      memcpy(t, a + i * sz, sz);
      memcpy(a + i * sz, a + c * sz, sz);
      memcpy(a + c * sz, t, sz);
      i = c;
    }
  }
}

void qsort_r(void *base, size_t n, size_t sz, __compar_d_fn_t cmp, void *arg) {
  if (n < 2 || sz == 0) return;
  size_t half = n / 2 + 1;
  size_t bytes;
  char *tmp = NULL;
  if (!__builtin_mul_overflow(half, sz, &bytes)) tmp = malloc(bytes);
  if (tmp) {
    msort_r(base, tmp, n, sz, cmp, arg);
    free(tmp);
  } else
    heapsort_r(base, n, sz, cmp, arg);
}

struct qs_adapt {
  __compar_fn_t cmp;
};
static int qs_call(const void *a, const void *b, void *arg) { return ((struct qs_adapt *)arg)->cmp(a, b); }
void qsort(void *base, size_t n, size_t sz, __compar_fn_t cmp) {
  struct qs_adapt ad = {cmp};
  qsort_r(base, n, sz, qs_call, &ad);
}

void *bsearch(const void *key, const void *base, size_t n, size_t sz, __compar_fn_t cmp) {
  const char *b = base;
  while (n) {
    size_t m = n / 2;
    const char *p = b + m * sz;
    int c = cmp(key, p);
    if (c == 0) return (void *)p;
    if (c > 0) {
      b = p + sz;
      n -= m + 1;
    } else
      n = m;
  }
  return NULL;
}

/* ---- random(3): the additive feedback generator, same sequence as glibc ---- */

static int32_t rnd_state[31];
static int rnd_f = 3, rnd_r = 0;
static int rnd_seeded;
static px_lock rnd_lock;

static void srandom_u(unsigned seed) {
  int32_t word = (int32_t)(seed ? seed : 1);
  rnd_state[0] = word;
  for (int i = 1; i < 31; i++) {
    int32_t hi = word / 127773, lo = word % 127773;
    word = 16807 * lo - 2836 * hi;
    if (word < 0) word += 2147483647;
    rnd_state[i] = word;
  }
  rnd_f = 3;
  rnd_r = 0;
  rnd_seeded = 1;
  for (int i = 0; i < 310; i++) {
    rnd_state[rnd_f] = (int32_t)((uint32_t)rnd_state[rnd_f] + (uint32_t)rnd_state[rnd_r]);
    if (++rnd_f >= 31) rnd_f = 0;
    if (++rnd_r >= 31) rnd_r = 0;
  }
}
void srandom(unsigned seed) {
  __lc_lock(&rnd_lock);
  srandom_u(seed);
  __lc_unlock(&rnd_lock);
}
long random(void) {
  __lc_lock(&rnd_lock);
  if (!rnd_seeded) srandom_u(1);
  uint32_t v = (uint32_t)rnd_state[rnd_f] + (uint32_t)rnd_state[rnd_r];
  rnd_state[rnd_f] = (int32_t)v;
  if (++rnd_f >= 31) rnd_f = 0;
  if (++rnd_r >= 31) rnd_r = 0;
  __lc_unlock(&rnd_lock);
  return (long)(v >> 1);
}
void srand(unsigned seed) { srandom(seed); }
int rand(void) { return (int)random(); }
char *initstate(unsigned seed, char *state, size_t n) {
  (void)n;
  srandom(seed);
  return state;
}
char *setstate(char *state) { return state; }
int rand_r(unsigned *seed) {
  unsigned next = *seed;
  int result;
  next *= 1103515245;
  next += 12345;
  result = (int)((next / 65536) % 2048);
  next *= 1103515245;
  next += 12345;
  result <<= 10;
  result ^= (int)((next / 65536) % 1024);
  next *= 1103515245;
  next += 12345;
  result <<= 10;
  result ^= (int)((next / 65536) % 1024);
  *seed = next;
  return result;
}

/* drand48 family: X' = (a X + c) mod 2^48 */
static uint64_t r48_x = 0x1234ABCD330Eull, r48_a = 0x5DEECE66Dull, r48_c = 0xB;
static uint64_t r48_step(uint64_t *x, uint64_t a, uint64_t c) {
  *x = (a * *x + c) & 0xffffffffffffull;
  return *x;
}
static uint64_t xs(unsigned short s[3]) { return (uint64_t)s[0] | (uint64_t)s[1] << 16 | (uint64_t)s[2] << 32; }
static void xput(unsigned short s[3], uint64_t x) {
  s[0] = (unsigned short)x;
  s[1] = (unsigned short)(x >> 16);
  s[2] = (unsigned short)(x >> 32);
}
static double x2d(uint64_t x) { return (double)x / 281474976710656.0; }
void srand48(long seed) {
  r48_x = ((uint64_t)(uint32_t)seed << 16) | 0x330E;
  r48_a = 0x5DEECE66Dull;
  r48_c = 0xB;
}
double drand48(void) { return x2d(r48_step(&r48_x, r48_a, r48_c)); }
long lrand48(void) { return (long)(r48_step(&r48_x, r48_a, r48_c) >> 17); }
long mrand48(void) { return (long)(int32_t)(r48_step(&r48_x, r48_a, r48_c) >> 16); }
double erand48(unsigned short s[3]) {
  uint64_t x = xs(s);
  r48_step(&x, r48_a, r48_c);
  xput(s, x);
  return x2d(x);
}
long nrand48(unsigned short s[3]) {
  uint64_t x = xs(s);
  r48_step(&x, r48_a, r48_c);
  xput(s, x);
  return (long)(x >> 17);
}
long jrand48(unsigned short s[3]) {
  uint64_t x = xs(s);
  r48_step(&x, r48_a, r48_c);
  xput(s, x);
  return (long)(int32_t)(x >> 16);
}
unsigned short *seed48(unsigned short s[3]) {
  static unsigned short old[3];
  xput(old, r48_x);
  r48_x = xs(s);
  r48_a = 0x5DEECE66Dull;
  r48_c = 0xB;
  return old;
}
void lcong48(unsigned short p[7]) {
  r48_x = xs(p);
  r48_a = (uint64_t)p[3] | (uint64_t)p[4] << 16 | (uint64_t)p[5] << 32;
  r48_c = p[6];
}

/* ---- exit and friends ---- */

struct exit_fn {
  void (*fn)(void);
  void (*fn2)(int, void *);
  void *arg;
};
static struct exit_fn *ex_list;
static size_t ex_n, ex_cap;
static struct exit_fn *qx_list;
static size_t qx_n, qx_cap;
static px_lock ex_lock;
void (*__libc_fini_hook)(void);

static int add_fn(struct exit_fn **list, size_t *n, size_t *cap, struct exit_fn e) {
  __lc_lock(&ex_lock);
  if (*n == *cap) {
    size_t nc = *cap ? *cap * 2 : 32;
    struct exit_fn *nl = realloc(*list, nc * sizeof(struct exit_fn));
    if (!nl) {
      __lc_unlock(&ex_lock);
      return -1;
    }
    *list = nl;
    *cap = nc;
  }
  (*list)[(*n)++] = e;
  __lc_unlock(&ex_lock);
  return 0;
}
int atexit(void (*fn)(void)) {
  struct exit_fn e = {fn, 0, 0};
  return add_fn(&ex_list, &ex_n, &ex_cap, e);
}
int on_exit(void (*fn)(int, void *), void *arg) {
  struct exit_fn e = {0, fn, arg};
  return add_fn(&ex_list, &ex_n, &ex_cap, e);
}
int at_quick_exit(void (*fn)(void)) {
  struct exit_fn e = {fn, 0, 0};
  return add_fn(&qx_list, &qx_n, &qx_cap, e);
}

static int exit_status;
void __lc_run_atexit(void) {
  for (;;) {
    __lc_lock(&ex_lock);
    if (ex_n == 0) {
      __lc_unlock(&ex_lock);
      return;
    }
    struct exit_fn e = ex_list[--ex_n];
    __lc_unlock(&ex_lock);
    if (e.fn) e.fn();
    else e.fn2(exit_status, e.arg);
  }
}

/* The destructors of C++ thread_local objects, if the program has any. */
void __andoc_thread_dtors(void) __attribute__((weak));

void exit(int status) {
  exit_status = status;
  if (__andoc_thread_dtors)
    __andoc_thread_dtors();
  __lc_run_atexit();
  if (__libc_fini_hook) __libc_fini_hook();
  __lc_stdio_flush_all();
  _exit(status);
}
void quick_exit(int status) {
  for (;;) {
    __lc_lock(&ex_lock);
    if (qx_n == 0) {
      __lc_unlock(&ex_lock);
      break;
    }
    struct exit_fn e = qx_list[--qx_n];
    __lc_unlock(&ex_lock);
    e.fn();
  }
  _exit(status);
}

void abort(void) {
  raise(SIGABRT);
  /* handler returned or SIGABRT was ignored/blocked: terminate regardless */
  signal(SIGABRT, SIG_DFL);
  raise(SIGABRT);
  _exit(134);
}

/* ---- getsubopt, rpmatch, ecvt family ---- */

int getsubopt(char **optp, char *const *tokens, char **valp) {
  char *s = *optp;
  *valp = NULL;
  char *end = s + strcspn(s, ",");
  char *eq = memchr(s, '=', (size_t)(end - s));
  size_t nlen = eq ? (size_t)(eq - s) : (size_t)(end - s);
  if (eq) *valp = eq + 1;
  if (*end) *end++ = 0;
  *optp = end;
  if (eq) *eq = 0;
  for (int i = 0; tokens[i]; i++)
    if (strlen(tokens[i]) == nlen && strncmp(tokens[i], s, nlen) == 0) return i;
  return -1;
}

int rpmatch(const char *s) {
  if (*s == 'y' || *s == 'Y') return 1;
  if (*s == 'n' || *s == 'N') return 0;
  return -1;
}

int __lc_dtoa_sig(double v, char *sig, int *dp);
int __lc_round_sig(char *sig, int n, int *dp, int keep);

static char *cvt(double v, int nd, int *decpt, int *sign, int fixed) {
  static _Thread_local char out[1100];
  char sig[800];
  int dp = 0;
  *sign = 0;
  if (v < 0 || (v == 0 && 1 / v < 0)) {
    *sign = 1;
    v = -v;
  }
  int n = (v == v && v - v == 0) ? __lc_dtoa_sig(v, sig, &dp) : 0;
  if (nd < 0) nd = 0;
  if (nd > 1000) nd = 1000;
  int keep = fixed ? dp + nd : nd;
  int cnt = fixed ? keep : nd;
  if (n) n = __lc_round_sig(sig, n, &dp, keep);
  *decpt = n ? dp : (v == 0 ? 1 : dp);
  if (cnt < 0) cnt = 0;
  for (int i = 0; i < cnt; i++) out[i] = i < n ? sig[i] : '0';
  out[cnt] = 0;
  return out;
}
char *ecvt(double v, int nd, int *decpt, int *sign) { return cvt(v, nd, decpt, sign, 0); }
char *fcvt(double v, int nd, int *decpt, int *sign) { return cvt(v, nd, decpt, sign, 1); }
char *gcvt(double v, int nd, char *buf) {
  snprintf(buf, 64, "%.*g", nd, v);
  return buf;
}
