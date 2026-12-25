namespace g { namespace r {
template<class T> class O { T* p; friend class L; friend struct S; protected: int v = 3; public: O(){} };
typedef O<int> I;
struct Use : I { };
class L : public I { public: int get() { return v; } explicit L(int) {} int empty() const { return 0; } };
}
using r::L; 
namespace r { struct S { int k = 2; int f(I& i) { return i.v; } }; }
int f() { L l(1); r::S s; return l.get() + l.empty() + s.f(l); }
}


namespace h {
template<class T, int N = 0> class O { friend class M; friend class Q; protected: T v = 5; };
class M : public O<int> { public: int get() { return v; } };
class Q : public O<int, 1> { public: int get() { return v; } };
}
using h::M;
int use() { M m; h::Q q; return m.get() + q.get(); }
int main() { g::r::L x(1); return g::f() + use() != 16; }
