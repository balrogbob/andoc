// flags: -std=c++20
//# divides by zero (line 1)
constexpr int f(int a) { return 1 / a; }
constexpr int a = f(1), b = f(0);
//# a signed integer overflows
constexpr int f(int a) { return a + 1; } static_assert(f(2147483647));
//# outside of an object
constexpr int f(int i) { int a[3] = {1, 2, 3}; return a[i]; } constexpr int x = f(3);
//# outside of an object
constexpr int f(int i) { int a[3] = {1, 2, 3}; return *(a + i); } constexpr int x = f(5);
//# null pointer
constexpr int f(int *p) { return *p; } constexpr int x = f(nullptr);
//# whose lifetime is over
constexpr int *g() { int l = 3; int *p = &l; return p; } constexpr int x = *g();
//# memory that was freed
constexpr int f() { int *p = new int(3); delete p; return *p; } constexpr int x = f();
//# twice
constexpr int f() { int *p = new int(3); delete p; delete p; return 1; } constexpr int x = f();
//# does not free the memory
constexpr int f() { int *p = new int(3); return *p; } constexpr int x = f();
//# delete[]
constexpr int f() { int *p = new int[3]; delete p; return 1; } constexpr int x = f();
//# the value of 'p' is not known
constexpr int f() { int p; return p; } constexpr int x = f();
//# throws an exception
constexpr int f(int x) { if (x) throw 1; return 1; } constexpr int x = f(1);
//# it calls 'g()', which is not constexpr
int g(); constexpr int f(int x) { return x ? g() : 0; } constexpr int x = f(1);
//# it calls 'g()', which is not defined yet
constexpr int g(); constexpr int x = g(); constexpr int g() { return 1; }
//# nested too deeply
constexpr int f(int x) { return f(x + 1); } constexpr int x = f(1);
//# the value of 'v' is not known
int v = 3; constexpr int x = v + 1;
//# the value of 'n' is not known
int f(int n) { constexpr int x = n + 1; return x; }
//# does not last
void f() { int l = 0; constexpr int *p = &l; }
//# shifts by a count
constexpr int x = 1 << 32;
//# ends without a value
constexpr int f(int x) { if (x) return 1; } constexpr int x = f(0);
//# not its own
int v; constexpr int f() { v = 1; return 2; } constexpr int x = f();
//# not reachable
constexpr int f(int x) { if (x) __builtin_unreachable(); return 2; } constexpr int x = f(1);
//# __cxa_pure_virtual
struct A { constexpr A() { f(); } constexpr void f() { g(); } constexpr virtual void g() = 0; }; struct B : A { constexpr void g() override {} }; constexpr B b;
//# consteval function 'f(int)' is not a constant expression: the value of 'n' is not known
consteval int f(int x) { return x; } int g(int n) { return f(n); }
//# consteval function 'A::A(int)' is not a constant
struct A { int v; consteval A(int x) : v(x) {} }; int g(int n) { A a(n); return a.v; }
//# the address of the consteval function
consteval int f(int x) { return x; } auto p = &f;
//# which has another size
int x = __builtin_bit_cast(int, 1.0);
//# trivially copyable
struct A { int x; ~A(); }; int f(A &a) { return __builtin_bit_cast(int, a); }
//# a signed integer overflows
constexpr __int128 big = (__int128)1 << 126; constexpr auto x = big * 2;
//# a signed integer overflows
constexpr __int128 big = (__int128)1 << 126; constexpr auto x = big + big;
//# a signed integer overflows
constexpr __int128 big = (__int128)1 << 126; constexpr auto x = -big - big - 1;
//# a signed integer overflows
constexpr __int128 big = (__int128)1 << 126; constexpr auto x = -(-big - big);
//# a signed integer overflows
constexpr __int128 big = (__int128)1 << 126; constexpr auto x = (-big - big) / -1;
//# the value of 'nx' is not known
namespace n { static int nx; } constexpr int x = n::nx;
//# consteval function 'f<int>(int)' is not a constant
template<class T> consteval int f(T x) { return x; } int g(int n) { return f(n); }
//# consteval function 'A::A<int>(const int &)' is not a constant
struct A { int v; template<class T> consteval A(const T &x) : v(x) {} }; int h(A a) { return a.v; } int g(int n) { return h(n); }
