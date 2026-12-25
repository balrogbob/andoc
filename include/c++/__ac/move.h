// move, forward and swap, without the rest of <utility>.
#ifndef _AC_MOVE_H
#define _AC_MOVE_H

#include <type_traits>

__AC_BEGIN

template<class T>
constexpr T&& forward(remove_reference_t<T>& t) noexcept { return static_cast<T&&>(t); }
template<class T>
constexpr T&& forward(remove_reference_t<T>&& t) noexcept {
  static_assert(!is_lvalue_reference_v<T>, "cannot forward an rvalue as an lvalue");
  return static_cast<T&&>(t);
}
template<class T>
constexpr remove_reference_t<T>&& move(T&& t) noexcept {
  return static_cast<remove_reference_t<T>&&>(t);
}
template<class T>
constexpr conditional_t<!is_nothrow_move_constructible_v<T> && is_copy_constructible_v<T>,
                        const T&, T&&>
move_if_noexcept(T& x) noexcept { return __ac::move(x); }

template<class T>
constexpr T* addressof(T& r) noexcept { return __builtin_addressof(r); }
template<class T> const T* addressof(const T&&) = delete;

template<class T>
constexpr enable_if_t<is_move_constructible_v<T> && is_move_assignable_v<T>> swap(T& a, T& b)
    noexcept(is_nothrow_move_constructible_v<T> && is_nothrow_move_assignable_v<T>) {
  T t(static_cast<T&&>(a));
  a = static_cast<T&&>(b);
  b = static_cast<T&&>(t);
}
template<class T, size_t N>
constexpr enable_if_t<is_move_constructible_v<remove_all_extents_t<T>> &&
                      is_move_assignable_v<remove_all_extents_t<T>>>
swap(T (&a)[N], T (&b)[N]) noexcept {
  for (size_t i = 0; i < N; i++)
    swap(a[i], b[i]);
}

template<class T, class U = T>
constexpr T exchange(T& obj, U&& v)
    noexcept(is_nothrow_move_constructible_v<T> && is_nothrow_assignable_v<T&, U>) {
  T old = static_cast<T&&>(obj);
  obj = static_cast<U&&>(v);
  return old;
}

__AC_END

#endif
