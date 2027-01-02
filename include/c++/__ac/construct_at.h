// construct_at
#ifndef _AC_CONSTRUCT_AT_H
#define _AC_CONSTRUCT_AT_H

#include <__ac/move.h>
#include <new>

#if __AC_CXX20
__AC_BEGIN

template<class T, class... A>
constexpr auto construct_at(T* p, A&&... a) noexcept(noexcept(::new (static_cast<void*>(nullptr)) T(__ac::declval<A>()...)))
    -> decltype(::new (static_cast<void*>(nullptr)) T(__ac::declval<A>()...)) {
  return ::new (const_cast<void*>(static_cast<const volatile void*>(p))) T(__ac::forward<A>(a)...);
}

__AC_END
#endif

#endif
