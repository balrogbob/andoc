// pair and the parts of the tuple protocol it needs.
#ifndef _AC_PAIR_H
#define _AC_PAIR_H

#include <__ac/move.h>
#include <__ac/intseq.h>
#include <__ac/three_way.h>

__AC_BEGIN

template<class... T> class tuple;
template<class T, size_t N> struct array;

struct piecewise_construct_t { explicit piecewise_construct_t() = default; };
inline constexpr piecewise_construct_t piecewise_construct{};

// Defined only for tuple-like types, so that structured bindings work.
template<class T> struct tuple_size;
template<size_t I, class T> struct tuple_element;

namespace __detail {
template<class T, class = void> struct __cv_tuple_size {};
template<class T> struct __cv_tuple_size<T, void_t<decltype(tuple_size<T>::value)>>
    : integral_constant<size_t, tuple_size<T>::value> {};
struct __nonesuch {
  __nonesuch() = delete;
  __nonesuch(const __nonesuch&) = delete;
};
template<class T>
constexpr T&& __unref_get(T&& t) noexcept { return static_cast<T&&>(t); }
}
template<class T> struct tuple_size<const T> : __detail::__cv_tuple_size<T> {};
template<class T> struct tuple_size<volatile T> : __detail::__cv_tuple_size<T> {};
template<class T> struct tuple_size<const volatile T> : __detail::__cv_tuple_size<T> {};
template<class T> inline constexpr size_t tuple_size_v = tuple_size<T>::value;
template<size_t I, class T> struct tuple_element<I, const T> {
  using type = const typename tuple_element<I, T>::type;
};
template<size_t I, class T> struct tuple_element<I, volatile T> {
  using type = volatile typename tuple_element<I, T>::type;
};
template<size_t I, class T> struct tuple_element<I, const volatile T> {
  using type = const volatile typename tuple_element<I, T>::type;
};
template<size_t I, class T> using tuple_element_t = typename tuple_element<I, T>::type;

#define __AC_COMMA ,

template<class T1, class T2>
struct pair {
  using first_type = T1;
  using second_type = T2;

  T1 first;
  T2 second;

  // Value initialization; a template so that it exists only when both can be.
  template<class U1 = T1, class U2 = T2,
           enable_if_t<is_default_constructible_v<U1> && is_default_constructible_v<U2>, int> = 0>
  constexpr pair() : first(), second() {}

  // Implicit when both conversions are, explicit otherwise.
  template<class U1 = T1, class U2 = T2,
           enable_if_t<is_copy_constructible_v<U1> && is_copy_constructible_v<U2> &&
                       is_convertible_v<const U1&, U1> && is_convertible_v<const U2&, U2>, int> = 0>
  constexpr pair(const T1& a, const T2& b) : first(a), second(b) {}
  template<class U1 = T1, class U2 = T2,
           enable_if_t<is_copy_constructible_v<U1> && is_copy_constructible_v<U2> &&
                       !(is_convertible_v<const U1&, U1> && is_convertible_v<const U2&, U2>),
                       int> = 0>
  explicit constexpr pair(const T1& a, const T2& b) : first(a), second(b) {}

  template<class U1 = T1, class U2 = T2,
           enable_if_t<is_constructible_v<T1, U1&&> && is_constructible_v<T2, U2&&> &&
                       is_convertible_v<U1&&, T1> && is_convertible_v<U2&&, T2>, int> = 0>
  constexpr pair(U1&& a, U2&& b) : first(__ac::forward<U1>(a)), second(__ac::forward<U2>(b)) {}
  template<class U1 = T1, class U2 = T2,
           enable_if_t<is_constructible_v<T1, U1&&> && is_constructible_v<T2, U2&&> &&
                       !(is_convertible_v<U1&&, T1> && is_convertible_v<U2&&, T2>), int> = 0>
  explicit constexpr pair(U1&& a, U2&& b) : first(__ac::forward<U1>(a)), second(__ac::forward<U2>(b)) {}

  // From another pair; again implicit only when both conversions are.
#define __AC_FROM_PAIR(EXPLICIT, NOT, SRC, A1, A2, INIT1, INIT2)                          \
  template<class U1, class U2,                                                            \
           enable_if_t<(!is_same_v<U1, T1> || !is_same_v<U2, T2>) &&                      \
                       is_constructible_v<T1, A1> && is_constructible_v<T2, A2> &&        \
                       NOT(is_convertible_v<A1, T1> && is_convertible_v<A2, T2>), int> = 0> \
  EXPLICIT constexpr pair(SRC p) : first(INIT1), second(INIT2) {}
  __AC_FROM_PAIR(, , const pair<U1 __AC_COMMA U2>&, const U1&, const U2&, p.first, p.second)
  __AC_FROM_PAIR(explicit, !, const pair<U1 __AC_COMMA U2>&, const U1&, const U2&, p.first,
                 p.second)
  __AC_FROM_PAIR(, , pair<U1 __AC_COMMA U2>&&, U1&&, U2&&, __ac::forward<U1>(p.first),
                 __ac::forward<U2>(p.second))
  __AC_FROM_PAIR(explicit, !, pair<U1 __AC_COMMA U2>&&, U1&&, U2&&, __ac::forward<U1>(p.first),
                 __ac::forward<U2>(p.second))
#undef __AC_FROM_PAIR

  // Defined in <tuple>.
  template<class... A, class... B>
  __AC_CONSTEXPR20 pair(piecewise_construct_t, tuple<A...> a, tuple<B...> b);

  // Reference members need hand-written assignment; other pairs keep the
  // implicit, possibly trivial, one.
  static constexpr bool __refs = is_reference_v<T1> || is_reference_v<T2>;
  constexpr pair& operator=(conditional_t<__refs, const pair&, const __detail::__nonesuch&> p) {
    first = p.first;
    second = p.second;
    return *this;
  }
  template<class U1, class U2,
           enable_if_t<is_assignable_v<T1&, const U1&> && is_assignable_v<T2&, const U2&>,
                       int> = 0>
  constexpr pair& operator=(const pair<U1, U2>& p) {
    first = p.first;
    second = p.second;
    return *this;
  }
  template<class U1, class U2,
           enable_if_t<is_assignable_v<T1&, U1&&> && is_assignable_v<T2&, U2&&>, int> = 0>
  constexpr pair& operator=(pair<U1, U2>&& p) {
    first = __ac::forward<U1>(p.first);
    second = __ac::forward<U2>(p.second);
    return *this;
  }

  constexpr void swap(pair& p)
      noexcept(is_nothrow_swappable_v<T1> && is_nothrow_swappable_v<T2>) {
    using __ac::swap;
    swap(first, p.first);
    swap(second, p.second);
  }

private:
  template<class A, class B, size_t... I, size_t... J>
  __AC_CONSTEXPR20 pair(A& a, B& b, index_sequence<I...>, index_sequence<J...>);
};

#undef __AC_COMMA

template<class T1, class T2> pair(T1, T2) -> pair<T1, T2>;

template<class A, class B, class C, class D>
constexpr bool operator==(const pair<A, B>& x, const pair<C, D>& y) {
  return x.first == y.first && x.second == y.second;
}
template<class A, class B, class C, class D>
constexpr bool operator!=(const pair<A, B>& x, const pair<C, D>& y) { return !(x == y); }
#if __AC_CXX20
template<class A, class B, class C, class D>
constexpr common_comparison_category_t<__detail::__synth_result<A, C>, __detail::__synth_result<B, D>>
operator<=>(const pair<A, B>& x, const pair<C, D>& y) {
  if (auto c = __detail::__synth_three_way()(x.first, y.first); c != 0)
    return c;
  return __detail::__synth_three_way()(x.second, y.second);
}
#endif
template<class A, class B, class C, class D>
constexpr bool operator<(const pair<A, B>& x, const pair<C, D>& y) {
  return x.first < y.first || (!(y.first < x.first) && x.second < y.second);
}
template<class A, class B, class C, class D>
constexpr bool operator>(const pair<A, B>& x, const pair<C, D>& y) { return y < x; }
template<class A, class B, class C, class D>
constexpr bool operator<=(const pair<A, B>& x, const pair<C, D>& y) { return !(y < x); }
template<class A, class B, class C, class D>
constexpr bool operator>=(const pair<A, B>& x, const pair<C, D>& y) { return !(x < y); }

template<class T1, class T2>
constexpr enable_if_t<is_swappable_v<T1> && is_swappable_v<T2>>
swap(pair<T1, T2>& a, pair<T1, T2>& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

namespace __detail {
// make_pair and make_tuple decay their arguments and unwrap reference_wrapper.
template<class T> struct __unwrap { using type = T; };
template<class T> struct __unwrap<reference_wrapper<T>> { using type = T&; };
template<class T> using __unwrap_t = typename __unwrap<decay_t<T>>::type;
}

template<class T1, class T2>
constexpr pair<__detail::__unwrap_t<T1>, __detail::__unwrap_t<T2>> make_pair(T1&& a, T2&& b) {
  return pair<__detail::__unwrap_t<T1>, __detail::__unwrap_t<T2>>(__ac::forward<T1>(a), __ac::forward<T2>(b));
}

template<class T1, class T2>
struct tuple_size<pair<T1, T2>> : integral_constant<size_t, 2> {};
template<class T1, class T2> struct tuple_element<0, pair<T1, T2>> { using type = T1; };
template<class T1, class T2> struct tuple_element<1, pair<T1, T2>> { using type = T2; };

template<size_t I, class T1, class T2>
constexpr tuple_element_t<I, pair<T1, T2>>& get(pair<T1, T2>& p) noexcept {
  if constexpr (I == 0) return p.first;
  else return p.second;
}
template<size_t I, class T1, class T2>
constexpr const tuple_element_t<I, pair<T1, T2>>& get(const pair<T1, T2>& p) noexcept {
  if constexpr (I == 0) return p.first;
  else return p.second;
}
template<size_t I, class T1, class T2>
constexpr tuple_element_t<I, pair<T1, T2>>&& get(pair<T1, T2>&& p) noexcept {
  if constexpr (I == 0) return __ac::forward<T1>(p.first);
  else return __ac::forward<T2>(p.second);
}
template<size_t I, class T1, class T2>
constexpr const tuple_element_t<I, pair<T1, T2>>&& get(const pair<T1, T2>&& p) noexcept {
  if constexpr (I == 0) return __ac::forward<const T1>(p.first);
  else return __ac::forward<const T2>(p.second);
}
template<class T, class U> constexpr T& get(pair<T, U>& p) noexcept { return p.first; }
template<class T, class U> constexpr const T& get(const pair<T, U>& p) noexcept { return p.first; }
template<class T, class U> constexpr T&& get(pair<T, U>&& p) noexcept {
  return __ac::forward<T>(p.first);
}
template<class T, class U, enable_if_t<!is_same_v<T, U>, int> = 0>
constexpr T& get(pair<U, T>& p) noexcept { return p.second; }
template<class T, class U, enable_if_t<!is_same_v<T, U>, int> = 0>
constexpr const T& get(const pair<U, T>& p) noexcept { return p.second; }
template<class T, class U, enable_if_t<!is_same_v<T, U>, int> = 0>
constexpr T&& get(pair<U, T>&& p) noexcept { return __ac::forward<T>(p.second); }

struct in_place_t { explicit in_place_t() = default; };
inline constexpr in_place_t in_place{};
template<class T> struct in_place_type_t { explicit in_place_type_t() = default; };
template<class T> inline constexpr in_place_type_t<T> in_place_type{};
template<size_t I> struct in_place_index_t { explicit in_place_index_t() = default; };
template<size_t I> inline constexpr in_place_index_t<I> in_place_index{};

__AC_END

#endif
