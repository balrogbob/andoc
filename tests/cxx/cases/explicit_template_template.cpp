// Explicit template template arguments leave a parameter to be converted to.
#include <vector>
template<class T> struct Sp { int n; Sp(const std::vector<int> &v) : n(v.size()) {} Sp(int k) : n(k) {} };
template<template<class> class S, class T> bool lt(S<T> a, S<T> b) { return a.n < b.n; }
template<class T> bool f1(const std::vector<int> &a, Sp<T> b) { return lt<Sp, T>(a, b); }
template<class T> bool f2(const std::vector<int> &a, Sp<T> b) { return lt<Sp, const T>(a, b); }
bool g(const std::vector<int> &a, Sp<const int> b) { return lt<Sp, const int>(a, b); }
bool h(const std::vector<int> &a, Sp<int> b) { return lt<Sp, int>(a, b) + f1(a, b); }
bool k(const std::vector<int> &a, Sp<const int> b) { return f1(a, b); }
bool l(const std::vector<int> &a, Sp<const int> b) { return f2(a, b); }
#include <cstdio>
int main() {
  std::vector<int> v{1, 2};
  printf("%d%d%d%d\n", g(v, 3), h(v, 2), k(v, 1), l(v, 5));
}
