// Iterators that insert. <string>, <vector> and <algorithm> have them too:
// programs rely on it, as with libstdc++.
#ifndef _AC_INSERT_ITERATOR_H
#define _AC_INSERT_ITERATOR_H

#include <__ac/iterator_base.h>

__AC_BEGIN

template<class C>
class back_insert_iterator {
protected:
  C* container;

public:
  using iterator_category = output_iterator_tag;
  using value_type = void;
  using difference_type = ptrdiff_t;
  using pointer = void;
  using reference = void;
  using container_type = C;

  __AC_CONSTEXPR20 explicit back_insert_iterator(C& c) : container(__builtin_addressof(c)) {}
  __AC_CONSTEXPR20 back_insert_iterator& operator=(const typename C::value_type& v) {
    container->push_back(v);
    return *this;
  }
  __AC_CONSTEXPR20 back_insert_iterator& operator=(typename C::value_type&& v) {
    container->push_back(__ac::move(v));
    return *this;
  }
  __AC_CONSTEXPR20 back_insert_iterator& operator*() { return *this; }
  __AC_CONSTEXPR20 back_insert_iterator& operator++() { return *this; }
  __AC_CONSTEXPR20 back_insert_iterator operator++(int) { return *this; }
};
template<class C> __AC_CONSTEXPR20 back_insert_iterator<C> back_inserter(C& c) {
  return back_insert_iterator<C>(c);
}

template<class C>
class front_insert_iterator {
protected:
  C* container;

public:
  using iterator_category = output_iterator_tag;
  using value_type = void;
  using difference_type = ptrdiff_t;
  using pointer = void;
  using reference = void;
  using container_type = C;

  explicit front_insert_iterator(C& c) : container(__builtin_addressof(c)) {}
  front_insert_iterator& operator=(const typename C::value_type& v) {
    container->push_front(v);
    return *this;
  }
  front_insert_iterator& operator=(typename C::value_type&& v) {
    container->push_front(__ac::move(v));
    return *this;
  }
  front_insert_iterator& operator*() { return *this; }
  front_insert_iterator& operator++() { return *this; }
  front_insert_iterator operator++(int) { return *this; }
};
template<class C> front_insert_iterator<C> front_inserter(C& c) {
  return front_insert_iterator<C>(c);
}

template<class C>
class insert_iterator {
protected:
  C* container;
  typename C::iterator iter;

public:
  using iterator_category = output_iterator_tag;
  using value_type = void;
  using difference_type = ptrdiff_t;
  using pointer = void;
  using reference = void;
  using container_type = C;

  insert_iterator(C& c, typename C::iterator i) : container(__builtin_addressof(c)), iter(i) {}
  insert_iterator& operator=(const typename C::value_type& v) {
    iter = container->insert(iter, v);
    ++iter;
    return *this;
  }
  insert_iterator& operator=(typename C::value_type&& v) {
    iter = container->insert(iter, __ac::move(v));
    ++iter;
    return *this;
  }
  insert_iterator& operator*() { return *this; }
  insert_iterator& operator++() { return *this; }
  insert_iterator& operator++(int) { return *this; }
};
template<class C> insert_iterator<C> inserter(C& c, typename C::iterator i) {
  return insert_iterator<C>(c, i);
}

// The stream iterators work once <istream>, <ostream> or <streambuf> is there.

__AC_END

#endif
