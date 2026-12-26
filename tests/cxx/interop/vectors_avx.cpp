// Vectors of 32 bytes in ymm registers between the compilers, and exceptions
// through functions whose frames are aligned to 32 bytes.
#include <stdint.h>
#include <stdio.h>
#ifdef __x86_64__
#pragma GCC target("avx2")
typedef float V __attribute__((vector_size(32)));
typedef long long L __attribute__((vector_size(32)));

struct S {
  V v;
  int k;
  S(int i);
  ~S();
};
struct Base {
  virtual V twice(V x, const L &l);
  virtual ~Base();
};
void check(int i);
float frames(int n, V x);
V call(Base *b, V x);
template <class F> V apply(F f, V x) { return f(x); }

#if PART == 1
S::S(int i) : k(i) { v = V{} + (float)i; }
S::~S() { printf("~%d %d %g\n", k, (int)((uintptr_t)this % 32), v[5]); }
V Base::twice(V x, const L &l) { return x + x + (float)l[2]; }
Base::~Base() {}
void check(int i) {
  if (i > 2)
    throw i;
}
struct Derived : Base {
  V twice(V x, const L &l) override { return Base::twice(x, l) * 2; }
};
// This test is linked without a compiler's runtime library.
static bool has_avx2() {
  unsigned a = 1, b, c = 0, d;
  __asm__("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
  if (!(c >> 27 & 1))
    return false;
  __asm__("xgetbv" : "=a"(a), "=d"(d) : "c"(0));
  if ((a & 6) != 6)
    return false;
  a = 7, c = 0;
  __asm__("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
  return b >> 5 & 1;
}
static int run();
int main() { return has_avx2() ? run() : 0; }
static int run() {
  V a = {1, 2, 3, 4, 5, 6, 7, 8};
  Derived d;
  V r = call(&d, a);
  printf("%g %g\n", r[0], r[7]);
  for (int i = 0; i < 5; i++)
    try {
      printf("%g\n", frames(i, a));
    } catch (int k) {
      printf("caught %d %g %g\n", k, a[3], a[7]);
    }
  return 0;
}
#else
V call(Base *b, V x) {
  L l = {1, 2, 3, 4};
  V k = x + 1;
  V r = b->twice(x, l);
  return apply([=](V y) { return y * k; }, r);
}
float frames(int n, V x) {
  S a(n), *p = new S(n + 10);
  alignas(64) char buf[64];
  for (int i = 0; i < 64; i++)
    buf[i] = i + n;
  V y = x * 2;
  try {
    check(n);
  } catch (int) {
    printf("%g %d\n", y[6], buf[63]);
    delete p;
    throw;
  }
  delete p;
  return a.v[2] + x[7] + y[7] + buf[n] + (uintptr_t)buf % 64;
}
#endif
#elif PART == 1
int main() {}
#endif
