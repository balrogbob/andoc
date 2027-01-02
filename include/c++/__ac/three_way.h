// What the <=> of the library's types is made of.
#ifndef _AC_THREE_WAY_H
#define _AC_THREE_WAY_H

#include <compare>

#if __AC_CXX20
__AC_BEGIN

namespace __detail {
struct __synth_three_way {
  template<class T, class U>
  constexpr auto operator()(const T& a, const U& b) const
    requires requires { { a < b } -> __cmp::to_bool; { b < a } -> __cmp::to_bool; }
  {
    if constexpr (three_way_comparable_with<T, U>)
      return a <=> b;
    else
      return a < b ? weak_ordering::less : b < a ? weak_ordering::greater : weak_ordering::equivalent;
  }
};
template<class T, class U = T>
using __synth_result = decltype(__synth_three_way()(declval<const T&>(), declval<const U&>()));
template<class Tr, class = void> struct __traits_order { using type = weak_ordering; };
template<class Tr> struct __traits_order<Tr, void_t<typename Tr::comparison_category>> {
  using type = typename Tr::comparison_category;
};
}

template<class I, class J, class C>
constexpr auto lexicographical_compare_three_way(I a, I a_end, J b, J b_end, C comp) -> decltype(comp(*a, *b)) {
  for (; a != a_end && b != b_end; ++a, (void)++b)
    if (auto c = comp(*a, *b); c != 0)
      return c;
  return a != a_end ? strong_ordering::greater : b != b_end ? strong_ordering::less : strong_ordering::equal;
}
template<class I, class J>
constexpr auto lexicographical_compare_three_way(I a, I a_end, J b, J b_end) {
  return __ac::lexicographical_compare_three_way(a, a_end, b, b_end, compare_three_way());
}

__AC_END
#endif

#endif
