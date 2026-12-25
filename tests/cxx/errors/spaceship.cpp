// flags: -std=c++20 -isystem @root@/include/c++
//# from the header <compare>
auto x = 1 <=> 2;
//# narrowing conversion
#include <__ac/compare_types.h>
auto x = -1 <=> 2u;
//# invalid operands
#include <__ac/compare_types.h>
auto x = 1 <=> nullptr;
//# invalid operands
#include <__ac/compare_types.h>
struct N {}; struct A { N n; auto operator<=>(const A &) const = default; }; bool f(A a) { return a < a; }
//# deleted
#include <__ac/compare_types.h>
struct A { int &r; auto operator<=>(const A &) const = default; }; auto f(A a) { return a.operator<=>(a); }
//# ambiguous
struct A { bool operator==(const A &); }; struct B { operator A() const; bool operator==(const A &) const; }; bool f(A a, B b) { return b == a; }
struct C { bool operator==(int) const; bool operator==(long) const; }; bool g(C c) { return c == 1u; }
//# instead of 'bool'
struct A { int operator==(const A &) const; }; bool f(A a) { return a != a; }
//# cannot be defaulted
struct A { int a; bool operator+(const A &) const = default; };
//# invalid operands
struct A { int a; }; bool f(A a) { return a == a; }
//# invalid operands
#include <__ac/compare_types.h>
bool f() { return (1 <=> 2) < 1; }
