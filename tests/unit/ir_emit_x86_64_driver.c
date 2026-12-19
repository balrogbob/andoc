// ir_emit_x86_64_driver.c - C side of test_ir_emit_x86_64. Linked with the
// object the test writes; checks every generated function against C
// semantics. Prints each failure and exits non-zero if any check failed.
//
// Integer ops use unsigned casts where C would overflow (add/sub/mul/shifts),
// so the expected values are the wrapped results the IR defines. Division
// inputs avoid zero and INT_MIN / -1.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int32_t ird_gvar = 5;

static int failures;

// --- sample inputs -----------------------------------------------------------

static const int32_t A32[] = {0, 1, -1, 7, -7, 100, -100, 12345, -2, 31};
static const int32_t B32[] = {3, -3, 5, 1, 31, -2, 9, -7, 100, 7};
static const int64_t A64[] = {0, 1, -1, 7, -7, 1000000007LL, -1000000007LL, 123456789012LL, -2, 63};
static const int64_t B64[] = {3, -3, 5, 1, 31, -2, 9, -7, 100, 7};
static const float AF32[] = {0.0f, -0.0f, 1.5f, -2.25f, 3.0f, 1e30f, NAN, INFINITY, 0.1f, -7.0f};
static const double AF64[] = {0.0, -0.0, 1.5, -2.25, 3.0, 1e300, NAN, INFINITY, 0.1, -7.0};
#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static int same_f32(float x, float y) { return (isnan(x) && isnan(y)) || x == y; }
static int same_f64(double x, double y) { return (isnan(x) && isnan(y)) || x == y; }

static void report(const char *nm, int i, int j) {
  fprintf(stderr, "FAIL %s (sample %d, %d)\n", nm, i, j);
  failures++;
}

// --- reference definitions ----------------------------------------------------

#define REF_BIN(name, T, expr) static T ref_##name(T a, T b) { return (T)(expr); }
#define REF_CMP(name, T, expr) static int ref_##name(T a, T b) { return (expr) ? 1 : 0; }

REF_BIN(add_i32, int32_t, (uint32_t)a + (uint32_t)b)
REF_BIN(sub_i32, int32_t, (uint32_t)a - (uint32_t)b)
REF_BIN(mul_i32, int32_t, (uint32_t)a * (uint32_t)b)
REF_BIN(sdiv_i32, int32_t, a / b)
REF_BIN(udiv_i32, int32_t, (uint32_t)a / (uint32_t)b)
REF_BIN(srem_i32, int32_t, a % b)
REF_BIN(urem_i32, int32_t, (uint32_t)a % (uint32_t)b)
REF_BIN(band_i32, int32_t, a & b)
REF_BIN(bor_i32, int32_t, a | b)
REF_BIN(bxor_i32, int32_t, a ^ b)
REF_BIN(shl_i32, int32_t, (uint32_t)a << (b & 31))
REF_BIN(sar_i32, int32_t, a >> (b & 31))
REF_BIN(shr_i32, int32_t, (uint32_t)a >> (b & 31))

REF_BIN(add_i64, int64_t, (uint64_t)a + (uint64_t)b)
REF_BIN(sub_i64, int64_t, (uint64_t)a - (uint64_t)b)
REF_BIN(mul_i64, int64_t, (uint64_t)a * (uint64_t)b)
REF_BIN(sdiv_i64, int64_t, a / b)
REF_BIN(udiv_i64, int64_t, (uint64_t)a / (uint64_t)b)
REF_BIN(srem_i64, int64_t, a % b)
REF_BIN(urem_i64, int64_t, (uint64_t)a % (uint64_t)b)
REF_BIN(band_i64, int64_t, a & b)
REF_BIN(bor_i64, int64_t, a | b)
REF_BIN(bxor_i64, int64_t, a ^ b)
REF_BIN(shl_i64, int64_t, (uint64_t)a << (b & 63))
REF_BIN(sar_i64, int64_t, a >> (b & 63))
REF_BIN(shr_i64, int64_t, (uint64_t)a >> (b & 63))

REF_BIN(fadd_f32, float, a + b)
REF_BIN(fsub_f32, float, a - b)
REF_BIN(fmul_f32, float, a * b)
REF_BIN(fdiv_f32, float, a / b)
REF_BIN(fadd_f64, double, a + b)
REF_BIN(fsub_f64, double, a - b)
REF_BIN(fmul_f64, double, a * b)
REF_BIN(fdiv_f64, double, a / b)

REF_CMP(eq_i32, int32_t, a == b)
REF_CMP(ne_i32, int32_t, a != b)
REF_CMP(slt_i32, int32_t, a < b)
REF_CMP(sle_i32, int32_t, a <= b)
REF_CMP(sgt_i32, int32_t, a > b)
REF_CMP(sge_i32, int32_t, a >= b)
REF_CMP(ult_i32, int32_t, (uint32_t)a < (uint32_t)b)
REF_CMP(ule_i32, int32_t, (uint32_t)a <= (uint32_t)b)
REF_CMP(ugt_i32, int32_t, (uint32_t)a > (uint32_t)b)
REF_CMP(uge_i32, int32_t, (uint32_t)a >= (uint32_t)b)
REF_CMP(eq_i64, int64_t, a == b)
REF_CMP(ne_i64, int64_t, a != b)
REF_CMP(slt_i64, int64_t, a < b)
REF_CMP(sle_i64, int64_t, a <= b)
REF_CMP(sgt_i64, int64_t, a > b)
REF_CMP(sge_i64, int64_t, a >= b)
REF_CMP(ult_i64, int64_t, (uint64_t)a < (uint64_t)b)
REF_CMP(ule_i64, int64_t, (uint64_t)a <= (uint64_t)b)
REF_CMP(ugt_i64, int64_t, (uint64_t)a > (uint64_t)b)
REF_CMP(uge_i64, int64_t, (uint64_t)a >= (uint64_t)b)
REF_CMP(feq_f32, float, a == b)
REF_CMP(fne_f32, float, a != b)
REF_CMP(flt_f32, float, a < b)
REF_CMP(fle_f32, float, a <= b)
REF_CMP(fgt_f32, float, a > b)
REF_CMP(fge_f32, float, a >= b)
REF_CMP(feq_f64, double, a == b)
REF_CMP(fne_f64, double, a != b)
REF_CMP(flt_f64, double, a < b)
REF_CMP(fle_f64, double, a <= b)
REF_CMP(fgt_f64, double, a > b)
REF_CMP(fge_f64, double, a >= b)

// --- generic checkers --------------------------------------------------------

#define SAME_EQ(x, y) ((x) == (y))

#define CHECK2(sfx, T, RT, ARR, BRR, NA, SAME)                                  \
  static void chk2_##sfx(const char *nm, RT (*f)(T, T), RT (*r)(T, T)) {        \
    for (int i = 0; i < NA; i++)                                                \
      for (int j = 0; j < NA; j++) {                                            \
        T a = ARR[i], b = BRR[j];                                               \
        RT x = f(a, b), y = r(a, b);                                            \
        if (!SAME(x, y)) report(nm, i, j);                                      \
      }                                                                         \
  }                                                                             \
  static void chki_##sfx(const char *nm, RT (*f)(T), RT (*r)(T, T), T k) {      \
    for (int i = 0; i < NA; i++) {                                              \
      RT x = f(ARR[i]), y = r(ARR[i], k);                                       \
      if (!SAME(x, y)) report(nm, i, -1);                                       \
    }                                                                           \
  }

#define CHECK1(sfx, T, RT, ARR, NA, SAME)                                       \
  static void chk1_##sfx(const char *nm, RT (*f)(T), RT (*r)(T)) {              \
    for (int i = 0; i < NA; i++) {                                              \
      RT x = f(ARR[i]), y = r(ARR[i]);                                          \
      if (!SAME(x, y)) report(nm, i, -1);                                       \
    }                                                                           \
  }

CHECK2(i32, int32_t, int32_t, A32, B32, N(A32), SAME_EQ)
CHECK2(i64, int64_t, int64_t, A64, B64, N(A64), SAME_EQ)
CHECK2(f32, float, float, AF32, AF32, N(AF32), same_f32)
CHECK2(f64, double, double, AF64, AF64, N(AF64), same_f64)
CHECK2(c32, int32_t, int, A32, B32, N(A32), SAME_EQ)
CHECK2(c64, int64_t, int, A64, B64, N(A64), SAME_EQ)
CHECK2(cf32, float, int, AF32, AF32, N(AF32), SAME_EQ)
CHECK2(cf64, double, int, AF64, AF64, N(AF64), SAME_EQ)
CHECK1(f32u, float, float, AF32, N(AF32), same_f32)
CHECK1(f64u, double, double, AF64, N(AF64), same_f64)

extern int32_t ird_sub_share_i32(int32_t, int32_t), ird_shl_share_i32(int32_t, int32_t);
extern int64_t ird_sub_share_i64(int64_t, int64_t), ird_shl_share_i64(int64_t, int64_t);
extern double ird_fsub_share_f64(double, double);
extern float ird_fdiv_share_f32(float, float);

extern int32_t ird_brnz_i32_f(int32_t), ird_brnz_i32_r(int32_t);
extern int32_t ird_brnz_i64_f(int64_t), ird_brnz_i64_r(int64_t);

// --- arithmetic ---------------------------------------------------------------

#define BIN_I32(op)                                                              \
  extern int32_t ird_##op##_i32(int32_t, int32_t);                               \
  extern int32_t ird_##op##i_i32(int32_t);

#define BIN_I64(op)                                                              \
  extern int64_t ird_##op##_i64(int64_t, int64_t);                               \
  extern int64_t ird_##op##i_i64(int64_t);

#define BIN_F32(op)                                                              \
  extern float ird_##op##_f32(float, float);

#define BIN_F64(op)                                                              \
  extern double ird_##op##_f64(double, double);

#define CHECK_INT_OP(op, K)                                                      \
  do {                                                                           \
    chk2_i32("ird_" #op "_i32", ird_##op##_i32, ref_##op##_i32);                 \
    chk2_i64("ird_" #op "_i64", ird_##op##_i64, ref_##op##_i64);                 \
    chki_i32("ird_" #op "i_i32", ird_##op##i_i32, ref_##op##_i32, (int32_t)K);   \
    chki_i64("ird_" #op "i_i64", ird_##op##i_i64, ref_##op##_i64, (int64_t)K);   \
  } while (0)

BIN_I32(add) BIN_I32(sub) BIN_I32(mul) BIN_I32(sdiv) BIN_I32(udiv) BIN_I32(srem)
BIN_I32(urem) BIN_I32(band) BIN_I32(bor) BIN_I32(bxor) BIN_I32(shl) BIN_I32(sar) BIN_I32(shr)
BIN_I64(add) BIN_I64(sub) BIN_I64(mul) BIN_I64(sdiv) BIN_I64(udiv) BIN_I64(srem)
BIN_I64(urem) BIN_I64(band) BIN_I64(bor) BIN_I64(bxor) BIN_I64(shl) BIN_I64(sar) BIN_I64(shr)
BIN_F32(fadd) BIN_F32(fsub) BIN_F32(fmul) BIN_F32(fdiv)
BIN_F64(fadd) BIN_F64(fsub) BIN_F64(fmul) BIN_F64(fdiv)

extern int32_t ird_neg_i32(int32_t), ird_not_i32(int32_t);
extern int64_t ird_neg_i64(int64_t), ird_not_i64(int64_t);
extern float ird_fneg_f32(float);
extern double ird_fneg_f64(double);
static int32_t ref_neg32(int32_t a) { return (int32_t)(0u - (uint32_t)a); }
static int32_t ref_not32(int32_t a) { return ~a; }
static int64_t ref_neg64(int64_t a) { return (int64_t)(0u - (uint64_t)a); }
static int64_t ref_not64(int64_t a) { return ~a; }
static float ref_fneg_f32(float a) { return -a; }
static double ref_fneg_f64(double a) { return -a; }

// Comparisons (IR_CMP) and branches (IR_CBR, both layouts) share the references.
#define CMP_DECL(c, t, sfx)                                                      \
  extern int ird_cmp_##c##_##sfx(t, t);                                          \
  extern int ird_br_##c##_##sfx##_f(t, t);                                       \
  extern int ird_br_##c##_##sfx##_r(t, t);

#define CMP_CHECK(c, sfx, chk)                                                   \
  chk("ird_cmp_" #c "_" #sfx, ird_cmp_##c##_##sfx, ref_##c##_##sfx);            \
  chk("ird_br_" #c "_" #sfx "_f", ird_br_##c##_##sfx##_f, ref_##c##_##sfx);      \
  chk("ird_br_" #c "_" #sfx "_r", ird_br_##c##_##sfx##_r, ref_##c##_##sfx);

CMP_DECL(eq, int32_t, i32) CMP_DECL(ne, int32_t, i32) CMP_DECL(slt, int32_t, i32)
CMP_DECL(sle, int32_t, i32) CMP_DECL(sgt, int32_t, i32) CMP_DECL(sge, int32_t, i32)
CMP_DECL(ult, int32_t, i32) CMP_DECL(ule, int32_t, i32) CMP_DECL(ugt, int32_t, i32)
CMP_DECL(uge, int32_t, i32)
CMP_DECL(eq, int64_t, i64) CMP_DECL(ne, int64_t, i64) CMP_DECL(slt, int64_t, i64)
CMP_DECL(sle, int64_t, i64) CMP_DECL(sgt, int64_t, i64) CMP_DECL(sge, int64_t, i64)
CMP_DECL(ult, int64_t, i64) CMP_DECL(ule, int64_t, i64) CMP_DECL(ugt, int64_t, i64)
CMP_DECL(uge, int64_t, i64)
CMP_DECL(feq, float, f32) CMP_DECL(fne, float, f32) CMP_DECL(flt, float, f32)
CMP_DECL(fle, float, f32) CMP_DECL(fgt, float, f32) CMP_DECL(fge, float, f32)
CMP_DECL(feq, double, f64) CMP_DECL(fne, double, f64) CMP_DECL(flt, double, f64)
CMP_DECL(fle, double, f64) CMP_DECL(fgt, double, f64) CMP_DECL(fge, double, f64)

// --- conversions --------------------------------------------------------------

extern int32_t ird_sext8_i32(int32_t), ird_sext16_i32(int32_t);
extern int64_t ird_sext8_i64(int64_t), ird_sext16_i64(int64_t), ird_sext32_i64(int64_t);
extern int64_t ird_sext8_i32_i64(int32_t);
extern int32_t ird_zext8_i32(int32_t), ird_zext16_i32(int32_t);
extern int64_t ird_zext8_i64(int64_t), ird_zext16_i64(int64_t), ird_zext32_i64(int64_t);
extern int64_t ird_zext16_i32_i64(int32_t);
extern int32_t ird_trunc_i64_i32(int64_t);
extern double ird_sitof_i32_f64(int32_t), ird_sitof_i64_f64(int64_t), ird_uitof_i32_f64(int32_t),
  ird_uitof_i64_f64(int64_t);
extern float ird_sitof_i64_f32(int64_t), ird_uitof_i64_f32(int64_t);
extern int32_t ird_ftosi_f64_i32(double), ird_ftoui_f64_i32(double);
extern int64_t ird_ftosi_f32_i64(float), ird_ftoui_f64_i64(double), ird_ftoui_f32_i64(float);
extern double ird_fext_f32_f64(float);
extern float ird_ftrunc_f64_f32(double);
extern int32_t ird_bitcast_f32_i32(float);
extern float ird_bitcast_i32_f32(int32_t);
extern double ird_bitcast_i64_f64(int64_t);
extern int64_t ird_bitcast_f64_i64(double);

static void check_conversions(void) {
  static const int32_t I32S[] = {0, 1, -1, 127, -128, 255, 300, -300, 70000, -70000, 2147483647, -2147483647};
  static const int64_t I64S[] = {0, 1, -1, 255, -3, 4294967295LL, -4294967296LL, 1LL << 40, -(1LL << 40)};
  static const uint64_t U64S[] = {0, 1, (1ULL << 53) + 1, 1ULL << 63, (1ULL << 63) + 12345, UINT64_MAX, 1000};
  static const double DF[] = {0.0, 1.9, -1.9, 1e9, -2147483647.5, 3e9, 4e9 - 0.5, 9.2e18, 1.5e19};
  static const float FF[] = {0.0f, 0.5f, 3.7f, -3.7f, 3e9f, 1.8e19f, 1e15f};
  int i;
  for (i = 0; i < N(I32S); i++) {
    int32_t a = I32S[i];
    if (ird_sext8_i32(a) != (int32_t)(int8_t)a) report("ird_sext8_i32", i, -1);
    if (ird_sext16_i32(a) != (int32_t)(int16_t)a) report("ird_sext16_i32", i, -1);
    if (ird_sext8_i32_i64(a) != (int64_t)(int8_t)a) report("ird_sext8_i32_i64", i, -1);
    if (ird_zext8_i32(a) != (int32_t)(uint8_t)a) report("ird_zext8_i32", i, -1);
    if (ird_zext16_i32(a) != (int32_t)(uint16_t)a) report("ird_zext16_i32", i, -1);
    if (ird_zext16_i32_i64(a) != (int64_t)(uint16_t)a) report("ird_zext16_i32_i64", i, -1);
    if (ird_sitof_i32_f64(a) != (double)a) report("ird_sitof_i32_f64", i, -1);
    if (ird_uitof_i32_f64(a) != (double)(uint32_t)a) report("ird_uitof_i32_f64", i, -1);
  }
  for (i = 0; i < N(I64S); i++) {
    int64_t a = I64S[i];
    if (ird_sext8_i64(a) != (int64_t)(int8_t)a) report("ird_sext8_i64", i, -1);
    if (ird_sext16_i64(a) != (int64_t)(int16_t)a) report("ird_sext16_i64", i, -1);
    if (ird_sext32_i64(a) != (int64_t)(int32_t)a) report("ird_sext32_i64", i, -1);
    if (ird_zext8_i64(a) != (int64_t)(uint8_t)a) report("ird_zext8_i64", i, -1);
    if (ird_zext16_i64(a) != (int64_t)(uint16_t)a) report("ird_zext16_i64", i, -1);
    if (ird_zext32_i64(a) != (int64_t)(uint32_t)a) report("ird_zext32_i64", i, -1);
    if (ird_trunc_i64_i32(a) != (int32_t)a) report("ird_trunc_i64_i32", i, -1);
    if (ird_sitof_i64_f64(a) != (double)a) report("ird_sitof_i64_f64", i, -1);
    if (ird_sitof_i64_f32(a) != (float)a) report("ird_sitof_i64_f32", i, -1);
  }
  for (i = 0; i < (int)(sizeof(U64S) / sizeof(U64S[0])); i++) {
    uint64_t a = U64S[i];
    if (ird_uitof_i64_f64((int64_t)a) != (double)a) report("ird_uitof_i64_f64", i, -1);
    if (ird_uitof_i64_f32((int64_t)a) != (float)a) report("ird_uitof_i64_f32", i, -1);
  }
  // Float to integer: only inputs in range, since C leaves the rest undefined.
  for (i = 0; i < N(DF); i++) {
    double d = DF[i];
    if (fabs(d) < 2e9) {
      if (ird_ftosi_f64_i32(d) != (int32_t)d) report("ird_ftosi_f64_i32", i, -1);
      if (ird_sitof_i32_f64((int32_t)d) != (double)(int32_t)d) report("ird_sitof_i32_f64", i, -1);
    }
    if (d >= 0 && d < 4e9 && ird_ftoui_f64_i32(d) != (int32_t)(uint32_t)d)
      report("ird_ftoui_f64_i32", i, -1);
    if (d >= 0 && d < 1.8e19 && ird_ftoui_f64_i64(d) != (int64_t)(uint64_t)d)
      report("ird_ftoui_f64_i64", i, -1);
    if (ird_fext_f32_f64((float)d) != (double)(float)d) report("ird_fext_f32_f64", i, -1);
    if (ird_ftrunc_f64_f32(d) != (float)d) report("ird_ftrunc_f64_f32", i, -1);
  }
  for (i = 0; i < N(FF); i++) {
    float f = FF[i];
    if (fabsf(f) < 9e18f && ird_ftosi_f32_i64(f) != (int64_t)f) report("ird_ftosi_f32_i64", i, -1);
    if (f >= 0 && f < 1.8e19f && ird_ftoui_f32_i64(f) != (int64_t)(uint64_t)f)
      report("ird_ftoui_f32_i64", i, -1);
  }
  // bit casts
  float f1 = 1.25f;
  uint32_t bits1;
  memcpy(&bits1, &f1, 4);
  if (ird_bitcast_f32_i32(f1) != (int32_t)bits1) report("ird_bitcast_f32_i32", 0, -1);
  if (ird_bitcast_i32_f32((int32_t)bits1) != f1) report("ird_bitcast_i32_f32", 0, -1);
  double d1 = -2.5;
  int64_t bits2;
  memcpy(&bits2, &d1, 8);
  if (ird_bitcast_f64_i64(d1) != bits2) report("ird_bitcast_f64_i64", 0, -1);
  if (ird_bitcast_i64_f64(bits2) != d1) report("ird_bitcast_i64_f64", 0, -1);
}

// --- memory, calls and misc ----------------------------------------------------

extern int64_t ird_ld8s_i64(const void *), ird_ld8u_i64(const void *), ird_ld16s_i64(const void *),
  ird_ld16u_i64(const void *), ird_ld32s_i64(const void *), ird_ld32u_i64(const void *),
  ird_ld64_i64(const void *);
extern int32_t ird_ld8s_i32(const void *), ird_ld16u_i32(const void *), ird_ld32_i32(const void *);
extern float ird_ldf32(const void *);
extern double ird_ldf64(const void *);
extern void ird_st8_i32(void *, int32_t), ird_st16_i32(void *, int32_t), ird_st32_i64(void *, int64_t),
  ird_st64_i64(void *, int64_t), ird_stf32(void *, float), ird_stf64(void *, double);
extern int64_t ird_sum(const int64_t *, int64_t);
extern int32_t ird_sloc_inc(void), ird_getg(void);
extern void ird_setg(int32_t);
extern int64_t ird_slot(int64_t);
extern void ird_copy15(void *, const void *), ird_copy200(void *, const void *);
extern void ird_zero20(void *), ird_zero100(void *);
extern int32_t ird_fmt(char *, int64_t, const char *, int32_t, double);
extern int32_t ird_call_add(int32_t, int32_t), ird_call_ind(void *, int32_t, int32_t);
extern double ird_stackargs(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t,
                            int32_t, int32_t, double, double, double, double, double, double, double,
                            double, double, double);
extern double ird_relay(double);
extern int32_t ird_live(int32_t);
extern double ird_fconst(void);
extern float ird_fconst32(void);
int32_t ird_add_i32(int32_t, int32_t); // defined by the IR, called directly by ird_call_add

static void check_memory(void) {
  int8_t b8 = -3;
  uint8_t u8 = 253;
  int16_t s16 = -300;
  uint16_t u16 = 65236;
  int32_t s32 = -70000;
  uint32_t u32 = 4294897296u;
  int64_t s64 = -5000000000LL;
  int64_t got;
  if ((got = ird_ld8s_i64(&b8)) != -3) report("ird_ld8s_i64", 0, -1);
  if ((got = ird_ld8u_i64(&b8)) != 253) report("ird_ld8u_i64", 0, -1);
  if ((got = ird_ld16s_i64(&s16)) != -300) report("ird_ld16s_i64", 0, -1);
  if ((got = ird_ld16u_i64(&u16)) != 65236) report("ird_ld16u_i64", 0, -1);
  if ((got = ird_ld32s_i64(&s32)) != -70000) report("ird_ld32s_i64", 0, -1);
  if ((got = ird_ld32u_i64(&u32)) != 4294897296LL) report("ird_ld32u_i64", 0, -1);
  if ((got = ird_ld64_i64(&s64)) != -5000000000LL) report("ird_ld64_i64", 0, -1);
  if (ird_ld8s_i32(&b8) != -3) report("ird_ld8s_i32", 0, -1);
  if (ird_ld16u_i32(&u16) != 65236) report("ird_ld16u_i32", 0, -1);
  if (ird_ld32_i32(&s32) != -70000) report("ird_ld32_i32", 0, -1);
  float fv = 0.75f;
  double dv = -1.125;
  if (ird_ldf32(&fv) != fv) report("ird_ldf32", 0, -1);
  if (ird_ldf64(&dv) != dv) report("ird_ldf64", 0, -1);
  (void)u8;

  int8_t sb = 0;
  int16_t sh = 0;
  int32_t sw = 0;
  int64_t sq = 0;
  float sf = 0;
  double sd = 0;
  ird_st8_i32(&sb, 0x1ff);            // only the low byte is stored: -1
  ird_st16_i32(&sh, -2);
  ird_st32_i64(&sw, 0x123456789LL);   // low 32 bits
  ird_st64_i64(&sq, -77);
  ird_stf32(&sf, 3.5f);
  ird_stf64(&sd, -0.25);
  if (sb != -1) report("ird_st8_i32", 0, -1);
  if (sh != -2) report("ird_st16_i32", 0, -1);
  if (sw != 0x23456789) report("ird_st32_i64", 0, -1);
  if (sq != -77) report("ird_st64_i64", 0, -1);
  if (sf != 3.5f) report("ird_stf32", 0, -1);
  if (sd != -0.25) report("ird_stf64", 0, -1);

  int64_t arr[7] = {1, 2, 3, 4, 5, 6, 7};
  if (ird_sum(arr, 7) != 28) report("ird_sum", 0, -1);
  if (ird_sum(arr, 0) != 0) report("ird_sum empty", 0, -1);

  if (ird_sloc_inc() != 1 || ird_sloc_inc() != 2 || ird_sloc_inc() != 3)
    report("ird_sloc_inc", 0, -1);

  if (ird_getg() != 5) report("ird_getg", 0, -1);
  ird_setg(9);
  if (ird_gvar != 9 || ird_getg() != 9) report("ird_setg", 0, -1);

  if (ird_slot(0x1122334455667788LL) != 0x1122334455667788LL) report("ird_slot", 0, -1);

  char src[256], dst[256];
  for (int i = 0; i < 256; i++)
    src[i] = (char)(i * 7 + 1);
  memset(dst, 0x5a, sizeof dst);
  ird_copy15(dst, src);
  if (memcmp(dst, src, 15) != 0 || dst[15] != 0x5a) report("ird_copy15", 0, -1);
  memset(dst, 0x5a, sizeof dst);
  ird_copy200(dst, src);
  if (memcmp(dst, src, 200) != 0 || dst[200] != 0x5a) report("ird_copy200", 0, -1);
  memset(dst, 0x5a, sizeof dst);
  ird_zero20(dst);
  for (int i = 0; i < 256; i++)
    if (dst[i] != (i < 20 ? 0 : 0x5a)) { report("ird_zero20", i, -1); break; }
  memset(dst, 0x5a, sizeof dst);
  ird_zero100(dst);
  for (int i = 0; i < 256; i++)
    if (dst[i] != (i < 100 ? 0 : 0x5a)) { report("ird_zero100", i, -1); break; }

  char buf[64];
  int32_t n = ird_fmt(buf, sizeof buf, "%d %.2f", 42, 2.5);
  if (n != 7 || strcmp(buf, "42 2.50") != 0) report("ird_fmt", 0, -1);

  if (ird_call_add(40, 2) != 42) report("ird_call_add", 0, -1);
  if (ird_call_ind((void *)ird_add_i32, -5, 12) != 7) report("ird_call_ind", 0, -1);
}

static void check_calls_and_pressure(void) {
  double sum = 0;
  for (int i = 0; i < 10; i++)
    sum += i + 1;
  double dsum = 0;
  for (int i = 0; i < 10; i++)
    dsum += 0.5 * (i + 1);
  double got = ird_stackargs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5,
                             4.0, 4.5, 5.0);
  if (got != sum + dsum) {
    fprintf(stderr, "FAIL ird_stackargs: got %g want %g\n", got, sum + dsum);
    failures++;
  }
  // relay(x): ints 1..10 plus ten copies of x.
  double x = 0.25;
  double r = ird_relay(x);
  if (r != sum + 10 * x) {
    fprintf(stderr, "FAIL ird_relay: got %g want %g\n", r, sum + 10 * x);
    failures++;
  }
  for (int32_t a = -3; a <= 3; a++)
    if (ird_live(a) != 14 * a + 91) report("ird_live", a, -1);
  if (ird_fconst() != 2.5) report("ird_fconst", 0, -1);
  if (ird_fconst32() != 1.25f) report("ird_fconst32", 0, -1);
}

// --- main -----------------------------------------------------------------------

// --- bit operations (IR_CLZ, IR_CTZ, IR_POPCNT, IR_BSWAP) and IR_TRAP -------
extern int32_t ird_clz_i32(int32_t), ird_ctz_i32(int32_t), ird_popcnt_i32(int32_t), ird_bswap_i32(int32_t);
extern int64_t ird_clz_i64(int64_t), ird_ctz_i64(int64_t), ird_popcnt_i64(int64_t), ird_bswap_i64(int64_t);
extern int32_t ird_trapguard(int32_t);

// Edge values: 1, powers of two, the top bit, all ones, mixed patterns, zero.
static const uint32_t U32[] = {0u, 1u, 2u, 3u, 0x40u, 0x100u, 0x10000u, 0x80000000u, 0x80000001u,
                               0x7FFFFFFFu, 0x12345678u, 0x0000F0F0u, 0xFFFFFFFFu};
static const uint64_t U64[] = {0ULL, 1ULL, 2ULL, 3ULL, 0x40ULL, 1ULL << 32, 0xFFFF0000ULL,
                               1ULL << 63, 0x7FFFFFFFFFFFFFFFULL, 0x123456789ABCDEF0ULL,
                               0xF0F0F0F0F0F0F0F0ULL, ~0ULL};

// Reference definitions, written out bit by bit (not via __builtin_*).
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

static void check_bitops(void) {
  for (int i = 0; i < N(U32); i++) {
    uint32_t x = U32[i];
    int32_t sx = (int32_t)x;
    if (x != 0) {  // CLZ and CTZ of zero are undefined
      if (ird_clz_i32(sx) != ref_clz(x, 32)) report("ird_clz_i32", i, -1);
      if (ird_ctz_i32(sx) != ref_ctz(x, 32)) report("ird_ctz_i32", i, -1);
    }
    if (ird_popcnt_i32(sx) != ref_popcnt(x)) report("ird_popcnt_i32", i, -1);
    if ((uint32_t)ird_bswap_i32(sx) != (uint32_t)ref_bswap(x, 4)) report("ird_bswap_i32", i, -1);
  }
  for (int i = 0; i < N(U64); i++) {
    uint64_t x = U64[i];
    int64_t sx = (int64_t)x;
    if (x != 0) {
      if (ird_clz_i64(sx) != ref_clz(x, 64)) report("ird_clz_i64", i, -1);
      if (ird_ctz_i64(sx) != ref_ctz(x, 64)) report("ird_ctz_i64", i, -1);
    }
    if (ird_popcnt_i64(sx) != ref_popcnt(x)) report("ird_popcnt_i64", i, -1);
    if ((uint64_t)ird_bswap_i64(sx) != ref_bswap(x, 8)) report("ird_bswap_i64", i, -1);
  }
  // The trap block is built but must not run for non-negative inputs.
  static const int32_t TG[] = {0, 1, 2, 1000000, INT32_MAX - 1};
  for (int i = 0; i < N(TG); i++)
    if (ird_trapguard(TG[i]) != TG[i] + 1) report("ird_trapguard", i, -1);
}


// --- High multiply (IR_SMULH / IR_UMULH) and overflow checks (IR_ADDO etc.) --
// Edge values: INT_MIN, all-ones (-1 as unsigned), INT_MIN * -1 and the
// values around the 2^31 / 2^32 / 3037000499.97 (sqrt(2^63)) boundaries.
static const int32_t MH32[] = {INT32_MIN, INT32_MAX, -1, 0, 1, 2, -2, 0x12345678,
                               0x40000000, -0x40000000, 65536, -65536};
static const int64_t MH64[] = {INT64_MIN, INT64_MAX, -1, 0, 1, 2, -2, 0x123456789ABCDEFLL,
                               1LL << 32, -(1LL << 32), 3037000499LL, 3037000500LL, -3037000500LL};
#define NMH32 ((int)(sizeof(MH32) / sizeof(MH32[0])))
#define NMH64 ((int)(sizeof(MH64) / sizeof(MH64[0])))

extern int32_t ird_smulh_i32(int32_t, int32_t), ird_umulh_i32(int32_t, int32_t);
extern int32_t ird_smulhi_i32(int32_t), ird_umulhi_i32(int32_t);
extern int64_t ird_smulh_i64(int64_t, int64_t), ird_umulh_i64(int64_t, int64_t);
extern int64_t ird_smulhi_i64(int64_t), ird_umulhi_i64(int64_t);

static int32_t ref_smulh_i32(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * (int64_t)b) >> 32); }
static int32_t ref_umulh_i32(int32_t a, int32_t b) { return (int32_t)(((uint64_t)(uint32_t)a * (uint32_t)b) >> 32); }
static int64_t ref_smulh_i64(int64_t a, int64_t b) { return (int64_t)(((__int128)a * b) >> 64); }
static int64_t ref_umulh_i64(int64_t a, int64_t b) {
  return (int64_t)(((unsigned __int128)(uint64_t)a * (uint64_t)b) >> 64);
}

static void check_mulh(void) {
  for (int i = 0; i < NMH32; i++) {
    for (int j = 0; j < NMH32; j++) {
      if (ird_smulh_i32(MH32[i], MH32[j]) != ref_smulh_i32(MH32[i], MH32[j])) report("ird_smulh_i32", i, j);
      if (ird_umulh_i32(MH32[i], MH32[j]) != ref_umulh_i32(MH32[i], MH32[j])) report("ird_umulh_i32", i, j);
    }
    if (ird_smulhi_i32(MH32[i]) != ref_smulh_i32(MH32[i], 5)) report("ird_smulhi_i32", i, -1);
    if (ird_umulhi_i32(MH32[i]) != ref_umulh_i32(MH32[i], 5)) report("ird_umulhi_i32", i, -1);
  }
  for (int i = 0; i < NMH64; i++) {
    for (int j = 0; j < NMH64; j++) {
      if (ird_smulh_i64(MH64[i], MH64[j]) != ref_smulh_i64(MH64[i], MH64[j])) report("ird_smulh_i64", i, j);
      if (ird_umulh_i64(MH64[i], MH64[j]) != ref_umulh_i64(MH64[i], MH64[j])) report("ird_umulh_i64", i, j);
    }
    if (ird_smulhi_i64(MH64[i]) != ref_smulh_i64(MH64[i], 5)) report("ird_smulhi_i64", i, -1);
    if (ird_umulhi_i64(MH64[i]) != ref_umulh_i64(MH64[i], 5)) report("ird_umulhi_i64", i, -1);
  }
}

#define OVF_PROTO(op, sn, ty, T) \
  extern int32_t ird_##op##_##sn##_##ty(T, T); \
  extern int32_t ird_##op##i_##sn##_##ty(T);
OVF_PROTO(addo, s, i32, int32_t) OVF_PROTO(addo, u, i32, int32_t)
OVF_PROTO(subo, s, i32, int32_t) OVF_PROTO(subo, u, i32, int32_t)
OVF_PROTO(mulo, s, i32, int32_t) OVF_PROTO(mulo, u, i32, int32_t)
OVF_PROTO(addo, s, i64, int64_t) OVF_PROTO(addo, u, i64, int64_t)
OVF_PROTO(subo, s, i64, int64_t) OVF_PROTO(subo, u, i64, int64_t)
OVF_PROTO(mulo, s, i64, int64_t) OVF_PROTO(mulo, u, i64, int64_t)

// Each signed check uses the value bits as int, each unsigned check the same
// bits as uint; the reference is gcc's own overflow builtin.
#define OVF_CHECK(ty, T, UT, MH, N)                                                  \
  static void check_ovf_##ty(void) {                                                 \
    for (int i = 0; i < N; i++)                                                      \
      for (int j = 0; j < N; j++) {                                                  \
        T a = MH[i], b = MH[j], r;                                                   \
        UT ua = (UT)a, ub = (UT)b, ur;                                               \
        if (ird_addo_s_##ty(a, b) != __builtin_add_overflow(a, b, &r)) report("ird_addo_s_" #ty, i, j); \
        if (ird_addo_u_##ty(a, b) != __builtin_add_overflow(ua, ub, &ur)) report("ird_addo_u_" #ty, i, j); \
        if (ird_subo_s_##ty(a, b) != __builtin_sub_overflow(a, b, &r)) report("ird_subo_s_" #ty, i, j); \
        if (ird_subo_u_##ty(a, b) != __builtin_sub_overflow(ua, ub, &ur)) report("ird_subo_u_" #ty, i, j); \
        if (ird_mulo_s_##ty(a, b) != __builtin_mul_overflow(a, b, &r)) report("ird_mulo_s_" #ty, i, j); \
        if (ird_mulo_u_##ty(a, b) != __builtin_mul_overflow(ua, ub, &ur)) report("ird_mulo_u_" #ty, i, j); \
      }                                                                              \
    for (int i = 0; i < N; i++) {                                                    \
      T a = MH[i], r;                                                                \
      UT ua = (UT)a, ur;                                                             \
      if (ird_addoi_s_##ty(a) != __builtin_add_overflow(a, (T)5, &r)) report("ird_addoi_s_" #ty, i, -1); \
      if (ird_addoi_u_##ty(a) != __builtin_add_overflow(ua, (UT)5, &ur)) report("ird_addoi_u_" #ty, i, -1); \
      if (ird_suboi_s_##ty(a) != __builtin_sub_overflow(a, (T)5, &r)) report("ird_suboi_s_" #ty, i, -1); \
      if (ird_suboi_u_##ty(a) != __builtin_sub_overflow(ua, (UT)5, &ur)) report("ird_suboi_u_" #ty, i, -1); \
      if (ird_muloi_s_##ty(a) != __builtin_mul_overflow(a, (T)5, &r)) report("ird_muloi_s_" #ty, i, -1); \
      if (ird_muloi_u_##ty(a) != __builtin_mul_overflow(ua, (UT)5, &ur)) report("ird_muloi_u_" #ty, i, -1); \
    }                                                                                \
  }
OVF_CHECK(i32, int32_t, uint32_t, MH32, NMH32)
OVF_CHECK(i64, int64_t, uint64_t, MH64, NMH64)

// --- Indexed addresses ------------------------------------------------------
// ibuf[32] is the base, so negative indices reach below it.
static int64_t ibuf[64];
static char *ibase(void) { return (char *)(ibuf + 32); }

extern int64_t ird_idxld1(void *, int64_t), ird_idxld2(void *, int64_t);
extern int64_t ird_idxld4(void *, int64_t), ird_idxld8(void *, int64_t);
extern void ird_idxst1(void *, int64_t, int64_t), ird_idxst2(void *, int64_t, int64_t);
extern void ird_idxst4(void *, int64_t, int64_t), ird_idxst8(void *, int64_t, int64_t);
extern char *ird_idxaddr1(void *, int64_t), *ird_idxaddr2(void *, int64_t);
extern char *ird_idxaddr4(void *, int64_t), *ird_idxaddr8(void *, int64_t);
extern int64_t ird_idxspill1(void *, int64_t), ird_idxspill2(void *, int64_t);
extern int64_t ird_idxspill4(void *, int64_t), ird_idxspill8(void *, int64_t);
extern int64_t ird_idxslot(int64_t, int64_t);
extern int64_t ird_idxsym(int64_t), ird_idxgot(int64_t);
int64_t ird_garr[8] = {3, 14, 25, 36, 47, 58, 69, 80};   // ird_garr[i] = 11*i + 3

static void rd64(char *p, int64_t *out) { memcpy(out, p, 8); }

#define IDX_CHECK(S)                                                                  \
  do {                                                                                \
    for (int64_t i = -16; i <= 16; i++) {                                             \
      int64_t want, got, v = 0x5a5a0000 + i, sp;                                      \
      char *q = ibase() + i * S + 16;                                                 \
      rd64(q, &want);                                                                 \
      if (ird_idxld##S(ibase(), i) != want) report("ird_idxld" #S, (int)i, -1);       \
      ird_idxst##S(ibase(), i, v);                                                    \
      rd64(q, &got);                                                                  \
      if (got != v) report("ird_idxst" #S, (int)i, -1);                               \
      if (ird_idxaddr##S(ibase(), i) != ibase() + i * S + 8) report("ird_idxaddr" #S, (int)i, -1); \
      rd64(ibase() + i * S + 8, &sp);                                                 \
      if (ird_idxspill##S(ibase(), i) != sp + 10) report("ird_idxspill" #S, (int)i, -1); \
    }                                                                                 \
  } while (0)

static void check_index(void) {
  for (int k = 0; k < 64; k++)
    ibuf[k] = k * 3 + 1;
  IDX_CHECK(1);
  IDX_CHECK(2);
  IDX_CHECK(4);
  IDX_CHECK(8);
  for (int64_t i = 0; i < 8; i++) {
    int64_t v = i * 1000 + 3;
    if (ird_idxslot(i, v) != v) report("ird_idxslot", (int)i, -1);
    if (ird_idxsym(i) != i * 100 + 7) report("ird_idxsym", (int)i, -1);
    if (ird_idxgot(i) != ird_garr[i]) report("ird_idxgot", (int)i, -1);
  }
}


// --- Aggregates by value: gcc side (see build_aggr in test_ir_emit_x86_64.c) --
// The shapes below must match ASHAPES there. Each struct is filled from a
// byte pattern, so a wrong byte or register shows as a mismatch.
#include <stdarg.h>
#include <stdlib.h>

static int drv_ag_bad;

static void pat_fill(void *p, size_t n, long seed) {
  unsigned char *q = p;
  for (size_t i = 0; i < n; i++)
    q[i] = (unsigned char)(seed * 37 + (long)i * 11 + 1);
}

static int pat_eq(const void *p, size_t n, long seed) {
  const unsigned char *q = p;
  for (size_t i = 0; i < n; i++)
    if (q[i] != (unsigned char)(seed * 37 + (long)i * 11 + 1))
      return 0;
  return 1;
}

static void agg_expect(const char *what, const void *p, size_t n, long seed) {
  if (!pat_eq(p, n, seed)) {
    fprintf(stderr, "FAIL %s (seed %ld)\n", what, seed);
    failures++;
  }
}

#define AGG_TYPES(K, T) \
  static T agg_gen_##K(long seed) { T s; pat_fill(&s, sizeof s, seed); return s; } \
  T drv_ag_make_##K(long seed) { return agg_gen_##K(seed); }                        \
  int drv_ag_check_##K(long a, T x, double d, T y, long b, long c, long e, long f, \
                       long g, T z, double h) {                                    \
    int bad = 0;                                                                   \
    bad |= (a != 1000) << 0;                                                       \
    bad |= !pat_eq(&x, sizeof x, 1) << 1;                                          \
    bad |= (d != 2.5) << 2;                                                        \
    bad |= !pat_eq(&y, sizeof y, 2) << 3;                                          \
    bad |= (b != 11) << 4;                                                         \
    bad |= (c != 12) << 5;                                                         \
    bad |= (e != 13) << 6;                                                         \
    bad |= (f != 14) << 7;                                                         \
    bad |= (g != 15) << 8;                                                         \
    bad |= !pat_eq(&z, sizeof z, 3) << 9;                                          \
    bad |= (h != 7.25) << 10;                                                      \
    if (bad) {                                                                     \
      fprintf(stderr, "FAIL drv_ag_check_" #K " mask %x\n", bad);                 \
      drv_ag_bad++;                                                                \
    }                                                                              \
    return bad;                                                                    \
  }                                                                                \
  int drv_ag_vcheck_##K(int n, ...) {                                              \
    va_list ap;                                                                    \
    va_start(ap, n);                                                               \
    T v = va_arg(ap, T);                                                           \
    double d = va_arg(ap, double);                                                 \
    va_end(ap);                                                                    \
    int bad = (n != 2) || !pat_eq(&v, sizeof v, 9) || (d != 1.5);                  \
    if (bad) {                                                                     \
      fprintf(stderr, "FAIL drv_ag_vcheck_" #K "\n");                              \
      drv_ag_bad++;                                                                \
    }                                                                              \
    return bad;                                                                    \
  }                                                                                \
  T ird_ag_pass_##K(long, T, double, T, long, long, long, long, long, T, double);   \
  T ird_ag_make_##K(long);                                                         \
  int ird_ag_vpass_##K(T);                                                         \
  T ird_ag_leaf_##K(long, T, double);                                              \
  static void agg_check_##K(void) {                                                \
    T r = ird_ag_pass_##K(1000, agg_gen_##K(1), 2.5, agg_gen_##K(2), 11, 12, 13,   \
                          14, 15, agg_gen_##K(3), 7.25);                           \
    agg_expect("ird_ag_pass_" #K " result", &r, sizeof r, 1);                      \
    if (drv_ag_check_##K(1000, agg_gen_##K(1), 2.5, agg_gen_##K(2), 11, 12, 13,    \
                         14, 15, agg_gen_##K(3), 7.25))                            \
      failures++;                                                                  \
    r = ird_ag_make_##K(5);                                                        \
    agg_expect("ird_ag_make_" #K, &r, sizeof r, 5);                                \
    if (ird_ag_vpass_##K(agg_gen_##K(9)) != 0) {                                   \
      fprintf(stderr, "FAIL ird_ag_vpass_" #K "\n");                               \
      failures++;                                                                  \
    }                                                                              \
    r = ird_ag_leaf_##K(77, agg_gen_##K(4), 1.0);                                  \
    agg_expect("ird_ag_leaf_" #K, &r, sizeof r, 4);                                \
  }

typedef struct { unsigned char c[1]; } S_s1;
typedef struct { unsigned char c[3]; } S_s3;
typedef struct { unsigned char c[5]; } S_s5;
typedef struct { unsigned short h[3]; } S_s6;
typedef struct { unsigned char c[7]; } S_s7;
typedef struct { long l; } S_s8l;
typedef struct { double d; } S_s8d;
typedef struct { float a, b, c; } S_s12f;
typedef struct { long a, b; } S_s16ll;
typedef struct { long l; double d; } S_s16ld;
typedef struct { double d; long l; } S_s16dl;
typedef struct { float f; int i; double d; } S_s16fid;
typedef struct { float a, b, c, d; } S_s16ff;
typedef struct { int a[5]; } S_s20;
typedef struct { double d[3]; } S_s24d;

AGG_TYPES(s1, S_s1)
AGG_TYPES(s3, S_s3)
AGG_TYPES(s5, S_s5)
AGG_TYPES(s6, S_s6)
AGG_TYPES(s7, S_s7)
AGG_TYPES(s8l, S_s8l)
AGG_TYPES(s8d, S_s8d)
AGG_TYPES(s12f, S_s12f)
AGG_TYPES(s16ll, S_s16ll)
AGG_TYPES(s16ld, S_s16ld)
AGG_TYPES(s16dl, S_s16dl)
AGG_TYPES(s16fid, S_s16fid)
AGG_TYPES(s16ff, S_s16ff)
AGG_TYPES(s20, S_s20)
AGG_TYPES(s24d, S_s24d)

static void check_aggregates(void) {
  agg_check_s1();
  agg_check_s3();
  agg_check_s5();
  agg_check_s6();
  agg_check_s7();
  agg_check_s8l();
  agg_check_s8d();
  agg_check_s12f();
  agg_check_s16ll();
  agg_check_s16ld();
  agg_check_s16dl();
  agg_check_s16fid();
  agg_check_s16ff();
  agg_check_s20();
  agg_check_s24d();
  if (drv_ag_bad) {
    fprintf(stderr, "%d aggregate vcheck/check failure(s)\n", drv_ag_bad);
    failures += drv_ag_bad;
  }
}
// --- 128-bit vectors (IRT_V128) ---------------------------------------------
// Functions come from test_ir_emit_x86_64.c (build_vec), in four variants _v0.._v3
// that differ in which vector and integer values are spilled (see there).

int64_t ird_vgarr[8];  // stored by the GOT copy form (ird_vcp_gstore)

#define NVAR_D 4
#define DECL4(ret, n, args)                                   \
  extern ret n##_v0 args; extern ret n##_v1 args;             \
  extern ret n##_v2 args; extern ret n##_v3 args;
#define ROW4(n) {n##_v0, n##_v1, n##_v2, n##_v3}

typedef void (*vbin_fn)(const void *, const void *, void *);
enum { VO_ADD, VO_SUB, VO_AND, VO_OR, VO_XOR, VO_MUL, VO_SHL, VO_SHR, VO_SAR, VO_FADD, VO_FSUB, VO_FMUL, VO_FDIV };
enum { VL_I32, VL_I64, VL_F32, VL_F64 };

// name, operation, lane type, shift count (shifts only)
#define VB_LIST(X)                                                                            \
  X(ird_vb_add_i32, VO_ADD, VL_I32, 0) X(ird_vb_sub_i32, VO_SUB, VL_I32, 0)                   \
  X(ird_vb_and_i32, VO_AND, VL_I32, 0) X(ird_vb_or_i32, VO_OR, VL_I32, 0)                     \
  X(ird_vb_xor_i32, VO_XOR, VL_I32, 0) X(ird_vb_mul_i32, VO_MUL, VL_I32, 0)                   \
  X(ird_vb_add_i64, VO_ADD, VL_I64, 0) X(ird_vb_sub_i64, VO_SUB, VL_I64, 0)                   \
  X(ird_vb_and_i64, VO_AND, VL_I64, 0) X(ird_vb_or_i64, VO_OR, VL_I64, 0)                     \
  X(ird_vb_xor_i64, VO_XOR, VL_I64, 0)                                                         \
  X(ird_vb_shl_i32_c0, VO_SHL, VL_I32, 0) X(ird_vb_shl_i32_c1, VO_SHL, VL_I32, 1)             \
  X(ird_vb_shl_i32_c5, VO_SHL, VL_I32, 5) X(ird_vb_shl_i32_c31, VO_SHL, VL_I32, 31)           \
  X(ird_vb_shr_i32_c0, VO_SHR, VL_I32, 0) X(ird_vb_shr_i32_c1, VO_SHR, VL_I32, 1)             \
  X(ird_vb_shr_i32_c5, VO_SHR, VL_I32, 5) X(ird_vb_shr_i32_c31, VO_SHR, VL_I32, 31)           \
  X(ird_vb_sar_i32_c0, VO_SAR, VL_I32, 0) X(ird_vb_sar_i32_c1, VO_SAR, VL_I32, 1)             \
  X(ird_vb_sar_i32_c5, VO_SAR, VL_I32, 5) X(ird_vb_sar_i32_c31, VO_SAR, VL_I32, 31)           \
  X(ird_vb_shl_i64_c0, VO_SHL, VL_I64, 0) X(ird_vb_shl_i64_c1, VO_SHL, VL_I64, 1)             \
  X(ird_vb_shl_i64_c5, VO_SHL, VL_I64, 5) X(ird_vb_shl_i64_c32, VO_SHL, VL_I64, 32)           \
  X(ird_vb_shl_i64_c63, VO_SHL, VL_I64, 63)                                                    \
  X(ird_vb_shr_i64_c0, VO_SHR, VL_I64, 0) X(ird_vb_shr_i64_c1, VO_SHR, VL_I64, 1)             \
  X(ird_vb_shr_i64_c5, VO_SHR, VL_I64, 5) X(ird_vb_shr_i64_c32, VO_SHR, VL_I64, 32)           \
  X(ird_vb_shr_i64_c63, VO_SHR, VL_I64, 63)                                                    \
  X(ird_vb_sar_i64_c0, VO_SAR, VL_I64, 0) X(ird_vb_sar_i64_c1, VO_SAR, VL_I64, 1)             \
  X(ird_vb_sar_i64_c5, VO_SAR, VL_I64, 5) X(ird_vb_sar_i64_c32, VO_SAR, VL_I64, 32)           \
  X(ird_vb_sar_i64_c63, VO_SAR, VL_I64, 63)                                                    \
  X(ird_vb_fadd_f32, VO_FADD, VL_F32, 0) X(ird_vb_fsub_f32, VO_FSUB, VL_F32, 0)               \
  X(ird_vb_fmul_f32, VO_FMUL, VL_F32, 0) X(ird_vb_fdiv_f32, VO_FDIV, VL_F32, 0)               \
  X(ird_vb_fadd_f64, VO_FADD, VL_F64, 0) X(ird_vb_fsub_f64, VO_FSUB, VL_F64, 0)               \
  X(ird_vb_fmul_f64, VO_FMUL, VL_F64, 0) X(ird_vb_fdiv_f64, VO_FDIV, VL_F64, 0)

#define VB_DECL(n, op, lane, cnt) DECL4(void, n, (const void *, const void *, void *))
VB_LIST(VB_DECL)

typedef struct { const char *nm; vbin_fn f[NVAR_D]; int op, lane, cnt; } VbCase;
#define VB_TAB(n, op, lane, cnt) {#n, ROW4(n), op, lane, cnt},
static const VbCase VB_CASES[] = {VB_LIST(VB_TAB)};

DECL4(void, ird_vs_i32, (int32_t, void *))
DECL4(void, ird_vs_i64, (int64_t, void *))
DECL4(void, ird_vs_f32, (float, void *))
DECL4(void, ird_vs_f64, (double, void *))
DECL4(void, ird_vsi_i32, (void *))
DECL4(void, ird_vsi_i64, (void *))

DECL4(int32_t, ird_ve_i32_k0, (const void *))
DECL4(int32_t, ird_ve_i32_k1, (const void *))
DECL4(int32_t, ird_ve_i32_k2, (const void *))
DECL4(int32_t, ird_ve_i32_k3, (const void *))
DECL4(float, ird_ve_f32_k0, (const void *))
DECL4(float, ird_ve_f32_k1, (const void *))
DECL4(float, ird_ve_f32_k2, (const void *))
DECL4(float, ird_ve_f32_k3, (const void *))
DECL4(int64_t, ird_ve_i64_k0, (const void *))
DECL4(int64_t, ird_ve_i64_k1, (const void *))
DECL4(double, ird_ve_f64_k0, (const void *))
DECL4(double, ird_ve_f64_k1, (const void *))

DECL4(void, ird_vcp_plain, (const void *, void *))
DECL4(void, ird_vcp_off, (const void *, void *))
DECL4(void, ird_vcp_idx, (const void *, int64_t, void *))
DECL4(void, ird_vcp_slot, (const void *, void *))
DECL4(void, ird_vcp_slotidx, (const void *, int64_t, void *))
DECL4(void, ird_vcp_sym, (const void *, void *))
DECL4(void, ird_vcp_symidx, (const void *, int64_t, void *))
DECL4(void, ird_vcp_gsymidx, (const void *, int64_t, void *))
DECL4(void, ird_vcp_gstore, (const void *, void *))
DECL4(void, ird_vcp_spbase, (const void *, void *))

// --- sample lanes and C reference -------------------------------------------

static const int32_t S32[] = {0, 1, -1, INT32_MIN, INT32_MAX, 0x7fff0000, 12345, -98765, 31, -2};
static const int64_t S64[] = {0, 1, -1, INT64_MIN, INT64_MAX, 0x7fffffff00000000LL,
                              123456789012LL, -98765432109LL, 63, -2};
static const float SF32[] = {0.0f, -0.0f, 1.5f, -2.25f, NAN, INFINITY, -INFINITY, 1e30f, 0.1f, -7.0f};
static const double SF64[] = {0.0, -0.0, 1.5, -2.25, NAN, INFINITY, -INFINITY, 1e300, 0.1, -7.0};
#define NS 10

static int lanes_of(int lane) { return lane == VL_I32 || lane == VL_F32 ? 4 : 2; }
static int width_of(int lane) { return 16 / lanes_of(lane); }

// Fills A and B for test t: lane 0 walks every pair of samples over t = 0..99.
static void fill_in(int lane, int t, unsigned char *A, unsigned char *B) {
  int n = lanes_of(lane);
  for (int i = 0; i < n; i++) {
    int ia = (t / NS + i) % NS, ib = (t % NS + 3 * i) % NS;
    switch (lane) {
    case VL_I32: memcpy(A + 4 * i, &S32[ia], 4); memcpy(B + 4 * i, &S32[ib], 4); break;
    case VL_I64: memcpy(A + 8 * i, &S64[ia], 8); memcpy(B + 8 * i, &S64[ib], 8); break;
    case VL_F32: memcpy(A + 4 * i, &SF32[ia], 4); memcpy(B + 4 * i, &SF32[ib], 4); break;
    case VL_F64: memcpy(A + 8 * i, &SF64[ia], 8); memcpy(B + 8 * i, &SF64[ib], 8); break;
    }
  }
}

static int32_t rv_i32(int op, int32_t x, int32_t y, int c) {
  uint32_t ux = (uint32_t)x, uy = (uint32_t)y;
  switch (op) {
  case VO_ADD: return (int32_t)(ux + uy);
  case VO_SUB: return (int32_t)(ux - uy);
  case VO_AND: return x & y;
  case VO_OR: return x | y;
  case VO_XOR: return x ^ y;
  case VO_MUL: return (int32_t)(ux * uy);
  case VO_SHL: return (int32_t)(ux << c);
  case VO_SHR: return (int32_t)(ux >> c);
  case VO_SAR: return x >> c;
  }
  return 0;
}

static int64_t rv_i64(int op, int64_t x, int64_t y, int c) {
  uint64_t ux = (uint64_t)x, uy = (uint64_t)y;
  switch (op) {
  case VO_ADD: return (int64_t)(ux + uy);
  case VO_SUB: return (int64_t)(ux - uy);
  case VO_AND: return x & y;
  case VO_OR: return x | y;
  case VO_XOR: return x ^ y;
  case VO_SHL: return (int64_t)(ux << c);
  case VO_SHR: return (int64_t)(ux >> c);
  case VO_SAR: return x >> c;
  }
  return 0;
}

static float rv_f32(int op, float x, float y) {
  switch (op) {
  case VO_FADD: return x + y;
  case VO_FSUB: return x - y;
  case VO_FMUL: return x * y;
  case VO_FDIV: return x / y;
  }
  return 0;
}

static double rv_f64(int op, double x, double y) {
  switch (op) {
  case VO_FADD: return x + y;
  case VO_FSUB: return x - y;
  case VO_FMUL: return x * y;
  case VO_FDIV: return x / y;
  }
  return 0;
}

static void vb_ref(const VbCase *c, const unsigned char *a, const unsigned char *b, unsigned char *o) {
  for (int i = 0; i < lanes_of(c->lane); i++) {
    int w = width_of(c->lane);
    const unsigned char *pa = a + i * w, *pb = b + i * w;
    unsigned char *po = o + i * w;
    switch (c->lane) {
    case VL_I32: {
      int32_t x, y, r;
      memcpy(&x, pa, 4);
      memcpy(&y, pb, 4);
      r = rv_i32(c->op, x, y, c->cnt);
      memcpy(po, &r, 4);
      break;
    }
    case VL_I64: {
      int64_t x, y, r;
      memcpy(&x, pa, 8);
      memcpy(&y, pb, 8);
      r = rv_i64(c->op, x, y, c->cnt);
      memcpy(po, &r, 8);
      break;
    }
    case VL_F32: {
      float x, y, r;
      memcpy(&x, pa, 4);
      memcpy(&y, pb, 4);
      r = rv_f32(c->op, x, y);
      memcpy(po, &r, 4);
      break;
    }
    case VL_F64: {
      double x, y, r;
      memcpy(&x, pa, 8);
      memcpy(&y, pb, 8);
      r = rv_f64(c->op, x, y);
      memcpy(po, &r, 8);
      break;
    }
    }
  }
}

// Lanes compare bit for bit, except that any two NaNs are equal.
static int lane_eq(int lane, const unsigned char *p, const unsigned char *q) {
  if (lane == VL_F32) {
    float x, y;
    memcpy(&x, p, 4);
    memcpy(&y, q, 4);
    if (isnan(x) && isnan(y))
      return 1;
  } else if (lane == VL_F64) {
    double x, y;
    memcpy(&x, p, 8);
    memcpy(&y, q, 8);
    if (isnan(x) && isnan(y))
      return 1;
  }
  return memcmp(p, q, width_of(lane)) == 0;
}

static int vec_eq(int lane, const unsigned char *got, const unsigned char *want) {
  for (int i = 0; i < lanes_of(lane); i++)
    if (!lane_eq(lane, got + i * width_of(lane), want + i * width_of(lane)))
      return 0;
  return 1;
}

// buf[off..off+n) must equal want; every other byte of buf must still be the sentinel.
static void check_region(const char *nm, int t, int v, const unsigned char *buf, int len, int off,
                         const unsigned char *want, int n) {
  for (int i = 0; i < len; i++) {
    unsigned char e = (i >= off && i < off + n) ? want[i - off] : 0xA5;
    if (buf[i] != e) {
      char tag[128];
      snprintf(tag, sizeof tag, "%s_v%d byte %d", nm, v, i);
      report(tag, t, 0);
      return;
    }
  }
}

static void check_vbin(void) {
  for (size_t c = 0; c < sizeof VB_CASES / sizeof VB_CASES[0]; c++) {
    const VbCase *k = &VB_CASES[c];
    for (int t = 0; t < NS * NS; t++) {
      unsigned char A[16], B[16], W[16];
      fill_in(k->lane, t, A, B);
      vb_ref(k, A, B, W);
      unsigned char abuf[64] = {0}, bbuf[64] = {0};
      memcpy(abuf + 1, A, 16); // unaligned inputs
      memcpy(bbuf + 7, B, 16);
      for (int v = 0; v < NVAR_D; v++) {
        unsigned char ob[64];
        memset(ob, 0xA5, sizeof ob);
        k->f[v](abuf + 1, bbuf + 7, ob + 3); // unaligned output
        check_region(k->nm, t, v, ob, sizeof ob, 3, W, 16);
      }
    }
  }
}

static void check_vsplat(void) {
  static void (*const VS32[NVAR_D])(int32_t, void *) = ROW4(ird_vs_i32);
  static void (*const VS64[NVAR_D])(int64_t, void *) = ROW4(ird_vs_i64);
  static void (*const VSF32[NVAR_D])(float, void *) = ROW4(ird_vs_f32);
  static void (*const VSF64[NVAR_D])(double, void *) = ROW4(ird_vs_f64);
  static void (*const VSI32[NVAR_D])(void *) = ROW4(ird_vsi_i32);
  static void (*const VSI64[NVAR_D])(void *) = ROW4(ird_vsi_i64);
  for (int v = 0; v < NVAR_D; v++) {
    unsigned char ob[64], want[16];
    for (int i = 0; i < NS; i++) {
      // i32: every lane is the scalar, including INT_MIN and -1
      int32_t x32 = S32[i];
      for (int l = 0; l < 4; l++) memcpy(want + 4 * l, &x32, 4);
      memset(ob, 0xA5, sizeof ob);
      VS32[v](x32, ob + 3);
      check_region("ird_vs_i32", i, v, ob, sizeof ob, 3, want, 16);
      // i64
      int64_t x64 = S64[i];
      for (int l = 0; l < 2; l++) memcpy(want + 8 * l, &x64, 8);
      memset(ob, 0xA5, sizeof ob);
      VS64[v](x64, ob + 3);
      check_region("ird_vs_i64", i, v, ob, sizeof ob, 3, want, 16);
      // f32: -0.0 and NaN lanes
      float xf = SF32[i];
      for (int l = 0; l < 4; l++) memcpy(want + 4 * l, &xf, 4);
      memset(ob, 0xA5, sizeof ob);
      VSF32[v](xf, ob + 3);
      if (!vec_eq(VL_F32, ob + 3, want)) report("ird_vs_f32", i, v);
      // f64
      double xd = SF64[i];
      for (int l = 0; l < 2; l++) memcpy(want + 8 * l, &xd, 8);
      memset(ob, 0xA5, sizeof ob);
      VSF64[v](xd, ob + 3);
      if (!vec_eq(VL_F64, ob + 3, want)) report("ird_vs_f64", i, v);
    }
    // immediates
    int32_t i32 = -2;
    for (int l = 0; l < 4; l++) memcpy(want + 4 * l, &i32, 4);
    memset(ob, 0xA5, sizeof ob);
    VSI32[v](ob + 3);
    check_region("ird_vsi_i32", 0, v, ob, sizeof ob, 3, want, 16);
    int64_t i64 = -3000000000LL;
    for (int l = 0; l < 2; l++) memcpy(want + 8 * l, &i64, 8);
    memset(ob, 0xA5, sizeof ob);
    VSI64[v](ob + 3);
    check_region("ird_vsi_i64", 0, v, ob, sizeof ob, 3, want, 16);
  }
}

// Extract: one function per (lane type, lane); result must be the lane's value.
static void check_vext(void) {
  static int32_t (*const E32[4][NVAR_D])(const void *) = {
    ROW4(ird_ve_i32_k0), ROW4(ird_ve_i32_k1), ROW4(ird_ve_i32_k2), ROW4(ird_ve_i32_k3)};
  static float (*const EF32[4][NVAR_D])(const void *) = {
    ROW4(ird_ve_f32_k0), ROW4(ird_ve_f32_k1), ROW4(ird_ve_f32_k2), ROW4(ird_ve_f32_k3)};
  static int64_t (*const E64[2][NVAR_D])(const void *) = {ROW4(ird_ve_i64_k0), ROW4(ird_ve_i64_k1)};
  static double (*const EF64[2][NVAR_D])(const void *) = {ROW4(ird_ve_f64_k0), ROW4(ird_ve_f64_k1)};
  for (int t = 0; t < NS * NS; t++) {
    unsigned char A[16], B[16];
    fill_in(VL_I32, t, A, B);
    for (int k = 0; k < 4; k++)
      for (int v = 0; v < NVAR_D; v++) {
        int32_t want, got = E32[k][v](A);
        memcpy(&want, A + 4 * k, 4);
        if (got != want) report("ird_ve_i32", t, k * 10 + v);
      }
    fill_in(VL_F32, t, A, B);
    for (int k = 0; k < 4; k++)
      for (int v = 0; v < NVAR_D; v++) {
        unsigned char gotb[4], wantb[4];
        float got = EF32[k][v](A);
        memcpy(gotb, &got, 4);
        memcpy(wantb, A + 4 * k, 4);
        if (!lane_eq(VL_F32, gotb, wantb)) report("ird_ve_f32", t, k * 10 + v);
      }
    fill_in(VL_I64, t, A, B);
    for (int k = 0; k < 2; k++)
      for (int v = 0; v < NVAR_D; v++) {
        int64_t want, got = E64[k][v](A);
        memcpy(&want, A + 8 * k, 8);
        if (got != want) report("ird_ve_i64", t, k * 10 + v);
      }
    fill_in(VL_F64, t, A, B);
    for (int k = 0; k < 2; k++)
      for (int v = 0; v < NVAR_D; v++) {
        unsigned char gotb[8], wantb[8];
        double got = EF64[k][v](A);
        memcpy(gotb, &got, 8);
        memcpy(wantb, A + 8 * k, 8);
        if (!lane_eq(VL_F64, gotb, wantb)) report("ird_ve_f64", t, k * 10 + v);
      }
  }
}

// Copy forms. Expected bytes: see the comments in test_ir_emit_x86_64.c.
static void check_vcopy(void) {
  static void (*const PL[NVAR_D])(const void *, void *) = ROW4(ird_vcp_plain);
  static void (*const OF[NVAR_D])(const void *, void *) = ROW4(ird_vcp_off);
  static void (*const SL[NVAR_D])(const void *, void *) = ROW4(ird_vcp_slot);
  static void (*const SY[NVAR_D])(const void *, void *) = ROW4(ird_vcp_sym);
  static void (*const SP[NVAR_D])(const void *, void *) = ROW4(ird_vcp_spbase);
  static void (*const GS[NVAR_D])(const void *, void *) = ROW4(ird_vcp_gstore);
  static void (*const IX[NVAR_D])(const void *, int64_t, void *) = ROW4(ird_vcp_idx);
  static void (*const SI[NVAR_D])(const void *, int64_t, void *) = ROW4(ird_vcp_slotidx);
  static void (*const SYI[NVAR_D])(const void *, int64_t, void *) = ROW4(ird_vcp_symidx);
  static void (*const GSI[NVAR_D])(const void *, int64_t, void *) = ROW4(ird_vcp_gsymidx);

  unsigned char src[64], sarr[64], want[16];
  for (int i = 0; i < 64; i++)
    src[i] = (unsigned char)(i * 7 + 3);
  for (int k = 0; k < 8; k++) {
    uint64_t x = (uint64_t)(k * 100 + 7); // ird_sarr in the object: u64 i*100+7
    memcpy(sarr + 8 * k, &x, 8);
  }
  unsigned char ob[64];
  for (int v = 0; v < NVAR_D; v++) {
    memset(ob, 0xA5, sizeof ob); PL[v](src, ob);
    check_region("ird_vcp_plain", 0, v, ob, 64, 0, src, 16);
    memset(ob, 0xA5, sizeof ob); OF[v](src, ob);
    check_region("ird_vcp_off", 0, v, ob, 64, 5, src + 3, 16);
    memset(ob, 0xA5, sizeof ob); SL[v](src, ob);
    check_region("ird_vcp_slot", 0, v, ob, 64, 0, src, 16);
    memset(ob, 0xA5, sizeof ob); SY[v](src, ob);
    check_region("ird_vcp_sym", 0, v, ob, 64, 0, src, 16);
    memset(ob, 0xA5, sizeof ob); SP[v](src, ob);
    check_region("ird_vcp_spbase", 0, v, ob, 64, 0, src, 16);
    memset(ob, 0xA5, sizeof ob); GS[v](src, ob);
    check_region("ird_vcp_gstore", 0, v, ob, 64, 0, src, 16);
    memcpy(want, src, 16);
    if (memcmp((unsigned char *)ird_vgarr + 16, want, 16) != 0)
      report("ird_vcp_gstore (global)", 0, v);
    for (int i = 0; i < 3; i++) {
      memset(ob, 0xA5, sizeof ob); IX[v](src, i, ob);
      check_region("ird_vcp_idx", i, v, ob, 64, 8 * i, src + i + 1, 16);
    }
    for (int i = 0; i < 2; i++) {
      memset(ob, 0xA5, sizeof ob); SI[v](src, i, ob);
      check_region("ird_vcp_slotidx", i, v, ob, 64, 0, src, 16);
    }
    for (int i = 0; i < 3; i++) {
      memset(ob, 0xA5, sizeof ob); SYI[v](src, i, ob);
      check_region("ird_vcp_symidx", i, v, ob, 64, 0, sarr + 8 + i, 16);
      memset(ob, 0xA5, sizeof ob); GSI[v](src, i, ob);
      check_region("ird_vcp_gsymidx", i, v, ob, 64, 0, (const unsigned char *)ird_garr + 8 + i, 16);
    }
  }
}

static void check_vectors(void) {
  check_vbin();
  check_vsplat();
  check_vext();
  check_vcopy();
}

int main(void) {
  check_vectors();
  check_bitops();
  check_mulh();
  check_ovf_i32();
  check_ovf_i64();
  check_index();
  CHECK_INT_OP(add, 5);
  CHECK_INT_OP(sub, 5);
  CHECK_INT_OP(mul, 5);
  CHECK_INT_OP(sdiv, 5);
  CHECK_INT_OP(udiv, 5);
  CHECK_INT_OP(srem, 5);
  CHECK_INT_OP(urem, 5);
  CHECK_INT_OP(band, 5);
  CHECK_INT_OP(bor, 5);
  CHECK_INT_OP(bxor, 5);
  CHECK_INT_OP(shl, 3);
  CHECK_INT_OP(sar, 3);
  CHECK_INT_OP(shr, 3);

  // Destination in the second operand's register (two-address hazard).
  chk2_i32("ird_sub_share_i32", ird_sub_share_i32, ref_sub_i32);
  chk2_i64("ird_sub_share_i64", ird_sub_share_i64, ref_sub_i64);
  chk2_i32("ird_shl_share_i32", ird_shl_share_i32, ref_shl_i32);
  chk2_i64("ird_shl_share_i64", ird_shl_share_i64, ref_shl_i64);
  chk2_f64("ird_fsub_share_f64", ird_fsub_share_f64, ref_fsub_f64);
  chk2_f32("ird_fdiv_share_f32", ird_fdiv_share_f32, ref_fdiv_f32);

  chk2_f32("ird_fadd_f32", ird_fadd_f32, ref_fadd_f32);
  chk2_f32("ird_fsub_f32", ird_fsub_f32, ref_fsub_f32);
  chk2_f32("ird_fmul_f32", ird_fmul_f32, ref_fmul_f32);
  chk2_f32("ird_fdiv_f32", ird_fdiv_f32, ref_fdiv_f32);
  chk2_f64("ird_fadd_f64", ird_fadd_f64, ref_fadd_f64);
  chk2_f64("ird_fsub_f64", ird_fsub_f64, ref_fsub_f64);
  chk2_f64("ird_fmul_f64", ird_fmul_f64, ref_fmul_f64);
  chk2_f64("ird_fdiv_f64", ird_fdiv_f64, ref_fdiv_f64);

  for (int i = 0; i < N(A32); i++) {
    if (ird_neg_i32(A32[i]) != ref_neg32(A32[i])) report("ird_neg_i32", i, -1);
    if (ird_not_i32(A32[i]) != ref_not32(A32[i])) report("ird_not_i32", i, -1);
  }
  for (int i = 0; i < N(A64); i++) {
    if (ird_neg_i64(A64[i]) != ref_neg64(A64[i])) report("ird_neg_i64", i, -1);
    if (ird_not_i64(A64[i]) != ref_not64(A64[i])) report("ird_not_i64", i, -1);
  }
  chk1_f32u("ird_fneg_f32", ird_fneg_f32, ref_fneg_f32);
  chk1_f64u("ird_fneg_f64", ird_fneg_f64, ref_fneg_f64);

  CMP_CHECK(eq, i32, chk2_c32) CMP_CHECK(ne, i32, chk2_c32) CMP_CHECK(slt, i32, chk2_c32)
  CMP_CHECK(sle, i32, chk2_c32) CMP_CHECK(sgt, i32, chk2_c32) CMP_CHECK(sge, i32, chk2_c32)
  CMP_CHECK(ult, i32, chk2_c32) CMP_CHECK(ule, i32, chk2_c32) CMP_CHECK(ugt, i32, chk2_c32)
  CMP_CHECK(uge, i32, chk2_c32)
  CMP_CHECK(eq, i64, chk2_c64) CMP_CHECK(ne, i64, chk2_c64) CMP_CHECK(slt, i64, chk2_c64)
  CMP_CHECK(sle, i64, chk2_c64) CMP_CHECK(sgt, i64, chk2_c64) CMP_CHECK(sge, i64, chk2_c64)
  CMP_CHECK(ult, i64, chk2_c64) CMP_CHECK(ule, i64, chk2_c64) CMP_CHECK(ugt, i64, chk2_c64)
  CMP_CHECK(uge, i64, chk2_c64)
  CMP_CHECK(feq, f32, chk2_cf32) CMP_CHECK(fne, f32, chk2_cf32) CMP_CHECK(flt, f32, chk2_cf32)
  CMP_CHECK(fle, f32, chk2_cf32) CMP_CHECK(fgt, f32, chk2_cf32) CMP_CHECK(fge, f32, chk2_cf32)
  CMP_CHECK(feq, f64, chk2_cf64) CMP_CHECK(fne, f64, chk2_cf64) CMP_CHECK(flt, f64, chk2_cf64)
  CMP_CHECK(fle, f64, chk2_cf64) CMP_CHECK(fgt, f64, chk2_cf64) CMP_CHECK(fge, f64, chk2_cf64)

  for (int i = 0; i < N(A32); i++) {
    int want = A32[i] != 0;
    if (ird_brnz_i32_f(A32[i]) != want) report("ird_brnz_i32_f", i, -1);
    if (ird_brnz_i32_r(A32[i]) != want) report("ird_brnz_i32_r", i, -1);
  }
  for (int i = 0; i < N(A64); i++) {
    int want = A64[i] != 0;
    if (ird_brnz_i64_f(A64[i]) != want) report("ird_brnz_i64_f", i, -1);
    if (ird_brnz_i64_r(A64[i]) != want) report("ird_brnz_i64_r", i, -1);
  }

  check_conversions();
  check_memory();
  check_calls_and_pressure();
  check_aggregates();

  if (failures) {
    fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
  }
  printf("driver: all checks passed\n");
  return 0;
}
