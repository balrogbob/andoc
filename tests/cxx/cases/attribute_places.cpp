// Attributes in all the places of a declaration.
extern "C" int printf(const char *, ...);
#define A(...) __attribute__((__VA_ARGS__))
extern "C" { A(visibility("default")) int A(noinline) e1(int x A(unused));
}
int A(noinline) e1(int x A(unused)) { return 1; }
A(noinline) static A(unused) inline int e2(A(unused) int x) { return 2; }
struct A(aligned(16)) P1 { int a A(aligned(8)), b; A(always_inline) P1() : a(1), b(2) {} A(noinline) explicit P1(int k) A(nothrow) : a(k), b(0) {} A(const) int g() const A(pure);
virtual A(noinline) ~P1() A(cold) {} A(always_inline) operator int() const { return a; } int operator()(int) const A(noinline);
static A(noinline) int st() { return 5; } friend A(noinline) int fr(P1 &p) { return p.a; } };
int P1::g() const { return b; } int P1::operator()(int k) const { return k; }
class A(visibility("default")) [[nodiscard]] P2 final : public P1 { using P1::P1;
public: void ov() A(deprecated("x")) {} unsigned bf A(packed) : 3; };
enum class A(unused) En : int { a A(unused) = 1, b [[maybe_unused]] };
typedef int I32 A(aligned(4));
using I64 A(aligned(8)) = long;
typedef struct A(packed) { char c;
int i; } Pk;
typedef struct { char c;
long l; } A(packed, aligned(2)) Pk2;
int arr[4] A(aligned(32)) = {1, 2, 3, 4}; A(unused) static const char *s1 A(section(".data")) = "x";
int *A(aligned(16)) ptr;
int A(aligned(64)) al1, al2;
namespace A(unused) ns1 { int z; } namespace [[deprecated]] ns2 { int z; } [[gnu::noinline, gnu::unused]] int g1() { return 6; } [[gnu::packed]] int dummy0;
struct [[gnu::packed]] G2 { char c;
int i; };
alignas(32) A(unused) int al3;
constexpr A(always_inline) inline int cx(int a) { return a * 2; } extern int exx A(visibility("hidden")), exy;
int exx = 1, exy = 2;
void vf(const char *f, ...) A(format(printf, 1, 2), nonnull(1), noinline);
void vf(const char *, ...) {}
auto trailing() -> int A(noinline);
auto trailing() -> int { return 8; } A(warn_unused_result) A(malloc) void *mm();
int (*A(unused) fpp)(int) = e1;
void *A(noinline) np() { return 0; } inline int A(always_inline) ai3() { return 3; }
struct Fields { A(aligned(16)) char c;
int x[2] A(aligned(16));
mutable int A(unused) m = 3;
static constexpr int k A(unused) = 5;
union { int u1 A(unused);
float u2; };
struct { int i; } A(packed) inner; };
int main() { A(unused) int l1;
int l2 A(unused) = 4, l3 A(aligned(32));
auto lam = [](int a A(unused)) A(noinline) { return 1; };
auto lam2 = [=]() A(always_inline) -> int { return l2; };
for (A(unused) int i : arr) { } for (int i A(unused) = 0;
i < 1;
i++) ;
if (A(unused) int q = 3) {} switch (l2) { case 4: l2++; A(fallthrough);
case 5: l2++; [[fallthrough]];
case 6: break; } goto L; L: A(unused) ; { L2: A(unused, cold) int kk; } P1 p;
const P1 &pr A(unused) = p; __extension__ long long ll = 3; __extension__ union { int a;
float b; } au;
au.a = 3; (void)sizeof(int A(aligned(8)));

  extern int exx A(visibility("hidden"));
A(unused) extern int exy;
struct A(unused) Loc { int a; } lo A(unused) = {3};
typedef int td A(unused);
static A(unused) int sl;
register int rr A(unused);
try { } catch (A(unused) int e) {} return !(printf("%zu %zu %zu %zu %zu %zu %zu %d %zu %d %d %d %zu\n", sizeof(P1), alignof(P1), sizeof(P2), sizeof(Pk), sizeof(Pk2), sizeof(G2), sizeof(Fields), e1(1) + e2(2) + g1() + cx(4) + trailing() + lam(1) + lam2() + ai3(), (decltype(sizeof 0))&al1 % 64 + (decltype(sizeof 0))&al2 % 64 + (decltype(sizeof 0))&al3 % 32 + (decltype(sizeof 0))&l3 % 32, p.g() + p(3) + P1::st() + fr(p), p + au.a, l2, alignof(Fields)) > 0);
}
