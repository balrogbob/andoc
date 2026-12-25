#define V(x) __attribute__((visibility(x)))
class V("default") Pub { public: virtual int f(); static int s; int g() { return 1; } }; int Pub::f() { return 1; } int Pub::s = 3;
class V("hidden") Hid { public: virtual int f(); static int s; void n(); }; int Hid::f() { return 1; } int Hid::s = 3; void Hid::n() {}
struct __attribute__((visibility("hidden"))) H2 { V("default") void a(); void b(); }; void H2::a() {} void H2::b() {}
#pragma GCC visibility push(hidden)
int hv; void hf() {} struct Hs { void m(); virtual void v(); }; void Hs::m() {} void Hs::v() {}
#pragma GCC visibility push(default)
int dv; void df() {}
#pragma GCC visibility pop
void hf2() {}
#pragma GCC visibility pop
namespace V("hidden") hn { void inh() {} V("default") void notinh() {} }
struct V("hidden") Vb { virtual ~Vb(); }; struct Vd : Vb { Vd(); virtual void f(); }; Vd::Vd() {} void Vd::f() {} Vb::~Vb() {}
inline V("hidden") int hin() { static int s; return ++s; } int use() { return hin(); }
class V("hidden") Out { struct In { void f(); static int s; }; V("default") static int d; }; void Out::In::f() {} int Out::In::s; int Out::d;
extern V("hidden") int declared; int declared = 3; V("protected") void prot() {} namespace hn { int again; } namespace V("hidden") hn { int more; }
enum V("hidden") E { ea }; struct V("hidden") St { static int a __attribute__((aligned(64))); static int b V("default"); }; int St::a, St::b;
