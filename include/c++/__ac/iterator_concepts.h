// C++20's associated types and concepts of iterators.
#ifndef _AC_ITERATOR_CONCEPTS_H
#define _AC_ITERATOR_CONCEPTS_H

#include <__ac/alloc.h>
#include <__ac/iterator_base.h>
#include <compare>
#include <concepts>

__AC_BEGIN

// iter_difference_t, iter_value_t, iter_reference_t
template<class> struct incrementable_traits {};
template<class T> requires is_object_v<T>
struct incrementable_traits<T*> { using difference_type = ptrdiff_t; };
template<class T> struct incrementable_traits<const T> : incrementable_traits<T> {};
template<class T> requires requires { typename T::difference_type; }
struct incrementable_traits<T> { using difference_type = typename T::difference_type; };
template<class T> requires (!requires { typename T::difference_type; } &&
                            requires(const T& a, const T& b) { { a - b } -> integral; })
struct incrementable_traits<T> {
  using difference_type = make_signed_t<decltype(__ac::declval<T>() - __ac::declval<T>())>;
};

template<class> struct indirectly_readable_traits {};
template<class T> requires is_object_v<T>
struct indirectly_readable_traits<T*> { using value_type = remove_cv_t<T>; };
template<class T> requires is_array_v<T>
struct indirectly_readable_traits<T> { using value_type = remove_cv_t<remove_extent_t<T>>; };
template<class T> struct indirectly_readable_traits<const T> : indirectly_readable_traits<T> {};
namespace __detail {
template<class T> struct __object_value {};
template<class T> requires is_object_v<T>
struct __object_value<T> { using value_type = remove_cv_t<T>; };
template<class T> concept __has_value_type = requires { typename T::value_type; };
template<class T> concept __has_element_type = requires { typename T::element_type; };
}
template<__detail::__has_value_type T> requires (!__detail::__has_element_type<T>)
struct indirectly_readable_traits<T> : __detail::__object_value<typename T::value_type> {};
template<__detail::__has_element_type T> requires (!__detail::__has_value_type<T>)
struct indirectly_readable_traits<T> : __detail::__object_value<typename T::element_type> {};
template<__detail::__has_element_type T> requires __detail::__has_value_type<T> &&
  same_as<remove_cv_t<typename T::element_type>, remove_cv_t<typename T::value_type>>
struct indirectly_readable_traits<T> : __detail::__object_value<typename T::value_type> {};

namespace __detail {
template<class T> concept __referenceable = requires(T& t) { t; };
template<class T> concept __dereferenceable = requires(T& t) { { *t } -> __referenceable; };
// iterator_traits<I> counts for the iterators that a program describes with it.
template<class I> struct __iter_diff20 : incrementable_traits<I> {};
template<class I> requires requires { typename iterator_traits<I>::difference_type; }
struct __iter_diff20<I> { using difference_type = typename iterator_traits<I>::difference_type; };
template<class I> struct __iter_value20 : indirectly_readable_traits<I> {};
template<class I> requires requires { typename iterator_traits<I>::value_type; }
struct __iter_value20<I> { using value_type = typename iterator_traits<I>::value_type; };
}
template<class I>
using iter_difference_t = typename __detail::__iter_diff20<remove_cvref_t<I>>::difference_type;
template<class I>
using iter_value_t = typename __detail::__iter_value20<remove_cvref_t<I>>::value_type;
template<__detail::__dereferenceable I> using iter_reference_t = decltype(*__ac::declval<I&>());

namespace ranges {
namespace __iter_move_ns {
void iter_move() = delete;
template<class T> concept __found =
  __detail::__class_or_enum<T> && requires(T&& t) { iter_move(static_cast<T&&>(t)); };
struct __fn {
  template<class I> requires __found<I>
  constexpr decltype(auto) operator()(I&& i) const noexcept(noexcept(iter_move(static_cast<I&&>(i)))) {
    return iter_move(static_cast<I&&>(i));
  }
  template<class I> requires (!__found<I> && requires(I&& i) { *static_cast<I&&>(i); })
  constexpr decltype(auto) operator()(I&& i) const noexcept(noexcept(*static_cast<I&&>(i))) {
    if constexpr (is_lvalue_reference_v<decltype(*static_cast<I&&>(i))>)
      return __ac::move(*static_cast<I&&>(i));
    else
      return *static_cast<I&&>(i);
  }
};
}
inline namespace __cpo { inline constexpr __iter_move_ns::__fn iter_move{}; }
}
template<__detail::__dereferenceable I>
  requires requires(I& i) { { ranges::iter_move(i) } -> __detail::__referenceable; }
using iter_rvalue_reference_t = decltype(ranges::iter_move(__ac::declval<I&>()));

// The concepts
namespace __detail {
template<class I> concept __readable =
  requires(const I i) {
    typename iter_value_t<I>;
    typename iter_reference_t<I>;
    typename iter_rvalue_reference_t<I>;
    { *i } -> same_as<iter_reference_t<I>>;
    { ranges::iter_move(i) } -> same_as<iter_rvalue_reference_t<I>>;
  } &&
  common_reference_with<iter_reference_t<I>&&, iter_value_t<I>&> &&
  common_reference_with<iter_reference_t<I>&&, iter_rvalue_reference_t<I>&&> &&
  common_reference_with<iter_rvalue_reference_t<I>&&, const iter_value_t<I>&>;
template<class T> concept __signed_like = signed_integral<T> || same_as<T, __int128>;

template<class I> struct __category_of { using type = random_access_iterator_tag; };
template<class I> concept __no_category = __few_types<I> && !requires { typename I::iterator_category; };
template<class I> requires (!__no_category<I> && requires { typename __iter_cat<I>; })
struct __category_of<I> { using type = __iter_cat<I>; };
template<class I> struct __concept_of : __category_of<I> {};
template<class T> struct __concept_of<T*> { using type = contiguous_iterator_tag; };
template<class I> requires requires { typename I::iterator_concept; }
struct __concept_of<I> { using type = typename I::iterator_concept; };
template<class I, class Tag> concept __iter_tagged =
  derived_from<typename __concept_of<I>::type, Tag>;
}
template<class I> concept indirectly_readable = __detail::__readable<remove_cvref_t<I>>;
template<indirectly_readable I>
using iter_common_reference_t = common_reference_t<iter_reference_t<I>, iter_value_t<I>&>;
template<class O, class T> concept indirectly_writable = requires(O&& o, T&& t) {
  *o = static_cast<T&&>(t);
  *static_cast<O&&>(o) = static_cast<T&&>(t);
  const_cast<const iter_reference_t<O>&&>(*o) = static_cast<T&&>(t);
  const_cast<const iter_reference_t<O>&&>(*static_cast<O&&>(o)) = static_cast<T&&>(t);
};
template<class I> concept weakly_incrementable = movable<I> && requires(I i) {
  typename iter_difference_t<I>;
  requires __detail::__signed_like<iter_difference_t<I>>;
  { ++i } -> same_as<I&>;
  i++;
};
template<class I> concept incrementable = regular<I> && weakly_incrementable<I> && requires(I i) {
  { i++ } -> same_as<I>;
};
template<class I> concept input_or_output_iterator =
  requires(I i) { { *i } -> __detail::__referenceable; } && weakly_incrementable<I>;
template<class S, class I> concept sentinel_for =
  semiregular<S> && input_or_output_iterator<I> && __detail::__equality<S, I>;
template<class S, class I> inline constexpr bool disable_sized_sentinel_for = false;
template<class S, class I> concept sized_sentinel_for =
  sentinel_for<S, I> && !disable_sized_sentinel_for<remove_cv_t<S>, remove_cv_t<I>> &&
  requires(const I& i, const S& s) {
    { s - i } -> same_as<iter_difference_t<I>>;
    { i - s } -> same_as<iter_difference_t<I>>;
  };
template<class I> concept input_iterator =
  input_or_output_iterator<I> && indirectly_readable<I> &&
  __detail::__iter_tagged<I, input_iterator_tag>;
template<class I, class T> concept output_iterator =
  input_or_output_iterator<I> && indirectly_writable<I, T> &&
  requires(I i, T&& t) { *i++ = static_cast<T&&>(t); };
template<class I> concept forward_iterator =
  input_iterator<I> && __detail::__iter_tagged<I, forward_iterator_tag> && incrementable<I> &&
  sentinel_for<I, I>;
template<class I> concept bidirectional_iterator =
  forward_iterator<I> && __detail::__iter_tagged<I, bidirectional_iterator_tag> && requires(I i) {
    { --i } -> same_as<I&>;
    { i-- } -> same_as<I>;
  };
template<class I> concept random_access_iterator =
  bidirectional_iterator<I> && __detail::__iter_tagged<I, random_access_iterator_tag> &&
  totally_ordered<I> && sized_sentinel_for<I, I> &&
  requires(I i, const I j, const iter_difference_t<I> n) {
    { i += n } -> same_as<I&>;
    { j + n } -> same_as<I>;
    { n + j } -> same_as<I>;
    { i -= n } -> same_as<I&>;
    { j - n } -> same_as<I>;
    { j[n] } -> same_as<iter_reference_t<I>>;
  };
template<class I> concept contiguous_iterator =
  random_access_iterator<I> && __detail::__iter_tagged<I, contiguous_iterator_tag> &&
  is_lvalue_reference_v<iter_reference_t<I>> &&
  same_as<iter_value_t<I>, remove_cvref_t<iter_reference_t<I>>> && requires(const I& i) {
    { __ac::to_address(i) } -> same_as<add_pointer_t<iter_reference_t<I>>>;
  };

// Callables and projections
struct identity {
  using is_transparent = void;
  template<class T> constexpr T&& operator()(T&& t) const noexcept { return static_cast<T&&>(t); }
};
namespace __detail {
template<class F, class... I> using __result_on = invoke_result_t<F&, iter_reference_t<I>...>;
template<class F, class I> concept __unary_on =
  indirectly_readable<I> && copy_constructible<F> && invocable<F&, iter_value_t<I>&> &&
  invocable<F&, iter_reference_t<I>> &&
  common_reference_with<invoke_result_t<F&, iter_value_t<I>&>, invoke_result_t<F&, iter_reference_t<I>>>;
}
template<class F, class I> concept indirectly_unary_invocable = __detail::__unary_on<F, I>;
template<class F, class I> concept indirectly_regular_unary_invocable = __detail::__unary_on<F, I>;
template<class F, class I> concept indirect_unary_predicate =
  indirectly_readable<I> && copy_constructible<F> && predicate<F&, iter_value_t<I>&> &&
  predicate<F&, iter_reference_t<I>>;
template<class F, class I, class J> concept indirect_binary_predicate =
  indirectly_readable<I> && indirectly_readable<J> && copy_constructible<F> &&
  predicate<F&, iter_value_t<I>&, iter_value_t<J>&> && predicate<F&, iter_value_t<I>&, iter_reference_t<J>> &&
  predicate<F&, iter_reference_t<I>, iter_value_t<J>&> && predicate<F&, iter_reference_t<I>, iter_reference_t<J>>;
template<class F, class I, class J = I> concept indirect_equivalence_relation =
  indirect_binary_predicate<F, I, J>;
template<class F, class I, class J = I> concept indirect_strict_weak_order =
  indirect_binary_predicate<F, I, J>;
template<class F, class... I> requires (indirectly_readable<I> && ...) && invocable<F, iter_reference_t<I>...>
using indirect_result_t = invoke_result_t<F, iter_reference_t<I>...>;
namespace __detail {
template<class I, class P> struct __projected {
  struct __type {
    using value_type = remove_cvref_t<indirect_result_t<P&, I>>;
    indirect_result_t<P&, I> operator*() const;
  };
};
template<weakly_incrementable I, class P> struct __projected<I, P> {
  struct __type {
    using value_type = remove_cvref_t<indirect_result_t<P&, I>>;
    using difference_type = iter_difference_t<I>;
    indirect_result_t<P&, I> operator*() const;
  };
};
}
template<indirectly_readable I, indirectly_regular_unary_invocable<I> P>
using projected = typename __detail::__projected<I, P>::__type;

template<class I, class O> concept indirectly_movable =
  indirectly_readable<I> && indirectly_writable<O, iter_rvalue_reference_t<I>>;
template<class I, class O> concept indirectly_movable_storable =
  indirectly_movable<I, O> && indirectly_writable<O, iter_value_t<I>> && movable<iter_value_t<I>> &&
  constructible_from<iter_value_t<I>, iter_rvalue_reference_t<I>> &&
  assignable_from<iter_value_t<I>&, iter_rvalue_reference_t<I>>;
template<class I, class O> concept indirectly_copyable =
  indirectly_readable<I> && indirectly_writable<O, iter_reference_t<I>>;
template<class I, class O> concept indirectly_copyable_storable =
  indirectly_copyable<I, O> && indirectly_writable<O, iter_value_t<I>&> &&
  indirectly_writable<O, const iter_value_t<I>&> && indirectly_writable<O, iter_value_t<I>&&> &&
  indirectly_writable<O, const iter_value_t<I>&&> && copyable<iter_value_t<I>> &&
  constructible_from<iter_value_t<I>, iter_reference_t<I>> &&
  assignable_from<iter_value_t<I>&, iter_reference_t<I>>;

namespace ranges {
namespace __iter_swap_ns {
template<class A, class B> void iter_swap(A, B) = delete;
template<class A, class B> concept __found =
  (__detail::__class_or_enum<A> || __detail::__class_or_enum<B>) &&
  requires(A&& a, B&& b) { iter_swap(static_cast<A&&>(a), static_cast<B&&>(b)); };
struct __fn {
  template<class A, class B> requires __found<A, B>
  constexpr void operator()(A&& a, B&& b) const { iter_swap(static_cast<A&&>(a), static_cast<B&&>(b)); }
  template<class A, class B>
    requires (!__found<A, B> && swappable_with<iter_reference_t<A>, iter_reference_t<B>>)
  constexpr void operator()(A&& a, B&& b) const { ranges::swap(*a, *b); }
  template<class A, class B>
    requires (!__found<A, B> && !swappable_with<iter_reference_t<A>, iter_reference_t<B>> &&
              indirectly_movable_storable<A, B> && indirectly_movable_storable<B, A>)
  constexpr void operator()(A&& a, B&& b) const {
    iter_value_t<A> t(ranges::iter_move(a));
    *a = ranges::iter_move(b);
    *b = static_cast<iter_value_t<A>&&>(t);
  }
};
}
inline namespace __cpo { inline constexpr __iter_swap_ns::__fn iter_swap{}; }

// The function objects for the comparisons
#define __AC_COMPARISON(name, expr)                                                    \
  struct name {                                                                        \
    using is_transparent = void;                                                       \
    template<class T, class U> requires requires(T&& t, U&& u) { { expr } -> __ac::__detail::__to_bool; } \
    constexpr bool operator()(T&& t, U&& u) const noexcept(noexcept(bool(expr))) { return expr; } \
  };
__AC_COMPARISON(equal_to, static_cast<T&&>(t) == static_cast<U&&>(u))
__AC_COMPARISON(not_equal_to, !(static_cast<T&&>(t) == static_cast<U&&>(u)))
__AC_COMPARISON(less, static_cast<T&&>(t) < static_cast<U&&>(u))
__AC_COMPARISON(greater, static_cast<U&&>(u) < static_cast<T&&>(t))
__AC_COMPARISON(less_equal, !(static_cast<U&&>(u) < static_cast<T&&>(t)))
__AC_COMPARISON(greater_equal, !(static_cast<T&&>(t) < static_cast<U&&>(u)))
#undef __AC_COMPARISON
}
template<class I, class J = I> concept indirectly_swappable =
  indirectly_readable<I> && indirectly_readable<J> && requires(const I i, const J j) {
    ranges::iter_swap(i, i);
    ranges::iter_swap(j, j);
    ranges::iter_swap(i, j);
    ranges::iter_swap(j, i);
  };
template<class I, class J, class R, class P1 = identity, class P2 = identity> concept indirectly_comparable =
  indirect_binary_predicate<R, projected<I, P1>, projected<J, P2>>;
template<class I> concept permutable =
  forward_iterator<I> && indirectly_movable_storable<I, I> && indirectly_swappable<I, I>;
template<class I, class J, class O, class R = ranges::less, class P1 = identity, class P2 = identity>
concept mergeable = input_iterator<I> && input_iterator<J> && weakly_incrementable<O> &&
  indirectly_copyable<I, O> && indirectly_copyable<J, O> &&
  indirect_strict_weak_order<R, projected<I, P1>, projected<J, P2>>;
template<class I, class R = ranges::less, class P = identity> concept sortable =
  permutable<I> && indirect_strict_weak_order<R, projected<I, P>>;

// Steps: advance, distance, next and prev
namespace ranges {
struct __advance_fn {
  template<input_or_output_iterator I>
  constexpr void operator()(I& i, iter_difference_t<I> n) const {
    if constexpr (random_access_iterator<I>) {
      i += n;
    } else {
      if constexpr (bidirectional_iterator<I>)
        for (; n < 0; ++n)
          --i;
      for (; n > 0; --n)
        ++i;
    }
  }
  template<input_or_output_iterator I, sentinel_for<I> S> constexpr void operator()(I& i, S s) const {
    if constexpr (assignable_from<I&, S>) i = __ac::move(s);
    else if constexpr (sized_sentinel_for<S, I>) (*this)(i, s - i);
    else
      while (i != s)
        ++i;
  }
  template<input_or_output_iterator I, sentinel_for<I> S>
  constexpr iter_difference_t<I> operator()(I& i, iter_difference_t<I> n, S s) const {
    if constexpr (sized_sentinel_for<S, I>) {
      iter_difference_t<I> room = s - i;
      if (n < 0 ? n <= room && room <= 0 : n >= room && room >= 0) {
        if (n == 0)
          return 0;
        (*this)(i, s);
        return n - room;
      }
      (*this)(i, n);
      return 0;
    } else {
      if constexpr (bidirectional_iterator<I> && same_as<I, S>)
        for (; n < 0 && i != s; ++n)
          --i;
      for (; n > 0 && i != s; --n)
        ++i;
      return n;
    }
  }
};
inline namespace __cpo { inline constexpr __advance_fn advance{}; }
struct __next_fn {
  template<input_or_output_iterator I> constexpr I operator()(I i) const {
    ++i;
    return i;
  }
  template<input_or_output_iterator I> constexpr I operator()(I i, iter_difference_t<I> n) const {
    ranges::advance(i, n);
    return i;
  }
  template<input_or_output_iterator I, sentinel_for<I> S> constexpr I operator()(I i, S s) const {
    ranges::advance(i, s);
    return i;
  }
  template<input_or_output_iterator I, sentinel_for<I> S>
  constexpr I operator()(I i, iter_difference_t<I> n, S s) const {
    ranges::advance(i, n, s);
    return i;
  }
};
struct __prev_fn {
  template<bidirectional_iterator I> constexpr I operator()(I i) const {
    --i;
    return i;
  }
  template<bidirectional_iterator I> constexpr I operator()(I i, iter_difference_t<I> n) const {
    ranges::advance(i, -n);
    return i;
  }
  template<bidirectional_iterator I> constexpr I operator()(I i, iter_difference_t<I> n, I s) const {
    ranges::advance(i, -n, s);
    return i;
  }
};
inline namespace __cpo {
inline constexpr __next_fn next{};
inline constexpr __prev_fn prev{};
}
}

struct unreachable_sentinel_t {
  template<weakly_incrementable I>
  friend constexpr bool operator==(unreachable_sentinel_t, const I&) noexcept { return false; }
};
inline constexpr unreachable_sentinel_t unreachable_sentinel{};
namespace __detail {
template<class I> struct __value_or_void { using type = void; };
template<indirectly_readable I> struct __value_or_void<I> { using type = iter_value_t<I>; };
template<class I> struct __category_or_input { using type = input_iterator_tag; };
template<class I> requires requires { typename __iter_cat<I>; }
struct __category_or_input<I> { using type = __iter_cat<I>; };
}
struct default_sentinel_t {};
inline constexpr default_sentinel_t default_sentinel{};

template<semiregular S>
class move_sentinel {
  S __s = S();

public:
  constexpr move_sentinel() = default;
  constexpr explicit move_sentinel(S s) : __s(__ac::move(s)) {}
  template<class T> requires convertible_to<const T&, S>
  constexpr move_sentinel(const move_sentinel<T>& o) : __s(o.base()) {}
  constexpr S base() const { return __s; }
  template<sentinel_for<S> I>
  friend constexpr bool operator==(const move_iterator<I>& i, const move_sentinel& s) { return i.base() == s.__s; }
  template<sized_sentinel_for<S> I>
  friend constexpr auto operator-(const move_sentinel& s, const move_iterator<I>& i) { return s.__s - i.base(); }
  template<sized_sentinel_for<S> I>
  friend constexpr auto operator-(const move_iterator<I>& i, const move_sentinel& s) { return i.base() - s.__s; }
};

// An iterator with the number of steps to its end.
template<input_or_output_iterator I>
class counted_iterator {
  I __i = I();
  iter_difference_t<I> __n = 0;

public:
  using iterator_type = I;
  using difference_type = iter_difference_t<I>;
  using value_type = typename __detail::__value_or_void<I>::type;
  using iterator_concept = typename __detail::__concept_of<I>::type;
  using iterator_category = typename __detail::__category_or_input<I>::type;

  constexpr counted_iterator() requires default_initializable<I> = default;
  constexpr counted_iterator(I i, iter_difference_t<I> n) : __i(__ac::move(i)), __n(n) {}
  template<class J> requires convertible_to<const J&, I>
  constexpr counted_iterator(const counted_iterator<J>& o) : __i(o.base()), __n(o.count()) {}
  constexpr const I& base() const& noexcept { return __i; }
  constexpr I base() && { return __ac::move(__i); }
  constexpr iter_difference_t<I> count() const noexcept { return __n; }
  constexpr decltype(auto) operator*() { return *__i; }
  constexpr decltype(auto) operator*() const requires __detail::__dereferenceable<const I> { return *__i; }
  constexpr auto operator->() const noexcept requires contiguous_iterator<I> { return __ac::to_address(__i); }
  constexpr counted_iterator& operator++() {
    ++__i;
    --__n;
    return *this;
  }
  constexpr decltype(auto) operator++(int) {
    --__n;
    if constexpr (forward_iterator<I>) return counted_iterator(__i++, __n + 1);
    else return __i++;
  }
  constexpr counted_iterator& operator--() requires bidirectional_iterator<I> {
    --__i;
    ++__n;
    return *this;
  }
  constexpr counted_iterator operator--(int) requires bidirectional_iterator<I> {
    auto t = *this;
    --*this;
    return t;
  }
  constexpr counted_iterator& operator+=(iter_difference_t<I> n) requires random_access_iterator<I> {
    __i += n;
    __n -= n;
    return *this;
  }
  constexpr counted_iterator& operator-=(iter_difference_t<I> n) requires random_access_iterator<I> {
    return *this += -n;
  }
  constexpr counted_iterator operator+(iter_difference_t<I> n) const requires random_access_iterator<I> {
    return counted_iterator(__i + n, __n - n);
  }
  friend constexpr counted_iterator operator+(iter_difference_t<I> n, const counted_iterator& i)
      requires random_access_iterator<I> {
    return i + n;
  }
  constexpr counted_iterator operator-(iter_difference_t<I> n) const requires random_access_iterator<I> {
    return counted_iterator(__i - n, __n + n);
  }
  constexpr decltype(auto) operator[](iter_difference_t<I> n) const requires random_access_iterator<I> {
    return __i[n];
  }
  template<common_with<I> J>
  friend constexpr iter_difference_t<J> operator-(const counted_iterator& a, const counted_iterator<J>& b) {
    return b.count() - a.__n;
  }
  friend constexpr iter_difference_t<I> operator-(const counted_iterator& a, default_sentinel_t) { return -a.__n; }
  friend constexpr iter_difference_t<I> operator-(default_sentinel_t, const counted_iterator& a) { return a.__n; }
  template<common_with<I> J>
  friend constexpr bool operator==(const counted_iterator& a, const counted_iterator<J>& b) {
    return a.__n == b.count();
  }
  friend constexpr bool operator==(const counted_iterator& a, default_sentinel_t) { return a.__n == 0; }
  template<common_with<I> J>
  friend constexpr auto operator<=>(const counted_iterator& a, const counted_iterator<J>& b) {
    return b.count() <=> a.__n;
  }
  friend constexpr decltype(auto) iter_move(const counted_iterator& i) requires input_iterator<I> {
    return ranges::iter_move(i.__i);
  }
};

// An iterator that is an I or an S, for algorithms that want one type for both.
template<input_or_output_iterator I, sentinel_for<I> S> requires (!same_as<I, S> && copyable<I>)
class common_iterator {
  template<input_or_output_iterator J, sentinel_for<J> T> requires (!same_as<J, T> && copyable<J>)
  friend class common_iterator;
  [[no_unique_address]] I __i = I();
  [[no_unique_address]] S __s = S();
  bool __at_end = false;

public:
  using difference_type = iter_difference_t<I>;
  using value_type = typename __detail::__value_or_void<I>::type;
  using iterator_concept = conditional_t<forward_iterator<I>, forward_iterator_tag, input_iterator_tag>;
  using iterator_category = conditional_t<
      forward_iterator<I> && is_base_of_v<forward_iterator_tag, typename __detail::__category_or_input<I>::type>,
      forward_iterator_tag, input_iterator_tag>;

  constexpr common_iterator() requires default_initializable<I> = default;
  constexpr common_iterator(I i) : __i(__ac::move(i)) {}
  constexpr common_iterator(S s) : __s(__ac::move(s)), __at_end(true) {}
  template<class J, class T> requires convertible_to<const J&, I> && convertible_to<const T&, S>
  constexpr common_iterator(const common_iterator<J, T>& o) : __i(o.__i), __s(o.__s), __at_end(o.__at_end) {}
  constexpr decltype(auto) operator*() { return *__i; }
  constexpr decltype(auto) operator*() const requires __detail::__dereferenceable<const I> { return *__i; }
  constexpr auto operator->() const requires is_reference_v<iter_reference_t<I>> {
    if constexpr (is_pointer_v<I> || requires(const I& i) { i.operator->(); }) return __i;
    else return __builtin_addressof(*__i);
  }
  constexpr common_iterator& operator++() {
    ++__i;
    return *this;
  }
  constexpr decltype(auto) operator++(int) {
    if constexpr (forward_iterator<I>) {
      common_iterator t = *this;
      ++__i;
      return t;
    } else {
      return __i++;
    }
  }
  template<class J, sentinel_for<I> T> requires sentinel_for<S, J>
  friend constexpr bool operator==(const common_iterator& a, const common_iterator<J, T>& b) {
    if (a.__at_end)
      return b.__ended() || b.__base() == a.__s;
    if (b.__ended())
      return a.__i == b.__stop();
    if constexpr (requires { a.__i == b.__base(); }) return a.__i == b.__base();
    else return true;
  }
  template<sized_sentinel_for<I> J, sized_sentinel_for<I> T> requires sized_sentinel_for<S, J>
  friend constexpr iter_difference_t<J> operator-(const common_iterator& a, const common_iterator<J, T>& b) {
    if (a.__at_end)
      return b.__ended() ? 0 : a.__s - b.__base();
    return b.__ended() ? a.__i - b.__stop() : a.__i - b.__base();
  }
  friend constexpr decltype(auto) iter_move(const common_iterator& i) requires input_iterator<I> {
    return ranges::iter_move(i.__i);
  }
  constexpr bool __ended() const { return __at_end; }
  constexpr const I& __base() const { return __i; }
  constexpr const S& __stop() const { return __s; }
};

__AC_END
#endif
