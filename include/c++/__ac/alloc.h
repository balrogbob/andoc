// allocator, allocator_traits, pointer_traits and the uninitialized memory
// algorithms; what the containers need of <memory>.
#ifndef _AC_ALLOC_H
#define _AC_ALLOC_H

#include <__ac/construct_at.h>
#include <__ac/uses_alloc.h>
#include <__ac/algo_base.h>
#include <__ac/throw.h>
#include <new>

__AC_BEGIN

template<class T>
class allocator {
public:
  using value_type = T;
  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using propagate_on_container_move_assignment = true_type;
  using is_always_equal = true_type;

  constexpr allocator() noexcept = default;
  template<class U> constexpr allocator(const allocator<U>&) noexcept {}

  [[nodiscard]] __AC_CONSTEXPR20 T* allocate(size_t n) {
    static_assert(sizeof(T) != 0, "allocator of an incomplete type");
    if (n > size_t(-1) / 2 / sizeof(T))
      __throw_bad_array_new_length();
#ifdef __cpp_aligned_new
    if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
      return static_cast<T*>(::operator new(n * sizeof(T), align_val_t(alignof(T))));
#endif
    return static_cast<T*>(::operator new(n * sizeof(T)));
  }
  __AC_CONSTEXPR20 void deallocate(T* p, size_t) noexcept {
#ifdef __cpp_aligned_new
    if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
      ::operator delete(p, align_val_t(alignof(T)));
      return;
    }
#endif
    ::operator delete(p);
  }
};
template<class T, class U>
constexpr bool operator==(const allocator<T>&, const allocator<U>&) noexcept { return true; }
template<class T, class U>
constexpr bool operator!=(const allocator<T>&, const allocator<U>&) noexcept { return false; }

namespace __detail {
// P<T, A...> with the first argument replaced.
template<class P, class U> struct __replace_first {};
template<template<class, class...> class P, class T, class... A, class U>
struct __replace_first<P<T, A...>, U> { using type = P<U, A...>; };

template<class P, class = void> struct __element_type {};
template<template<class, class...> class P, class T, class... A>
struct __element_type<P<T, A...>, void> { using type = T; };
template<class P> struct __element_type<P, void_t<typename P::element_type>> {
  using type = typename P::element_type;
};

// __member<Default, Alias, T>: T's member type if it has it.
template<class Void, class D, template<class> class Op, class T> struct __member_or {
  using type = D;
};
template<class D, template<class> class Op, class T>
struct __member_or<void_t<Op<T>>, D, Op, T> { using type = Op<T>; };
template<class D, template<class> class Op, class T>
using __member = typename __member_or<void, D, Op, T>::type;

#define __AC_MEMBER(name) template<class T> using __m_##name = typename T::name;
__AC_MEMBER(pointer) __AC_MEMBER(const_pointer) __AC_MEMBER(void_pointer)
__AC_MEMBER(const_void_pointer) __AC_MEMBER(difference_type) __AC_MEMBER(size_type)
__AC_MEMBER(propagate_on_container_copy_assignment)
__AC_MEMBER(propagate_on_container_move_assignment)
__AC_MEMBER(propagate_on_container_swap) __AC_MEMBER(is_always_equal)
#undef __AC_MEMBER

template<class P, class U, class = void> struct __rebind_ptr : __replace_first<P, U> {};
template<class P, class U>
struct __rebind_ptr<P, U, void_t<typename P::template rebind<U>>> {
  using type = typename P::template rebind<U>;
};
template<class A, class U, class = void> struct __rebind_alloc : __replace_first<A, U> {};
template<class A, class U>
struct __rebind_alloc<A, U, void_t<typename A::template rebind<U>::other>> {
  using type = typename A::template rebind<U>::other;
};

template<class Void, class A, class... Args> inline constexpr bool __has_construct = false;
template<class A, class... Args>
inline constexpr bool __has_construct<
    void_t<decltype(declval<A&>().construct(declval<Args>()...))>, A, Args...> = true;
template<class A, class P, class = void> inline constexpr bool __has_destroy = false;
template<class A, class P>
inline constexpr bool
    __has_destroy<A, P, void_t<decltype(declval<A&>().destroy(declval<P>()))>> = true;
template<class A, class = void> inline constexpr bool __has_max_size = false;
template<class A>
inline constexpr bool __has_max_size<A, void_t<decltype(declval<const A&>().max_size())>> = true;
template<class A, class = void> inline constexpr bool __has_select = false;
template<class A>
inline constexpr bool __has_select<
    A, void_t<decltype(declval<const A&>().select_on_container_copy_construction())>> = true;
template<class A, class N, class V, class = void> inline constexpr bool __has_hint = false;
template<class A, class N, class V>
inline constexpr bool
    __has_hint<A, N, V, void_t<decltype(declval<A&>().allocate(declval<N>(), declval<V>()))>> =
        true;
}

template<class P>
struct pointer_traits {
  using pointer = P;
  using element_type = typename __detail::__element_type<P>::type;
  using difference_type = __detail::__member<ptrdiff_t, __detail::__m_difference_type, P>;
  template<class U> using rebind = typename __detail::__rebind_ptr<P, U>::type;
  static pointer pointer_to(
      conditional_t<is_void_v<element_type>, char, element_type>& r) {
    return P::pointer_to(r);
  }
};
template<class T>
struct pointer_traits<T*> {
  using pointer = T*;
  using element_type = T;
  using difference_type = ptrdiff_t;
  template<class U> using rebind = U*;
  static constexpr pointer pointer_to(
      conditional_t<is_void_v<T>, char, T>& r) noexcept {
    return __builtin_addressof(r);
  }
};

#if __AC_CXX20
template<class T>
constexpr T* to_address(T* p) noexcept { return p; }
template<class P>
constexpr auto to_address(const P& p) noexcept {
  if constexpr (requires { pointer_traits<P>::to_address(p); })
    return pointer_traits<P>::to_address(p);
  else
    return __ac::to_address(p.operator->());
}
#endif

template<class A>
struct allocator_traits {
  using allocator_type = A;
  using value_type = typename A::value_type;
  using pointer = __detail::__member<value_type*, __detail::__m_pointer, A>;
  using const_pointer = __detail::__member<
      typename pointer_traits<pointer>::template rebind<const value_type>,
      __detail::__m_const_pointer, A>;
  using void_pointer = __detail::__member<
      typename pointer_traits<pointer>::template rebind<void>, __detail::__m_void_pointer, A>;
  using const_void_pointer = __detail::__member<
      typename pointer_traits<pointer>::template rebind<const void>,
      __detail::__m_const_void_pointer, A>;
  using difference_type = __detail::__member<
      typename pointer_traits<pointer>::difference_type, __detail::__m_difference_type, A>;
  using size_type =
      __detail::__member<make_unsigned_t<difference_type>, __detail::__m_size_type, A>;
  using propagate_on_container_copy_assignment = __detail::__member<
      false_type, __detail::__m_propagate_on_container_copy_assignment, A>;
  using propagate_on_container_move_assignment = __detail::__member<
      false_type, __detail::__m_propagate_on_container_move_assignment, A>;
  using propagate_on_container_swap =
      __detail::__member<false_type, __detail::__m_propagate_on_container_swap, A>;
  using is_always_equal = typename __detail::__member<
      bool_constant<__is_empty(A)>, __detail::__m_is_always_equal, A>;

  template<class U> using rebind_alloc = typename __detail::__rebind_alloc<A, U>::type;
  template<class U> using rebind_traits = allocator_traits<rebind_alloc<U>>;

  static __AC_CONSTEXPR20 pointer allocate(A& a, size_type n) { return a.allocate(n); }
  static __AC_CONSTEXPR20 pointer allocate(A& a, size_type n, const_void_pointer hint) {
    if constexpr (__detail::__has_hint<A, size_type, const_void_pointer>)
      return a.allocate(n, hint);
    else
      return a.allocate(n);
  }
  static __AC_CONSTEXPR20 void deallocate(A& a, pointer p, size_type n) { a.deallocate(p, n); }
  template<class T, class... Args>
  static __AC_CONSTEXPR20 void construct(A& a, T* p, Args&&... args) {
    if constexpr (__detail::__has_construct<void, A, T*, Args...>)
      a.construct(p, __ac::forward<Args>(args)...);
    else
#if __AC_CXX20
      __ac::construct_at(p, __ac::forward<Args>(args)...);
#else
      ::new (const_cast<void*>(static_cast<const volatile void*>(p))) T(__ac::forward<Args>(args)...);
#endif
  }
  template<class T>
  static __AC_CONSTEXPR20 void destroy(A& a, T* p) {
    if constexpr (__detail::__has_destroy<A, T*>)
      a.destroy(p);
    else
      p->~T();
  }
  static __AC_CONSTEXPR20 size_type max_size(const A& a) noexcept {
    if constexpr (__detail::__has_max_size<A>)
      return a.max_size();
    else
      return size_type(-1) / 2 / sizeof(value_type);
  }
  static __AC_CONSTEXPR20 A select_on_container_copy_construction(const A& a) {
    if constexpr (__detail::__has_select<A>)
      return a.select_on_container_copy_construction();
    else
      return a;
  }
};

struct allocator_arg_t { explicit allocator_arg_t() = default; };
inline constexpr allocator_arg_t allocator_arg{};

// Destruction.
template<class T>
__AC_CONSTEXPR20 void destroy_at(T* p) {
  if constexpr (is_array_v<T>) {
    for (auto& e : *p)
      __ac::destroy_at(__builtin_addressof(e));
  } else {
    p->~T();
  }
}
template<class I>
__AC_CONSTEXPR20 void destroy(I first, I last) {
  if constexpr (!is_trivially_destructible_v<__detail::__iter_value<I>>)
    for (; first != last; ++first)
      __ac::destroy_at(__builtin_addressof(*first));
}
template<class I, class N>
__AC_CONSTEXPR20 I destroy_n(I first, N n) {
  for (; n > 0; --n, (void)++first)
    __ac::destroy_at(__builtin_addressof(*first));
  return first;
}

namespace __detail {
template<class A, class T> inline constexpr bool __plain_alloc =
    !__has_construct<void, A, T*, T&&> && !__has_destroy<A, T*>;
template<class T> inline constexpr bool __plain_alloc<allocator<T>, T> = true;

template<class A, class T>
__AC_CONSTEXPR20 void __alloc_destroy(A& a, T* first, T* last) noexcept {
  if constexpr (__has_destroy<A, T*> || !is_trivially_destructible_v<T>)
    for (; first != last; ++first)
      allocator_traits<A>::destroy(a, first);
}

// Constructs [first, last) at d through the allocator; on a throw the new
// elements are destroyed again.
template<class A, class I, class S, class T>
__AC_CONSTEXPR20 T* __uninit_copy(A& a, I first, S last, T* d) {
  using P = __raw_t<I>;
  if constexpr (is_pointer_v<P> && is_same_v<remove_cv_t<remove_pointer_t<P>>, T> &&
                is_trivially_copyable_v<T> && __plain_alloc<A, T>) {
    size_t n = static_cast<size_t>(last - first);
#if __AC_CXX20
    if (__builtin_is_constant_evaluated()) {
      for (size_t i = 0; i < n; i++)
        __ac::construct_at(d + i, first[static_cast<ptrdiff_t>(i)]);
      return d + n;
    }
#endif
    if (n)
      __builtin_memmove(static_cast<void*>(d), __to_raw(first), n * sizeof(T));
    return d + n;
  } else {
    T* cur = d;
    __AC_TRY {
      for (; first != last; ++first, (void)++cur)
        allocator_traits<A>::construct(a, cur, *first);
    }
    __AC_CATCH_ALL {
      __alloc_destroy(a, d, cur);
      __AC_RETHROW;
    }
    return cur;
  }
}
// n elements constructed from args (none: value initialization).
template<class A, class T, class... Args>
__AC_CONSTEXPR20 T* __uninit_fill(A& a, T* d, size_t n, const Args&... args) {
  T* cur = d;
  __AC_TRY {
    for (; n > 0; --n, (void)++cur)
      allocator_traits<A>::construct(a, cur, args...);
  }
  __AC_CATCH_ALL {
    __alloc_destroy(a, d, cur);
    __AC_RETHROW;
  }
  return cur;
}
// Moves [first, last) to raw storage at d and destroys the originals. With a
// throwing move and a copy constructor, copies instead, so that a throw leaves
// the originals intact.
template<class A, class T>
__AC_CONSTEXPR20 T* __relocate(A& a, T* first, T* last, T* d) {
  if constexpr (is_trivially_copyable_v<T> && __plain_alloc<A, T>) {
    size_t n = static_cast<size_t>(last - first);
#if __AC_CXX20
    if (__builtin_is_constant_evaluated()) {
      for (size_t i = 0; i < n; i++)
        __ac::construct_at(d + i, __ac::move(first[i]));
      return d + n;
    }
#endif
    if (n)
      __builtin_memcpy(static_cast<void*>(d), static_cast<const void*>(first), n * sizeof(T));
    return d + n;
  } else {
    T* cur = d;
    __AC_TRY {
      for (T* p = first; p != last; ++p, (void)++cur)
        allocator_traits<A>::construct(a, cur, __ac::move_if_noexcept(*p));
    }
    __AC_CATCH_ALL {
      __alloc_destroy(a, d, cur);
      __AC_RETHROW;
    }
    __alloc_destroy(a, first, last);
    return cur;
  }
}
}

__AC_END

#endif
