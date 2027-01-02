// Decimal digits of floating-point numbers, for <charconv>.
//
// The shortest digits that read back the same are found with Schubfach
// (R. Giulietti, "The Schubfach way to render doubles"). A given number of
// digits is exact, and rounded to even in a tie, on every system.
#ifndef DECIMAL_H
#define DECIMAL_H

#include <stdint.h>
#include <string.h>
#include <limits>
#include "pow10_table.h"

namespace {

using std::numeric_limits;
using Wide = unsigned __int128;

// The digits d[0].d[1]d[2]... * 10^exp of a number that is not zero; "0" and 0
// for zero.
struct Decimal {
  int n, exp;
};

char* put_uint(char* end, uint64_t v) {
  while (v >= 100) {
    unsigned r = unsigned(v % 100);
    v /= 100;
    *--end = char('0' + r % 10);
    *--end = char('0' + r / 10);
  }
  if (v >= 10) {
    *--end = char('0' + v % 10);
    v /= 10;
  }
  *--end = char('0' + v);
  return end;
}

// floor(log2(10^k)) and floor(log10(2^q)), or of 3/4 * 2^q.
int log2_pow10(int k) { return (k * 1741647) >> 19; }
int log10_pow2(int q, bool three_quarters) { return (q * 1262611 - (three_quarters ? 524031 : 0)) >> 22; }

// The integer part of g * c / 2^128 (or 2^64), its last bit set if anything follows.
uint64_t round_to_odd(const unsigned long long* g, uint64_t c) {
  Wide x = Wide(g[1]) * c, y = Wide(g[0]) * c + uint64_t(x >> 64);
  return uint64_t(y >> 64) | (uint64_t(y) > 1);
}
uint32_t round_to_odd(const unsigned long long* g, uint32_t c) {
  Wide p = Wide(g[0] + 1) * c;
  return uint32_t(p >> 64) | (uint32_t(uint64_t(p) >> 32) > 1);
}

// Some s * 10^k: the shortest in the interval that rounds to c * 2^q, and the
// closest of those. U is as wide as the type.
template<class U> uint64_t schubfach(U c, int q, bool closer, int& k) {
  U odd = c & 1;
  k = log10_pow2(q, closer);
  int h = q + log2_pow10(-k) + 1;
  const unsigned long long* g = pow10_table[292 - k];
  U low = round_to_odd(g, U((4 * c - 2 + closer) << h)) + odd;
  U v = round_to_odd(g, U((4 * c) << h));
  U high = round_to_odd(g, U((4 * c + 2) << h)) - odd;
  U s = v / 4;
  if (s >= 10) {
    U t = s / 10;
    bool below = low <= 40 * t, above = 40 * t + 40 <= high;
    if (below != above) {
      k++;
      return t + above;
    }
  }
  bool below = low <= 4 * s, above = 4 * s + 4 <= high;
  if (below != above)
    return s + above;
  U middle = 4 * s + 2;
  return s + (v > middle || (v == middle && (s & 1)));
}

Decimal from_integer(char* d, uint64_t s, int k) {
  char buf[20];
  char* end = buf + 20;
  char* p = put_uint(end, s);
  int n = int(end - p);
  Decimal r = {n, k + n - 1};
  while (r.n > 1 && p[r.n - 1] == '0')
    r.n--;
  memcpy(d, p, size_t(r.n));
  return r;
}

// v is finite and not negative.
Decimal shortest_digits(double v, char* d) {
  uint64_t bits;
  memcpy(&bits, &v, 8);
  uint64_t f = bits & ((1ull << 52) - 1);
  int e = int(bits >> 52), k;
  if (!bits)
    return d[0] = '0', Decimal{1, 0};
  uint64_t c = e ? f | 1ull << 52 : f;
  int q = (e ? e : 1) - 1075;
  if (q <= 0 && q > -53 && !(c & ((1ull << -q) - 1)))
    return from_integer(d, c >> -q, 0);
  uint64_t s = schubfach<uint64_t>(c, q, !f && e > 1, k);
  return from_integer(d, s, k);
}
Decimal shortest_digits(float v, char* d) {
  uint32_t bits;
  memcpy(&bits, &v, 4);
  uint32_t f = bits & ((1u << 23) - 1);
  int e = int(bits >> 23), k;
  if (!bits)
    return d[0] = '0', Decimal{1, 0};
  uint32_t c = e ? f | 1u << 23 : f;
  int q = (e ? e : 1) - 150;
  if (q <= 0 && q > -24 && !(c & ((1u << -q) - 1)))
    return from_integer(d, c >> -q, 0);
  uint64_t s = schubfach<uint32_t>(c, q, !f && e > 1, k);
  return from_integer(d, s, k);
}

// How much room exact_digits needs: every digit of the type's numbers.
template<class T>
constexpr int exact_room = numeric_limits<T>::max_exponent10 + numeric_limits<T>::digits - numeric_limits<T>::min_exponent + 32;

// The digits of v (finite, not negative), rounded to `digits` significant ones
// or, if `fixed`, to `digits` after the point. Those after the last that is not
// zero may be missing. No digits are left if v rounds to zero.
template<class T> Decimal exact_digits(T v, bool fixed, int digits, char* d) {
  if (v == 0)
    return d[0] = '0', Decimal{1, 0};
  constexpr int bits = numeric_limits<T>::digits;
  int e;
  Wide c;                              // v == c * 2^e
  if constexpr (bits <= 53) {
    double wide = v;
    uint64_t b;
    memcpy(&b, &wide, 8);
    e = int(b >> 52);
    b &= (1ull << 52) - 1;
    if (e)
      b |= 1ull << 52;
    else
      e = 1;
    e -= 1075;
    int zeros = __builtin_ctzll(b);
    c = b >> zeros;
    e += zeros;
  } else {
    T m = __builtin_ldexpl(__builtin_frexpl(v, &e), 57);
    uint64_t high = uint64_t(m);       // in two parts: 113 bits for some
    c = Wide(high) << (bits - 57) | uint64_t(__builtin_ldexpl(m - T(high), bits - 57));
    e -= bits;
    while (!(c & 1)) {
      c >>= 1;
      e++;
    }
  }
  constexpr int words = (numeric_limits<T>::max_exponent - numeric_limits<T>::min_exponent + bits) / 32 + 8;
  constexpr uint32_t chunk = 1000000000;
  int n = 0, exp = -1;                 // of d[0], if the number has an integer part
  Wide whole = e < 0 ? e > -128 ? c >> -e : 0 : c;
  if (e > 0 && e + bits > 127) {
    uint32_t w[words];                 // the lowest word first
    int len = e / 32;
    memset(w, 0, size_t(len) * 4);
    Wide low = c << (e % 32);
    uint32_t top = e % 32 ? uint32_t(c >> (128 - e % 32)) : 0;
    for (int i = 0; i < 4; i++, low >>= 32)
      w[len++] = uint32_t(low);
    w[len++] = top;
    char text[numeric_limits<T>::max_exponent10 + 20];
    char* end = text + sizeof text;
    char* p = end;
    while (len && !w[len - 1])
      len--;
    while (len) {
      uint64_t r = 0;
      for (int i = len; i--;) {
        r = r << 32 | w[i];
        w[i] = uint32_t(r / chunk);
        r %= chunk;
      }
      while (len && !w[len - 1])
        len--;
      char* q = put_uint(p, r);
      if (len)
        while (q > p - 9)
          *--q = '0';
      p = q;
    }
    n = int(end - p);
    memcpy(d, p, size_t(n));
    exp = n - 1;
  } else if (whole || e >= 0) {
    if (e > 0)
      whole <<= e;
    char text[40];
    char* end = text + sizeof text;
    char* p = end;
    while (whole >> 64) {
      char* q = put_uint(p, uint64_t(whole % 1000000000000000000u));
      whole /= 1000000000000000000u;
      while (q > p - 18)
        *--q = '0';
      p = q;
    }
    p = put_uint(p, uint64_t(whole));
    n = int(end - p);
    memcpy(d, p, size_t(n));
    exp = n - 1;
  }

  int keep = fixed ? exp + 1 + digits : digits;      // not known yet if there are no digits
  bool rest = false;
  if (e < 0) {
    // Each product of the fraction with 10^9 gives nine digits. The fraction is
    // `part` / 2^-e, or a binary number of len words if that is too long.
    bool is_short = e >= -98;
    uint32_t w[words];
    int len = (-e + 31) / 32, first = 0, last = len;
    Wide part = e > -128 ? c & ((Wide(1) << -e) - 1) : c;
    if (!is_short) {
      int shift = len * 32 + e;
      memset(w, 0, size_t(len) * 4);
      uint32_t top = shift ? uint32_t(part >> (128 - shift)) : 0;
      part <<= shift;
      for (int i = 0; i < 4 && i < len; i++, part >>= 32)
        w[i] = uint32_t(part);
      if (len > 4)
        w[4] = top;
      while (last > first && !w[last - 1])           // zero at the point's side
        last--;
      while (first < last && !w[first])
        first++;
    }
    while ((is_short ? part != 0 : first < last) && (!n || n <= keep)) {
      uint64_t carry = 0;
      if (is_short) {
        part *= chunk;
        carry = uint64_t(part >> -e);
        part &= (Wide(1) << -e) - 1;
      } else {
        for (int i = first; i < last; i++) {
          carry += uint64_t(w[i]) * chunk;
          w[i] = uint32_t(carry);
          carry >>= 32;
        }
        if (last < len) {
          if (carry)
            w[last++] = uint32_t(carry);
          carry = 0;
        }
        while (first < last && !w[first])
          first++;
      }
      if (!n && !carry) {
        exp -= 9;
        if (fixed && -exp - 1 > digits)
          return {0, 0};
        continue;
      }
      char buf[9];
      for (int i = 9; i--; carry /= 10)
        buf[i] = char('0' + carry % 10);
      int skip = 0;
      if (!n) {
        while (buf[skip] == '0')
          skip++;
        exp -= skip;
        keep = fixed ? exp + 1 + digits : digits;
        if (keep < 0)
          return {0, 0};
      }
      memcpy(d + n, buf + skip, size_t(9 - skip));
      n += 9 - skip;
    }
    rest = is_short ? part != 0 : first < last;
  }
  if (n <= keep)
    return {n, exp};
  for (int i = keep + 1; i < n && !rest; i++)
    rest = d[i] != '0';
  bool up = d[keep] > '5' || (d[keep] == '5' && (rest || (keep && (d[keep - 1] - '0') % 2)));
  n = keep;
  if (up) {
    while (n && d[n - 1] == '9')
      n--;
    if (!n) {
      d[0] = '1';
      return {1, exp + 1};
    }
    d[n - 1]++;
  }
  return {n, exp};
}

}

#endif
