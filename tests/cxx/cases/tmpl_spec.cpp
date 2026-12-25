#include <stdio.h>
template <class T> struct S {
  static int id() { return 0; }
};
template <> struct S<int> {
  static int id() { return 1; }
};
template <class T> struct S<T *> {
  static int id() { return 2 + S<T>::id(); }
};
template <class T, class U> struct P {
  enum { v = 0 };
};
template <class T> struct P<T, T> {
  enum { v = 1 };
};
template <class T> struct P<T, int> {
  enum { v = 2 };
};
template <class T> int f(T) { return 1; }
template <> int f(int) { return 2; }
template <> int f<char>(char) { return 3; }
int main() {
  printf("%d %d %d %d\n", S<char>::id(), S<int>::id(), S<int *>::id(), S<char **>::id());
  printf("%d %d %d\n", P<char, char>::v, P<char, int>::v, P<char, long>::v);
  printf("%d %d %d\n", f(1.0), f(1), f('c'));
}
