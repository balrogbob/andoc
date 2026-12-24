// The searches of string and string_view, over (pointer, length).
#ifndef _AC_STR_FIND_H
#define _AC_STR_FIND_H

#include <__ac/char_traits.h>

__AC_BEGIN
namespace __detail {

inline constexpr size_t __npos = size_t(-1);

template<class Tr, class C>
constexpr size_t __find_char(const C* s, size_t n, C c, size_t pos) {
  if (pos >= n)
    return __npos;
  const C* p = Tr::find(s + pos, n - pos, c);
  return p ? size_t(p - s) : __npos;
}
template<class Tr, class C>
constexpr size_t __find(const C* s, size_t n, const C* t, size_t m, size_t pos) {
  if (m == 0)
    return pos <= n ? pos : __npos;
  if (pos >= n || m > n - pos)
    return __npos;
  const C* p = s + pos;
  const C* end = s + (n - m) + 1;
  while ((p = Tr::find(p, end - p, t[0]))) {
    if (Tr::compare(p, t, m) == 0)
      return p - s;
    if (++p == end)
      break;
  }
  return __npos;
}
template<class Tr, class C>
constexpr size_t __rfind(const C* s, size_t n, const C* t, size_t m, size_t pos) {
  if (m > n)
    return __npos;
  size_t i = n - m < pos ? n - m : pos;
  do {
    if (Tr::compare(s + i, t, m) == 0)
      return i;
  } while (i-- > 0);
  return __npos;
}
// Forward to the first character that is (or with In false, is not) in the set.
template<bool In, class Tr, class C>
constexpr size_t __find_of(const C* s, size_t n, const C* set, size_t m, size_t pos) {
  for (; pos < n; pos++)
    if ((Tr::find(set, m, s[pos]) != nullptr) == In)
      return pos;
  return __npos;
}
template<bool In, class Tr, class C>
constexpr size_t __rfind_of(const C* s, size_t n, const C* set, size_t m, size_t pos) {
  if (n == 0)
    return __npos;
  size_t i = n - 1 < pos ? n - 1 : pos;
  do {
    if ((Tr::find(set, m, s[i]) != nullptr) == In)
      return i;
  } while (i-- > 0);
  return __npos;
}
template<class Tr, class C>
constexpr int __compare(const C* a, size_t n, const C* b, size_t m) {
  int r = Tr::compare(a, b, n < m ? n : m);
  if (r == 0)
    r = n < m ? -1 : n > m ? 1 : 0;
  return r;
}

}
__AC_END

#endif
