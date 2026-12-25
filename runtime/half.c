/* half.c - conversions of _Float16 for x86_64, without F16C, with the names and
   the ABI of libgcc: a half is in the low 16 bits of a vector register, like a
   float; the other bits mean nothing. */
#if defined(__x86_64__)

typedef unsigned long long u64;

static unsigned bits_of(float x) {
  union { float f; unsigned u; } c = {x};
  return c.u;
}

static float float_of(unsigned u) {
  union { unsigned u; float f; } c = {u};
  return c.f;
}

float __extendhfsf2(float half) {
  unsigned h = bits_of(half), sign = (h & 0x8000) << 16, m = h & 0x7fff;
  if (m >= 0x7c00) {                     /* infinity, or NaN: a quiet one */
    if (m > 0x7c00)
      return float_of(sign | 0x7fc00000 | (m & 0x3ff) << 13);
    return float_of(sign | 0x7f800000);
  }
  if (m >= 0x400)
    return float_of(sign | ((m << 13) + (112u << 23)));
  return float_of(sign | bits_of((float)(int)m * 0x1p-24f));
}

/* A number with the sign bit, the biased exponent e and the significand m
   (with its leading bit, bit 63, for a normal one) to a half. */
static float pack(unsigned sign, int e, u64 m) {
  if (!m || e < -25)
    return float_of(sign);
  if (e > 15)
    return float_of(sign | 0x7c00);
  int drop = 53;                          /* 11 bits remain */
  if (e < -14)
    drop += -14 - e;
  u64 keep = drop > 63 ? 0 : m >> drop, rest = drop > 63 ? m : m << (64 - drop), tie = 1ull << 63;
  keep += rest > tie || (rest == tie && (keep & 1));
  /* keep has the leading bit of a normal number, which adds 1 to the exponent. */
  return float_of(sign | ((e < -14 ? 0 : (unsigned)(e + 14) << 10) + (unsigned)keep));
}

float __truncsfhf2(float x) {
  unsigned u = bits_of(x), sign = u >> 16 & 0x8000, e = u >> 23 & 255, m = u & 0x7fffff;
  if (e == 255)
    return float_of(sign | 0x7c00 | (m ? 0x200 | m >> 13 : 0));
  return e ? pack(sign, (int)e - 127, (u64)(m | 0x800000) << 40) : float_of(sign);
}

float __truncdfhf2(double x) {
  union { double d; u64 u; } c = {x};
  unsigned sign = c.u >> 48 & 0x8000;
  int e = c.u >> 52 & 2047;
  u64 m = c.u & 0xfffffffffffffull;
  if (e == 2047)
    return float_of(sign | 0x7c00 | (m ? 0x200 | (unsigned)(m >> 42) : 0));
  return e ? pack(sign, e - 1023, (m | 1ull << 52) << 11) : float_of(sign);
}

#if __LDBL_MANT_DIG__ != 53
#if __LDBL_MANT_DIG__ == 64
float __truncxfhf2(long double x) {
#else
float __trunctfhf2(long double x) {
#endif
  union { long double d; struct { u64 lo, hi; } u; } c = {x};
#if __LDBL_MANT_DIG__ == 64
  unsigned se = c.u.hi & 0xffff;
  u64 m = c.u.lo, frac = m << 1;
#else
  unsigned se = c.u.hi >> 48;
  u64 frac = c.u.hi << 16 | c.u.lo >> 48;
  frac |= (c.u.lo << 16) != 0;            /* what is lost says only: not a tie */
  u64 m = 1ull << 63 | frac >> 1 | (frac & 1);
#endif
  unsigned sign = se & 0x8000;
  int e = se & 0x7fff;
  if (e == 0x7fff)
    return float_of(sign | 0x7c00 | (frac ? 0x200 | (unsigned)(frac >> 54) : 0));
  return e ? pack(sign, e - 16383, m) : float_of(sign);
}
#endif

#elif defined(__aarch64__)

typedef unsigned long long u64;

/* long double to _Float16: by way of a double that keeps the sticky bit. */
#if __LDBL_MANT_DIG__ == 113
float __trunctfhf2(long double x) {
  union { long double d; struct { u64 lo, hi; } u; } c = {x};
  union { u64 u; double d; } r;
  u64 sign = c.u.hi >> 63 << 63;
  int e = c.u.hi >> 48 & 0x7fff;
  u64 frac = (c.u.hi & 0xffffffffffffull) << 4 | c.u.lo >> 60;
  frac |= (c.u.lo << 4) != 0;
  if (e == 0x7fff)
    r.u = sign | 0x7ff0000000000000ull | (frac ? frac | 1ull << 51 : 0);
  else if (e < 16383 - 100)
    r.u = sign | (e | frac ? 1 : 0);
  else if (e > 16383 + 100)
    r.u = sign | 0x7ff0000000000000ull;
  else
    r.u = sign | (u64)(e - 16383 + 1023) << 52 | frac;
  float h;
  __asm__("fcvt %h0, %d1" : "=w"(h) : "w"(r.d));
  return h;
}
#endif
#endif
