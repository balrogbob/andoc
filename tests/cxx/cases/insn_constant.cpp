// Constants of instructions that are constant variables (__builtin_andoc_insn).
#include <cstdio>
typedef __attribute__((vector_size(16))) unsigned char T;
#if !__has_builtin(__builtin_andoc_insn)
#define SHIFT(a, n) ((T)((__int128)(a) >> (8 * (n))))
#elif defined __x86_64__
#define SHIFT(a, n) __builtin_andoc_insn(T, "psrldq %2, %0", a, n)
#else
#define SHIFT(a, n) __builtin_andoc_insn(T, "ext %0.16b, %1.16b, %2.16b, %3", a, (T){}, n)
#endif
T f(T a) {
  const int i = 3;
  constexpr int j = 4;
  enum { E = 1 };
  a = SHIFT(a, i);
  return SHIFT(a, j - E);
}
template <int N> T t(T a) {
  const int i = N;
  return SHIFT(a, i);
}
int main() {
  T x;
  for (int i = 0; i < 16; i++)
    x[i] = i;
  printf("%d %d\n", f(x)[0], t<5>(x)[1]);
}
