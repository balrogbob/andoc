// The heap algorithms.
#ifndef _AC_HEAP_H
#define _AC_HEAP_H

#include <__ac/algo_base.h>

__AC_BEGIN

namespace __detail {
// Fills the hole at i of the heap [first, first + n) with v, moving it down.
template<class I, class D, class T, class C>
[[gnu::noinline]] constexpr void __sift_down(I first, D i, D n, T v, C& comp) {
  for (D child; (child = 2 * i + 1) < n; i = child) {
    if (child + 1 < n && comp(first[child], first[child + 1]))
      ++child;
    if (!comp(v, first[child]))
      break;
    first[i] = __ac::move(first[child]);
  }
  first[i] = __ac::move(v);
}
// The same for a hole that moves up.
template<class I, class D, class T, class C>
constexpr void __sift_up(I first, D i, D top, T v, C& comp) {
  while (i > top) {
    D parent = (i - 1) / 2;
    if (!comp(first[parent], v))
      break;
    first[i] = __ac::move(first[parent]);
    i = parent;
  }
  first[i] = __ac::move(v);
}
}

template<class I, class C>
constexpr void push_heap(I first, I last, C comp) {
  auto n = last - first;
  if (n > 1)
    __detail::__sift_up(first, n - 1, decltype(n)(0), __detail::__iter_value<I>(__ac::move(last[-1])),
                        comp);
}
template<class I, class C>
constexpr void pop_heap(I first, I last, C comp) {
  auto n = last - first;
  if (n > 1) {
    __detail::__iter_value<I> v = __ac::move(last[-1]);
    last[-1] = __ac::move(*first);
    __detail::__sift_down(first, decltype(n)(0), n - 1, __ac::move(v), comp);
  }
}
template<class I, class C>
constexpr void make_heap(I first, I last, C comp) {
  auto n = last - first;
  for (auto i = n / 2; i-- > 0;)
    __detail::__sift_down(first, i, n, __detail::__iter_value<I>(__ac::move(first[i])), comp);
}
template<class I, class C>
constexpr void sort_heap(I first, I last, C comp) {
  for (; last - first > 1; --last)
    __ac::pop_heap(first, last, comp);
}
template<class I, class C>
constexpr I is_heap_until(I first, I last, C comp) {
  auto n = last - first;
  for (decltype(n) i = 1; i < n; i++)
    if (comp(first[(i - 1) / 2], first[i]))
      return first + i;
  return last;
}
template<class I, class C>
constexpr bool is_heap(I first, I last, C comp) {
  return __ac::is_heap_until(first, last, comp) == last;
}
template<class I> constexpr void push_heap(I first, I last) {
  __ac::push_heap(first, last, less<>());
}
template<class I> constexpr void pop_heap(I first, I last) {
  __ac::pop_heap(first, last, less<>());
}
template<class I> constexpr void make_heap(I first, I last) {
  __ac::make_heap(first, last, less<>());
}
template<class I> constexpr void sort_heap(I first, I last) {
  __ac::sort_heap(first, last, less<>());
}
template<class I> constexpr I is_heap_until(I first, I last) {
  return __ac::is_heap_until(first, last, less<>());
}
template<class I> constexpr bool is_heap(I first, I last) {
  return __ac::is_heap(first, last, less<>());
}

__AC_END

#endif
