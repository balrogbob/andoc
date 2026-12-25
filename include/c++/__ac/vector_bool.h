// vector<bool>: a vector of words holding one bit each.
#ifndef _AC_VECTOR_BOOL_H
#define _AC_VECTOR_BOOL_H

#include <__ac/bit_iterator.h>
#include <vector>

__AC_BEGIN

template<class A>
class vector<bool, A> {
  using Word = __detail::__word;
  static constexpr size_t bits = __detail::__word_bits;
  using WordAlloc = typename allocator_traits<A>::template rebind_alloc<Word>;

  vector<Word, WordAlloc> __w;
  size_t __n = 0;

  static size_t __words(size_t n) noexcept { return (n + bits - 1) / bits; }

public:
  using value_type = bool;
  using allocator_type = A;
  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using reference = __detail::__bit_ref;
  using const_reference = bool;
  using iterator = __detail::__bit_iterator<false>;
  using const_iterator = __detail::__bit_iterator<true>;
  using pointer = iterator;
  using const_pointer = const_iterator;
  using reverse_iterator = __ac::reverse_iterator<iterator>;
  using const_reverse_iterator = __ac::reverse_iterator<const_iterator>;

  vector() noexcept(noexcept(A())) : __w() {}
  explicit vector(const A& a) noexcept : __w(WordAlloc(a)) {}
  explicit vector(size_type n, const A& a = A()) : __w(__words(n), 0, WordAlloc(a)), __n(n) {}
  vector(size_type n, bool v, const A& a = A())
      : __w(__words(n), v ? ~Word(0) : Word(0), WordAlloc(a)), __n(n) {}
  template<class I, __detail::__require_input<I> = 0>
  vector(I first, I last, const A& a = A()) : __w(WordAlloc(a)) {
    for (; first != last; ++first)
      push_back(*first);
  }
  vector(initializer_list<bool> l, const A& a = A()) : vector(l.begin(), l.end(), a) {}
  vector(const vector&) = default;
  vector(vector&& o) noexcept : __w(__ac::move(o.__w)), __n(o.__n) { o.__n = 0; }
  vector& operator=(const vector&) = default;
  vector& operator=(vector&& o) noexcept {
    __w = __ac::move(o.__w);
    __n = o.__n;
    o.__n = 0;
    return *this;
  }
  vector& operator=(initializer_list<bool> l) {
    assign(l.begin(), l.end());
    return *this;
  }
  void assign(size_type n, bool v) {
    __w.assign(__words(n), v ? ~Word(0) : Word(0));
    __n = n;
  }
  template<class I, __detail::__require_input<I> = 0>
  void assign(I first, I last) {
    vector t(first, last, get_allocator());
    swap(t);
  }
  allocator_type get_allocator() const noexcept { return A(__w.get_allocator()); }

  iterator begin() noexcept { return iterator(__w.data(), 0); }
  const_iterator begin() const noexcept { return const_iterator(__w.data(), 0); }
  const_iterator cbegin() const noexcept { return begin(); }
  iterator end() noexcept { return iterator(__w.data(), __n); }
  const_iterator end() const noexcept { return const_iterator(__w.data(), __n); }
  const_iterator cend() const noexcept { return end(); }
  reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  const_reverse_iterator crbegin() const noexcept { return rbegin(); }
  reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
  const_reverse_iterator crend() const noexcept { return rend(); }

  reference operator[](size_type i) { return begin()[i]; }
  bool operator[](size_type i) const { return begin()[i]; }
  reference at(size_type i) {
    if (i >= __n)
      __throw_out_of_range("vector<bool>::at");
    return begin()[i];
  }
  bool at(size_type i) const {
    if (i >= __n)
      __throw_out_of_range("vector<bool>::at");
    return begin()[i];
  }
  reference front() { return begin()[0]; }
  bool front() const { return begin()[0]; }
  reference back() { return begin()[__n - 1]; }
  bool back() const { return begin()[__n - 1]; }

  size_type size() const noexcept { return __n; }
  size_type capacity() const noexcept { return __w.capacity() * bits; }
  [[nodiscard]] bool empty() const noexcept { return __n == 0; }
  size_type max_size() const noexcept { return size_type(-1) / 2; }
  void reserve(size_type n) { __w.reserve(__words(n)); }
  void shrink_to_fit() { __w.shrink_to_fit(); }
  void resize(size_type n, bool v = false) {
    size_type old = __n;
    __w.resize(__words(n), 0);
    __n = n;
    for (size_type i = old; i < n; i++)
      begin()[i] = v;
  }

  void push_back(bool v) {
    if (__n == __w.size() * bits)
      __w.push_back(0);
    begin()[__n++] = v;
  }
  template<class... Args>
  reference emplace_back(Args&&... args) {
    push_back(bool(__ac::forward<Args>(args)...));
    return back();
  }
  void pop_back() { resize(__n - 1); }
  iterator insert(const_iterator at, size_type count, bool v) {
    size_type i = at.index();
    size_type old = __n;
    resize(old + count);
    for (size_type k = old; k-- > i;)
      begin()[k + count] = bool(begin()[k]);
    for (size_type k = 0; k < count; k++)
      begin()[i + k] = v;
    return begin() + i;
  }
  iterator insert(const_iterator at, bool v) { return insert(at, size_type(1), v); }
  template<class I, __detail::__require_input<I> = 0>
  iterator insert(const_iterator at, I first, I last) {
    vector t(first, last, get_allocator());
    size_type i = at.index();
    insert(at, t.size(), false);
    for (size_type k = 0; k < t.size(); k++)
      begin()[i + k] = bool(t[k]);
    return begin() + i;
  }
  iterator erase(const_iterator at) { return erase(at, at + 1); }
  iterator erase(const_iterator from, const_iterator to) {
    size_type f = from.index(), count = to.index() - f;
    for (size_type k = f + count; k < __n; k++)
      begin()[k - count] = bool(begin()[k]);
    resize(__n - count);
    return begin() + f;
  }
  void flip() noexcept {
    for (Word& w : __w)
      w = ~w;
  }
  void clear() noexcept {
    __w.clear();
    __n = 0;
  }
  void swap(vector& o) noexcept {
    __w.swap(o.__w);
    size_t t = __n;
    __n = o.__n;
    o.__n = t;
  }
  static void swap(reference a, reference b) noexcept {
    bool t = a;
    a = bool(b);
    b = t;
  }

  size_t __hash() const noexcept {
    size_t h = __n;
    for (size_t i = 0; i < __n / bits; i++)
      h = __detail::__hash_bytes(&__w[i], sizeof(Word), h);
    if (__n % bits) {
      Word last = __w[__n / bits] & ((Word(1) << (__n % bits)) - 1);
      h = __detail::__hash_bytes(&last, sizeof(Word), h);
    }
    return h;
  }
};

template<class A>
struct hash<vector<bool, A>> {
  size_t operator()(const vector<bool, A>& v) const noexcept { return v.__hash(); }
};

__AC_END

#endif
