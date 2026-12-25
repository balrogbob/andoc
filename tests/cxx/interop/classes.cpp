// A class hierarchy used on both sides.
#include <stdio.h>
struct Str { char *p; int n; Str(const char *); Str(const Str &); Str(Str &&) noexcept; ~Str(); Str &operator=(const Str &); };
struct Small { int a, b; }; struct Mixed { double d; int i; }; struct Big { long a[5]; };
struct Trivial { float x, y, z; float len() const; };
struct Empty {}; struct NonTriv { int v; NonTriv(int); ~NonTriv(); };
struct Base { int b; Base(int); virtual ~Base(); virtual int f(int) const; virtual Str name(); virtual NonTriv nt(NonTriv x); };
struct Second { long s = 5; virtual int g(); virtual ~Second(); };
struct VB { int vb; VB(int); virtual int h(); virtual ~VB(); };
struct Mid1 : virtual VB { int m1; Mid1(); int h() override; };
struct Mid2 : virtual VB { int m2; Mid2(); virtual int k(); };
struct Most : Base, Second, Mid1, Mid2 { char z; Most(); ~Most(); int f(int) const override; int g() override; int h() override; int k() override; Str name() override; };
struct Cov : Second, Base { Cov(); Cov *self(); Str name() override; };
Small small(Small, int); Mixed mixed(Mixed, double); Big big(Big, char); Trivial triv(Trivial, float); int empty(int, Empty, int); NonTriv nontriv(NonTriv, NonTriv &&, const NonTriv &);
Str concat(Str a, const Str &b);
Base *make_base(); Most *make_most(); int use_base(Base &b); int use_vb(VB &v); int use_second(Second *s);
typedef int (Base::*PMF)(int) const; PMF get_pmf(); int call_pmf(const Base &b, PMF p, int x); int Base::*get_pm();
extern int shared; extern const int cshared; inline int inl(int x) { static int calls; return x + ++calls; }
int call_inl(); namespace ns { extern Str gs; int over(int); int over(double); int over(const char *, ...); }
enum class E : unsigned char { a, b }; E flip(E); int refs(int &, int &&, const int &); int arr(int (&a)[3]); void del(Base *b); Base *arrnew(); void arrdel(Base *);
#if PART == 1
#include <stdlib.h>
#include <string.h>
Str::Str(const char *s) : p(strdup(s)), n(strlen(s)) { printf("Str(%s)\n", p); }
Str::Str(const Str &o) : p(strdup(o.p)), n(o.n) { printf("Str(const&)\n"); }
Str::Str(Str &&o) noexcept : p(o.p), n(o.n) { o.p = nullptr; printf("Str(&&)\n"); }
Str::~Str() { printf("~Str(%s)\n", p ? p : "-"); free(p); }
Str &Str::operator=(const Str &o) { if (this != &o) { free(p); p = strdup(o.p); n = o.n; } return *this; }
NonTriv::NonTriv(int v) : v(v) {} NonTriv::~NonTriv() { printf("~NT%d\n", v); }
float Trivial::len() const { return x * x + y * y + z * z; }
Base::Base(int b) : b(b) { printf("Base %d\n", b); } Base::~Base() { printf("~Base\n"); } int Base::f(int x) const { return b + x; } Str Base::name() { return "Base"; } NonTriv Base::nt(NonTriv x) { return NonTriv(x.v + b); }
int Second::g() { return 7; } Second::~Second() { printf("~Second\n"); }
VB::VB(int v) : vb(v) { printf("VB %d %d\n", v, h()); } int VB::h() { return 1; } VB::~VB() { printf("~VB %d\n", h()); }
Mid1::Mid1() : VB(11), m1(1) { printf("Mid1 %d\n", h()); } int Mid1::h() { return 10 + m1; }
Small small(Small s, int k) { return {s.b, s.a + k}; } Mixed mixed(Mixed m, double d) { return {m.d + d, m.i * 2}; } Big big(Big b, char c) { b.a[4] += c; return b; }
Trivial triv(Trivial t, float f) { return {t.x * f, t.y * f, t.z * f}; } int empty(int a, Empty, int b) { return a - b; }
NonTriv nontriv(NonTriv a, NonTriv &&b, const NonTriv &c) { return a.v + b.v + c.v; }
Str concat(Str a, const Str &b) { char buf[64]; sprintf(buf, "%s%s", a.p, b.p); return buf; }
int use_base(Base &b) { Str s = b.name(); printf("name %s\n", s.p); return b.f(3) + b.nt(4).v; }
int use_vb(VB &v) { return v.h() + v.vb + (dynamic_cast<Mid2 *>(&v) ? 1000 : 0); }
PMF get_pmf() { return &Base::f; } int Base::*get_pm() { return &Base::b; }
int shared = 3; extern const int cshared = 4; int call_inl() { return inl(100); }
namespace ns { Str gs("gs"); int over(int) { return 1; } int over(double) { return 2; } int over(const char *, ...) { return 3; } }
void del(Base *b) { delete b; }
Base *arrnew() { return (Base *)new Str[2]{"x", "y"}; }
#else
Mid2::Mid2() : VB(22), m2(2) { printf("Mid2 %d %d\n", h(), k()); } int Mid2::k() { return 20 + m2; }
Most::Most() : Base(1), VB(33), z('z') { printf("Most %d %d %d\n", h(), k(), g()); } Most::~Most() { printf("~Most %d\n", h()); }
int Most::f(int x) const { return Base::f(x) * 10 + vb; } int Most::g() { return Second::g() + z; } int Most::h() { return Mid1::h() + 100; } int Most::k() { return Mid2::k() + 200; } Str Most::name() { Str st("st"); return concat("Mo", st); }
Cov::Cov() : Base(9) {} Cov *Cov::self() { return this; } Str Cov::name() { return "Cov"; }
Base *make_base() { return new Base(50); } Most *make_most() { return new Most; }
int use_second(Second *s) { Base *b = dynamic_cast<Base *>(s); return s->g() + (b ? b->b : -1); }
int call_pmf(const Base &b, PMF p, int x) { return (b.*p)(x); }
E flip(E e) { return e == E::a ? E::b : E::a; } int refs(int &a, int &&b, const int &c) { a++; b++; return a + b + c; } int arr(int (&a)[3]) { return a[0] + a[2]; }
void arrdel(Base *b) { delete[] (Str *)b; }
int main() {
  Small s = small({1, 2}, 3); printf("%d %d\n", s.a, s.b); Mixed m = mixed({1.5, 2}, 2); printf("%g %d\n", m.d, m.i);
  Big b = big({{1, 2, 3, 4, 5}}, 6); printf("%ld %ld\n", b.a[0], b.a[4]); Trivial t = triv({1, 2, 3}, 2); printf("%g\n", t.len()); printf("%d\n", empty(5, Empty(), 3));
  NonTriv two(2); NonTriv n = nontriv(1, static_cast<NonTriv &&>(two), two); printf("%d\n", n.v);
  { Str cd("cd"); Str c = concat("ab", cd); printf("%s\n", c.p); c = ns::gs; printf("%s\n", c.p); }
  Base *bp = make_base(); printf("%d\n", use_base(*bp)); del(bp);
  Most *mp = make_most(); printf("%d %d %d\n", use_base(*mp), use_vb(*mp), use_second(mp)); printf("%d %d\n", call_pmf(*mp, get_pmf(), 2), mp->*get_pm()); del(mp);
  { Most l; Most l2(l); printf("%d\n", use_vb(l2)); }
  Cov c; printf("%d %d\n", use_base(c), use_second(c.self()));
  printf("%d\n", inl(1)); printf("%d\n", call_inl()); printf("%d %d\n", shared, cshared); printf("%d %d %d\n", ns::over(1), ns::over(1.), ns::over("", 1));
  int x = 1; printf("%d %d\n", (int)flip(E::a), refs(x, 5, 6)); printf("%d\n", x); int a3[3] = {1, 2, 3}; printf("%d\n", arr(a3));
  arrdel(arrnew()); Second sec; printf("%d\n", use_second(&sec));
}
#endif
