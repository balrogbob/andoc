#include <stdio.h>
template <class T> int f(T) { return 1; }
template <class T> int f(T *) { return 2; }
template <class T> int f(const T *) { return 3; }
int f(int *) { return 4; }
template <class T> int g(T &) { return 1; }
template <class T> int g(T &&) { return 2; }
template <class T> int g(const T &) { return 3; }
template <class T> int h(T, T) { return 1; }
template <class T, class U> int h(T, U) { return 2; }
template <class... T> int h(T...) { return 3; }
template <class T, class... U> int h2(T, U...) { return 1; }
template <class T> int h2(T) { return 2; }
template <class T> struct V {};
template <class T> int k(T) { return 1; }
template <class T> int k(V<T>) { return 2; }
template <class T> int k(V<V<T>>) { return 3; }
int k(V<int>) { return 4; }
int main() {
  int i = 0;
  const int c = 0;
  char ch;
  printf("%d %d %d %d\n", f(i), f(&ch), f(&c), f(&i));
  printf("%d %d %d\n", g(i), g(c), g(3));
  printf("%d %d %d %d %d\n", h(1, 2), h(1, 'c'), h(1, 2, 3), h2(1), h2(1, 2));
  printf("%d %d %d %d\n", k(1), k(V<char>()), k(V<V<char>>()), k(V<int>()));
}
