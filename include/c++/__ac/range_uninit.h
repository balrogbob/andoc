// The uninitialized_* algorithms of std::ranges, construct_at and destroy.
#ifndef _AC_RANGE_UNINIT_H
#define _AC_RANGE_UNINIT_H

#include <__ac/range_access.h>
#include <__ac/uninit.h>

__AC_BEGIN

namespace ranges {
template<class I, class O> using uninitialized_copy_result = in_out_result<I, O>;
template<class I, class O> using uninitialized_copy_n_result = in_out_result<I, O>;
template<class I, class O> using uninitialized_move_result = in_out_result<I, O>;
template<class I, class O> using uninitialized_move_n_result = in_out_result<I, O>;

struct __construct_at_fn {
  template<class T, class... A>
  constexpr auto operator()(T* p, A&&... a) const -> decltype(__ac::construct_at(p, __ac::forward<A>(a)...)) {
    return __ac::construct_at(p, __ac::forward<A>(a)...);
  }
};
struct __destroy_at_fn {
  template<destructible T> constexpr void operator()(T* p) const noexcept { __ac::destroy_at(p); }
};
struct __destroy_fn {
  template<input_iterator I, sentinel_for<I> S> constexpr I operator()(I i, S s) const noexcept {
    for (; i != s; ++i)
      __ac::destroy_at(__builtin_addressof(*i));
    return i;
  }
  template<input_range R> constexpr borrowed_iterator_t<R> operator()(R&& r) const noexcept {
    return (*this)(ranges::begin(r), ranges::end(r));
  }
};
struct __destroy_n_fn {
  template<input_iterator I> constexpr I operator()(I i, iter_difference_t<I> n) const noexcept {
    return __ac::destroy_n(__ac::move(i), n);
  }
};
namespace __detail {
template<class T> constexpr void* __raw(T& x) {
  return const_cast<void*>(static_cast<const volatile void*>(__builtin_addressof(x)));
}
}
struct __uninitialized_copy_fn {
  template<input_iterator I, sentinel_for<I> S, forward_iterator O, sentinel_for<O> T>
  uninitialized_copy_result<I, O> operator()(I i, S s, O o, T t) const {
    O cur = o;
    __detail::__destroy_guard<O> g{o, &cur};
    for (; i != s && cur != t; ++i, (void)++cur)
      ::new (__detail::__raw(*cur)) iter_value_t<O>(*i);
    g.cur = nullptr;
    return {__ac::move(i), __ac::move(cur)};
  }
  template<input_range R, forward_range U>
  uninitialized_copy_result<borrowed_iterator_t<R>, borrowed_iterator_t<U>> operator()(R&& r, U&& u) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u));
  }
};
struct __uninitialized_copy_n_fn {
  template<input_iterator I, forward_iterator O, sentinel_for<O> T>
  uninitialized_copy_n_result<I, O> operator()(I i, iter_difference_t<I> n, O o, T t) const {
    auto r = __uninitialized_copy_fn()(counted_iterator(__ac::move(i), n), default_sentinel, __ac::move(o), t);
    return {__ac::move(r.in).base(), __ac::move(r.out)};
  }
};
struct __uninitialized_move_fn {
  template<input_iterator I, sentinel_for<I> S, forward_iterator O, sentinel_for<O> T>
  uninitialized_move_result<I, O> operator()(I i, S s, O o, T t) const {
    O cur = o;
    __detail::__destroy_guard<O> g{o, &cur};
    for (; i != s && cur != t; ++i, (void)++cur)
      ::new (__detail::__raw(*cur)) iter_value_t<O>(ranges::iter_move(i));
    g.cur = nullptr;
    return {__ac::move(i), __ac::move(cur)};
  }
  template<input_range R, forward_range U>
  uninitialized_move_result<borrowed_iterator_t<R>, borrowed_iterator_t<U>> operator()(R&& r, U&& u) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u));
  }
};
struct __uninitialized_move_n_fn {
  template<input_iterator I, forward_iterator O, sentinel_for<O> T>
  uninitialized_move_n_result<I, O> operator()(I i, iter_difference_t<I> n, O o, T t) const {
    auto r = __uninitialized_move_fn()(counted_iterator(__ac::move(i), n), default_sentinel, __ac::move(o), t);
    return {__ac::move(r.in).base(), __ac::move(r.out)};
  }
};
struct __uninitialized_fill_fn {
  template<forward_iterator I, sentinel_for<I> S, class T> I operator()(I i, S s, const T& v) const {
    I cur = i;
    __detail::__destroy_guard<I> g{i, &cur};
    for (; cur != s; ++cur)
      ::new (__detail::__raw(*cur)) iter_value_t<I>(v);
    g.cur = nullptr;
    return cur;
  }
  template<forward_range R, class T> borrowed_iterator_t<R> operator()(R&& r, const T& v) const {
    return (*this)(ranges::begin(r), ranges::end(r), v);
  }
};
struct __uninitialized_fill_n_fn {
  template<forward_iterator I, class T> I operator()(I i, iter_difference_t<I> n, const T& v) const {
    return __ac::uninitialized_fill_n(__ac::move(i), n, v);
  }
};
struct __uninitialized_default_construct_n_fn {
  template<forward_iterator I> I operator()(I i, iter_difference_t<I> n) const {
    return __ac::uninitialized_default_construct_n(__ac::move(i), n);
  }
};
struct __uninitialized_default_construct_fn {
  template<forward_iterator I, sentinel_for<I> S> I operator()(I i, S s) const {
    return __ac::uninitialized_default_construct_n(i, ranges::distance(i, s));
  }
  template<forward_range R> borrowed_iterator_t<R> operator()(R&& r) const {
    return (*this)(ranges::begin(r), ranges::end(r));
  }
};
struct __uninitialized_value_construct_n_fn {
  template<forward_iterator I> I operator()(I i, iter_difference_t<I> n) const {
    return __ac::uninitialized_value_construct_n(__ac::move(i), n);
  }
};
struct __uninitialized_value_construct_fn {
  template<forward_iterator I, sentinel_for<I> S> I operator()(I i, S s) const {
    return __ac::uninitialized_value_construct_n(i, ranges::distance(i, s));
  }
  template<forward_range R> borrowed_iterator_t<R> operator()(R&& r) const {
    return (*this)(ranges::begin(r), ranges::end(r));
  }
};
inline namespace __cpo {
inline constexpr __construct_at_fn construct_at{};
inline constexpr __destroy_at_fn destroy_at{};
inline constexpr __destroy_fn destroy{};
inline constexpr __destroy_n_fn destroy_n{};
inline constexpr __uninitialized_copy_fn uninitialized_copy{};
inline constexpr __uninitialized_copy_n_fn uninitialized_copy_n{};
inline constexpr __uninitialized_move_fn uninitialized_move{};
inline constexpr __uninitialized_move_n_fn uninitialized_move_n{};
inline constexpr __uninitialized_fill_fn uninitialized_fill{};
inline constexpr __uninitialized_fill_n_fn uninitialized_fill_n{};
inline constexpr __uninitialized_default_construct_fn uninitialized_default_construct{};
inline constexpr __uninitialized_default_construct_n_fn uninitialized_default_construct_n{};
inline constexpr __uninitialized_value_construct_fn uninitialized_value_construct{};
inline constexpr __uninitialized_value_construct_n_fn uninitialized_value_construct_n{};
}
}

__AC_END

#endif
