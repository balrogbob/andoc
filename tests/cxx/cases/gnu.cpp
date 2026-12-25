// flags: -std=gnu++17
// Inline assembly and statement expressions.
extern "C" int printf(const char *, ...);
struct T { int v; T(int v) : v(v) { printf("+%d ", v); } T(const T &o) : v(o.v) { printf("c%d ", v); } ~T() { printf("-%d ", v); } int g() { return v; } };
int add(int a, int b) { int r; 
#if __x86_64__
  asm("lea (%q1,%q2), %0" : "=r"(r) : "r"((long)a), "r"((long)b)); 
#else
  asm("add %w0, %w1, %w2" : "=r"(r) : "r"(a), "r"(b)); 
#endif
  return r; }
struct S { int m; int &r; void inc() { asm volatile("" : "+r"(m), "+m"(r) : : "memory"); m++; } };
int main() {
  printf("%d\n", add(3, 4)); int q = 5; S s{3, q}; s.inc(); printf("%d\n", s.m);
  int x = ({ int y = 5; y * 2; }); printf("%d\n", x);
  { int z = ({ T t(1); t.g() + 1; }); printf("%d\n", z); }
  { T c = ({ T t(2); t; }); printf("body\n"); }
  { T c = ({ T(3); }); printf("body\n"); }
  { int w = ({ T(4).g(); }) + ({ if (q > 3) q = 1; T u(5); u.g(); }); printf("%d\n", w); }
  ({ T v(6); }); printf("\n"); const int &ref = ({ 7; }); printf("%d\n", ref);
  try { int e = ({ T t(8); if (q == 1) throw 5; 3; }); printf("%d", e); } catch (int i) { printf("caught %d\n", i); }
  auto l = [&] { return ({ T t(9); t.v + q; }); }; printf("%d\n", l());
  for (int i = 0; i < 3; i++) { int k = ({ T t(i); if (i == 1) continue; t.v; }); printf("k%d\n", k); }
}
