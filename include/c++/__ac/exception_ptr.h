// exception_ptr and nested exceptions.
#ifndef _AC_EXCEPTION_PTR_H
#define _AC_EXCEPTION_PTR_H

#include <__ac/exception_base.h>
#include <__ac/move.h>

__AC_BEGIN

class exception_ptr;
exception_ptr current_exception() noexcept;
[[noreturn]] void rethrow_exception(exception_ptr p);

// A counted reference to a thrown object; the ABI runtime keeps the count.
class exception_ptr {
  void* __obj = nullptr;

public:
  exception_ptr() noexcept = default;
  exception_ptr(nullptr_t) noexcept {}
  exception_ptr(const exception_ptr& o) noexcept;
  exception_ptr(exception_ptr&& o) noexcept : __obj(o.__obj) { o.__obj = nullptr; }
  exception_ptr& operator=(const exception_ptr& o) noexcept;
  exception_ptr& operator=(exception_ptr&& o) noexcept {
    void* t = __obj;
    __obj = o.__obj;
    o.__obj = t;
    return *this;
  }
  ~exception_ptr() noexcept;
  explicit operator bool() const noexcept { return __obj != nullptr; }
  friend bool operator==(const exception_ptr& a, const exception_ptr& b) noexcept {
    return a.__obj == b.__obj;
  }
  friend bool operator!=(const exception_ptr& a, const exception_ptr& b) noexcept {
    return a.__obj != b.__obj;
  }
  friend void swap(exception_ptr& a, exception_ptr& b) noexcept {
    void* t = a.__obj;
    a.__obj = b.__obj;
    b.__obj = t;
  }
  friend exception_ptr current_exception() noexcept;
  friend void rethrow_exception(exception_ptr);
};

template<class E>
exception_ptr make_exception_ptr(E e) noexcept {
#if defined(__cpp_exceptions)
  try {
    throw e;
  } catch (...) {
    return current_exception();
  }
#else
  (void)e;
  return exception_ptr();
#endif
}

class nested_exception {
  exception_ptr __nested;

public:
  nested_exception() noexcept : __nested(current_exception()) {}
  nested_exception(const nested_exception&) noexcept = default;
  nested_exception& operator=(const nested_exception&) noexcept = default;
  virtual ~nested_exception() noexcept;
  [[noreturn]] void rethrow_nested() const;
  exception_ptr nested_ptr() const noexcept { return __nested; }
};

#if defined(__cpp_exceptions)
namespace __detail {
template<class T>
struct __with_nested : T, nested_exception {
  explicit __with_nested(T&& t) : T(static_cast<T&&>(t)) {}
};
}
template<class T>
[[noreturn]] void throw_with_nested(T&& t) {
  using U = decay_t<T>;
  if constexpr (is_class_v<U> && !is_final_v<U> && !is_base_of_v<nested_exception, U>)
    throw __detail::__with_nested<U>(U(__ac::forward<T>(t)));
  else
    throw __ac::forward<T>(t);
}
#endif

template<class E>
void rethrow_if_nested(const E& e) {
#if defined(__cpp_rtti) || defined(__GXX_RTTI)
  if constexpr (is_polymorphic_v<E> &&
                (!is_base_of_v<nested_exception, E> || is_convertible_v<E*, nested_exception*>)) {
    if (auto p = dynamic_cast<const nested_exception*>(__builtin_addressof(e)))
      p->rethrow_nested();
  }
#else
  (void)e;
#endif
}

__AC_END

#endif
