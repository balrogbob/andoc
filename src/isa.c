// isa.c - what the program may assume of the processor: -msse4.2, -march=...
// and the macros that tell it so.
//
// The options change what is predefined, and what vector.c writes for the
// operators of vectors. They never forbid anything: every function of the
// headers can be used without them.
//
// The macros are gcc's, with one difference: no macro says that there are
// vectors of 32 bytes (__AVX__ and what needs it), since andoc has none. An
// option for them still gives what it implies, such as SSE4.2.
#include "andoc.h"

unsigned opt_isa;

#define X_V2 (ISA_SSE3 | ISA_SSSE3 | ISA_SSE41 | ISA_SSE42 | ISA_POPCNT | ISA_CRC32)
#define X_SSE41 (ISA_SSE3 | ISA_SSSE3 | ISA_SSE41)
#define X_V3 (X_V2 | ISA_LAHF | ISA_BMI | ISA_BMI2 | ISA_LZCNT | ISA_MOVBE)
#define X_WESTMERE (X_V2 | ISA_LAHF | ISA_PCLMUL)
#define X_HASWELL (X_V3 | ISA_PCLMUL | ISA_RDRND)
#define X_SKYLAKE (X_HASWELL | ISA_AES | ISA_ADX | ISA_RDSEED | ISA_PRFCHW)

typedef struct {
  char *name;
  unsigned bit;
  unsigned with;      // what it implies
  char *macro;
} Feature;

// "avx" and others have no bit: only what they imply counts.
static const Feature x86_features[] = {
  {"sse3", ISA_SSE3, 0, "__SSE3__"},
  {"ssse3", ISA_SSSE3, ISA_SSE3, "__SSSE3__"},
  {"sse4.1", ISA_SSE41, ISA_SSE3 | ISA_SSSE3, "__SSE4_1__"},
  {"sse4.2", ISA_SSE42, X_V2, "__SSE4_2__"},
  {"sse4", 0, X_V2, NULL},
  {"sse4a", 0, ISA_SSE3, NULL},
  {"popcnt", ISA_POPCNT, 0, "__POPCNT__"},
  {"crc32", ISA_CRC32, 0, "__CRC32__"},
  {"aes", ISA_AES, 0, "__AES__"},
  {"pclmul", ISA_PCLMUL, 0, "__PCLMUL__"},
  {"sha", ISA_SHA, 0, "__SHA__"},
  {"bmi", ISA_BMI, 0, "__BMI__"},
  {"bmi2", ISA_BMI2, 0, "__BMI2__"},
  {"lzcnt", ISA_LZCNT, 0, "__LZCNT__"},
  {"abm", 0, ISA_LZCNT | ISA_POPCNT, NULL},
  {"movbe", ISA_MOVBE, 0, "__MOVBE__"},
  {"adx", ISA_ADX, 0, "__ADX__"},
  {"rdrnd", ISA_RDRND, 0, "__RDRND__"},
  {"rdseed", ISA_RDSEED, 0, "__RDSEED__"},
  {"prfchw", ISA_PRFCHW, 0, "__PRFCHW__"},
  {"sahf", ISA_LAHF, 0, "__LAHF_SAHF__"},
  {"lahf-lm", ISA_LAHF, 0, "__LAHF_SAHF__"},
  {"avx", 0, X_V2, NULL},
  {"avx2", 0, X_V2, NULL},
  {"fma", 0, X_V2, NULL},
  {"f16c", 0, X_V2, NULL},
};

static const struct { char *name; unsigned isa; } x86_processors[] = {
  {"x86-64", 0}, {"k8", 0}, {"generic", 0},
  {"x86-64-v2", X_V2 | ISA_LAHF},
  {"x86-64-v3", X_V3}, {"x86-64-v4", X_V3},
  {"core2", ISA_SSE3 | ISA_SSSE3 | ISA_LAHF},
  {"nehalem", X_V2 | ISA_LAHF}, {"corei7", X_V2 | ISA_LAHF},
  {"westmere", X_WESTMERE}, {"sandybridge", X_WESTMERE}, {"corei7-avx", X_WESTMERE},
  {"ivybridge", X_WESTMERE | ISA_RDRND}, {"core-avx-i", X_WESTMERE | ISA_RDRND},
  {"haswell", X_HASWELL}, {"core-avx2", X_HASWELL},
  {"broadwell", X_HASWELL | ISA_ADX | ISA_RDSEED | ISA_PRFCHW},
  {"skylake", X_SKYLAKE}, {"skylake-avx512", X_SKYLAKE}, {"cascadelake", X_SKYLAKE}, {"cooperlake", X_SKYLAKE},
  {"icelake-client", X_SKYLAKE | ISA_SHA}, {"icelake-server", X_SKYLAKE | ISA_SHA},
  {"tigerlake", X_SKYLAKE | ISA_SHA}, {"alderlake", X_SKYLAKE | ISA_SHA}, {"sapphirerapids", X_SKYLAKE | ISA_SHA},
  {"silvermont", X_WESTMERE | ISA_MOVBE | ISA_RDRND | ISA_PRFCHW},
  {"znver1", X_SKYLAKE | ISA_SHA}, {"znver2", X_SKYLAKE | ISA_SHA}, {"znver3", X_SKYLAKE | ISA_SHA},
  {"znver4", X_SKYLAKE | ISA_SHA},
};

#define A_81 (ISA_ARM_CRC | ISA_ARM_LSE | ISA_ARM_RDMA)
#define A_83 (A_81 | ISA_ARM_FCMA | ISA_ARM_JCVT | ISA_ARM_RCPC)
#define A_84 (A_83 | ISA_ARM_DOTPROD)
#define A_85 (A_84 | ISA_ARM_FRINT)
#define A_86 (A_85 | ISA_ARM_I8MM | ISA_ARM_BF16)

// The macros: up to three for one feature.
static const Feature arm_features[] = {
  {"crc", ISA_ARM_CRC, 0, "__ARM_FEATURE_CRC32"},
  {"lse", ISA_ARM_LSE, 0, "__ARM_FEATURE_ATOMICS"},
  {"rdma", ISA_ARM_RDMA, 0, "__ARM_FEATURE_QRDMX"},
  {"aes", ISA_ARM_AES, 0, "__ARM_FEATURE_AES"},
  {"sha2", ISA_ARM_SHA2, 0, "__ARM_FEATURE_SHA2"},
  {"crypto", ISA_ARM_CRYPTO, ISA_ARM_AES | ISA_ARM_SHA2, "__ARM_FEATURE_CRYPTO"},
  {"sha3", ISA_ARM_SHA3, ISA_ARM_SHA2, "__ARM_FEATURE_SHA3 __ARM_FEATURE_SHA512"},
  {"sm4", ISA_ARM_SM4, 0, "__ARM_FEATURE_SM3 __ARM_FEATURE_SM4"},
  {"fp16", ISA_ARM_FP16, 0, "__ARM_FEATURE_FP16_SCALAR_ARITHMETIC __ARM_FEATURE_FP16_VECTOR_ARITHMETIC"},
  {"fp16fml", ISA_ARM_FP16FML, ISA_ARM_FP16, "__ARM_FEATURE_FP16_FML"},
  {"dotprod", ISA_ARM_DOTPROD, 0, "__ARM_FEATURE_DOTPROD"},
  {"rcpc", ISA_ARM_RCPC, 0, "__ARM_FEATURE_RCPC"},
  {"i8mm", ISA_ARM_I8MM, 0, "__ARM_FEATURE_MATMUL_INT8"},
  {"bf16", ISA_ARM_BF16, 0, "__ARM_FEATURE_BF16 __ARM_FEATURE_BF16_SCALAR_ARITHMETIC __ARM_FEATURE_BF16_VECTOR_ARITHMETIC"},
  // Without an option of their own:
  {"", ISA_ARM_FCMA, 0, "__ARM_FEATURE_COMPLEX"},
  {"", ISA_ARM_JCVT, 0, "__ARM_FEATURE_JCVT"},
  {"", ISA_ARM_FRINT, 0, "__ARM_FEATURE_FRINT"},
};

static const struct { char *name; unsigned isa; } arm_processors[] = {
  {"armv8-a", 0}, {"armv8.1-a", A_81}, {"armv8.2-a", A_81}, {"armv8.3-a", A_83}, {"armv8.4-a", A_84},
  {"armv8.5-a", A_85}, {"armv8.6-a", A_86}, {"armv8.7-a", A_86}, {"armv8.8-a", A_86},
  {"generic", 0},
  {"cortex-a35", ISA_ARM_CRC}, {"cortex-a53", ISA_ARM_CRC}, {"cortex-a57", ISA_ARM_CRC}, {"cortex-a72", ISA_ARM_CRC},
  {"cortex-a73", ISA_ARM_CRC},
  {"cortex-a55", A_81 | ISA_ARM_FP16 | ISA_ARM_DOTPROD | ISA_ARM_RCPC},
  {"cortex-a75", A_81 | ISA_ARM_FP16 | ISA_ARM_DOTPROD | ISA_ARM_RCPC},
  {"cortex-a76", A_81 | ISA_ARM_FP16 | ISA_ARM_DOTPROD | ISA_ARM_RCPC},
  {"cortex-a77", A_81 | ISA_ARM_FP16 | ISA_ARM_DOTPROD | ISA_ARM_RCPC},
  {"cortex-a78", A_81 | ISA_ARM_FP16 | ISA_ARM_DOTPROD | ISA_ARM_RCPC},
  {"cortex-x1", A_81 | ISA_ARM_FP16 | ISA_ARM_DOTPROD | ISA_ARM_RCPC},
  {"neoverse-n1", A_81 | ISA_ARM_FP16 | ISA_ARM_DOTPROD | ISA_ARM_RCPC},
};

static void features(const Feature **f, int *n) {
  bool x86 = target.arch == ARCH_X86_64;
  *f = x86 ? x86_features : arm_features;
  *n = x86 ? sizeof(x86_features) / sizeof(Feature) : sizeof(arm_features) / sizeof(Feature);
}

// Adds or removes a feature. Without it goes all that implies it.
static bool feature(char *name, bool on) {
  const Feature *f;
  int n;
  features(&f, &n);
  for (int i = 0; i < n; i++) {
    if (!*f[i].name || strcmp(f[i].name, name))
      continue;
    if (on) {
      opt_isa |= f[i].bit | f[i].with;
    } else {
      opt_isa &= ~f[i].bit;
      for (int k = 0; k < n; k++)
        if (f[k].with & f[i].bit)
          opt_isa &= ~f[k].bit;
    }
    // Vectors of 32 bytes are more than these options give.
    return !on || f[i].bit || !strcmp(name, "sse4") || !strcmp(name, "abm");
  }
  return false;
}

#ifdef __x86_64__
static void cpuid(unsigned leaf, unsigned *r) {
  __asm__("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(0));
}
#endif

// -march=native: only for x86_64 on itself.
static void native(void) {
#ifdef __x86_64__
  static const struct { int leaf, reg, bit; unsigned isa; } bits[] = {
    {1, 2, 0, ISA_SSE3}, {1, 2, 9, ISA_SSSE3}, {1, 2, 19, ISA_SSE41}, {1, 2, 20, ISA_SSE42 | ISA_CRC32},
    {1, 2, 23, ISA_POPCNT}, {1, 2, 25, ISA_AES}, {1, 2, 1, ISA_PCLMUL}, {1, 2, 22, ISA_MOVBE}, {1, 2, 30, ISA_RDRND},
    {7, 1, 3, ISA_BMI}, {7, 1, 8, ISA_BMI2}, {7, 1, 18, ISA_RDSEED}, {7, 1, 19, ISA_ADX}, {7, 1, 29, ISA_SHA},
    {-1, 2, 0, ISA_LAHF}, {-1, 2, 5, ISA_LZCNT}, {-1, 2, 8, ISA_PRFCHW}};
  if (target.arch != ARCH_X86_64)
    return;
  unsigned max[4], ext[4];
  cpuid(0, max);
  cpuid(0x80000000, ext);
  for (size_t i = 0; i < sizeof(bits) / sizeof(*bits); i++) {
    unsigned leaf = bits[i].leaf < 0 ? 0x80000001 : (unsigned)bits[i].leaf, r[4];
    if (leaf > (leaf >> 31 ? ext[0] : max[0]))
      continue;
    cpuid(leaf, r);
    if (r[bits[i].reg] >> bits[i].bit & 1)
      opt_isa |= bits[i].isa;
  }
#endif
}

// name[+feature|+nofeature]...
static bool processor(char *s) {
  char *name = xstrndup(s, strcspn(s, "+"));
  bool ok = true;
  opt_isa = 0;
  if (!strcmp(name, "native")) {
    native();
  } else if (target.arch == ARCH_X86_64) {
    ok = false;
    for (size_t i = 0; i < sizeof(x86_processors) / sizeof(*x86_processors) && !ok; i++)
      if (!strcmp(name, x86_processors[i].name)) {
        opt_isa = x86_processors[i].isa;
        ok = true;
      }
  } else {
    ok = false;
    for (size_t i = 0; i < sizeof(arm_processors) / sizeof(*arm_processors) && !ok; i++)
      if (!strcmp(name, arm_processors[i].name)) {
        opt_isa = arm_processors[i].isa;
        ok = true;
      }
  }
  for (s += strlen(name); *s == '+'; s += strlen(name) + 1) {
    name = xstrndup(s + 1, strcspn(s + 1, "+"));
    if (!strcmp(name, "simd") || !strcmp(name, "fp"))
      continue;
    ok &= startswith(name, "no") ? feature(name + 2, false) : feature(name, true);
  }
  return ok;
}

void isa_default(void) {
  opt_isa = 0;
  // What Android's ABI promises (and Clang's Android targets assume).
  if (target.arch == ARCH_X86_64 && target.os == OS_ANDROID)
    opt_isa = X_V2;
}

// An option that starts with "-m". Returns whether it has the effect that it
// asks for.
bool isa_option(char *a) {
  if (startswith(a, "-march="))
    return processor(a + 7);
  if (startswith(a, "-mcpu="))
    return processor(a + 6);
  if (target.arch != ARCH_X86_64)
    return false;
  return startswith(a, "-mno-") ? feature(a + 5, false) : feature(a + 2, true);
}

void isa_macros(void (*define)(char *name, char *value)) {
  if (target.arch == ARCH_X86_64) {
    static char *base[] = {"__SSE__", "__SSE2__", "__SSE_MATH__", "__SSE2_MATH__", "__MMX__", "__FXSR__", "__k8", "__k8__"};
    for (size_t i = 0; i < sizeof(base) / sizeof(*base); i++)
      define(base[i], "1");
  } else {
    static char *base[][2] = {
      {"__ARM_NEON", "1"}, {"__ARM_FEATURE_FMA", "1"}, {"__ARM_FEATURE_NUMERIC_MAXMIN", "1"},
      {"__AARCH64_CMODEL_SMALL__", "1"}, {"__ARM_FEATURE_CLZ", "1"}, {"__ARM_FEATURE_IDIV", "1"},
      {"__ARM_FEATURE_UNALIGNED", "1"}, {"__ARM_ARCH_ISA_A64", "1"}, {"__ARM_ALIGN_MAX_PWR", "28"},
      {"__ARM_ALIGN_MAX_STACK_PWR", "16"}, {"__ARM_SIZEOF_MINIMAL_ENUM", "4"}, {"__ARM_SIZEOF_WCHAR_T", "4"}};
    for (size_t i = 0; i < sizeof(base) / sizeof(*base); i++)
      define(base[i][0], base[i][1]);
  }
  const Feature *f;
  int n;
  features(&f, &n);
  for (int i = 0; i < n; i++)
    if (opt_isa & f[i].bit)
      for (char *s = f[i].macro; *s; s += strspn(s, " ")) {
        int len = strcspn(s, " ");
        define(xstrndup(s, len), "1");
        s += len;
      }
}
