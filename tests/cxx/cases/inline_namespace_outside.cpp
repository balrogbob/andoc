// Members of an inline namespace defined with the name of the outer one.
#include <cstdio>
namespace a {
inline namespace v1 {
struct D { int v; };
struct E;
void show(D d);
int k(int);
template<class T> struct H { static int f(); };
extern int var;
struct C { void m(); static int s; };
D operator+(D, D);
namespace deep { int g(); }
}
int k(long);
}

inline void a::show(a::D d) { printf("%d\n", d.v); }
struct a::E { int e = 9; };
template<> struct a::H<int> { static int f() { return 11; } };
int a::var = 5;
void a::C::m() { puts("m"); }
int a::C::s = 4;
a::D a::operator+(D x, D y) { return {x.v + y.v}; }
int a::deep::g() { return 3; }

// `struct X` in a type-id that ends with ';' declares nothing.
struct sig { int n; };
struct F { using A = struct sig; A a; };

int main() {
  a::show(a::D{3} + a::D{4});
  a::C().m();
  printf("%d %d %d %d %d\n", a::E().e, 2, a::H<int>::f(), a::var + a::C::s, a::deep::g());
  F f = {{8}};
  printf("%d\n", f.a.n);
}
