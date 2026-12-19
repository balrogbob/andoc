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

int main(void) {
  test_bitops();
  test_scalars();
  test_stack_and_live();
  test_memory();
  test_arith();
  test_control();
  printf("%s: %d failed\n", fails ? "FAILED" : "passed", fails);
  return fails ? 1 : 0;
}
