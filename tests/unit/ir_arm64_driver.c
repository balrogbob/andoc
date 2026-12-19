// ir_arm64_driver.c - the C side of test_ir_emit_arm64.c.
//
// Built by aarch64-linux-gnu-gcc with -ffp-contract=off (so reference
// arithmetic is not fused) and linked with the object that ir_emit_arm64
// produced for the IR functions in the test. Every check computes the expected
// value here in C and prints "ok <name>" or "FAIL <name>: ...". The exit status
// is the number of failed checks (capped at 1 by the host for reporting).

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Functions emitted from IR (tests/unit/test_ir_emit_arm64.c).
int t_add_i32(int a, int b);
long t_sum_arr(long *p, long n);
double t_fp_arith(double a, double b);
int t_fp_mask(double a, double b);
int t_fp_lt(double a, double b);
int t_fp_ne(double a, double b);
double t_u2d(unsigned long x);
unsigned long t_d2u(double d);
float t_i2f(int x);
long t_f2l(float f);
long t_convs(long x);
long t_bits(double d);
int t_call_direct(int a, int b);
long t_call_ind(long (*f)(long, long), long a, long b);
int t_fmt(char *buf, long cap, char *fmt, long v, double d);
long t_many(long a0, long a1, long a2, long a3, long a4, long a5, long a6, long a7, long a8,
            long a9, double d0, double d1, double d2, double d3, double d4, double d5,
            double d6, double d7, double d8, double d9);
long t_call_many(void);
long t_live_many(long x);
long t_live_call(long x);
double t_live_fp_call(double x);
long t_big(long v);
void t_copy(char *dst, char *src);
long t_gvar(void);
long t_via_static(long a, long b);
long t_narrow(char *p, long *q);
int t_arith32(int a, int b);
long t_arith64(long a, long b);
int t_cmpint(long a, long b);
int t_br_a(int x);
int t_br_b(int x);
double t_fconst(void);
long t_manual(long a, long b);
void t_unreachable(void);
int t_clz_i32(int x);
long t_clz_i64(long x);
int t_ctz_i32(int x);
long t_ctz_i64(long x);
int t_popcnt_i32(int x);
long t_popcnt_i64(long x);
int t_bswap_i32(int x);
long t_bswap_i64(long x);
int t_trapguard(int a);

// Functions the IR calls (defined here).
long ext_id(long x) { return x; }
double ext_dbl(double d) { return d * 1.5; }
long ext_pair(long a, long b) { return a - b; }
long ext_gvar[4] = {10, 20, 30, 40};

static long ref_many(long a0, long a1, long a2, long a3, long a4, long a5, long a6, long a7,
                     long a8, long a9, double d0, double d1, double d2, double d3, double d4,
                     double d5, double d6, double d7, double d8, double d9) {
  long acc = a0 * 1 + a1 * 2 + a2 * 3 + a3 * 4 + a4 * 5 + a5 * 6 + a6 * 7 + a7 * 8 + a8 * 9 +
             a9 * 10;
  double ds = d0;
  ds = ds + d1;
  ds = ds + d2;
  ds = ds + d3;
  ds = ds + d4;
  ds = ds + d5;
  ds = ds + d6;
  ds = ds + d7;
  ds = ds + d8;
  ds = ds + d9;
  return acc + (long)ds;
}

// The IR calls this with ten integer and ten floating arguments: 8 of each in
// registers, the rest on the stack.
long ext_many(long a0, long a1, long a2, long a3, long a4, long a5, long a6, long a7, long a8,
              long a9, double d0, double d1, double d2, double d3, double d4, double d5,
              double d6, double d7, double d8, double d9) {
  return ref_many(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, d0, d1, d2, d3, d4, d5, d6, d7, d8,
                  d9);
}

static int fails;

static void check_l(const char *name, long got, long want) {
  if (got == want) {
    printf("ok %s\n", name);
  } else {
    printf("FAIL %s: got %ld want %ld\n", name, got, want);
    fails++;
  }
}

static void check_d(const char *name, double got, double want) {
  if (got == want) {
    printf("ok %s\n", name);
  } else {
    printf("FAIL %s: got %.17g want %.17g\n", name, got, want);
    fails++;
  }
}

static void check_bool(const char *name, int ok) {
  if (ok) {
    printf("ok %s\n", name);
  } else {
    printf("FAIL %s\n", name);
    fails++;
  }
}

static long ref_convs(long x) {
  int32_t lo = (int32_t)(uint32_t)x;
  long s = lo;
  long z = (uint16_t)x;
  long s8l = (int8_t)lo;
  long zl = (uint8_t)lo;
  return s + z + s8l + zl;
}

static int32_t ref_ar32(int32_t a, int32_t b) {
  int32_t q = a / b, r = a % b;
  uint32_t ua = (uint32_t)a, ub = (uint32_t)b;
  uint32_t uq = ua / ub, ur = ua % ub;
  int32_t sh = (int32_t)(ua << 3);
  int32_t sr = a >> 5;
  int32_t lr = (int32_t)(ua >> 7);
  int32_t x = a ^ 0x55;
  int32_t y = a & 0x00ff00ff;
  int32_t z = a | 0xF0;
  int32_t sh2 = (int32_t)(ua << (ub & 31));
  int32_t neg = (int32_t)(0u - ua);
  int32_t nt = ~b;
  return q ^ r ^ (int32_t)uq ^ (int32_t)ur ^ sh ^ sr ^ lr ^ x ^ y ^ z ^ sh2 ^ neg ^ nt;
}

static int64_t ref_ar64(int64_t a, int64_t b) {
  int64_t q = a / b, r = a % b;
  uint64_t ua = (uint64_t)a, ub = (uint64_t)b;
  uint64_t uq = ua / ub, ur = ua % ub;
  int64_t sh = (int64_t)(ua << 3);
  int64_t sr = a >> 5;
  int64_t lr = (int64_t)(ua >> 7);
  int64_t x = a ^ 0x55;
  int64_t y = a & 0x00ff00ff00ff00ffLL;
  int64_t z = a | 0xF0;
  int64_t sh2 = (int64_t)(ua << (ub & 63));
  int64_t neg = (int64_t)(0ull - ua);
  int64_t nt = ~b;
  return q ^ r ^ (int64_t)uq ^ (int64_t)ur ^ sh ^ sr ^ lr ^ x ^ y ^ z ^ sh2 ^ neg ^ nt;
}

static int ref_cmpint(long a, long b) {
  unsigned long ua = a, ub = b;
  int m = 0;
  m |= (a == b) << 0;
  m |= (a != b) << 1;
  m |= (a < b) << 2;
  m |= (a <= b) << 3;
  m |= (a > b) << 4;
  m |= (a >= b) << 5;
  m |= (ua < ub) << 6;
  m |= (ua <= ub) << 7;
  m |= (ua > ub) << 8;
  m |= (ua >= ub) << 9;
  m |= (a > 5) << 10;
  return m;
}

static int ref_fp_mask(double a, double b) {
  return (a == b) | (a != b) << 1 | (a < b) << 2 | (a <= b) << 3 | (a > b) << 4 | (a >= b) << 5;
}

static void test_scalars(void) {
  check_l("add_i32", t_add_i32(-7, 3), -4);
  check_l("add_i32 wrap", t_add_i32(2000000000, 2000000000) == (int)(4000000000u), 1);

  long arr[5] = {1, 2, 3, 4, 5};
  check_l("sum_arr", t_sum_arr(arr, 5), 15);
  check_l("sum_arr empty", t_sum_arr(arr, 0), 0);

  double a = 3.0, b = 2.0;
  double r = a * b - a / b;
  float f = (float)r;
  double want = (double)f + -b;
  check_d("fp_arith", t_fp_arith(a, b), want);
  check_d("fp_arith2", t_fp_arith(-0.75, 1.0e3), (double)(float)(-0.75 * 1.0e3 - -0.75 / 1.0e3) + -1.0e3);

  double nan = __builtin_nan("");
  double pairs[][2] = {{1, 2}, {2, 2}, {3, 2}, {nan, 1}, {1, nan}, {-0.0, 0.0}};
  for (int i = 0; i < 6; i++) {
    char name[32];
    snprintf(name, sizeof name, "fp_mask %d", i);
    check_l(name, t_fp_mask(pairs[i][0], pairs[i][1]), ref_fp_mask(pairs[i][0], pairs[i][1]));
  }
  check_l("fp_lt 1<2", t_fp_lt(1, 2), 1);
  check_l("fp_lt 2<1", t_fp_lt(2, 1), 0);
  check_l("fp_lt nan", t_fp_lt(nan, 1), 0);
  check_l("fp_ne 1!=1", t_fp_ne(1, 1), 0);
  check_l("fp_ne 1!=2", t_fp_ne(1, 2), 1);
  check_l("fp_ne nan", t_fp_ne(nan, nan), 1);

  check_d("u2d max", t_u2d(0xFFFFFFFFFFFFFFFFul), (double)0xFFFFFFFFFFFFFFFFul);
  check_d("u2d small", t_u2d(12345ul), 12345.0);
  check_l("d2u", (long)t_d2u(1.5e19), (long)(unsigned long)1.5e19);
  check_l("d2u small", (long)t_d2u(12345.9), 12345);
  check_d("i2f", (double)t_i2f(-7), -7.0);
  check_l("f2l", t_f2l(-7.9f), -7);
  long xs[] = {0x123456789L, -1L, 0x80L, 0xFFFFL, 300L};
  for (int i = 0; i < 5; i++) {
    char name[32];
    snprintf(name, sizeof name, "convs %d", i);
    check_l(name, t_convs(xs[i]), ref_convs(xs[i]));
  }
  double one = 1.0;
  unsigned long bits;
  memcpy(&bits, &one, 8);
  check_l("bitcast", t_bits(1.0), (long)bits);

  check_l("call direct", t_call_direct(3, 4), 8);
  check_l("call indirect", t_call_ind(ext_pair, 10, 3), 14);

  char buf[64];
  memset(buf, 0, sizeof buf);
  int n = t_fmt(buf, sizeof buf, "%ld:%.3f", -42, 2.5);
  check_bool("variadic snprintf text", strcmp(buf, "-42:2.500") == 0);
  check_l("variadic snprintf length", n, 9);
}

static void test_stack_and_live(void) {
  long got = t_many(-3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 0.0, 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 1.75,
                    2.0, 2.25);
  long exp = ref_many(-3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 0.0, 0.25, 0.5, 0.75, 1.0, 1.25, 1.5,
                      1.75, 2.0, 2.25);
  check_l("many stack args (callee)", got, exp);
  check_l("many stack args (caller)", t_call_many(), 412);

  for (long x = -3; x <= 3; x += 3) {
    long s = 0;
    for (int i = 0; i < 20; i++)
      s += x * (i + 3) + i;
    char name[32];
    snprintf(name, sizeof name, "live_many %ld", x);
    check_l(name, t_live_many(x), s);
    long c = 0;
    for (int i = 0; i < 12; i++)
      c += x + i;
    c += x;
    snprintf(name, sizeof name, "live_call %ld", x);
    check_l(name, t_live_call(x), c);
  }

  double x = 1.25;
  double s = x * 1.0;
  for (int k = 1; k <= 11; k++)
    s = s + x * (double)(k + 1);
  s = s + ext_dbl(x);
  check_d("live fp across call", t_live_fp_call(x), s);
}

static void test_memory(void) {
  check_l("big frame and far offset", t_big(12345), 2 * 12345 + 1);

  char dst[400], src[400];
  for (int i = 0; i < 400; i++) {
    src[i] = (char)(i * 7 + 3);
    dst[i] = (char)0xAA;
  }
  t_copy(dst, src);
  int bad = 0;
  for (int i = 0; i < 113; i++)
    bad += dst[i] != src[i];
  for (int i = 113; i < 118; i++)
    bad += dst[i] != 0;
  for (int i = 118; i < 200; i++)
    bad += dst[i] != (char)0xAA;
  for (int i = 200; i < 270; i++)
    bad += dst[i] != 0;
  for (int i = 270; i < 300; i++)
    bad += dst[i] != (char)0xAA;
  for (int i = 300; i < 370; i++)
    bad += dst[i] != src[i];
  for (int i = 370; i < 400; i++)
    bad += dst[i] != (char)0xAA;
  check_l("copy and zero (inline and loop)", bad, 0);

  check_l("global via GOT", t_gvar(), 30);
  check_l("global store via GOT", ext_gvar[2], 35);
  check_l("address of static function", t_via_static(6, 7), 43);

  unsigned char p[8] = {0xFD, 0, 0x34, 0x12, 0, 0, 0, 0};
  long qv = -5;
  long r = t_narrow((char *)p, &qv);
  check_l("narrow loads and stores", r, 4652);
  check_l("narrow store byte", p[4], 0x31);
}

static void test_arith(void) {
  int32_t p32[][2] = {{17, 5}, {-17, 5}, {100, -7}, {-1000000, 3}, {1073741824, 9}, {7, 1}};
  for (int i = 0; i < 6; i++) {
    char name[32];
    snprintf(name, sizeof name, "arith32 %d", i);
    check_l(name, t_arith32(p32[i][0], p32[i][1]), ref_ar32(p32[i][0], p32[i][1]));
  }
  int64_t p64[][2] = {{0x123456789ABCLL, 1000003}, {-98765432109LL, 77}, {123, -4}};
  for (int i = 0; i < 3; i++) {
    char name[32];
    snprintf(name, sizeof name, "arith64 %d", i);
    check_l(name, t_arith64(p64[i][0], p64[i][1]), ref_ar64(p64[i][0], p64[i][1]));
  }

  long cp[][2] = {{3, 5}, {5, 3}, {-1, 1}, {5, 5}, {-2, 1L << 62}, {7, -7}};
  for (int i = 0; i < 6; i++) {
    char name[32];
    snprintf(name, sizeof name, "cmp int %d", i);
    check_l(name, t_cmpint(cp[i][0], cp[i][1]), ref_cmpint(cp[i][0], cp[i][1]));
  }
}

static void test_control(void) {
  check_l("br_a true", t_br_a(5), 7);
  check_l("br_a false", t_br_a(0), 9);
  check_l("br_b true", t_br_b(-1), 7);
  check_l("br_b false", t_br_b(0), 9);
  check_d("fconst", t_fconst(), 2.75);
  check_l("manual registers and spill", t_manual(5, 7), 3 * 5 + 2 * 7);
  check_l("manual registers and spill (negative)", t_manual(-4, 9), 3 * -4 + 2 * 9);
}

// --- bit operations (IR_CLZ, IR_CTZ, IR_POPCNT, IR_BSWAP) and IR_TRAP -------
// Edge values: zero, 1, powers of two, the top bit, all ones, mixed patterns.
static const uint32_t U32[] = {0u, 1u, 2u, 3u, 0x40u, 0x100u, 0x10000u, 0x80000000u, 0x80000001u,
                               0x7FFFFFFFu, 0x12345678u, 0x0000F0F0u, 0xFFFFFFFFu};
static const uint64_t U64[] = {0ULL, 1ULL, 2ULL, 3ULL, 0x40ULL, 1ULL << 32, 0xFFFF0000ULL,
                               1ULL << 63, 0x7FFFFFFFFFFFFFFFULL, 0x123456789ABCDEF0ULL,
                               0xF0F0F0F0F0F0F0F0ULL, ~0ULL};
#define NELEM(a) ((int)(sizeof(a) / sizeof((a)[0])))

// Reference definitions, written out bit by bit.
static int ref_clz(uint64_t x, int w) {
  int n = 0;
  for (int i = w - 1; i >= 0 && !((x >> i) & 1); i--)
    n++;
  return n;
}

static int ref_ctz(uint64_t x, int w) {
  int n = 0;
  for (int i = 0; i < w && !((x >> i) & 1); i++)
    n++;
  return n;
}

static int ref_popcnt(uint64_t x) {
  int n = 0;
  for (int i = 0; i < 64; i++)
    n += (int)((x >> i) & 1);
  return n;
}

static uint64_t ref_bswap(uint64_t x, int bytes) {
  uint64_t r = 0;
  for (int i = 0; i < bytes; i++)
    r |= ((x >> (8 * i)) & 0xFF) << (8 * (bytes - 1 - i));
  return r;
}

static void test_bitops(void) {
  bool ok_clz32 = true, ok_ctz32 = true, ok_pop32 = true, ok_bs32 = true;
  for (int i = 0; i < NELEM(U32); i++) {
    uint32_t x = U32[i];
    if (x != 0) {  // CLZ and CTZ of zero are undefined
      ok_clz32 &= t_clz_i32((int)x) == ref_clz(x, 32);
      ok_ctz32 &= t_ctz_i32((int)x) == ref_ctz(x, 32);
    }
    ok_pop32 &= t_popcnt_i32((int)x) == ref_popcnt(x);
    ok_bs32 &= (uint32_t)t_bswap_i32((int)x) == (uint32_t)ref_bswap(x, 4);
  }
  check_bool("clz i32", ok_clz32);
  check_bool("ctz i32", ok_ctz32);
  check_bool("popcnt i32", ok_pop32);
  check_bool("bswap i32", ok_bs32);

  bool ok_clz64 = true, ok_ctz64 = true, ok_pop64 = true, ok_bs64 = true;
  for (int i = 0; i < NELEM(U64); i++) {
    uint64_t x = U64[i];
    if (x != 0) {
      ok_clz64 &= (uint64_t)t_clz_i64((long)x) == (uint64_t)ref_clz(x, 64);
      ok_ctz64 &= (uint64_t)t_ctz_i64((long)x) == (uint64_t)ref_ctz(x, 64);
    }
    ok_pop64 &= (uint64_t)t_popcnt_i64((long)x) == (uint64_t)ref_popcnt(x);
    ok_bs64 &= (uint64_t)t_bswap_i64((long)x) == ref_bswap(x, 8);
  }
  check_bool("clz i64", ok_clz64);
  check_bool("ctz i64", ok_ctz64);
  check_bool("popcnt i64", ok_pop64);
  check_bool("bswap i64", ok_bs64);

  // The trap block is emitted but must not run for non-negative inputs.
  static const int TG[] = {0, 1, 2, 1000000, 0x7FFFFFFE};
  bool ok_tg = true;
  for (int i = 0; i < NELEM(TG); i++)
    ok_tg &= t_trapguard(TG[i]) == TG[i] + 1;
  check_bool("trap guard (no trap taken)", ok_tg);
}

// Indexed loads and stores. Names match emit_index_overflow_tests in
// test_ir_emit_arm64.c: t_ldx_<size><s|u>_<scale>, t_stx_<size>_<scale>.
typedef long (*ldx_fn)(char *, long);
typedef void (*stx_fn)(char *, long, long);
long t_ldx_1s_1(char *p, long i);
long t_ldx_1s_2(char *p, long i);
long t_ldx_1s_4(char *p, long i);
long t_ldx_1s_8(char *p, long i);
long t_ldx_1u_1(char *p, long i);
long t_ldx_1u_2(char *p, long i);
long t_ldx_1u_4(char *p, long i);
long t_ldx_1u_8(char *p, long i);
long t_ldx_2s_1(char *p, long i);
long t_ldx_2s_2(char *p, long i);
long t_ldx_2s_4(char *p, long i);
long t_ldx_2s_8(char *p, long i);
long t_ldx_2u_1(char *p, long i);
long t_ldx_2u_2(char *p, long i);
long t_ldx_2u_4(char *p, long i);
long t_ldx_2u_8(char *p, long i);
long t_ldx_4s_1(char *p, long i);
long t_ldx_4s_2(char *p, long i);
long t_ldx_4s_4(char *p, long i);
long t_ldx_4s_8(char *p, long i);
long t_ldx_4u_1(char *p, long i);
long t_ldx_4u_2(char *p, long i);
long t_ldx_4u_4(char *p, long i);
long t_ldx_4u_8(char *p, long i);
long t_ldx_8u_1(char *p, long i);
long t_ldx_8u_2(char *p, long i);
long t_ldx_8u_4(char *p, long i);
long t_ldx_8u_8(char *p, long i);
long t_ldo_2s_4(char *p, long i);
long t_ldo_8_8(char *p, long i);
void t_stx_1_1(char *p, long i, long v);
void t_stx_1_2(char *p, long i, long v);
void t_stx_1_4(char *p, long i, long v);
void t_stx_1_8(char *p, long i, long v);
void t_stx_2_1(char *p, long i, long v);
void t_stx_2_2(char *p, long i, long v);
void t_stx_2_4(char *p, long i, long v);
void t_stx_2_8(char *p, long i, long v);
void t_stx_4_1(char *p, long i, long v);
void t_stx_4_2(char *p, long i, long v);
void t_stx_4_4(char *p, long i, long v);
void t_stx_4_8(char *p, long i, long v);
void t_stx_8_1(char *p, long i, long v);
void t_stx_8_2(char *p, long i, long v);
void t_stx_8_4(char *p, long i, long v);
void t_stx_8_8(char *p, long i, long v);
static const struct { const char *name; ldx_fn f; int size; bool sgn; int scale; int off; } LDX[] = {
  {"t_ldx_1s_1", t_ldx_1s_1, 1, true, 1, 0},
  {"t_ldx_1s_2", t_ldx_1s_2, 1, true, 2, 0},
  {"t_ldx_1s_4", t_ldx_1s_4, 1, true, 4, 0},
  {"t_ldx_1s_8", t_ldx_1s_8, 1, true, 8, 0},
  {"t_ldx_1u_1", t_ldx_1u_1, 1, false, 1, 0},
  {"t_ldx_1u_2", t_ldx_1u_2, 1, false, 2, 0},
  {"t_ldx_1u_4", t_ldx_1u_4, 1, false, 4, 0},
  {"t_ldx_1u_8", t_ldx_1u_8, 1, false, 8, 0},
  {"t_ldx_2s_1", t_ldx_2s_1, 2, true, 1, 0},
  {"t_ldx_2s_2", t_ldx_2s_2, 2, true, 2, 0},
  {"t_ldx_2s_4", t_ldx_2s_4, 2, true, 4, 0},
  {"t_ldx_2s_8", t_ldx_2s_8, 2, true, 8, 0},
  {"t_ldx_2u_1", t_ldx_2u_1, 2, false, 1, 0},
  {"t_ldx_2u_2", t_ldx_2u_2, 2, false, 2, 0},
  {"t_ldx_2u_4", t_ldx_2u_4, 2, false, 4, 0},
  {"t_ldx_2u_8", t_ldx_2u_8, 2, false, 8, 0},
  {"t_ldx_4s_1", t_ldx_4s_1, 4, true, 1, 0},
  {"t_ldx_4s_2", t_ldx_4s_2, 4, true, 2, 0},
  {"t_ldx_4s_4", t_ldx_4s_4, 4, true, 4, 0},
  {"t_ldx_4s_8", t_ldx_4s_8, 4, true, 8, 0},
  {"t_ldx_4u_1", t_ldx_4u_1, 4, false, 1, 0},
  {"t_ldx_4u_2", t_ldx_4u_2, 4, false, 2, 0},
  {"t_ldx_4u_4", t_ldx_4u_4, 4, false, 4, 0},
  {"t_ldx_4u_8", t_ldx_4u_8, 4, false, 8, 0},
  {"t_ldx_8u_1", t_ldx_8u_1, 8, false, 1, 0},
  {"t_ldx_8u_2", t_ldx_8u_2, 8, false, 2, 0},
  {"t_ldx_8u_4", t_ldx_8u_4, 8, false, 4, 0},
  {"t_ldx_8u_8", t_ldx_8u_8, 8, false, 8, 0},
  {"t_ldo_2s_4", t_ldo_2s_4, 2, true, 4, 6},
  {"t_ldo_8_8", t_ldo_8_8, 8, false, 8, -16},
};
static const struct { const char *name; stx_fn f; int size; int scale; } STX[] = {
  {"t_stx_1_1", t_stx_1_1, 1, 1},
  {"t_stx_1_2", t_stx_1_2, 1, 2},
  {"t_stx_1_4", t_stx_1_4, 1, 4},
  {"t_stx_1_8", t_stx_1_8, 1, 8},
  {"t_stx_2_1", t_stx_2_1, 2, 1},
  {"t_stx_2_2", t_stx_2_2, 2, 2},
  {"t_stx_2_4", t_stx_2_4, 2, 4},
  {"t_stx_2_8", t_stx_2_8, 2, 8},
  {"t_stx_4_1", t_stx_4_1, 4, 1},
  {"t_stx_4_2", t_stx_4_2, 4, 2},
  {"t_stx_4_4", t_stx_4_4, 4, 4},
  {"t_stx_4_8", t_stx_4_8, 4, 8},
  {"t_stx_8_1", t_stx_8_1, 8, 1},
  {"t_stx_8_2", t_stx_8_2, 8, 2},
  {"t_stx_8_4", t_stx_8_4, 8, 4},
  {"t_stx_8_8", t_stx_8_8, 8, 8},
};
int t_slot_idx(long i, long v);
int t_sym_idx(long i, long v);
long t_addr_idx(long i, long v);
long t_spill_s8(char *p, long i);
long t_spill_s4(char *p, long i);
int t_ovf_add_i32u(long a, long b);
int t_ovf_add_i32s(long a, long b);
int t_ovf_add_i64u(long a, long b);
int t_ovf_add_i64s(long a, long b);
int t_ovf_sub_i32u(long a, long b);
int t_ovf_sub_i32s(long a, long b);
int t_ovf_sub_i64u(long a, long b);
int t_ovf_sub_i64s(long a, long b);
int t_ovf_mul_i32u(long a, long b);
int t_ovf_mul_i32s(long a, long b);
int t_ovf_mul_i64u(long a, long b);
int t_ovf_mul_i64s(long a, long b);
int t_ovfi_add_i64s_7(long a);
int t_ovfi_add_i32u_4096(long a);
int t_ovfi_add_i64s_big(long a);
int t_ovfi_sub_i64u_5000(long a);
int t_ovfi_sub_i32s_neg(long a);
int t_ovfi_mul_i64s_m3(long a);
int t_ovfi_mul_i32u_1000(long a);
int t_mulh_i32u(long a, long b);
int t_mulh_i32s(long a, long b);
long t_mulh_i64u(long a, long b);
long t_mulh_i64s(long a, long b);
int t_mulhi_i32u(long a);
int t_mulhi_i32s(long a);
long t_mulhi_i64u(long a);
long t_mulhi_i64s(long a);
long t_andimm64(long a);
long t_xorimm64(long a);
int t_orimm32(long a);
int t_cbz_eq_imm(long a);
int t_cbz_ne_imm(long a);
int t_cbz_eq_reg(long a);
int t_cbz_ne_reg(long a);
int t_cbz_ne_w_reg(long a);
int t_cbz_eq_w_imm(long a);
void t_zstore(long *p);
extern long ext_gtab[8];
long ext_gtab[8];

// Edge values for pairs of operands (I32 functions read the low 32 bits).
static const long EDGE[] = {0, 1, -1, 2, -2, 7, -7, 3, 0x12345678L, INT32_MIN, INT32_MAX,
                            0xFFFFFFFFL, 0x100000001L, -0x100000001L, INT64_MIN, INT64_MAX,
                            (long)0x8000000000000000UL + 1};
#define NEDGE ((int)(sizeof EDGE / sizeof EDGE[0]))

static long ref_load(const char *addr, int size, bool sgn) {
  if (size == 1) { uint8_t u; memcpy(&u, addr, 1); return sgn ? (long)(int8_t)u : (long)u; }
  if (size == 2) { uint16_t u; memcpy(&u, addr, 2); return sgn ? (long)(int16_t)u : (long)u; }
  if (size == 4) { uint32_t u; memcpy(&u, addr, 4); return sgn ? (long)(int32_t)u : (long)u; }
  long x; memcpy(&x, addr, 8); return x;
}

static void test_indexed(void) {
  static long lb[64];
  char *base = (char *)lb + 128;
  static const long IDX[] = {-4, -1, 0, 1, 3, 4};
  for (unsigned k = 0; k < sizeof LDX / sizeof LDX[0]; k++)
    for (unsigned j = 0; j < sizeof IDX / sizeof IDX[0]; j++) {
      char name[80];
      snprintf(name, sizeof name, "%s[%ld]", LDX[k].name, IDX[j]);
      for (int q = 0; q < 256; q++)
        ((char *)lb)[q] = (char)(q * 37 + 11);
      long want = ref_load(base + LDX[k].off + IDX[j] * LDX[k].scale, LDX[k].size, LDX[k].sgn);
      check_l(name, LDX[k].f(base, IDX[j]), want);
    }
  for (unsigned k = 0; k < sizeof STX / sizeof STX[0]; k++)
    for (unsigned j = 0; j < sizeof IDX / sizeof IDX[0]; j++) {
      char name[80];
      long v = 0x1122334455667788L + (long)j * 0x0101010101010101L;
      snprintf(name, sizeof name, "%s[%ld]", STX[k].name, IDX[j]);
      memset(lb, 0, sizeof lb);
      STX[k].f(base, IDX[j], v);
      unsigned long got = 0, mask = STX[k].size == 8 ? ~0UL : ((1UL << (8 * STX[k].size)) - 1);
      memcpy(&got, base + IDX[j] * STX[k].scale, STX[k].size);
      check_l(name, (long)got, (long)(v & (long)mask));
    }
  for (long i = 0; i < 8; i++) {
    char name[80];
    snprintf(name, sizeof name, "slot index [%ld]", i);
    check_l(name, t_slot_idx(i, 1000 + i), 1000 + i);
    snprintf(name, sizeof name, "global index [%ld]", i);
    ext_gtab[i] = -1;
    check_l(name, t_sym_idx(i, 77 * i + 5), 77 * i + 5);
    check_l("global index stored", ext_gtab[i], 77 * i + 5);
  }
  for (long i = 0; i < 16; i++) {
    char name[80];
    snprintf(name, sizeof name, "address with index [%ld]", i);
    check_l(name, t_addr_idx(i, 0x7000 + i), (long)(int32_t)(0x7000 + i));
  }
  static long lp[32];
  char *p = (char *)lp + 128;
  for (int q = 0; q < 256; q++)
    ((char *)lp)[q] = (char)(q * 13 + 3);
  for (long i = -4; i <= 4; i++) {
    char name[80];
    snprintf(name, sizeof name, "spilled base and index, scale 8 [%ld]", i);
    check_l(name, t_spill_s8(p, i), ref_load(p + 8 * i, 8, false));
    snprintf(name, sizeof name, "spilled base and index, scale 4 [%ld]", i);
    check_l(name, t_spill_s4(p, i), ref_load(p + 4 * i, 8, false));
  }
}

static int ovf_ref(int op, bool w64, bool sgn, long a, long b) {
  int r = 0;
  if (!w64) {
    if (sgn) {
      int32_t x = (int32_t)a, y = (int32_t)b, z;
      r = op == 0 ? __builtin_add_overflow(x, y, &z) : op == 1 ? __builtin_sub_overflow(x, y, &z)
                                                              : __builtin_mul_overflow(x, y, &z);
    } else {
      uint32_t x = (uint32_t)a, y = (uint32_t)b, z;
      r = op == 0 ? __builtin_add_overflow(x, y, &z) : op == 1 ? __builtin_sub_overflow(x, y, &z)
                                                              : __builtin_mul_overflow(x, y, &z);
    }
  } else if (sgn) {
    int64_t x = a, y = b, z;
    r = op == 0 ? __builtin_add_overflow(x, y, &z) : op == 1 ? __builtin_sub_overflow(x, y, &z)
                                                            : __builtin_mul_overflow(x, y, &z);
  } else {
    uint64_t x = a, y = b, z;
    r = op == 0 ? __builtin_add_overflow(x, y, &z) : op == 1 ? __builtin_sub_overflow(x, y, &z)
                                                            : __builtin_mul_overflow(x, y, &z);
  }
  return r;
}

static void test_overflow(void) {
  typedef int (*ovf2)(long, long);
  static const struct { const char *name; ovf2 f; int op; bool w64, sgn; } T[] = {
    {"addo i32 u", t_ovf_add_i32u, 0, false, false}, {"addo i32 s", t_ovf_add_i32s, 0, false, true},
    {"addo i64 u", t_ovf_add_i64u, 0, true, false},  {"addo i64 s", t_ovf_add_i64s, 0, true, true},
    {"subo i32 u", t_ovf_sub_i32u, 1, false, false}, {"subo i32 s", t_ovf_sub_i32s, 1, false, true},
    {"subo i64 u", t_ovf_sub_i64u, 1, true, false},  {"subo i64 s", t_ovf_sub_i64s, 1, true, true},
    {"mulo i32 u", t_ovf_mul_i32u, 2, false, false}, {"mulo i32 s", t_ovf_mul_i32s, 2, false, true},
    {"mulo i64 u", t_ovf_mul_i64u, 2, true, false},  {"mulo i64 s", t_ovf_mul_i64s, 2, true, true},
  };
  for (unsigned k = 0; k < sizeof T / sizeof T[0]; k++) {
    int bad = 0;
    for (int a = 0; a < NEDGE; a++)
      for (int b = 0; b < NEDGE; b++)
        if (T[k].f(EDGE[a], EDGE[b]) != ovf_ref(T[k].op, T[k].w64, T[k].sgn, EDGE[a], EDGE[b]))
          bad++;
    char name[80];
    snprintf(name, sizeof name, "overflow %s (%d pairs)", T[k].name, NEDGE * NEDGE);
    check_bool(name, bad == 0);
  }
  static const struct { const char *name; int (*f)(long); int op; bool w64, sgn; long imm; } I[] = {
    {"addo imm i64 s 7", t_ovfi_add_i64s_7, 0, true, true, 7},
    {"addo imm i32 u 4096", t_ovfi_add_i32u_4096, 0, false, false, 4096},
    {"addo imm i64 s big", t_ovfi_add_i64s_big, 0, true, true, 5000000000L},
    {"subo imm i64 u 5000", t_ovfi_sub_i64u_5000, 1, true, false, 5000},
    {"subo imm i32 s -3", t_ovfi_sub_i32s_neg, 1, false, true, -3},
    {"mulo imm i64 s -3", t_ovfi_mul_i64s_m3, 2, true, true, -3},
    {"mulo imm i32 u 1000", t_ovfi_mul_i32u_1000, 2, false, false, 1000},
  };
  for (unsigned k = 0; k < sizeof I / sizeof I[0]; k++) {
    int bad = 0;
    for (int a = 0; a < NEDGE; a++)
      if (I[k].f(EDGE[a]) != ovf_ref(I[k].op, I[k].w64, I[k].sgn, EDGE[a], I[k].imm))
        bad++;
    check_bool(I[k].name, bad == 0);
  }
}

static long ref_mulh(bool sgn, bool w64, long a, long b) {
  if (!w64) {
    if (sgn)
      return (int32_t)(((int64_t)(int32_t)a * (int32_t)b) >> 32);
    return (long)(int32_t)(uint32_t)(((uint64_t)(uint32_t)a * (uint32_t)b) >> 32);
  }
  if (sgn)
    return (long)(int64_t)(((__int128)a * (__int128)b) >> 64);
  return (long)(uint64_t)(((unsigned __int128)(uint64_t)a * (uint64_t)b) >> 64);
}

static void test_mulh(void) {
  static const long EX[] = {0, 1, -1, 2, 0x55555556L, INT32_MIN, INT32_MAX, 0xFFFFFFFFL,
                            INT64_MIN, INT64_MAX, (long)0x8000000000000001UL, (long)~0UL,
                            0x5555555555555556L, 0x12345678L, -0x100000001L};
  int n = (int)(sizeof EX / sizeof EX[0]);
  int bad[4] = {0, 0, 0, 0};
  for (int a = 0; a < n; a++)
    for (int b = 0; b < n; b++) {
      if ((long)t_mulh_i32u(EX[a], EX[b]) != ref_mulh(false, false, EX[a], EX[b])) bad[0]++;
      if ((long)t_mulh_i32s(EX[a], EX[b]) != ref_mulh(true, false, EX[a], EX[b])) bad[1]++;
      if (t_mulh_i64u(EX[a], EX[b]) != ref_mulh(false, true, EX[a], EX[b])) bad[2]++;
      if (t_mulh_i64s(EX[a], EX[b]) != ref_mulh(true, true, EX[a], EX[b])) bad[3]++;
    }
  check_bool("mulh i32 u (reg)", bad[0] == 0);
  check_bool("mulh i32 s (reg)", bad[1] == 0);
  check_bool("mulh i64 u (reg)", bad[2] == 0);
  check_bool("mulh i64 s (reg)", bad[3] == 0);
  bad[0] = bad[1] = bad[2] = bad[3] = 0;
  for (int a = 0; a < n; a++) {
    if ((long)t_mulhi_i32u(EX[a]) != ref_mulh(false, false, EX[a], 0x9249249L)) bad[0]++;
    if ((long)t_mulhi_i32s(EX[a]) != ref_mulh(true, false, EX[a], 0x55555556L)) bad[1]++;
    if (t_mulhi_i64u(EX[a]) != ref_mulh(false, true, EX[a], (long)0x8000000000000001UL)) bad[2]++;
    if (t_mulhi_i64s(EX[a]) != ref_mulh(true, true, EX[a], 0x5555555555555556L)) bad[3]++;
  }
  check_bool("mulh imm i32 u", bad[0] == 0);
  check_bool("mulh imm i32 s", bad[1] == 0);
  check_bool("mulh imm i64 u", bad[2] == 0);
  check_bool("mulh imm i64 s", bad[3] == 0);
}

static void test_logic_zero(void) {
  check_l("and imm i64", t_andimm64(0x1234FFFF56789ABCL), 0x1234FFFF56789ABCL & 0x00FFFFFFFFFF0000L);
  check_l("xor imm i64", t_xorimm64(0x1234L), 0x1234L ^ (long)0x8000000000000001UL);
  check_l("or imm i32", (long)t_orimm32(0x12345678L), (long)((int32_t)0x12345678 | (int32_t)0xFFFF0000u));
  long vals[] = {0, 1, -1, 0x100000000L, 0x80000000L};
  for (int k = 0; k < 5; k++) {
    long v = vals[k];
    check_l("cbz eq imm", t_cbz_eq_imm(v), v == 0);
    check_l("cbz ne imm", t_cbz_ne_imm(v), v != 0);
    check_l("cbz eq reg", t_cbz_eq_reg(v), v == 0);
    check_l("cbz ne reg", t_cbz_ne_reg(v), v != 0);
    check_l("cbz ne w reg", t_cbz_ne_w_reg(v), (int32_t)v != 0);
    check_l("cbz eq w imm", t_cbz_eq_w_imm(v), (int32_t)v == 0);
  }
  long buf[2] = {-1, -1};
  t_zstore(buf);
  check_l("store zero 8 bytes", buf[0], 0);
  check_l("store zero 4 bytes", buf[1], (long)0xFFFFFFFF00000000UL);
}


// --- Aggregates by value -----------------------------------------------------

typedef struct { int a, b, c; } S12;
typedef struct { long a, b; } S16;
typedef struct { long a, b, c; } S24;
typedef struct { float x, y; } H2F;
typedef struct { double x, y, z; } H3D;
typedef struct { double d; long l; } MIX;

// Emitted from IR (callees: gcc calls them).
int t_agg_s12(S12 s, int k);
long t_agg_s24(long pad, S24 s);
long t_agg_many(S16 a, S16 b, S16 c, S16 d, S16 e);
double t_agg_h3d(H3D h, double k);
double t_agg_hfa_many(H3D a, H3D b, H3D c);
H2F t_ret_h2f(float a, float b);
H3D t_ret_h3d(double a, double b, double c);
MIX t_ret_mix(double d, long l);
S24 t_ret_s24(long a);

// Emitted from IR (callers: they call the ext_* functions below).
int t_agg_call_s12(int a, int b, int c, int k);
long t_agg_call_s24(long a);
long t_agg_call_many(long a0, long a1, long a2, long a3, long a4, long a5, long a6, long a7, long a8,
                 long a9);
double t_agg_call_hfa(double a0, double a1, double a2, double a3, double a4, double a5, double a6,
                  double a7, double a8);
float t_agg_call_ret_h2f(float a, float b);
long t_agg_call_ret_s16(long a, long b);
long t_agg_call_ret_s24(long a);
double t_agg_call_ret_h3d(double a);
long t_agg_call_ret_mix(double d, long l);
long t_agg_stack_s24(long a0, long a1, long a2, long a3, long a4, long a5, long a6, long a7, S24 s);
long t_agg_call_stack_s24(long a);

// Compiled by gcc: the IR callers call these with gcc's ABI.
int ext_agg_s12(S12 s, int k) { return s.a + 10 * s.b + 100 * s.c + 1000 * k; }
long ext_agg_s24(long pad, S24 s) { return pad + s.a + 2 * s.b + 3 * s.c; }
long ext_agg_stack_s24(long a0, long a1, long a2, long a3, long a4, long a5, long a6, long a7, S24 s) {
  return a7 + s.a + 2 * s.b + 3 * s.c;
}
long ext_agg_many(S16 a, S16 b, S16 c, S16 d, S16 e) {
  return a.a + 2 * a.b + 3 * b.a + 4 * b.b + 5 * c.a + 6 * c.b + 7 * d.a + 8 * d.b + 9 * e.a +
         10 * e.b;
}
double ext_agg_hfa_many(H3D a, H3D b, H3D c) { return a.x + 2 * b.y + 3 * c.z; }
H2F ext_mk_h2f(float a, float b) {
  H2F r = {a * 2, b * 3};
  return r;
}
S16 ext_mk_s16(long a, long b) {
  S16 r = {a + 1, b * 2};
  return r;
}
S24 ext_mk_s24(long a) {
  S24 r = {a, a + 1, a + 2};
  return r;
}
H3D ext_mk_h3d(double a) {
  H3D r = {a, 2 * a, 3 * a};
  return r;
}
MIX ext_mk_mix(double d, long l) {
  MIX r = {d * 2, l + 5};
  return r;
}

static void test_aggregates(void) {
  S12 s12 = {1, 2, 3};
  check_l("agg S12 in regs (IR callee)", t_agg_s12(s12, 4), 1 + 20 + 300 + 4000);
  S24 s24 = {1, 2, 3};
  check_l("agg S24 by ref (IR callee)", t_agg_s24(100, s24), 100 + 1 + 4 + 9);
  S16 p[5] = {{1, 2}, {3, 4}, {5, 6}, {7, 8}, {9, 10}};
  check_l("agg S16 x5 with stack (IR callee)", t_agg_many(p[0], p[1], p[2], p[3], p[4]), 385);
  H3D h = {1.5, 2.5, 3.5};
  check_d("agg H3D in v regs (IR callee)", t_agg_h3d(h, 0.25), 1.5 + 5.0 + 10.5 + 0.25);
  H3D ha = {1, 2, 3}, hb = {4, 5, 6}, hc = {7, 8, 9};
  check_d("agg H3D x3 with stack HFA (IR callee)", t_agg_hfa_many(ha, hb, hc), 1 + 10 + 27);
  H2F r2 = t_ret_h2f(1.5f, 2.5f);
  check_d("agg return H2F x", r2.x, 1.5);
  check_d("agg return H2F y", r2.y, 2.5);
  H3D r3 = t_ret_h3d(1, 2, 3);
  check_d("agg return H3D x", r3.x, 1);
  check_d("agg return H3D y", r3.y, 2);
  check_d("agg return H3D z", r3.z, 3);
  MIX rm = t_ret_mix(2.5, 7);
  check_d("agg return MIX d", rm.d, 2.5);
  check_l("agg return MIX l", rm.l, 7);
  S24 r24 = t_ret_s24(10);
  check_l("agg return S24 by memory a", r24.a, 10);
  check_l("agg return S24 by memory b", r24.b, 11);
  check_l("agg return S24 by memory c", r24.c, 12);

  check_l("agg call S12 (ext callee)", t_agg_call_s12(1, 2, 3, 4), 1 + 20 + 300 + 4000);
  check_l("agg call S24 by ref (ext callee)", t_agg_call_s24(5), 5 + 5 + 12 + 21);
  check_l("agg call S16 x5 (ext callee)", t_agg_call_many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10), 385);
  check_d("agg call H3D x3 (ext callee)", t_agg_call_hfa(1, 2, 3, 4, 5, 6, 7, 8, 9), 38);
  check_d("agg call H2F result (ext)", t_agg_call_ret_h2f(1.5f, 2.5f), 2 * 1.5 + 3 * 2.5);
  check_l("agg call S16 result (ext)", t_agg_call_ret_s16(3, 4), 4 + 8);
  check_l("agg call S24 result by memory (ext)", t_agg_call_ret_s24(5), 5 + 6 + 7);
  check_d("agg call H3D result (ext)", t_agg_call_ret_h3d(1.5), 1.5 + 3.0 + 4.5);
  check_l("agg call MIX result (ext)", t_agg_call_ret_mix(2.0, 3), 3 + 5);
  S24 s8 = {1, 2, 3};
  check_l("agg S24 by ref on stack (IR callee)", t_agg_stack_s24(1, 2, 3, 4, 5, 6, 7, 8, s8), 8 + 1 + 4 + 9);
  check_l("agg call S24 by ref on stack (ext callee)", t_agg_call_stack_s24(5), 8 + 5 + 12 + 21);
}

int main(void) {
  test_bitops();
  test_scalars();
  test_stack_and_live();
  test_memory();
  test_arith();
  test_control();
  test_indexed();
  test_overflow();
  test_mulh();
  test_logic_zero();
  test_aggregates();
  printf("%s: %d failed\n", fails ? "FAILED" : "passed", fails);
  return fails ? 1 : 0;
}
