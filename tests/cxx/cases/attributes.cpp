// flags: -std=gnu++17
// native: skip bit-fields are not laid out as Microsoft does
extern "C" int printf(const char *, ...);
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
__attribute__((weak)) void weakf() {} __attribute__((weak)) int weakv = 3; extern int undefweak __attribute__((weak)); int uw() { return &undefweak ? 1 : 0; }
__attribute__((always_inline)) inline int ai(int x) { return x + 1; } __attribute__((noinline)) int ni(int x) { return ai(x); }
[[gnu::always_inline]] inline int ai2(int x) { return x + 1; } [[gnu::noinline, gnu::cold]] int ni2(int x) { return ai2(x); } [[gnu::used]] static int usedv = 3; __attribute__((used)) static void usedf() {}
struct Q { int k; Q(int k) : k(k) { printf("init %d\n", k); } ~Q() { printf("fini %d\n", k); } };
Q last(9); __attribute__((init_priority(2000))) Q first(1); [[gnu::init_priority(1000)]] Q zeroth(0); Q mid __attribute__((init_priority(3000))) = 2; int dyn = printf("dyn\n");
__attribute__((constructor)) void ct() { printf("ctor\n"); } __attribute__((constructor(200))) void ct2() { printf("ctor200\n"); }
struct __attribute__((aligned(32))) Al { int x; }; struct alignas(64) Al2 { char c; }; int alv __attribute__((aligned(128))); struct Pk { char c; int i; long l; } __attribute__((packed)); struct Pm { char c; int i __attribute__((packed)); int j __attribute__((aligned(16))); };
typedef int __attribute__((may_alias)) aint; int alias(float f) { return *(aint *)&f; } typedef int unal __attribute__((aligned(1)));
int named() __asm__("real_name"); int named() { return 7; } int nvar __asm__("real_var") = 8; extern int ev __asm__("real_var"); struct Ma { void f() __asm__("member_name"); static int s __asm__("static_name"); }; void Ma::f() {} int Ma::s = 1;
extern "C" int aliased() { return 4; } int al() __attribute__((alias("aliased")));
__attribute__((section(".mysec"))) int secv = 5; __attribute__((section(".mytext"))) void secf() {}
__attribute__((warn_unused_result)) int wur(); __attribute__((nonnull(1), returns_nonnull)) char *nn(char *p) { return p; } __attribute__((format(printf, 1, 2))) void fmt(const char *, ...); __attribute__((malloc, alloc_size(1))) void *ma(unsigned long); __attribute__((pure)) int pu(int); __attribute__((const)) int co(int); struct __attribute__((unused)) Un {}; enum E { e1 __attribute__((deprecated)), e2 }; enum __attribute__((packed)) Ep { ep1 }; __attribute__((flatten)) void fl() {} __attribute__((no_sanitize("address"))) void ns() {} __attribute__((optimize("O2"))) void op() {} [[noreturn]] void nr(); struct Tr { int x; } __attribute__((__trivial_abi__));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused"
#pragma GCC diagnostic pop
int main() { printf("%zu %zu %zu %zu %zu %zu\n", sizeof(Al), alignof(Al2), (decltype(sizeof 0))&alv % 128, sizeof(Pk), sizeof(Pm), sizeof(Ep)); printf("%x %d %d %d %d\n", alias(1.0f), named(), ev, al(), uw() + ni(1) + ni2(2)); int un __attribute__((unused)); [[maybe_unused]] int mu; label: __attribute__((unused)); }
