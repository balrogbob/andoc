// target.c - target triples and per-target properties.
#include <float.h>
#include "andoc.h"

Target target;

static void fill(Target *t) {
  t->char_is_unsigned = (t->arch == ARCH_ARM64);
  t->long_double_size = 16;
  // Android uses IEEE quad long double on both 64-bit ABIs; aarch64 Linux
  // does too. x86_64 Linux uses the x87 80-bit format padded to 16 bytes.
  t->long_double_is_quad = !(t->arch == ARCH_X86_64 && t->os == OS_LINUX);
  t->pic = true;
  t->long_size = 8;
  char *arch = t->arch == ARCH_ARM64 ? "aarch64" : "x86_64";
  if (t->os == OS_WINDOWS) {
    // Windows: MS x64 ABI, long double is double, no GOT (the PE linker
    // writes base relocations instead), signed char.
    t->ms_abi = true;
    t->long_double_size = 8;
    t->long_double_is_quad = false;
    t->long_double_is_double = true;
    t->pic = false;
    t->long_size = t->posix ? 8 : 4;
    t->triple = format("%s-windows%s", arch, t->posix ? "-posix" : "");
    return;
  }
  if (t->os == OS_ANDROID)
    t->triple = format("%s-linux-android%d", arch, t->api_level);
  else
    t->triple = format("%s-linux-gnu", arch);
}

bool target_parse(char *triple, Target *out) {
  Target t = {0};
  if (startswith(triple, "aarch64") || startswith(triple, "arm64"))
    t.arch = ARCH_ARM64;
  else if (startswith(triple, "x86_64") || startswith(triple, "amd64"))
    t.arch = ARCH_X86_64;
  else
    return false;

  char *android = strstr(triple, "android");
  if (strstr(triple, "windows") || strstr(triple, "mingw") || strstr(triple, "cygwin")) {
    // x86_64-windows, x86_64-pc-windows-msvc, x86_64-w64-mingw32: native.
    // x86_64-windows-posix, x86_64-pc-cygwin: the POSIX-layer flavour.
    if (t.arch != ARCH_X86_64)
      return false;
    t.os = OS_WINDOWS;
    t.posix = strstr(triple, "posix") || strstr(triple, "cygwin");
  } else if (android) {
    t.os = OS_ANDROID;
    char *num = android + strlen("android");
    t.api_level = isdigit((unsigned char)*num) ? atoi(num) : 24;
  } else if (strstr(triple, "linux") || !strchr(triple, '-')) {
    // A bare "aarch64"/"x86_64" means the same OS as the host.
    Target host;
    target_set_host_default(&host);
    if (strchr(triple, '-')) {
      t.os = OS_LINUX;
    } else {
      // (Windows only on x86_64.)
      bool ok = host.os != OS_WINDOWS || t.arch == ARCH_X86_64;
      t.os = ok ? host.os : OS_LINUX;
      t.api_level = host.api_level;
    }
  } else {
    return false;
  }
  fill(&t);
  *out = t;
  return true;
}

void target_set_host_default(Target *out) {
  Target t = {0};
#if defined(_WIN32)
  t.arch = ARCH_X86_64;   // the only Windows target; Windows on arm64 runs it too
#elif defined(__aarch64__)
  t.arch = ARCH_ARM64;
#else
  t.arch = ARCH_X86_64;
#endif
#if defined(__ANDROID__)
  t.os = OS_ANDROID;
#ifdef __ANDROID_API__
  t.api_level = __ANDROID_API__ < 24 ? 24 : __ANDROID_API__;
#else
  t.api_level = 24;
#endif
#elif defined(_WIN32)
  t.os = OS_WINDOWS;
#else
  t.os = OS_LINUX;
#endif
  fill(&t);
  *out = t;
}

// The double bits of snan_value(): a payload that a float can hold as well.
#define SNAN_BITS 0x7ffcb49860000000ULL

long double snan_value(void) {
  uint64_t b = SNAN_BITS;
  double d;
  memcpy(&d, &b, 8);
  return d;
}

bool is_snan_value(long double v) {
  if (v == v)
    return false;
  double d = (double)v;
  uint64_t b;
  memcpy(&b, &d, 8);
  return (b & INT64_MAX) == SNAN_BITS;
}

uint32_t float_const_bits(long double v) {
  float f = (float)v;
  uint32_t b;
  memcpy(&b, &f, 4);
  return is_snan_value(v) ? (b & 0x80000000u) | 0x7fa00000u : b;
}

uint64_t double_const_bits(long double v) {
  double d = (double)v;
  uint64_t b;
  memcpy(&b, &d, 8);
  return is_snan_value(v) ? (b & (1ULL << 63)) | 0x7ff4000000000000ULL : b;
}

// The half nearest to v, and the value of one.
uint16_t half_bits(long double v) {
  double d = (double)v;
  uint64_t b;
  memcpy(&b, &d, 8);
  int sign = (int)(b >> 63) << 15;
  if (v != v)
    return (uint16_t)(sign | 0x7e00);
  long double a = v < 0 ? -v : v;
  if (a >= 65520)
    return (uint16_t)(sign | 0x7c00);
  // a in units of the last place, which is 2^-24 for the smallest numbers.
  int e = 0;
  a *= 16777216;
  for (; a >= 2048; e++)
    a /= 2;
  int m = (int)a;
  long double rest = a - m;
  m += rest > 0.5L || (rest == 0.5L && m & 1);
  // (a carry out of the significand goes into the exponent)
  return (uint16_t)(sign | ((m >= 1024 ? e << 10 : 0) + m));
}

long double half_value(uint16_t b) {
  int e = b >> 10 & 31, m = b & 0x3ff;
  long double v;
  if (e == 31) {
    v = m ? __builtin_nanl("") : __builtin_infl();
  } else {
    v = e ? m + 1024 : m;
    for (int i = e ? e : 1; i > 1; i--)
      v *= 2;
    v /= 16777216;
  }
  return b >> 15 ? -v : v;
}

// The target's in-memory bytes of the long double v, as a 16-byte slot. The
// value is read from the host's own long double format, whatever it is (no
// libm: frexpl/ldexpl are not in older Bionic). Host formats: binary128
// (aarch64, Android), x87 80-bit (x86_64), or binary64 (hosts where long
// double is double). Target formats: IEEE binary128 when
// target.long_double_is_quad (Android, aarch64 Linux), otherwise the x87
// 80-bit format in the first 10 bytes with the rest zero (x86_64 Linux).
void ldouble_target_bytes(long double v, uint8_t out[16]) {
  // Decompose into sign, unbiased exponent class and a 113-bit significand
  // (hi:lo, fraction bits only, 112 bits), in binary128 terms.
  uint64_t sign, bexp, fhi, flo;   // bexp: binary128 biased exponent
  if (LDBL_MANT_DIG == 113) {
    uint64_t w[2];
    memcpy(w, &v, 16);
    sign = w[1] >> 63;
    bexp = (w[1] >> 48) & 0x7fff;
    fhi = w[1] & 0xffffffffffffULL;
    flo = w[0];
  } else if (LDBL_MANT_DIG == 64) {
    uint64_t mant = 0;
    uint16_t se = 0;
    memcpy(&mant, &v, 8);
    memcpy(&se, (char *)&v + 8, 2);
    sign = se >> 15;
    bexp = se & 0x7fff;
    uint64_t frac = mant & 0x7fffffffffffffffULL;
    // x87 and binary128 share the bias and minimum exponent, so denormals
    // (exponent field 0, integer bit 0) map field for field.
    fhi = frac >> 15;
    flo = (frac & 0x7fff) << 49;
  } else {
    double d = (double)v;
    uint64_t b;
    memcpy(&b, &d, 8);
    sign = b >> 63;
    uint64_t e = (b >> 52) & 0x7ff, frac = b & 0xfffffffffffffULL;
    if (e == 0x7ff)
      bexp = 0x7fff;
    else if (e == 0 && frac == 0)
      bexp = 0;
    else if (e == 0) {                 // binary64 denormal: normal in binary128
      int sh = 0;
      while (!(frac & (1ULL << 52))) { frac <<= 1; sh++; }
      frac &= 0xfffffffffffffULL;
      bexp = (uint64_t)(1 - 1023 + 16383 - sh);
    } else
      bexp = e - 1023 + 16383;
    fhi = frac >> 4;
    flo = (frac & 0xf) << 60;
  }

  if (is_snan_value(v)) {
    fhi = 0x400000000000ULL;   // quiet bit clear, the next one set
    flo = 0;
  }
  memset(out, 0, 16);
  if (target.long_double_is_double) {
    // Windows: long double is an IEEE binary64 (8 bytes, no padding).
    uint64_t b = double_const_bits(v);
    memcpy(out, &b, 8);
    return;
  }
  if (target.long_double_is_quad) {
    uint64_t hi = (sign << 63) | (bexp << 48) | fhi;
    memcpy(out, &flo, 8);
    memcpy(out + 8, &hi, 8);
    return;
  }
  // x87 80-bit: explicit integer bit, 63 fraction bits (truncated).
  uint64_t frac63 = (fhi << 15) | (flo >> 49);
  uint64_t mant = frac63;
  if (bexp != 0)
    mant |= 1ULL << 63;
  if (bexp == 0x7fff && (fhi | flo) && !is_snan_value(v))
    mant |= 1ULL << 62;                // keep NaNs NaN after truncation
  uint16_t se = (uint16_t)((sign << 15) | bexp);
  memcpy(out, &mant, 8);
  memcpy(out + 8, &se, 2);
}
