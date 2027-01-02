// Access to ranges and their concepts, view_interface and subrange.
#ifndef _AC_RANGE_ACCESS_H
#define _AC_RANGE_ACCESS_H

#include <__ac/intseq.h>
#include <__ac/iterator_concepts.h>
#include <__ac/pair.h>
#include <__ac/string_fwd.h>
#include <initializer_list>

__AC_BEGIN

template<class T, size_t N> class span;

namespace ranges {
template<class> inline constexpr bool enable_borrowed_range = false;
template<class> inline constexpr bool disable_sized_range = false;

namespace __detail {
using namespace __ac::__detail;
template<class T> concept __borrowable =
  is_lvalue_reference_v<T> || enable_borrowed_range<remove_cvref_t<T>>;
template<class T> constexpr decay_t<T> __copy(T&& t) { return static_cast<T&&>(t); }
}

// begin, end, size, data and their kin are objects: a call never finds a
// function through its arguments' namespaces unless they say so here.
namespace __begin_ns {
void begin() = delete;
template<class T> concept __member = requires(T& t) {
  { __detail::__copy(t.begin()) } -> input_or_output_iterator;
};
template<class T> concept __free = __detail::__class_or_enum<T> && requires(T& t) {
  { __detail::__copy(begin(t)) } -> input_or_output_iterator;
};
struct __fn {
  template<class T> requires is_array_v<remove_reference_t<T>> && is_lvalue_reference_v<T>
  constexpr auto operator()(T&& t) const noexcept { return t + 0; }
  template<class T> requires (__detail::__borrowable<T> && !is_array_v<remove_reference_t<T>> &&
                              (__member<T> || __free<T>))
  constexpr auto operator()(T&& t) const {
    if constexpr (__member<T>) return t.begin();
    else return begin(t);
  }
};
}
inline namespace __cpo { inline constexpr __begin_ns::__fn begin{}; }
template<class T> using iterator_t = decltype(ranges::begin(__ac::declval<T&>()));

namespace __end_ns {
void end() = delete;
template<class T> concept __member = requires(T& t) {
  { __detail::__copy(t.end()) } -> sentinel_for<iterator_t<T>>;
};
template<class T> concept __free = __detail::__class_or_enum<T> && requires(T& t) {
  { __detail::__copy(end(t)) } -> sentinel_for<iterator_t<T>>;
};
struct __fn {
  template<class T> requires is_bounded_array_v<remove_reference_t<T>> && is_lvalue_reference_v<T>
  constexpr auto operator()(T&& t) const noexcept { return t + extent_v<remove_reference_t<T>>; }
  template<class T> requires (__detail::__borrowable<T> && !is_array_v<remove_reference_t<T>> &&
                              (__member<T> || __free<T>))
  constexpr auto operator()(T&& t) const {
    if constexpr (__member<T>) return t.end();
    else return end(t);
  }
};
}
inline namespace __cpo { inline constexpr __end_ns::__fn end{}; }

struct __cbegin_fn {
  template<class T> requires requires(const T& t) { ranges::begin(t); }
  constexpr auto operator()(const T& t) const { return ranges::begin(t); }
};
struct __cend_fn {
  template<class T> requires requires(const T& t) { ranges::end(t); }
  constexpr auto operator()(const T& t) const { return ranges::end(t); }
};
inline namespace __cpo {
inline constexpr __cbegin_fn cbegin{};
inline constexpr __cend_fn cend{};
}

template<class T> concept range = requires(T& t) { ranges::begin(t); ranges::end(t); };
template<range R> using sentinel_t = decltype(ranges::end(__ac::declval<R&>()));
template<range R> using range_difference_t = iter_difference_t<iterator_t<R>>;
template<range R> using range_value_t = iter_value_t<iterator_t<R>>;
template<range R> using range_reference_t = iter_reference_t<iterator_t<R>>;
template<range R> using range_rvalue_reference_t = iter_rvalue_reference_t<iterator_t<R>>;

namespace __size_ns {
void size() = delete;
template<class T> concept __allowed = !disable_sized_range<remove_cvref_t<T>>;
template<class T> concept __member = __allowed<T> && requires(T& t) {
  { __detail::__copy(t.size()) } -> integral;
};
template<class T> concept __free = __allowed<T> && __detail::__class_or_enum<T> && requires(T& t) {
  { __detail::__copy(size(t)) } -> integral;
};
template<class T> concept __apart =
  forward_iterator<iterator_t<T>> && sized_sentinel_for<sentinel_t<T>, iterator_t<T>>;
struct __fn {
  template<class T> requires (is_bounded_array_v<remove_reference_t<T>> || __member<T> ||
                              __free<T> || __apart<T>)
  constexpr auto operator()(T&& t) const {
    if constexpr (is_bounded_array_v<remove_reference_t<T>>) {
      return extent_v<remove_reference_t<T>>;
    } else if constexpr (__member<T>) {
      return t.size();
    } else if constexpr (__free<T>) {
      return size(t);
    } else {
      auto n = ranges::end(t) - ranges::begin(t);
      return static_cast<make_unsigned_t<decltype(n)>>(n);
    }
  }
};
struct __signed_fn {
  template<class T> requires requires(T& t) { __fn()(t); }
  constexpr auto operator()(T&& t) const {
    using N = make_signed_t<decltype(__fn()(t))>;
    return static_cast<conditional_t<(sizeof(N) < sizeof(ptrdiff_t)), ptrdiff_t, N>>(__fn()(t));
  }
};
}
inline namespace __cpo {
inline constexpr __size_ns::__fn size{};
inline constexpr __size_ns::__signed_fn ssize{};
}

namespace __empty_ns {
template<class T> concept __member = requires(T& t) { bool(t.empty()); };
template<class T> concept __sized = requires(T& t) { ranges::size(t); };
template<class T> concept __forward = forward_iterator<iterator_t<T>>;
struct __fn {
  template<class T> requires (__member<T> || __sized<T> || __forward<T>)
  constexpr bool operator()(T&& t) const {
    if constexpr (__member<T>) return bool(t.empty());
    else if constexpr (__sized<T>) return ranges::size(t) == 0;
    else return bool(ranges::begin(t) == ranges::end(t));
  }
};
}
namespace __data_ns {
template<class T> concept __member = requires(T& t) {
  { __detail::__copy(t.data()) } -> same_as<add_pointer_t<remove_pointer_t<decltype(t.data())>>>;
  requires is_object_v<remove_pointer_t<decltype(t.data())>>;
};
template<class T> concept __near = contiguous_iterator<iterator_t<T>>;
struct __fn {
  template<class T> requires (__detail::__borrowable<T> && (__member<T> || __near<T>))
  constexpr auto operator()(T&& t) const {
    if constexpr (__member<T>) return t.data();
    else return __ac::to_address(ranges::begin(t));
  }
};
}
inline namespace __cpo {
inline constexpr __empty_ns::__fn empty{};
inline constexpr __data_ns::__fn data{};
}

template<class T> concept borrowed_range = range<T> && __detail::__borrowable<T>;
template<class T> concept sized_range = range<T> && requires(T& t) { ranges::size(t); };
template<sized_range R> using range_size_t = decltype(ranges::size(__ac::declval<R&>()));

template<class D> requires is_class_v<D> && same_as<D, remove_cv_t<D>> class view_interface;
struct view_base {};
namespace __detail {
template<class T, class U> requires (!same_as<T, view_interface<U>>)
void __view_of(const T&, const view_interface<U>&);
}
template<class T> inline constexpr bool enable_view =
  derived_from<T, view_base> || requires(T t) { __detail::__view_of(t, t); };
template<class T> concept view = range<T> && movable<T> && enable_view<T>;

template<class R, class T> concept output_range = range<R> && output_iterator<iterator_t<R>, T>;
template<class T> concept input_range = range<T> && input_iterator<iterator_t<T>>;
template<class T> concept forward_range = input_range<T> && forward_iterator<iterator_t<T>>;
template<class T> concept bidirectional_range =
  forward_range<T> && bidirectional_iterator<iterator_t<T>>;
template<class T> concept random_access_range =
  bidirectional_range<T> && random_access_iterator<iterator_t<T>>;
template<class T> concept contiguous_range =
  random_access_range<T> && contiguous_iterator<iterator_t<T>> && requires(T& t) {
    { ranges::data(t) } -> same_as<add_pointer_t<range_reference_t<T>>>;
  };
template<class T> concept common_range = range<T> && same_as<iterator_t<T>, sentinel_t<T>>;
namespace __detail {
template<class T> inline constexpr bool __is_init_list = false;
template<class T> inline constexpr bool __is_init_list<initializer_list<T>> = true;
}
template<class T> concept viewable_range = range<T> &&
  ((view<remove_cvref_t<T>> && constructible_from<remove_cvref_t<T>, T>) ||
   (!view<remove_cvref_t<T>> &&
    (is_lvalue_reference_v<T> ||
     (movable<remove_reference_t<T>> && !__detail::__is_init_list<remove_cvref_t<T>>))));

// <span> and <string_view> need not be there for it.
template<class T, size_t N> inline constexpr bool enable_view<span<T, N>> = true;
template<class T, size_t N> inline constexpr bool enable_borrowed_range<span<T, N>> = true;
template<class C, class Tr> inline constexpr bool enable_view<basic_string_view<C, Tr>> = true;
template<class C, class Tr>
inline constexpr bool enable_borrowed_range<basic_string_view<C, Tr>> = true;

template<class D> requires is_class_v<D> && same_as<D, remove_cv_t<D>>
class view_interface {
  constexpr D& __self() noexcept { return static_cast<D&>(*this); }
  constexpr const D& __self() const noexcept { return static_cast<const D&>(*this); }

public:
  constexpr bool empty() requires (sized_range<D> || forward_range<D>) { return __empty(__self()); }
  constexpr bool empty() const requires (sized_range<const D> || forward_range<const D>) {
    return __empty(__self());
  }
  constexpr explicit operator bool() requires requires { ranges::empty(__ac::declval<D&>()); } {
    return !ranges::empty(__self());
  }
  constexpr explicit operator bool() const
      requires requires { ranges::empty(__ac::declval<const D&>()); } {
    return !ranges::empty(__self());
  }
  constexpr auto data() requires contiguous_iterator<iterator_t<D>> {
    return __ac::to_address(ranges::begin(__self()));
  }
  constexpr auto data() const requires range<const D> && contiguous_iterator<iterator_t<const D>> {
    return __ac::to_address(ranges::begin(__self()));
  }
  constexpr auto size() requires __size_ns::__apart<D> { return __size(__self()); }
  constexpr auto size() const requires __size_ns::__apart<const D> { return __size(__self()); }
  constexpr decltype(auto) front() requires forward_range<D> { return *ranges::begin(__self()); }
  constexpr decltype(auto) front() const requires forward_range<const D> {
    return *ranges::begin(__self());
  }
  constexpr decltype(auto) back() requires bidirectional_range<D> && common_range<D> {
    return *ranges::prev(ranges::end(__self()));
  }
  constexpr decltype(auto) back() const requires bidirectional_range<const D> && common_range<const D> {
    return *ranges::prev(ranges::end(__self()));
  }
  template<random_access_range R = D> constexpr decltype(auto) operator[](range_difference_t<R> n) {
    return ranges::begin(__self())[n];
  }
  template<random_access_range R = const D>
  constexpr decltype(auto) operator[](range_difference_t<R> n) const {
    return ranges::begin(__self())[n];
  }

private:
  template<class S> static constexpr bool __empty(S& s) {
    if constexpr (sized_range<S>) return ranges::size(s) == 0;
    else return bool(ranges::begin(s) == ranges::end(s));
  }
  template<class S> static constexpr auto __size(S& s) {
    auto n = ranges::end(s) - ranges::begin(s);
    return static_cast<make_unsigned_t<decltype(n)>>(n);
  }
};

struct __distance_fn {
  template<class I, sentinel_for<I> S> constexpr iter_difference_t<I> operator()(I i, S s) const {
    if constexpr (sized_sentinel_for<S, I>) {
      return s - i;
    } else {
      iter_difference_t<I> n = 0;
      for (; i != s; ++i)
        ++n;
      return n;
    }
  }
  template<range R> constexpr range_difference_t<R> operator()(R&& r) const {
    if constexpr (sized_range<R>) return static_cast<range_difference_t<R>>(ranges::size(r));
    else return (*this)(ranges::begin(r), ranges::end(r));
  }
};
inline namespace __cpo { inline constexpr __distance_fn distance{}; }

// What most algorithms with an output return
template<class I, class O> struct in_out_result {
  [[no_unique_address]] I in;
  [[no_unique_address]] O out;
  template<class I2, class O2> requires convertible_to<const I&, I2> && convertible_to<const O&, O2>
  constexpr operator in_out_result<I2, O2>() const& { return {in, out}; }
  template<class I2, class O2> requires convertible_to<I, I2> && convertible_to<O, O2>
  constexpr operator in_out_result<I2, O2>() && { return {__ac::move(in), __ac::move(out)}; }
};
struct dangling {
  constexpr dangling() noexcept = default;
  template<class... A> constexpr dangling(A&&...) noexcept {}
};
template<range R>
using borrowed_iterator_t = conditional_t<borrowed_range<R>, iterator_t<R>, dangling>;

// subrange: a pair of an iterator and a sentinel as a view. It keeps no size
// of its own.
enum class subrange_kind : bool { unsized, sized };
template<input_or_output_iterator I, sentinel_for<I> S = I,
         subrange_kind K = sized_sentinel_for<S, I> ? subrange_kind::sized : subrange_kind::unsized>
class subrange : public view_interface<subrange<I, S, K>> {
  [[no_unique_address]] I __i = I();
  [[no_unique_address]] S __s = S();

public:
  subrange() requires default_initializable<I> = default;
  constexpr subrange(I i, S s) : __i(__ac::move(i)), __s(__ac::move(s)) {}
  template<borrowed_range R>
    requires (!same_as<remove_cvref_t<R>, subrange> && convertible_to<iterator_t<R>, I> &&
              convertible_to<sentinel_t<R>, S>)
  constexpr subrange(R&& r) : subrange(ranges::begin(r), ranges::end(r)) {}
  constexpr I begin() const requires copyable<I> { return __i; }
  [[nodiscard]] constexpr I begin() requires (!copyable<I>) { return __ac::move(__i); }
  constexpr S end() const { return __s; }
  constexpr bool empty() const { return __i == __s; }
  constexpr make_unsigned_t<iter_difference_t<I>> size() const requires sized_sentinel_for<S, I> {
    return static_cast<make_unsigned_t<iter_difference_t<I>>>(__s - __i);
  }
  constexpr subrange& advance(iter_difference_t<I> n) {
    if constexpr (bidirectional_iterator<I>)
      for (; n < 0; ++n)
        --__i;
    for (; n > 0 && __i != __s; --n)
      ++__i;
    return *this;
  }
  [[nodiscard]] constexpr subrange next(iter_difference_t<I> n = 1) const& {
    auto t = *this;
    t.advance(n);
    return t;
  }
  [[nodiscard]] constexpr subrange prev(iter_difference_t<I> n = 1) const
      requires bidirectional_iterator<I> {
    return next(-n);
  }
};
template<input_or_output_iterator I, sentinel_for<I> S> subrange(I, S) -> subrange<I, S>;
template<borrowed_range R> subrange(R&&) -> subrange<iterator_t<R>, sentinel_t<R>>;
template<class I, class S, subrange_kind K>
inline constexpr bool enable_borrowed_range<subrange<I, S, K>> = true;
template<size_t N, class I, class S, subrange_kind K> requires (N < 2)
constexpr auto get(const subrange<I, S, K>& r) {
  if constexpr (N == 0) return r.begin();
  else return r.end();
}
template<range R>
using borrowed_subrange_t = conditional_t<borrowed_range<R>, subrange<iterator_t<R>>, dangling>;
}
using ranges::get;
template<class I, class S, ranges::subrange_kind K>
struct tuple_size<ranges::subrange<I, S, K>> : integral_constant<size_t, 2> {};
template<class I, class S, ranges::subrange_kind K>
struct tuple_element<0, ranges::subrange<I, S, K>> { using type = I; };
template<class I, class S, ranges::subrange_kind K>
struct tuple_element<1, ranges::subrange<I, S, K>> { using type = S; };

__AC_END

#endif
