#include <cstdio>
template <bool B, class T = void> struct ei {
  using type = T;
};
template <class T> struct ei<false, T> {};
template <bool B, class T = void> using ei_t = typename ei<B, T>::type;
template <bool B> struct bc {
  static const bool value = B;
};
template <class... Ts> using all_of = bc<(Ts::value && ...)>;
template <class T> struct neg : bc<!T::value> {};
template <class T> struct ptr : bc<false> {};
template <class T> struct ptr<T *> : bc<true> {};
template <class T, class U> struct both : bc<(sizeof(U) > 1)> {};
template <class T, class D, class = void> struct P {
  static const int v = 0;
};
template <class T, class D> struct P<T, D, ei_t<all_of<ptr<D>, both<T, D>>::value>> {
  static const int v = 1;
};
template <class T, class D> struct P<T, D, ei_t<all_of<neg<ptr<D>>, both<T, D>>::value>> {
  static const int v = 2;
};
int main() { printf("%d %d %d\n", P<int, char>::v, P<int, int *>::v, P<int, long>::v); }
