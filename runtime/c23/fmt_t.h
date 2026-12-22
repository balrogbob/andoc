/* fmt_t.h - the printf and scanf families with the conversions C23 added: %b
 * and %B, the length modifiers wN and wfN, and the 0b prefix for scanf's %i.
 * For the C libraries without them (ucrt, Bionic before API level 34).
 *
 * A format without those goes to the C library as it is. Otherwise the format
 * is taken apart: the C library still does every conversion it knows, one call
 * for each. Not supported in such a format: numbered arguments (%1$d).
 *
 * The including file defines CH (the character type), W(narrow, wide) and
 * L(narrow literal). */

typedef __builtin_va_list va_list;
#define va_start(v, last) __builtin_va_start(v, last)
#define va_arg(v, t) __builtin_va_arg(v, t)
#define va_end(v) __builtin_va_end(v)
#define va_copy(d, s) __builtin_va_copy(d, s)

typedef struct rt_file FILE;
#ifdef _WIN32
C23_EXTERN FILE *__acrt_iob_func(unsigned);
C23_EXTERN void _lock_file(FILE *);
C23_EXTERN void _unlock_file(FILE *);
#define STDIN __acrt_iob_func(0)
#define STDOUT __acrt_iob_func(1)
#define LOCK(f) _lock_file(f)
#define UNLOCK(f) _unlock_file(f)
#define FAST_SIZE sizeof(__INT_FAST16_TYPE__)
#else
C23_EXTERN FILE *stdin, *stdout;
C23_EXTERN void flockfile(FILE *);
C23_EXTERN void funlockfile(FILE *);
#define STDIN stdin
#define STDOUT stdout
#define LOCK(f) flockfile(f)
#define UNLOCK(f) funlockfile(f)
#define FAST_SIZE sizeof(long)
#endif

typedef struct {
  const CH *flags, *flags_end;
  int width, prec;                /* -1: none, -2: an argument (*) */
  int suppress;                   /* scanf's * */
  const CH *len, *len_end;
  int size;                       /* of an integer, in bytes */
  int big;                        /* L, or l for %c and %s */
  int bits;                       /* a wN or wfN modifier */
  CH conv;
  const CH *end;
} spec;

static int number(const CH **pp) {
  const CH *p = *pp;
  long v = 0;
  while (*p >= '0' && *p <= '9') {
    v = v * 10 + (*p++ - '0');
    if (v > 0x7ffffff0)
      v = 0x7ffffff0;
  }
  *pp = p;
  return (int)v;
}

/* p is after the '%'. */
static spec parse(const CH *p, int scan) {
  spec s = {.width = -1, .prec = -1, .size = sizeof(int)};
  if (scan && *p == '*') {
    s.suppress = 1;
    p++;
  }
  s.flags = p;
  while (!scan && (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0' || *p == '\''))
    p++;
  s.flags_end = p;
  if (!scan && *p == '*') {
    s.width = -2;
    p++;
  } else if (*p >= '0' && *p <= '9') {
    s.width = number(&p);
  }
  if (!scan && *p == '.') {
    p++;
    if (*p == '*') {
      s.prec = -2;
      p++;
    } else {
      s.prec = number(&p);
    }
  }
  if (scan && *p == 'm')
    p++;
  s.len = p;
  switch (*p) {
  case 'h':
    s.size = *++p == 'h' ? (p++, 1) : (int)sizeof(short);
    break;
  case 'l':
    s.big = 1;
    s.size = *++p == 'l' ? (p++, 8) : (int)sizeof(long);
    break;
  case 'j': case 'q':
    s.size = 8;
    p++;
    break;
  case 'z': case 't':
    s.size = sizeof(size_t);
    p++;
    break;
  case 'L':
    s.big = 1;
    p++;
    break;
  case 'w': {
    int fast = *++p == 'f';
    p += fast;
    int n = number(&p);
    s.bits = 1;
    s.size = n == 8 ? 1 : n == 64 ? 8 : fast ? (int)FAST_SIZE : n == 16 ? 2 : 4;
    break;
  }
  }
  s.len_end = p;
  s.conv = *p;
  s.end = *p ? p + 1 : p;
  return s;
}

/* Whether the format has something the C library does not know. */
static int is_new(const CH *p, int scan) {
  for (; *p; p++) {
    if (*p != '%')
      continue;
    if (*++p == '%')
      continue;
    spec s = parse(p, scan);
    if (s.conv == 'b' || (s.conv == 'B' && !scan) || s.bits || (scan && s.conv == 'i'))
      return 1;
    p = s.end - 1;
    if (!*p)
      break;
    if (scan && s.conv == '[') {
      p++;
      p += *p == '^';
      p += *p == ']';
      while (*p && *p != ']')
        p++;
      if (!*p)
        break;
    }
  }
  return 0;
}

static const CH *length_modifier(const spec *s, const CH **end) {
  static const CH mod[3][3] = {L("hh"), L("h"), L("ll")};
  if (!s->bits) {
    *end = s->len_end;
    return s->len;
  }
  const CH *m = mod[s->size == 1 ? 0 : s->size == 2 ? 1 : 2];
  *end = s->size == 4 ? m : m[1] ? m + 2 : m + 1;
  return m;
}

/* ---- output ---- */

C23_EXTERN int W(vfprintf, vfwprintf)(FILE *, const CH *, va_list);
C23_EXTERN int W(vsnprintf, vswprintf)(CH *, size_t, const CH *, va_list);

typedef struct {
  FILE *f;                        /* or */
  CH *s;
  size_t n;
  long long count;
  int failed;
} sink;

static void put(sink *k, const CH *fmt, va_list ap) {
  int r;
  if (k->failed)
    return;
  if (k->f) {
    r = W(vfprintf, vfwprintf)(k->f, fmt, ap);
  } else {
    size_t at = (size_t)k->count < k->n ? (size_t)k->count : k->n;
    r = W(vsnprintf, vswprintf)(k->n ? k->s + at : k->s, k->n - at, fmt, ap);
  }
  if (r < 0)
    k->failed = 1;
  else
    k->count += r;
}

static void putf(sink *k, const CH *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  put(k, fmt, ap);
  va_end(ap);
}

static void text(sink *k, const CH *s, long long n) {
  while (n > 0) {
    int m = n > 4000 ? 4000 : (int)n;
    putf(k, L(W("%.*s", "%.*ls")), m, s);
    s += m;
    n -= m;
  }
}

static unsigned long long integer(int size, va_list *ap) {
  if (size == 8)
    return va_arg(*ap, unsigned long long);
  unsigned v = va_arg(*ap, unsigned);
  return size == 4 ? v : v & ((1u << size * 8) - 1);
}

static void put_binary(sink *k, const spec *s, int width, int prec, int left, unsigned long long v) {
  CH digits[64];
  int n = 0, zero = 0, alt = 0;
  for (const CH *f = s->flags; f < s->flags_end; f++) {
    zero |= *f == '0';
    alt |= *f == '#' && v;
  }
  for (; v; v >>= 1)
    digits[63 - n++] = (CH)('0' + (v & 1));
  int zeros = prec < 0 ? !n : prec > n ? prec - n : 0;
  int pad = width - n - zeros - alt * 2;
  if (pad < 0)
    pad = 0;
  if (zero && !left && prec < 0) {
    zeros += pad;
    pad = 0;
  }
  if (pad && !left)
    putf(k, L("%*c"), pad, ' ');
  if (alt)
    putf(k, L("0%c"), (int)s->conv);
  if (zeros)
    putf(k, L("%0*d"), zeros, 0);
  text(k, digits + 64 - n, n);
  if (pad && left)
    putf(k, L("%*c"), pad, ' ');
}

static void format(sink *k, const CH *p, va_list ap) {
  while (*p && !k->failed) {
    const CH *start = p;
    while (*p && *p != '%')
      p++;
    if (*p == '%' && p[1] == '%') {
      text(k, start, p + 1 - start);
      p += 2;
      continue;
    }
    text(k, start, p - start);
    if (!*p)
      break;
    spec s = parse(p + 1, 0);
    p = s.end;
    int width = s.width == -2 ? va_arg(ap, int) : s.width;
    int left = s.width == -2 && width < 0;
    if (left)
      width = -width;
    int prec = s.prec == -2 ? va_arg(ap, int) : s.prec;
    for (const CH *f = s.flags; f < s.flags_end; f++)
      left |= *f == '-';
    if (s.conv == 'b' || s.conv == 'B') {
      put_binary(k, &s, width, prec, left, integer(s.size, &ap));
      continue;
    }
    if (s.conv == 'n') {
      void *to = va_arg(ap, void *);
      if (s.size == 8)
        *(long long *)to = k->count;
      else if (s.size == 4)
        *(int *)to = (int)k->count;
      else if (s.size == 2)
        *(short *)to = (short)k->count;
      else
        *(signed char *)to = (signed char)k->count;
      continue;
    }
    /* The conversion for the C library, with the numbers as arguments. */
    CH f[24];
    int n = 0;
    f[n++] = '%';
    if (left)
      f[n++] = '-';
    for (const CH *q = s.flags; q < s.flags_end && n < 8; q++)
      if (*q != '-')
        f[n++] = *q;
    f[n++] = '*';
    if (prec >= 0) {
      f[n++] = '.';
      f[n++] = '*';
    }
    const CH *end, *m = length_modifier(&s, &end);
    while (m < end && n < 20)
      f[n++] = *m++;
    f[n++] = s.conv;
    f[n] = 0;
    if (width < 0)
      width = 0;
#define PUT(x) (prec >= 0 ? putf(k, f, width, prec, (x)) : putf(k, f, width, (x)))
    switch (s.conv) {
    case 'a': case 'A': case 'e': case 'E': case 'f': case 'F': case 'g': case 'G':
      if (s.big && *s.len == 'L')
        PUT(va_arg(ap, long double));
      else
        PUT(va_arg(ap, double));
      break;
    case 's': case 'S': case 'p':
      PUT(va_arg(ap, void *));
      break;
    case 'c': case 'C':
      PUT(va_arg(ap, int));
      break;
    case 0:
      k->failed = 1;
      break;
    default:
      if (s.size == 8)
        PUT(va_arg(ap, long long));
      else
        PUT(va_arg(ap, int));
      break;
    }
  }
}

static int finish(const sink *k) {
  return k->failed || k->count > 0x7fffffff ? -1 : (int)k->count;
}

int W(__andoc_c23_vfprintf, __andoc_c23_vfwprintf)(FILE *f, const CH *fmt, va_list ap) {
  if (!is_new(fmt, 0))
    return W(vfprintf, vfwprintf)(f, fmt, ap);
  sink k = {.f = f};
  va_list aq;
  va_copy(aq, ap);
  LOCK(f);
  format(&k, fmt, aq);
  UNLOCK(f);
  va_end(aq);
  return finish(&k);
}
int W(__andoc_c23_vsnprintf, __andoc_c23_vswprintf)(CH *s, size_t n, const CH *fmt, va_list ap) {
  if (!is_new(fmt, 0))
    return W(vsnprintf, vswprintf)(s, n, fmt, ap);
  sink k = {.s = s, .n = n};
  va_list aq;
  va_copy(aq, ap);
  if (n)
    *s = 0;
  format(&k, fmt, aq);
  va_end(aq);
  return finish(&k);
}
int W(__andoc_c23_vprintf, __andoc_c23_vwprintf)(const CH *fmt, va_list ap) {
  return W(__andoc_c23_vfprintf, __andoc_c23_vfwprintf)(STDOUT, fmt, ap);
}

#define FORWARD(call)   \
  va_list ap;           \
  va_start(ap, fmt);    \
  int r = call;         \
  va_end(ap);           \
  return r;

int W(__andoc_c23_fprintf, __andoc_c23_fwprintf)(FILE *f, const CH *fmt, ...) {
  FORWARD((W(__andoc_c23_vfprintf, __andoc_c23_vfwprintf)(f, fmt, ap)))
}
int W(__andoc_c23_printf, __andoc_c23_wprintf)(const CH *fmt, ...) {
  FORWARD((W(__andoc_c23_vfprintf, __andoc_c23_vfwprintf)(STDOUT, fmt, ap)))
}
int W(__andoc_c23_snprintf, __andoc_c23_swprintf)(CH *s, size_t n, const CH *fmt, ...) {
  FORWARD((W(__andoc_c23_vsnprintf, __andoc_c23_vswprintf)(s, n, fmt, ap)))
}
#if W(1, 0)
int __andoc_c23_vsprintf(char *s, const char *fmt, va_list ap) {
  return __andoc_c23_vsnprintf(s, 0x7fffffff, fmt, ap);
}
int __andoc_c23_sprintf(char *s, const char *fmt, ...) {
  FORWARD(__andoc_c23_vsnprintf(s, 0x7fffffff, fmt, ap))
}
#endif

/* ---- input ---- */

C23_EXTERN int W(vfscanf, vfwscanf)(FILE *, const CH *, va_list);
C23_EXTERN int W(vsscanf, vswscanf)(const CH *, const CH *, va_list);
C23_EXTERN int W(fscanf, fwscanf)(FILE *, const CH *, ...);
C23_EXTERN int W(sscanf, swscanf)(const CH *, const CH *, ...);
C23_EXTERN W(int, __WINT_TYPE__) W(getc, getwc)(FILE *);
C23_EXTERN W(int, __WINT_TYPE__) W(ungetc, ungetwc)(W(int, __WINT_TYPE__), FILE *);
C23_EXTERN int W(isspace, iswspace)(W(int, __WINT_TYPE__));

typedef struct {
  FILE *f;                        /* or */
  const CH *s;
  long long count;                /* characters read */
  int at_end;
} source;

static long next(source *k) {
  long c;
  if (k->f) {
    W(int, __WINT_TYPE__) r = W(getc, getwc)(k->f);
    c = r == (W(int, __WINT_TYPE__))-1 ? -1 : (long)r;
  } else {
    c = *k->s ? (long)W((unsigned char), )*k->s++ : -1;
  }
  if (c < 0)
    k->at_end = 1;
  else
    k->count++;
  return c;
}

static void back(source *k, long c) {
  if (c < 0)
    return;
  k->count--;
  if (k->f)
    W(ungetc, ungetwc)((W(int, __WINT_TYPE__))c, k->f);
  else
    k->s--;
}

static void skip_space(source *k) {
  long c;
  do
    c = next(k);
  while (c >= 0 && W(isspace, iswspace)((W(int, __WINT_TYPE__))c));
  back(k, c);
}

static int digit(long c, int base) {
  int d = c >= '0' && c <= '9' ? (int)c - '0'
        : c >= 'a' && c <= 'f' ? (int)c - 'a' + 10
        : c >= 'A' && c <= 'F' ? (int)c - 'A' + 10 : 99;
  return d < base ? d : -1;
}

static void store(void *to, int size, unsigned long long v) {
  if (size == 8)
    *(unsigned long long *)to = v;
  else if (size == 4)
    *(unsigned *)to = (unsigned)v;
  else if (size == 2)
    *(unsigned short *)to = (unsigned short)v;
  else
    *(unsigned char *)to = (unsigned char)v;
}

/* Reads an integer for %i (base 0) or %b (base 2); 0 when it does not match. */
static int scan_integer(source *k, int base, int width, unsigned long long *value) {
  unsigned long long v = 0;
  int neg = 0, any = 0, over = 0, is_signed = base == 0;
  long left = width < 0 ? 0x7fffffff : width;
#define NEXT() (left-- > 0 ? next(k) : -1)
  long c = NEXT();
  if (c == '-' || c == '+') {
    neg = c == '-';
    c = NEXT();
  }
  if (c == '0') {
    any = 1;
    c = NEXT();
    if (c == 'b' || c == 'B' || (base == 0 && (c == 'x' || c == 'X'))) {
      base = c == 'b' || c == 'B' ? 2 : 16;
      any = 0;
      c = NEXT();
    } else if (base == 0) {
      base = 8;
    }
  } else if (base == 0) {
    base = 10;
  }
  for (int d; (d = digit(c, base)) >= 0; c = NEXT()) {
    if (v > (~0ULL - (unsigned)d) / (unsigned)base)
      over = 1;
    v = v * (unsigned)base + (unsigned)d;
    any = 1;
  }
  back(k, c);
  if (!any)
    return 0;
  if (is_signed && (over || v > (1ULL << 63) - !neg))
    v = (1ULL << 63) - !neg;
  else if (over)
    v = ~0ULL;
  *value = neg ? 0 - v : v;
  return 1;
}

static int scan(source *k, const CH *p, va_list ap) {
  int assigned = 0, done = 0;
  while (*p) {
    if (W(isspace, iswspace)(W((unsigned char), )*p)) {
      while (W(isspace, iswspace)(W((unsigned char), )*p))
        p++;
      skip_space(k);
      continue;
    }
    if (*p != '%' || p[1] == '%') {
      if (*p == '%') {
        skip_space(k);
        p++;
      }
      long c = next(k);
      if (c < 0)
        goto input_failure;
      if (c != (long)W((unsigned char), )*p) {
        back(k, c);
        return assigned;
      }
      p++;
      continue;
    }
    const CH *start = p;
    spec s = parse(p + 1, 1);
    p = s.end;
    void *to = s.suppress || !s.conv ? NULL : va_arg(ap, void *);
    if (s.conv == 'n') {
      if (to)
        store(to, s.size, (unsigned long long)k->count);
      continue;
    }
    if (s.conv == 'i' || s.conv == 'b') {
      unsigned long long v;
      skip_space(k);
      if (k->at_end)
        goto input_failure;
      if (!scan_integer(k, s.conv == 'i' ? 0 : 2, s.width, &v))
        return assigned;
      if (to) {
        store(to, s.size, v);
        assigned++;
      }
      done = 1;
      continue;
    }
    if (s.conv == '[') {
      p += *p == '^';
      p += *p == ']';
      while (*p && *p != ']')
        p++;
      if (*p)
        p++;
    }
    /* The conversion for the C library, and %n for what it read. */
    CH f[320];
    int n = 0, used = -1;
    const CH *end, *m = length_modifier(&s, &end);
    if (p - start > 300)
      return assigned;
    while (start < s.len)
      f[n++] = *start++;
    while (m < end)
      f[n++] = *m++;
    for (m = s.len_end; m < p; m++)
      f[n++] = *m;
    f[n++] = '%';
    f[n++] = 'n';
    f[n] = 0;
    int r = k->f ? to ? W(fscanf, fwscanf)(k->f, f, to, &used) : W(fscanf, fwscanf)(k->f, f, &used)
                 : to ? W(sscanf, swscanf)(k->s, f, to, &used) : W(sscanf, swscanf)(k->s, f, &used);
    if (used < 0) {
      if (r < 0)
        goto input_failure;
      return assigned;
    }
    k->count += used;
    if (!k->f)
      k->s += used;
    if (to)
      assigned++;
    done = 1;
  }
  return assigned;
input_failure:
  return done ? assigned : -1;
}

int W(__andoc_c23_vfscanf, __andoc_c23_vfwscanf)(FILE *f, const CH *fmt, va_list ap) {
  if (!is_new(fmt, 1))
    return W(vfscanf, vfwscanf)(f, fmt, ap);
  source k = {.f = f};
  va_list aq;
  va_copy(aq, ap);
  LOCK(f);
  int r = scan(&k, fmt, aq);
  UNLOCK(f);
  va_end(aq);
  return r;
}
int W(__andoc_c23_vsscanf, __andoc_c23_vswscanf)(const CH *s, const CH *fmt, va_list ap) {
  if (!is_new(fmt, 1))
    return W(vsscanf, vswscanf)(s, fmt, ap);
  source k = {.s = s};
  va_list aq;
  va_copy(aq, ap);
  int r = scan(&k, fmt, aq);
  va_end(aq);
  return r;
}
int W(__andoc_c23_vscanf, __andoc_c23_vwscanf)(const CH *fmt, va_list ap) {
  return W(__andoc_c23_vfscanf, __andoc_c23_vfwscanf)(STDIN, fmt, ap);
}
int W(__andoc_c23_fscanf, __andoc_c23_fwscanf)(FILE *f, const CH *fmt, ...) {
  FORWARD((W(__andoc_c23_vfscanf, __andoc_c23_vfwscanf)(f, fmt, ap)))
}
int W(__andoc_c23_scanf, __andoc_c23_wscanf)(const CH *fmt, ...) {
  FORWARD((W(__andoc_c23_vfscanf, __andoc_c23_vfwscanf)(STDIN, fmt, ap)))
}
int W(__andoc_c23_sscanf, __andoc_c23_swscanf)(const CH *s, const CH *fmt, ...) {
  FORWARD((W(__andoc_c23_vsscanf, __andoc_c23_vswscanf)(s, fmt, ap)))
}
