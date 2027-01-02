// unique_ptr and default_delete.
#ifndef _AC_UNIQUE_PTR_H
#define _AC_UNIQUE_PTR_H

#include <__ac/ebo.h>
#include <__ac/hash.h>
#include <__ac/operators.h>
#include <__ac/three_way.h>

__AC_BEGIN

template<class T>
struct default_delete {
  constexpr default_delete() noexcept = default;
  template<class U, enable_if_t<is_convertible_v<U*, T*>, int> = 0>
  default_delete(const default_delete<U>&) noexcept {}
  void operator()(T* p) const {
    static_assert(sizeof(T) > 0, "cannot delete an incomplete type");
    delete p;
  }
};
template<class T>
struct default_delete<T[]> {
  constexpr default_delete() noexcept = default;
  template<class U, enable_if_t<is_convertible_v<U (*)[], T (*)[]>, int> = 0>
  default_delete(const default_delete<U[]>&) noexcept {}
  template<class U, enable_if_t<is_convertible_v<U (*)[], T (*)[]>, int> = 0>
  void operator()(U* p) const {
    static_assert(sizeof(U) > 0, "cannot delete an incomplete type");
    delete[] p;
  }
};

namespace __detail {
template<class T, class D, class = void> struct __deleter_pointer { using type = T*; };
template<class T, class D>
struct __deleter_pointer<T, D, void_t<typename remove_reference_t<D>::pointer>> {
  using type = typename remove_reference_t<D>::pointer;
};

// The pointer and the deleter, which takes no room when empty.
template<class P, class D>
struct __ptr_and_deleter : __ebo<D> {
  P ptr;
  constexpr __ptr_and_deleter() : __ebo<D>(), ptr() {}
  template<class U>
  constexpr __ptr_and_deleter(P p, U&& d) : __ebo<D>(0, static_cast<U&&>(d)), ptr(p) {}
  explicit constexpr __ptr_and_deleter(P p) : __ebo<D>(), ptr(p) {}
};
}

template<class T, class D = default_delete<T>>
class unique_ptr {
public:
  using pointer = typename __detail::__deleter_pointer<T, D>::type;
  using element_type = T;
  using deleter_type = D;

private:
  __detail::__ptr_and_deleter<pointer, D> __s;

public:
  template<class E = D,
           enable_if_t<!is_pointer_v<E> && is_default_constructible_v<E>, int> = 0>
  constexpr unique_ptr() noexcept : __s() {}
  template<class E = D,
           enable_if_t<!is_pointer_v<E> && is_default_constructible_v<E>, int> = 0>
  constexpr unique_ptr(nullptr_t) noexcept : __s() {}
  template<class E = D,
           enable_if_t<!is_pointer_v<E> && is_default_constructible_v<E>, int> = 0>
  explicit unique_ptr(pointer p) noexcept : __s(p) {}
  unique_ptr(pointer p, conditional_t<is_reference_v<D>, D, const D&> d) noexcept : __s(p, d) {}
  template<class E = D, enable_if_t<!is_reference_v<E>, int> = 0>
  unique_ptr(pointer p, remove_reference_t<E>&& d) noexcept : __s(p, __ac::move(d)) {}
  unique_ptr(unique_ptr&& o) noexcept : __s(o.release(), __ac::forward<D>(o.get_deleter())) {}
  template<class U, class E,
           enable_if_t<!is_array_v<U> &&
                       is_convertible_v<typename unique_ptr<U, E>::pointer, pointer> &&
                       (is_reference_v<D> ? is_same_v<D, E> : is_convertible_v<E, D>), int> = 0>
  unique_ptr(unique_ptr<U, E>&& o) noexcept : __s(o.release(), __ac::forward<E>(o.get_deleter())) {}

  ~unique_ptr() {
    if (__s.ptr)
      __s.__get()(__s.ptr);
  }

  unique_ptr& operator=(unique_ptr&& o) noexcept {
    reset(o.release());
    __s.__get() = __ac::forward<D>(o.get_deleter());
    return *this;
  }
  template<class U, class E,
           enable_if_t<!is_array_v<U> &&
                       is_convertible_v<typename unique_ptr<U, E>::pointer, pointer> &&
                       is_assignable_v<D&, E&&>, int> = 0>
  unique_ptr& operator=(unique_ptr<U, E>&& o) noexcept {
    reset(o.release());
    __s.__get() = __ac::forward<E>(o.get_deleter());
    return *this;
  }
  unique_ptr& operator=(nullptr_t) noexcept {
    reset();
    return *this;
  }

  add_lvalue_reference_t<T> operator*() const { return *__s.ptr; }
  pointer operator->() const noexcept { return __s.ptr; }
  pointer get() const noexcept { return __s.ptr; }
  D& get_deleter() noexcept { return __s.__get(); }
  const D& get_deleter() const noexcept { return __s.__get(); }
  explicit operator bool() const noexcept { return __s.ptr != nullptr; }
  pointer release() noexcept {
    pointer p = __s.ptr;
    __s.ptr = pointer();
    return p;
  }
  void reset(pointer p = pointer()) noexcept {
    pointer old = __s.ptr;
    __s.ptr = p;
    if (old)
      __s.__get()(old);
  }
  void swap(unique_ptr& o) noexcept {
    using __ac::swap;
    swap(__s.ptr, o.__s.ptr);
    swap(__s.__get(), o.__s.__get());
  }
};

template<class T, class D>
class unique_ptr<T[], D> {
public:
  using pointer = typename __detail::__deleter_pointer<T, D>::type;
  using element_type = T;
  using deleter_type = D;

private:
  __detail::__ptr_and_deleter<pointer, D> __s;
  template<class U> static constexpr bool __ok =
      is_same_v<U, pointer> ||
      (is_same_v<pointer, T*> && is_pointer_v<U> &&
       is_convertible_v<remove_pointer_t<U> (*)[], T (*)[]>);

public:
  template<class E = D,
           enable_if_t<!is_pointer_v<E> && is_default_constructible_v<E>, int> = 0>
  constexpr unique_ptr() noexcept : __s() {}
  template<class E = D,
           enable_if_t<!is_pointer_v<E> && is_default_constructible_v<E>, int> = 0>
  constexpr unique_ptr(nullptr_t) noexcept : __s() {}
  template<class U, class E = D,
           enable_if_t<__ok<U> && !is_pointer_v<E> && is_default_constructible_v<E>, int> = 0>
  explicit unique_ptr(U p) noexcept : __s(p) {}
  template<class U, enable_if_t<__ok<U> || is_null_pointer_v<U>, int> = 0>
  unique_ptr(U p, conditional_t<is_reference_v<D>, D, const D&> d) noexcept : __s(p, d) {}
  template<class U, class E = D,
           enable_if_t<(__ok<U> || is_null_pointer_v<U>) && !is_reference_v<E>, int> = 0>
  unique_ptr(U p, remove_reference_t<E>&& d) noexcept : __s(p, __ac::move(d)) {}
  unique_ptr(unique_ptr&& o) noexcept : __s(o.release(), __ac::forward<D>(o.get_deleter())) {}

  ~unique_ptr() {
    if (__s.ptr)
      __s.__get()(__s.ptr);
  }
  unique_ptr& operator=(unique_ptr&& o) noexcept {
    reset(o.release());
    __s.__get() = __ac::forward<D>(o.get_deleter());
    return *this;
  }
  unique_ptr& operator=(nullptr_t) noexcept {
    reset();
    return *this;
  }

  T& operator[](size_t i) const { return __s.ptr[i]; }
  pointer get() const noexcept { return __s.ptr; }
  D& get_deleter() noexcept { return __s.__get(); }
  const D& get_deleter() const noexcept { return __s.__get(); }
  explicit operator bool() const noexcept { return __s.ptr != nullptr; }
  pointer release() noexcept {
    pointer p = __s.ptr;
    __s.ptr = pointer();
    return p;
  }
  template<class U, enable_if_t<__ok<U>, int> = 0>
  void reset(U p) noexcept {
    pointer old = __s.ptr;
    __s.ptr = p;
    if (old)
      __s.__get()(old);
  }
  void reset(nullptr_t = nullptr) noexcept {
    pointer old = __s.ptr;
    __s.ptr = pointer();
    if (old)
      __s.__get()(old);
  }
  void swap(unique_ptr& o) noexcept {
    using __ac::swap;
    swap(__s.ptr, o.__s.ptr);
    swap(__s.__get(), o.__s.__get());
  }
};

template<class T, class D>
enable_if_t<is_swappable_v<D>> swap(unique_ptr<T, D>& a, unique_ptr<T, D>& b) noexcept {
  a.swap(b);
}
template<class T, class D, class U, class E>
bool operator==(const unique_ptr<T, D>& a, const unique_ptr<U, E>& b) {
  return a.get() == b.get();
}
template<class T, class D, class U, class E>
bool operator!=(const unique_ptr<T, D>& a, const unique_ptr<U, E>& b) {
  return a.get() != b.get();
}
#if __AC_CXX20
template<class T, class D, class U, class E>
  requires three_way_comparable_with<typename unique_ptr<T, D>::pointer, typename unique_ptr<U, E>::pointer>
compare_three_way_result_t<typename unique_ptr<T, D>::pointer, typename unique_ptr<U, E>::pointer>
operator<=>(const unique_ptr<T, D>& a, const unique_ptr<U, E>& b) {
  return compare_three_way()(a.get(), b.get());
}
template<class T, class D>
  requires three_way_comparable<typename unique_ptr<T, D>::pointer>
compare_three_way_result_t<typename unique_ptr<T, D>::pointer> operator<=>(const unique_ptr<T, D>& a, nullptr_t) {
  return compare_three_way()(a.get(), static_cast<typename unique_ptr<T, D>::pointer>(nullptr));
}
#endif
template<class T, class D, class U, class E>
bool operator<(const unique_ptr<T, D>& a, const unique_ptr<U, E>& b) {
  using C = common_type_t<typename unique_ptr<T, D>::pointer,
                          typename unique_ptr<U, E>::pointer>;
  return less<C>()(a.get(), b.get());
}
template<class T, class D, class U, class E>
bool operator>(const unique_ptr<T, D>& a, const unique_ptr<U, E>& b) { return b < a; }
template<class T, class D, class U, class E>
bool operator<=(const unique_ptr<T, D>& a, const unique_ptr<U, E>& b) { return !(b < a); }
template<class T, class D, class U, class E>
bool operator>=(const unique_ptr<T, D>& a, const unique_ptr<U, E>& b) { return !(a < b); }
template<class T, class D> bool operator==(const unique_ptr<T, D>& a, nullptr_t) noexcept {
  return !a;
}
template<class T, class D> bool operator==(nullptr_t, const unique_ptr<T, D>& a) noexcept {
  return !a;
}
template<class T, class D> bool operator!=(const unique_ptr<T, D>& a, nullptr_t) noexcept {
  return bool(a);
}
template<class T, class D> bool operator!=(nullptr_t, const unique_ptr<T, D>& a) noexcept {
  return bool(a);
}

template<class T, class... A>
enable_if_t<!is_array_v<T>, unique_ptr<T>> make_unique(A&&... a) {
  return unique_ptr<T>(new T(__ac::forward<A>(a)...));
}
template<class T>
enable_if_t<is_unbounded_array_v<T>, unique_ptr<T>> make_unique(size_t n) {
  return unique_ptr<T>(new remove_extent_t<T>[n]());
}
template<class T, class... A>
enable_if_t<is_bounded_array_v<T>> make_unique(A&&...) = delete;
#if __AC_CXX20
template<class T>
  requires(!is_array_v<T>)
unique_ptr<T> make_unique_for_overwrite() { return unique_ptr<T>(new T); }
template<class T>
  requires is_unbounded_array_v<T>
unique_ptr<T> make_unique_for_overwrite(size_t n) { return unique_ptr<T>(new remove_extent_t<T>[n]); }
template<class T, class... A>
  requires is_bounded_array_v<T>
void make_unique_for_overwrite(A&&...) = delete;
#endif

namespace __detail {
template<class T, class D, class P = typename unique_ptr<T, D>::pointer, class = void>
struct __unique_hash : __no_hash {};
template<class T, class D, class P>
struct __unique_hash<T, D, P, void_t<decltype(hash<P>()(declval<P>()))>> {
  size_t operator()(const unique_ptr<T, D>& p) const noexcept { return hash<P>()(p.get()); }
};
}
template<class T, class D> struct hash<unique_ptr<T, D>> : __detail::__unique_hash<T, D> {};

__AC_END

#endif
