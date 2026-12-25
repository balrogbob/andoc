#include <stdio.h>
template <class T> struct L {
  T x;
  enum { k = 1 };
};
template <class T, class U = int> struct M {
  T x;
  U u;
  enum { k = 2 };
};
template <template <class> class C, class T> struct W {
  C<T> c;
};
template <template <class...> class C, class... T> struct X {
  C<T...> c;
  static int k() { return C<T...>::k; }
};
template <template <class...> class C, class T> int inner(const C<T> &) { return sizeof(T); }
template <template <class, class> class C, class T, class U> int two(C<T, U>) {
  return sizeof(T) * 10 + sizeof(U);
}
int main() {
  W<L, char> w;
  printf("%zu\n", sizeof w);
  printf("%d %d %d\n", X<L, int>::k(), X<M, int>::k(), X<M, int, char>::k());
  printf("%d %d\n", inner(L<short>()), two(M<char, double>()));
}
