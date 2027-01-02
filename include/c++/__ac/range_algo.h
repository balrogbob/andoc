// The algorithms of std::ranges. Each is an object with one call for an
// iterator and a sentinel and one for a range. They check that they get
// iterators and ranges, not that the functions fit: that shows in the body.
#ifndef _AC_RANGE_ALGO_H
#define _AC_RANGE_ALGO_H

#include <__ac/range_access.h>
#include <__ac/refwrap.h>
#include <__ac/sort.h>
#include <__ac/urbg.h>

__AC_BEGIN

namespace ranges {
// The results
template<class I, class F> struct in_fun_result {
  [[no_unique_address]] I in;
  [[no_unique_address]] F fun;
  template<class I2, class F2> requires convertible_to<const I&, I2> && convertible_to<const F&, F2>
  constexpr operator in_fun_result<I2, F2>() const& { return {in, fun}; }
  template<class I2, class F2> requires convertible_to<I, I2> && convertible_to<F, F2>
  constexpr operator in_fun_result<I2, F2>() && { return {__ac::move(in), __ac::move(fun)}; }
};
template<class I, class J> struct in_in_result {
  [[no_unique_address]] I in1;
  [[no_unique_address]] J in2;
  template<class I2, class J2> requires convertible_to<const I&, I2> && convertible_to<const J&, J2>
  constexpr operator in_in_result<I2, J2>() const& { return {in1, in2}; }
  template<class I2, class J2> requires convertible_to<I, I2> && convertible_to<J, J2>
  constexpr operator in_in_result<I2, J2>() && { return {__ac::move(in1), __ac::move(in2)}; }
};
template<class I, class J, class O> struct in_in_out_result {
  [[no_unique_address]] I in1;
  [[no_unique_address]] J in2;
  [[no_unique_address]] O out;
  template<class I2, class J2, class O2>
    requires convertible_to<I, I2> && convertible_to<J, J2> && convertible_to<O, O2>
  constexpr operator in_in_out_result<I2, J2, O2>() && {
    return {__ac::move(in1), __ac::move(in2), __ac::move(out)};
  }
};
template<class I, class O, class Q> struct in_out_out_result {
  [[no_unique_address]] I in;
  [[no_unique_address]] O out1;
  [[no_unique_address]] Q out2;
  template<class I2, class O2, class Q2>
    requires convertible_to<I, I2> && convertible_to<O, O2> && convertible_to<Q, Q2>
  constexpr operator in_out_out_result<I2, O2, Q2>() && {
    return {__ac::move(in), __ac::move(out1), __ac::move(out2)};
  }
};
template<class T> struct min_max_result {
  [[no_unique_address]] T min;
  [[no_unique_address]] T max;
  template<class U> requires convertible_to<const T&, U>
  constexpr operator min_max_result<U>() const& { return {min, max}; }
  template<class U> requires convertible_to<T, U>
  constexpr operator min_max_result<U>() && { return {__ac::move(min), __ac::move(max)}; }
};
template<class I> struct in_found_result {
  [[no_unique_address]] I in;
  bool found;
  template<class J> requires convertible_to<I, J>
  constexpr operator in_found_result<J>() && { return {__ac::move(in), found}; }
};
template<class I, class F> using for_each_result = in_fun_result<I, F>;
template<class I, class F> using for_each_n_result = in_fun_result<I, F>;
template<class I, class J> using mismatch_result = in_in_result<I, J>;
template<class I, class J> using swap_ranges_result = in_in_result<I, J>;
template<class I, class O> using copy_result = in_out_result<I, O>;
template<class I, class O> using copy_n_result = in_out_result<I, O>;
template<class I, class O> using copy_if_result = in_out_result<I, O>;
template<class I, class O> using copy_backward_result = in_out_result<I, O>;
template<class I, class O> using move_result = in_out_result<I, O>;
template<class I, class O> using move_backward_result = in_out_result<I, O>;
template<class I, class O> using unary_transform_result = in_out_result<I, O>;
template<class I, class J, class O> using binary_transform_result = in_in_out_result<I, J, O>;
template<class I, class O> using replace_copy_result = in_out_result<I, O>;
template<class I, class O> using replace_copy_if_result = in_out_result<I, O>;
template<class I, class O> using remove_copy_result = in_out_result<I, O>;
template<class I, class O> using remove_copy_if_result = in_out_result<I, O>;
template<class I, class O> using unique_copy_result = in_out_result<I, O>;
template<class I, class O> using reverse_copy_result = in_out_result<I, O>;
template<class I, class O> using rotate_copy_result = in_out_result<I, O>;
template<class I, class O, class Q> using partition_copy_result = in_out_out_result<I, O, Q>;
template<class I, class O> using partial_sort_copy_result = in_out_result<I, O>;
template<class I, class J, class O> using merge_result = in_in_out_result<I, J, O>;
template<class I, class J, class O> using set_union_result = in_in_out_result<I, J, O>;
template<class I, class O> using set_difference_result = in_out_result<I, O>;
template<class I, class J, class O> using set_intersection_result = in_in_out_result<I, J, O>;
template<class I, class J, class O> using set_symmetric_difference_result = in_in_out_result<I, J, O>;
template<class T> using minmax_result = min_max_result<T>;
template<class I> using minmax_element_result = min_max_result<I>;
template<class I> using next_permutation_result = in_found_result<I>;
template<class I> using prev_permutation_result = in_found_result<I>;

namespace __detail {
// f(proj(x)) and f(proj1(x), proj2(y)) as functions for the algorithms of std.
template<class F, class P>
struct __unary {
  F& f;
  P& p;
  template<class T> constexpr bool operator()(T&& x) const { return bool(__invoke(f, __invoke(p, static_cast<T&&>(x)))); }
};
template<class F, class P, class Q>
struct __binary {
  F& f;
  P& p;
  Q& q;
  template<class T, class U> constexpr bool operator()(T&& x, U&& y) const {
    return bool(__invoke(f, __invoke(p, static_cast<T&&>(x)), __invoke(q, static_cast<U&&>(y))));
  }
};
template<class F, class P> __unary(F&, P&) -> __unary<F, P>;
template<class F, class P, class Q> __binary(F&, P&, Q&) -> __binary<F, P, Q>;

template<class F, class P> constexpr auto __order(F& f, P& p) { return __binary<F, P, P>{f, p, p}; }
template<class R, class I> constexpr borrowed_subrange_t<R> __sub(I i, I j) {
  if constexpr (borrowed_range<R>) return {__ac::move(i), __ac::move(j)};
  else return {};
}
// Enough to tell a function or projection from the sentinel of an array.
template<class P, class R> concept __projects = same_as<P, identity> || invocable<P&, range_reference_t<R>>;
template<class P, class R> using __projected_ref = invoke_result_t<P&, range_reference_t<R>>;
template<class F, class P, class R> concept __tests = invocable<F&, __projected_ref<P, R>>;
template<class F, class P, class R> concept __compares =
  invocable<F&, __projected_ref<P, R>, __projected_ref<P, R>>;
template<class I, class S> concept __random_to = random_access_iterator<I> && sized_sentinel_for<S, I>;
}

// Queries
struct __all_of_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr bool operator()(I i, S s, F f, P p = {}) const {
    for (; i != s; ++i)
      if (!__detail::__invoke(f, __detail::__invoke(p, *i)))
        return false;
    return true;
  }
  template<input_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr bool operator()(R&& r, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __any_of_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr bool operator()(I i, S s, F f, P p = {}) const {
    for (; i != s; ++i)
      if (__detail::__invoke(f, __detail::__invoke(p, *i)))
        return true;
    return false;
  }
  template<input_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr bool operator()(R&& r, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __none_of_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr bool operator()(I i, S s, F f, P p = {}) const {
    return !__any_of_fn()(__ac::move(i), __ac::move(s), __ac::move(f), __ac::move(p));
  }
  template<input_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr bool operator()(R&& r, F f, P p = {}) const {
    return !__any_of_fn()(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __for_each_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr for_each_result<I, F> operator()(I i, S s, F f, P p = {}) const {
    for (; i != s; ++i)
      __detail::__invoke(f, __detail::__invoke(p, *i));
    return {__ac::move(i), __ac::move(f)};
  }
  template<input_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr for_each_result<borrowed_iterator_t<R>, F> operator()(R&& r, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __for_each_n_fn {
  template<input_iterator I, class F, class P = identity>
  constexpr for_each_n_result<I, F> operator()(I i, iter_difference_t<I> n, F f, P p = {}) const {
    for (; n > 0; --n, (void)++i)
      __detail::__invoke(f, __detail::__invoke(p, *i));
    return {__ac::move(i), __ac::move(f)};
  }
};
struct __count_if_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr iter_difference_t<I> operator()(I i, S s, F f, P p = {}) const {
    iter_difference_t<I> n = 0;
    for (; i != s; ++i)
      if (__detail::__invoke(f, __detail::__invoke(p, *i)))
        ++n;
    return n;
  }
  template<input_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr range_difference_t<R> operator()(R&& r, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __count_fn {
  template<input_iterator I, sentinel_for<I> S, class T, class P = identity>
  constexpr iter_difference_t<I> operator()(I i, S s, const T& v, P p = {}) const {
    iter_difference_t<I> n = 0;
    for (; i != s; ++i)
      if (__detail::__invoke(p, *i) == v)
        ++n;
    return n;
  }
  template<input_range R, class T, class P = identity> requires __detail::__projects<P, R>
  constexpr range_difference_t<R> operator()(R&& r, const T& v, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), v, __ac::move(p));
  }
};
struct __find_fn {
  template<input_iterator I, sentinel_for<I> S, class T, class P = identity>
  constexpr I operator()(I i, S s, const T& v, P p = {}) const {
    while (i != s && !(__detail::__invoke(p, *i) == v))
      ++i;
    return i;
  }
  template<input_range R, class T, class P = identity> requires __detail::__projects<P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, const T& v, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), v, __ac::move(p));
  }
};
struct __find_if_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr I operator()(I i, S s, F f, P p = {}) const {
    while (i != s && !__detail::__invoke(f, __detail::__invoke(p, *i)))
      ++i;
    return i;
  }
  template<input_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __find_if_not_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr I operator()(I i, S s, F f, P p = {}) const {
    while (i != s && __detail::__invoke(f, __detail::__invoke(p, *i)))
      ++i;
    return i;
  }
  template<input_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __find_first_of_fn {
  template<input_iterator I, sentinel_for<I> S, forward_iterator J, sentinel_for<J> T, class F = equal_to,
           class P = identity, class Q = identity>
  constexpr I operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    for (; i != s; ++i)
      for (J k = j; k != t; ++k)
        if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *k)))
          return i;
    return i;
  }
  template<input_range R, forward_range U, class F = equal_to, class P = identity, class Q = identity>
  constexpr borrowed_iterator_t<R> operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};
struct __adjacent_find_fn {
  template<forward_iterator I, sentinel_for<I> S, class F = equal_to, class P = identity>
  constexpr I operator()(I i, S s, F f = {}, P p = {}) const {
    if (i == s)
      return i;
    for (I n = i; ++n != s; i = n)
      if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(p, *n)))
        return i;
    return ranges::next(i, s);
  }
  template<forward_range R, class F = equal_to, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __mismatch_fn {
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T, class F = equal_to,
           class P = identity, class Q = identity>
  constexpr mismatch_result<I, J> operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    while (i != s && j != t && __detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *j)))
      ++i, (void)++j;
    return {__ac::move(i), __ac::move(j)};
  }
  template<input_range R, input_range U, class F = equal_to, class P = identity, class Q = identity>
  constexpr mismatch_result<borrowed_iterator_t<R>, borrowed_iterator_t<U>>
  operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};
struct __equal_fn {
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T, class F = equal_to,
           class P = identity, class Q = identity>
  constexpr bool operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    if constexpr (sized_sentinel_for<S, I> && sized_sentinel_for<T, J>) {
      if (s - i != t - j)
        return false;
      for (; i != s; ++i, (void)++j)
        if (!__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *j)))
          return false;
      return true;
    } else {
      for (; i != s && j != t; ++i, (void)++j)
        if (!__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *j)))
          return false;
      return i == s && j == t;
    }
  }
  template<input_range R, input_range U, class F = equal_to, class P = identity, class Q = identity>
  constexpr bool operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    if constexpr (sized_range<R> && sized_range<U>)
      if (ranges::distance(r) != ranges::distance(u))
        return false;
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};
struct __lexicographical_compare_fn {
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T, class F = less,
           class P = identity, class Q = identity>
  constexpr bool operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    for (; i != s && j != t; ++i, (void)++j) {
      if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *j)))
        return true;
      if (__detail::__invoke(f, __detail::__invoke(q, *j), __detail::__invoke(p, *i)))
        return false;
    }
    return i == s && j != t;
  }
  template<input_range R, input_range U, class F = less, class P = identity, class Q = identity>
  constexpr bool operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};
struct __search_fn {
  template<forward_iterator I, sentinel_for<I> S, forward_iterator J, sentinel_for<J> T, class F = equal_to,
           class P = identity, class Q = identity>
  constexpr subrange<I> operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    for (;; ++i) {
      I a = i;
      for (J b = j;; ++a, (void)++b) {
        if (b == t)
          return {i, a};
        if (a == s)
          return {a, a};
        if (!__detail::__invoke(f, __detail::__invoke(p, *a), __detail::__invoke(q, *b)))
          break;
      }
    }
  }
  template<forward_range R, forward_range U, class F = equal_to, class P = identity, class Q = identity>
  constexpr borrowed_subrange_t<R> operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                     __ac::move(p), __ac::move(q));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __search_n_fn {
  template<forward_iterator I, sentinel_for<I> S, class T, class F = equal_to, class P = identity>
  constexpr subrange<I> operator()(I i, S s, iter_difference_t<I> count, const T& v, F f = {}, P p = {}) const {
    if (count <= 0)
      return {i, i};
    for (; i != s; ++i) {
      I start = i;
      iter_difference_t<I> n = 0;
      while (__detail::__invoke(f, __detail::__invoke(p, *i), v)) {
        ++i;
        if (++n == count)
          return {start, i};
        if (i == s)
          return {i, i};
      }
    }
    return {i, i};
  }
  template<forward_range R, class T, class F = equal_to, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_subrange_t<R> operator()(R&& r, range_difference_t<R> count, const T& v, F f = {},
                                              P p = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), count, v, __ac::move(f), __ac::move(p));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __find_end_fn {
  template<forward_iterator I, sentinel_for<I> S, forward_iterator J, sentinel_for<J> T, class F = equal_to,
           class P = identity, class Q = identity>
  constexpr subrange<I> operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    I last = ranges::next(i, s);
    if (j == t)
      return {last, last};
    __detail::__binary<F, P, Q> same{f, p, q};
    subrange<I> found(last, last);
    for (;;) {
      auto m = __search_fn()(i, last, j, t, same);
      if (m.empty())
        return found;
      found = m;
      i = m.begin();
      ++i;
    }
  }
  template<forward_range R, forward_range U, class F = equal_to, class P = identity, class Q = identity>
  constexpr borrowed_subrange_t<R> operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                     __ac::move(p), __ac::move(q));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
inline namespace __cpo {
inline constexpr __all_of_fn all_of{};
inline constexpr __any_of_fn any_of{};
inline constexpr __none_of_fn none_of{};
inline constexpr __for_each_fn for_each{};
inline constexpr __for_each_n_fn for_each_n{};
inline constexpr __count_fn count{};
inline constexpr __count_if_fn count_if{};
inline constexpr __find_fn find{};
inline constexpr __find_if_fn find_if{};
inline constexpr __find_if_not_fn find_if_not{};
inline constexpr __find_first_of_fn find_first_of{};
inline constexpr __find_end_fn find_end{};
inline constexpr __adjacent_find_fn adjacent_find{};
inline constexpr __mismatch_fn mismatch{};
inline constexpr __equal_fn equal{};
inline constexpr __lexicographical_compare_fn lexicographical_compare{};
inline constexpr __search_fn search{};
inline constexpr __search_n_fn search_n{};
}
struct __is_permutation_fn {
  template<forward_iterator I, sentinel_for<I> S, forward_iterator J, sentinel_for<J> T, class F = equal_to,
           class P = identity, class Q = identity>
  constexpr bool operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    if constexpr (sized_sentinel_for<S, I> && sized_sentinel_for<T, J>)
      if (s - i != t - j)
        return false;
    auto m = ranges::mismatch(__ac::move(i), s, __ac::move(j), t, __detail::__binary<F, P, Q>{f, p, q});
    i = m.in1;
    j = m.in2;
    if (ranges::distance(i, s) != ranges::distance(j, t))
      return false;
    for (I k = i; k != s; ++k) {
      auto like = [&](auto&& x) { return bool(__detail::__invoke(f, __detail::__invoke(p, *k), x)); };
      if (ranges::any_of(i, k, like, p))
        continue;
      if (ranges::count_if(j, t, like, q) != ranges::count_if(k, s, like, p))
        return false;
    }
    return true;
  }
  template<forward_range R, forward_range U, class F = equal_to, class P = identity, class Q = identity>
  constexpr bool operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};

// Copying and changing
struct __copy_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O>
  constexpr copy_result<I, O> operator()(I i, S s, O o) const {
    if constexpr (__detail::__random_to<I, S>) {
      I last = i + (s - i);
      o = __ac::copy(i, last, __ac::move(o));
      return {__ac::move(last), __ac::move(o)};
    } else {
      for (; i != s; ++i, (void)++o)
        *o = *i;
      return {__ac::move(i), __ac::move(o)};
    }
  }
  template<input_range R, weakly_incrementable O>
  constexpr copy_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o));
  }
};
struct __copy_n_fn {
  template<input_iterator I, weakly_incrementable O>
  constexpr copy_n_result<I, O> operator()(I i, iter_difference_t<I> n, O o) const {
    if constexpr (random_access_iterator<I>) {
      if (n <= 0)
        return {__ac::move(i), __ac::move(o)};
      return __copy_fn()(i, i + n, __ac::move(o));
    } else {
      for (; n > 0; --n, (void)++i, (void)++o)
        *o = *i;
      return {__ac::move(i), __ac::move(o)};
    }
  }
};
struct __copy_if_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O, class F, class P = identity>
  constexpr copy_if_result<I, O> operator()(I i, S s, O o, F f, P p = {}) const {
    for (; i != s; ++i)
      if (__detail::__invoke(f, __detail::__invoke(p, *i))) {
        *o = *i;
        ++o;
      }
    return {__ac::move(i), __ac::move(o)};
  }
  template<input_range R, weakly_incrementable O, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr copy_if_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o), __ac::move(f), __ac::move(p));
  }
};
struct __copy_backward_fn {
  template<bidirectional_iterator I, sentinel_for<I> S, bidirectional_iterator O>
  constexpr copy_backward_result<I, O> operator()(I i, S s, O o) const {
    I last = ranges::next(i, s);
    o = __ac::copy_backward(i, last, __ac::move(o));
    return {__ac::move(last), __ac::move(o)};
  }
  template<bidirectional_range R, bidirectional_iterator O>
  constexpr copy_backward_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o));
  }
};
struct __move_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O>
  constexpr move_result<I, O> operator()(I i, S s, O o) const {
    if constexpr (__detail::__random_to<I, S> && is_trivially_copyable_v<iter_value_t<I>>) {
      I last = i + (s - i);
      o = __ac::move(i, last, __ac::move(o));
      return {__ac::move(last), __ac::move(o)};
    } else {
      for (; i != s; ++i, (void)++o)
        *o = ranges::iter_move(i);
      return {__ac::move(i), __ac::move(o)};
    }
  }
  template<input_range R, weakly_incrementable O>
  constexpr move_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o));
  }
};
struct __move_backward_fn {
  template<bidirectional_iterator I, sentinel_for<I> S, bidirectional_iterator O>
  constexpr move_backward_result<I, O> operator()(I i, S s, O o) const {
    I last = ranges::next(i, s);
    for (I k = last; i != k;)
      *--o = ranges::iter_move(--k);
    return {__ac::move(last), __ac::move(o)};
  }
  template<bidirectional_range R, bidirectional_iterator O>
  constexpr move_backward_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o));
  }
};
struct __fill_n_fn {
  template<class T, output_iterator<const T&> O>
  constexpr O operator()(O o, iter_difference_t<O> n, const T& v) const {
    if constexpr (random_access_iterator<O>) {
      return __ac::fill_n(__ac::move(o), n, v);
    } else {
      for (; n > 0; --n, (void)++o)
        *o = v;
      return o;
    }
  }
};
struct __fill_fn {
  template<class T, output_iterator<const T&> O, sentinel_for<O> S>
  constexpr O operator()(O o, S s, const T& v) const {
    if constexpr (__detail::__random_to<O, S>) {
      return __ac::fill_n(o, s - o, v);
    } else {
      for (; o != s; ++o)
        *o = v;
      return o;
    }
  }
  template<class T, output_range<const T&> R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, const T& v) const {
    return (*this)(ranges::begin(r), ranges::end(r), v);
  }
};
struct __generate_fn {
  template<input_or_output_iterator O, sentinel_for<O> S, class F> constexpr O operator()(O o, S s, F f) const {
    for (; o != s; ++o)
      *o = __detail::__invoke(f);
    return o;
  }
  template<range R, class F> constexpr borrowed_iterator_t<R> operator()(R&& r, F f) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f));
  }
};
struct __generate_n_fn {
  template<input_or_output_iterator O, class F> constexpr O operator()(O o, iter_difference_t<O> n, F f) const {
    for (; n > 0; --n, (void)++o)
      *o = __detail::__invoke(f);
    return o;
  }
};
struct __transform_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O, class F, class P = identity>
  constexpr unary_transform_result<I, O> operator()(I i, S s, O o, F f, P p = {}) const {
    for (; i != s; ++i, (void)++o)
      *o = __detail::__invoke(f, __detail::__invoke(p, *i));
    return {__ac::move(i), __ac::move(o)};
  }
  template<input_range R, weakly_incrementable O, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr unary_transform_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o), __ac::move(f), __ac::move(p));
  }
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T, weakly_incrementable O,
           class F, class P = identity, class Q = identity>
  constexpr binary_transform_result<I, J, O> operator()(I i, S s, J j, T t, O o, F f, P p = {}, Q q = {}) const {
    for (; i != s && j != t; ++i, (void)++j, (void)++o)
      *o = __detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *j));
    return {__ac::move(i), __ac::move(j), __ac::move(o)};
  }
  template<input_range R, input_range U, weakly_incrementable O, class F, class P = identity, class Q = identity>
  constexpr binary_transform_result<borrowed_iterator_t<R>, borrowed_iterator_t<U>, O>
  operator()(R&& r, U&& u, O o, F f, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(o),
                   __ac::move(f), __ac::move(p), __ac::move(q));
  }
};
struct __replace_if_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class T, class P = identity>
  constexpr I operator()(I i, S s, F f, const T& v, P p = {}) const {
    for (; i != s; ++i)
      if (__detail::__invoke(f, __detail::__invoke(p, *i)))
        *i = v;
    return i;
  }
  template<input_range R, class F, class T, class P = identity> requires __detail::__tests<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f, const T& v, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), v, __ac::move(p));
  }
};
struct __replace_fn {
  template<input_iterator I, sentinel_for<I> S, class T, class U, class P = identity>
  constexpr I operator()(I i, S s, const T& old, const U& v, P p = {}) const {
    for (; i != s; ++i)
      if (__detail::__invoke(p, *i) == old)
        *i = v;
    return i;
  }
  template<input_range R, class T, class U, class P = identity> requires __detail::__projects<P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, const T& old, const U& v, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), old, v, __ac::move(p));
  }
};
struct __replace_copy_if_fn {
  template<input_iterator I, sentinel_for<I> S, input_or_output_iterator O, class F, class T, class P = identity>
  constexpr replace_copy_if_result<I, O> operator()(I i, S s, O o, F f, const T& v, P p = {}) const {
    for (; i != s; ++i, (void)++o) {
      if (__detail::__invoke(f, __detail::__invoke(p, *i)))
        *o = v;
      else
        *o = *i;
    }
    return {__ac::move(i), __ac::move(o)};
  }
  template<input_range R, input_or_output_iterator O, class F, class T, class P = identity> requires __detail::__tests<F, P, R>
  constexpr replace_copy_if_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o, F f, const T& v,
                                                                         P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o), __ac::move(f), v, __ac::move(p));
  }
};
struct __replace_copy_fn {
  template<input_iterator I, sentinel_for<I> S, input_or_output_iterator O, class T, class U, class P = identity>
  constexpr replace_copy_result<I, O> operator()(I i, S s, O o, const T& old, const U& v, P p = {}) const {
    return __replace_copy_if_fn()(__ac::move(i), __ac::move(s), __ac::move(o),
                                  [&](auto&& x) { return bool(x == old); }, v, __ac::move(p));
  }
  template<input_range R, input_or_output_iterator O, class T, class U, class P = identity> requires __detail::__projects<P, R>
  constexpr replace_copy_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o, const T& old, const U& v,
                                                                      P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o), old, v, __ac::move(p));
  }
};
struct __remove_if_fn {
  template<forward_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr subrange<I> operator()(I i, S s, F f, P p = {}) const {
    i = ranges::find_if(__ac::move(i), s, __detail::__unary<F, P>{f, p});
    if (i == s)
      return {i, i};
    I to = i;
    while (++i != s)
      if (!__detail::__invoke(f, __detail::__invoke(p, *i))) {
        *to = ranges::iter_move(i);
        ++to;
      }
    return {to, i};
  }
  template<forward_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr borrowed_subrange_t<R> operator()(R&& r, F f, P p = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __remove_fn {
  template<forward_iterator I, sentinel_for<I> S, class T, class P = identity>
  constexpr subrange<I> operator()(I i, S s, const T& v, P p = {}) const {
    return __remove_if_fn()(__ac::move(i), s, [&](auto&& x) { return bool(x == v); }, __ac::move(p));
  }
  template<forward_range R, class T, class P = identity> requires __detail::__projects<P, R>
  constexpr borrowed_subrange_t<R> operator()(R&& r, const T& v, P p = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), v, __ac::move(p));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __remove_copy_if_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O, class F, class P = identity>
  constexpr remove_copy_if_result<I, O> operator()(I i, S s, O o, F f, P p = {}) const {
    for (; i != s; ++i)
      if (!__detail::__invoke(f, __detail::__invoke(p, *i))) {
        *o = *i;
        ++o;
      }
    return {__ac::move(i), __ac::move(o)};
  }
  template<input_range R, weakly_incrementable O, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr remove_copy_if_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o), __ac::move(f), __ac::move(p));
  }
};
struct __remove_copy_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O, class T, class P = identity>
  constexpr remove_copy_result<I, O> operator()(I i, S s, O o, const T& v, P p = {}) const {
    return __remove_copy_if_fn()(__ac::move(i), __ac::move(s), __ac::move(o),
                                 [&](auto&& x) { return bool(x == v); }, __ac::move(p));
  }
  template<input_range R, weakly_incrementable O, class T, class P = identity> requires __detail::__projects<P, R>
  constexpr remove_copy_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o, const T& v, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o), v, __ac::move(p));
  }
};
struct __unique_fn {
  template<forward_iterator I, sentinel_for<I> S, class F = equal_to, class P = identity>
  constexpr subrange<I> operator()(I i, S s, F f = {}, P p = {}) const {
    i = ranges::adjacent_find(__ac::move(i), s, __detail::__order(f, p));
    if (i == s)
      return {i, i};
    I to = i;
    for (++i; ++i != s;)
      if (!__detail::__invoke(f, __detail::__invoke(p, *to), __detail::__invoke(p, *i)))
        *++to = ranges::iter_move(i);
    return {++to, i};
  }
  template<forward_range R, class F = equal_to, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_subrange_t<R> operator()(R&& r, F f = {}, P p = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __unique_copy_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O, class F = equal_to, class P = identity>
  constexpr unique_copy_result<I, O> operator()(I i, S s, O o, F f = {}, P p = {}) const {
    if (i == s)
      return {__ac::move(i), __ac::move(o)};
    iter_value_t<I> v(*i);
    *o = v;
    ++o;
    while (++i != s)
      if (!__detail::__invoke(f, __detail::__invoke(p, v), __detail::__invoke(p, *i))) {
        v = *i;
        *o = v;
        ++o;
      }
    return {__ac::move(i), __ac::move(o)};
  }
  template<input_range R, weakly_incrementable O, class F = equal_to, class P = identity> requires __detail::__compares<F, P, R>
  constexpr unique_copy_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o), __ac::move(f), __ac::move(p));
  }
};
struct __swap_ranges_fn {
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T>
  constexpr swap_ranges_result<I, J> operator()(I i, S s, J j, T t) const {
    for (; i != s && j != t; ++i, (void)++j)
      ranges::iter_swap(i, j);
    return {__ac::move(i), __ac::move(j)};
  }
  template<input_range R, input_range U>
  constexpr swap_ranges_result<borrowed_iterator_t<R>, borrowed_iterator_t<U>> operator()(R&& r, U&& u) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u));
  }
};
struct __reverse_fn {
  template<bidirectional_iterator I, sentinel_for<I> S> constexpr I operator()(I i, S s) const {
    I last = ranges::next(i, s);
    if constexpr (random_access_iterator<I>) {
      if (i != last)
        for (I k = last - 1; i < k; ++i, (void)--k)
          ranges::iter_swap(i, k);
    } else {
      for (I k = last; i != k && i != --k; ++i)
        ranges::iter_swap(i, k);
    }
    return last;
  }
  template<bidirectional_range R> constexpr borrowed_iterator_t<R> operator()(R&& r) const {
    return (*this)(ranges::begin(r), ranges::end(r));
  }
};
struct __reverse_copy_fn {
  template<bidirectional_iterator I, sentinel_for<I> S, weakly_incrementable O>
  constexpr reverse_copy_result<I, O> operator()(I i, S s, O o) const {
    I last = ranges::next(i, s);
    for (I k = last; i != k; ++o)
      *o = *--k;
    return {__ac::move(last), __ac::move(o)};
  }
  template<bidirectional_range R, weakly_incrementable O>
  constexpr reverse_copy_result<borrowed_iterator_t<R>, O> operator()(R&& r, O o) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o));
  }
};
struct __rotate_fn {
  template<permutable I, sentinel_for<I> S> constexpr subrange<I> operator()(I i, I middle, S s) const {
    I last = ranges::next(middle, s);
    return {__ac::rotate(i, middle, last), last};
  }
  template<forward_range R> constexpr borrowed_subrange_t<R> operator()(R&& r, iterator_t<R> middle) const {
    auto m = (*this)(ranges::begin(r), __ac::move(middle), ranges::end(r));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __rotate_copy_fn {
  template<forward_iterator I, sentinel_for<I> S, weakly_incrementable O>
  constexpr rotate_copy_result<I, O> operator()(I i, I middle, S s, O o) const {
    auto a = __copy_fn()(middle, s, __ac::move(o));
    auto b = __copy_fn()(__ac::move(i), __ac::move(middle), __ac::move(a.out));
    return {__ac::move(a.in), __ac::move(b.out)};
  }
  template<forward_range R, weakly_incrementable O>
  constexpr rotate_copy_result<borrowed_iterator_t<R>, O> operator()(R&& r, iterator_t<R> middle, O o) const {
    return (*this)(ranges::begin(r), __ac::move(middle), ranges::end(r), __ac::move(o));
  }
};
struct __shuffle_fn {
  template<random_access_iterator I, sentinel_for<I> S, class G> I operator()(I i, S s, G&& g) const {
    I last = ranges::next(i, s);
    __ac::shuffle(i, last, g);
    return last;
  }
  template<random_access_range R, class G> borrowed_iterator_t<R> operator()(R&& r, G&& g) const {
    return (*this)(ranges::begin(r), ranges::end(r), g);
  }
};
struct __sample_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O, class G>
  O operator()(I i, S s, O o, iter_difference_t<I> n, G&& g) const {
    if constexpr (same_as<I, S>) {
      return __ac::sample(i, s, o, n, g);
    } else {
      I last = ranges::next(i, s);
      return __ac::sample(i, last, o, n, g);
    }
  }
  template<input_range R, weakly_incrementable O, class G>
  O operator()(R&& r, O o, range_difference_t<R> n, G&& g) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(o), n, g);
  }
};
inline namespace __cpo {
inline constexpr __is_permutation_fn is_permutation{};
inline constexpr __copy_fn copy{};
inline constexpr __copy_n_fn copy_n{};
inline constexpr __copy_if_fn copy_if{};
inline constexpr __copy_backward_fn copy_backward{};
inline constexpr __move_fn move{};
inline constexpr __move_backward_fn move_backward{};
inline constexpr __fill_fn fill{};
inline constexpr __fill_n_fn fill_n{};
inline constexpr __generate_fn generate{};
inline constexpr __generate_n_fn generate_n{};
inline constexpr __transform_fn transform{};
inline constexpr __replace_fn replace{};
inline constexpr __replace_if_fn replace_if{};
inline constexpr __replace_copy_fn replace_copy{};
inline constexpr __replace_copy_if_fn replace_copy_if{};
inline constexpr __remove_fn remove{};
inline constexpr __remove_if_fn remove_if{};
inline constexpr __remove_copy_fn remove_copy{};
inline constexpr __remove_copy_if_fn remove_copy_if{};
inline constexpr __unique_fn unique{};
inline constexpr __unique_copy_fn unique_copy{};
inline constexpr __swap_ranges_fn swap_ranges{};
inline constexpr __reverse_fn reverse{};
inline constexpr __reverse_copy_fn reverse_copy{};
inline constexpr __rotate_fn rotate{};
inline constexpr __rotate_copy_fn rotate_copy{};
inline constexpr __shuffle_fn shuffle{};
inline constexpr __sample_fn sample{};
}

// Partitions
struct __is_partitioned_fn {
  template<input_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr bool operator()(I i, S s, F f, P p = {}) const {
    while (i != s && __detail::__invoke(f, __detail::__invoke(p, *i)))
      ++i;
    for (; i != s; ++i)
      if (__detail::__invoke(f, __detail::__invoke(p, *i)))
        return false;
    return true;
  }
  template<input_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr bool operator()(R&& r, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __partition_fn {
  template<permutable I, sentinel_for<I> S, class F, class P = identity>
  constexpr subrange<I> operator()(I i, S s, F f, P p = {}) const {
    i = ranges::find_if_not(__ac::move(i), s, __detail::__unary<F, P>{f, p});
    if (i == s)
      return {i, i};
    I k = i;
    while (++k != s)
      if (__detail::__invoke(f, __detail::__invoke(p, *k))) {
        ranges::iter_swap(i, k);
        ++i;
      }
    return {__ac::move(i), __ac::move(k)};
  }
  template<forward_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr borrowed_subrange_t<R> operator()(R&& r, F f, P p = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __stable_partition_fn {
  template<bidirectional_iterator I, sentinel_for<I> S, class F, class P = identity>
  subrange<I> operator()(I i, S s, F f, P p = {}) const {
    I last = ranges::next(i, s);
    return {__ac::stable_partition(i, last, __detail::__unary<F, P>{f, p}), last};
  }
  template<bidirectional_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  borrowed_subrange_t<R> operator()(R&& r, F f, P p = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __partition_copy_fn {
  template<input_iterator I, sentinel_for<I> S, weakly_incrementable O, weakly_incrementable Q, class F,
           class P = identity>
  constexpr partition_copy_result<I, O, Q> operator()(I i, S s, O yes, Q no, F f, P p = {}) const {
    for (; i != s; ++i)
      if (__detail::__invoke(f, __detail::__invoke(p, *i))) {
        *yes = *i;
        ++yes;
      } else {
        *no = *i;
        ++no;
      }
    return {__ac::move(i), __ac::move(yes), __ac::move(no)};
  }
  template<input_range R, weakly_incrementable O, weakly_incrementable Q, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr partition_copy_result<borrowed_iterator_t<R>, O, Q> operator()(R&& r, O yes, Q no, F f,
                                                                           P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(yes), __ac::move(no), __ac::move(f),
                   __ac::move(p));
  }
};
struct __partition_point_fn {
  template<forward_iterator I, sentinel_for<I> S, class F, class P = identity>
  constexpr I operator()(I i, S s, F f, P p = {}) const {
    for (iter_difference_t<I> n = ranges::distance(i, s); n > 0;) {
      iter_difference_t<I> half = n / 2;
      I m = ranges::next(i, half);
      if (__detail::__invoke(f, __detail::__invoke(p, *m))) {
        i = ++m;
        n -= half + 1;
      } else {
        n = half;
      }
    }
    return i;
  }
  template<forward_range R, class F, class P = identity> requires __detail::__tests<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};

// Binary search
struct __lower_bound_fn {
  template<forward_iterator I, sentinel_for<I> S, class T, class F = less, class P = identity>
  constexpr I operator()(I i, S s, const T& v, F f = {}, P p = {}) const {
    return __partition_point_fn()(__ac::move(i), s, [&](auto&& x) {
      return bool(__detail::__invoke(f, __detail::__invoke(p, static_cast<decltype(x)&&>(x)), v));
    });
  }
  template<forward_range R, class T, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, const T& v, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), v, __ac::move(f), __ac::move(p));
  }
};
struct __upper_bound_fn {
  template<forward_iterator I, sentinel_for<I> S, class T, class F = less, class P = identity>
  constexpr I operator()(I i, S s, const T& v, F f = {}, P p = {}) const {
    return __partition_point_fn()(__ac::move(i), s, [&](auto&& x) {
      return !__detail::__invoke(f, v, __detail::__invoke(p, static_cast<decltype(x)&&>(x)));
    });
  }
  template<forward_range R, class T, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, const T& v, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), v, __ac::move(f), __ac::move(p));
  }
};
struct __equal_range_fn {
  template<forward_iterator I, sentinel_for<I> S, class T, class F = less, class P = identity>
  constexpr subrange<I> operator()(I i, S s, const T& v, F f = {}, P p = {}) const {
    I low = __lower_bound_fn()(__ac::move(i), s, v, __ac::ref(f), __ac::ref(p));
    return {low, __upper_bound_fn()(low, s, v, __ac::ref(f), __ac::ref(p))};
  }
  template<forward_range R, class T, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_subrange_t<R> operator()(R&& r, const T& v, F f = {}, P p = {}) const {
    auto m = (*this)(ranges::begin(r), ranges::end(r), v, __ac::move(f), __ac::move(p));
    return __detail::__sub<R>(m.begin(), m.end());
  }
};
struct __binary_search_fn {
  template<forward_iterator I, sentinel_for<I> S, class T, class F = less, class P = identity>
  constexpr bool operator()(I i, S s, const T& v, F f = {}, P p = {}) const {
    i = __lower_bound_fn()(__ac::move(i), s, v, __ac::ref(f), __ac::ref(p));
    return i != s && !__detail::__invoke(f, v, __detail::__invoke(p, *i));
  }
  template<forward_range R, class T, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr bool operator()(R&& r, const T& v, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), v, __ac::move(f), __ac::move(p));
  }
};
inline namespace __cpo {
inline constexpr __is_partitioned_fn is_partitioned{};
inline constexpr __partition_fn partition{};
inline constexpr __stable_partition_fn stable_partition{};
inline constexpr __partition_copy_fn partition_copy{};
inline constexpr __partition_point_fn partition_point{};
inline constexpr __lower_bound_fn lower_bound{};
inline constexpr __upper_bound_fn upper_bound{};
inline constexpr __equal_range_fn equal_range{};
inline constexpr __binary_search_fn binary_search{};
}

// Sorting and heaps: an algorithm of std does the work.
#define __AC_SORTING(name, spec)                                                                  \
  struct __##name##_fn {                                                                          \
    template<random_access_iterator I, sentinel_for<I> S, class F = less, class P = identity>     \
    spec I operator()(I i, S s, F f = {}, P p = {}) const {                                       \
      I last = ranges::next(i, s);                                                                \
      __ac::name(__ac::move(i), last, __detail::__order(f, p));                                   \
      return last;                                                                                \
    }                                                                                             \
    template<random_access_range R, class F = less, class P = identity>   requires __detail::__compares<F, P, R> \
    spec borrowed_iterator_t<R> operator()(R&& r, F f = {}, P p = {}) const {                     \
      return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));             \
    }                                                                                             \
  };                                                                                              \
  inline namespace __cpo { inline constexpr __##name##_fn name{}; }
__AC_SORTING(sort, constexpr)
__AC_SORTING(stable_sort, )
__AC_SORTING(make_heap, constexpr)
__AC_SORTING(push_heap, constexpr)
__AC_SORTING(pop_heap, constexpr)
__AC_SORTING(sort_heap, constexpr)
#undef __AC_SORTING
#define __AC_SORTING(name, spec, iterator, range)                                                 \
  struct __##name##_fn {                                                                          \
    template<iterator I, sentinel_for<I> S, class F = less, class P = identity>                   \
    spec I operator()(I i, I middle, S s, F f = {}, P p = {}) const {                             \
      I last = ranges::next(middle, s);                                                           \
      __ac::name(__ac::move(i), __ac::move(middle), last, __detail::__order(f, p));               \
      return last;                                                                                \
    }                                                                                             \
    template<range R, class F = less, class P = identity>   requires __detail::__compares<F, P, R> \
    spec borrowed_iterator_t<R> operator()(R&& r, iterator_t<R> middle, F f = {}, P p = {}) const { \
      return (*this)(ranges::begin(r), __ac::move(middle), ranges::end(r), __ac::move(f),         \
                     __ac::move(p));                                                              \
    }                                                                                             \
  };                                                                                              \
  inline namespace __cpo { inline constexpr __##name##_fn name{}; }
__AC_SORTING(partial_sort, constexpr, random_access_iterator, random_access_range)
__AC_SORTING(nth_element, constexpr, random_access_iterator, random_access_range)
__AC_SORTING(inplace_merge, , bidirectional_iterator, bidirectional_range)
#undef __AC_SORTING
struct __is_heap_until_fn {
  template<random_access_iterator I, sentinel_for<I> S, class F = less, class P = identity>
  constexpr I operator()(I i, S s, F f = {}, P p = {}) const {
    return __ac::is_heap_until(i, ranges::next(i, s), __detail::__order(f, p));
  }
  template<random_access_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __is_heap_fn {
  template<random_access_iterator I, sentinel_for<I> S, class F = less, class P = identity>
  constexpr bool operator()(I i, S s, F f = {}, P p = {}) const {
    return __is_heap_until_fn()(i, s, __ac::move(f), __ac::move(p)) == s;
  }
  template<random_access_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr bool operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __is_sorted_until_fn {
  template<forward_iterator I, sentinel_for<I> S, class F = less, class P = identity>
  constexpr I operator()(I i, S s, F f = {}, P p = {}) const {
    if (i == s)
      return i;
    for (I n = i; ++n != s; i = n)
      if (__detail::__invoke(f, __detail::__invoke(p, *n), __detail::__invoke(p, *i)))
        return n;
    return ++i;
  }
  template<forward_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __is_sorted_fn {
  template<forward_iterator I, sentinel_for<I> S, class F = less, class P = identity>
  constexpr bool operator()(I i, S s, F f = {}, P p = {}) const {
    return __is_sorted_until_fn()(__ac::move(i), s, __ac::move(f), __ac::move(p)) == s;
  }
  template<forward_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr bool operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __partial_sort_copy_fn {
  template<input_iterator I, sentinel_for<I> S, random_access_iterator O, sentinel_for<O> T, class F = less,
           class P = identity, class Q = identity>
  constexpr partial_sort_copy_result<I, O> operator()(I i, S s, O o, T t, F f = {}, P p = {}, Q q = {}) const {
    O last = o;
    for (; i != s && last != t; ++i, (void)++last)
      *last = *i;
    auto order = __detail::__order(f, q);
    __ac::make_heap(o, last, order);
    if (o != last)
      for (; i != s; ++i)
        if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *o))) {
          __ac::pop_heap(o, last, order);
          *(last - 1) = *i;
          __ac::push_heap(o, last, order);
        }
    i = ranges::next(__ac::move(i), s);
    __ac::sort_heap(o, last, order);
    return {__ac::move(i), __ac::move(last)};
  }
  template<input_range R, random_access_range O, class F = less, class P = identity, class Q = identity>
  constexpr partial_sort_copy_result<borrowed_iterator_t<R>, borrowed_iterator_t<O>>
  operator()(R&& r, O&& o, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(o), ranges::end(o), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};

// Sorted ranges
struct __merge_fn {
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T, weakly_incrementable O,
           class F = less, class P = identity, class Q = identity>
  constexpr merge_result<I, J, O> operator()(I i, S s, J j, T t, O o, F f = {}, P p = {}, Q q = {}) const {
    for (; i != s && j != t; ++o)
      if (__detail::__invoke(f, __detail::__invoke(q, *j), __detail::__invoke(p, *i))) {
        *o = *j;
        ++j;
      } else {
        *o = *i;
        ++i;
      }
    auto a = ranges::copy(__ac::move(i), s, __ac::move(o));
    auto b = ranges::copy(__ac::move(j), t, __ac::move(a.out));
    return {__ac::move(a.in), __ac::move(b.in), __ac::move(b.out)};
  }
  template<input_range R, input_range U, weakly_incrementable O, class F = less, class P = identity,
           class Q = identity>
  constexpr merge_result<borrowed_iterator_t<R>, borrowed_iterator_t<U>, O>
  operator()(R&& r, U&& u, O o, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(o),
                   __ac::move(f), __ac::move(p), __ac::move(q));
  }
};
struct __includes_fn {
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T, class F = less,
           class P = identity, class Q = identity>
  constexpr bool operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    while (j != t) {
      if (i == s || __detail::__invoke(f, __detail::__invoke(q, *j), __detail::__invoke(p, *i)))
        return false;
      if (!__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *j)))
        ++j;
      ++i;
    }
    return true;
  }
  template<input_range R, input_range U, class F = less, class P = identity, class Q = identity>
  constexpr bool operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};
// What goes to o of the elements that only the first range has, only the
// second, and both.
template<bool First, bool Second, bool Both>
struct __set_fn {
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T, weakly_incrementable O,
           class F = less, class P = identity, class Q = identity>
  constexpr auto operator()(I i, S s, J j, T t, O o, F f = {}, P p = {}, Q q = {}) const {
    while (i != s && j != t) {
      if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(q, *j))) {
        if constexpr (First) {
          *o = *i;
          ++o;
        }
        ++i;
      } else if (__detail::__invoke(f, __detail::__invoke(q, *j), __detail::__invoke(p, *i))) {
        if constexpr (Second) {
          *o = *j;
          ++o;
        }
        ++j;
      } else {
        if constexpr (Both) {
          *o = *i;
          ++o;
        }
        ++i;
        ++j;
      }
    }
    if constexpr (First) {
      auto a = ranges::copy(__ac::move(i), s, __ac::move(o));
      i = __ac::move(a.in);
      o = __ac::move(a.out);
    }
    if constexpr (Second) {
      auto b = ranges::copy(__ac::move(j), t, __ac::move(o));
      j = __ac::move(b.in);
      o = __ac::move(b.out);
    }
    if constexpr (First && !Second && !Both)
      return set_difference_result<I, O>{__ac::move(i), __ac::move(o)};
    else if constexpr (!First)
      return set_intersection_result<I, J, O>{ranges::next(__ac::move(i), s), ranges::next(__ac::move(j), t),
                                              __ac::move(o)};
    else
      return set_union_result<I, J, O>{__ac::move(i), __ac::move(j), __ac::move(o)};
  }
  template<input_range R, input_range U, weakly_incrementable O, class F = less, class P = identity,
           class Q = identity>
  constexpr auto operator()(R&& r, U&& u, O o, F f = {}, P p = {}, Q q = {}) const {
    using I = borrowed_iterator_t<R>;
    using J = borrowed_iterator_t<U>;
    using Result = conditional_t<First && !Second && !Both, set_difference_result<I, O>, set_union_result<I, J, O>>;
    return Result((*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(o),
                          __ac::move(f), __ac::move(p), __ac::move(q)));
  }
};

// The least and the greatest
struct __max_element_fn {
  template<forward_iterator I, sentinel_for<I> S, class F = less, class P = identity>
  constexpr I operator()(I i, S s, F f = {}, P p = {}) const {
    if (i == s)
      return i;
    I best = i;
    while (++i != s)
      if (__detail::__invoke(f, __detail::__invoke(p, *best), __detail::__invoke(p, *i)))
        best = i;
    return best;
  }
  template<forward_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __min_element_fn {
  template<forward_iterator I, sentinel_for<I> S, class F = less, class P = identity>
  constexpr I operator()(I i, S s, F f = {}, P p = {}) const {
    if (i == s)
      return i;
    I best = i;
    while (++i != s)
      if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(p, *best)))
        best = i;
    return best;
  }
  template<forward_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr borrowed_iterator_t<R> operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __minmax_element_fn {
  template<forward_iterator I, sentinel_for<I> S, class F = less, class P = identity>
  constexpr minmax_element_result<I> operator()(I i, S s, F f = {}, P p = {}) const {
    minmax_element_result<I> m{i, i};
    if (i != s)
      while (++i != s) {
        if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(p, *m.min)))
          m.min = i;
        if (!__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(p, *m.max)))
          m.max = i;
      }
    return m;
  }
  template<forward_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr minmax_element_result<borrowed_iterator_t<R>> operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
struct __min_fn {
  template<class T, class F = less, class P = identity>
  constexpr const T& operator()(const T& a, const T& b, F f = {}, P p = {}) const {
    return __detail::__invoke(f, __detail::__invoke(p, b), __detail::__invoke(p, a)) ? b : a;
  }
  template<input_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr range_value_t<R> operator()(R&& r, F f = {}, P p = {}) const {
    auto i = ranges::begin(r);
    auto s = ranges::end(r);
    range_value_t<R> best(*i);
    while (++i != s)
      if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(p, best)))
        best = *i;
    return best;
  }
  template<copyable T, class F = less, class P = identity>
  constexpr T operator()(initializer_list<T> l, F f = {}, P p = {}) const {
    return *__min_element_fn()(l.begin(), l.end(), __ac::move(f), __ac::move(p));
  }
};
struct __max_fn {
  template<class T, class F = less, class P = identity>
  constexpr const T& operator()(const T& a, const T& b, F f = {}, P p = {}) const {
    return __detail::__invoke(f, __detail::__invoke(p, a), __detail::__invoke(p, b)) ? b : a;
  }
  template<input_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr range_value_t<R> operator()(R&& r, F f = {}, P p = {}) const {
    auto i = ranges::begin(r);
    auto s = ranges::end(r);
    range_value_t<R> best(*i);
    while (++i != s)
      if (__detail::__invoke(f, __detail::__invoke(p, best), __detail::__invoke(p, *i)))
        best = *i;
    return best;
  }
  template<copyable T, class F = less, class P = identity>
  constexpr T operator()(initializer_list<T> l, F f = {}, P p = {}) const {
    return *__max_element_fn()(l.begin(), l.end(), __ac::move(f), __ac::move(p));
  }
};
struct __minmax_fn {
  template<class T, class F = less, class P = identity>
  constexpr minmax_result<const T&> operator()(const T& a, const T& b, F f = {}, P p = {}) const {
    if (__detail::__invoke(f, __detail::__invoke(p, b), __detail::__invoke(p, a)))
      return {b, a};
    return {a, b};
  }
  template<input_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr minmax_result<range_value_t<R>> operator()(R&& r, F f = {}, P p = {}) const {
    auto i = ranges::begin(r);
    auto s = ranges::end(r);
    range_value_t<R> first(*i);
    minmax_result<range_value_t<R>> m{first, __ac::move(first)};
    while (++i != s) {
      if (__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(p, m.min)))
        m.min = *i;
      if (!__detail::__invoke(f, __detail::__invoke(p, *i), __detail::__invoke(p, m.max)))
        m.max = *i;
    }
    return m;
  }
  template<copyable T, class F = less, class P = identity>
  constexpr minmax_result<T> operator()(initializer_list<T> l, F f = {}, P p = {}) const {
    auto m = __minmax_element_fn()(l.begin(), l.end(), __ac::move(f), __ac::move(p));
    return {*m.min, *m.max};
  }
};
struct __clamp_fn {
  template<class T, class F = less, class P = identity>
  constexpr const T& operator()(const T& v, const T& lo, const T& hi, F f = {}, P p = {}) const {
    if (__detail::__invoke(f, __detail::__invoke(p, v), __detail::__invoke(p, lo)))
      return lo;
    return __detail::__invoke(f, __detail::__invoke(p, hi), __detail::__invoke(p, v)) ? hi : v;
  }
};
template<bool Next>
struct __permutation_fn {
  template<bidirectional_iterator I, sentinel_for<I> S, class F = less, class P = identity>
  constexpr in_found_result<I> operator()(I i, S s, F f = {}, P p = {}) const {
    I last = ranges::next(i, s);
    bool found;
    if constexpr (Next) found = __ac::next_permutation(i, last, __detail::__order(f, p));
    else found = __ac::prev_permutation(i, last, __detail::__order(f, p));
    return {__ac::move(last), found};
  }
  template<bidirectional_range R, class F = less, class P = identity> requires __detail::__compares<F, P, R>
  constexpr in_found_result<borrowed_iterator_t<R>> operator()(R&& r, F f = {}, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(f), __ac::move(p));
  }
};
inline namespace __cpo {
inline constexpr __is_heap_until_fn is_heap_until{};
inline constexpr __is_heap_fn is_heap{};
inline constexpr __is_sorted_until_fn is_sorted_until{};
inline constexpr __is_sorted_fn is_sorted{};
inline constexpr __partial_sort_copy_fn partial_sort_copy{};
inline constexpr __merge_fn merge{};
inline constexpr __includes_fn includes{};
inline constexpr __set_fn<true, true, true> set_union{};
inline constexpr __set_fn<false, false, true> set_intersection{};
inline constexpr __set_fn<true, false, false> set_difference{};
inline constexpr __set_fn<true, true, false> set_symmetric_difference{};
inline constexpr __max_element_fn max_element{};
inline constexpr __min_element_fn min_element{};
inline constexpr __minmax_element_fn minmax_element{};
inline constexpr __max_fn max{};
inline constexpr __min_fn min{};
inline constexpr __minmax_fn minmax{};
inline constexpr __clamp_fn clamp{};
inline constexpr __permutation_fn<true> next_permutation{};
inline constexpr __permutation_fn<false> prev_permutation{};
}

#if __cplusplus > 202002L
struct __contains_fn {
  template<input_iterator I, sentinel_for<I> S, class T, class P = identity>
  constexpr bool operator()(I i, S s, const T& v, P p = {}) const {
    return ranges::find(__ac::move(i), s, v, __ac::move(p)) != s;
  }
  template<input_range R, class T, class P = identity> requires __detail::__projects<P, R>
  constexpr bool operator()(R&& r, const T& v, P p = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), v, __ac::move(p));
  }
};
struct __starts_with_fn {
  template<input_iterator I, sentinel_for<I> S, input_iterator J, sentinel_for<J> T, class F = equal_to,
           class P = identity, class Q = identity>
  constexpr bool operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    return ranges::mismatch(__ac::move(i), s, __ac::move(j), t, __ac::move(f), __ac::move(p), __ac::move(q)).in2 == t;
  }
  template<input_range R, input_range U, class F = equal_to, class P = identity, class Q = identity>
  constexpr bool operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};
struct __ends_with_fn {
  template<forward_iterator I, sentinel_for<I> S, forward_iterator J, sentinel_for<J> T, class F = equal_to,
           class P = identity, class Q = identity>
  constexpr bool operator()(I i, S s, J j, T t, F f = {}, P p = {}, Q q = {}) const {
    auto n = ranges::distance(i, s), m = ranges::distance(j, t);
    if (n < m)
      return false;
    return ranges::equal(ranges::next(__ac::move(i), n - m), s, __ac::move(j), t, __ac::move(f), __ac::move(p),
                         __ac::move(q));
  }
  template<forward_range R, forward_range U, class F = equal_to, class P = identity, class Q = identity>
  constexpr bool operator()(R&& r, U&& u, F f = {}, P p = {}, Q q = {}) const {
    return (*this)(ranges::begin(r), ranges::end(r), ranges::begin(u), ranges::end(u), __ac::move(f),
                   __ac::move(p), __ac::move(q));
  }
};
struct __fold_left_fn {
  template<input_iterator I, sentinel_for<I> S, class T, class F> constexpr auto operator()(I i, S s, T v, F f) const {
    using U = decay_t<invoke_result_t<F&, T, iter_reference_t<I>>>;
    if (i == s)
      return U(__ac::move(v));
    U r = __detail::__invoke(f, __ac::move(v), *i);
    while (++i != s)
      r = __detail::__invoke(f, __ac::move(r), *i);
    return r;
  }
  template<input_range R, class T, class F> constexpr auto operator()(R&& r, T v, F f) const {
    return (*this)(ranges::begin(r), ranges::end(r), __ac::move(v), __ac::move(f));
  }
};
inline namespace __cpo {
inline constexpr __contains_fn contains{};
inline constexpr __starts_with_fn starts_with{};
inline constexpr __ends_with_fn ends_with{};
inline constexpr __fold_left_fn fold_left{};
}
#endif
}

__AC_END

#endif
