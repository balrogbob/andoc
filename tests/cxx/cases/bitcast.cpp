#if __cplusplus > 201703L
#include <bit>
#endif
#include <cstdint>
#include <cstdio>
struct A {
  short a, b;
};
struct B {
  int x;
};
#if __cpp_lib_bit_cast
static_assert(std::bit_cast<std::uint32_t>(1.0f) == 0x3f800000u);
#endif
int main() {
  A a = __builtin_bit_cast(A, B{0x20001});
  printf("%d %d %d %g\n", a.a, a.b, __builtin_bit_cast(B, a).x,
         __builtin_bit_cast(double, 0x3ff8000000000000ull));
}
