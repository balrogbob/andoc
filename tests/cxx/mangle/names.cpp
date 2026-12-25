typedef unsigned long size_t;
struct A { int f(); int f(int) const; int f() volatile; void g() &; void g() &&; void h() const &; A(); A(int); ~A(); static int s(A *, A &, A &&, const A *, A *const *); operator int(); operator const char *() const; operator A *(); A &operator=(const A &); A operator+(const A &) const; A &operator++(); A operator++(int); int operator[](int); int operator()(int, ...); A *operator->(); bool operator!() const; void *operator new(size_t); void operator delete(void *); static int sm; struct In { void m(In, A); enum class E { x }; E e(E); struct In2 { void z(In2 *, In *, A *); }; }; };
int A::f() { return 0; } int A::f(int) const { return 0; } int A::f() volatile { return 0; } void A::g() & {} void A::g() && {} void A::h() const & {} A::A() {} A::A(int) {} A::~A() {}
int A::s(A *, A &, A &&, const A *, A *const *) { return 0; } A::operator int() { return 0; } A::operator const char *() const { return 0; } A::operator A *() { return 0; } A &A::operator=(const A &) { return *this; } A A::operator+(const A &) const { return *this; } A &A::operator++() { return *this; } A A::operator++(int) { return *this; } int A::operator[](int) { return 0; } int A::operator()(int, ...) { return 0; } A *A::operator->() { return this; } bool A::operator!() const { return 0; } void *A::operator new(size_t) { return 0; } void A::operator delete(void *) {} int A::sm;
void A::In::m(In, A) {} A::In::E A::In::e(E e) { return e; } void A::In::In2::z(In2 *, In *, A *) {}
void prim(bool, char, signed char, unsigned char, short, unsigned short, int, unsigned, long, unsigned long, long long, unsigned long long, float, double, long double, wchar_t, char16_t, char32_t, __int128, unsigned __int128, decltype(nullptr)) {}
void none() {} void va(int, ...) {}
void ptrs(int *, const int *, int *const, const int *const *, volatile int *, const volatile int &, int &&, void *) {}
void fns(void (*)(), int (*)(int, char), int (&)(double), void (*(*)(int))(char), void (*)(void (*)())) {}
void arrs(int (*)[3], int (&)[4], const int (&)[5], int[7], char (*)[2][3]) {}
void mems(int A::*, int (A::*)(int), int (A::*)(int) const, const int A::*, void (A::*)() &, A A::In::*) {}
void subs(A, A, A *, A *, const A &, const A &, A::In, A::In *, A::In::E) {}
void fsubs(int (*)(A *), int (*)(A *), A *, void (*)(int (*)(A *))) {}
namespace n1 { struct T {}; void f(T) {} int v; const int cv = 1; extern const int ev; const int ev = 2; namespace n2 { void f(T *, T) {} struct T {}; void f(T, n1::T) {} } inline namespace v2 { void g(T) {} } T operator+(T a, T) { return a; } bool operator==(T, T) { return 0; } T operator-(T a) { return a; } T operator*(T a) { return a; } T operator&(T a) { return a; } }
namespace { void anon(int) {} int av = 5; struct X { void m(); }; void X::m() {} } int useanon() { (void)&n1::cv; const int *volatile pcv = &n1::cv; anon(1); X().m(); return av; }
namespace std { struct S {}; void f(S, S *) {} struct allocator {}; void g(allocator) {} namespace n { void h(S) {} } }
extern "C" void cfun(int) {} extern "C" int cvar; int cvar = 1;
enum En { e0 }; void en(En, En *) {} int operator""_u(unsigned long long) { return 0; } int operator""_s(const char *, size_t) { return 0; }
int operator,(A, n1::T) { return 0; } int operator<<(A &, int) { return 0; } A &operator+=(A &a, int) { return a; } int operator&&(A, int) { return 0; } int operator->*(A, int) { return 0; } int operator~(A) { return 0; } int operator<=(A, int) { return 0; }
struct V { virtual void f(); virtual ~V(); }; void V::f() {} V::~V() {} struct V2 { virtual void g(); virtual ~V2(); }; struct W : V, V2 { void g() override; void f() override; ~W(); }; void W::g() {} void W::f() {} W::~W() {}
struct VV : virtual V { VV(); void f() override; ~VV(); }; VV::VV() {} void VV::f() {} VV::~VV() {} struct VW : VV, V2 { VW(); void f() override; ~VW(); }; VW::VW() {} void VW::f() {} VW::~VW() {}
struct Cv { virtual V *c(); }; struct Cw : Cv { VW *c() override; }; V *Cv::c() { return 0; } VW *Cw::c() { return 0; }
inline int loc() { static int s; struct L { int q() { static int r; return ++r; } } l; { static int s; s++; } return ++s + l.q(); } int useloc() { return loc(); }
int stat() { static int a; { static int a; a++; } static A obj; return ++a; }
struct Ct { Ct() { static int k; k++; struct Z { void zz() { static int kk; kk++; } }; Z().zz(); } }; Ct ct; inline A ia; const int &ref = 5; static const A &sref = A();
void noex(void (*)() noexcept, void (*)() noexcept(false)) {}
typedef int Fn(int); void cvfn(Fn A::*, Fn *, Fn &) {} void constpar(const int, const A, int *const) {}
auto aret() { return 1; } decltype(auto) dret(int &x) { return (x); } typedef struct { int a; void m() {} } Td; void td(Td t) { t.m(); }
