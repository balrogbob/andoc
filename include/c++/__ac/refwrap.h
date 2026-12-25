// reference_wrapper, ref, cref and invoke.
#ifndef _AC_REFWRAP_H
#define _AC_REFWRAP_H

#include <__ac/move.h>

__AC_BEGIN

template<class F, class... A>
constexpr invoke_result_t<F, A...> invoke(F&& f, A&&... a)
    noexcept(is_nothrow_invocable_v<F, A...>) {
  return __detail::__invoke(__ac::forward<F>(f), __ac::forward<A>(a)...);
}

namespace __detail {
template<class T> void __ref_only(type_identity_t<T&>) noexcept;
template<class T> void __ref_only(type_identity_t<T&&>) = delete;
}

template<class T>
class reference_wrapper {
  T* __p;

public:
  using type = T;

  template<class U, class = decltype(__detail::__ref_only<T>(declval<U>())),
           enable_if_t<!is_same_v<remove_cvref_t<U>, reference_wrapper>, int> = 0>
  constexpr reference_wrapper(U&& u) noexcept(noexcept(__detail::__ref_only<T>(declval<U>()))) {
    T& r = __ac::forward<U>(u);
    __p = __builtin_addressof(r);
  }
  constexpr operator T&() const noexcept { return *__p; }
  constexpr T& get() const noexcept { return *__p; }
  template<class... A>
  constexpr invoke_result_t<T&, A...> operator()(A&&... a) const
      noexcept(is_nothrow_invocable_v<T&, A...>) {
    return __detail::__invoke(*__p, __ac::forward<A>(a)...);
  }
};
template<class T> reference_wrapper(T&) -> reference_wrapper<T>;

template<class T> constexpr reference_wrapper<T> ref(T& t) noexcept {
  return reference_wrapper<T>(t);
}
template<class T> constexpr reference_wrapper<T> ref(reference_wrapper<T> t) noexcept {
  return t;
}
template<class T> void ref(const T&&) = delete;
template<class T> constexpr reference_wrapper<const T> cref(const T& t) noexcept {
  return reference_wrapper<const T>(t);
}
template<class T> constexpr reference_wrapper<const T> cref(reference_wrapper<T> t) noexcept {
  return reference_wrapper<const T>(t.get());
}
template<class T> void cref(const T&&) = delete;

__AC_END

#endif
