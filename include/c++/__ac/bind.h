// bind, mem_fn and not_fn.
#ifndef _AC_BIND_H
#define _AC_BIND_H

#include <__ac/refwrap.h>
#include <tuple>

__AC_BEGIN

namespace __detail {
template<int N> struct __placeholder {};
template<class T> inline constexpr int __placeholder_v = 0;
template<int N> inline constexpr int __placeholder_v<__placeholder<N>> = N;
}

template<class T>
struct is_placeholder : integral_constant<int, __detail::__placeholder_v<remove_cv_t<T>>> {};
template<class T> inline constexpr int is_placeholder_v = is_placeholder<T>::value;

namespace placeholders {
#define __AC_PH(n) inline constexpr __detail::__placeholder<n> _##n{};
__AC_PH(1) __AC_PH(2) __AC_PH(3) __AC_PH(4) __AC_PH(5) __AC_PH(6) __AC_PH(7) __AC_PH(8)
__AC_PH(9) __AC_PH(10)
#undef __AC_PH
}

namespace __detail { template<class R, class F, class... B> struct __binder; }
template<class T> inline constexpr bool is_bind_expression_v = false;
template<class R, class F, class... B>
inline constexpr bool is_bind_expression_v<__detail::__binder<R, F, B...>> = true;
template<class T>
struct is_bind_expression : bool_constant<is_bind_expression_v<remove_cv_t<T>>> {};

namespace __detail {
// What a stored argument becomes when the binder is called with args.
template<class B, class Args>
constexpr decltype(auto) __bound_arg(B& b, Args& args) {
  using T = remove_cv_t<B>;
  if constexpr (__refwrap_v<T>) {
    return b.get();
  } else if constexpr (__placeholder_v<T> > 0) {
    return __ac::get<__placeholder_v<T> - 1>(__ac::move(args));
  } else if constexpr (is_bind_expression_v<T>) {
    return __ac::apply(b, __ac::move(args));
  } else {
    return (b);
  }
}

struct __bind_natural {};

template<class R, class F, class... B>
struct __binder {
  F f;
  tuple<B...> bound;

  template<class Self, size_t... I, class Args>
  static constexpr decltype(auto) call(Self& self, index_sequence<I...>, Args args) {
    if constexpr (is_same_v<R, __bind_natural>)
      return __invoke(self.f, __bound_arg(__ac::get<I>(self.bound), args)...);
    else if constexpr (is_void_v<R>)
      __invoke(self.f, __bound_arg(__ac::get<I>(self.bound), args)...);
    else
      return R(__invoke(self.f, __bound_arg(__ac::get<I>(self.bound), args)...));
  }
  template<class... A>
  constexpr decltype(auto) operator()(A&&... a) {
    return call(*this, index_sequence_for<B...>(), __ac::forward_as_tuple(__ac::forward<A>(a)...));
  }
  template<class... A>
  constexpr decltype(auto) operator()(A&&... a) const {
    return call(*this, index_sequence_for<B...>(), __ac::forward_as_tuple(__ac::forward<A>(a)...));
  }
};

template<class M>
struct __mem_fn {
  M p;
  template<class... A>
  constexpr invoke_result_t<M, A...> operator()(A&&... a) const
      noexcept(is_nothrow_invocable_v<M, A...>) {
    return __invoke(p, __ac::forward<A>(a)...);
  }
};

template<class F>
struct __not_fn {
  F f;
  template<class... A>
  constexpr auto operator()(A&&... a) & -> decltype(!__invoke(declval<F&>(), declval<A>()...)) {
    return !__invoke(f, __ac::forward<A>(a)...);
  }
  template<class... A>
  constexpr auto operator()(A&&... a) const&
      -> decltype(!__invoke(declval<const F&>(), declval<A>()...)) {
    return !__invoke(f, __ac::forward<A>(a)...);
  }
  template<class... A>
  constexpr auto operator()(A&&... a) && -> decltype(!__invoke(declval<F>(), declval<A>()...)) {
    return !__invoke(__ac::move(f), __ac::forward<A>(a)...);
  }
};
}

template<class F, class... A>
constexpr auto bind(F&& f, A&&... a) {
  return __detail::__binder<__detail::__bind_natural, decay_t<F>, decay_t<A>...>{
      __ac::forward<F>(f), tuple<decay_t<A>...>(__ac::forward<A>(a)...)};
}
template<class R, class F, class... A>
constexpr auto bind(F&& f, A&&... a) {
  return __detail::__binder<R, decay_t<F>, decay_t<A>...>{
      __ac::forward<F>(f), tuple<decay_t<A>...>(__ac::forward<A>(a)...)};
}

template<class M, class C>
constexpr __detail::__mem_fn<M C::*> mem_fn(M C::*p) noexcept { return {p}; }
template<class F>
constexpr __detail::__not_fn<decay_t<F>> not_fn(F&& f) { return {__ac::forward<F>(f)}; }

__AC_END

#endif
