#define T(...) __attribute__((abi_tag(__VA_ARGS__)))
struct T("cxx11") str { int x; str(); void m(); static int s; struct in { void q(); }; }; str::str() {} void str::m() {} int str::s; void str::in::q() {}
T("a", "b") int f() { return 1; } T("b", "a") void g(int) {} int T("v") var; str ret() { return str(); } void par(str) {} str var2; int noret(str *) { return 0; }
namespace N { inline namespace __attribute__((abi_tag("v2"))) v2 { struct S { void f(); }; void S::f() {} void h() {} S rs() { return S(); } } struct T("x") R {}; R r1(R) { return R(); } R r2() { return R(); } R rv; }
struct C { str mem(); void mem2(str, str); operator str(); }; str C::mem() { return str(); } void C::mem2(str, str) {} C::operator str() { return str(); }
inline namespace [[gnu::abi_tag]] foo { int nsv(str a, N::R) { return 0; } } void loc() { static str ls; struct L { str a() { static int k; return k++, str(); } }; L().a(); } T("t") inline int tagged(int) { static int st; return ++st; } int usei() { return tagged(1); }
str *ptr() { return 0; } str arrv[2]; void (*fp(str))(str) { return 0; } enum T("en") En { ee }; En enf() { return ee; } void enp(En) {}
namespace second {
struct T("cxx11") str { int x; str(); }; static str sv; inline void f() { static str ls; } void h() { f(); (void)&sv; } str::str() {}
inline namespace __attribute__((abi_tag)) foo { struct X { struct Y {}; void m(Y); }; X fx() { return {}; } enum E { e }; } X g1() { return X(); } X::Y g2() { return {}; } void X::m(Y) {} int g3(X) { return 1; } X g4(X) { return {}; } E g5() { return e; }
struct A { static str s; static str sf(int); str *p(); str operator+(int); str operator()(str, int); }; str A::s; str A::sf(int) { return {}; } str *A::p() { return 0; } str A::operator+(int) { return {}; } str A::operator()(str, int) { return {}; }
str (*gp())() { return 0; } void (*vp)(str); str const &rf() { return sv; } int A2(str (&)[3]) { return 0; } namespace M { str a; str q(int) { return {}; } } str z T("q"); T("cxx11", "p") str both() { return {}; }
struct T("in") Outer { str k(); struct In {}; In w(); T("own") void u(); }; str Outer::k() { return {}; } Outer::In Outer::w() { return {}; } void Outer::u() {} Outer::In w2() { return {}; }
extern "C" str ec() { return {}; }
}
