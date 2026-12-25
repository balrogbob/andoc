#include <cstdio>
template <class T> struct A {
  template <class U> struct B {
    static int f() { return 1; }
  };
  template <class U> struct B<U *> {
    static int f() { return 2; }
  };
  template <class U, class = void> int g(U);
  template <int N> int h() { return N; }
  int z();
  template <class U> static int s;
};
template <> template <> struct A<int>::B<char> {
  static int f() { return 3; }
};
template <> int A<char>::z() { return 9; }
template <class T> int A<T>::z() { return 8; }
template <class T> template <class U, class V> int A<T>::g(U) { return sizeof(U) + sizeof(T); }
template <class T> template <class U> int A<T>::s = sizeof(U) * 10;
template <> template <> int A<int>::h<5>() { return 55; }
int main() {
  A<int> a;
  A<char> c;
  printf("%d%d%d %d %d%d %d %d%d\n", A<int>::B<int>::f(), A<int>::B<int *>::f(), A<int>::B<char>::f(),
         a.g('c'), a.z(), c.z(), A<int>::s<short>, a.h<4>(), a.template h<5>());
}
