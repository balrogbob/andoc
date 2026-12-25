// Local variables of scalar types in return statements, conversion functions by name.
#include <cstdio>
#include <utility>
struct S { long v; S(long &&x) : v(x) {} };
S f() { long n = 3; return n; }
S g(long n) { return n; }
struct R { int k; R(long &&) : k(1) {} R(const long &) : k(2) {} };
R h(long n) { return n; }
R h2(long &n) { return n; }
R h3() { static long n = 1; return n; }
struct P { int k; P(int *&&) : k(1) {} P(int *const &) : k(2) {} };
P p(int *q) { return q; }
int main() { long x = 5; printf("%ld %ld %d %d %d %d\n", f().v, g(7).v, h(1).k, h2(x).k, h3().k, p(0).k); }
