// The binary searches over sorted ranges.
#ifndef _AC_BINARY_SEARCH_H
#define _AC_BINARY_SEARCH_H

#include <__ac/algo_base.h>

__AC_BEGIN

template<class I, class P>
constexpr I partition_point(I first, I last, P pred) {
  auto n = __ac::distance(first, last);
  while (n > 0) {
    auto half = n / 2;
    I mid = first;
    __ac::advance(mid, half);
    if (pred(*mid)) {
      first = ++mid;
      n -= half + 1;
    } else {
      n = half;
    }
  }
  return first;
}
template<class I, class T, class C>
constexpr I lower_bound(I first, I last, const T& v, C comp) {
  return __ac::partition_point(first, last,
                               [&](auto&& x) { return static_cast<bool>(comp(x, v)); });
}
template<class I, class T>
constexpr I lower_bound(I first, I last, const T& v) {
  return __ac::lower_bound(first, last, v, less<>());
}
template<class I, class T, class C>
constexpr I upper_bound(I first, I last, const T& v, C comp) {
  return __ac::partition_point(first, last, [&](auto&& x) { return !comp(v, x); });
}
template<class I, class T>
constexpr I upper_bound(I first, I last, const T& v) {
  return __ac::upper_bound(first, last, v, less<>());
}
template<class I, class T, class C>
constexpr pair<I, I> equal_range(I first, I last, const T& v, C comp) {
  I lo = __ac::lower_bound(first, last, v, comp);
  return pair<I, I>(lo, __ac::upper_bound(lo, last, v, comp));
}
template<class I, class T>
constexpr pair<I, I> equal_range(I first, I last, const T& v) {
  return __ac::equal_range(first, last, v, less<>());
}
template<class I, class T, class C>
constexpr bool binary_search(I first, I last, const T& v, C comp) {
  I i = __ac::lower_bound(first, last, v, comp);
  return i != last && !comp(v, *i);
}
template<class I, class T>
constexpr bool binary_search(I first, I last, const T& v) {
  return __ac::binary_search(first, last, v, less<>());
}

__AC_END

#endif
