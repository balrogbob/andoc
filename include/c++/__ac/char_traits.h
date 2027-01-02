// char_traits, and the stream position types its members name.
#ifndef _AC_CHAR_TRAITS_H
#define _AC_CHAR_TRAITS_H

#include <__ac/string_fwd.h>
#include <type_traits>
#ifdef __GLIBC__
#include <bits/types/mbstate_t.h>
#else
#include <wchar.h>
#endif

__AC_BEGIN

using streamoff = long long;
using streamsize = ptrdiff_t;

template<class State>
class fpos {
  streamoff __off;
  State __st;

public:
  fpos(streamoff off = 0) : __off(off), __st() {}
  operator streamoff() const { return __off; }
  State state() const { return __st; }
  void state(State s) { __st = s; }
  fpos& operator+=(streamoff n) {
    __off += n;
    return *this;
  }
  fpos& operator-=(streamoff n) {
    __off -= n;
    return *this;
  }
  fpos operator+(streamoff n) const {
    fpos p = *this;
    return p += n;
  }
  fpos operator-(streamoff n) const {
    fpos p = *this;
    return p -= n;
  }
  streamoff operator-(const fpos& o) const { return __off - o.__off; }
  friend bool operator==(const fpos& a, const fpos& b) { return a.__off == b.__off; }
  friend bool operator!=(const fpos& a, const fpos& b) { return a.__off != b.__off; }
};
using streampos = fpos<mbstate_t>;
using wstreampos = streampos;
using u16streampos = streampos;
using u32streampos = streampos;

namespace __detail {
// The members common to all character types; Int holds EOF besides them.
template<class C, class Int, Int Eof>
struct __traits_base {
  using char_type = C;
  using int_type = Int;
  using off_type = streamoff;
  using pos_type = streampos;
  using state_type = mbstate_t;

  static constexpr void assign(C& a, const C& b) noexcept { a = b; }
  static constexpr bool eq(C a, C b) noexcept { return a == b; }
  static constexpr bool lt(C a, C b) noexcept { return a < b; }
  static constexpr int compare(const C* a, const C* b, size_t n) {
    for (size_t i = 0; i < n; i++)
      if (a[i] != b[i])
        return a[i] < b[i] ? -1 : 1;
    return 0;
  }
  static constexpr size_t length(const C* s) {
    size_t n = 0;
    while (s[n] != C())
      n++;
    return n;
  }
  static constexpr const C* find(const C* s, size_t n, const C& c) {
    for (size_t i = 0; i < n; i++)
      if (s[i] == c)
        return s + i;
    return nullptr;
  }
  static __AC_CONSTEXPR20 C* move(C* d, const C* s, size_t n) {
#if __AC_CXX20
    if (__builtin_is_constant_evaluated()) {
      bool up = true;  // in this order, unless the target starts in the source
      for (size_t i = 0; up && i < n; i++)
        up = s + i != d;
      for (size_t i = 0; i < n; i++)
        d[up ? i : n - 1 - i] = s[up ? i : n - 1 - i];
      return d;
    }
#endif
    if (n)
      __builtin_memmove(d, s, n * sizeof(C));
    return d;
  }
  static __AC_CONSTEXPR20 C* copy(C* d, const C* s, size_t n) {
#if __AC_CXX20
    if (__builtin_is_constant_evaluated()) {
      for (size_t i = 0; i < n; i++)
        d[i] = s[i];
      return d;
    }
#endif
    if (n)
      __builtin_memcpy(d, s, n * sizeof(C));
    return d;
  }
  static __AC_CONSTEXPR20 C* assign(C* d, size_t n, C c) {
    for (size_t i = 0; i < n; i++)
      d[i] = c;
    return d;
  }
  static constexpr C to_char_type(Int c) noexcept { return static_cast<C>(c); }
  static constexpr Int to_int_type(C c) noexcept { return static_cast<Int>(c); }
  static constexpr bool eq_int_type(Int a, Int b) noexcept { return a == b; }
  static constexpr Int eof() noexcept { return Eof; }
  static constexpr Int not_eof(Int c) noexcept { return c != Eof ? c : Int(0); }
};
}

template<class C> struct char_traits;

// char compares and converts as unsigned, and uses the C library.
template<>
struct char_traits<char> : __detail::__traits_base<char, int, -1> {
  static constexpr bool lt(char a, char b) noexcept {
    return static_cast<unsigned char>(a) < static_cast<unsigned char>(b);
  }
  static constexpr int to_int_type(char c) noexcept { return static_cast<unsigned char>(c); }
  static constexpr int compare(const char* a, const char* b, size_t n) {
    return n ? __builtin_memcmp(a, b, n) : 0;
  }
  static constexpr size_t length(const char* s) { return __builtin_strlen(s); }
  static constexpr const char* find(const char* s, size_t n, const char& c) {
    if (__builtin_is_constant_evaluated())
      return __traits_base::find(s, n, c);
    return n ? static_cast<const char*>(__builtin_memchr(s, c, n)) : nullptr;
  }
  static __AC_CONSTEXPR20 char* assign(char* d, size_t n, char c) {
#if __AC_CXX20
    if (__builtin_is_constant_evaluated())
      return __traits_base::assign(d, n, c);
#endif
    if (n)
      __builtin_memset(d, static_cast<unsigned char>(c), n);
    return d;
  }
  using __traits_base::assign;
};

template<> struct char_traits<wchar_t>
    : __detail::__traits_base<wchar_t, __WINT_TYPE__, static_cast<__WINT_TYPE__>(-1)> {};
#ifdef __cpp_char8_t
template<> struct char_traits<char8_t>
    : __detail::__traits_base<char8_t, unsigned, unsigned(-1)> {};
#endif
template<> struct char_traits<char16_t>
    : __detail::__traits_base<char16_t, __UINT_LEAST16_TYPE__,
                              static_cast<__UINT_LEAST16_TYPE__>(-1)> {};
template<> struct char_traits<char32_t>
    : __detail::__traits_base<char32_t, __UINT_LEAST32_TYPE__,
                              static_cast<__UINT_LEAST32_TYPE__>(-1)> {};

__AC_END

#endif
