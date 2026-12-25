// Errors with their messages.
//# 'P' is private
class A { class P {}; }; A::P x;
//# 'A::s()' is private
class A { static int s(); }; int f() { return A::s(); }
//# 'A::~A()' is private
class A { ~A(); }; void f() { A a; }
//# 'A::A()' is private
class A { A(); }; A *f() { return new A; }
//# 'A::~A()' is private
class A { ~A(); public: A(); }; void f(A *a) { delete a; }
//# 'x' is protected in 'A', and the object is of type 'A'
struct A { protected: int x; }; struct B : A { int f(A &a) { return a.x; } };
//# 'x' is inaccessible
struct A { int x; }; struct B : private A {}; int f(B &b) { return b.x; }
//# 'A' is an inaccessible base of 'B'
struct A {}; struct B : private A {}; A *f(B *b) { return b; }
//# use of the deleted function 'A::A(const A &)'
struct A { A(const A &) = delete; A(); }; void g(A); void f(A &a) { g(a); }
//# use of the deleted function 'A::A()'
struct A { const int c; }; A a;
//# the constructor does not initialize the reference member 'r'
struct A { int &r; A() {} };
//# the constructor does not initialize the const member 'c'
struct A { const int c; A() {} };
//# 'B::f()' is marked 'override' but overrides nothing
struct A { virtual void f() const; }; struct B : A { void f() override; };
//# the return type of 'B::f()' does not fit that of 'A::f()'
struct A { virtual int f(); }; struct B : A { double f(); };
//# 'B::f()' overrides the final function 'A::f()'
struct A { virtual void f() final; }; struct B : A { void f(); };
//# 'A::f()' is marked 'override' but overrides nothing
struct A { void f() override; };
//# duplicate member 'x'
struct A { int x; int x; };
//# 'x' is a member of 'A' and needs an object
struct A { static void f() { x = 1; } int x; };
//# 'A::f()' cannot be called with ()
struct A { void f(); }; void g(const A &a) { a.f(); }
//# redefinition of 'f(int)'
int f(int); int f(int) { return 1; } int f(int) { return 2; }
//# 'f(int)' is redeclared with the return type 'double'
int f(int); double f(int);
//# redefinition of a default argument
void f(int = 1); void f(int = 2);
//# a default argument is missing for parameter 2
void f(int a = 1, int b);
//# cannot convert 'int' to 'A' in an initialization
struct A { explicit A(int); }; A a = 1;
//# cannot convert 'A' to 'int' in a return statement
struct A { explicit operator int(); }; int f(A a) { return a; }
//# a reference needs an initializer
int &r;
//# cannot convert 'int' to 'int &' in the initialization of a reference
int &r = 5;
//# cannot convert 'int' to 'int &&' in the initialization of a reference
int x; int &&r = x;
//# cannot convert 'const int' to 'int &' in the initialization of a reference
const int c = 1; int &r = c;
//# cannot convert 'int' to 'int *' in an initialization
int *p = 5;
//# cannot convert 'void *' to 'int *' in a return statement
int *f(void *p) { return p; }
//# cannot convert 'int' to 'E' in an initialization
enum E { A }; E e = 1;
//# cannot convert 'E' to 'int' in an initialization
enum class E { A }; int i = E::A;
//# 'A' was not declared in this scope
enum class E { A }; int i = A;
//# 'x' was not declared in this scope
int f() { return x; }
//# 'y' is not a member of 'n'
namespace n { int x; } int f() { return n::y; }
//# reference to 'x' is ambiguous
namespace a { int x; } namespace b { int x; } using namespace a; using namespace b; int f() { return x; }
//# invalid operands of '+': 'A' and 'int'
struct A {}; int f(A a) { return a + 1; }
//# 'A' does not convert to bool
struct A {}; void f(A a) { if (a) ; }
//# 'A' is an incomplete type
struct A; A a;
//# 'A' is an incomplete type
struct A; int f(A *a) { return a->x; }
//# cannot assign to an object of the const type 'const int'
int f() { const int x = 1; x = 2; return x; }
//# not an lvalue
int f() { 5 = 6; }
//# 'A' has no default constructor
struct A { A(int); }; A a;
//# 'A' has no default constructor
struct A { A(int); }; A a[2] = {1};
//# too many initializers for 'A'
struct A { int x; } a = {1, 2};
//# too many initializers for 'int[2]'
int a[2] = {1, 2, 3};
//# redefinition of 'x'
void f() { int x; int x; }
//# redefinition of 'x'
void f(int x) { int x; }
//# break outside of a loop or switch
int f() { break; }
//# duplicate case value
int f(int x) { switch (x) { case 1: case 1: ; } return 0; }
//# the jump to this label passes the initialization of a variable
int f(int x) { switch (x) { case 0: int y = 1; case 1: ; } return 0; }
//# the jump to 'l' passes the initialization of a variable
void f() { goto l; int x = 1; l: ; }
//# the initializer of 'y' is not a constant expression
constexpr int f(int x) { return x; } int g(int x) { constexpr int y = f(x); return y; }
//# static assertion failed
static_assert(1 == 2);
//# an object of the abstract type 'A'
struct A { virtual void f() = 0; }; A a;
//# an object of the abstract type 'A'
struct A { virtual void f() = 0; }; A *f() { return new A; }
//# 'A::f()' cannot be overloaded with an equal declaration
struct A { void f(); void f(); };
//# no member function or function 'g' matches this declaration
struct A { int f(); }; int A::g() { return 1; }
//# no member function or function 'f' matches this declaration
struct A { int f(); }; int A::f() const { return 1; }
//# 'A' cannot be a base class
struct A final {}; struct B : A {};
//# expected the name of a class
struct B : int {};
//# 'f' was not declared in this scope
struct A { friend int f(); }; int g() { return f(); }
//# expected an expression, not a type
struct A { typedef int T; }; int f() { return A::T; }
//# 'this' is not available here
int f() { return this->x; }
//# 'this' is not available here
struct A { static int f() { return this->x; } int x; };
//# redefinition of parameter 'a'
int f(int a, int a) { return a; }
//# cannot convert 'const char[2]' to 'int' in an initialization
int x = "a";
//# 'f(const char *)' cannot be called with (int)
void f(const char *); void g() { f(1); }
//# 'f(int)' cannot be called with ()
void f(int); void g() { f(); }
//# 'f(int)' cannot be called with (int, int)
void f(int); void g() { f(1, 2); }
//# no function 'f' can be called with (double, int)
void f(int); void f(char *); void g() { f(1.5, 2); }
//# the call of 'f(int)' is ambiguous: 'f(long)' and 'f(double)'
void f(long); void f(double); void g() { f(1); }
//# invalid cast from 'A *' to 'B *'
struct A {}; struct B {}; B *f(A *a) { return static_cast<B *>(a); }
//# dynamic_cast of the type 'A', which has no virtual functions
struct A {}; struct B : A {}; B *f(A *a) { return dynamic_cast<B *>(a); }
//# invalid cast from 'const int *' to 'int *'
const int *p; int *q = static_cast<int *>(p);
//# invalid cast from 'int *' to 'double *'
int i; double *d = static_cast<double *>(&i);
//# invalid cast from 'double' to 'int'
int x = reinterpret_cast<int>(1.5);
//# invalid cast from 'float *' to 'int *'
float f; int *p = const_cast<int *>(&f);
//# use of the deleted function 'A::operator=(const A &)'
struct A { A &operator=(const A &) = delete; }; void f(A &a, A &b) { a = b; }
//# use of the deleted function 'A::operator=(const A &)'
struct A { const int x = 1; }; void f(A &a, A &b) { a = b; }
//# use of the deleted function 'A::A(const A &)'
struct A { A(A &&); }; A f(A &a) { return A(a); }
//# 'V' is an ambiguous base of 'D'
struct V { int a; }; struct L : V {}; struct R : V {}; struct D : L, R {}; int f(D &d) { return d.a; }
//# 'V' is an ambiguous base of 'D'
struct V { int a; }; struct L : V {}; struct R : V {}; struct D : L, R {}; V *f(D *d) { return d; }
//# a destructor has no parameters
struct A { ~A(int); };
//# redeclaration of 'A' as a different kind of entity
struct A { int A(); };
//# an operator function needs a parameter of class or enumeration type
int operator+(int a, int b) { return 0; }
//# an operator function needs a parameter of class or enumeration type
struct A {}; A operator+(); 
//# 'operator=' must be a member function
struct A {}; int operator=(A &, int);
//# 'auto' needs an initializer
int main() { auto x; }
//# the return type is deduced as 'int' and as 'double'
auto f(int x) { if (x) return 1; return 2.0; }
//# a function without a result returns a value
void f() { return 1; }
//# the function returns 'int'
int f() { return; }
//# 'x' is private
class A { int x; friend void f(A); }; void g(A a) { a.x = 1; }
//# a const member or a reference cannot be mutable
struct A { mutable const int x; };
//# a static member function cannot be virtual
struct A { virtual static void f(); };
//# invalid specifier at namespace scope
virtual void f();
//# unknown linkage
extern "D" int x;
//# 'nothere' is not a namespace
using namespace nothere;
//# 'n' is not a namespace or class
using n::x;
//# 'x' is not a namespace
int x; namespace x {}
//# 'S' has no member 'b'
struct S { int a; }; int f() { S s; return s.b; }
//# 'S *' is not a class
struct S { int a; }; int f(S *s) { return s.a; }
//# 'S' has no operator->
struct S { int a; }; int f(S s) { return s->a; }
//# 'int' cannot be called
int f(int x) { return x(); }
//# invalid types 'int[int]'
int f(int x) { return x[1]; }
//# invalid operand of '*': 'int'
int f(int x) { return *x; }
//# the size of an array is negative or too large
int a[-1];
//# too many initializers for 'int[2]'
int f() { int n = 2; new int[2]{1, 2, 3}; return 0; }
//# the underlying type of an enumeration must be an integer type
enum E : float { A };
//# 'y' is not a member or base
struct A { A() : y(1) {} int x; };
//# more than one initializer for 'x'
struct A { A() : x(1), x(2) {} int x; };
//# more than one initializer for 'A'
struct A { A() : A(1) {} A(int) : A() {} }; struct B : A { B() : A(), A() {} };
//# a delegating constructor has no other initializers
struct A { A() : A(1), x(2) {} A(int); int x; };
//# 'f(int &)' cannot be called with (int)
int f(int &); int g() { return f(1); }
//# 'f(int *)' cannot be called with (const int *)
int f(int *); int g(const int *p) { return f(p); }
//# cannot assign to an object of the const type 'const int'
struct A { int f() const { return x = 1; } int x; };
//# a declaration needs a type
struct A { operator int; };
//# expected ';'
struct A { int x = 1 };
//# unbalanced '{'
int f() { if (1) { return 1; }
//# expected an expression
int f( { return 1; }
//# unbalanced '{'
int f() { return (1 + ; }
//# expected a name
struct { int x; }
//# invalid type
long long long x;
//# invalid type
unsigned double x;
//# redefinition of 'x'
inline int x = 1; int x = 2;
//# invalid digit in octal constant
int f() { int x = 08; return 'ab }
//# not an lvalue
struct A { enum { x }; void f() { x = 1; } };
//# a static member that is not inline is initialized outside of the class
struct A { static int s = 5; };
//# no variable 's' in 'A'
struct A {}; int A::s = 1;
//# expected ';'
void f() { extern int x = 1; }
//# a declaration that declares nothing
thread_local; 
//# 'int' is no range
void f() { for (int x : 5) ; }
//# 'A' is no range: it has no 'begin'
struct A {}; void f() { for (int x : A()) ; }
//# invalid operands of '+': 'std::nullptr_t' and 'int'
int f() { nullptr + 1; return 0; }
//# invalid operand of '--': 'bool'
int f(bool b) { return --b; }
//# delete of a value of type 'int'
int f() { int x; delete x; return 0; }
//# 'u8' was not declared in this scope
const char c = u8; int f() { return "a" "b" + "c"; }
//# 'T' is not a class or namespace
typedef int T; T::x y;
//# 'A::f()' cannot be called with ()
struct A { void f() &; }; void g() { A().f(); }
//# cannot convert 'int A::*' to 'int' in a return statement
struct A { int x; }; int A::*p = &A::x; int f() { return p; }
//# cannot convert 'void (A::*)()' to 'void (*)()' in an initialization
struct A { void f(); }; void (*p)() = &A::f;
//# invalid use of the member function 'A::f()'
struct A { void f(); }; void g(A a) { a.f; }
//# invalid cast from '<function>' to 'void (*)()'
struct A { void f(); }; void g(A a) { (void (*)())a.f; }
//# invalid operands of '?': 'int' and 'const char *'
int f(int x) { return x ? 1 : "a"; }
//# cannot convert 'void' to 'int' in a return statement
void v(); int f() { return v(); }
//# cannot convert 'void' to 'int' in an initialization
void v(); int f() { int x = v(); return x; }
//# expected an expression
int f() { return noexcept(1 + ); }
//# the return type of 'C::f()' does not fit that of 'B::f()'
struct D; struct B { virtual B *f(); }; struct C : B { D *f(); };
