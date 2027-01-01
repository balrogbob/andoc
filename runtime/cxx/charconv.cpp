// Floating point to_chars and from_chars, on snprintf and strtod. The C
// locale's decimal point is assumed to be '.', as it is unless the program
// calls setlocale.
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <charconv>
#include <limits>

namespace std { inline namespace __ac {

namespace {

to_chars_result put(char* first, char* last, const char* s, size_t n) {
  if (n > static_cast<size_t>(last - first))
    return {last, errc::value_too_large};
  memcpy(first, s, n);
  return {first + n, errc()};
}

// Windows writes all the digits of %a.
int strip_hex([[maybe_unused]] char* s, int n) {
#ifdef _WIN32
  char *p = static_cast<char*>(memchr(s, 'p', n)), *end = p;
  while (p && p[-1] == '0' && memchr(s, '.', p - s))
    p--;
  if (p && p[-1] == '.')
    p--;
  if (p) {
    memmove(p, end, s + n + 1 - end);
    n -= static_cast<int>(end - p);
  }
#endif
  return n;
}

template<class T> T parse(const char* s, char** end);
template<> float parse(const char* s, char** end) { return strtof(s, end); }
template<> double parse(const char* s, char** end) { return strtod(s, end); }
template<> long double parse(const char* s, char** end) { return strtold(s, end); }

// The shortest significant digits of v (finite, not negative) and the decimal
// exponent of the first one.
template<class T>
int shortest(T v, char* digits, int& exp) {
  char buf[64];
  int max = numeric_limits<T>::max_digits10;
  int p = 0;
  for (; p < max; p++) {
    snprintf(buf, sizeof buf, "%.*Le", p, static_cast<long double>(v));
    if (parse<T>(buf, nullptr) == v)
      break;
  }
  int n = 0;
  const char* s = buf;
  for (; *s != 'e'; s++)
    if (*s != '.')
      digits[n++] = *s;
  exp = atoi(s + 1);
  while (n > 1 && digits[n - 1] == '0')
    n--;
  return n;
}

// d.ddde+XX
char* scientific_form(char* out, const char* digits, int n, int exp) {
  *out++ = digits[0];
  if (n > 1) {
    *out++ = '.';
    memcpy(out, digits + 1, n - 1);
    out += n - 1;
  }
  return out + snprintf(out, 16, "e%c%02d", exp < 0 ? '-' : '+', exp < 0 ? -exp : exp);
}

// The same digits without an exponent. A large integer is written in full.
template<class T>
int fixed_form(char* out, size_t size, T v, const char* digits, int n, int exp) {
  if (exp >= n - 1)
    return snprintf(out, size, "%.0Lf", static_cast<long double>(v));
  char* p = out;
  if (exp < 0) {
    *p++ = '0';
    *p++ = '.';
    for (int i = -1; i > exp; i--)
      *p++ = '0';
    memcpy(p, digits, n);
    p += n;
  } else {
    memcpy(p, digits, exp + 1);
    p += exp + 1;
    *p++ = '.';
    memcpy(p, digits + exp + 1, n - exp - 1);
    p += n - exp - 1;
  }
  return static_cast<int>(p - out);
}

// fmt is 0 for the plain overload: whichever of fixed and scientific is
// shorter.
template<class T>
to_chars_result write_shortest(char* first, char* last, T value, int fmt) {
  char out[5200];
  char* p = out;
  if (signbit(value)) {
    *p++ = '-';
    value = -value;
  }
  if (!isfinite(value)) {
    memcpy(p, isnan(value) ? "nan" : "inf", 3);
    return put(first, last, out, p + 3 - out);
  }
  if (fmt == int(chars_format::hex)) {
    char buf[64];
    int n = snprintf(buf, sizeof buf, "%La", static_cast<long double>(value));
    if (sizeof(T) <= sizeof(double))
      n = snprintf(buf, sizeof buf, "%a", static_cast<double>(value));
    n = strip_hex(buf, n);
    memcpy(p, buf + 2, n - 2);  // without "0x"
    return put(first, last, out, p - out + n - 2);
  }
  char digits[48];
  int exp;
  int n = shortest(value, digits, exp);
  bool scientific;
  if (fmt == int(chars_format::scientific)) {
    scientific = true;
  } else if (fmt == int(chars_format::fixed)) {
    scientific = false;
  } else if (fmt == int(chars_format::general)) {
    scientific = exp < -4 || exp >= 6;  // %g with the default precision
  } else {
    int fixed_len = exp >= n - 1 ? exp + 1 : exp < 0 ? n - exp + 1 : n + 1;
    int e = exp < 0 ? -exp : exp;
    int sci_len = n + (n > 1) + 2 + (e >= 1000 ? 4 : e >= 100 ? 3 : 2);
    scientific = sci_len < fixed_len;
  }
  if (scientific)
    p = scientific_form(p, digits, n, exp);
  else
    p += fixed_form(p, sizeof out - 1, value, digits, n, exp);
  return put(first, last, out, p - out);
}

template<class T>
to_chars_result write_precise(char* first, char* last, T value, chars_format fmt,
                              int precision) {
  if (!isfinite(value))
    return write_shortest(first, last, value, 0);
  char format[] = "%.*Lg";
  format[4] = fmt == chars_format::scientific ? 'e'
              : fmt == chars_format::fixed    ? 'f'
              : fmt == chars_format::hex      ? 'a'
                                              : 'g';
  long double v = value;
  if (precision < 0)
    precision = 6;
  char buf[256];
  int n = snprintf(buf, sizeof buf, format, precision, v);
  if (n < 0)
    return {last, errc::value_too_large};
  if (fmt == chars_format::hex) {
    char* x = static_cast<char*>(memchr(buf, 'x', n < 4 ? n : 4));
    if (x) {
      memmove(x - 1, x + 1, n - (x + 1 - buf) + 1);
      n -= 2;
    }
  }
  if (n < static_cast<int>(sizeof buf))
    return put(first, last, buf, n);
  if (n > last - first)
    return {last, errc::value_too_large};
  char* big = static_cast<char*>(malloc(n + 1));
  if (!big)
    return {last, errc::not_enough_memory};
  snprintf(big, n + 1, format, precision, v);
  to_chars_result r = put(first, last, big, n);
  free(big);
  return r;
}

// Copies the longest prefix that is a number in the format of from_chars into
// buf; returns its length, 0 if there is none.
size_t scan(const char* first, const char* last, chars_format fmt, char* buf, size_t size) {
  const char* p = first;
  size_t n = 0;
  auto take = [&] {
    if (n + 1 < size)
      buf[n++] = *p;
    ++p;
  };
  auto lower = [](char c) { return static_cast<char>(c | 0x20); };
  if (p != last && *p == '-')
    take();
  if (last - p >= 3 && (lower(*p) == 'i' || lower(*p) == 'n')) {
    const char* word = lower(*p) == 'i' ? "infinity" : "nan";
    size_t k = 0;
    while (p + k != last && word[k] && lower(p[k]) == word[k])
      k++;
    if (k < 3)
      return 0;
    if (k != 8)
      k = 3;
    while (k--)
      take();
    return p - first;
  }
  bool hex = fmt == chars_format::hex;
  if (hex) {
    buf[n++] = '0';
    buf[n++] = 'x';
  }
  auto digit = [&](char c) {
    return (c >= '0' && c <= '9') || (hex && lower(c) >= 'a' && lower(c) <= 'f');
  };
  size_t digits = 0;
  for (; p != last && digit(*p); digits++)
    take();
  if (p != last && *p == '.') {
    take();
    for (; p != last && digit(*p); digits++)
      take();
  }
  if (!digits)
    return 0;
  bool exponent_allowed = hex || (int(fmt) & int(chars_format::scientific));
  bool has_exponent = false;
  if (exponent_allowed && p != last && lower(*p) == (hex ? 'p' : 'e')) {
    const char* q = p + 1;
    if (q != last && (*q == '+' || *q == '-'))
      ++q;
    if (q != last && *q >= '0' && *q <= '9') {
      while (p != q)
        take();
      while (p != last && *p >= '0' && *p <= '9')
        take();
      has_exponent = true;
    }
  }
  if (fmt == chars_format::scientific && !has_exponent)
    return 0;
  buf[n] = 0;
  return p - first;
}

template<class T>
from_chars_result read(const char* first, const char* last, T& value, chars_format fmt) {
  char local[128];
  size_t size = static_cast<size_t>(last - first) + 3;
  char* buf = size <= sizeof local ? local : static_cast<char*>(malloc(size));
  if (!buf)
    return {first, errc::not_enough_memory};
  memset(buf, 0, size <= sizeof local ? sizeof local : size);
  size_t used = scan(first, last, fmt, buf, size);
  from_chars_result r = {first, errc::invalid_argument};
  if (used) {
    if (!buf[0] || (buf[0] == '-' && !buf[1])) {
      // inf or nan: the text itself.
      size_t n = used < size - 1 ? used : size - 1;
      memcpy(buf, first, n);
      buf[n] = 0;
    }
    int saved = errno;
    errno = 0;
    T v = parse<T>(buf, nullptr);
    r = {first + used, errc()};
    if (errno == ERANGE && (v == 0 || !isfinite(v)))
      r.ec = errc::result_out_of_range;
    else
      value = v;
    errno = saved;
  }
  if (buf != local)
    free(buf);
  return r;
}

}

#define FLOATING(T)                                                                   \
  to_chars_result to_chars(char* first, char* last, T value) noexcept {               \
    return write_shortest(first, last, value, 0);                                     \
  }                                                                                   \
  to_chars_result to_chars(char* first, char* last, T value, chars_format fmt) noexcept { \
    return write_shortest(first, last, value, int(fmt));                              \
  }                                                                                   \
  to_chars_result to_chars(char* first, char* last, T value, chars_format fmt,        \
                           int precision) noexcept {                                  \
    return write_precise(first, last, value, fmt, precision);                         \
  }                                                                                   \
  from_chars_result from_chars(const char* first, const char* last, T& value,         \
                               chars_format fmt) noexcept {                           \
    return read(first, last, value, fmt);                                             \
  }
FLOATING(float)
FLOATING(double)
FLOATING(long double)

}}
