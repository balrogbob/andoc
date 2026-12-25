// The default constructor is inherited too when the class has none.
#include <type_traits>
struct O { int a = 5; O() {} O(int x) : a(x) {} O(const O &) = default; };
struct T1 : O { using O::O; T1(const O &o) : O(o) {} };
struct T2 : O { using O::O; T2(long, long) {} };
struct T3 { T1 v; };
struct I0 { int a; };
struct T4 : I0 { using I0::I0; T4(long, long) {} };
int main() { T3 t; T1 u; T2 w; T4 x{}; return t.v.a + u.a + w.a == 15 && std::is_default_constructible<T4>::value ? 0 : 1; }
