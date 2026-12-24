// A member that takes no room when its type is empty.
#ifndef _AC_EBO_H
#define _AC_EBO_H

#include <__ac/move.h>

__AC_BEGIN
namespace __detail {

template<class T> inline constexpr bool __empty_base = __is_empty(T) && !__is_final(T);

template<class T, int Tag = 0, bool = __empty_base<T>>
struct __ebo {
  T __v;
  constexpr __ebo() : __v() {}
  template<class U> constexpr explicit __ebo(int, U&& u) : __v(static_cast<U&&>(u)) {}
  constexpr T& __get() noexcept { return __v; }
  constexpr const T& __get() const noexcept { return __v; }
};
template<class T, int Tag>
struct __ebo<T, Tag, true> : private T {
  constexpr __ebo() : T() {}
  template<class U> constexpr explicit __ebo(int, U&& u) : T(static_cast<U&&>(u)) {}
  constexpr T& __get() noexcept { return *this; }
  constexpr const T& __get() const noexcept { return *this; }
};

}
__AC_END

#endif
