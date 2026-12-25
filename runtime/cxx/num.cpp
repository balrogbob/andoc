// Number formatting and parsing for the streams. The C locale's decimal point
// is assumed to be '.', as it is unless the program calls setlocale.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ios>
#include <__ac/num_format.h>
#include <__ac/num_parse.h>

namespace std { inline namespace __ac { namespace __detail {

const char* __format_int(char (&buf)[__int_chars], unsigned long long magnitude,
                         bool negative, bool is_signed, unsigned flags, size_t& prefix) {
  unsigned base = flags & ios_base::hex ? 16 : flags & ios_base::oct ? 8 : 10;
  // As with printf, conflicting base flags mean decimal.
  if ((flags & ios_base::basefield) != ios_base::hex &&
      (flags & ios_base::basefield) != ios_base::oct)
    base = 10;
  const char* digits = flags & ios_base::uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
  char* p = buf + sizeof buf;
  unsigned long long v = magnitude;
  do {
    *--p = digits[v % base];
    v /= base;
  } while (v);
  prefix = 0;
  if ((flags & ios_base::showbase) && magnitude) {
    if (base == 16) {
      *--p = flags & ios_base::uppercase ? 'X' : 'x';
      *--p = '0';
      prefix = 2;
    } else if (base == 8) {
      *--p = '0';
    }
  }
  if (base == 10 && (negative || (is_signed && (flags & ios_base::showpos)))) {
    *--p = negative ? '-' : '+';
    prefix = 1;
  }
  return p;
}

template<class T>
void __float_text::__format(T v, unsigned flags, ptrdiff_t precision, bool longer) {
  char format[10];
  char* f = format;
  *f++ = '%';
  if (flags & ios_base::showpos)
    *f++ = '+';
  if (flags & ios_base::showpoint)
    *f++ = '#';
  unsigned field = flags & ios_base::floatfield;
  bool hex = field == ios_base::floatfield;
  if (!hex) {
    *f++ = '.';
    *f++ = '*';
  }
  if (longer)
    *f++ = 'L';
  char conversion = hex ? 'a' : field == ios_base::fixed ? 'f'
                    : field == ios_base::scientific ? 'e' : 'g';
  if (flags & ios_base::uppercase)
    conversion = static_cast<char>(conversion - 'a' + 'A');
  *f++ = conversion;
  *f = 0;
  int digits = precision < 0 ? 6 : static_cast<int>(precision);
  auto print = [&](char* out, size_t size) {
    return hex ? snprintf(out, size, format, v) : snprintf(out, size, format, digits, v);
  };
  int n = print(__small, sizeof __small);
  if (n >= static_cast<int>(sizeof __small)) {
    __big = static_cast<char*>(malloc(n + 1));
    if (!__big)
      __throw_bad_alloc();
    print(__big, n + 1);
  }
  __n = n < 0 ? 0 : n;
}
__float_text::__float_text(double v, unsigned flags, ptrdiff_t precision) {
  __format(v, flags, precision, false);
}
__float_text::__float_text(long double v, unsigned flags, ptrdiff_t precision) {
  __format(v, flags, precision, true);
}
__float_text::~__float_text() { free(__big); }
size_t __float_text::prefix() const {
  const char* s = data();
  size_t n = s[0] == '-' || s[0] == '+';
  if (s[n] == '0' && (s[n + 1] == 'x' || s[n + 1] == 'X'))
    n += 2;
  return n;
}

void __token::__grow() {
  size_t cap = 2 * __cap;
  char* p = static_cast<char*>(realloc(__big, cap));
  if (!p)
    __throw_bad_alloc();
  if (!__big)
    memcpy(p, __small, __n);
  __big = p;
  __cap = cap;
}
void __token::__grow_free() { free(__big); }

namespace {
bool is_digit(char c, int base) {
  if (c >= '0' && c <= '9')
    return c - '0' < base;
  char l = static_cast<char>(c | 0x20);
  return base == 16 && l >= 'a' && l <= 'f';
}
}

// States: 0 start, 1 after a sign, 2 after a leading zero, 3 in the digits,
// 4 after "0x".
bool __int_scan::accept(char c) {
  if (__state == 0 && (c == '+' || c == '-')) {
    __state = 1;
    return true;
  }
  if (__state < 2 && c == '0') {
    __state = 2;
    return true;
  }
  if (__state == 2 && (c == 'x' || c == 'X') && (__base == 0 || __base == 16)) {
    __base = 16;
    __state = 4;
    return true;
  }
  if (__base == 0)
    __base = __state == 2 ? 8 : 10;
  if (!is_digit(c, __base))
    return false;
  __state = 3;
  return true;
}

// States: 0 start, 1 after a sign, 2 in the mantissa, 3 after the exponent
// letter, 4 in the exponent.
bool __float_scan::accept(char c) {
  switch (__state) {
  case 0:
    if (c == '+' || c == '-') {
      __state = 1;
      return true;
    }
    [[fallthrough]];
  case 1:
  case 2:
    if ((c == 'x' || c == 'X') && __zero) {
      __hex = true;
      __digits = false;
      return true;
    }
    // "x" may only follow a single leading zero.
    __zero = c == '0' && !__digits && !__dot && !__hex;
    if (is_digit(c, __hex ? 16 : 10)) {
      __digits = true;
    } else if (c == '.' && !__dot) {
      __dot = true;
    } else if (__digits && (c | 0x20) == (__hex ? 'p' : 'e')) {
      __state = 3;
      return true;
    } else {
      return false;
    }
    __state = 2;
    return true;
  case 3:
    if (c == '+' || c == '-') {
      __state = 4;
      return true;
    }
    [[fallthrough]];
  default:
    if (c < '0' || c > '9')
      return false;
    __state = 4;
    return true;
  }
}

unsigned long long __to_integer(__token& t, int base, bool is_signed, unsigned long long max,
                                bool& ok) {
  const char* s = t.c_str();
  bool negative = *s == '-';
  if (*s == '-' || *s == '+')
    ++s;
  char* end;
  int saved = errno;
  errno = 0;
  unsigned long long v = strtoull(s, &end, base);
  bool overflow = errno == ERANGE;
  errno = saved;
  if (!*s || *end) {
    ok = false;
    return 0;
  }
  unsigned long long limit = is_signed && negative ? max + 1 : max;
  if (overflow || v > limit) {
    ok = false;
    return is_signed && negative ? 0 - (max + 1) : max;
  }
  return negative ? 0 - v : v;
}

namespace {
float numeric_max(float) { return __FLT_MAX__; }
double numeric_max(double) { return __DBL_MAX__; }
long double numeric_max(long double) { return __LDBL_MAX__; }
template<class T>
bool floating(__token& t, T& v, T parse(const char*, char**)) {
  const char* s = t.c_str();
  char* end;
  int saved = errno;
  errno = 0;
  T r = parse(s, &end);
  bool range = errno == ERANGE;
  errno = saved;
  if (end == s || *end) {
    v = 0;
    return false;
  }
  // Too large clamps to the largest value; too small is accepted as it is.
  if (range && __builtin_isinf(r)) {
    T max = numeric_max(r);
    v = r > 0 ? max : -max;
    return false;
  }
  v = r;
  return true;
}
}
bool __to_floating(__token& t, float& v) { return floating(t, v, strtof); }
bool __to_floating(__token& t, double& v) { return floating(t, v, strtod); }
bool __to_floating(__token& t, long double& v) { return floating(t, v, strtold); }

}}}
