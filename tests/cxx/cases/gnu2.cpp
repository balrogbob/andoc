// flags: -std=gnu++17
// native: skip puts a pointer into a long
extern "C" int printf(const char *, ...);
struct R { int v; R(int v) : v(v) {} ~R() { printf("~%d ", v); } };
enum class En : int { k = 7 }; struct K { static constexpr int c = 11; int a[4]; int f(int i); }; int gv = 5;
int K::f(int i) {
  int out;
#if __x86_64__
  asm("movl %1, %0" : "=r"(out) : "m"(this->a[i])); int imm; asm("movl %1, %0" : "=r"(imm) : "i"(c)); int sz; asm("movl %1, %0" : "=r"(sz) : "i"(sizeof(K))); long ad; asm("leaq %1, %0" : "=r"(ad) : "m"(gv)); int e2; asm("movl %1,%0" : "=r"(e2) : "g"((int)En::k));
  bool z; asm("cmpl %2, %1" : "=@ccz"(z) : "r"(i), "r"(2)); register int ra asm("r10") = 3; asm("addl $1, %0" : "+r"(ra)); 
#else
  asm("ldr %w0, %1" : "=r"(out) : "m"(this->a[i])); int imm; asm("mov %w0, %1" : "=r"(imm) : "i"(c)); int sz; asm("mov %w0, %1" : "=r"(sz) : "i"(sizeof(K))); long ad = (long)&gv; int e2; asm("mov %w0, %w1" : "=r"(e2) : "r"((int)En::k));
  bool z = i == 2; register int ra asm("w10") = 3; asm("add %w0, %w0, 1" : "+r"(ra)); 
#endif
  return out + imm + sz + (ad == (long)&gv) + e2 * 100 + z * 1000 + ra * 10000; }
int jump(int x) { R r(1); { R q(2);
#if __x86_64__
  asm goto("testl %0, %0; jne %l[big]" : : "r"(x) : "cc" : big);
#else
  asm goto("cbnz %w0, %l[big]" : : "r"(x) : "cc" : big);
#endif
  printf("small "); return 0; } big: printf("big "); return 1; }
asm(".globl topasm\ntopasm:\n"
#if __x86_64__
 "movl $9, %eax\nret\n"
#else
 "mov w0, 9\nret\n"
#endif
); extern "C" int topasm(); namespace N { int inner() asm("named_inner"); int inner() { return 12; } extern int ov asm("named_ov"); int ov = 13; } int use() { extern int named_ov2 asm("named_ov"); static int ls asm("local_static_name") = 4; return named_ov2 + ls; }
struct Op { int v; Op &operator+=(int k) { v += k; return *this; } operator int &() { return v; } };
#define MAX(a, b) ({ auto _a = (a); auto _b = (b); _a > _b ? _a : _b; })
int lab(int n) { void *t[] = {&&a, &&b}; int r = 0; goto *t[n]; a: r += 1; b: r += 10; return r; } int cse(int x) { switch (x) { case 1 ... 5: return 1; case 6: return 2; default: return 3; } }
int main() { K k{{1, 2, 3, 4}}; printf("%d %d\n", k.f(1), k.f(2)); jump(0); printf("\n"); 
#ifdef FULL
jump(5); printf("\n");
#endif
 printf("%d %d %d %d\n", topasm(), N::inner(), N::ov, use()); Op o{3}; asm("" : "+r"(o.v)); int &ir = o; asm("" : "+r"(ir)); printf("%d %g %d\n", o.v, MAX(2.5, 1.0), MAX(3, MAX(4, 5)));
 printf("%d %d %d %d %d %d\n", lab(0), lab(1), cse(3), cse(6), cse(7), o.v ?: 9); int n = 3; struct Z { int n; int d[]; }; struct Em { int z[0]; }; printf("%zu %zu\n", sizeof(Z), sizeof(Em)); int nested = ({ struct L { int q; int g() { return q * 2; } }; L l{4}; l.g(); }); printf("%d\n", nested); auto s = ({ const char *p = "str"; p; }); printf("%s\n", s); unsigned char ca = __extension__({ (unsigned char)300; }); printf("%d\n", ca); typeof(n) tn = 4; int at = 5; printf("%d %d\n", tn, at); }
int calls; int next() { return calls++; } struct Bf { unsigned b : 3; }; struct Cl { int v; Cl(int v) : v(v) {} Cl(const Cl &o) : v(o.v) {} explicit operator bool() const { return v; } ~Cl() { printf("~C%d ", v); } };
struct Elvis { Elvis() { int x = 0, y = 7; (x ?: y) = 9; Bf b{5}; const char *p = nullptr; int n1 = next() ?: 40, n2 = next() ?: 40; printf("%d %d %d %d %s %d\n", y, n1, n2, b.b ?: 1, p ?: "none", calls);
  { Cl a(0), b2(2); Cl c = a ?: b2; printf("%d ", c.v); Cl d = Cl(3) ?: b2; printf("%d ", d.v); } printf("\n"); __attribute__((aligned(64))) char buf[3]; printf("%d\n", (int)((unsigned long)buf % 64)); } } elvis;
