//# more than 1024 levels
template<int N> struct A { static const int v = A<N + 1>::v; }; int x = A<0>::v;
//# more than 1024 levels
template<class T> auto f(T t) { return f(&t); } int x = (f(1), 0);
//# in instantiation of 'g<A>(A)'
struct A {}; template<class T> int g(T t) { return t.nope; } template<class T> int h(T t) { return g(t); } int x = h(A());
//# in instantiation of 'B<int, void>'
template<class T, class U> struct B { U u; }; B<int, void> b;
//# cannot be called with
template<class T> void f(T, T); void g() { f(1, 2.0); }
//# cannot be called with
template<class T, class = typename T::type> void f(T); void g() { f(1); }
//# deleted
template<class T> void f(T) = delete; void g() { f(1); }
//# ambiguous
template<class T> void f(T, int); template<class T> void f(int, T); void g() { f(1, 1); }
//# more than one partial
template<class T, class U> struct A {}; template<class T> struct A<T, int> {}; template<class T> struct A<int, T> {}; A<int, int> a;
//# specialized after
template<class T> struct A {}; A<int> a; template<> struct A<int> {};
//# static_assert
template<class T> struct A { static_assert(sizeof(T) == 1); }; A<int> a;
//# expected a type
template<class T> struct A {}; A<3> a;
//# expected a value
template<int N> struct A {}; A<int> a;
//# argument
template<class T, class U> struct A {}; A<int> a;
//# argument
template<class T> struct A {}; A<int, int> a;
//# cannot be called with
template<class T> struct A { template<class U> A(U *); }; A a(1);
//# redefinition
template<class T> struct A {}; template<class T> struct A {};
//# incomplete
template<class T> struct A; A<int> a;
