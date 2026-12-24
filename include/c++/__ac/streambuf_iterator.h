// istreambuf_iterator and ostreambuf_iterator.
#ifndef _AC_STREAMBUF_ITERATOR_H
#define _AC_STREAMBUF_ITERATOR_H

#include <__ac/iterator_base.h>
#include <iosfwd>

__AC_BEGIN

template<class C, class Tr>
class istreambuf_iterator {
  mutable basic_streambuf<C, Tr>* __sb;

  bool __at_end() const {
    if (__sb && Tr::eq_int_type(__sb->sgetc(), Tr::eof()))
      __sb = nullptr;
    return !__sb;
  }

public:
  using iterator_category = input_iterator_tag;
  using value_type = C;
  using difference_type = typename Tr::off_type;
  using pointer = C*;
  using reference = C;
  using char_type = C;
  using traits_type = Tr;
  using int_type = typename Tr::int_type;
  using streambuf_type = basic_streambuf<C, Tr>;
  using istream_type = basic_istream<C, Tr>;

  class proxy {
    C __c;

  public:
    explicit proxy(C c) : __c(c) {}
    C operator*() const { return __c; }
  };

  constexpr istreambuf_iterator() noexcept : __sb(nullptr) {}
  istreambuf_iterator(istream_type& s) noexcept : __sb(s.rdbuf()) {}
  istreambuf_iterator(streambuf_type* sb) noexcept : __sb(sb) {}
  C operator*() const { return Tr::to_char_type(__sb->sgetc()); }
  istreambuf_iterator& operator++() {
    __sb->sbumpc();
    return *this;
  }
  proxy operator++(int) { return proxy(Tr::to_char_type(__sb->sbumpc())); }
  bool equal(const istreambuf_iterator& o) const { return __at_end() == o.__at_end(); }
  friend bool operator==(const istreambuf_iterator& a, const istreambuf_iterator& b) {
    return a.equal(b);
  }
  friend bool operator!=(const istreambuf_iterator& a, const istreambuf_iterator& b) {
    return !a.equal(b);
  }
};

template<class C, class Tr>
class ostreambuf_iterator {
  basic_streambuf<C, Tr>* __sb;
  bool __failed = false;

public:
  using iterator_category = output_iterator_tag;
  using value_type = void;
  using difference_type = ptrdiff_t;
  using pointer = void;
  using reference = void;
  using char_type = C;
  using traits_type = Tr;
  using streambuf_type = basic_streambuf<C, Tr>;
  using ostream_type = basic_ostream<C, Tr>;

  ostreambuf_iterator(ostream_type& s) noexcept : __sb(s.rdbuf()) {}
  ostreambuf_iterator(streambuf_type* sb) noexcept : __sb(sb) {}
  ostreambuf_iterator& operator=(C c) {
    if (!__failed && Tr::eq_int_type(__sb->sputc(c), Tr::eof()))
      __failed = true;
    return *this;
  }
  ostreambuf_iterator& operator*() { return *this; }
  ostreambuf_iterator& operator++() { return *this; }
  ostreambuf_iterator& operator++(int) { return *this; }
  bool failed() const noexcept { return __failed; }
};

__AC_END

#endif
