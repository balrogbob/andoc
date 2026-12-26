// __builtin_cpu_supports and its kin, the crc32 builtins, __builtin___clear_cache.
#include <stdio.h>

#ifdef __x86_64__
__attribute__((target("sse4.2"))) static unsigned crc(unsigned a, unsigned long long b) {
  a = __builtin_ia32_crc32qi(a, b);
  a = __builtin_ia32_crc32hi(a, b);
  a = __builtin_ia32_crc32si(a, b);
  a = __builtin_ia32_crc32si(a, 5);
  return __builtin_ia32_crc32di(a, b);
}
#define SHOW(x) printf("%s %d\n", x, !!__builtin_cpu_supports(x))
#endif

int main(void) {
  static char buf[64];
  __builtin___clear_cache(buf, buf + 64);
#ifdef __x86_64__
  __builtin_cpu_init();
  SHOW("cmov"); SHOW("sse2"); SHOW("sse3"); SHOW("ssse3"); SHOW("sse4.1"); SHOW("sse4.2"); SHOW("popcnt"); SHOW("aes");
  SHOW("pclmul"); SHOW("avx"); SHOW("avx2"); SHOW("fma"); SHOW("bmi"); SHOW("bmi2"); SHOW("avx512f"); SHOW("avx512bw");
  SHOW("avx512vl"); SHOW("avx512vbmi2"); SHOW("gfni"); SHOW("vaes"); SHOW("sse4a"); SHOW("fma4"); SHOW("sha");
  SHOW("lzcnt"); SHOW("f16c"); SHOW("adx"); SHOW("rdrnd"); SHOW("amx-tile"); SHOW("avx512bf16");
  SHOW("x86-64-v2"); SHOW("x86-64-v3"); SHOW("x86-64-v4");
  printf("%d %d\n", !!__builtin_cpu_is("intel"), !!__builtin_cpu_is("amd"));
  if (!__builtin_cpu_supports("sse2") || (__builtin_cpu_supports("avx2") && !__builtin_cpu_supports("avx")))
    return 1;
  if (__builtin_cpu_supports("sse4.2") && crc(1, 0x1234567890abcdef) != 2600706407)
    return 1;
#endif
  printf("OK\n");
  return 0;
}
