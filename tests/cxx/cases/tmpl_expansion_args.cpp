#include <cstdio>
template <class C, class A = void (*)(), class = decltype(sizeof(C)), class = int> struct fac;
template <class C, class A, class X, class Y> struct fac {
  C c;
  static const int n = 1;
};
template <class C, class X, class Y> struct fac<C, int, X, Y> {
  C c;
  static const int n = 2;
};
template <class C, class... A> int def(const fac<A...> &f, const C &) { return sizeof...(A) * 10 + f.n; }
template <class C, class R = fac<C>> R init(C c) { return {c}; }
int main() { printf("%d %d\n", def(init('a'), 1), def(fac<char, int>{'c'}, 1)); }
