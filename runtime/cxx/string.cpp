// std::string and std::wstring, and the conversions to and from numbers.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>

namespace std { inline namespace __ac {

template class basic_string<char>;
template class basic_string<wchar_t>;

namespace {

// Calls a strto* function and reports what it could not convert.
template<class R, class C, class F>
R convert(const char* name, const basic_string<C>& s, size_t* pos, F f) {
  const C* begin = s.c_str();
  C* end = nullptr;
  int saved = errno;
  errno = 0;
  R r = f(begin, &end);
  if (end == begin)
    __throw_invalid_argument(name);
  if (errno == ERANGE)
    __throw_out_of_range(name);
  errno = saved;
  if (pos)
    *pos = end - begin;
  return r;
}
int narrow_int(const char* name, long v) {
  if (v < -__INT_MAX__ - 1 || v > __INT_MAX__)
    __throw_out_of_range(name);
  return static_cast<int>(v);
}

template<class C, class T>
basic_string<C> integer(T v) {
  using U = make_unsigned_t<T>;
  C buf[24];
  C* end = buf + 24;
  C* p = end;
  bool negative = is_signed_v<T> && v < 0;
  U u = negative ? U(0) - U(v) : U(v);
  do
    *--p = C('0' + u % 10);
  while (u /= 10);
  if (negative)
    *--p = C('-');
  return basic_string<C>(p, end);
}

// printf's "%f", which the standard names.
template<class T>
string fixed(const char* format, T v) {
  char buf[64];
  int n = snprintf(buf, sizeof buf, format, v);
  if (n < static_cast<int>(sizeof buf))
    return string(buf, n);
  string s(n, '\0');
  snprintf(&s[0], n + 1, format, v);
  return s;
}

}

#define STOX(name, type, string_type, fn)                                        \
  type name(const string_type& s, size_t* pos, int base) {                       \
    return convert<type>(#name, s, pos,                                          \
                         [&](auto b, auto e) { return ::fn(b, e, base); });      \
  }
STOX(stol, long, string, strtol)
STOX(stoul, unsigned long, string, strtoul)
STOX(stoll, long long, string, strtoll)
STOX(stoull, unsigned long long, string, strtoull)
STOX(stol, long, wstring, wcstol)
STOX(stoul, unsigned long, wstring, wcstoul)
STOX(stoll, long long, wstring, wcstoll)
STOX(stoull, unsigned long long, wstring, wcstoull)

int stoi(const string& s, size_t* pos, int base) {
  return narrow_int("stoi", stol(s, pos, base));
}
int stoi(const wstring& s, size_t* pos, int base) {
  return narrow_int("stoi", stol(s, pos, base));
}

#define STOF(name, type, string_type, fn)                                   \
  type name(const string_type& s, size_t* pos) {                            \
    return convert<type>(#name, s, pos,                                     \
                         [](auto b, auto e) { return ::fn(b, e); });        \
  }
STOF(stof, float, string, strtof)
STOF(stod, double, string, strtod)
STOF(stold, long double, string, strtold)
STOF(stof, float, wstring, wcstof)
STOF(stod, double, wstring, wcstod)
STOF(stold, long double, wstring, wcstold)

#define TO_STRING(type)                                               \
  string to_string(type v) { return integer<char>(v); }               \
  wstring to_wstring(type v) { return integer<wchar_t>(v); }
TO_STRING(int)
TO_STRING(unsigned)
TO_STRING(long)
TO_STRING(unsigned long)
TO_STRING(long long)
TO_STRING(unsigned long long)

string to_string(float v) { return fixed("%f", static_cast<double>(v)); }
string to_string(double v) { return fixed("%f", v); }
string to_string(long double v) { return fixed("%Lf", v); }
wstring to_wstring(float v) {
  string s = to_string(v);
  return wstring(s.begin(), s.end());
}
wstring to_wstring(double v) {
  string s = to_string(v);
  return wstring(s.begin(), s.end());
}
wstring to_wstring(long double v) {
  string s = to_string(v);
  return wstring(s.begin(), s.end());
}

}}
