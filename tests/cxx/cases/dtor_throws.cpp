// flags: -std=gnu++17
// Destructors that throw: everything else must still be destroyed, once.
extern "C" int printf(const char *, ...);
int live;
struct T { int v; bool boom; T(int v, bool b = false) : v(v), boom(b) { ++live; printf("+%d ", v); } T(const T &o) : v(o.v + 100), boom(false) { ++live; printf("c%d ", v); }
  ~T() noexcept(false) { --live; printf("-%d ", v); if (boom) throw v; } int g() const { return v; } };
int two(const T &a, int b) { return a.v + b; }
struct M { T a{10}, b{11, true}, c{12}; }; struct B1 { T x{20}; ~B1() noexcept(false) {} }; struct D : B1 { T y{21, true}; T z{22}; ~D() noexcept(false) { printf("~D "); } };
struct E { T t; ~E() noexcept(false); }; E::~E() { printf("~E "); }
#define TRY(...) try { __VA_ARGS__; printf("none"); } catch (int e) { printf("caught %d", e); } printf(" live %d\n", live); live = 0;
T make(int v, bool b) { T t(v, b); return t; }
struct Cnt { int n; T *ts; };
int ret() { T a(1); T b(2, true); return 5; } int ret2() { T a(1); { T b(2, true); T c(3); } return 5; }
T rett() { T b(2, true); return T(50); }
int jmp(int n) { for (int i = 0; i < 3; i++) { T a(i); { T b(30 + i, i == n); if (i == 0) continue; if (i == 1) goto out; if (i == 2) break; } printf("no "); } out: printf("out "); return 1; }
T rtemp() { return T(T(1, true).g() + 70); }
int main() {
  TRY(rtemp())
  TRY(two(T(1), 0))
  TRY(two(T(1, true), 0))
  TRY(T(1).g() + T(2, true).g() + T(3).g())
  TRY(T arr[3] = {1, {2, true}, 3})
  TRY(M m)
  TRY(D d)
  TRY(T *p = new T[3]{1, {2, true}, 3}; delete[] p)
  TRY(M *p = new M; delete p)
  TRY(T *p = new T(1, true); delete p)
  TRY(ret()) TRY(ret2()) TRY(rett())
  TRY(jmp(0)) TRY(jmp(1)) TRY(jmp(2)) TRY(jmp(3))
  TRY(try { T x(1); T y(2, true); } catch (char) {})
  TRY({ T a(1); T b(2, true); T c(3); })
  TRY(for (T a(1); a.v < 3; a.v++) { T b(5, a.v == 2); })
  TRY(E e{T(3, true)})
  TRY(const T &r = T(5, true); T z(6))
  TRY(int k = 1; switch (T a(1, true); k) { case 1: T b(3); break; })
  TRY(T a(7); a.boom = true; auto l = [a] { return a.v; }; printf("%d ", l()))
  TRY(struct L { T a, b, c; }; L l{1, {2, true}, 3})
  TRY(T a(1, true); T(2), T(3))
  TRY(int q = T(9, true).g(); printf("%d", q))
  TRY(if (T(9, true).g()) printf("in ")) TRY(T a[2][2] = {{1, 2}, {{3, true}, 4}})
  TRY(static T st(8, false); (void)(T(1).g() + T(4, true).g()))
}
