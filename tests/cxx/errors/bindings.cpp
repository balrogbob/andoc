//# 1 name for the 2 parts
struct P { int a, b; }; void f(P p) { auto [x] = p; }
//# 3 names for the 2 parts
void f() { int a[2]; auto &[x, y, z] = a; }
//# is private
class P { int a, b; }; void f(P p) { auto [x, y] = p; }
//# base classes have members
struct B { int a; }; struct P : B { int b; }; void f(P p) { auto [x, y] = p; }
//# cannot be decomposed
void f() { auto [x] = 1; }
//# cannot be decomposed
union U { int a; }; void f(U u) { auto [x] = u; }
//# needs 'auto'
struct P { int a, b; }; void f(P p) { int [x, y] = p; }
//# redefinition
struct P { int a, b; }; void f(P p) { auto [x, x] = p; }
//# in its own initializer
void f() { auto [x] = x; }
//# needs an initializer
void f() { auto [x, y]; }
//# const type
struct P { int a, b; }; void f(P p) { const auto [x, y] = p; x = 1; }
//# invalid specifier
struct P { int a, b; }; constexpr auto [x, y] = P{1, 2};
//# reference
struct P { int a, b; }; P g(); void f() { auto &[x, y] = g(); }
