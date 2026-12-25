// Members that are defaulted outside of their class are defined in that file.
extern "C" int printf(const char *, ...);
struct S { int n = 3; S() {} S(const S &o) : n(o.n + 1) {} S &operator=(const S &o) { n = o.n + 10; return *this; } ~S() { printf("~S %d\n", n); } };
struct Base { virtual ~Base(); virtual int f() = 0; virtual int g(); };
struct G { G(); G(const G &); G(G &&) noexcept; G &operator=(const G &); ~G(); S s; };
struct D : Base { ~D(); int f() override { return 5; } S s; };
struct P { P(); P(const P &); int k; };
Base *make();
#if PART == 1
Base::~Base() = default;
int Base::g() { return 7; }
G::G() = default;
G::G(const G &) = default;
G::G(G &&) noexcept = default;
G &G::operator=(const G &) = default;
G::~G() = default;
D::~D() = default;
P::P() = default;
P::P(const P &) = default;
Base *make() { return new D; }
#else
int main() {
  G a, b(a);
  a = b;
  G c(static_cast<G &&>(a));
  P p;
  p.k = 4;
  P q(p);
  Base *x = make();
  printf("%d %d %d %d\n", c.s.n, q.k, x->f(), x->g());
  delete x;
}
#endif
