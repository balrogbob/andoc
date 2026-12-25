#include <cstdio>
struct rv { enum value : unsigned char { a_v, b_v }; template<value V> struct tag { constexpr operator value() const { return V; } constexpr operator rv() const noexcept { return rv(V); } };
 constexpr rv() : v(a_v) {} constexpr rv(value x) : v(x) {} template<value V> constexpr rv(tag<V>) noexcept : v(V) {}
 constexpr operator value() const { return v; } static constexpr tag<a_v> a{}; static constexpr tag<b_v> b{}; value v; };
int f(rv x) { return x.v; }
int main() { rv q = rv::b; printf("%d %d %d\n", f(rv::b), f(rv::a), q.v); }
