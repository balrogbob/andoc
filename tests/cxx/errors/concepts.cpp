// flags: -std=c++20
//# does not satisfy its constraints
template <class T> concept C = sizeof(T) > 4; template <C T> struct S {}; S<char> s;
//# cannot be called with
template <class T> concept C = sizeof(T) > 4; template <C T> int f(T); int x = f('a');
//# cannot be called with
template <class T> struct S { int f() requires(sizeof(T) > 4); }; int x = S<char>().f();
//# is ambiguous
template <class T> concept A = sizeof(T) > 1; template <class T> concept B = sizeof(T) > 2; template <A T> int f(T); template <B T> int f(T); int x = f(1);
//# cannot be called with
template <class T> int f(T) requires(sizeof(T)); int x = f(1);
//# static assertion failed
template <class T> concept C = requires(T t) { t.f(); }; static_assert(C<int>);
