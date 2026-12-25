#include <cstdio>
struct O {
  int v;
  int w;
  int f();
};
int O::f() { return 1; }
template <class F> bool nul(const F &) { return false; }
template <class F> bool nul(F *p) { return !p; }
template <class M, class C> constexpr bool nul(M C::*p) noexcept { return !p; }
bool n2(int O::*p) { return !p; }
bool n3(int (O::*p)()) { return !p; }
bool n4(int O::*p) { return p ? 1 : 0; }
bool n5(int O::*p) { return p && 1; }
bool n6(int O::*p) {
  if (p)
    return 1;
  return 0;
}
bool n7(int O::*p) { return bool(p); }
bool n8(int O::*p) { return p == nullptr; }
bool n9(int O::*p) {
  while (!p)
    return 1;
  return 0;
}
bool n10(int (O::*p)()) { return p || 0; }
int main() {
  int O::*ps[] = {&O::v, &O::w, (int O::*)nullptr};
  for (auto p : ps)
    printf("%d%d%d%d%d%d%d%d\n", nul(p), n2(p), n4(p), n5(p), n6(p), n7(p), n8(p), n9(p));
  printf("%d%d%d%d%d%d\n", nul(&O::f), n3(&O::f), n3(nullptr), n10(&O::f), n10(0), nul(&O::v));
}
