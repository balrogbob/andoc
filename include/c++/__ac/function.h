// std::function.
#ifndef _AC_FUNCTION_H
#define _AC_FUNCTION_H

#include <__ac/refwrap.h>
#include <__ac/throw.h>
#include <new>
#include <typeinfo>

__AC_BEGIN

class bad_function_call : public exception {
public:
  bad_function_call() noexcept = default;
  ~bad_function_call() noexcept override;
  const char* what() const noexcept override;
};

namespace __detail {
[[noreturn]] void __throw_bad_function_call();

// Small nothrow-movable targets live in the object, others on the heap.
union __fn_store {
  void* ptr;
  alignas(void*) char buf[2 * sizeof(void*)];
};
enum class __fn_op { destroy, move, copy, type };

template<class F> inline constexpr bool __fn_local =
    sizeof(F) <= sizeof(__fn_store) && alignof(F) <= alignof(void*) &&
    is_nothrow_move_constructible_v<F>;

template<class F>
struct __fn_target {
  static F* get(const __fn_store& s) noexcept {
    if constexpr (__fn_local<F>)
      return const_cast<F*>(__builtin_launder(reinterpret_cast<const F*>(s.buf)));
    else
      return static_cast<F*>(s.ptr);
  }
  template<class U> static void create(__fn_store& s, U&& f) {
    if constexpr (__fn_local<F>)
      ::new (static_cast<void*>(s.buf)) F(static_cast<U&&>(f));
    else
      s.ptr = new F(static_cast<U&&>(f));
  }
  // destroy and type use dst only; move leaves src empty.
  static const void* manage(__fn_op op, __fn_store& dst, __fn_store* src) {
    switch (op) {
    case __fn_op::destroy:
      if constexpr (__fn_local<F>)
        get(dst)->~F();
      else
        delete get(dst);
      break;
    case __fn_op::move:
      if constexpr (__fn_local<F>) {
        create(dst, static_cast<F&&>(*get(*src)));
        get(*src)->~F();
      } else {
        dst.ptr = src->ptr;
      }
      break;
    case __fn_op::copy:
      create(dst, static_cast<const F&>(*get(*src)));
      break;
    case __fn_op::type:
#if defined(__cpp_rtti) || defined(__GXX_RTTI)
      return &typeid(F);
#endif
      break;
    }
    return nullptr;
  }
};

template<class F> inline constexpr bool __fn_null(const F&) noexcept { return false; }
template<class F> constexpr bool __fn_null(F* p) noexcept { return !p; }
template<class M, class C> constexpr bool __fn_null(M C::*p) noexcept { return !p; }
}

template<class> class function;

template<class R, class... A>
class function<R(A...)> {
  using Call = R (*)(const __detail::__fn_store&, A&&...);
  using Manage = const void* (*)(__detail::__fn_op, __detail::__fn_store&,
                                 __detail::__fn_store*);

  mutable __detail::__fn_store __s;
  Call __call = nullptr;
  Manage __manage = nullptr;

  template<class F>
  static R __invoke_target(const __detail::__fn_store& s, A&&... a) {
    if constexpr (is_void_v<R>)
      __detail::__invoke(*__detail::__fn_target<F>::get(s), __ac::forward<A>(a)...);
    else
      return __detail::__invoke(*__detail::__fn_target<F>::get(s), __ac::forward<A>(a)...);
  }
  template<class F> static constexpr bool __callable() {
    if constexpr (is_same_v<F, function>)
      return false;
    else
      return is_invocable_r_v<R, F&, A...>;
  }

public:
  using result_type = R;

  function() noexcept = default;
  function(nullptr_t) noexcept {}
  function(const function& o) {
    if (o.__manage) {
      o.__manage(__detail::__fn_op::copy, __s, &o.__s);
      __call = o.__call;
      __manage = o.__manage;
    }
  }
  function(function&& o) noexcept { __take(o); }
  template<class F, class D = decay_t<F>,
           enable_if_t<__callable<D>() && is_copy_constructible_v<D>, int> = 0>
  function(F f) {
    if (__detail::__fn_null(f))
      return;
    __detail::__fn_target<D>::create(__s, __ac::move(f));
    __call = &__invoke_target<D>;
    __manage = &__detail::__fn_target<D>::manage;
  }
  ~function() { __reset(); }

  function& operator=(const function& o) {
    function(o).swap(*this);
    return *this;
  }
  function& operator=(function&& o) noexcept {
    if (this != &o) {
      __reset();
      __take(o);
    }
    return *this;
  }
  function& operator=(nullptr_t) noexcept {
    __reset();
    return *this;
  }
  template<class F, class D = decay_t<F>, enable_if_t<__callable<D>(), int> = 0>
  function& operator=(F&& f) {
    function(__ac::forward<F>(f)).swap(*this);
    return *this;
  }
  template<class F>
  function& operator=(reference_wrapper<F> f) noexcept {
    function(f).swap(*this);
    return *this;
  }

  void swap(function& o) noexcept {
    function t(__ac::move(o));
    o.__take(*this);
    __take(t);
  }
  explicit operator bool() const noexcept { return __call != nullptr; }
  R operator()(A... a) const {
    if (!__call)
      __detail::__throw_bad_function_call();
    return __call(__s, __ac::forward<A>(a)...);
  }

#if defined(__cpp_rtti) || defined(__GXX_RTTI)
  const type_info& target_type() const noexcept {
    if (!__manage)
      return typeid(void);
    return *static_cast<const type_info*>(__manage(__detail::__fn_op::type, __s, nullptr));
  }
  template<class T> T* target() noexcept {
    if constexpr (is_object_v<T>)
      if (__manage && target_type() == typeid(T))
        return __detail::__fn_target<T>::get(__s);
    return nullptr;
  }
  template<class T> const T* target() const noexcept {
    return const_cast<function*>(this)->template target<T>();
  }
#endif

private:
  void __reset() noexcept {
    if (__manage) {
      Manage m = __manage;
      __manage = nullptr;
      __call = nullptr;
      m(__detail::__fn_op::destroy, __s, nullptr);
    }
  }
  // Moves o's target into this, which must be empty.
  void __take(function& o) noexcept {
    if (o.__manage) {
      o.__manage(__detail::__fn_op::move, __s, &o.__s);
      __call = o.__call;
      __manage = o.__manage;
      o.__call = nullptr;
      o.__manage = nullptr;
    }
  }
};

namespace __detail {
// The signature of a function object's call operator, for deduction.
template<class> struct __call_signature {};
#define __AC_SIG(q)                                               \
  template<class C, class R, class... A>                          \
  struct __call_signature<R (C::*)(A...) q> { using type = R(A...); };
__AC_SIG() __AC_SIG(const) __AC_SIG(&) __AC_SIG(const&)
#ifdef __cpp_noexcept_function_type
__AC_SIG(noexcept) __AC_SIG(const noexcept) __AC_SIG(& noexcept) __AC_SIG(const& noexcept)
#endif
#undef __AC_SIG
}
template<class R, class... A> function(R (*)(A...)) -> function<R(A...)>;
template<class F, class S = typename __detail::__call_signature<decltype(&F::operator())>::type>
function(F) -> function<S>;

template<class R, class... A>
void swap(function<R(A...)>& a, function<R(A...)>& b) noexcept { a.swap(b); }
template<class R, class... A>
bool operator==(const function<R(A...)>& f, nullptr_t) noexcept { return !f; }
template<class R, class... A>
bool operator==(nullptr_t, const function<R(A...)>& f) noexcept { return !f; }
template<class R, class... A>
bool operator!=(const function<R(A...)>& f, nullptr_t) noexcept { return bool(f); }
template<class R, class... A>
bool operator!=(nullptr_t, const function<R(A...)>& f) noexcept { return bool(f); }

__AC_END

#endif
