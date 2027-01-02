// The operator delete[] that is called for over-aligned elements, with and
// without a destructor (issue #32).
// flags: -std=c++17
#include <new>
#include <stdio.h>
#include <stdlib.h>
static const char *last = "none";
alignas(64) static char pool[1024];
static size_t used;
void *operator new[](size_t n, std::align_val_t) { used += (n + 63) / 64 * 64; return pool + used - (n + 63) / 64 * 64; }
void operator delete[](void *p) noexcept { last = "plain"; free(p); }
void operator delete[](void *p, std::align_val_t a) noexcept { printf("%d ", (int)a); last = p >= pool && p < pool + used ? "aligned" : "wrong"; }
struct alignas(64) Plain { char c; };
struct alignas(64) Destroyed { char c; ~Destroyed() { printf("~ "); } };
struct alignas(32) Half { float f[8]; };
struct Small { int i; };
template<class T> void test(const char *s) {
  T *p = new T[2];
  delete[] p;
  printf("%s %s\n", s, last);
}
int main() {
  test<Plain>("plain struct");
  test<Destroyed>("destructor");
  test<Half>("half");
  Small *s = new Small[3];
  delete[] s;
  printf("small %s\n", last);
}
