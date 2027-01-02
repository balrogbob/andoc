// Floating point to_chars, and from_chars on strtod. The C locale's decimal
// point is assumed to be '.' there and in hexadecimal output, as it is unless
// the program calls setlocale.
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <charconv>
#include <limits>

#include "decimal.h"

namespace std { inline namespace __ac {

namespace {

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

// The shortest digits that read back the same as v (finite, not negative).
template<class T> Decimal shortest(T v, char* d) {
  if constexpr (numeric_limits<T>::digits == numeric_limits<float>::digits)
    return shortest_digits(static_cast<float>(v), d);
  else if constexpr (numeric_limits<T>::digits == numeric_limits<double>::digits)
    return shortest_digits(static_cast<double>(v), d);
  else {
    char room[exact_room<T>], text[64];
    Decimal r = {1, 0};
    for (int n = 1; n <= numeric_limits<T>::max_digits10; n++) {
      r = exact_digits(v, false, n, room);
      memcpy(text, room, static_cast<size_t>(r.n));
      snprintf(text + r.n, sizeof text - r.n, "e%d", r.exp - r.n + 1);
      if (parse<T>(text, nullptr) == v)
        break;
    }
    while (r.n > 1 && room[r.n - 1] == '0')
      r.n--;
    memcpy(d, room, static_cast<size_t>(r.n));
    return r;
  }
}

// What the text is written to. Text that does not fit is dropped.
struct Writer {
  char* p;
  char* end;
  bool full;

  void put(const char* s, int n) {
    if (n > end - p) {
      full = true;
    } else if (n > 0) {
      memcpy(p, s, static_cast<size_t>(n));
      p += n;
    }
  }
  void put(char c) { put(&c, 1); }
  void zeros(int n) {
    if (n > end - p) {
      full = true;
    } else if (n > 0) {
      memset(p, '0', static_cast<size_t>(n));
      p += n;
    }
  }
  to_chars_result result() const { return full ? to_chars_result{end, errc::value_too_large} : to_chars_result{p, errc()}; }
};

// d.ddde+XX with `after` digits after the point.
void scientific_form(Writer& w, const char* d, Decimal r, int after) {
  w.put(r.n ? d[0] : '0');
  if (after > 0) {
    w.put('.');
    int have = r.n - 1 < after ? r.n - 1 : after;
    w.put(d + 1, have);
    w.zeros(after - (have > 0 ? have : 0));
  }
  char buf[20];
  char* end = buf + sizeof buf;
  char* p = put_uint(end, static_cast<uint64_t>(r.exp < 0 ? -r.exp : r.exp));
  if (end - p < 2)
    *--p = '0';
  *--p = r.exp < 0 ? '-' : '+';
  *--p = 'e';
  w.put(p, static_cast<int>(end - p));
}

// The same number without an exponent.
void fixed_form(Writer& w, const char* d, Decimal r, int after) {
  int whole = r.n ? r.exp + 1 : 0, used = 0;
  if (whole <= 0) {
    w.put('0');
  } else {
    used = r.n < whole ? r.n : whole;
    w.put(d, used);
    w.zeros(whole - used);
  }
  if (after > 0) {
    w.put('.');
    int lead = whole < 0 ? -whole : 0;
    if (lead > after)
      lead = after;
    w.zeros(lead);
    int have = r.n - used < after - lead ? r.n - used : after - lead;
    w.put(d + used, have);
    w.zeros(after - lead - have);
  }
}

// Infinity and NaN, and the sign of a number. True if that is all.
template<class T> bool begin_number(Writer& w, T& value) {
  if (signbit(value)) {
    w.put('-');
    value = -value;
  }
  if (isfinite(value))
    return false;
  w.put(isnan(value) ? "nan" : "inf", 3);
  return true;
}

// Hexadecimal; the C library's text begins with "0x".
template<class T> void hex_form(Writer& w, T value, int precision) {
  // The first digit depends on the type.
  auto print = [&](char* to, size_t size) {
    if constexpr (sizeof(T) <= sizeof(double))
      return precision < 0 ? snprintf(to, size, "%a", static_cast<double>(value))
                           : snprintf(to, size, "%.*a", precision, static_cast<double>(value));
    else
      return precision < 0 ? snprintf(to, size, "%La", value) : snprintf(to, size, "%.*La", precision, value);
  };
  char buf[128];
  int n = print(buf, sizeof buf);
  if (n >= static_cast<int>(sizeof buf)) {
    char* big = n - 2 <= w.end - w.p ? static_cast<char*>(malloc(static_cast<size_t>(n) + 1)) : nullptr;
    if (!big) {
      w.full = true;
      return;
    }
    print(big, static_cast<size_t>(n) + 1);
    w.put(big + 2, n - 2);
    free(big);
    return;
  }
  if (precision < 0)
    n = strip_hex(buf, n);
  w.put(buf + 2, n - 2);
}

// fmt is 0 for the plain overload: whichever of fixed and scientific is
// shorter.
template<class T>
to_chars_result write_shortest(char* first, char* last, T value, int fmt) {
  Writer w = {first, last, false};
  if (begin_number(w, value))
    return w.result();
  if (fmt == int(chars_format::hex)) {
    hex_form(w, value, -1);
    return w.result();
  }
  char d[exact_room<T>];
  Decimal r = shortest(value, d);
  int n = r.n, exp = r.exp;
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
  if (scientific) {
    scientific_form(w, d, r, n - 1);
  } else {
    if (exp > n - 1 && exp >= numeric_limits<T>::digits10)
      r = exact_digits(value, true, 0, d);           // a large integer is written in full
    fixed_form(w, d, r, r.n - 1 - r.exp);
  }
  return w.result();
}

template<class T>
to_chars_result write_precise(char* first, char* last, T value, chars_format fmt,
                              int precision) {
  Writer w = {first, last, false};
  if (begin_number(w, value))
    return w.result();
  if (precision < 0)
    precision = 6;
  if (fmt == chars_format::hex) {
    hex_form(w, value, precision);
    return w.result();
  }
  char d[exact_room<T>];
  constexpr int most = exact_room<T>;  // no number has more digits
  int p = precision < most ? precision : most;
  if (fmt == chars_format::fixed) {
    Decimal r = exact_digits(value, true, p, d);
    fixed_form(w, d, r, precision);
  } else if (fmt == chars_format::scientific) {
    Decimal r = exact_digits(value, false, p + 1, d);
    scientific_form(w, d, r, precision);
  } else {
    Decimal r = exact_digits(value, false, p ? p : 1, d);
    while (r.n > 1 && d[r.n - 1] == '0')
      r.n--;
    if (r.exp < -4 || r.exp >= (precision ? precision : 1))
      scientific_form(w, d, r, r.n - 1);
    else
      fixed_form(w, d, r, r.n - 1 - r.exp);
  }
  return w.result();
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
