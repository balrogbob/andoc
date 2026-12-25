// Operators that only lookup through arguments finds, declared after the
// template, in a closure of the template.
#include <cstdio>
template<class T> int twice(T &t) { return [&t]() { return (t << 1) + [&] { return f(t); }(); }(); }
struct S { int v; };
int operator<<(const S &s, int n) { return s.v << n; }
int f(const S &s) { return s.v * 100; }
int main() { S s{3}; std::printf("%d\n", twice(s)); }
