// flags: -std=c++20
// Partial specializations that differ in their requires clauses only.
template<class I> struct C { static const int v = 0; };
template<class I> requires requires { typename I::a; } struct C<I> { static const int v = 1; };
template<class T> struct C<T*> { static const int v = 3; };
template<class I> requires requires { typename I::b; } struct C<I> { static const int v = 2; };
struct A { using a = int; }; struct B { using b = int; };
static_assert(C<A>::v == 1 && C<B>::v == 2 && C<int>::v == 0 && C<A*>::v == 3);
template<class T> requires requires(T t) { t.a(); } int f(T) { return 1; }
template<class T> requires requires(T t) { t.b(); } int f(T) { return 2; }
struct X { void a(); }; struct Y { void b(); };
int main() { return f(X()) == 1 && f(Y()) == 2 ? 0 : 1; }
