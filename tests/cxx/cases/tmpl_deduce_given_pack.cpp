#include <cstdio>
template <class T> struct id {
  using type = T;
};
template <class T> using id_t = typename id<T>::type;
template <class C, class... T> struct fs {
  const char *s;
  template <class S> fs(const S &x) : s(x) {}
};
template <class... T> using fst = fs<char, id_t<T>...>;
template <class... T> int g(fst<T...> f, T &&...) {
  printf("%s\n", f.s);
  return sizeof...(T);
}
const unsigned char us[4] = "abc";
struct U {
  signed char s[6];
} u = {"ab"};
int main() { printf("%d %d %d\n", g("{}", 1, 2.0), us[1], u.s[1]); }
