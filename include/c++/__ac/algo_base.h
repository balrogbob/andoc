// The algorithms the containers use: min, max, copy, move, fill, equal,
// lexicographical_compare, find, swap_ranges.
#ifndef _AC_ALGO_BASE_H
#define _AC_ALGO_BASE_H

#include <__ac/iterator_base.h>
#include <__ac/operators.h>
#include <__ac/pair.h>

__AC_BEGIN

template<class T> constexpr const T& min(const T& a, const T& b) { return b < a ? b : a; }
template<class T> constexpr const T& max(const T& a, const T& b) { return a < b ? b : a; }
template<class T, class C>
constexpr const T& min(const T& a, const T& b, C c) { return c(b, a) ? b : a; }
template<class T, class C>
constexpr const T& max(const T& a, const T& b, C c) { return c(a, b) ? b : a; }

namespace __detail {
// Copying with memmove is possible: both are pointers to the same trivially
// copyable type.
template<class I, class O> inline constexpr bool __memmovable_raw = false;
template<class T, class U>
inline constexpr bool __memmovable_raw<T*, U*> =
    is_same_v<remove_const_t<T>, U> && is_trivially_copyable_v<U> &&
    is_trivially_copy_assignable_v<U>;
template<class I, class O> inline constexpr bool __memmovable =
    __memmovable_raw<__raw_t<I>, __raw_t<O>>;

template<class T, class U>
constexpr U* __memmove_n(T* first, size_t n, U* d) noexcept {
  if (__builtin_is_constant_evaluated()) {
    if (d <= first)
      for (size_t i = 0; i < n; i++)
        d[i] = first[i];
    else
      for (size_t i = n; i-- > 0;)
        d[i] = first[i];
  } else if (n) {
    __builtin_memmove(d, first, n * sizeof(U));
  }
  return d + n;
}
}

template<class I, class O>
constexpr O copy(I first, I last, O d) {
  if constexpr (__detail::__memmovable<I, O>) {
    auto n = last - first;
    __detail::__memmove_n(__detail::__to_raw(first), static_cast<size_t>(n),
                          __detail::__to_raw(d));
    return d + n;
  } else {
    for (; first != last; ++first, (void)++d)
      *d = *first;
    return d;
  }
}
template<class I, class N, class O>
constexpr O copy_n(I first, N n, O d) {
  if constexpr (__detail::__memmovable<I, O>) {
    ptrdiff_t k = n > 0 ? static_cast<ptrdiff_t>(n) : 0;
    __detail::__memmove_n(__detail::__to_raw(first), static_cast<size_t>(k),
                          __detail::__to_raw(d));
    return d + k;
  } else {
    if (n > 0) {
      *d = *first;
      ++d;
      for (--n; n > 0; --n, (void)++d)
        *d = *++first;
    }
    return d;
  }
}
template<class I, class O>
constexpr O copy_backward(I first, I last, O d) {
  if constexpr (__detail::__memmovable<I, O>) {
    auto n = last - first;
    __detail::__memmove_n(__detail::__to_raw(first), static_cast<size_t>(n),
                          __detail::__to_raw(d) - n);
    return d - n;
  } else {
    while (first != last)
      *--d = *--last;
    return d;
  }
}
template<class I, class O>
constexpr O move(I first, I last, O d) {
  if constexpr (__detail::__memmovable<I, O>) {
    auto n = last - first;
    __detail::__memmove_n(__detail::__to_raw(first), static_cast<size_t>(n),
                          __detail::__to_raw(d));
    return d + n;
  } else {
    for (; first != last; ++first, (void)++d)
      *d = __ac::move(*first);
    return d;
  }
}
template<class I, class O>
constexpr O move_backward(I first, I last, O d) {
  if constexpr (__detail::__memmovable<I, O>) {
    auto n = last - first;
    __detail::__memmove_n(__detail::__to_raw(first), static_cast<size_t>(n),
                          __detail::__to_raw(d) - n);
    return d - n;
  } else {
    while (first != last)
      *--d = __ac::move(*--last);
    return d;
  }
}

namespace __detail {
template<class T> inline constexpr bool __is_byte =
    sizeof(T) == 1 && is_integral_v<T> && !is_same_v<remove_cv_t<T>, bool>;
}

template<class O, class N, class T>
constexpr O fill_n(O first, N n, const T& v) {
  using P = __detail::__raw_t<O>;
  if constexpr (is_pointer_v<P>) {
    if constexpr (__detail::__is_byte<remove_pointer_t<P>> && __detail::__is_byte<T>) {
      if (!__builtin_is_constant_evaluated()) {
        if (n <= 0)
          return first;
        __builtin_memset(__detail::__to_raw(first), static_cast<unsigned char>(v),
                         static_cast<size_t>(n));
        return first + n;
      }
    }
  }
  for (; n > 0; --n, (void)++first)
    *first = v;
  return first;
}
template<class I, class T>
constexpr void fill(I first, I last, const T& v) {
  if constexpr (__detail::__is_random<I>) {
    __ac::fill_n(first, last - first, v);
  } else {
    for (; first != last; ++first)
      *first = v;
  }
}

template<class A, class B, class P>
constexpr bool equal(A first, A last, B other, P pred) {
  for (; first != last; ++first, (void)++other)
    if (!pred(*first, *other))
      return false;
  return true;
}
template<class A, class B>
constexpr bool equal(A first, A last, B other) {
  return __ac::equal(first, last, other, equal_to<>());
}
template<class A, class B, class P>
constexpr bool equal(A first, A last, B first2, B last2, P pred) {
  if constexpr (__detail::__is_random<A> && __detail::__is_random<B>) {
    if (last - first != last2 - first2)
      return false;
    return __ac::equal(first, last, first2, pred);
  } else {
    for (; first != last && first2 != last2; ++first, (void)++first2)
      if (!pred(*first, *first2))
        return false;
    return first == last && first2 == last2;
  }
}
template<class A, class B>
constexpr bool equal(A first, A last, B first2, B last2) {
  return __ac::equal(first, last, first2, last2, equal_to<>());
}

template<class A, class B, class C>
constexpr bool lexicographical_compare(A first, A last, B first2, B last2, C comp) {
  for (; first != last && first2 != last2; ++first, (void)++first2) {
    if (comp(*first, *first2))
      return true;
    if (comp(*first2, *first))
      return false;
  }
  return first == last && first2 != last2;
}
template<class A, class B>
constexpr bool lexicographical_compare(A first, A last, B first2, B last2) {
  return __ac::lexicographical_compare(first, last, first2, last2, less<>());
}

template<class I, class T>
constexpr I find(I first, I last, const T& v) {
  for (; first != last; ++first)
    if (*first == v)
      return first;
  return first;
}
template<class I, class P>
constexpr I find_if(I first, I last, P pred) {
  for (; first != last; ++first)
    if (pred(*first))
      return first;
  return first;
}

template<class A, class B>
constexpr void iter_swap(A a, B b) {
  using __ac::swap;
  swap(*a, *b);
}
template<class A, class B>
constexpr B swap_ranges(A first, A last, B other) {
  for (; first != last; ++first, (void)++other)
    __ac::iter_swap(first, other);
  return other;
}

__AC_END

#endif
