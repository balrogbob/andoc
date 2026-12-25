#include <stdio.h>
template <bool B, class T = void> struct enable_if {};
template <class T> struct enable_if<true, T> {
  typedef T type;
};
template <bool B, class T = void> using enable_if_t = typename enable_if<B, T>::type;
template <class T> struct is_int {
  static constexpr bool value = false;
};
template <> struct is_int<int> {
  static constexpr bool value = true;
};
template <class T> typename enable_if<is_int<T>::value, int>::type f(T) { return 1; }
template <class T> typename enable_if<!is_int<T>::value, int>::type f(T) { return 2; }
template <class T, enable_if_t<is_int<T>::value, int> = 0> int g(T) { return 1; }
template <class T, enable_if_t<!is_int<T>::value, int> = 0> int g(T) { return 2; }
template <class...> using void_t = void;
template <class T, class = void> struct has_size {
  enum { v = 0 };
};
template <class T> struct has_size<T, void_t<decltype(((T *)0)->size())>> {
  enum { v = 1 };
};
template <class T> auto h(T t) -> decltype(t.size()) { return t.size(); }
int h(...) { return -1; }
struct X {
  int size() { return 42; }
};
int main() {
  printf("%d %d %d %d\n", f(1), f('a'), g(1), g(2.0));
  printf("%d %d %d %d\n", (int)has_size<X>::v, (int)has_size<int>::v, h(X()), h(1));
}
