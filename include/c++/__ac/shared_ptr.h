// shared_ptr, weak_ptr and enable_shared_from_this.
#ifndef _AC_SHARED_PTR_H
#define _AC_SHARED_PTR_H

#include <__ac/alloc.h>
#include <__ac/refwrap.h>
#include <__ac/three_way.h>
#include <__ac/unique_ptr.h>
#include <cstdint>
#include <iosfwd>
#include <typeinfo>
#if __has_include(<sys/single_threaded.h>) && (!defined(__ANDROID__) || __ANDROID_API__ >= 35)
#include <sys/single_threaded.h>
#define __AC_SINGLE_THREADED __libc_single_threaded
#else
#define __AC_SINGLE_THREADED false
#endif

__AC_BEGIN

class bad_weak_ptr : public exception {
public:
  bad_weak_ptr() noexcept = default;
  ~bad_weak_ptr() noexcept override;
  const char* what() const noexcept override;
};

namespace __detail {
[[noreturn]] void __throw_bad_weak_ptr();

// Adds to a count and returns what it was: with a locked instruction only if the
// process has had a second thread.
inline int __ref_add(int& r, int n, int order) noexcept {
  if (__AC_SINGLE_THREADED) {
    int old = r;
    r = old + n;
    return old;
  }
  return order == __ATOMIC_RELAXED ? __atomic_fetch_add(&r, n, __ATOMIC_RELAXED)
                                   : __atomic_fetch_add(&r, n, __ATOMIC_ACQ_REL);
}

// The control block. The weak count includes one for all the shared owners.
class __ref_count {
  int __shared = 1;
  int __weak = 1;

public:
  virtual ~__ref_count();
  virtual void __dispose() noexcept = 0;   // destroys the object
  virtual void __destroy() noexcept = 0;   // destroys the block
  virtual void* __deleter(const type_info&) noexcept;

  void __add_shared() noexcept { __ref_add(__shared, 1, __ATOMIC_RELAXED); }
  void __add_weak() noexcept { __ref_add(__weak, 1, __ATOMIC_RELAXED); }
  bool __lock_shared() noexcept {
    int n = __atomic_load_n(&__shared, __ATOMIC_RELAXED);
    do
      if (n == 0)
        return false;
    while (!__atomic_compare_exchange_n(&__shared, &n, n + 1, true, __ATOMIC_ACQ_REL,
                                        __ATOMIC_RELAXED));
    return true;
  }
  void __release_shared() noexcept {
    if (__ref_add(__shared, -1, __ATOMIC_ACQ_REL) == 1) {
      __dispose();
      __release_weak();
    }
  }
  void __release_weak() noexcept {
    if (__ref_add(__weak, -1, __ATOMIC_ACQ_REL) == 1)
      __destroy();
  }
  long __use_count() const noexcept { return __atomic_load_n(&__shared, __ATOMIC_RELAXED); }
};

// A block for a pointer with a deleter and an allocator.
template<class P, class D, class A>
class __ref_pointer final : public __ref_count {
  __ebo<D, 0> __d;
  __ebo<A, 1> __a;
  P __p;

public:
  __ref_pointer(P p, D d, const A& a) : __d(0, __ac::move(d)), __a(0, a), __p(p) {}
  void __dispose() noexcept override { __d.__get()(__p); }
  void __destroy() noexcept override {
    using B = typename allocator_traits<A>::template rebind_alloc<__ref_pointer>;
    B b(__a.__get());
    this->~__ref_pointer();
    allocator_traits<B>::deallocate(b, this, 1);
  }
  void* __deleter(const type_info& t) noexcept override {
#if defined(__cpp_rtti) || defined(__GXX_RTTI)
    if (t == typeid(D))
      return __builtin_addressof(__d.__get());
#endif
    (void)t;
    return nullptr;
  }
};

// A block holding the object itself (make_shared).
template<class T, class A>
class __ref_inline final : public __ref_count {
  __ebo<A, 1> __a;

public:
  union { T __value; };

  template<class... Args>
  explicit __ref_inline(const A& a, Args&&... args) : __a(0, a) {
    allocator_traits<A>::construct(__a.__get(), __builtin_addressof(__value),
                                   __ac::forward<Args>(args)...);
  }
  ~__ref_inline() override {}
  void __dispose() noexcept override {
    allocator_traits<A>::destroy(__a.__get(), __builtin_addressof(__value));
  }
  void __destroy() noexcept override {
    using B = typename allocator_traits<A>::template rebind_alloc<__ref_inline>;
    B b(__a.__get());
    this->~__ref_inline();
    allocator_traits<B>::deallocate(b, this, 1);
  }
};

// Allocates and constructs a block, freeing the memory if that throws.
template<class Block, class A, class... Args>
Block* __new_block(const A& a, Args&&... args) {
  using B = typename allocator_traits<A>::template rebind_alloc<Block>;
  B b(a);
  Block* p = allocator_traits<B>::allocate(b, 1);
  __AC_TRY {
    ::new (static_cast<void*>(p)) Block(__ac::forward<Args>(args)...);
  }
  __AC_CATCH_ALL {
    allocator_traits<B>::deallocate(b, p, 1);
    __AC_RETHROW;
  }
  return p;
}
}

template<class T> class shared_ptr;
template<class T> class weak_ptr;
template<class T> class enable_shared_from_this;

template<class T>
class shared_ptr {
public:
  using element_type = remove_extent_t<T>;
  using weak_type = weak_ptr<T>;

private:
  element_type* __p = nullptr;
  __detail::__ref_count* __c = nullptr;

  template<class U> friend class shared_ptr;
  template<class U> friend class weak_ptr;

  // May Y* be owned by (or converted to) a shared_ptr<T>?
  // A function, so that only the branch for this T is formed.
  template<class Y> static constexpr bool __from_raw_test() {
    if constexpr (is_array_v<T>)
      return is_convertible_v<Y (*)[], element_type (*)[]>;
    else
      return is_convertible_v<Y*, T*>;
  }
  template<class Y> static constexpr bool __from_raw = __from_raw_test<Y>();
  template<class Y> static constexpr bool __compatible =
      is_convertible_v<typename shared_ptr<Y>::element_type*, element_type*>;

  template<class Y>
  void __enable(Y* p) noexcept {
    __enable_weak_this(p, p);
  }
  template<class Y, class U>
  enable_if_t<is_convertible_v<Y*, const enable_shared_from_this<U>*>>   // not a private base
  __enable_weak_this(const enable_shared_from_this<U>* base, Y* p) noexcept {
    if (base && base->__weak_this.expired())
      base->__weak_this =
          shared_ptr<U>(*this, const_cast<U*>(static_cast<const U*>(p)));
  }
  void __enable_weak_this(...) noexcept {}

  template<class Y, class D, class A>
  void __adopt(Y p, D d, const A& a) {
    using Block = __detail::__ref_pointer<Y, D, A>;
    __AC_TRY {
      __c = __detail::__new_block<Block>(a, p, __ac::move(d), a);
    }
    __AC_CATCH_ALL {
      d(p);
      __AC_RETHROW;
    }
  }

public:
  constexpr shared_ptr() noexcept = default;
  constexpr shared_ptr(nullptr_t) noexcept {}

  template<class Y, enable_if_t<__from_raw<Y>, int> = 0>
  explicit shared_ptr(Y* p) : __p(p) {
    using D = conditional_t<is_array_v<T>, default_delete<Y[]>, default_delete<Y>>;
    __adopt(p, D(), allocator<Y>());
    if constexpr (!is_array_v<T>)
      __enable(p);
  }
  template<class Y, class D, enable_if_t<__from_raw<Y>, int> = 0>
  shared_ptr(Y* p, D d) : __p(p) {
    __adopt(p, __ac::move(d), allocator<Y>());
    if constexpr (!is_array_v<T>)
      __enable(p);
  }
  template<class Y, class D, class A, enable_if_t<__from_raw<Y>, int> = 0>
  shared_ptr(Y* p, D d, A a) : __p(p) {
    __adopt(p, __ac::move(d), a);
    if constexpr (!is_array_v<T>)
      __enable(p);
  }
  template<class D>
  shared_ptr(nullptr_t p, D d) {
    __adopt(p, __ac::move(d), allocator<char>());
  }
  template<class D, class A>
  shared_ptr(nullptr_t p, D d, A a) {
    __adopt(p, __ac::move(d), a);
  }

  // Aliasing: shares ownership with r but points at p.
  template<class Y>
  shared_ptr(const shared_ptr<Y>& r, element_type* p) noexcept : __p(p), __c(r.__c) {
    if (__c)
      __c->__add_shared();
  }
  shared_ptr(const shared_ptr& r) noexcept : __p(r.__p), __c(r.__c) {
    if (__c)
      __c->__add_shared();
  }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  shared_ptr(const shared_ptr<Y>& r) noexcept : __p(r.__p), __c(r.__c) {
    if (__c)
      __c->__add_shared();
  }
  shared_ptr(shared_ptr&& r) noexcept : __p(r.__p), __c(r.__c) {
    r.__p = nullptr;
    r.__c = nullptr;
  }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  shared_ptr(shared_ptr<Y>&& r) noexcept : __p(r.__p), __c(r.__c) {
    r.__p = nullptr;
    r.__c = nullptr;
  }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  explicit shared_ptr(const weak_ptr<Y>& r) : __p(r.__p), __c(r.__c) {
    if (!__c || !__c->__lock_shared())
      __detail::__throw_bad_weak_ptr();
  }
  template<class Y, class D,
           enable_if_t<is_convertible_v<typename unique_ptr<Y, D>::pointer, element_type*>,
                       int> = 0>
  shared_ptr(unique_ptr<Y, D>&& r) {
    auto p = r.get();
    if (!p)
      return;
    if constexpr (is_reference_v<D>)
      __adopt_unique(p, reference_wrapper<remove_reference_t<D>>(r.get_deleter()));
    else
      __adopt_unique(p, r.get_deleter());
    __p = p;
    r.release();
    if constexpr (!is_array_v<T>)
      __enable(p);
  }

  ~shared_ptr() {
    if (__c)
      __c->__release_shared();
  }

  shared_ptr& operator=(const shared_ptr& r) noexcept {
    // With the same owner the counts stay as they are.
    if (__c == r.__c)
      __p = r.__p;
    else
      shared_ptr(r).swap(*this);
    return *this;
  }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  shared_ptr& operator=(const shared_ptr<Y>& r) noexcept {
    if (__c == r.__c)
      __p = r.__p;
    else
      shared_ptr(r).swap(*this);
    return *this;
  }
  shared_ptr& operator=(shared_ptr&& r) noexcept {
    shared_ptr(__ac::move(r)).swap(*this);
    return *this;
  }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  shared_ptr& operator=(shared_ptr<Y>&& r) noexcept {
    shared_ptr(__ac::move(r)).swap(*this);
    return *this;
  }
  template<class Y, class D>
  shared_ptr& operator=(unique_ptr<Y, D>&& r) {
    shared_ptr(__ac::move(r)).swap(*this);
    return *this;
  }

  void reset() noexcept { shared_ptr().swap(*this); }
  template<class Y> void reset(Y* p) { shared_ptr(p).swap(*this); }
  template<class Y, class D> void reset(Y* p, D d) { shared_ptr(p, __ac::move(d)).swap(*this); }
  template<class Y, class D, class A> void reset(Y* p, D d, A a) {
    shared_ptr(p, __ac::move(d), a).swap(*this);
  }
  void swap(shared_ptr& r) noexcept {
    element_type* p = __p;
    __p = r.__p;
    r.__p = p;
    __detail::__ref_count* c = __c;
    __c = r.__c;
    r.__c = c;
  }

  element_type* get() const noexcept { return __p; }
  add_lvalue_reference_t<element_type> operator*() const noexcept { return *__p; }
  element_type* operator->() const noexcept { return __p; }
  add_lvalue_reference_t<element_type> operator[](ptrdiff_t i) const { return __p[i]; }
  long use_count() const noexcept { return __c ? __c->__use_count() : 0; }
  explicit operator bool() const noexcept { return __p != nullptr; }
  template<class U> bool owner_before(const shared_ptr<U>& r) const noexcept {
    return less<__detail::__ref_count*>()(__c, r.__c);
  }
  template<class U> bool owner_before(const weak_ptr<U>& r) const noexcept {
    return less<__detail::__ref_count*>()(__c, r.__c);
  }

  // Used by make_shared and get_deleter.
  void __set(element_type* p, __detail::__ref_count* c) noexcept {
    __p = p;
    __c = c;
    if constexpr (!is_array_v<T>)
      __enable(p);
  }
  __detail::__ref_count* __control() const noexcept { return __c; }

private:
  template<class P, class D>
  void __adopt_unique(P p, D&& d) {
    using Dv = decay_t<D>;
    using A = allocator<char>;
    using Block = __detail::__ref_pointer<P, Dv, A>;
    // The unique_ptr keeps the object if this throws.
    __c = __detail::__new_block<Block>(A(), p, Dv(__ac::forward<D>(d)), A());
  }
};

template<class T>
class weak_ptr {
public:
  using element_type = remove_extent_t<T>;

private:
  element_type* __p = nullptr;
  __detail::__ref_count* __c = nullptr;

  template<class U> friend class shared_ptr;
  template<class U> friend class weak_ptr;
  template<class Y> static constexpr bool __compatible =
      is_convertible_v<typename weak_ptr<Y>::element_type*, element_type*>;

  void __share(element_type* p, __detail::__ref_count* c) noexcept {
    __p = p;
    __c = c;
    if (c)
      c->__add_weak();
  }

public:
  constexpr weak_ptr() noexcept = default;
  weak_ptr(const weak_ptr& r) noexcept { __share(r.__p, r.__c); }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  weak_ptr(const weak_ptr<Y>& r) noexcept {
    // r.__p may be dead: convert it only while the object is held.
    __share(r.lock().get(), r.__c);
  }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  weak_ptr(const shared_ptr<Y>& r) noexcept { __share(r.__p, r.__c); }
  weak_ptr(weak_ptr&& r) noexcept : __p(r.__p), __c(r.__c) {
    r.__p = nullptr;
    r.__c = nullptr;
  }
  ~weak_ptr() {
    if (__c)
      __c->__release_weak();
  }
  weak_ptr& operator=(const weak_ptr& r) noexcept {
    weak_ptr(r).swap(*this);
    return *this;
  }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  weak_ptr& operator=(const weak_ptr<Y>& r) noexcept {
    weak_ptr(r).swap(*this);
    return *this;
  }
  template<class Y, enable_if_t<__compatible<Y>, int> = 0>
  weak_ptr& operator=(const shared_ptr<Y>& r) noexcept {
    weak_ptr(r).swap(*this);
    return *this;
  }
  weak_ptr& operator=(weak_ptr&& r) noexcept {
    weak_ptr(__ac::move(r)).swap(*this);
    return *this;
  }
  void swap(weak_ptr& r) noexcept {
    element_type* p = __p;
    __p = r.__p;
    r.__p = p;
    __detail::__ref_count* c = __c;
    __c = r.__c;
    r.__c = c;
  }
  void reset() noexcept { weak_ptr().swap(*this); }
  long use_count() const noexcept { return __c ? __c->__use_count() : 0; }
  bool expired() const noexcept { return use_count() == 0; }
  shared_ptr<T> lock() const noexcept {
    shared_ptr<T> s;
    if (__c && __c->__lock_shared()) {
      s.__p = __p;
      s.__c = __c;
    }
    return s;
  }
  template<class U> bool owner_before(const shared_ptr<U>& r) const noexcept {
    return less<__detail::__ref_count*>()(__c, r.__c);
  }
  template<class U> bool owner_before(const weak_ptr<U>& r) const noexcept {
    return less<__detail::__ref_count*>()(__c, r.__c);
  }
};

template<class T> shared_ptr(weak_ptr<T>) -> shared_ptr<T>;
template<class T, class D> shared_ptr(unique_ptr<T, D>) -> shared_ptr<T>;
template<class T> weak_ptr(shared_ptr<T>) -> weak_ptr<T>;

template<class T>
class enable_shared_from_this {
  template<class U> friend class shared_ptr;
  mutable weak_ptr<T> __weak_this;

protected:
  constexpr enable_shared_from_this() noexcept = default;
  enable_shared_from_this(const enable_shared_from_this&) noexcept {}
  enable_shared_from_this& operator=(const enable_shared_from_this&) noexcept { return *this; }
  ~enable_shared_from_this() = default;

public:
  shared_ptr<T> shared_from_this() { return shared_ptr<T>(__weak_this); }
  shared_ptr<const T> shared_from_this() const { return shared_ptr<const T>(__weak_this); }
  weak_ptr<T> weak_from_this() noexcept { return __weak_this; }
  weak_ptr<const T> weak_from_this() const noexcept { return __weak_this; }
};

template<class T, class A, class... Args>
enable_if_t<!is_array_v<T>, shared_ptr<T>> allocate_shared(const A& a, Args&&... args) {
  using V = remove_cv_t<T>;
  using VA = typename allocator_traits<A>::template rebind_alloc<V>;
  using Block = __detail::__ref_inline<V, VA>;
  VA va(a);
  Block* b = __detail::__new_block<Block>(a, va, __ac::forward<Args>(args)...);
  shared_ptr<T> s;
  s.__set(__builtin_addressof(b->__value), b);
  return s;
}
template<class T, class... Args>
enable_if_t<!is_array_v<T>, shared_ptr<T>> make_shared(Args&&... args) {
  return __ac::allocate_shared<T>(allocator<remove_cv_t<T>>(), __ac::forward<Args>(args)...);
}

#if __AC_CXX20
// Arrays; those with more than one dimension are not here.
namespace __detail {
template<class E> struct __array_delete {
  size_t n;
  void operator()(E* p) const {
    allocator<E> a;
    __alloc_destroy(a, p, p + n);
    a.deallocate(p, n);
  }
};
template<class T> requires(!is_array_v<remove_extent_t<T>>)
shared_ptr<T> __shared_array(size_t n, const auto&... value) {
  using E = remove_cv_t<remove_extent_t<T>>;
  allocator<E> a;
  E* p = a.allocate(n);
  __AC_TRY { __uninit_fill(a, p, n, value...); }
  __AC_CATCH_ALL {
    a.deallocate(p, n);
    __AC_RETHROW;
  }
  return shared_ptr<T>(p, __array_delete<E>{n});
}
}
template<class T> requires is_unbounded_array_v<T>
shared_ptr<T> make_shared(size_t n) { return __detail::__shared_array<T>(n); }
template<class T> requires is_unbounded_array_v<T>
shared_ptr<T> make_shared(size_t n, const remove_extent_t<T>& v) { return __detail::__shared_array<T>(n, v); }
template<class T> requires is_bounded_array_v<T>
shared_ptr<T> make_shared() { return __detail::__shared_array<T>(extent_v<T>); }
template<class T> requires is_bounded_array_v<T>
shared_ptr<T> make_shared(const remove_extent_t<T>& v) { return __detail::__shared_array<T>(extent_v<T>, v); }

template<class T> requires(!is_array_v<T>)
shared_ptr<T> make_shared_for_overwrite() { return shared_ptr<T>(new T); }
template<class T> requires is_unbounded_array_v<T>
shared_ptr<T> make_shared_for_overwrite(size_t n) { return shared_ptr<T>(new remove_extent_t<T>[n]); }
template<class T> requires is_bounded_array_v<T>
shared_ptr<T> make_shared_for_overwrite() { return shared_ptr<T>(new remove_extent_t<T>[extent_v<T>]); }
#endif

template<class T, class U>
shared_ptr<T> static_pointer_cast(const shared_ptr<U>& r) noexcept {
  return shared_ptr<T>(r, static_cast<typename shared_ptr<T>::element_type*>(r.get()));
}
template<class T, class U>
shared_ptr<T> const_pointer_cast(const shared_ptr<U>& r) noexcept {
  return shared_ptr<T>(r, const_cast<typename shared_ptr<T>::element_type*>(r.get()));
}
template<class T, class U>
shared_ptr<T> reinterpret_pointer_cast(const shared_ptr<U>& r) noexcept {
  return shared_ptr<T>(r, reinterpret_cast<typename shared_ptr<T>::element_type*>(r.get()));
}
#if defined(__cpp_rtti) || defined(__GXX_RTTI)
template<class T, class U>
shared_ptr<T> dynamic_pointer_cast(const shared_ptr<U>& r) noexcept {
  if (auto p = dynamic_cast<typename shared_ptr<T>::element_type*>(r.get()))
    return shared_ptr<T>(r, p);
  return shared_ptr<T>();
}
template<class D, class T>
D* get_deleter(const shared_ptr<T>& p) noexcept {
  auto c = p.__control();
  return c ? static_cast<D*>(c->__deleter(typeid(D))) : nullptr;
}
#endif

template<class T> void swap(shared_ptr<T>& a, shared_ptr<T>& b) noexcept { a.swap(b); }
template<class T> void swap(weak_ptr<T>& a, weak_ptr<T>& b) noexcept { a.swap(b); }

template<class T, class U>
bool operator==(const shared_ptr<T>& a, const shared_ptr<U>& b) noexcept {
  return a.get() == b.get();
}
template<class T, class U>
bool operator!=(const shared_ptr<T>& a, const shared_ptr<U>& b) noexcept {
  return a.get() != b.get();
}
#if __AC_CXX20
template<class T, class U>
strong_ordering operator<=>(const shared_ptr<T>& a, const shared_ptr<U>& b) noexcept {
  return compare_three_way()(a.get(), b.get());
}
template<class T>
strong_ordering operator<=>(const shared_ptr<T>& a, nullptr_t) noexcept {
  return compare_three_way()(a.get(), static_cast<typename shared_ptr<T>::element_type*>(nullptr));
}
#endif
template<class T, class U>
bool operator<(const shared_ptr<T>& a, const shared_ptr<U>& b) noexcept {
  return less<>()(a.get(), b.get());
}
template<class T, class U>
bool operator>(const shared_ptr<T>& a, const shared_ptr<U>& b) noexcept { return b < a; }
template<class T, class U>
bool operator<=(const shared_ptr<T>& a, const shared_ptr<U>& b) noexcept { return !(b < a); }
template<class T, class U>
bool operator>=(const shared_ptr<T>& a, const shared_ptr<U>& b) noexcept { return !(a < b); }
template<class T> bool operator==(const shared_ptr<T>& a, nullptr_t) noexcept { return !a; }
template<class T> bool operator==(nullptr_t, const shared_ptr<T>& a) noexcept { return !a; }
template<class T> bool operator!=(const shared_ptr<T>& a, nullptr_t) noexcept { return bool(a); }
template<class T> bool operator!=(nullptr_t, const shared_ptr<T>& a) noexcept { return bool(a); }

template<class C, class Tr, class T>
basic_ostream<C, Tr>& operator<<(basic_ostream<C, Tr>& os, const shared_ptr<T>& p) {
  return os << p.get();
}

template<class T> struct owner_less;
template<> struct owner_less<void> {
  using is_transparent = void;
  template<class A, class B> bool operator()(const A& a, const B& b) const noexcept {
    return a.owner_before(b);
  }
};
template<class T> struct owner_less<shared_ptr<T>> : owner_less<void> {};
template<class T> struct owner_less<weak_ptr<T>> : owner_less<void> {};

template<class T> struct hash<shared_ptr<T>> {
  size_t operator()(const shared_ptr<T>& p) const noexcept {
    return hash<typename shared_ptr<T>::element_type*>()(p.get());
  }
};

// Atomic access to shared_ptr objects: a lock chosen by the address. What is
// replaced is destroyed when the lock is free again. The order is always
// memory_order_seq_cst; <atomic> has the type of the last parameters.
struct __sp_lock {
  bool* __flag;
  explicit __sp_lock(const void* p) noexcept {
    static bool __locks[32];
    __flag = &__locks[(reinterpret_cast<uintptr_t>(p) >> 4) % 32];
    while (__atomic_test_and_set(__flag, __ATOMIC_SEQ_CST))
      while (__atomic_load_n(__flag, __ATOMIC_RELAXED)) {}
  }
  __sp_lock(const __sp_lock&) = delete;
  ~__sp_lock() { __atomic_clear(__flag, __ATOMIC_SEQ_CST); }
};
template<class T> bool atomic_is_lock_free(const shared_ptr<T>*) { return false; }
template<class T> shared_ptr<T> atomic_load(const shared_ptr<T>* p) {
  __sp_lock __l(p);
  return *p;
}
template<class T> shared_ptr<T> atomic_exchange(shared_ptr<T>* p, shared_ptr<T> r) {
  __sp_lock __l(p);
  p->swap(r);
  return r;
}
template<class T> void atomic_store(shared_ptr<T>* p, shared_ptr<T> r) {
  __sp_lock __l(p);
  p->swap(r);
}
template<class T>
bool atomic_compare_exchange_strong(shared_ptr<T>* p, shared_ptr<T>* expected, shared_ptr<T> r) {
  shared_ptr<T> __old;
  {
    __sp_lock __l(p);
    if (*p == *expected && !p->owner_before(*expected) && !expected->owner_before(*p)) {
      p->swap(r);
      return true;
    }
    __old = *p;
  }
  expected->swap(__old);
  return false;
}
template<class T>
bool atomic_compare_exchange_weak(shared_ptr<T>* p, shared_ptr<T>* expected, shared_ptr<T> r) {
  return __ac::atomic_compare_exchange_strong(p, expected, __ac::move(r));
}
template<class T, class O> shared_ptr<T> atomic_load_explicit(const shared_ptr<T>* p, O) {
  return __ac::atomic_load(p);
}
template<class T, class O> void atomic_store_explicit(shared_ptr<T>* p, shared_ptr<T> r, O) {
  __ac::atomic_store(p, __ac::move(r));
}
template<class T, class O>
shared_ptr<T> atomic_exchange_explicit(shared_ptr<T>* p, shared_ptr<T> r, O) {
  return __ac::atomic_exchange(p, __ac::move(r));
}
template<class T, class O>
bool atomic_compare_exchange_strong_explicit(shared_ptr<T>* p, shared_ptr<T>* e, shared_ptr<T> r, O, O) {
  return __ac::atomic_compare_exchange_strong(p, e, __ac::move(r));
}
template<class T, class O>
bool atomic_compare_exchange_weak_explicit(shared_ptr<T>* p, shared_ptr<T>* e, shared_ptr<T> r, O, O) {
  return __ac::atomic_compare_exchange_strong(p, e, __ac::move(r));
}

__AC_END

#endif
