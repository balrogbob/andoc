// What <format> and its compiled part (runtime/cxx/format.cpp, C++17) share:
// contexts, arguments and the standard format specification.
//
// All formatting of the standard types is one compiled function for each
// character type. A call of std::format makes an array of arguments, and its
// format string is checked against an array of their kinds.
#ifndef _AC_FORMAT_CORE_H
#define _AC_FORMAT_CORE_H

#include <__ac/iterator_base.h>
#include <__ac/monostate.h>
#include <stdexcept>
#include <string>
#include <string_view>

__AC_BEGIN

class locale;

class format_error : public runtime_error {
public:
  explicit format_error(const string& s) : runtime_error(s) {}
  explicit format_error(const char* s) : runtime_error(s) {}
};

namespace __detail {
[[noreturn]] void __bad_format(const char* what);    // in a constant expression: an error

enum class __fkind : unsigned char {
  __none, __bool, __char, __i32, __u32, __i64, __u64, __i128, __u128, __f32, __f64, __f80, __cstr, __str, __ptr, __custom
};

// Where the text goes: a buffer, and what makes room in it.
template<class C> class __sink {
public:
  C* __cur;
  C* __end;
  void (*__flush)(__sink&);

  void __put(C c) {
    if (__cur == __end)
      __flush(*this);
    *__cur++ = c;
  }
  void __write(const C* p, size_t n) {
    while (n) {
      if (__cur == __end)
        __flush(*this);
      size_t k = size_t(__end - __cur);
      if (k > n)
        k = n;
      __builtin_memcpy(__cur, p, k * sizeof(C));
      __cur += k;
      p += k;
      n -= k;
    }
  }
};

template<class C> class __sink_it {
public:
  using iterator_category = output_iterator_tag;
  using value_type = void;
  using difference_type = ptrdiff_t;
  using pointer = void;
  using reference = void;

  __sink<C>* __s;

  __sink_it& operator=(C c) {
    __s->__put(c);
    return *this;
  }
  __sink_it& operator*() { return *this; }
  __sink_it& operator++() { return *this; }
  __sink_it operator++(int) { return *this; }
};
}

template<class C> class basic_format_parse_context {
  const C* __b;
  const C* __e;
  size_t __n;
  const __detail::__fkind* __kinds = nullptr;        // of the arguments, when checking
  int __next = 0;                                    // -1: the format has numbers

public:
  using char_type = C;
  using const_iterator = const C*;
  using iterator = const_iterator;

  constexpr explicit basic_format_parse_context(basic_string_view<C> f, size_t n = 0) noexcept
      : __b(f.data()), __e(f.data() + f.size()), __n(n) {}
  constexpr basic_format_parse_context(basic_string_view<C> f, size_t n, const __detail::__fkind* k) noexcept
      : __b(f.data()), __e(f.data() + f.size()), __n(n), __kinds(k) {}
  basic_format_parse_context(const basic_format_parse_context&) = delete;
  void operator=(const basic_format_parse_context&) = delete;

  constexpr const_iterator begin() const noexcept { return __b; }
  constexpr const_iterator end() const noexcept { return __e; }
  constexpr void advance_to(const_iterator p) { __b = p; }
  constexpr size_t next_arg_id() {
    if (__next < 0)
      __detail::__bad_format("numbered and automatic arguments in one format string");
    __check(size_t(__next));
    return size_t(__next++);
  }
  constexpr void check_arg_id(size_t id) {
    if (__next > 0)
      __detail::__bad_format("numbered and automatic arguments in one format string");
    __next = -1;
    __check(id);
  }
  constexpr void __check(size_t id) const {
    if ((__kinds || __builtin_is_constant_evaluated()) && id >= __n)
      __detail::__bad_format("the format string names more arguments than there are");
  }
  // The argument must do for a width or precision.
  constexpr void __check_integer(size_t id) const {
    if (__kinds && (__kinds[id] < __detail::__fkind::__i32 || __kinds[id] > __detail::__fkind::__u128))
      __detail::__bad_format("a width or precision is not an integer");
  }
};
using format_parse_context = basic_format_parse_context<char>;
using wformat_parse_context = basic_format_parse_context<wchar_t>;

template<class Out, class C> class basic_format_context;
using format_context = basic_format_context<__detail::__sink_it<char>, char>;
using wformat_context = basic_format_context<__detail::__sink_it<wchar_t>, wchar_t>;

template<class Ctx> class basic_format_arg {
  using C = typename Ctx::char_type;

public:
  class handle {
  public:
    const void* __p;
    void (*__f)(basic_format_parse_context<C>&, Ctx&, const void*);

    void format(basic_format_parse_context<C>& p, Ctx& c) const { __f(p, c, __p); }
  };
  struct __text {
    const C* __p;
    size_t __n;
  };

  __detail::__fkind __k;
  union {
    bool __b;
    C __c;
    int __i32;
    unsigned __u32;
    long long __i64;
    unsigned long long __u64;
#ifdef __SIZEOF_INT128__
    __int128 __i128;
    unsigned __int128 __u128;
#endif
    float __f32;
    double __f64;
    long double __f80;
    const C* __cstr;
    __text __str;
    const void* __ptr;
    handle __h;
  };

  basic_format_arg() noexcept : __k(__detail::__fkind::__none), __i32(0) {}
  explicit operator bool() const noexcept { return __k != __detail::__fkind::__none; }
};

template<class Ctx, size_t N> struct __format_arg_store {
  basic_format_arg<Ctx> __a[N ? N : 1];
};

template<class Ctx> class basic_format_args {
  const basic_format_arg<Ctx>* __a = nullptr;
  size_t __n = 0;

public:
  basic_format_args() noexcept = default;
  template<size_t N> basic_format_args(const __format_arg_store<Ctx, N>& s) noexcept : __a(s.__a), __n(N) {}
  basic_format_arg<Ctx> get(size_t i) const noexcept { return i < __n ? __a[i] : basic_format_arg<Ctx>(); }
};
template<class Ctx, size_t N> basic_format_args(__format_arg_store<Ctx, N>) -> basic_format_args<Ctx>;
using format_args = basic_format_args<format_context>;
using wformat_args = basic_format_args<wformat_context>;

template<class T, class C = char> struct formatter;

template<class Out, class C> class basic_format_context {
  basic_format_args<basic_format_context> __args;
  Out __out;

public:
  const std::locale* __loc;                          // null: the global one

  using iterator = Out;
  using char_type = C;
  template<class T> using formatter_type = formatter<T, C>;

  basic_format_context(Out out, basic_format_args<basic_format_context> args, const std::locale* loc)
      : __args(args), __out(out), __loc(loc) {}
  basic_format_context(const basic_format_context&) = delete;
  void operator=(const basic_format_context&) = delete;

  basic_format_arg<basic_format_context> arg(size_t i) const noexcept { return __args.get(i); }
  template<class L = std::locale> L locale() { return __loc ? *__loc : L(); }   // needs <locale>
  iterator out() { return __out; }
  void advance_to(iterator it) { __out = it; }
};

template<class V, class Ctx> decltype(auto) visit_format_arg(V&& v, basic_format_arg<Ctx> a) {
  using K = __detail::__fkind;
  using C = typename Ctx::char_type;
  switch (a.__k) {
  case K::__bool: return __ac::forward<V>(v)(a.__b);
  case K::__char: return __ac::forward<V>(v)(a.__c);
  case K::__i32: return __ac::forward<V>(v)(a.__i32);
  case K::__u32: return __ac::forward<V>(v)(a.__u32);
  case K::__i64: return __ac::forward<V>(v)(a.__i64);
  case K::__u64: return __ac::forward<V>(v)(a.__u64);
#ifdef __SIZEOF_INT128__
  case K::__i128: return __ac::forward<V>(v)(a.__i128);
  case K::__u128: return __ac::forward<V>(v)(a.__u128);
#endif
  case K::__f32: return __ac::forward<V>(v)(a.__f32);
  case K::__f64: return __ac::forward<V>(v)(a.__f64);
  case K::__f80: return __ac::forward<V>(v)(a.__f80);
  case K::__cstr: return __ac::forward<V>(v)(a.__cstr);
  case K::__str: return __ac::forward<V>(v)(basic_string_view<C>(a.__str.__p, a.__str.__n));
  case K::__ptr: return __ac::forward<V>(v)(a.__ptr);
  case K::__custom: return __ac::forward<V>(v)(a.__h);
  default: break;
  }
  return __ac::forward<V>(v)(monostate());
}

namespace __detail {
template<class C> using __fctx = basic_format_context<__sink_it<C>, C>;

// [[fill]align][sign][#][0][width][.precision][L][type]
template<class C> struct __fspec {
  C __fill[4] = {C(' ')};
  unsigned char __nfill = 1;
  char __align = 0;                                  // < > ^
  char __sign = 0;                                   // + - space
  bool __alt = false, __zero = false, __local = false;
  char __type = 0;
  int __width = 0, __prec = -1;
  int __width_arg = -1, __prec_arg = -1;             // the numbers of the arguments that give them
};

// How many of the characters from p are the first code point.
template<class C> constexpr int __point_length(const C* p, const C* e) {
  int n = 1;
  if constexpr (sizeof(C) == 1) {
    unsigned char c = static_cast<unsigned char>(*p);
    n = c < 0xc0 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
  } else if constexpr (sizeof(C) == 2) {
    n = (*p & 0xfc00) == 0xd800 ? 2 : 1;
  }
  return n <= e - p ? n : 1;
}

template<class C> constexpr int __parse_number(const C*& p, const C* e) {
  int n = 0;
  for (; p != e && *p >= '0' && *p <= '9'; ++p) {
    if (n > (0x7fffffff - 9) / 10)
      __bad_format("a number in the format string is too large");
    n = n * 10 + int(*p - '0');
  }
  return n;
}

// The number of an argument; p is at its first character.
template<class C> constexpr int __parse_id(const C*& p, const C* e) {
  if (p == e || *p < '0' || *p > '9' || (*p == '0' && p + 1 != e && p[1] >= '0' && p[1] <= '9'))
    __bad_format("not the number of an argument in the format string");
  return __parse_number(p, e);
}

// A width or precision {} or {N}; p is after the '{'.
template<class C> constexpr int __parse_arg(const C*& p, const C* e, basic_format_parse_context<C>& pc) {
  int id = 0;
  if (p != e && *p == '}') {
    id = int(pc.next_arg_id());
  } else {
    id = __parse_id(p, e);
    pc.check_arg_id(size_t(id));
  }
  if (p == e || *p != '}')
    __bad_format("a missing '}' in the format string");
  ++p;
  pc.__check_integer(size_t(id));
  return id;
}

constexpr bool __is_align(int c) { return c == '<' || c == '>' || c == '^'; }

// Parses the specification of an argument of kind k, and returns its end.
template<class C>
constexpr const C* __parse_spec(__fspec<C>& s, __fkind k, basic_format_parse_context<C>& pc) {
  const C* p = pc.begin();
  const C* e = pc.end();
  if (p == e || *p == '}')
    return p;
  int n = __point_length(p, e);
  if (e - p > n && __is_align(p[n])) {
    if (*p == '{')
      __bad_format("'{' cannot fill");
    for (int i = 0; i < n; i++)
      s.__fill[i] = p[i];
    s.__nfill = static_cast<unsigned char>(n);
    s.__align = char(p[n]);
    p += n + 1;
  } else if (__is_align(*p)) {
    s.__align = char(*p++);
  }
  if (p != e && (*p == '+' || *p == '-' || *p == ' '))
    s.__sign = char(*p++);
  if (p != e && *p == '#') {
    s.__alt = true;
    ++p;
  }
  if (p != e && *p == '0') {
    s.__zero = true;
    ++p;
  }
  if (p != e && *p == '{')
    s.__width_arg = __parse_arg(++p, e, pc);
  else
    s.__width = __parse_number(p, e);
  if (p != e && *p == '.') {
    ++p;
    if (p != e && *p == '{')
      s.__prec_arg = __parse_arg(++p, e, pc);
    else if (p != e && *p >= '0' && *p <= '9')
      s.__prec = __parse_number(p, e);
    else
      __bad_format("a missing precision after '.'");
    if ((k < __fkind::__f32 || k > __fkind::__str))
      __bad_format("a precision for an argument that has none");
  }
  if (p != e && *p == 'L') {
    s.__local = true;
    ++p;
    if (k > __fkind::__f80)
      __bad_format("'L' for an argument that is not a number");
  }
  if (p != e && *p != '}') {
    s.__type = *p > 0 && *p < 127 ? char(*p) : '?';
    ++p;
  }
  if (p != e && *p != '}')
    __bad_format("not a format specification");

  char t = s.__type;
  bool integer = t == 'd' || t == 'x' || t == 'X' || t == 'b' || t == 'B' || t == 'o';
  bool good = !t, number = false;
  if (k == __fkind::__bool) {
    good = good || integer || t == 's';
    number = integer;
  } else if (k == __fkind::__char) {
    good = good || integer || t == 'c';
    number = integer;
  } else if (k <= __fkind::__u128) {
    good = good || integer || t == 'c';
    number = t != 'c';
  } else if (k <= __fkind::__f80) {
    good = good || (t >= 'a' && t <= 'g' && t != 'b' && t != 'c' && t != 'd') ||
           (t >= 'A' && t <= 'G' && t != 'B' && t != 'C' && t != 'D');
    number = true;
  } else if (k <= __fkind::__str) {
    good = good || t == 's';
  } else {
    good = good || t == 'p';
    if (s.__sign || s.__alt)
      __bad_format("a sign or '#' for a pointer");
    number = true;
  }
  if (!good)
    __bad_format("a type in the format string that is not one for the argument");
  if (!number && (s.__sign || s.__alt || s.__zero))
    __bad_format("a sign, '#' or '0' for an argument that is not shown as a number");
  return p;
}

// Calls h.__text(begin, end) for text, and h.__arg(number, pc) for arguments,
// which moves pc to the end of the specification.
template<class C, class H> constexpr void __scan_format(basic_format_parse_context<C>& pc, H& h) {
  const C* p = pc.begin();
  const C* e = pc.end();
  const C* text = p;
  while (p != e) {
    C c = *p++;
    if (c == '}') {
      if (p == e || *p != '}')
        __bad_format("a '}' without '{' in the format string");
      h.__text(text, p);
      text = ++p;
    } else if (c == '{') {
      if (p == e)
        __bad_format("a missing '}' in the format string");
      if (*p == '{') {
        h.__text(text, p);
        text = ++p;
        continue;
      }
      h.__text(text, p - 1);
      size_t id = 0;
      if (*p == '}' || *p == ':') {
        id = pc.next_arg_id();
      } else {
        id = size_t(__parse_id(p, e));
        pc.check_arg_id(id);
        if (p == e || (*p != '}' && *p != ':'))
          __bad_format("a missing '}' in the format string");
      }
      if (*p == ':')
        ++p;
      pc.advance_to(p);
      h.__arg(id, pc);
      p = pc.begin();
      if (p == e || *p != '}')
        __bad_format("a missing '}' in the format string");
      text = ++p;
    }
  }
  h.__text(text, p);
}

// In the compiled part. Formats an argument of a standard type.
template<class C> void __format_value(__fctx<C>& ctx, const basic_format_arg<__fctx<C>>& a, const __fspec<C>& s);
template<class C>
void __format_to_sink(__sink<C>& out, basic_string_view<C> f, basic_format_args<__fctx<C>> args, const locale* loc);
template<class C>
basic_string<C> __format_string(basic_string_view<C> f, basic_format_args<__fctx<C>> args, const locale* loc);
}

__AC_END

#endif
