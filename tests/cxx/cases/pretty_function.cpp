// The text of __PRETTY_FUNCTION__, from which programs take the names of types
// and enumerators, also in constant expressions.
// std: c++20
#include <stdio.h>
#include <string.h>

template<class T> constexpr const char *all() { return __PRETTY_FUNCTION__; }
constexpr bool same(const char *a, const char *b, int n) {
  for (int i = 0; i < n; i++)
    if (a[i] != b[i])
      return false;
  return true;
}
struct Name { const char *s; int n; };
constexpr Name after(const char *s, const char *key) {
  int k = 0;
  while (key[k])
    k++;
  while (!same(s, key, k))
    s++;
  s += k;
  int n = 0;
  while (s[n] != ']' && s[n] != ';')
    n++;
  return {s, n};
}
template<class DesiredTypeName> constexpr Name type_name() {
  constexpr const char *p = __PRETTY_FUNCTION__;
  return after(p, "DesiredTypeName = ");
}
template<auto V> constexpr Name value_name() { return after(__PRETTY_FUNCTION__, "V = "); }

namespace q {
struct S {};
template<class T> struct W {
  template<int N> static const char *f() { return __PRETTY_FUNCTION__; }
};
enum class Color { red, green = 5 };
enum Plain { one, two };
}
static_assert(type_name<q::S>().n == 4 && same(type_name<q::S>().s, "q::S", 4));
static_assert(value_name<q::Color::green>().n == 15);

template<class... P> const char *pack(P...) { return __PRETTY_FUNCTION__; }
int plain(int, char) { return !strcmp(__PRETTY_FUNCTION__, "int plain(int, char)"); }

static void show(Name n) { printf("%.*s\n", n.n, n.s); }

int main() {
  show(type_name<int>());
  show(type_name<q::S>());
  show(type_name<q::Color>());
  show(value_name<q::Color::green>());
  show(value_name<q::Color(7)>());
  show(value_name<q::two>());
  show(value_name<5>());
  show(value_name<true>());
  show(after(q::W<q::S>::f<3>(), "N = "));
  show(after(q::W<q::S>::f<3>(), "; T = "));
  show(after(pack(1, 2.5), "P = "));
  printf("%d %d %s\n", plain(1, 'a'), !strcmp(all<int>(), "constexpr const char* all() [with T = int]"), __func__);
}
