#include <stdio.h>
template <class T> struct S {
  T v;
  int f() { return 1; }
  static int s;
  int unused() { return v.nothing(); }
};
template <class T> int S<T>::s = 3;
template <class T> struct R {
  int f();
  int g() { return 2; }
};
template <class T> int R<T>::f() { return sizeof(T); }
template struct R<int>;
template int R<char>::f();
template <class T> T id(T t) { return t; }
template int id(int);
template double id<double>(double);
extern template struct R<long>;
template struct R<long>;
template <class T> T var = 3;
template int var<int>;
int main() {
  S<int> s;
  printf("%d %d %d %d\n", s.f(), S<int>::s, R<int>().f(), R<long>().f());
}
