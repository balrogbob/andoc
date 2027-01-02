// Iterator tags and traits, the iterator adaptors and range access.
#ifndef _AC_ITERATOR_BASE_H
#define _AC_ITERATOR_BASE_H

#include <__ac/wrap_iter.h>
#include <__ac/move.h>
#include <__ac/three_way.h>
#include <initializer_list>

__AC_BEGIN

struct input_iterator_tag {};
struct output_iterator_tag {};
struct forward_iterator_tag : input_iterator_tag {};
struct bidirectional_iterator_tag : forward_iterator_tag {};
struct random_access_iterator_tag : bidirectional_iterator_tag {};
#if __AC_CXX20
struct contiguous_iterator_tag : random_access_iterator_tag {};
#endif

template<class Category, class T, class Distance = ptrdiff_t, class Pointer = T*,
         class Reference = T&>
struct iterator {
  using iterator_category = Category;
  using value_type = T;
  using difference_type = Distance;
  using pointer = Pointer;
  using reference = Reference;
};

namespace __detail {
template<class I, class = void> struct __iter_pointer { using type = void; };
template<class I> struct __iter_pointer<I, void_t<typename I::pointer>> {
  using type = typename I::pointer;
};
template<class I, class = void> struct __iter_traits {};
template<class I>
struct __iter_traits<I, void_t<typename I::iterator_category, typename I::value_type,
                               typename I::difference_type, typename I::reference>> {
  using iterator_category = typename I::iterator_category;
  using value_type = typename I::value_type;
  using difference_type = typename I::difference_type;
  using pointer = typename __iter_pointer<I>::type;
  using reference = typename I::reference;
};
#if __AC_CXX20
// An iterator that leaves some of the five member types out: what it can do
// tells the category.
template<class I> concept __few_types =
  !requires { typename I::iterator_category; typename I::reference; } && requires(I& i) {
    typename I::value_type;
    typename I::difference_type;
    *i;
    ++i;
  };
template<class I> concept __steps_forward = requires(const I& a) {
  I();
  bool(a == a);
  requires is_reference_v<decltype(*a)>;
};
template<class I> concept __steps_back = __steps_forward<I> && requires(I& i) { --i; i--; };
template<class I> concept __jumps = __steps_back<I> && requires(I& i, typename I::difference_type n) {
  i += n;
  i[n];
  bool(i < i);
  i - i;
};
template<class I> constexpr auto __deduced_category() {
  if constexpr (requires { typename I::iterator_category; }) return typename I::iterator_category();
  else if constexpr (__jumps<I>) return random_access_iterator_tag();
  else if constexpr (__steps_back<I>) return bidirectional_iterator_tag();
  else if constexpr (__steps_forward<I>) return forward_iterator_tag();
  else if constexpr (requires(const I& a) { bool(a == a); }) return input_iterator_tag();
  else return output_iterator_tag();
}
template<class I> requires __few_types<I>
struct __iter_traits<I, void> {
  using iterator_category = decltype(__deduced_category<I>());
  using value_type = typename I::value_type;
  using difference_type = typename I::difference_type;
  using pointer = typename __iter_pointer<I>::type;
  using reference = decltype(*__ac::declval<I&>());
};
#endif
}

template<class I> struct iterator_traits : __detail::__iter_traits<I> {};
template<class T> struct iterator_traits<T*> {
  using iterator_category = random_access_iterator_tag;
  using value_type = remove_cv_t<T>;
  using difference_type = ptrdiff_t;
  using pointer = T*;
  using reference = T&;
#if __AC_CXX20
  using iterator_concept = contiguous_iterator_tag;
#endif
};

namespace __detail {
template<class I> using __iter_value = typename iterator_traits<I>::value_type;
template<class I> using __iter_ref = typename iterator_traits<I>::reference;
template<class I> using __iter_diff = typename iterator_traits<I>::difference_type;
template<class I> using __iter_cat = typename iterator_traits<I>::iterator_category;

// True for an iterator of at least the given category.
template<class I, class Tag, class = void> inline constexpr bool __iter_is = false;
template<class I, class Tag>
inline constexpr bool __iter_is<I, Tag, void_t<__iter_cat<I>>> = is_base_of_v<Tag, __iter_cat<I>>;
template<class I> inline constexpr bool __is_input = __iter_is<I, input_iterator_tag>;
template<class I> inline constexpr bool __is_forward = __iter_is<I, forward_iterator_tag>;
template<class I> inline constexpr bool __is_random = __iter_is<I, random_access_iterator_tag>;
template<class I> using __require_input = enable_if_t<__is_input<I>, int>;
}

template<class I, class D>
constexpr void advance(I& i, D n) {
  __detail::__iter_diff<I> d = n;
  if constexpr (__detail::__is_random<I>) {
    i += d;
  } else {
    if constexpr (__detail::__iter_is<I, bidirectional_iterator_tag>)
      for (; d < 0; ++d)
        --i;
    for (; d > 0; --d)
      ++i;
  }
}
template<class I>
constexpr __detail::__iter_diff<I> distance(I first, I last) {
  if constexpr (__detail::__is_random<I>) {
    return last - first;
  } else {
    __detail::__iter_diff<I> n = 0;
    for (; first != last; ++first)
      ++n;
    return n;
  }
}
template<class I>
constexpr I next(I i, __detail::__iter_diff<I> n = 1) {
  __ac::advance(i, n);
  return i;
}
template<class I>
constexpr I prev(I i, __detail::__iter_diff<I> n = 1) {
  __ac::advance(i, -n);
  return i;
}

template<class It>
class reverse_iterator {
public:
  using iterator_type = It;
  using iterator_category = conditional_t<__detail::__is_random<It>, random_access_iterator_tag,
                                          __detail::__iter_cat<It>>;
  using value_type = __detail::__iter_value<It>;
  using difference_type = __detail::__iter_diff<It>;
  using pointer = typename iterator_traits<It>::pointer;
  using reference = __detail::__iter_ref<It>;

  constexpr reverse_iterator() : current() {}
  constexpr explicit reverse_iterator(It i) : current(i) {}
  template<class U, enable_if_t<!is_same_v<U, It> && is_convertible_v<const U&, It>, int> = 0>
  constexpr reverse_iterator(const reverse_iterator<U>& o) : current(o.base()) {}
  template<class U, enable_if_t<!is_same_v<U, It> && is_assignable_v<It&, const U&>, int> = 0>
  constexpr reverse_iterator& operator=(const reverse_iterator<U>& o) {
    current = o.base();
    return *this;
  }

  constexpr It base() const { return current; }
  constexpr reference operator*() const {
    It t = current;
    return *--t;
  }
  constexpr pointer operator->() const {
    It t = current;
    --t;
    if constexpr (is_pointer_v<It>) return t;
    else return t.operator->();
  }
  constexpr reverse_iterator& operator++() {
    --current;
    return *this;
  }
  constexpr reverse_iterator operator++(int) {
    reverse_iterator t = *this;
    --current;
    return t;
  }
  constexpr reverse_iterator& operator--() {
    ++current;
    return *this;
  }
  constexpr reverse_iterator operator--(int) {
    reverse_iterator t = *this;
    ++current;
    return t;
  }
  constexpr reverse_iterator operator+(difference_type n) const {
    return reverse_iterator(current - n);
  }
  constexpr reverse_iterator operator-(difference_type n) const {
    return reverse_iterator(current + n);
  }
  constexpr reverse_iterator& operator+=(difference_type n) {
    current -= n;
    return *this;
  }
  constexpr reverse_iterator& operator-=(difference_type n) {
    current += n;
    return *this;
  }
  constexpr decltype(auto) operator[](difference_type n) const { return *(*this + n); }

protected:
  It current;
};

template<class A, class B>
constexpr bool operator==(const reverse_iterator<A>& a, const reverse_iterator<B>& b) {
  return a.base() == b.base();
}
template<class A, class B>
constexpr bool operator!=(const reverse_iterator<A>& a, const reverse_iterator<B>& b) {
  return a.base() != b.base();
}
#if __AC_CXX20
template<class A, three_way_comparable_with<A> B>
constexpr compare_three_way_result_t<A, B> operator<=>(const reverse_iterator<A>& a, const reverse_iterator<B>& b) {
  return b.base() <=> a.base();
}
#endif
template<class A, class B>
constexpr bool operator<(const reverse_iterator<A>& a, const reverse_iterator<B>& b) {
  return a.base() > b.base();
}
template<class A, class B>
constexpr bool operator>(const reverse_iterator<A>& a, const reverse_iterator<B>& b) {
  return a.base() < b.base();
}
template<class A, class B>
constexpr bool operator<=(const reverse_iterator<A>& a, const reverse_iterator<B>& b) {
  return a.base() >= b.base();
}
template<class A, class B>
constexpr bool operator>=(const reverse_iterator<A>& a, const reverse_iterator<B>& b) {
  return a.base() <= b.base();
}
template<class A, class B>
constexpr auto operator-(const reverse_iterator<A>& a, const reverse_iterator<B>& b)
    -> decltype(b.base() - a.base()) {
  return b.base() - a.base();
}
template<class It>
constexpr reverse_iterator<It> operator+(__detail::__iter_diff<It> n,
                                         const reverse_iterator<It>& i) {
  return i + n;
}
template<class It> constexpr reverse_iterator<It> make_reverse_iterator(It i) {
  return reverse_iterator<It>(i);
}

template<class It>
class move_iterator {
  It __it;

public:
  using iterator_type = It;
  using iterator_category = __detail::__iter_cat<It>;
  using value_type = __detail::__iter_value<It>;
  using difference_type = __detail::__iter_diff<It>;
  using pointer = It;
  using reference = conditional_t<is_reference_v<__detail::__iter_ref<It>>,
                                  remove_reference_t<__detail::__iter_ref<It>>&&,
                                  __detail::__iter_ref<It>>;

  constexpr move_iterator() : __it() {}
  constexpr explicit move_iterator(It i) : __it(i) {}
  template<class U, enable_if_t<!is_same_v<U, It> && is_convertible_v<const U&, It>, int> = 0>
  constexpr move_iterator(const move_iterator<U>& o) : __it(o.base()) {}

  constexpr It base() const { return __it; }
  constexpr reference operator*() const { return static_cast<reference>(*__it); }
  constexpr pointer operator->() const { return __it; }
  constexpr move_iterator& operator++() {
    ++__it;
    return *this;
  }
  constexpr move_iterator operator++(int) {
    move_iterator t = *this;
    ++__it;
    return t;
  }
  constexpr move_iterator& operator--() {
    --__it;
    return *this;
  }
  constexpr move_iterator operator--(int) {
    move_iterator t = *this;
    --__it;
    return t;
  }
  constexpr move_iterator operator+(difference_type n) const { return move_iterator(__it + n); }
  constexpr move_iterator operator-(difference_type n) const { return move_iterator(__it - n); }
  constexpr move_iterator& operator+=(difference_type n) {
    __it += n;
    return *this;
  }
  constexpr move_iterator& operator-=(difference_type n) {
    __it -= n;
    return *this;
  }
  constexpr reference operator[](difference_type n) const { return __ac::move(__it[n]); }
};

template<class A, class B>
constexpr bool operator==(const move_iterator<A>& a, const move_iterator<B>& b) {
  return a.base() == b.base();
}
template<class A, class B>
constexpr bool operator!=(const move_iterator<A>& a, const move_iterator<B>& b) {
  return a.base() != b.base();
}
#if __AC_CXX20
template<class A, three_way_comparable_with<A> B>
constexpr compare_three_way_result_t<A, B> operator<=>(const move_iterator<A>& a, const move_iterator<B>& b) {
  return a.base() <=> b.base();
}
#endif
template<class A, class B>
constexpr bool operator<(const move_iterator<A>& a, const move_iterator<B>& b) {
  return a.base() < b.base();
}
template<class A, class B>
constexpr bool operator>(const move_iterator<A>& a, const move_iterator<B>& b) {
  return a.base() > b.base();
}
template<class A, class B>
constexpr bool operator<=(const move_iterator<A>& a, const move_iterator<B>& b) {
  return a.base() <= b.base();
}
template<class A, class B>
constexpr bool operator>=(const move_iterator<A>& a, const move_iterator<B>& b) {
  return a.base() >= b.base();
}
template<class A, class B>
constexpr auto operator-(const move_iterator<A>& a, const move_iterator<B>& b)
    -> decltype(a.base() - b.base()) {
  return a.base() - b.base();
}
template<class It>
constexpr move_iterator<It> operator+(__detail::__iter_diff<It> n, const move_iterator<It>& i) {
  return i + n;
}
template<class It> constexpr move_iterator<It> make_move_iterator(It i) {
  return move_iterator<It>(i);
}

// Range access.
template<class C> constexpr auto begin(C& c) -> decltype(c.begin()) { return c.begin(); }
template<class C> constexpr auto begin(const C& c) -> decltype(c.begin()) { return c.begin(); }
template<class C> constexpr auto end(C& c) -> decltype(c.end()) { return c.end(); }
template<class C> constexpr auto end(const C& c) -> decltype(c.end()) { return c.end(); }
template<class T, size_t N> constexpr T* begin(T (&a)[N]) noexcept { return a; }
template<class T, size_t N> constexpr T* end(T (&a)[N]) noexcept { return a + N; }
template<class C> constexpr auto cbegin(const C& c) -> decltype(__ac::begin(c)) {
  return __ac::begin(c);
}
template<class C> constexpr auto cend(const C& c) -> decltype(__ac::end(c)) {
  return __ac::end(c);
}
template<class C> constexpr auto rbegin(C& c) -> decltype(c.rbegin()) { return c.rbegin(); }
template<class C> constexpr auto rbegin(const C& c) -> decltype(c.rbegin()) { return c.rbegin(); }
template<class C> constexpr auto rend(C& c) -> decltype(c.rend()) { return c.rend(); }
template<class C> constexpr auto rend(const C& c) -> decltype(c.rend()) { return c.rend(); }
template<class T, size_t N> constexpr reverse_iterator<T*> rbegin(T (&a)[N]) {
  return reverse_iterator<T*>(a + N);
}
template<class T, size_t N> constexpr reverse_iterator<T*> rend(T (&a)[N]) {
  return reverse_iterator<T*>(a);
}
template<class E> constexpr reverse_iterator<const E*> rbegin(initializer_list<E> l) {
  return reverse_iterator<const E*>(l.end());
}
template<class E> constexpr reverse_iterator<const E*> rend(initializer_list<E> l) {
  return reverse_iterator<const E*>(l.begin());
}
template<class C> constexpr auto crbegin(const C& c) -> decltype(__ac::rbegin(c)) {
  return __ac::rbegin(c);
}
template<class C> constexpr auto crend(const C& c) -> decltype(__ac::rend(c)) {
  return __ac::rend(c);
}
template<class C> constexpr auto size(const C& c) -> decltype(c.size()) { return c.size(); }
template<class T, size_t N> constexpr size_t size(const T (&)[N]) noexcept { return N; }
template<class C> constexpr auto empty(const C& c) -> decltype(c.empty()) { return c.empty(); }
template<class T, size_t N> constexpr bool empty(const T (&)[N]) noexcept { return false; }
template<class E> constexpr bool empty(initializer_list<E> l) noexcept { return l.size() == 0; }
template<class C> constexpr auto data(C& c) -> decltype(c.data()) { return c.data(); }
template<class C> constexpr auto data(const C& c) -> decltype(c.data()) { return c.data(); }
template<class T, size_t N> constexpr T* data(T (&a)[N]) noexcept { return a; }
template<class E> constexpr const E* data(initializer_list<E> l) noexcept { return l.begin(); }
#if __AC_CXX20
template<class C> constexpr auto ssize(const C& c) { return static_cast<ptrdiff_t>(c.size()); }
template<class T, ptrdiff_t N> constexpr ptrdiff_t ssize(const T (&)[N]) noexcept { return N; }
#endif

__AC_END

#endif
