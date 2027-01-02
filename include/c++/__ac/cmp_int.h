// cmp_equal and its like: integers compared by their values.
#ifndef _AC_CMP_INT_H
#define _AC_CMP_INT_H

#include <__ac/config.h>
#include <limits>
#include <type_traits>

#if __AC_CXX20
__AC_BEGIN

namespace __detail {
template<class T> inline constexpr bool __is_character =
    is_same_v<T, bool> || is_same_v<T, char> || is_same_v<T, wchar_t> || is_same_v<T, char16_t> || is_same_v<T, char32_t>
#ifdef __cpp_char8_t
    || is_same_v<T, char8_t>
#endif
    ;
template<class... T> concept __integers = ((is_integral_v<T> && !is_const_v<T> && !is_volatile_v<T> && !__is_character<T>) && ...);
}

template<class T, class U> requires __detail::__integers<T, U>
constexpr bool cmp_equal(T a, U b) noexcept {
  if constexpr (is_signed_v<T> == is_signed_v<U>)
    return a == b;
  else if constexpr (is_signed_v<T>)
    return a >= 0 && make_unsigned_t<T>(a) == b;
  else
    return b >= 0 && a == make_unsigned_t<U>(b);
}
template<class T, class U> requires __detail::__integers<T, U>
constexpr bool cmp_not_equal(T a, U b) noexcept { return !__ac::cmp_equal(a, b); }
template<class T, class U> requires __detail::__integers<T, U>
constexpr bool cmp_less(T a, U b) noexcept {
  if constexpr (is_signed_v<T> == is_signed_v<U>)
    return a < b;
  else if constexpr (is_signed_v<T>)
    return a < 0 || make_unsigned_t<T>(a) < b;
  else
    return b >= 0 && a < make_unsigned_t<U>(b);
}
template<class T, class U> requires __detail::__integers<T, U>
constexpr bool cmp_greater(T a, U b) noexcept { return __ac::cmp_less(b, a); }
template<class T, class U> requires __detail::__integers<T, U>
constexpr bool cmp_less_equal(T a, U b) noexcept { return !__ac::cmp_less(b, a); }
template<class T, class U> requires __detail::__integers<T, U>
constexpr bool cmp_greater_equal(T a, U b) noexcept { return !__ac::cmp_less(a, b); }
template<class R, class T> requires __detail::__integers<R, T>
constexpr bool in_range(T v) noexcept {
  return __ac::cmp_greater_equal(v, numeric_limits<R>::min()) && __ac::cmp_less_equal(v, numeric_limits<R>::max());
}

__AC_END

#define __cpp_lib_integer_comparison_functions 202002L
#endif

#endif
