// The iterator of vector and string: a pointer in a class of its own, so that
// calls find the algorithms of std by it and it is distinct from T* in
// overloads. Algorithms take the pointer out again with __to_raw.
#ifndef _AC_WRAP_ITER_H
#define _AC_WRAP_ITER_H

#include <__ac/config.h>
#include <__ac/three_way.h>
#include <type_traits>

__AC_BEGIN

struct random_access_iterator_tag;
struct contiguous_iterator_tag;

template<class T>
class __wrap_iter {
  T* __p = nullptr;

public:
  using iterator_category = random_access_iterator_tag;
#if __AC_CXX20
  using iterator_concept = contiguous_iterator_tag;
#endif
  using value_type = remove_cv_t<T>;
  using difference_type = ptrdiff_t;
  using pointer = T*;
  using reference = T&;

  constexpr __wrap_iter() noexcept = default;
  constexpr explicit __wrap_iter(T* p) noexcept : __p(p) {}
  // From iterator to const_iterator.
  template<class U, enable_if_t<is_same_v<const U, T>, int> = 0>
  constexpr __wrap_iter(const __wrap_iter<U>& o) noexcept : __p(o.base()) {}

  constexpr T* base() const noexcept { return __p; }
  constexpr T& operator*() const noexcept { return *__p; }
  constexpr T* operator->() const noexcept { return __p; }
  constexpr T& operator[](ptrdiff_t n) const noexcept { return __p[n]; }
  constexpr __wrap_iter& operator++() noexcept {
    ++__p;
    return *this;
  }
  constexpr __wrap_iter operator++(int) noexcept { return __wrap_iter(__p++); }
  constexpr __wrap_iter& operator--() noexcept {
    --__p;
    return *this;
  }
  constexpr __wrap_iter operator--(int) noexcept { return __wrap_iter(__p--); }
  constexpr __wrap_iter& operator+=(ptrdiff_t n) noexcept {
    __p += n;
    return *this;
  }
  constexpr __wrap_iter& operator-=(ptrdiff_t n) noexcept {
    __p -= n;
    return *this;
  }
  constexpr __wrap_iter operator+(ptrdiff_t n) const noexcept { return __wrap_iter(__p + n); }
  constexpr __wrap_iter operator-(ptrdiff_t n) const noexcept { return __wrap_iter(__p - n); }
  friend constexpr __wrap_iter operator+(ptrdiff_t n, const __wrap_iter& i) noexcept {
    return __wrap_iter(i.__p + n);
  }
};

#define __AC_COMPARE(op)                                                        \
  template<class A, class B>                                                    \
  constexpr bool operator op(const __wrap_iter<A>& a, const __wrap_iter<B>& b) noexcept { \
    return a.base() op b.base();                                                \
  }
__AC_COMPARE(==) __AC_COMPARE(!=) __AC_COMPARE(<) __AC_COMPARE(>) __AC_COMPARE(<=)
__AC_COMPARE(>=)
#undef __AC_COMPARE
#if __AC_CXX20
template<class A, class B>
constexpr strong_ordering operator<=>(const __wrap_iter<A>& a, const __wrap_iter<B>& b) noexcept {
  return a.base() <=> b.base();
}
#endif
template<class A, class B>
constexpr ptrdiff_t operator-(const __wrap_iter<A>& a, const __wrap_iter<B>& b) noexcept {
  return a.base() - b.base();
}

namespace __detail {
template<class I> struct __raw_type { using type = I; };
template<class T> struct __raw_type<__wrap_iter<T>> { using type = T*; };
template<class I> using __raw_t = typename __raw_type<I>::type;
template<class I> constexpr I __to_raw(I i) { return i; }
template<class T> constexpr T* __to_raw(__wrap_iter<T> i) noexcept { return i.base(); }
}

__AC_END

#endif
