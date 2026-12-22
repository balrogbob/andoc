/* strtol_t.h - the strtol family with the 0b prefix of C23, for the character
 * type CH with the suffix given by NAME(narrow, wide). Everything but a binary
 * prefix goes to the C library. */

/* When s is a binary constant for strtol with this base: returns the position
 * after it and sets *neg, *value and *over. Otherwise returns NULL. */
static const CH *binary(const CH *s, int base, int *neg, unsigned long long *value, int *over) {
  if (base != 0 && base != 2)
    return NULL;
  while (IS_SPACE(*s))
    s++;
  *neg = *s == '-';
  if (*s == '-' || *s == '+')
    s++;
  if (s[0] != '0' || (s[1] != 'b' && s[1] != 'B') || (s[2] != '0' && s[2] != '1'))
    return NULL;
  *value = 0;
  *over = 0;
  for (s += 2; *s == '0' || *s == '1'; s++) {
    if (*value >> 63)
      *over = 1;
    *value = *value << 1 | (unsigned)(*s - '0');
  }
  return s;
}

static long long signed_value(unsigned long long v, int neg, int over, long long max) {
  unsigned long long lim = (unsigned long long)max + (neg ? 1 : 0);
  if (over || v > lim) {
    RT_ERRNO = RT_ERANGE;
    return neg ? -max - 1 : max;
  }
  return (long long)(neg ? 0 - v : v);
}

static unsigned long long unsigned_value(unsigned long long v, int neg, int over,
                                         unsigned long long max) {
  if (over || v > max) {
    RT_ERRNO = RT_ERANGE;
    return max;
  }
  return neg ? 0 - v : v;
}

#define DEFINE(T, narrow, wide, conv, max)                                    \
  C23_EXTERN T NAME(narrow, wide)(const CH *restrict, CH **restrict, int);    \
  T CAT(__andoc_c23_, NAME(narrow, wide))(const CH *restrict s,               \
                                          CH **restrict end, int base) {      \
    int neg, over;                                                            \
    unsigned long long v;                                                     \
    const CH *e = binary(s, base, &neg, &v, &over);                           \
    if (!e)                                                                   \
      return NAME(narrow, wide)(s, end, base);                                \
    if (end)                                                                  \
      *end = (CH *)e;                                                         \
    return (T)conv(v, neg, over, max);                                        \
  }
#define CAT_(a, b) a##b
#define CAT(a, b) CAT_(a, b)

DEFINE(long, strtol, wcstol, signed_value, __LONG_MAX__)
DEFINE(long long, strtoll, wcstoll, signed_value, __LONG_LONG_MAX__)
DEFINE(unsigned long, strtoul, wcstoul, unsigned_value, __LONG_MAX__ * 2UL + 1)
DEFINE(unsigned long long, strtoull, wcstoull, unsigned_value, __LONG_LONG_MAX__ * 2ULL + 1)
