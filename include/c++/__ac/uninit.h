// The uninitialized_* algorithms of <memory>.
#ifndef _AC_UNINIT_H
#define _AC_UNINIT_H

#include <__ac/alloc.h>

__AC_BEGIN

namespace __detail {
// Destroys what has been constructed unless released.
template<class I>
struct __destroy_guard {
  I first;
  I* cur;
  ~__destroy_guard() {
    if (cur)
      __ac::destroy(first, *cur);
  }
};
}

template<class I, class O>
O uninitialized_copy(I first, I last, O d) {
  using T = __detail::__iter_value<O>;
  if constexpr (__detail::__memmovable<I, O>) {
    return __ac::copy(first, last, d);
  } else {
    O cur = d;
    __detail::__destroy_guard<O> g{d, &cur};
    for (; first != last; ++first, (void)++cur)
      ::new (const_cast<void*>(static_cast<const volatile void*>(__builtin_addressof(*cur))))
          T(*first);
    g.cur = nullptr;
    return cur;
  }
}
template<class I, class N, class O>
O uninitialized_copy_n(I first, N n, O d) {
  using T = __detail::__iter_value<O>;
  O cur = d;
  __detail::__destroy_guard<O> g{d, &cur};
  for (; n > 0; --n, (void)++first, (void)++cur)
    ::new (static_cast<void*>(__builtin_addressof(*cur))) T(*first);
  g.cur = nullptr;
  return cur;
}
template<class I, class O>
O uninitialized_move(I first, I last, O d) {
  return __ac::uninitialized_copy(__ac::make_move_iterator(first),
                                  __ac::make_move_iterator(last), d);
}
template<class I, class N, class O>
pair<I, O> uninitialized_move_n(I first, N n, O d) {
  using T = __detail::__iter_value<O>;
  O cur = d;
  __detail::__destroy_guard<O> g{d, &cur};
  for (; n > 0; --n, (void)++first, (void)++cur)
    ::new (static_cast<void*>(__builtin_addressof(*cur))) T(__ac::move(*first));
  g.cur = nullptr;
  return pair<I, O>(first, cur);
}
template<class I, class T>
void uninitialized_fill(I first, I last, const T& v) {
  using V = __detail::__iter_value<I>;
  I cur = first;
  __detail::__destroy_guard<I> g{first, &cur};
  for (; cur != last; ++cur)
    ::new (static_cast<void*>(__builtin_addressof(*cur))) V(v);
  g.cur = nullptr;
}
template<class I, class N, class T>
I uninitialized_fill_n(I first, N n, const T& v) {
  using V = __detail::__iter_value<I>;
  I cur = first;
  __detail::__destroy_guard<I> g{first, &cur};
  for (; n > 0; --n, (void)++cur)
    ::new (static_cast<void*>(__builtin_addressof(*cur))) V(v);
  g.cur = nullptr;
  return cur;
}
template<class I, class N>
I uninitialized_value_construct_n(I first, N n) {
  using V = __detail::__iter_value<I>;
  I cur = first;
  __detail::__destroy_guard<I> g{first, &cur};
  for (; n > 0; --n, (void)++cur)
    ::new (static_cast<void*>(__builtin_addressof(*cur))) V();
  g.cur = nullptr;
  return cur;
}
template<class I, class N>
I uninitialized_default_construct_n(I first, N n) {
  using V = __detail::__iter_value<I>;
  I cur = first;
  __detail::__destroy_guard<I> g{first, &cur};
  for (; n > 0; --n, (void)++cur)
    ::new (static_cast<void*>(__builtin_addressof(*cur))) V;
  g.cur = nullptr;
  return cur;
}
template<class I>
void uninitialized_value_construct(I first, I last) {
  __ac::uninitialized_value_construct_n(first, __ac::distance(first, last));
}
template<class I>
void uninitialized_default_construct(I first, I last) {
  __ac::uninitialized_default_construct_n(first, __ac::distance(first, last));
}

__AC_END

#endif
