// locale, its facets ctype and numpunct. There is one built-in locale, "C";
// a locale differs from it only in facets a program puts in.
#ifndef _AC_LOCALE_CORE_H
#define _AC_LOCALE_CORE_H

#include <__ac/throw.h>
#include <cctype>
#include <cwctype>
#include <string>
#include <typeinfo>

__AC_BEGIN

class locale;
namespace __detail {
struct __locale_imp;
}
template<class F> const F& use_facet(const locale& loc);
template<class F> bool has_facet(const locale& loc) noexcept;

class locale {
public:
  class facet {
    mutable int __refs;
    friend class locale;
    friend struct __detail::__locale_imp;

  protected:
    // With refs 0 the last locale deletes the facet.
    explicit facet(size_t refs = 0) : __refs(refs ? 1 : 0) {}
    virtual ~facet();

  public:
    facet(const facet&) = delete;
    void operator=(const facet&) = delete;
  };

  class id {
    int __i = 0;

  public:
    constexpr id() noexcept = default;
    id(const id&) = delete;
    void operator=(const id&) = delete;
    int __index() noexcept;  // assigned on first use, from 1
  };

  using category = int;
  static constexpr category none = 0, collate = 1, ctype = 2, monetary = 4, numeric = 8,
                            time = 16, messages = 32,
                            all = collate | ctype | monetary | numeric | time | messages;

  locale() noexcept;  // the global locale
  locale(const locale& o) noexcept;
  explicit locale(const char* name);
  explicit locale(const string& name) : locale(name.c_str()) {}
  template<class F>
  locale(const locale& o, F* f) : __imp(__with(o.__imp, f, f ? F::id.__index() : 0)) {}
  ~locale();
  locale& operator=(const locale& o) noexcept;

  string name() const { return __imp ? "*" : "C"; }
  bool operator==(const locale& o) const { return __imp == o.__imp; }
  bool operator!=(const locale& o) const { return __imp != o.__imp; }
  static locale global(const locale& loc);
  static const locale& classic();

  template<class C, class Tr, class A>
  bool operator()(const basic_string<C, Tr, A>& a, const basic_string<C, Tr, A>& b) const;  // in <locale>

  const facet* __find(int i) const noexcept;
  bool __is_classic() const noexcept { return !__imp; }

private:
  __detail::__locale_imp* __imp;
  explicit locale(__detail::__locale_imp* imp) noexcept : __imp(imp) {}
  static __detail::__locale_imp* __with(__detail::__locale_imp* base, facet* f, int i);
};

struct ctype_base {
  using mask = unsigned short;
  static constexpr mask space = 1, print = 2, cntrl = 4, upper = 8, lower = 16, alpha = 32,
                        digit = 64, punct = 128, xdigit = 256, blank = 512,
                        alnum = alpha | digit, graph = alnum | punct;
};

template<class C> class ctype;

template<>
class ctype<char> : public locale::facet, public ctype_base {
  const mask* __table;

public:
  using char_type = char;
  static locale::id id;
  static const size_t table_size = 256;

  explicit ctype(const mask* table = nullptr, bool del = false, size_t refs = 0)
      : locale::facet(refs), __table(table ? table : classic_table()) { (void)del; }
  static const mask* classic_table() noexcept;
  const mask* table() const noexcept { return __table; }

  bool is(mask m, char c) const { return __table[static_cast<unsigned char>(c)] & m; }
  const char* is(const char* lo, const char* hi, mask* out) const {
    for (; lo != hi; ++lo)
      *out++ = __table[static_cast<unsigned char>(*lo)];
    return hi;
  }
  const char* scan_is(mask m, const char* lo, const char* hi) const {
    while (lo != hi && !is(m, *lo))
      ++lo;
    return lo;
  }
  const char* scan_not(mask m, const char* lo, const char* hi) const {
    while (lo != hi && is(m, *lo))
      ++lo;
    return lo;
  }
  char toupper(char c) const { return do_toupper(c); }
  char tolower(char c) const { return do_tolower(c); }
  const char* toupper(char* lo, const char* hi) const {
    for (; lo != hi; ++lo)
      *lo = do_toupper(*lo);
    return hi;
  }
  const char* tolower(char* lo, const char* hi) const {
    for (; lo != hi; ++lo)
      *lo = do_tolower(*lo);
    return hi;
  }
  char widen(char c) const { return c; }
  const char* widen(const char* lo, const char* hi, char* to) const {
    __builtin_memcpy(to, lo, hi - lo);
    return hi;
  }
  char narrow(char c, char) const { return c; }
  const char* narrow(const char* lo, const char* hi, char, char* to) const {
    __builtin_memcpy(to, lo, hi - lo);
    return hi;
  }

protected:
  ~ctype() override;
  virtual char do_toupper(char c) const;
  virtual char do_tolower(char c) const;
};

template<>
class ctype<wchar_t> : public locale::facet, public ctype_base {
public:
  using char_type = wchar_t;
  static locale::id id;

  explicit ctype(size_t refs = 0) : locale::facet(refs) {}
  bool is(mask m, wchar_t c) const { return do_is(m, c); }
  wchar_t toupper(wchar_t c) const { return do_toupper(c); }
  wchar_t tolower(wchar_t c) const { return do_tolower(c); }
  wchar_t widen(char c) const { return static_cast<unsigned char>(c); }
  const char* widen(const char* lo, const char* hi, wchar_t* to) const {
    for (; lo != hi; ++lo)
      *to++ = widen(*lo);
    return hi;
  }
  char narrow(wchar_t c, char other) const {
    return static_cast<unsigned long>(c) < 128 ? static_cast<char>(c) : other;
  }

protected:
  ~ctype() override;
  virtual bool do_is(mask m, wchar_t c) const;
  virtual wchar_t do_toupper(wchar_t c) const;
  virtual wchar_t do_tolower(wchar_t c) const;
};

template<class C>
class numpunct : public locale::facet {
public:
  using char_type = C;
  using string_type = basic_string<C>;
  static locale::id id;

  explicit numpunct(size_t refs = 0) : locale::facet(refs) {}
  C decimal_point() const { return do_decimal_point(); }
  C thousands_sep() const { return do_thousands_sep(); }
  string grouping() const { return do_grouping(); }
  string_type truename() const { return do_truename(); }
  string_type falsename() const { return do_falsename(); }

protected:
  ~numpunct() override = default;
  virtual C do_decimal_point() const { return C('.'); }
  virtual C do_thousands_sep() const { return C(','); }
  virtual string do_grouping() const { return string(); }
  virtual string_type do_truename() const { return __name("true"); }
  virtual string_type do_falsename() const { return __name("false"); }

private:
  static string_type __name(const char* s) {
    return string_type(s, s + __builtin_strlen(s));
  }
};
template<class C> locale::id numpunct<C>::id;
extern template class numpunct<char>;
extern template class numpunct<wchar_t>;

namespace __detail {
// The "C" locale's own facet, if the standard one is asked for. Those of
// <locale> make theirs themselves.
template<class F> const F* __only_if_same(const F* f) { return f; }
template<class F> const F* __only_if_same(const void*) { return nullptr; }
template<class F> auto __own_facet(int) noexcept -> decltype(F::__classic(), static_cast<const F*>(nullptr)) {
  return __only_if_same<F>(F::__classic());
}
template<class F> const F* __own_facet(long) noexcept { return nullptr; }
template<class F> const F* __classic_facet() noexcept { return __own_facet<F>(0); }
template<> const ctype<char>* __classic_facet<ctype<char>>() noexcept;
template<> const ctype<wchar_t>* __classic_facet<ctype<wchar_t>>() noexcept;
template<> const numpunct<char>* __classic_facet<numpunct<char>>() noexcept;
template<> const numpunct<wchar_t>* __classic_facet<numpunct<wchar_t>>() noexcept;

template<class F> const F* __facet(const locale& loc) noexcept {
  if (const locale::facet* f = loc.__find(F::id.__index()))
    return static_cast<const F*>(f);
  return __classic_facet<F>();
}
}

template<class F> const F& use_facet(const locale& loc) {
  const F* f = __detail::__facet<F>(loc);
  if (!f)
    __throw_bad_cast();
  return *f;
}
template<class F> bool has_facet(const locale& loc) noexcept {
  return __detail::__facet<F>(loc) != nullptr;
}

#define __AC_IS(name, m)                                            \
  template<class C> bool is##name(C c, const locale& loc) {         \
    return use_facet<__ac::ctype<C>>(loc).is(ctype_base::m, c);     \
  }
__AC_IS(space, space) __AC_IS(print, print) __AC_IS(cntrl, cntrl) __AC_IS(upper, upper)
__AC_IS(lower, lower) __AC_IS(alpha, alpha) __AC_IS(digit, digit) __AC_IS(punct, punct)
__AC_IS(xdigit, xdigit) __AC_IS(blank, blank) __AC_IS(alnum, alnum) __AC_IS(graph, graph)
#undef __AC_IS
template<class C> C toupper(C c, const locale& loc) {
  return use_facet<__ac::ctype<C>>(loc).toupper(c);
}
template<class C> C tolower(C c, const locale& loc) {
  return use_facet<__ac::ctype<C>>(loc).tolower(c);
}

__AC_END

#endif
