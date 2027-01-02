// Members defined outside of their class: a member class specialized, private names in
// the return types of templates, default arguments of lambdas in them.
// flags: -std=c++20
#include <stdio.h>

namespace member_class {
struct M {}; struct C;
template<class A, class B> struct Proxy { class Result { public: int r() { return 1; } }; Result run() { return Result(); } static int n(); };
using CP = Proxy<C, M>;
template<> class CP::Result { public: int q() { return 2; } };
template<> int CP::n() { return 7; }
int run() { return CP::Result().q() != 2 || CP::n() != 7 || Proxy<M, M>::Result().r() != 1; }
}

namespace private_return_type {
template<class T> concept IsL = true;
class S { struct FI { int a; }; FI f{4}; template<IsL L> FI* get(int, L&); template<IsL L> const FI* get(int, L&) const; public: int go() { int z; const S& c = *this; return get(1, z)->a + c.get(1, z)->a; } };
template<IsL L> S::FI* S::get(int b, L&) { FI* p = &f; return p; }
template<IsL L> const S::FI* S::get(int b, L&) const { return &f; }
int run() { S s; return s.go() != 8; }
}

namespace lambda_default {
struct C { int f(); }; 
enum class MF { None, V };
int C::f() { auto m = [&](int a, MF y = MF::V) -> int { return a + (int)y; }; return m(1); }
int run() { return C().f() != 2; }
}

int main() {
  printf("member_class %d\n", member_class::run());
  printf("private_return_type %d\n", private_return_type::run());
  printf("lambda_default %d\n", lambda_default::run());
}
