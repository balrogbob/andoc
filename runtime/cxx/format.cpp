// <format>: everything but the check of format strings, which is in
// __ac/format_core.h like the parser of specifications.
#include <__ac/format_core.h>
#include <__ac/locale_core.h>
#include <charconv>

__AC_BEGIN

namespace __detail {
void __bad_format(const char* what) {
#if defined(__cpp_exceptions)
  throw format_error(what);
#else
  __throw_runtime_error(what);
#endif
}

namespace {
#ifdef __SIZEOF_INT128__
using Big = unsigned __int128;
#else
using Big = unsigned long long;
#endif

template<class C> using Arg = basic_format_arg<__fctx<C>>;

// The ranges of code points that take two columns, according to the standard.
constexpr char32_t wide[][2] = {
    {0x1100, 0x115f},   {0x2329, 0x232a},   {0x2e80, 0x303e},   {0x3040, 0xa4cf},   {0xac00, 0xd7a3},
    {0xf900, 0xfaff},   {0xfe10, 0xfe19},   {0xfe30, 0xfe6f},   {0xff00, 0xff60},   {0xffe0, 0xffe6},
    {0x1f300, 0x1f64f}, {0x1f900, 0x1f9ff}, {0x20000, 0x2fffd}, {0x30000, 0x3fffd},
};

int width_of(char32_t c) {
  for (auto& r : wide) {
    if (c < r[0])
      return 1;
    if (c <= r[1])
      return 2;
  }
  return 1;
}

// Whether c belongs to the character before it.
bool is_mark(char32_t c) {
  return (c >= 0x300 && c <= 0x36f) || (c >= 0x200c && c <= 0x200d) || (c >= 0x20d0 && c <= 0x20ff) ||
         (c >= 0xfe00 && c <= 0xfe0f) || (c >= 0xfe20 && c <= 0xfe2f) || (c >= 0x1f3fb && c <= 0x1f3ff);
}

template<class C> char32_t decode(const C* p, int n) {
  if constexpr (sizeof(C) == 1) {
    unsigned char c = static_cast<unsigned char>(*p);
    if (n == 1)
      return c;
    char32_t r = c & (0x7f >> n);
    for (int i = 1; i < n; i++)
      r = (r << 6) | (static_cast<unsigned char>(p[i]) & 0x3f);
    return r;
  } else if constexpr (sizeof(C) == 2) {
    return n == 1 ? char32_t(*p) : 0x10000 + ((char32_t(p[0]) & 0x3ff) << 10) + (char32_t(p[1]) & 0x3ff);
  } else {
    return char32_t(*p);
  }
}

// The columns that the text takes. n becomes the length of what fits in max.
template<class C> size_t columns(const C* p, size_t& n, size_t max) {
  const C* e = p + n;
  const C* b = p;
  size_t w = 0;
  bool joined = false;                 // after a zero width joiner
  while (p != e) {
    int k = __point_length(p, e);
    char32_t c = decode(p, k);
    if (c >= 0x300 && p != b && (joined || is_mark(c))) {
      joined = c == 0x200d;
    } else {
      size_t one = size_t(c < 0x1100 ? 1 : width_of(c));
      if (one > max - w)
        break;
      w += one;
      joined = false;
    }
    p += k;
  }
  n = size_t(p - b);
  return w;
}

template<class C> void fill(__sink<C>& out, const __fspec<C>& s, size_t n) {
  while (n--)
    out.__write(s.__fill, s.__nfill);
}

template<class C> void ascii(__sink<C>& out, const char* p, size_t n) {
  if constexpr (sizeof(C) == 1)
    out.__write(p, n);
  else
    while (n--)
      out.__put(C(*p++));
}

// Text of some columns with what fills the width around it.
template<class C> void padded(__sink<C>& out, const __fspec<C>& s, const C* p, size_t n, size_t cols, char align) {
  size_t width = size_t(s.__width), pad = width > cols ? width - cols : 0;
  if (s.__align)
    align = s.__align;
  size_t before = align == '<' ? 0 : align == '>' ? pad : pad / 2;
  fill(out, s, before);
  out.__write(p, n);
  fill(out, s, pad - before);
}

template<class C> void text(__sink<C>& out, const __fspec<C>& s, const C* p, size_t n) {
  if (!s.__width && s.__prec < 0)
    return out.__write(p, n);
  size_t cols = columns(p, n, s.__prec < 0 ? size_t(-1) : size_t(s.__prec));
  padded(out, s, p, n, cols, '<');
}

// A number: a sign or prefix, digits and what follows the integer part.
template<class C>
void number(__sink<C>& out, const __fspec<C>& s, const char* prefix, size_t np, const char* digits, size_t nd,
            size_t whole, const locale* loc, bool finite = true) {
  basic_string<C> grouped;
  if (s.__local && finite) {
    const locale global;
    const numpunct<C>& punct = use_facet<numpunct<C>>(loc ? *loc : global);
    string groups = punct.grouping();
    // From the last digit to the first.
    size_t g = 0, left = groups.empty() || groups[0] <= 0 || groups[0] == 0x7f ? size_t(-1) : size_t(groups[0]);
    for (size_t i = whole; i--;) {
      if (!left) {
        grouped.push_back(punct.thousands_sep());
        if (g + 1 < groups.size())
          g++;
        left = groups[g] <= 0 || groups[g] == 0x7f ? size_t(-1) : size_t(groups[g]);
      }
      grouped.push_back(C(digits[i]));
      left--;
    }
    for (size_t i = 0, j = grouped.size(); i + 1 < j; i++) {
      C c = grouped[i];
      grouped[i] = grouped[--j];
      grouped[j] = c;
    }
    for (size_t i = whole; i < nd; i++)
      grouped.push_back(digits[i] == '.' ? punct.decimal_point() : C(digits[i]));
    nd = grouped.size();
  }
  size_t n = np + nd, width = size_t(s.__width), pad = width > n ? width - n : 0, before = 0, after = 0, zeros = 0;
  if (s.__align) {
    before = s.__align == '<' ? 0 : s.__align == '>' ? pad : pad / 2;
    after = pad - before;
  } else if (s.__zero && finite) {
    zeros = pad;
  } else {
    before = pad;
  }
  fill(out, s, before);
  ascii(out, prefix, np);
  while (zeros--)
    out.__put(C('0'));
  if (s.__local && finite)
    out.__write(grouped.data(), nd);
  else
    ascii(out, digits, nd);
  fill(out, s, after);
}

// Digits before end; the result is the first.
char* digits_of(char* end, Big v, char type) {
  const char* set = type == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
  int shift = type == 'x' || type == 'X' ? 4 : type == 'o' ? 3 : type == 'b' || type == 'B' ? 1 : 0;
  if (shift) {
    do
      *--end = set[unsigned(v) & ((1u << shift) - 1)];
    while (v >>= shift);
    return end;
  }
  constexpr unsigned long long chunk = 1000000000;
  while (v > ~0ull) {
    unsigned part = unsigned(v % chunk);
    v /= chunk;
    for (int i = 0; i < 9; i++, part /= 10)
      *--end = char('0' + part % 10);
  }
  unsigned long long u = static_cast<unsigned long long>(v);
  do
    *--end = char('0' + u % 10);
  while (u /= 10);
  return end;
}

int sign_to(char* p, bool negative, char sign) {
  if (negative)
    *p = '-';
  else if (sign == '+' || sign == ' ')
    *p = sign;
  else
    return 0;
  return 1;
}

template<class C> void integer(__sink<C>& out, const __fspec<C>& s, Big v, bool negative, const locale* loc) {
  char buf[136], prefix[3];
  char* end = buf + sizeof buf;
  char* p = digits_of(end, v, s.__type);
  int n = sign_to(prefix, negative, s.__sign);
  if (s.__alt && s.__type && s.__type != 'd' && (s.__type != 'o' || v)) {
    prefix[n++] = '0';
    if (s.__type != 'o')
      prefix[n++] = s.__type;
  }
  size_t nd = size_t(end - p);
  number(out, s, prefix, size_t(n), p, nd, nd, loc);
}

template<class C> void character(__sink<C>& out, const __fspec<C>& s, C c) {
  text(out, s, &c, 1);
}

// An integer that is shown as a character.
template<class C> void code(__sink<C>& out, const __fspec<C>& s, Big v, bool negative) {
  constexpr Big max = Big(C(-1) < C(0) ? (Big(1) << (sizeof(C) * 8 - 1)) - 1 : (Big(1) << (sizeof(C) * 8)) - 1);
  if (negative ? C(-1) > C(0) || v > max + 1 : v > max)
    __bad_format("an integer that is not a character");
  character(out, s, C(negative ? 0 - v : v));
}

template<class C, class F> void floating(__sink<C>& out, const __fspec<C>& s, F v, const locale* loc) {
  bool negative = __builtin_signbit(v);
  if (negative)
    v = -v;
  char prefix[1];
  size_t np = size_t(sign_to(prefix, negative, s.__sign));
  char type = s.__type;
  bool upper = type >= 'A' && type <= 'G';
  if (upper)
    type = char(type + 32);
  if (!(v <= __FLT_MAX__ || v - v == 0)) {
    const char* name = v != v ? upper ? "NAN" : "nan" : upper ? "INF" : "inf";
    return number(out, s, prefix, np, name, 3, 3, loc, false);
  }
  int prec = s.__prec;
  if (prec < 0 && type && type != 'a')
    prec = 6;
  chars_format form = type == 'a'   ? chars_format::hex
                      : type == 'e' ? chars_format::scientific
                      : type == 'f' ? chars_format::fixed
                                    : chars_format::general;
  char small[512];
  string large;
  char* p = small;
  size_t room = sizeof small;
  to_chars_result r;
  for (;;) {
    char* end = p + room - 2;          // the point that '#' may add
    r = prec >= 0 ? to_chars(p, end, v, form, prec) : type ? to_chars(p, end, v, form) : to_chars(p, end, v);
    if (r.ec == errc())
      break;
    room *= 4;
    large.resize(room);
    p = large.data();
  }
  size_t n = size_t(r.ptr - p), e = 0, point = size_t(-1);
  for (; e < n && p[e] != (type == 'a' ? 'p' : 'e'); e++)
    if (p[e] == '.')
      point = e;
  string longer;
  if (s.__alt) {
    size_t zeros = 0;
    if (type == 'g') {                 // those at the end stay
      size_t i = 0, count = 0;
      while (i < e && (p[i] == '0' || p[i] == '.'))
        i++;
      if (i == e)
        count = 1;                     // 0 has a digit that counts
      for (; i < e; i++)
        count += p[i] != '.';
      size_t want = size_t(prec ? prec : 1);
      zeros = want > count ? want - count : 0;
    }
    if (zeros || point == size_t(-1)) {
      longer.append(p, e);
      if (point == size_t(-1)) {
        longer.push_back('.');
        point = e;
      }
      longer.append(zeros, '0');
      longer.append(p + e, n - e);
      p = longer.data();
      n = longer.size();
    }
  }
  if (upper)
    for (size_t i = 0; i < n; i++)
      if (p[i] >= 'a' && p[i] <= 'z')
        p[i] = char(p[i] - 32);
  number(out, s, prefix, np, p, n, point == size_t(-1) ? e : point, loc);
}

// The value of an argument that is a width or a precision.
template<class C> int dynamic(const Arg<C>& a) {
  long long v = -1;
  switch (a.__k) {
  case __fkind::__none: __bad_format("the format string names more arguments than there are");
  case __fkind::__i32: v = a.__i32; break;
  case __fkind::__u32: v = a.__u32; break;
  case __fkind::__i64: v = a.__i64; break;
  case __fkind::__u64: v = a.__u64 > 0x7fffffff ? -1 : static_cast<long long>(a.__u64); break;
#ifdef __SIZEOF_INT128__
  case __fkind::__i128: v = a.__i128 < 0 || a.__i128 > 0x7fffffff ? -1 : static_cast<long long>(a.__i128); break;
  case __fkind::__u128: v = a.__u128 > 0x7fffffff ? -1 : static_cast<long long>(a.__u128); break;
#endif
  default: __bad_format("a width or precision is not an integer");
  }
  if (v < 0 || v > 0x7fffffff)
    __bad_format("a width or precision that is negative or too large");
  return int(v);
}

template<class C> bool is_number_type(const __fspec<C>& s) { return s.__type && s.__type != 's' && s.__type != 'c'; }

template<class C> void value(__sink<C>& out, const Arg<C>& a, const __fspec<C>& s, const locale* loc) {
  switch (a.__k) {
  case __fkind::__bool:
    if (is_number_type(s))
      return integer(out, s, a.__b, false, loc);
    if (s.__local) {
      const locale global;
      const numpunct<C>& punct = use_facet<numpunct<C>>(loc ? *loc : global);
      basic_string<C> name = a.__b ? punct.truename() : punct.falsename();
      return text(out, s, name.data(), name.size());
    } else {
      static constexpr C yes[] = {'t', 'r', 'u', 'e'}, no[] = {'f', 'a', 'l', 's', 'e'};
      return a.__b ? text(out, s, yes, 4) : text(out, s, no, 5);
    }
  case __fkind::__char:
    if (is_number_type(s))
      return integer(out, s, Big(make_unsigned_t<C>(a.__c < 0 ? 0 - a.__c : a.__c)), a.__c < 0, loc);
    return character(out, s, a.__c);
#define SIGNED(k)                                 \
  {                                               \
    bool negative = a.k < 0;                      \
    Big v = negative ? 0 - Big(a.k) : Big(a.k);   \
    return s.__type == 'c' ? code(out, s, v, negative) : integer(out, s, v, negative, loc); \
  }
  case __fkind::__i32: SIGNED(__i32)
  case __fkind::__i64: SIGNED(__i64)
#ifdef __SIZEOF_INT128__
  case __fkind::__i128: SIGNED(__i128)
  case __fkind::__u128: return s.__type == 'c' ? code(out, s, a.__u128, false) : integer(out, s, a.__u128, false, loc);
#endif
#undef SIGNED
  case __fkind::__u32: return s.__type == 'c' ? code(out, s, Big(a.__u32), false) : integer(out, s, Big(a.__u32), false, loc);
  case __fkind::__u64: return s.__type == 'c' ? code(out, s, Big(a.__u64), false) : integer(out, s, Big(a.__u64), false, loc);
  case __fkind::__f32: return floating(out, s, a.__f32, loc);
  case __fkind::__f64: return floating(out, s, a.__f64, loc);
  case __fkind::__f80: return floating(out, s, a.__f80, loc);
  case __fkind::__cstr:
    if (!a.__cstr)
      __bad_format("a string that is a null pointer");
    return text(out, s, a.__cstr, char_traits<C>::length(a.__cstr));
  case __fkind::__str: return text(out, s, a.__str.__p, a.__str.__n);
  case __fkind::__ptr: {
    char buf[32];
    char* p = digits_of(buf + sizeof buf, Big(reinterpret_cast<__UINTPTR_TYPE__>(a.__ptr)), 'x');
    size_t n = size_t(buf + sizeof buf - p);
    return number(out, s, "0x", 2, p, n, n, loc);
  }
  default: __bad_format("the format string names more arguments than there are");
  }
}

template<class C> struct Writer {
  __fctx<C>& ctx;
  __sink<C>& out;

  void __text(const C* b, const C* e) { out.__write(b, size_t(e - b)); }
  void __arg(size_t id, basic_format_parse_context<C>& pc) {
    Arg<C> a = ctx.arg(id);
    if (a.__k == __fkind::__custom)
      return a.__h.format(pc, ctx);
    if (a.__k == __fkind::__none)
      __bad_format("the format string names more arguments than there are");
    __fspec<C> s;
    pc.advance_to(__parse_spec(s, a.__k, pc));
    __format_value<C>(ctx, a, s);
  }
};

template<class C> struct StringSink : __sink<C> {
  basic_string<C> text;
  C buf[400];

  static void empty(__sink<C>& s) {
    auto& self = static_cast<StringSink&>(s);
    self.text.append(self.buf, size_t(self.__cur - self.buf));
    self.__cur = self.buf;
  }
  StringSink() {
    this->__cur = buf;
    this->__end = buf + 400;
    this->__flush = empty;
  }
};
}

template<class C> void __format_value(__fctx<C>& ctx, const Arg<C>& a, const __fspec<C>& s) {
  __sink<C>& out = *ctx.out().__s;
  if (s.__width_arg < 0 && s.__prec_arg < 0)
    return value(out, a, s, ctx.__loc);
  __fspec<C> known = s;
  if (s.__width_arg >= 0)
    known.__width = dynamic(ctx.arg(size_t(s.__width_arg)));
  if (s.__prec_arg >= 0)
    known.__prec = dynamic(ctx.arg(size_t(s.__prec_arg)));
  value(out, a, known, ctx.__loc);
}

template<class C>
void __format_to_sink(__sink<C>& out, basic_string_view<C> f, basic_format_args<__fctx<C>> args, const locale* loc) {
  basic_format_parse_context<C> pc(f);
  __fctx<C> ctx(__sink_it<C>{&out}, args, loc);
  Writer<C> w{ctx, out};
  __scan_format(pc, w);
}

template<class C>
basic_string<C> __format_string(basic_string_view<C> f, basic_format_args<__fctx<C>> args, const locale* loc) {
  StringSink<C> s;
  __format_to_sink<C>(s, f, args, loc);
  StringSink<C>::empty(s);
  return __ac::move(s.text);
}

#define INSTANTIATE(C)                                                                      \
  template void __format_value<C>(__fctx<C>&, const Arg<C>&, const __fspec<C>&);            \
  template void __format_to_sink<C>(__sink<C>&, basic_string_view<C>, basic_format_args<__fctx<C>>, const locale*); \
  template basic_string<C> __format_string<C>(basic_string_view<C>, basic_format_args<__fctx<C>>, const locale*);
INSTANTIATE(char)
INSTANTIATE(wchar_t)
}

__AC_END
