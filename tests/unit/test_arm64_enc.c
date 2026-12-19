// test_arm64_enc.c - checks the aarch64 instruction encoder in codegen_arm64.c.
//
// Every test case is an encoder call plus the assembly text of the same
// instruction. The cases are written to a .s file, assembled with
// aarch64-linux-gnu-as, and the resulting .text bytes are compared word by
// word with what the encoder produced. Also checks mov_imm() by simulating
// its movz/movk/movn sequence, and branch fixups against an assembled
// program that uses labels.
//
// Build and run (from the repository root):
//   cc -std=c11 -Wall -Wno-switch -Isrc -o /tmp/test_arm64_enc tests/unit/test_arm64_enc.c tests/unit/cg_stubs_arm64.c src/util.c src/obj.c src/target.c src/codegen_common.c
//   /tmp/test_arm64_enc [scratch-dir]

#include "../../src/codegen_arm64.c"

#include <sys/stat.h>

#define MAX_CASES 2000

typedef struct {
  A64 word;
  char text[96];
} Case;

static Case cases[MAX_CASES];
static int ncases;
static int failures;

static void ck(A64 word, const char *text) {
  if (ncases >= MAX_CASES)
    error("too many test cases");
  cases[ncases].word = word;
  snprintf(cases[ncases].text, sizeof(cases[ncases].text), "%s", text);
  ncases++;
}

static void ckf(A64 word, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void ckf(A64 word, const char *fmt, ...) {
  char buf[96];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  ck(word, buf);
}

static void add_move_wide_and_arith(void) {
  ck(a64_movz(true, 0, 0x1234, 0), "movz x0, #0x1234");
  ck(a64_movz(true, 30, 0xFFFF, 3), "movz x30, #0xffff, lsl #48");
  ck(a64_movk(true, 8, 0xABCD, 1), "movk x8, #0xabcd, lsl #16");
  ck(a64_movn(true, 15, 0x00FF, 2), "movn x15, #0xff, lsl #32");
  ck(a64_movz(false, 5, 7, 1), "movz w5, #0x7, lsl #16");
  ck(a64_movk(false, 29, 0x8000, 0), "movk w29, #0x8000");

  ck(a64_addsub_imm(true, false, false, 0, 1, 42, false), "add x0, x1, #42");
  ck(a64_addsub_imm(true, false, false, SP, SP, 16, false), "add sp, sp, #16");
  ck(a64_addsub_imm(true, true, false, 2, 29, 4095, true), "sub x2, x29, #4095, lsl #12");
  ck(a64_addsub_imm(false, false, true, 30, 8, 1, false), "adds w30, w8, #1");
  ck(a64_addsub_imm(true, true, true, XZR, 15, 3, false), "subs xzr, x15, #3");
  ck(a64_addsub_imm(true, false, false, 17, SP, 4095, false), "add x17, sp, #4095");

  ck(a64_addsub_reg(true, false, false, 0, 1, 2), "add x0, x1, x2");
  ck(a64_addsub_reg(true, true, false, 8, 20, 30), "sub x8, x20, x30");
  ck(a64_addsub_reg(false, false, true, 3, 4, 5), "adds w3, w4, w5");
  ck(a64_addsub_reg(true, true, true, XZR, 0, 1), "subs xzr, x0, x1");
  ck(a64_addsub_reg(false, true, true, XZR, 7, 6), "subs wzr, w7, w6");
  ck(a64_addsub_uxtx(true, true, SP, SP, IP0), "sub sp, sp, x16");
  ck(a64_addsub_uxtx(true, false, 0, SP, 17), "add x0, sp, x17");
  ck(a64_adc(true, false, false, 0, 1, 2), "adc x0, x1, x2");
  ck(a64_adc(true, true, true, 3, 4, 5), "sbcs x3, x4, x5");
  ck(a64_adc(true, true, false, 6, XZR, 7), "sbc x6, xzr, x7");
  ck(a64_adc(false, false, true, 1, 2, 3), "adcs w1, w2, w3");
}

static void add_logic_shift_mul(void) {
  ck(a64_logic_reg(LOG_AND, true, 0, 1, 2), "and x0, x1, x2");
  ck(a64_logic_reg(LOG_ORR, true, 9, 10, 11), "orr x9, x10, x11");
  ck(a64_logic_reg(LOG_EOR, false, 12, 13, 14), "eor w12, w13, w14");
  ck(a64_logic_reg(LOG_ANDS, true, 3, 4, 5), "ands x3, x4, x5");
  ck(a64_logic_reg(LOG_BIC, true, 0, 1, 2), "bic x0, x1, x2");
  ck(a64_logic_reg(LOG_ORN, true, 0, XZR, 0), "orn x0, xzr, x0");
  ck(a64_logic_reg(LOG_EON, false, 1, 2, 3), "eon w1, w2, w3");
  ck(a64_logic_reg(LOG_BICS, true, 4, 5, 6), "bics x4, x5, x6");
  ck(a64_logic_reg(LOG_ORR, true, 0, XZR, 30), "mov x0, x30");

  ck(a64_shiftv(SH_LSL, true, 0, 1, 2), "lsl x0, x1, x2");
  ck(a64_shiftv(SH_LSR, false, 3, 4, 5), "lsr w3, w4, w5");
  ck(a64_shiftv(SH_ASR, true, 6, 7, 8), "asr x6, x7, x8");
  ck(a64_shiftv(SH_ROR, true, 9, 10, 11), "ror x9, x10, x11");

  ck(a64_bfm(BF_UBFM, true, 0, 1, 8, 15), "ubfm x0, x1, #8, #15");
  ck(a64_bfm(BF_SBFM, true, 2, 3, 0, 7), "sbfm x2, x3, #0, #7");
  ck(a64_bfm(BF_BFM, true, 4, 5, 3, 9), "bfm x4, x5, #3, #9");
  ck(a64_bfm(BF_UBFM, false, 6, 7, 0, 7), "uxtb w6, w7");
  ck(a64_bfm(BF_SBFM, true, 8, 9, 0, 15), "sxth x8, w9");
  ck(a64_bfm(BF_SBFM, true, 10, 11, 0, 31), "sxtw x10, w11");
  ck(a64_bfm(BF_UBFM, false, 12, 13, 0, 15), "uxth w12, w13");
  ck(a64_bfm(BF_UBFM, true, 14, 15, 61, 60), "lsl x14, x15, #3");
  ck(a64_bfm(BF_UBFM, false, 16, 17, 27, 31), "lsr w16, w17, #27");
  ck(a64_bfm(BF_SBFM, true, 18, 19, 40, 63), "asr x18, x19, #40");

  ck(a64_madd(true, false, 0, 1, 2, 3), "madd x0, x1, x2, x3");
  ck(a64_umulh(10, 0, 2), "umulh x10, x0, x2");
  ck(a64_addsub_reg(true, true, true, XZR, 2, 0), "subs xzr, x2, x0");
  ck(a64_adc(true, true, true, XZR, 3, 1), "sbcs xzr, x3, x1");
  ck(a64_addsub_reg(true, true, true, 0, XZR, 0), "subs x0, xzr, x0");
  ck(a64_adc(true, true, false, 1, XZR, 1), "sbc x1, xzr, x1");
  ck(a64_madd(false, true, 4, 5, 6, 7), "msub w4, w5, w6, w7");
  ck(a64_madd(true, true, 0, 2, 1, 0), "msub x0, x2, x1, x0");
  ck(a64_mul(true, 0, 1, 2), "mul x0, x1, x2");
  ck(a64_mul(false, 30, 29, 28), "mul w30, w29, w28");
  ck(a64_umulh(0, 1, 2), "umulh x0, x1, x2");
  ck(a64_smulh(3, 4, 5), "smulh x3, x4, x5");
  ck(a64_div(true, true, 0, 1, 2), "sdiv x0, x1, x2");
  ck(a64_div(false, false, 3, 4, 5), "udiv w3, w4, w5");
  ck(a64_rbit(true, 0, 1), "rbit x0, x1");
  ck(a64_rbit(false, 2, 3), "rbit w2, w3");
  ck(a64_clz(false, 2, 3), "clz w2, w3");
  ck(a64_clz(true, 4, 5), "clz x4, x5");
  ck(a64_rev(true, 4, 5), "rev x4, x5");
  ck(a64_rev(false, 6, 7), "rev w6, w7");
  ck(a64_rev16(true, 8, 9), "rev16 x8, x9");
  ck(a64_rev16(false, 10, 11), "rev16 w10, w11");
  ck(a64_rev32(12, 13), "rev32 x12, x13");

  ck(a64_csel(true, 0, 1, 2, CC_NE), "csel x0, x1, x2, ne");
  ck(a64_csel(false, 3, 4, 5, CC_GE), "csel w3, w4, w5, ge");
  ck(a64_csneg(true, 5, 6, 6, CC_GE), "csneg x5, x6, x6, ge");
  ck(a64_cset(true, 0, CC_LT), "cset x0, lt");
  ck(a64_cset(false, 1, CC_HI), "cset w1, hi");
  ck(a64_cset(true, 0, CC_EQ), "cset x0, eq");
}

static void add_branches_mem(void) {
  ck(a64_b(4), "b . + 16");
  ck(a64_b(-1), "b . - 4");
  ck(a64_bl(-2), "bl . - 8");
  ck(a64_bl(0x1FFFFFF), "bl . + 134217724");
  ck(a64_bcond(CC_LE, 3), "b.le . + 12");
  ck(a64_bcond(CC_NE, -5), "b.ne . - 20");
  ck(a64_cbz(true, false, 5, -1), "cbz x5, . - 4");
  ck(a64_cbz(false, true, 9, 2), "cbnz w9, . + 8");
  ck(a64_br(17), "br x17");
  ck(a64_blr(16), "blr x16");
  ck(a64_ret(LR), "ret");
  ck(a64_ret(5), "ret x5");
  ck(a64_adr(false, 0, 0x100), "adr x0, . + 256");
  ck(a64_adr(false, 1, -4), "adr x1, . - 4");

  ck(a64_ldst_uimm(MEM_LDRX, 3, 0, 1, 16), "ldr x0, [x1, #16]");
  ck(a64_ldst_uimm(MEM_STRB, 0, 2, 3, 5), "strb w2, [x3, #5]");
  ck(a64_ldst_uimm(MEM_LDRH, 1, 4, 5, 8), "ldrh w4, [x5, #8]");
  ck(a64_ldst_uimm(MEM_LDRSB64, 0, 6, 7, 1), "ldrsb x6, [x7, #1]");
  ck(a64_ldst_uimm(MEM_LDRSB32, 0, 6, 7, 1), "ldrsb w6, [x7, #1]");
  ck(a64_ldst_uimm(MEM_LDRSH64, 1, 0, 1, 6), "ldrsh x0, [x1, #6]");
  ck(a64_ldst_uimm(MEM_LDRSH32, 1, 0, 1, 6), "ldrsh w0, [x1, #6]");
  ck(a64_ldst_uimm(MEM_LDRSW, 2, 0, 1, 4), "ldrsw x0, [x1, #4]");
  ck(a64_ldst_uimm(MEM_STRW, 2, 8, 9, 124), "str w8, [x9, #124]");
  ck(a64_ldst_uimm(MEM_STRX, 3, 30, SP, 32760), "str x30, [sp, #32760]");
  ck(a64_ldst_uimm(MEM_LDRS, 2, 0, 1, 12), "ldr s0, [x1, #12]");
  ck(a64_ldst_uimm(MEM_LDRD, 3, 31, 30, 8), "ldr d31, [x30, #8]");
  ck(a64_ldst_uimm(MEM_STRD, 3, 8, 2, 0), "str d8, [x2]");
  ck(a64_ldst_uimm(MEM_LDRQ, 4, 16, 3, 32), "ldr q16, [x3, #32]");
  ck(a64_ldst_uimm(MEM_STRQ, 4, 31, SP, 16), "str q31, [sp, #16]");
  ck(a64_ldst_uimm(MEM_STRS, 2, 9, 4, 4), "str s9, [x4, #4]");
  ck(a64_ldst_uimm(MEM_LDRX, 3, 0, 1, 0), "ldr x0, [x1]");
  ck(a64_ldst_unscaled(MEM_LDRX, 0, 1, -8), "ldur x0, [x1, #-8]");
  ck(a64_ldst_unscaled(MEM_STRW, 2, 3, 255), "stur w2, [x3, #255]");
  ck(a64_ldst_unscaled(MEM_LDRSB64, 0, 1, -256), "ldursb x0, [x1, #-256]");
  ck(a64_ldst_unscaled(MEM_STRQ, 0, 1, -1), "stur q0, [x1, #-1]");
  ck(a64_ldst_unscaled(MEM_LDRD, 17, 18, 3), "ldur d17, [x18, #3]");
  ck(a64_ldst_reg(MEM_LDRX, 0, 1, 2), "ldr x0, [x1, x2]");
  ck(a64_ldst_reg(MEM_STRB, 3, 4, 5), "strb w3, [x4, x5]");
  ck(a64_ldst_reg(MEM_LDRD, 0, 1, 2), "ldr d0, [x1, x2]");
  ck(a64_ldst_reg(MEM_STRX, XZR, 16, 13), "str xzr, [x16, x13]");
  ck(a64_ldst_reg(MEM_LDRW, 9, 10, 11), "ldr w9, [x10, x11]");

  ck(a64_pair(false, 1, FP, LR, SP, -16), "stp x29, x30, [sp, #-16]!");
  ck(a64_pair(true, 2, FP, LR, SP, 16), "ldp x29, x30, [sp], #16");
  ck(a64_pair(false, 0, 19, 20, 3, 504), "stp x19, x20, [x3, #504]");
  ck(a64_pair(true, 0, 0, 1, SP, -512), "ldp x0, x1, [sp, #-512]");
  ck(a64_pair(false, 1, 5, 6, SP, -128), "stp x5, x6, [sp, #-128]!");
  ck(a64_pair(true, 2, 21, 22, 4, 8), "ldp x21, x22, [x4], #8");
  ck(a64_pair(true, 0, 27, 28, SP, 504), "ldp x27, x28, [sp, #504]");

  ck(a64_ldxr(0, true, 0, 1), "ldaxrb w0, [x1]");
  ck(a64_ldxr(1, false, 2, 3), "ldxrh w2, [x3]");
  ck(a64_ldxr(2, true, 4, 5), "ldaxr w4, [x5]");
  ck(a64_ldxr(3, true, 6, 7), "ldaxr x6, [x7]");
  ck(a64_ldxr(3, false, 6, 7), "ldxr x6, [x7]");
  ck(a64_stxr(0, true, 8, 9, 10), "stlxrb w8, w9, [x10]");
  ck(a64_stxr(1, false, 11, 12, 13), "stxrh w11, w12, [x13]");
  ck(a64_stxr(2, true, 14, 15, 16), "stlxr w14, w15, [x16]");
  ck(a64_stxr(3, true, 17, 18, 19), "stlxr w17, x18, [x19]");
  ck(a64_stxr(3, false, 0, 1, 2), "stxr w0, x1, [x2]");
  ck(a64_ldar(0, 0, 1), "ldarb w0, [x1]");
  ck(a64_ldar(1, 2, 3), "ldarh w2, [x3]");
  ck(a64_ldar(2, 4, 5), "ldar w4, [x5]");
  ck(a64_ldar(3, 6, 7), "ldar x6, [x7]");
  ck(a64_stlr(3, 8, 9), "stlr x8, [x9]");
  ck(a64_stlr(2, 10, 11), "stlr w10, [x11]");
  ck(a64_stlr(0, 12, 13), "stlrb w12, [x13]");
  ck(a64_stlr(1, 14, 15), "stlrh w14, [x15]");

  ck(A64_DMB_ISH, "dmb ish");
  ck(A64_DMB_ISHLD, "dmb ishld");
  ck(A64_DMB_ISHST, "dmb ishst");
  ck(A64_ISB, "isb");
  ck(A64_CLREX, "clrex");
  ck(A64_NOP, "nop");
  ck(A64_YIELD, "yield");
  // adrp with a '.' expression is a relocation for the assembler, so the
  // page immediates are checked against the architectural layout instead.
  if (a64_adr(true, 2, 1) != 0xB0000002u || a64_adr(true, 30, -3) != 0xB0FFFFFEu)
    error("adrp encoding is wrong");
  ck(a64_brk(1000), "brk #1000");
  ck(a64_brk(0), "brk #0");
  ck(a64_mrs_tpidr(5), "mrs x5, tpidr_el0");
  ck(a64_mrs_tpidr(0), "mrs x0, tpidr_el0");
}

static void add_fp_vector(void) {
  ck(a64_fop(FOP_ADD, true, 0, 1, 2), "fadd d0, d1, d2");
  ck(a64_fop(FOP_SUB, false, 3, 4, 5), "fsub s3, s4, s5");
  ck(a64_fop(FOP_MUL, true, 8, 9, 31), "fmul d8, d9, d31");
  ck(a64_fop(FOP_DIV, false, 0, 1, 2), "fdiv s0, s1, s2");
  ck(a64_fop(FOP_MUL, false, 30, 30, 30), "fmul s30, s30, s30");
  ck(a64_fneg(true, 0, 1), "fneg d0, d1");
  ck(a64_fneg(false, 2, 3), "fneg s2, s3");
  ck(a64_fmov_reg(true, 0, 1), "fmov d0, d1");
  ck(a64_fmov_reg(false, 30, 31), "fmov s30, s31");
  ck(a64_fcmp(true, 0, 1, false), "fcmp d0, d1");
  ck(a64_fcmp(false, 30, 31, false), "fcmp s30, s31");
  ck(a64_fcmp(true, 2, 0, true), "fcmp d2, #0.0");
  ck(a64_fcmp(false, 5, 0, true), "fcmp s5, #0.0");
  ck(a64_fcvt(true, 0, 1), "fcvt d0, s1");
  ck(a64_fcvt(false, 2, 3), "fcvt s2, d3");
  ck(a64_fmov_to_fp(true, 0, 1), "fmov d0, x1");
  ck(a64_fmov_to_fp(false, 31, 30), "fmov s31, w30");
  ck(a64_fmov_from_fp(true, 8, 9), "fmov x8, d9");
  ck(a64_fmov_from_fp(false, 0, 0), "fmov w0, s0");
  ck(a64_cvt_int_to_fp(true, true, false, 0, 1), "scvtf d0, x1");
  ck(a64_cvt_int_to_fp(false, false, false, 2, 3), "scvtf s2, w3");
  ck(a64_cvt_int_to_fp(true, true, true, 4, 5), "ucvtf d4, x5");
  ck(a64_cvt_int_to_fp(false, false, true, 6, 7), "ucvtf s6, w7");
  ck(a64_cvt_int_to_fp(true, false, false, 8, 9), "scvtf d8, w9");
  ck(a64_cvt_fp_to_int(true, true, false, 0, 1), "fcvtzs x0, d1");
  ck(a64_cvt_fp_to_int(false, false, false, 2, 3), "fcvtzs w2, s3");
  ck(a64_cvt_fp_to_int(true, false, true, 4, 5), "fcvtzu w4, d5");
  ck(a64_cvt_fp_to_int(true, true, true, 6, 7), "fcvtzu x6, d7");
  ck(a64_cvt_fp_to_int(false, true, false, 10, 11), "fcvtzs x10, s11");
  ck(a64_cnt8b(0, 0), "cnt v0.8b, v0.8b");
  ck(a64_addv8b(0, 0), "addv b0, v0.8b");
  ck(a64_umov_b0(0, 0), "umov w0, v0.b[0]");
  ck(a64_mov_q(0, 1), "mov v0.16b, v1.16b");
  ck(a64_mov_q(31, 30), "mov v31.16b, v30.16b");
  ck(a64_movi_zero_q(1), "movi v1.2d, #0");
}

// Bitmask immediates: each value must encode exactly as the assembler does.
static void add_logic_imm(void) {
  static const uint64_t values[] = {
    0x1, 0x3, 0xFF, 0xFFFF, 0xFFFFFFFFull, 0x0000FFFF0000FFFFull, 0x8000000000000000ull,
    0x7FFFFFFFFFFFFFFFull, 0x5555555555555555ull, 0xAAAAAAAAAAAAAAAAull, 0xFFFFFFFFFFFFFFF0ull,
    0x00FF00FF00FF00FFull, 0x0F0F0F0F0F0F0F0Full, 0x1FFFull, 0xFFFFFFFFFFFFFFFEull,
    0x0000000100000001ull, 0x3FFFFFFFFFFFFFFFull, 0x0003FFFF00000000ull,
  };
  for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
    int n, immr, imms;
    if (!a64_bitmask_encode(values[i], true, &n, &immr, &imms))
      error("bitmask encode failed for %#llx", (unsigned long long)values[i]);
    ckf(a64_logic_imm(LOG_AND, true, 0, 1, n, immr, imms), "and x0, x1, #%#llx", (unsigned long long)values[i]);
    ckf(a64_logic_imm(LOG_ORR, true, 2, 3, n, immr, imms), "orr x2, x3, #%#llx", (unsigned long long)values[i]);
    ckf(a64_logic_imm(LOG_EOR, true, 4, 5, n, immr, imms), "eor x4, x5, #%#llx", (unsigned long long)values[i]);
    if (values[i] <= 0xFFFFFFFFull && values[i] != 0xFFFFFFFFull) {
      if (!a64_bitmask_encode(values[i], false, &n, &immr, &imms))
        error("32-bit bitmask encode failed for %#llx", (unsigned long long)values[i]);
      ckf(a64_logic_imm(LOG_AND, false, 6, 7, n, immr, imms), "and w6, w7, #%#llx", (unsigned long long)values[i]);
    }
  }
  // Values that are not bitmasks must be rejected.
  int n, immr, imms;
  if (a64_bitmask_encode(0, true, &n, &immr, &imms) || a64_bitmask_encode(~0ull, true, &n, &immr, &imms))
    error("0 and -1 must not be bitmask immediates");
  if (a64_bitmask_encode(0x12345678ull, true, &n, &immr, &imms))
    error("0x12345678 must not be a bitmask immediate");
  if (a64_bitmask_encode(0xFFFFFFFFull, false, &n, &immr, &imms))
    error("32-bit all-ones must not be a bitmask immediate");
}

static char *asm_path_prefix;

// Writes the cases as assembly, assembles it and compares the words.
static void run_cases(void) {
  char sname[512], oname[512], bname[512];
  snprintf(sname, sizeof(sname), "%s/arm64_enc.s", asm_path_prefix);
  snprintf(oname, sizeof(oname), "%s/arm64_enc.o", asm_path_prefix);
  snprintf(bname, sizeof(bname), "%s/arm64_enc.bin", asm_path_prefix);
  FILE *f = fopen(sname, "w");
  if (!f)
    error("cannot write %s", sname);
  fprintf(f, ".text\n");
  for (int i = 0; i < ncases; i++)
    fprintf(f, "%s\n", cases[i].text);
  fclose(f);

  char cmd[4096];
  snprintf(cmd, sizeof(cmd), "aarch64-linux-gnu-as -o '%s' '%s'", oname, sname);
  if (system(cmd) != 0)
    error("assembler rejected %s", sname);
  snprintf(cmd, sizeof(cmd), "aarch64-linux-gnu-objcopy -O binary -j .text '%s' '%s'", oname, bname);
  if (system(cmd) != 0)
    error("objcopy failed");

  size_t len;
  uint8_t *data = (uint8_t *)read_file_contents(bname, &len);
  if (!data)
    error("cannot read %s", bname);
  if (len != (size_t)ncases * 4) {
    printf("FAIL: assembled %zu bytes for %d instructions\n", len, ncases);
    failures++;
  }
  for (int i = 0; i < ncases && (size_t)(i * 4 + 4) <= len; i++) {
    uint32_t got = data[i * 4] | data[i * 4 + 1] << 8 | data[i * 4 + 2] << 16 | (uint32_t)data[i * 4 + 3] << 24;
    if (got != cases[i].word) {
      printf("FAIL: '%s': encoder %08x, assembler %08x\n", cases[i].text, cases[i].word, got);
      failures++;
    }
  }
  printf("encoder cases: %d checked against aarch64-linux-gnu-as\n", ncases);
}

// Simulates the movz/movk/movn sequence of mov_imm() into register `rd`.
static uint64_t simulate_mov(ByteBuf *b, int rd, bool *ok) {
  uint64_t reg = 0;
  *ok = true;
  for (size_t off = 0; off + 4 <= b->len; off += 4) {
    uint32_t w = buf_read_u32(b, off);
    int hw = (w >> 21) & 3;
    uint32_t imm = (w >> 5) & 0xFFFF;
    if ((w & 31) != (uint32_t)rd || !(w & 0x80000000u)) {
      *ok = false;
      return 0;
    }
    if ((w & 0xFF800000u) == 0xD2800000u) {
      reg = (uint64_t)imm << (16 * hw);
    } else if ((w & 0xFF800000u) == 0x92800000u) {
      reg = ~((uint64_t)imm << (16 * hw));
    } else if ((w & 0xFF800000u) == 0xF2800000u) {
      reg &= ~(0xFFFFull << (16 * hw));
      reg |= (uint64_t)imm << (16 * hw);
    } else {
      *ok = false;
      return 0;
    }
  }
  return reg;
}

static void test_mov_imm(void) {
  static const int64_t edge[] = {
    0, 1, -1, 2, 0xFFFF, 0x10000, -0x10000, 0x7FFFFFFF, 0x80000000LL, -0x80000000LL,
    0x123456789ABCDEFLL, (int64_t)0x8000000000000000ULL, 0x0000FFFF00000000LL,
    (int64_t)0xFFFF0000FFFF0000ULL, 4096, 0x1000000000LL, -4096, 255,
  };
  int bad = 0;
  ByteBuf b = {0};
  TXT = &b;
  for (size_t i = 0; i < sizeof(edge) / sizeof(edge[0]); i++) {
    b.len = 0;
    mov_imm(7, edge[i]);
    bool ok;
    uint64_t got = simulate_mov(&b, 7, &ok);
    if (!ok || got != (uint64_t)edge[i]) {
      printf("FAIL: mov_imm(%lld) produced %#llx\n", (long long)edge[i], (unsigned long long)got);
      bad++;
    }
  }
  uint64_t seed = 0x9E3779B97F4A7C15ull;
  for (int i = 0; i < 20000; i++) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    uint64_t v = seed;
    if (i % 3 == 0)
      v &= 0xFFFFull << (16 * (i % 4));          // sparse lanes
    if (i % 5 == 0)
      v |= ~(0xFFFFull << (16 * ((i >> 2) % 4)));  // all-ones lanes
    b.len = 0;
    mov_imm(29, (int64_t)v);
    bool ok;
    uint64_t got = simulate_mov(&b, 29, &ok);
    if (!ok || got != v) {
      printf("FAIL: mov_imm(%#llx) produced %#llx\n", (unsigned long long)v, (unsigned long long)got);
      bad++;
      if (bad > 10)
        break;
    }
  }
  printf("mov_imm: %s\n", bad ? "FAILED" : "all constants produce the right value");
  failures += bad != 0;
}

// Branch fixups: forward and backward labels, against an assembled program.
static void test_labels(char *dir) {
  ByteBuf b = {0};
  TXT = &b;
  memset(&LABELS, 0, sizeof(LABELS));
  NUM_ALL_LABELS = 0;
  define_label("a");
  E(A64_NOP);
  b_label("c");
  bcond_label(CC_EQ, "a");
  cbz_label(true, false, 3, "c");
  adr_label(4, "c");
  E(A64_NOP);
  define_label("c");
  E(a64_ret(LR));
  resolve_labels();

  char sname[512], oname[512], bname[512], cmd[4096];
  snprintf(sname, sizeof(sname), "%s/arm64_labels.s", dir);
  snprintf(oname, sizeof(oname), "%s/arm64_labels.o", dir);
  snprintf(bname, sizeof(bname), "%s/arm64_labels.bin", dir);
  FILE *f = fopen(sname, "w");
  if (!f)
    error("cannot write %s", sname);
  fprintf(f, ".text\na:\n nop\n b c\n b.eq a\n cbz x3, c\n adr x4, c\n nop\nc:\n ret\n");
  fclose(f);
  snprintf(cmd, sizeof(cmd), "aarch64-linux-gnu-as -o '%s' '%s' && aarch64-linux-gnu-objcopy -O binary -j .text '%s' '%s'",
           oname, sname, oname, bname);
  if (system(cmd) != 0)
    error("assembling the label test failed");
  size_t len;
  uint8_t *data = (uint8_t *)read_file_contents(bname, &len);
  if (!data || len != b.len) {
    printf("FAIL: label test size %zu, expected %zu\n", len, (size_t)b.len);
    failures++;
    return;
  }
  if (memcmp(data, b.data, len)) {
    printf("FAIL: label fixups differ from the assembler\n");
    failures++;
  } else {
    printf("labels: forward/backward fixups match the assembler\n");
  }
}

int main(int argc, char **argv) {
  asm_path_prefix = argc > 1 ? argv[1] : "/tmp";
  mkdir(asm_path_prefix, 0777);

  add_move_wide_and_arith();
  add_logic_shift_mul();
  add_branches_mem();
  add_fp_vector();
  add_logic_imm();
  run_cases();
  test_mov_imm();
  test_labels(asm_path_prefix);

  if (failures) {
    printf("%d FAILURE(S)\n", failures);
    return 1;
  }
  printf("arm64 encoder tests: all passed\n");
  return 0;
}
