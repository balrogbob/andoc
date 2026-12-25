//# was not declared
int main() { return x; }
//# is private
class A { int x; }; int f(A &a) { return a.x; }
//# is protected
class A { protected: void m(); }; void f(A &a) { a.m(); }
//# deleted
struct A { A() = delete; }; A a;
//# deleted
struct A { A(int); A(const A &) = delete; }; A f(A &a) { return a; }
//# ambiguous
void f(int, double); void f(double, int); void g() { f(1, 1); }
//# cannot be called
void f(int *); void g() { f(1); }
//# no function
void f(int *); void f(char *); void g() { f(1); }
//# abstract
struct A { virtual void f() = 0; }; A a;
//# abstract
struct A { virtual void f() = 0; }; struct B : A {}; void g() { new B; }
//# override
struct A { void f(); }; struct B : A { void f() override; };
//# final
struct A { virtual void f() final; }; struct B : A { void f() override; };
//# final
struct A final {}; struct B : A {};
//# no default constructor
struct A { A(int); }; A a;
//# redefinition
int f() { return 1; } int f() { return 2; }
//# redefinition
int g() { int x; int x; }
//# redefinition
struct A {}; struct A {};
//# const
void f() { const int x = 1; x = 2; }
//# const
struct A { int x; void f() const { x = 1; } };
//# const
void f() { const int x; }
//# reference
void f() { int &r; }
//#
void f() { int &r = 5; }
//#
void f() { const int x = 1; int &r = x; }
//# narrowing
int x{2.5};
//# narrowing
char c[] = {1000};
//# static assertion failed
static_assert(1 == 2, "no");
//# not a constant
int f(); constexpr int x = f();
//# passes the initialization
void f(int k) { switch (k) { case 1: int x = 1; case 2:; } }
//# passes the initialization
void f() { goto l; int x = 1; l:; }
//# undeclared label
void f() { goto l; }
//# explicit
struct A { explicit A(int); }; A a = {1};
//#
struct A { explicit A(int); }; void f(A); void g() { f(1); }
//# has no member
struct A {}; int f(A a) { return a.x; }
//# incomplete
struct A; A a;
//# incomplete
struct A; int f(A *a) { return a->x; }
//# ambiguous
struct A { int x; }; struct B : A {}; struct C : A {}; struct D : B, C {}; int f(D &d) { return d.x; }
//# not a member
namespace n {} int x = n::y;
//# expected
int x = int::y;
//# inaccessible
struct A {}; class B : A {}; A *f(B *b) { return b; }
//#
int *p = 1;
//#
void f(void *v) { int *p = v; }
//#
enum E { a }; E e = 1;
//#
enum class E { a }; int x = E::a;
//# invalid cast
struct A {}; int f(A a) { return static_cast<int>(a); }
//# invalid cast
struct A {}; struct B {}; B *f(A *a) { return static_cast<B *>(a); }
//#
const int *f(); int *g() { return const_cast<double *>(f()); }
//# return
struct A {}; int f() { return A(); }
//# not supported yet
template <class T> T f(T);
//# expected 'catch'
void f() { try { } }
//# after 'catch (...)'
void f() { try { } catch (...) { } catch (int) { } }
//# passes the initialization
void f() { goto l; try { l:; } catch (...) { } }
//# in a handler of a constructor
struct A { A() try { } catch (...) { return; } };
//# abstract
struct A { virtual void f() = 0; }; void f(A &a) { throw a; }
//# not supported yet
void f() { auto l = [](auto x) { return x; }; }
//# operands
struct A {}; void f(A a, A b) { a + b; }
//# this
void f() { this; }
//# 'void'
struct A { void v; };
//# deduced
auto f(int x) { if (x) return 1; return 2.0; }
//# too many initializers
struct A { int x; }; A a = {1, 2};
//# too long
char s[3] = "abc";
//# duplicate case
void f(int x) { switch (x) { case 1: case 1:; } }
//# expected
int f() { return 1 }
//# expected
struct A { int x; }
int y;
//# unbalanced
void f() { if (1 { } }
//#
struct A { virtual int f(); }; struct B : A { double f(); };
//# direct base
struct A {}; struct B { B() : A() {} };
//# friend
struct A { friend int x; };
//# invalid type
int char x;
//# bit-field
struct A { double d : 3; };
//# delete
struct A { ~A() = delete; }; void f() { A a; }
//# member function
struct A { int f(); }; void g(A a) { a.f; int x = a.f; }
//# needs code
int f(); __thread int x = f();
//# needs code
struct A { ~A(); }; __thread A a;
//# is private
class A { typedef int T; }; A::T f();
//# is private
class A { typedef int T; static T v; }; int A::v = 1; A::T *p;
//# is private
class A { class B {}; void f(); }; A::B x;
