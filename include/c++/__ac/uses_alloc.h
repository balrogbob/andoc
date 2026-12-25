// uses_allocator.
#ifndef _AC_USES_ALLOC_H
#define _AC_USES_ALLOC_H

#include <type_traits>

__AC_BEGIN

namespace __detail {
// Tells deduction guides an allocator argument from a comparison or hash one.
template<class A, class = void> inline constexpr bool __is_alloc = false;
template<class A>
inline constexpr bool __is_alloc<
    A, void_t<typename A::value_type, decltype(declval<A&>().allocate(size_t()))>> = true;

template<class T, class A, class = void> inline constexpr bool __uses_alloc = false;
template<class T, class A>
inline constexpr bool __uses_alloc<T, A, void_t<typename T::allocator_type>> =
    is_convertible_v<A, typename T::allocator_type>;
}
template<class T, class A> struct uses_allocator : bool_constant<__detail::__uses_alloc<T, A>> {};
template<class T, class A> inline constexpr bool uses_allocator_v = uses_allocator<T, A>::value;

__AC_END

#endif
