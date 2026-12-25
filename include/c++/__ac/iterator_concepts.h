// C++20's associated types and concepts of iterators.
#ifndef _AC_ITERATOR_CONCEPTS_H
#define _AC_ITERATOR_CONCEPTS_H

#include <__ac/alloc.h>
#include <__ac/iterator_base.h>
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
template<class I> requires requires { typename __iter_cat<I>; }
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

struct unreachable_sentinel_t {
  template<weakly_incrementable I>
  friend constexpr bool operator==(unreachable_sentinel_t, const I&) noexcept { return false; }
};
inline constexpr unreachable_sentinel_t unreachable_sentinel{};
struct default_sentinel_t {};
inline constexpr default_sentinel_t default_sentinel{};

__AC_END
#endif
