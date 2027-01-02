// A reference to and an iterator over the bits of an array of words.
#ifndef _AC_BIT_ITERATOR_H
#define _AC_BIT_ITERATOR_H

#include <__ac/iterator_base.h>
#include <__ac/three_way.h>

__AC_BEGIN
namespace __detail {

using __word = size_t;
inline constexpr size_t __word_bits = sizeof(__word) * 8;

class __bit_ref {
  __word* __p;
  __word __mask;

public:
  __bit_ref(__word* p, size_t bit) noexcept : __p(p), __mask(__word(1) << bit) {}
  __bit_ref(const __bit_ref&) = default;
  operator bool() const noexcept { return (*__p & __mask) != 0; }
  bool operator~() const noexcept { return (*__p & __mask) == 0; }
  __bit_ref& operator=(bool v) noexcept {
    if (v)
      *__p |= __mask;
    else
      *__p &= ~__mask;
    return *this;
  }
  __bit_ref& operator=(const __bit_ref& o) noexcept { return *this = bool(o); }
  __bit_ref& flip() noexcept {
    *__p ^= __mask;
    return *this;
  }
  friend void swap(__bit_ref a, __bit_ref b) noexcept {
    bool t = a;
    a = bool(b);
    b = t;
  }
  friend void swap(__bit_ref a, bool& b) noexcept {
    bool t = a;
    a = b;
    b = t;
  }
  friend void swap(bool& a, __bit_ref b) noexcept {
    bool t = a;
    a = bool(b);
    b = t;
  }
};

template<bool Const>
class __bit_iterator {
  using Word = conditional_t<Const, const __word, __word>;
  Word* __w = nullptr;
  size_t __i = 0;
  template<bool> friend class __bit_iterator;

public:
  using iterator_category = random_access_iterator_tag;
  using value_type = bool;
  using difference_type = ptrdiff_t;
  using pointer = void;
  using reference = conditional_t<Const, bool, __bit_ref>;

  __bit_iterator() = default;
  __bit_iterator(Word* base, size_t i) noexcept : __w(base), __i(i) {}
  template<bool C = Const, enable_if_t<C, int> = 0>
  __bit_iterator(const __bit_iterator<false>& o) noexcept : __w(o.__w), __i(o.__i) {}

  size_t index() const noexcept { return __i; }
  reference operator*() const noexcept {
    if constexpr (Const)
      return (__w[__i / __word_bits] >> (__i % __word_bits)) & 1;
    else
      return __bit_ref(__w + __i / __word_bits, __i % __word_bits);
  }
  reference operator[](difference_type n) const noexcept { return *(*this + n); }
  __bit_iterator& operator++() noexcept {
    ++__i;
    return *this;
  }
  __bit_iterator operator++(int) noexcept {
    __bit_iterator t = *this;
    ++__i;
    return t;
  }
  __bit_iterator& operator--() noexcept {
    --__i;
    return *this;
  }
  __bit_iterator operator--(int) noexcept {
    __bit_iterator t = *this;
    --__i;
    return t;
  }
  __bit_iterator& operator+=(difference_type n) noexcept {
    __i += n;
    return *this;
  }
  __bit_iterator& operator-=(difference_type n) noexcept {
    __i -= n;
    return *this;
  }
  friend __bit_iterator operator+(__bit_iterator a, difference_type n) noexcept { return a += n; }
  friend __bit_iterator operator+(difference_type n, __bit_iterator a) noexcept { return a += n; }
  friend __bit_iterator operator-(__bit_iterator a, difference_type n) noexcept { return a -= n; }
  friend difference_type operator-(const __bit_iterator& a, const __bit_iterator& b) noexcept {
    return static_cast<difference_type>(a.__i - b.__i);
  }
  friend bool operator==(const __bit_iterator& a, const __bit_iterator& b) noexcept {
    return a.__i == b.__i;
  }
  friend bool operator!=(const __bit_iterator& a, const __bit_iterator& b) noexcept {
    return a.__i != b.__i;
  }
#if __AC_CXX20
  friend strong_ordering operator<=>(const __bit_iterator& a, const __bit_iterator& b) noexcept {
    return a.__i <=> b.__i;
  }
#endif
  friend bool operator<(const __bit_iterator& a, const __bit_iterator& b) noexcept {
    return a.__i < b.__i;
  }
  friend bool operator>(const __bit_iterator& a, const __bit_iterator& b) noexcept {
    return a.__i > b.__i;
  }
  friend bool operator<=(const __bit_iterator& a, const __bit_iterator& b) noexcept {
    return a.__i <= b.__i;
  }
  friend bool operator>=(const __bit_iterator& a, const __bit_iterator& b) noexcept {
    return a.__i >= b.__i;
  }
};

}
__AC_END

#endif
