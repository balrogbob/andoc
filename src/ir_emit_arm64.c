// ir_emit_arm64.c - allocated IR -> AArch64 machine code (see ir.h).
//
// ABI: AAPCS64 as on Linux and Android, always position-independent. Variadic
// calls use the normal convention (Apple's stack-only variadics do not apply).
//
// Register use inside this file:
//   allocatable int:  x9..x15 (caller-saved), x19..x28 (callee-saved)
//   allocatable fp:   d16..d30 (caller-saved), d8..d15 (callee-saved; only the
//                     low 64 bits are preserved, which is all a scalar fp vreg
//                     uses). A V128 vreg (its q form, 16-byte spill slot) never
//                     gets a callee-saved register (ir_regalloc), so no q
//                     register is ever saved here.
//   scratch int:      x16  first operand, address base, spilled pointer,
//                          product of the overflow checks
//                     x17  second operand / immediate, index register, large
//                          frame offsets, indirect call target
//                     x0   result temp (also quotient temp, COPY/ZERO base,
//                          high product of the overflow checks)
//                     x1, x2  COPY/ZERO loop pointers
//   scratch fp:       v0   first operand / stored value
//                     v1   second operand
//                     v31  result temp
//   argument regs:    x0..x7, v0..v7. Only written while setting up a call,
//                     at function entry (IR_PARAM) and for IR_RET. No pool
//                     register is an argument register, so moving the
//                     arguments in any order is safe.
//   x8                the indirect result pointer: written for a call that
//                     returns a composite in memory, saved to a frame slot at
//                     entry when the function returns one.
// x18 (the platform register; the shadow call stack on Android), x29, x30 and
// sp are never allocated.
//
// Composites (AAPCS64, as codegen_arm64.c): up to 16 bytes in x registers
// (aligned to an even register for 16-byte alignment), HFAs in consecutive v
// registers, larger ones by reference. The caller copies a by-reference
// composite into its outgoing area (16-byte aligned, above the stack
// arguments) and passes the address. Android uses the same rules.
// Copies and register loads for a composite use x16 (and x17 for a spilled
// address) only; they never touch an argument register that is still unset.
//
// Frames. There are four shapes (FRAME_MODE):
//   FM_NONE    leaf function (no IR_CALL) with no slots and no callee-saved
//              registers: no frame, the body and `ret`. Incoming stack
//              arguments are at [sp + off]. x30 is never written in a leaf, so
//              no frame record is needed.
//   FM_LEAF    leaf function with slots or callee-saved registers: `sub sp`,
//              then everything sp-relative, no frame record (BASE = sp).
//              Incoming stack arguments are at [sp + FRAME + off].
//   FM_BOTTOM  non-leaf without outgoing stack arguments and a frame of at most
//              496 bytes: `stp x29, x30, [sp, #-FRAME]!; mov x29, sp`, the
//              locals sit above the record (x29 + 16 ...). The epilogue is
//              `ldp x29, x30, [sp], #FRAME; ret`. Incoming stack arguments are
//              at [x29 + FRAME + off].
//   FM_TOP     the general non-leaf frame: `sub sp, #FRAME`, the frame record
//              at the top ([sp + FRAME - 16]), x29 = sp + FRAME - 16, the
//              outgoing stack arguments at [sp, sp + O), locals below x29.
//              Incoming stack arguments are at [x29 + 16 + off].
// In every non-leaf frame x29 is the frame base for slots and spills.
//
// ANDOC_IR_TEST_NO_RA: when this environment variable is set, ir_emit_arm64
// does not call ir_regalloc. It uses the IrLoc values already in f->vregs
// (the unit test assigns registers and spill slots by hand). The caller must
// then create every spill slot itself with ir_new_slot.

#include "insn.h"
#include "ir.h"
#include <string.h>

typedef uint32_t A64;

enum { X0 = 0, X1 = 1, X2 = 2, X3 = 3, X8 = 8, X16 = 16, X17 = 17, XZR = 31, SP = 31, LR = 30, FP = 29 };
enum { V0 = 0, V1 = 1, V31 = 31 };
enum {
  CC_EQ, CC_NE, CC_CS, CC_CC, CC_MI, CC_PL, CC_VS, CC_VC,
  CC_HI, CC_LS, CC_GE, CC_LT, CC_GT, CC_LE,
};
enum { LOG_AND, LOG_ORR, LOG_EOR, LOG_ORN };
enum { SH_LSL, SH_LSR, SH_ASR };
enum { BF_SBFM = 0x13000000, BF_UBFM = 0x53000000 };
enum { FOP_MUL, FOP_DIV, FOP_ADD, FOP_SUB };
enum { FM_NONE, FM_LEAF, FM_BOTTOM, FM_TOP };

// Memory opcodes (unsigned-immediate forms; LDUR/STUR clear bit 24, the
// register-offset forms set bit 21 and clear bit 24).
enum {
  MEM_STRB = 0x39000000, MEM_LDRB = 0x39400000, MEM_LDRSB64 = 0x39800000,
  MEM_STRH = 0x79000000, MEM_LDRH = 0x79400000, MEM_LDRSH64 = 0x79800000,
  MEM_STRW = 0xB9000000, MEM_LDRW = 0xB9400000, MEM_LDRSW = 0xB9800000,
  MEM_STRX = 0xF9000000, MEM_LDRX = 0xF9400000,
  MEM_STRHF = 0x7D000000, MEM_LDRHF = 0x7D400000,
  MEM_STRS = 0xBD000000, MEM_LDRS = 0xBD400000,
  MEM_STRD = 0xFD000000, MEM_LDRD = 0xFD400000,
};

#define ANDOC_IR_NO_RA_ENV "ANDOC_IR_TEST_NO_RA"
#define A64_NOP 0xD503201Fu
#define A64_DMB_ISH 0xD5033BBFu

//
// 1. Instruction encoders (each returns one word)
//

static A64 a64_movz(bool x, int rd, uint32_t imm, int hw) {
  return (x ? 0xD2800000u : 0x52800000u) | (uint32_t)hw << 21 | (imm & 0xFFFF) << 5 | rd;
}
static A64 a64_movn(bool x, int rd, uint32_t imm, int hw) {
  return (x ? 0x92800000u : 0x12800000u) | (uint32_t)hw << 21 | (imm & 0xFFFF) << 5 | rd;
}
static A64 a64_movk(bool x, int rd, uint32_t imm, int hw) {
  return (x ? 0xF2800000u : 0x72800000u) | (uint32_t)hw << 21 | (imm & 0xFFFF) << 5 | rd;
}

// add/sub immediate; rd and rn may be SP. sh: imm12 is shifted left by 12.
static A64 a64_addsub_imm(bool x, bool sub, bool setf, int rd, int rn, uint32_t imm12, bool sh) {
  A64 base = sub ? (setf ? 0x71000000u : 0x51000000u) : (setf ? 0x31000000u : 0x11000000u);
  return (x ? 0x80000000u : 0) | base | (sh ? 1u << 22 : 0) | (imm12 & 0xFFF) << 10 | rn << 5 | rd;
}

// add/sub shifted register, no shift. rd and rn are XZR (31), not SP.
static A64 a64_addsub_reg(bool x, bool sub, bool setf, int rd, int rn, int rm) {
  A64 base = sub ? (setf ? 0x6B000000u : 0x4B000000u) : (setf ? 0x2B000000u : 0x0B000000u);
  return (x ? 0x80000000u : 0) | base | (uint32_t)rm << 16 | rn << 5 | rd;
}

// add/sub extended register, UXTX #0: rd and rn may be SP; rm is 64-bit.
static A64 a64_addsub_uxtx(bool x, bool sub, int rd, int rn, int rm) {
  A64 base = sub ? 0x4B206000u : 0x0B206000u;
  return (x ? 0x80000000u : 0) | base | (uint32_t)rm << 16 | rn << 5 | rd;
}

// add/sub with a shifted register operand, LSL #k (k < 32 for the 32-bit
// form): rd = rn +/- (rm << k). rd and rn are XZR (31), not SP.
static A64 a64_addsub_lsl(bool x, bool sub, int rd, int rn, int rm, int k) {
  A64 base = sub ? 0x4B000000u : 0x0B000000u;
  return (x ? 0x80000000u : 0) | base | (uint32_t)rm << 16 | (uint32_t)(k & 63) << 10 | rn << 5 | rd;
}

// rd = rn + (rm << k), with UXTX (the extended form accepts SP as rn; the
// shifted-register form would read XZR there). k is 0..4.
static A64 a64_add_lsl_ext(int rd, int rn, int rm, int k) {
  return 0x8B206000u | (uint32_t)rm << 16 | (uint32_t)k << 10 | rn << 5 | rd;
}

// subs xzr, xn, xm, sxtw / uxtw (64-bit): compares xn with the sign or zero
// extended low word of xm.
static A64 a64_cmp_ext_w(bool sgn, int rn, int rm) {
  return 0xEB200000u | (sgn ? 0xC000u : 0x4000u) | (uint32_t)rm << 16 | rn << 5 | XZR;
}

// subs xzr, xn, xm, asr #63 (64-bit).
static A64 a64_cmp_asr63(int rn, int rm) {
  return 0xEB800000u | 0xFC00u | (uint32_t)rm << 16 | rn << 5 | XZR;
}

// Logical shifted register (rn is XZR here, not SP).
static A64 a64_logic_reg(int op, bool x, int rd, int rn, int rm) {
  static const uint32_t base[] = {
    [LOG_AND] = 0x0A000000u, [LOG_ORR] = 0x2A000000u,
    [LOG_EOR] = 0x4A000000u, [LOG_ORN] = 0x2A200000u,
  };
  return (x ? 0x80000000u : 0) | base[op] | (uint32_t)rm << 16 | rn << 5 | rd;
}

// Logical immediate (AND/ORR/EOR; op is LOG_AND, LOG_ORR or LOG_EOR).
static A64 a64_logic_imm(int op, bool x, int rd, int rn, int n, int immr, int imms) {
  static const uint32_t base[] = {0x12000000u, 0x32000000u, 0x52000000u};
  return (x ? 0x80000000u : 0) | base[op] | (uint32_t)n << 22 | (uint32_t)immr << 16 |
         (uint32_t)imms << 10 | rn << 5 | rd;
}

// Encodes v as an AArch64 bitmask immediate (N, immr, imms). Returns false if
// v is not one: all-zeros, all-ones and patterns that do not repeat with a
// power-of-two element size. Element size e: the pattern is `ones` consecutive
// bits in an e-bit element, rotated right by immr, repeated across the width.
static bool bitmask_encode(uint64_t v, bool x, int *n, int *immr, int *imms) {
  int width = x ? 64 : 32;
  if (!x)
    v &= 0xFFFFFFFFull;
  if (v == 0 || (width == 64 ? v == ~0ull : v == 0xFFFFFFFFull))
    return false;
  for (int e = 2; e <= width; e *= 2) {
    uint64_t emask = e == 64 ? ~0ull : ((1ull << e) - 1);
    uint64_t elt = v & emask;
    bool ok = true;
    for (int s = e; s < width; s += e)
      if (((v >> s) & emask) != elt) {
        ok = false;
        break;
      }
    if (!ok || elt == 0 || elt == emask)
      continue;
    int ones = 0;
    for (uint64_t t = elt; t; t &= t - 1)
      ones++;
    uint64_t pat = ones == 64 ? ~0ull : (1ull << ones) - 1;
    for (int r = 0; r < e; r++) {
      uint64_t rot = r ? (((elt << r) | (elt >> (e - r))) & emask) : elt;
      if (rot == pat) {
        int log2e = 0;
        while ((1 << log2e) < e)
          log2e++;
        *n = e == 64;
        *immr = r;
        *imms = ((0x3F << (log2e + 1)) & 0x3F) | (ones - 1);
        return true;
      }
    }
  }
  return false;
}

// Bitfield move (SBFM / UBFM). x selects the 64-bit form.
static A64 a64_bfm(uint32_t kind, bool x, int rd, int rn, int immr, int imms) {
  return (x ? 0x80400000u : 0) | kind | (uint32_t)immr << 16 | (uint32_t)imms << 10 | rn << 5 | rd;
}

static A64 a64_shiftv(int kind, bool x, int rd, int rn, int rm) {
  static const uint32_t base[] = {0x1AC02000u, 0x1AC02400u, 0x1AC02800u};
  return (x ? 0x80000000u : 0) | base[kind] | (uint32_t)rm << 16 | rn << 5 | rd;
}

// rd = ra +/- rn*rm (MSUB when sub is true).
static A64 a64_madd(bool x, bool sub, int rd, int rn, int rm, int ra) {
  return (x ? 0x80000000u : 0) | (sub ? 0x1B008000u : 0x1B000000u) | (uint32_t)rm << 16 |
         (uint32_t)ra << 10 | rn << 5 | rd;
}
static A64 a64_mul(bool x, int rd, int rn, int rm) { return a64_madd(x, false, rd, rn, rm, XZR); }
static A64 a64_div(bool x, bool sgn, int rd, int rn, int rm) {
  return (x ? 0x80000000u : 0) | (sgn ? 0x1AC00C00u : 0x1AC00800u) | (uint32_t)rm << 16 | rn << 5 | rd;
}
// 64-bit product of two 32-bit registers: SMULL / UMULL xd, wn, wm.
static A64 a64_mull(bool sgn, int rd, int rn, int rm) {
  return (sgn ? 0x9B207C00u : 0x9BA07C00u) | (uint32_t)rm << 16 | rn << 5 | rd;
}
// High 64 bits of a 64-bit product: SMULH / UMULH.
static A64 a64_mulh(bool sgn, int rd, int rn, int rm) {
  return (sgn ? 0x9B407C00u : 0x9BC07C00u) | (uint32_t)rm << 16 | rn << 5 | rd;
}

// CSET rd, cond (alias of CSINC rd, zr, zr, invert(cond)).
static A64 a64_cset(bool x, int rd, int cond) {
  return (x ? 0x80000000u : 0) | 0x1A9F07E0u | (uint32_t)(cond ^ 1) << 12 | rd;
}

static A64 a64_b(int32_t imm26) { return 0x14000000u | ((uint32_t)imm26 & 0x3FFFFFFu); }
static A64 a64_bl(int32_t imm26) { return 0x94000000u | ((uint32_t)imm26 & 0x3FFFFFFu); }
static A64 a64_bcond(int cond, int32_t imm19) {
  return 0x54000000u | ((uint32_t)imm19 & 0x7FFFFu) << 5 | (uint32_t)cond;
}
static A64 a64_cbz(bool x, bool nz, int rt, int32_t imm19) {
  return (x ? 0x80000000u : 0) | (nz ? 0x35000000u : 0x34000000u) | ((uint32_t)imm19 & 0x7FFFFu) << 5 | rt;
}
static A64 a64_blr(int rn) { return 0xD63F0000u | rn << 5; }
static A64 a64_ret(int rn) { return 0xD65F0000u | rn << 5; }
// Exclusive and other accesses with acquire or release order. sz: log2 of the size.
static A64 a64_ldaxr(int sz, int rt, int rn) { return 0x085FFC00u | (uint32_t)sz << 30 | rn << 5 | rt; }
static A64 a64_stlxr(int sz, int rs, int rt, int rn) {
  return 0x0800FC00u | (uint32_t)sz << 30 | (uint32_t)rs << 16 | rn << 5 | rt;
}
static A64 a64_ldar(int sz, int rt, int rn) { return 0x08DFFC00u | (uint32_t)sz << 30 | rn << 5 | rt; }
static A64 a64_stlr(int sz, int rt, int rn) { return 0x089FFC00u | (uint32_t)sz << 30 | rn << 5 | rt; }
static A64 a64_mrs_tpidr(int rt) { return 0xD53BD040u | rt; }   // MRS Xt, TPIDR_EL0
static A64 a64_brk(uint32_t imm) { return 0xD4200000u | (imm & 0xFFFF) << 5; }
static A64 a64_rbit(bool x, int rd, int rn) { return (x ? 0xDAC00000u : 0x5AC00000u) | rn << 5 | rd; }
static A64 a64_clz(bool x, int rd, int rn) { return (x ? 0xDAC01000u : 0x5AC01000u) | rn << 5 | rd; }
static A64 a64_rev(bool x, int rd, int rn) { return (x ? 0xDAC00C00u : 0x5AC00800u) | rn << 5 | rd; }
static A64 a64_cnt8b(int rd, int rn) { return 0x0E205800u | rn << 5 | rd; }    // CNT Vd.8B, Vn.8B
static A64 a64_addv8b(int rd, int rn) { return 0x0E31B800u | rn << 5 | rd; }   // ADDV Bd, Vn.8B
static A64 a64_umov_b0(int rd, int rn) { return 0x0E013C00u | rn << 5 | rd; }  // UMOV Wd, Vn.B[0]

// AdvSIMD (128-bit, Q = 1). Each base is the encoding with the register fields
// zero; a64_vop3 adds Rm, Rn and Rd. Sizes follow the Arm ARM (Q=1 forms).
static const A64 V_ADD_4S = 0x4EA08400u, V_ADD_2D = 0x4EE08400u;   // ADD Vd.4S / .2D
static const A64 V_SUB_4S = 0x6EA08400u, V_SUB_2D = 0x6EE08400u;   // SUB
static const A64 V_MUL_4S = 0x4EA09C00u;                             // MUL Vd.4S
static const A64 V_AND = 0x4E201C00u, V_ORR = 0x4EA01C00u, V_EOR = 0x6E201C00u;  // .16B
static const A64 V_FADD_4S = 0x4E20D400u, V_FADD_2D = 0x4E60D400u;  // FADD
static const A64 V_FSUB_4S = 0x4EA0D400u, V_FSUB_2D = 0x4EE0D400u;  // FSUB
static const A64 V_FMUL_4S = 0x6E20DC00u, V_FMUL_2D = 0x6E60DC00u;  // FMUL
static const A64 V_FDIV_4S = 0x6E20FC00u, V_FDIV_2D = 0x6E60FC00u;  // FDIV
static const A64 V_SHL = 0x4F005400u;   // SHL Vd, Vn, #immh:immb (immh:immb = esize + n)
static const A64 V_SSHR = 0x4F000400u;  // SSHR (immh:immb = 2*esize - n)
static const A64 V_USHR = 0x6F000400u;  // USHR (immh:immb = 2*esize - n)
static const A64 V_DUP_W_4S = 0x4E040C00u, V_DUP_X_2D = 0x4E080C00u;  // DUP Vd, Wn / Xn
static const A64 V_DUP_S0_4S = 0x4E040400u, V_DUP_D0_2D = 0x4E080400u;  // DUP Vd, Vn.S[0] / .D[0]
static const A64 V_UMOV_W_S = 0x0E003C00u;   // UMOV Wd, Vn.S[k] (imm5 = k:100)
static const A64 V_UMOV_X_D = 0x4E003C00u;   // UMOV Xd, Vn.D[k] (imm5 = k:1000)
static const A64 V_DUP_SCALAR = 0x5E000400u;  // DUP Sd / Dd, Vn.S[k] / .D[k] (imm5 = k:100 / k:1000)
static A64 a64_vop3(A64 base, int rd, int rn, int rm) { return base | (A64)rm << 16 | (A64)rn << 5 | (A64)rd; }
// LDR / STR of a 128-bit Q register: unsigned immediate, unscaled and register offset.
static const uint32_t MEM_STRQ = 0x3D800000u, MEM_LDRQ = 0x3DC00000u;

// ADRP (page=true, offset in pages) or ADR (page=false).
static A64 a64_adr(bool page, int rd, int64_t imm) {
  uint32_t u = (uint32_t)imm & 0x1FFFFFu;
  return (page ? 0x90000000u : 0x10000000u) | (u & 3) << 29 | (u >> 2) << 5 | rd;
}

// Unsigned scaled 12-bit immediate (byteoff is a multiple of 1 << scale).
static A64 a64_ldst_uimm(uint32_t op, int scale, int rt, int rn, uint32_t byteoff) {
  return op | ((byteoff >> scale) & 0xFFF) << 10 | (uint32_t)rn << 5 | rt;
}
// Unscaled signed 9-bit immediate (LDUR/STUR): -256..255 bytes.
static A64 a64_ldst_unscaled(uint32_t op, int rt, int rn, int64_t off) {
  return (op & ~0x01000000u) | ((uint32_t)off & 0x1FF) << 12 | (uint32_t)rn << 5 | rt;
}
// Register offset: [rn, rm] or, when shifted, [rn, rm, lsl #log2(access size)].
// option is UXTX (LSL); S selects the shift. Works for every access size; a
// caller that needs a scale of 1 passes shifted = false.
static A64 a64_ldst_reg(uint32_t op, int rt, int rn, int rm, bool shifted) {
  return (op & ~0x01000000u) | (1u << 21) | (3u << 13) | (shifted ? 1u << 12 : 0) | (2u << 10) |
         (uint32_t)rm << 16 | (uint32_t)rn << 5 | rt;
}

// LDP/STP of 64-bit registers. mode: 0 signed offset, 1 pre-index, 2 post-index.
static A64 a64_pair(bool load, int mode, int rt, int rt2, int rn, int64_t off) {
  uint32_t type = mode == 0 ? 2 : mode == 1 ? 3 : 1;
  return 0xA8000000u | type << 23 | (load ? 1u << 22 : 0) | (((uint32_t)(off >> 3)) & 0x7F) << 15 |
         (uint32_t)rt2 << 10 | (uint32_t)rn << 5 | rt;
}

// Scalar FP arithmetic. dbl selects d (true) or s (false) registers.
static A64 a64_fop(int op, bool dbl, int rd, int rn, int rm) {
  static const uint32_t base[] = {0x1E200800u, 0x1E201800u, 0x1E202800u, 0x1E203800u};
  return base[op] | (dbl ? 0x00400000u : 0) | (uint32_t)rm << 16 | rn << 5 | rd;
}
static A64 a64_fmov_reg(bool dbl, int rd, int rn) { return 0x1E204000u | (dbl ? 0x00400000u : 0) | rn << 5 | rd; }
static A64 a64_fneg(bool dbl, int rd, int rn) { return 0x1E214000u | (dbl ? 0x00400000u : 0) | rn << 5 | rd; }
// FCMP rn, rm.
static A64 a64_fcmp(bool dbl, int rn, int rm) {
  return 0x1E202000u | (dbl ? 0x00400000u : 0) | (uint32_t)rm << 16 | rn << 5;
}
// FCVT: to_dbl true converts s -> d; false converts d -> s.
static A64 a64_fcvt(bool to_dbl, int rd, int rn) { return (to_dbl ? 0x1E22C000u : 0x1E624000u) | rn << 5 | rd; }
// FMOV between a GPR (W or X by dbl) and an FP register.
static A64 a64_fmov_to_fp(bool dbl, int rd, int rn) { return (dbl ? 0x9E670000u : 0x1E270000u) | rn << 5 | rd; }
static A64 a64_fmov_from_fp(bool dbl, int rd, int rn) { return (dbl ? 0x9E660000u : 0x1E260000u) | rn << 5 | rd; }
// SCVTF / UCVTF: integer (x if src64) -> s or d.
static A64 a64_cvt_int_to_fp(bool dbl, bool src64, bool uns, int rd, int rn) {
  return (src64 ? 0x80000000u : 0) | 0x1E200000u | (dbl ? 0x00400000u : 0) |
         (uns ? 0x00030000u : 0x00020000u) | rn << 5 | rd;
}
// FCVTZS / FCVTZU: s or d -> integer (x if dst64). Truncates toward zero.
static A64 a64_cvt_fp_to_int(bool dbl, bool dst64, bool uns, int rd, int rn) {
  return (dst64 ? 0x80000000u : 0) | 0x1E200000u | (dbl ? 0x00400000u : 0) | 0x00180000u |
         (uns ? 0x00010000u : 0) | rn << 5 | rd;
}

//
// 2. Emitter state
//

typedef struct {
  int64_t at;     // byte offset of the branch word in the section
  int block;      // target block index
  bool b26;       // B (imm26) rather than B.cond / CBZ / CBNZ (imm19)
} Fixup;

typedef struct {
  bool stack;     // passed on the stack at offset `off` from sp (caller) / the callee's incoming area
  bool fp;        // scalar float or HFA: in v registers
  int reg;        // first x or v register number when !stack
  int nregs;      // registers used: 1 for a scalar, the words of a composite, the members of an HFA
  int64_t off;    // stack offset when stack
  Type *aggr;     // composite passed by value (NULL for scalars)
  int64_t size;   // composite size
  int esz;        // HFA member size (2, 4, 8 or 16)
  bool none;      // zero-sized composite: passes nothing
  bool byref;     // composite > 16 bytes: the register or stack slot holds its address
  int64_t copy;   // byref, caller side: offset of the caller's copy in the outgoing area
} ArgLoc;

// Slots the emitter adds before layout (ir_emit_arm64): the caller's x8 saved
// at entry (indirect composite returns) and the result address kept across a
// call that returns in registers (the register holding it may be clobbered).
static int X8_SLOT = -1, ADDR_SLOT = -1, CXMUL_SLOT = -1;

typedef struct {
  int reg;
  bool fp;
  int64_t off;    // offset from BASE
} SavedReg;

static ObjFile *OUT;
static ObjSection *SEC;
static ByteBuf *TXT;
static IrFunc *F;
static int64_t *BLOCK_POS;
static Fixup *FIXUPS;
static int NFIXUPS, CAP_FIXUPS;
static bool LATE_FRAME;   // the prologue is where IR_ENTER is (ir_place_frame)
static bool FRAMED;       // the block being emitted has the frame
static ArgLoc *PARAM_LOC;
static SavedReg *SAVED;
static int NSAVED;
static int64_t FRAME_SIZE;
static int FRAME_MODE;
static int BASE;          // register that slots, spills and saves are addressed from (x29 or sp)
static int64_t PARAM_OFF; // incoming stack arguments are at [BASE + PARAM_OFF + ArgLoc.off]
// Zero tracking: ZSTAMP[v] == ZBLK means vreg v was last defined in the
// current block by an IR_CONST 0, so it holds zero until its next definition.
static int *ZSTAMP;
static int ZBLK;

// Allocation order: caller-saved first, so callee-saved registers are only
// used (and saved) when a value must survive a call or the pool runs out.
static const int INT_POOL[] = {9, 10, 11, 12, 13, 14, 15, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28};
static const int FP_POOL[] = {16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30,
                              8, 9, 10, 11, 12, 13, 14, 15};

static bool callee_saved_reg(int reg, bool is_fp) {
  return is_fp ? (reg >= 8 && reg <= 15) : (reg >= 19 && reg <= 28);
}

// Rematerialization (see ir_regalloc.c): a vreg that gets no register and
// has one IR_CONST or IR_ADDR (symbol or frame slot) definition is recomputed
// wherever it is read. Every read of an integer vreg goes through gp_src /
// load_reg, which load a spilled value into the caller's scratch register;
// a remat vreg is computed into that same register, using no other. So any
// use is fine, and only the cost limits what is rematerialized: one
// instruction per use (see arm64_remat_def).
static int mov_imm_count(int64_t value) {
  uint64_t v = (uint64_t)value;
  int cnt0 = 0, cntF = 0;
  for (int i = 0; i < 4; i++) {
    uint64_t h = (v >> (16 * i)) & 0xFFFF;
    cnt0 += h == 0;
    cntF += h == 0xFFFF;
  }
  int n = cntF > cnt0 ? 4 - cntF : 4 - cnt0;
  return n > 1 ? n : 1;
}

static bool arm64_remat_def(const IrInst *d) {
  // At most one instruction per use, as cheap as the reload of a spilled
  // value: a constant of one movz/movn, or a slot address that is one add
  // (the frame is small enough that every slot offset is an add immediate).
  // Symbol addresses (adrp + add / ldr) keep the normal spill.
  if (d->op == IR_CONST)
    return (d->type == IRT_I32 || d->type == IRT_I64) && mov_imm_count(d->imm) <= 1;
  if (d->op != IR_ADDR || d->addr.has_index || d->addr.kind != IRA_SLOT)
    return false;
  if (d->addr.offset < 0 || d->addr.offset > 255)
    return false;
  int64_t total = 0;
  for (int i = 0; i < F->nslots; i++)
    total += F->slots[i].size + 16;
  return total <= 2048;
}

static bool arm64_remat_use(const IrInst *in, const int *use) {
  (void)in;
  (void)use;
  return true;
}

static bool arm64_remat_free(const IrInst *def, const IrInst *in, const int *use) {
  bool konst = def->op == IR_CONST;
  switch (in->op) {
  case IR_MOV:
    return true;
  case IR_CALL:
    return true;
  case IR_RET:
    return konst;
  case IR_STORE:
    return use == &in->a.vreg ? konst && def->imm == 0 : def->addr.kind == IRA_SLOT;
  case IR_LOAD:
    return def->op == IR_ADDR && def->addr.kind == IRA_SLOT;
  default:
    return false;
  }
}

static const IrTarget ARM64_IR_TARGET = {
  .int_regs = INT_POOL,
  .n_int_regs = sizeof(INT_POOL) / sizeof(INT_POOL[0]),
  .fp_regs = FP_POOL,
  .n_fp_regs = sizeof(FP_POOL) / sizeof(FP_POOL[0]),
  .callee_saved = callee_saved_reg,
  .remat_def = arm64_remat_def, .remat_use = arm64_remat_use,
  .remat_free = arm64_remat_free,
};

static void E(A64 w) { buf_u32(TXT, w); }
static int64_t here(void) { return (int64_t)TXT->len; }

static void add_fixup(int block, bool b26) {
  if (NFIXUPS == CAP_FIXUPS) {
    CAP_FIXUPS = CAP_FIXUPS ? CAP_FIXUPS * 2 : 64;
    FIXUPS = realloc(FIXUPS, sizeof(Fixup) * CAP_FIXUPS);
  }
  FIXUPS[NFIXUPS++] = (Fixup){here(), block, b26};
}

static void b_block(int block) {
  add_fixup(block, true);
  E(a64_b(0));
}
static void bcond_block(int cond, int block) {
  add_fixup(block, false);
  E(a64_bcond(cond, 0));
}
static void cbz_block(bool x, bool nz, int rt, int block) {
  add_fixup(block, false);
  E(a64_cbz(x, nz, rt, 0));
}
// Backward conditional branch to an already emitted position (inside one IR instruction).
static void bcond_back(int cond, int64_t target) { E(a64_bcond(cond, (int32_t)((target - here()) / 4))); }

static int log2_size(int size) {
  switch (size) {
  case 1: return 0;
  case 2: return 1;
  case 4: return 2;
  case 8: return 3;
  case 16: return 4;
  }
  error("internal error: bad access size %d in arm64 emitter", size);
}

// rd = value (any 64-bit constant) with the shortest movz/movn/movk sequence.
static void mov_imm(int rd, int64_t value) {
  uint64_t v = (uint64_t)value;
  int cnt0 = 0, cntF = 0;
  for (int i = 0; i < 4; i++) {
    uint64_t h = (v >> (16 * i)) & 0xFFFF;
    if (h == 0)
      cnt0++;
    if (h == 0xFFFF)
      cntF++;
  }
  if (cntF > cnt0) {
    int first = -1;
    for (int i = 0; i < 4 && first < 0; i++)
      if (((v >> (16 * i)) & 0xFFFF) != 0xFFFF)
        first = i;
    if (first < 0) {
      E(a64_movn(true, rd, 0, 0));
      return;
    }
    uint32_t h = (uint32_t)((v >> (16 * first)) & 0xFFFF);
    E(a64_movn(true, rd, (~h) & 0xFFFF, first));
    for (int i = 0; i < 4; i++) {
      uint32_t lane = (uint32_t)((v >> (16 * i)) & 0xFFFF);
      if (i != first && lane != 0xFFFF)
        E(a64_movk(true, rd, lane, i));
    }
    return;
  }
  int first = -1;
  for (int i = 0; i < 4 && first < 0; i++)
    if (((v >> (16 * i)) & 0xFFFF) != 0)
      first = i;
  if (first < 0) {
    E(a64_movz(true, rd, 0, 0));
    return;
  }
  E(a64_movz(true, rd, (uint32_t)((v >> (16 * first)) & 0xFFFF), first));
  for (int i = first + 1; i < 4; i++) {
    uint32_t lane = (uint32_t)((v >> (16 * i)) & 0xFFFF);
    if (lane)
      E(a64_movk(true, rd, lane, i));
  }
}

// rd = rn + off (rn may be SP). Large offsets go through x17.
static void add_imm(int rd, int rn, int64_t off) {
  if (off == 0) {
    if (rd != rn)
      E(a64_addsub_imm(true, false, false, rd, rn, 0, false));
    return;
  }
  bool neg = off < 0;
  uint64_t mag = neg ? (uint64_t)(-(off + 1)) + 1 : (uint64_t)off;
  if (mag <= 4095) {
    E(a64_addsub_imm(true, neg, false, rd, rn, (uint32_t)mag, false));
    return;
  }
  if (mag <= 4095u * 4096u && (mag & 4095) == 0) {
    E(a64_addsub_imm(true, neg, false, rd, rn, (uint32_t)(mag >> 12), true));
    return;
  }
  mov_imm(X17, off);
  E(a64_addsub_uxtx(true, false, rd, rn, X17));
}

// rd = rn + (rm << log2(scale)). rn may be SP. scale is 1, 2, 4 or 8.
static void add_scaled(int rd, int rn, int rm, int scale) {
  E(a64_add_lsl_ext(rd, rn, rm, log2_size(scale)));
}

// Opcode of an integer load or store of `size` bytes. A signed narrow load
// always produces a 64-bit result (the low 32 bits are right for I32 users).
static uint32_t gp_mem_op(int size, bool sgn, bool store) {
  switch (size) {
  case 1: return store ? MEM_STRB : sgn ? MEM_LDRSB64 : MEM_LDRB;
  case 2: return store ? MEM_STRH : sgn ? MEM_LDRSH64 : MEM_LDRH;
  case 4: return store ? MEM_STRW : sgn ? MEM_LDRSW : MEM_LDRW;
  default: return store ? MEM_STRX : MEM_LDRX;
  }
}

// Opcode of an FP load or store of `size` bytes: 4 (s), 8 (d) or 16 (q, V128).
static uint32_t fp_mem_op(int size, bool store) {
  if (size == 16)
    return store ? MEM_STRQ : MEM_LDRQ;
  if (size == 2)
    return store ? MEM_STRHF : MEM_LDRHF;
  if (size == 4)
    return store ? MEM_STRS : MEM_LDRS;
  return store ? MEM_STRD : MEM_LDRD;
}

// Load or store [rn + off] with an unsigned scaled, unscaled or large offset
// (large offsets go through x17, which the caller must not be using).
static void mem_imm(uint32_t op, int size, int rt, int rn, int64_t off) {
  int scale = log2_size(size);
  if (off >= 0 && off % size == 0 && off / size < 4096)
    E(a64_ldst_uimm(op, scale, rt, rn, (uint32_t)off));
  else if (off >= -256 && off <= 255)
    E(a64_ldst_unscaled(op, rt, rn, off));
  else {
    add_imm(X17, rn, off);
    E(a64_ldst_uimm(op, scale, rt, X17, 0));
  }
}

// Load or store [base, idx{, lsl #log2 size}] when idx >= 0, else [base + off].
static void mem_access(uint32_t op, int size, int rt, int base, int64_t off, int idx, bool shifted) {
  if (idx >= 0)
    E(a64_ldst_reg(op, rt, base, idx, shifted));
  else
    mem_imm(op, size, rt, base, off);
}

// Integer load of `size` bytes from [rn + off] into rt. An offset outside the
// immediate forms is formed in rt itself (it is overwritten by the load), not
// in x17, which may hold a live operand (an index, for example).
static void ld_gp(int size, bool is_signed, int rt, int rn, int64_t off) {
  uint32_t op = gp_mem_op(size, is_signed, false);
  bool fits = (off >= 0 && off % size == 0 && off / size < 4096) || (off >= -256 && off <= 255);
  if (fits || rt == XZR) {
    mem_imm(op, size, rt, rn, off);
    return;
  }
  bool neg = off < 0;
  uint64_t mag = neg ? (uint64_t)(-(off + 1)) + 1 : (uint64_t)off;
  if (mag <= 4095) {
    E(a64_addsub_imm(true, neg, false, rt, rn, (uint32_t)mag, false));
    E(a64_ldst_uimm(op, log2_size(size), rt, rt, 0));
  } else {
    mov_imm(rt, off);
    E(a64_ldst_reg(op, rt, rn, rt, false));
  }
}

// Integer store of `size` bytes. rt may be XZR (31) to store zeros.
static void st_gp(int size, int rt, int rn, int64_t off) { mem_imm(gp_mem_op(size, false, true), size, rt, rn, off); }

// FP load/store of 4 (s) or 8 (d) bytes.
static void ld_fp(int size, int rt, int rn, int64_t off) { mem_imm(fp_mem_op(size, false), size, rt, rn, off); }
static void st_fp(int size, int rt, int rn, int64_t off) { mem_imm(fp_mem_op(size, true), size, rt, rn, off); }

// Address of a global object or function into rd. Same rules as
// codegen_arm64.c's global_addr: static, hidden, protected or .L symbols that
// are defined here use adrp + add; everything else goes through the GOT.
static void sym_addr(int rd, Obj *var) {
  char *name = obj_symbol_name(var);
  ObjSymbol *sym = obj_symbol(OUT, name);
  bool local = (var->is_static || var->is_hidden || var->is_protected || exe_variable(var) || startswith(name, ".L")) &&
               var->is_definition;
  if (local) {
    obj_reloc(SEC, here(), R_AARCH64_ADR_PREL_PG_HI21, sym, 0);
    E(a64_adr(true, rd, 0));
    obj_reloc(SEC, here(), R_AARCH64_ADD_ABS_LO12_NC, sym, 0);
    E(a64_addsub_imm(true, false, false, rd, rd, 0, false));
  } else {
    obj_reloc(SEC, here(), R_AARCH64_ADR_GOT_PAGE, sym, 0);
    E(a64_adr(true, rd, 0));
    obj_reloc(SEC, here(), R_AARCH64_LD64_GOT_LO12_NC, sym, 0);
    E(a64_ldst_uimm(MEM_LDRX, 3, rd, rd, 0));
  }
}

static void mov_gp(bool x, int rd, int rs) {
  if (rd != rs)
    E(a64_logic_reg(LOG_ORR, x, rd, XZR, rs));
}

static void mov_fp(int rd, int rs) {
  if (rd != rs)
    E(a64_fmov_reg(true, rd, rs));
}

// Whole 128-bit copy (the V128 form of a move: orr vD.16b, vN.16b, vN.16b).
static void mov_vec(int rd, int rs) {
  if (rd != rs)
    E(a64_vop3(V_ORR, rd, rs, rs));
}

//
// 3. Locations of vregs and the scratch protocol
//

static IrLoc *loc_of(int v) {
  IrLoc *l = &F->vregs[v].loc;
  if (l->kind == IRL_NONE)
    error("internal error: vreg %d has no location in arm64 emitter (%s)", v, F->fn->name);
  return l;
}

static int64_t slot_off(int slot) { return F->slots[slot].offset; }

// Defining IR_CONST / IR_ADDR of each IRL_REMAT vreg (NULL for the others).
static IrInst **RDEF;

static bool is_zero_vreg(int v) {
  return ZSTAMP[v] == ZBLK ||
         (F->vregs[v].loc.kind == IRL_REMAT && RDEF[v]->op == IR_CONST && RDEF[v]->imm == 0);
}

// rd = the value of remat vreg v (the same code as its definition; uses rd only).
static void remat_into(int v, int rd) {
  IrInst *d = RDEF[v];
  if (d->op == IR_CONST) {
    mov_imm(rd, d->imm);
    return;
  }
  IrAddr *ad = &d->addr;
  if (ad->kind == IRA_SLOT) {
    int64_t off = slot_off(ad->slot) + ad->offset;
    if (off >= -4095 && off <= 4095) {
      add_imm(rd, BASE, off);
    } else {
      mov_imm(rd, off);   // add_imm would use x17
      E(a64_addsub_uxtx(true, false, rd, BASE, rd));
    }
    return;
  }
  sym_addr(rd, ad->sym);
  add_imm(rd, rd, ad->offset);
}

// Register holding an integer vreg: its own register, or `scratch` after a load.
static int gp_src(int v, int scratch) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_REG)
    return l->reg;
  if (l->kind == IRL_REMAT) {
    remat_into(v, scratch);
    return scratch;
  }
  ld_gp(8, false, scratch, BASE, slot_off(l->slot));
  return scratch;
}

// Register that receives an integer result; gp_done stores it when spilled.
static int gp_dst(int v) {
  IrLoc *l = loc_of(v);
  return l->kind == IRL_REG ? l->reg : X0;
}

static void gp_done(int v, int reg) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_SPILL)
    st_gp(8, reg, BASE, slot_off(l->slot));
}

// Bytes of the spill slot of an fp-class vreg: 16 for a V128, else 8.
static int fp_spill_size(int v) { return irt_is_vec(F->vregs[v].type) ? 16 : 8; }

static int fp_src(int v, int scratch) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_REG)
    return l->reg;
  ld_fp(fp_spill_size(v), scratch, BASE, slot_off(l->slot));
  return scratch;
}

static int fp_dst(int v) {
  IrLoc *l = loc_of(v);
  return l->kind == IRL_REG ? l->reg : V31;
}

static void fp_done(int v, int reg) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_SPILL)
    st_fp(fp_spill_size(v), reg, BASE, slot_off(l->slot));
}

// Copies vreg v into the fixed register dst (an argument register).
static void load_reg(int v, bool fp, int dst) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_REG) {
    if (irt_is_vec(F->vregs[v].type))
      mov_vec(dst, l->reg);
    else if (fp)
      mov_fp(dst, l->reg);
    else
      mov_gp(true, dst, l->reg);
  } else if (l->kind == IRL_REMAT) {
    remat_into(v, dst);
  } else if (fp) {
    ld_fp(fp_spill_size(v), dst, BASE, slot_off(l->slot));
  } else {
    ld_gp(8, false, dst, BASE, slot_off(l->slot));
  }
}

static int int_cc(IrCond c) {
  switch (c) {
  case IRC_EQ: return CC_EQ;
  case IRC_NE: return CC_NE;
  case IRC_SLT: return CC_LT;
  case IRC_SLE: return CC_LE;
  case IRC_SGT: return CC_GT;
  case IRC_SGE: return CC_GE;
  case IRC_ULT: return CC_CC;
  case IRC_ULE: return CC_LS;
  case IRC_UGT: return CC_HI;
  case IRC_UGE: return CC_CS;
  // Floating point. The NZCV flags of an unordered FCMP are N=0 Z=0 C=1 V=1,
  // so MI, LS, GT and GE are false for NaN while NE is true, as C requires.
  case IRC_FEQ: return CC_EQ;
  case IRC_FNE: return CC_NE;
  case IRC_FLT: return CC_MI;
  case IRC_FLE: return CC_LS;
  case IRC_FGT: return CC_GT;
  case IRC_FGE: return CC_GE;
  }
  error("internal error: bad condition in arm64 emitter");
}

//
// 4. Calls, parameters and frame layout
//

// AAPCS64 alignment of a composite for argument passing: the largest alignment
// of its members (as codegen_arm64.c's arg_align).
static int agg_align(Type *ty) {
  if (ty->kind == TY_ARRAY)
    return ty->base->align ? ty->base->align : 1;
  if (ty->kind != TY_STRUCT && ty->kind != TY_UNION)
    return ty->align ? ty->align : 1;
  int a = 1;
  for (Member *m = ty->members; m; m = m->next) {
    int ma = m->align > 0 ? m->align : agg_align(m->ty);
    if (ma > a)
      a = ma;
  }
  return a;
}

// Counts the scalar leaves of an HFA (float or double members of one kind, or
// vectors of one size, whose kind is VEC_LEAF + the size). Long double never
// reaches the IR, so it is not an HFA element here.
enum { VEC_LEAF = 32 };
static bool hfa_scan(Type *ty, int *kind, int *count) {
  switch (ty->kind) {
  case TY_HALF:
  case TY_FLOAT:
  case TY_DOUBLE:
  case TY_VECTOR: {
    int k = ty->kind == TY_VECTOR ? VEC_LEAF + ty->size : ty->kind == TY_HALF ? 2 : ty->kind == TY_FLOAT ? 4 : 8;
    if (*kind && *kind != k)
      return false;
    *kind = k;
    (*count)++;
    return *count <= 4;
  }
  case TY_ARRAY:
    if (ty->array_len <= 0)
      return false;
    for (int i = 0; i < ty->array_len; i++)
      if (!hfa_scan(ty->base, kind, count))
        return false;
    return true;
  case TY_STRUCT:
    if (!ty->members)
      return false;
    for (Member *m = ty->members; m; m = m->next)
      if (!hfa_scan(m->ty, kind, count))
        return false;
    return true;
  case TY_UNION: {   // as many as its largest member has
    int start = *count, most = 0;
    for (Member *m = ty->members; m; m = m->next) {
      *count = start;
      if (!hfa_scan(m->ty, kind, count))
        return false;
      most = MAX(most, *count);
    }
    *count = most;
    return most > start;
  }
  }
  return false;
}

// Returns the number of members (1..4) if ty is an HFA, else 0; *esz is the
// member size. The members must fill the type (no padding, no aligned() pad).
static int agg_hfa(Type *ty, int *esz) {
  if (ty->kind != TY_STRUCT && ty->kind != TY_UNION && ty->kind != TY_ARRAY)
    return 0;
  int kind = 0, count = 0;
  if (!hfa_scan(ty, &kind, &count) || count == 0)
    return 0;
  kind %= VEC_LEAF;
  if (ty->size != count * kind)
    return 0;
  *esz = kind;
  return count;
}

// Returned through memory (x8): a composite over 16 bytes that is not an HFA.
static bool agg_indirect(Type *ty) {
  int esz = 0;
  return ty->size > 16 && agg_hfa(ty, &esz) == 0;
}

// AAPCS64 argument classification (B.1-B.5, C.1-C.17) for scalars and for
// composites passed by value (aggr[i] != NULL; types[i] is then I64, the
// address). Integers in x0..x7, floats in v0..v7, composites in x registers,
// HFAs in v registers, larger composites by reference (their address in an x
// register or stack slot), the rest on the stack in argument order. Returns
// the stack bytes needed. aggr may be NULL (no composite arguments). With sret,
// the first is the address of a C++ class result, which goes in x8.
static int64_t classify_args(int n, const IrType *types, Type **aggr, bool sret, ArgLoc *out) {
  int ngrn = 0, nsrn = 0;
  int64_t nsaa = 0;
  for (int i = 0; i < n; i++) {
    ArgLoc *L = &out[i];
    memset(L, 0, sizeof(*L));
    if (sret && !i) {
      L->reg = X8;
      L->nregs = 1;
      continue;
    }
    Type *ty = aggr ? aggr[i] : NULL;
    if (!ty) {
      bool fp = irt_is_fp(types[i]);
      L->fp = fp;
      L->nregs = 1;
      if (fp && nsrn < 8) {
        L->reg = nsrn++;
      } else if (!fp && ngrn < 8) {
        L->reg = ngrn++;
      } else {
        int64_t size = irt_is_vec(types[i]) ? 16 : 8;
        L->stack = true;
        L->off = nsaa = align_to(nsaa, size);
        nsaa += size;
      }
      continue;
    }
    L->aggr = ty;
    L->size = ty->size;
    if (ty->size == 0) {
      L->none = true;
      L->nregs = 0;
      continue;
    }
    bool align16 = agg_align(ty) >= 16;
    int esz = 0;
    int hfa = agg_hfa(ty, &esz);
    if (hfa && nsrn + hfa <= 8) {
      L->fp = true;
      L->reg = nsrn;
      L->nregs = hfa;
      L->esz = esz;
      nsrn += hfa;
      continue;
    }
    if (!hfa && ty->size > 16) {
      // By reference: the caller's copy's address is passed as an integer.
      L->byref = true;
      L->nregs = 1;
      if (ngrn < 8) {
        L->reg = ngrn++;
        continue;
      }
      L->stack = true;
      L->off = nsaa = align_to(nsaa, 8);
      nsaa += 8;
      continue;
    }
    if (hfa) {
      // Does not fit in the SIMD registers: the HFA goes on the stack as a
      // whole, and NSRN is set to 8 (C.5 / C.13).
      nsrn = 8;
    } else {
      int words = ((int)ty->size + 7) / 8;
      if (align16 && (ngrn & 1))
        ngrn++;
      if (ngrn + words <= 8) {
        L->reg = ngrn;
        L->nregs = words;
        ngrn += words;
        continue;
      }
      ngrn = 8;   // C.11: a composite that does not fit leaves NGRN at 8
    }
    // Stack composite (HFA or not): aligned to its alignment, size rounded to 8.
    L->stack = true;
    nsaa = align_to(nsaa, align16 ? 16 : 8);
    L->off = nsaa;
    nsaa += align_to((uint64_t)ty->size, 8);
  }
  return nsaa;
}

// Classifies the arguments of a call and lays out the outgoing area: stack
// arguments first, then one 16-byte aligned copy for each by-reference
// composite. Returns the outgoing bytes needed.
static ArgLoc *call_locs(IrInst *in, int64_t *outgoing) {
  int n = in->nargs;
  IrType *types = xcalloc(n ? n : 1, sizeof(IrType));
  Type **aggr = xcalloc(n ? n : 1, sizeof(Type *));
  ArgLoc *locs = xcalloc(n ? n : 1, sizeof(ArgLoc));
  for (int i = 0; i < n; i++) {
    types[i] = in->args[i].type;
    aggr[i] = in->args[i].aggr;
  }
  int64_t cur = align_to((uint64_t)classify_args(n, types, aggr, in->is_sret, locs), 16);
  for (int i = 0; i < n; i++)
    if (locs[i].byref) {
      locs[i].copy = cur;
      cur += align_to((uint64_t)locs[i].size, 16);
    }
  *outgoing = cur;
  return locs;
}

// Copies n bytes from [sb + soff] to [db + doff] in chunks of 8, 4, 2, 1 using
// tmp as the only temporary (no argument register is touched).
static bool pair_off(int64_t off) { return !(off & 7) && off >= -512 && off <= 504; }

static void copy_bytes(int tmp, int db, int64_t doff, int sb, int64_t soff, int64_t n) {
  // By pairs, not in a q register: that would wait for the stores of the members.
  if (tmp == X16 && db != X17 && sb != X17)
    for (; n >= 16 && pair_off(doff) && pair_off(soff); n -= 16, doff += 16, soff += 16) {
      E(a64_pair(true, 0, X16, X17, sb, soff));
      E(a64_pair(false, 0, X16, X17, db, doff));
    }
  for (int sz = 8; sz; sz >>= 1)
    for (; n >= sz; n -= sz, doff += sz, soff += sz) {
      ld_gp(sz, false, tmp, sb, soff);
      st_gp(sz, tmp, db, doff);
    }
}

// Size of the next piece of a run with `left` bytes still to go: the largest of
// 8, 4, 2, 1 that fits. Starting at 0, each piece's offset is a multiple of its
// size, so every access is naturally aligned relative to the run's start.
static int64_t piece_size(int64_t left) {
  return left >= 8 ? 8 : left >= 4 ? 4 : left >= 2 ? 2 : 1;
}

// rd = the n (1..8) bytes at [base + off], zero-extended. x16 is the only
// temporary, so rd may be an argument register. base must not be x16.
static void load_bytes(int rd, int base, int64_t off, int64_t n) {
  for (int64_t pos = 0; pos < n;) {
    int64_t p = piece_size(n - pos);
    if (pos == 0) {
      ld_gp((int)p, false, rd, base, off);
    } else {
      ld_gp((int)p, false, X16, base, off + pos);
      E(a64_bfm(BF_UBFM, true, X16, X16, (64 - 8 * pos) & 63, 63 - 8 * pos));   // lsl x16, x16, #8*pos
      E(a64_logic_reg(LOG_ORR, true, rd, rd, X16));
    }
    pos += p;
  }
}

// Stores the low n (1..8) bytes of rs to [base + off]. rs is not changed; x16
// is the only temporary.
static void store_bytes(int rs, int base, int64_t off, int64_t n) {
  for (int64_t pos = 0; pos < n;) {
    int64_t p = piece_size(n - pos);
    int src = rs;
    if (pos) {
      E(a64_bfm(BF_UBFM, true, X16, rs, 8 * pos, 63));   // lsr x16, rs, #8*pos
      src = X16;
    }
    st_gp((int)p, src, base, off + pos);
    pos += p;
  }
}

// Picks the frame shape, the callee-saved registers the allocation uses, and
// the offsets of the saves, the slots and the incoming stack arguments.
static void layout_frame(void) {
  bool used_int[32] = {false}, used_fp[32] = {false};
  for (int v = 0; v < F->nvregs; v++) {
    IrLoc *l = &F->vregs[v].loc;
    if (l->kind != IRL_REG)
      continue;
    if (irt_is_fp(F->vregs[v].type)) {
      if (callee_saved_reg(l->reg, true))
        used_fp[l->reg] = true;
    } else if (callee_saved_reg(l->reg, false)) {
      used_int[l->reg] = true;
    }
  }
  uint32_t asm_regs[2] = {0};
  bool has_call = false;
  bool *slot_used = calloc(F->nslots + 1, sizeof(bool));
  for (int b = 0; b < F->nblocks; b++)
    for (int i = 0; i < F->blocks[b]->ninsts; i++)
      if (F->blocks[b]->insts[i].op == IR_ASM) {
        ir_asm_frame(&F->blocks[b]->insts[i], asm_regs, slot_used);
        has_call |= ir_asm_calls(&F->blocks[b]->insts[i]);
      }
  for (int r = 0; r < 32; r++) {
    used_int[r] |= asm_regs[0] >> r & 1 && callee_saved_reg(r, false);
    used_fp[r] |= asm_regs[1] >> r & 1 && callee_saved_reg(r, true);
  }
  NSAVED = 0;
  for (int r = 0; r < 32; r++)
    NSAVED += used_int[r] + used_fp[r];
  SAVED = xcalloc(NSAVED ? NSAVED : 1, sizeof(SavedReg));
  int k = 0;
  for (int r = 0; r < 32; r++)
    if (used_int[r])
      SAVED[k++] = (SavedReg){r, false, 0};
  for (int r = 0; r < 32; r++)
    if (used_fp[r])
      SAVED[k++] = (SavedReg){r, true, 0};

  int64_t outgoing = 0;
  for (int b = 0; b < F->nblocks; b++)
    for (int i = 0; i < F->blocks[b]->ninsts; i++) {
      IrInst *in = &F->blocks[b]->insts[i];
      if (in->op == IR_CXMUL || in->op == IR_TLSADDR)
        has_call = true;
      if (in->op != IR_CALL)
        continue;
      has_call = true;
      int64_t need;
      call_locs(in, &need);
      if (need > outgoing)
        outgoing = need;
    }

  int own[] = {X8_SLOT, ADDR_SLOT, CXMUL_SLOT};
  for (int i = 0; i < 3; i++)
    if (own[i] >= 0)
      slot_used[own[i]] = true;
  int *order = malloc(sizeof(int) * (F->nslots + 1));
  int nslots = ir_slot_order(F, slot_used, order);
  free(slot_used);

  // Slot placement for the three frame shapes that have one. "Up" places the
  // slots from `start` upward (sp- or x29-relative, positive offsets); "down"
  // places them below x29 (negative offsets) and returns the locals size.
  if (!has_call && nslots == 0 && NSAVED == 0) {
    FRAME_MODE = FM_NONE;
    BASE = SP;
    FRAME_SIZE = 0;
    PARAM_OFF = 0;
  } else if (!has_call) {
    FRAME_MODE = FM_LEAF;
    BASE = SP;
    for (int i = 0; i < NSAVED; i++)
      SAVED[i].off = 8 * (int64_t)i;
    int64_t cur = 8 * (int64_t)NSAVED;
    for (int k = 0; k < nslots; k++) {
      IrSlot *sl = &F->slots[order[k]];
      int64_t align = sl->align < 1 ? 1 : sl->align > 16 ? 16 : sl->align;
      sl->offset = (int64_t)align_to((uint64_t)cur, (uint64_t)align);
      cur = sl->offset + sl->size;
    }
    FRAME_SIZE = (int64_t)align_to((uint64_t)cur, 16);
    PARAM_OFF = FRAME_SIZE;
  } else {
    // Bottom shape: locals from x29 + 16 up to x29 + FRAME (the record is the
    // first 16 bytes, at x29). Only with no outgoing stack arguments.
    int64_t up = 16 + 8 * (int64_t)NSAVED;
    for (int k = 0; k < nslots; k++) {
      IrSlot *sl = &F->slots[order[k]];
      int64_t align = sl->align < 1 ? 1 : sl->align > 16 ? 16 : sl->align;
      up = (int64_t)align_to((uint64_t)up, (uint64_t)align) + sl->size;
    }
    int64_t bottom_frame = (int64_t)align_to((uint64_t)up, 16);
    if (outgoing == 0 && bottom_frame <= 496) {
      FRAME_MODE = FM_BOTTOM;
      BASE = FP;
      for (int i = 0; i < NSAVED; i++)
        SAVED[i].off = 16 + 8 * (int64_t)i;
      int64_t cur = 16 + 8 * (int64_t)NSAVED;
      for (int k = 0; k < nslots; k++) {
        IrSlot *sl = &F->slots[order[k]];
        int64_t align = sl->align < 1 ? 1 : sl->align > 16 ? 16 : sl->align;
        sl->offset = (int64_t)align_to((uint64_t)cur, (uint64_t)align);
        cur = sl->offset + sl->size;
      }
      FRAME_SIZE = bottom_frame;
      PARAM_OFF = FRAME_SIZE;
    } else {
      // Top shape: x29 = sp + FRAME - 16; locals below x29; outgoing arguments
      // at [sp, sp + O).
      FRAME_MODE = FM_TOP;
      BASE = FP;
      for (int i = 0; i < NSAVED; i++)
        SAVED[i].off = -8 * (int64_t)(i + 1);
      int64_t cur = 8 * (int64_t)NSAVED;
      for (int k = 0; k < nslots; k++) {
        IrSlot *sl = &F->slots[order[k]];
        int64_t align = sl->align < 1 ? 1 : sl->align > 16 ? 16 : sl->align;
        cur = (int64_t)align_to((uint64_t)(cur + sl->size), (uint64_t)align);
        sl->offset = -cur;
      }
      FRAME_SIZE = (int64_t)align_to((uint64_t)(16 + cur + align_to((uint64_t)outgoing, 16)), 16);
      PARAM_OFF = 16;
    }
  }
  free(order);

  PARAM_LOC = xcalloc(F->nparams ? F->nparams : 1, sizeof(ArgLoc));
  classify_args(F->nparams, F->param_types, F->param_aggr, F->fn->ty->is_sret, PARAM_LOC);
}

//
// 5. Instructions
//

// The compare that the flags already answer (emit_atomic).
static const IrInst *FLAGS_FOR;

static void emit_flags(IrInst *in) {
  if (in == FLAGS_FOR)
    return;
  if (irt_is_fp(in->type)) {
    int fa = fp_src(in->a.vreg, V0);
    int fb = fp_src(in->b.vreg, V1);
    E(a64_fcmp(in->type == IRT_F64, fa, fb));
    return;
  }
  bool x = in->type == IRT_I64;
  int ra = gp_src(in->a.vreg, X16);
  if (in->b.kind == IRO_IMM) {
    if (in->b.imm >= 0 && in->b.imm <= 4095) {
      E(a64_addsub_imm(x, true, true, XZR, ra, (uint32_t)in->b.imm, false));
      return;
    }
    mov_imm(X17, in->b.imm);
    E(a64_addsub_reg(x, true, true, XZR, ra, X17));
    return;
  }
  if (is_zero_vreg(in->b.vreg)) {
    E(a64_addsub_reg(x, true, true, XZR, ra, XZR));
    return;
  }
  int rb = gp_src(in->b.vreg, X17);
  E(a64_addsub_reg(x, true, true, XZR, ra, rb));
}

// rd = ra + imm (or -imm) in one instruction when the immediate encodes.
static bool addsub_imm(bool x, bool sub, int rd, int rn, int64_t v) {
  if (v < 0 && v >= -4095) {
    v = -v;
    sub = !sub;
  }
  if (v >= 0 && v <= 4095) {
    E(a64_addsub_imm(x, sub, false, rd, rn, (uint32_t)v, false));
    return true;
  }
  if (v > 4095 && v <= 4095 * 4096 && (v & 4095) == 0) {
    E(a64_addsub_imm(x, sub, false, rd, rn, (uint32_t)(v >> 12), true));
    return true;
  }
  return false;
}

// rd = ra * m for m = 2^k + 1 (one add with a shifted operand, rd = ra +
// ra << k) and m = 2^k - 1, k >= 2 (rd = ra - ra << k, then rd = -rd). The
// second form reads ra before it writes rd, so rd may be ra. Returns false
// for other constants.
static bool mul_small_imm(bool x, int rd, int ra, int64_t m) {
  if (m < 3)
    return false;
  int maxk = x ? 62 : 31;
  uint64_t u = (uint64_t)m;
  if (((u - 1) & (u - 2)) == 0 && (u - 1) >= 2 && (u - 1) <= (1ULL << maxk)) {
    E(a64_addsub_lsl(x, false, rd, ra, ra, __builtin_ctzll(u - 1)));
    return true;
  }
  if (((u + 1) & u) == 0 && (u + 1) >= 8 && (u + 1) <= (1ULL << maxk)) {
    int k = __builtin_ctzll(u + 1);
    E(a64_addsub_lsl(x, true, rd, ra, ra, k));
    E(a64_addsub_reg(x, true, false, rd, XZR, rd));   // neg rd, rd
    return true;
  }
  return false;
}

static bool logic_imm(IrOp op, bool x, int rd, int rn, int64_t v) {
  int n, immr, imms;
  if (!bitmask_encode((uint64_t)v, x, &n, &immr, &imms))
    return false;
  int k = op == IR_AND ? LOG_AND : op == IR_OR ? LOG_ORR : LOG_EOR;
  E(a64_logic_imm(k, x, rd, rn, n, immr, imms));
  return true;
}

// Shift by a constant: UBFM/SBFM forms. The count is taken modulo the width.
static void shift_imm(IrOp op, bool x, int rd, int rn, int64_t v) {
  int w = x ? 64 : 32;
  int s = (int)(v & (w - 1));
  if (op == IR_SHL)
    E(a64_bfm(BF_UBFM, x, rd, rn, (w - s) & (w - 1), w - 1 - s));
  else if (op == IR_SHR)
    E(a64_bfm(BF_UBFM, x, rd, rn, s, w - 1));
  else
    E(a64_bfm(BF_SBFM, x, rd, rn, s, w - 1));
}

// rd = ra <op> rb for register operands. Remainders compute the quotient
// into x0 first, then MSUB, so rd may alias an operand.
static void binop_reg(IrOp op, bool x, int rd, int ra, int rb) {
  switch (op) {
  case IR_ADD: E(a64_addsub_reg(x, false, false, rd, ra, rb)); break;
  case IR_SUB: E(a64_addsub_reg(x, true, false, rd, ra, rb)); break;
  case IR_MUL: E(a64_mul(x, rd, ra, rb)); break;
  case IR_SDIV: E(a64_div(x, true, rd, ra, rb)); break;
  case IR_UDIV: E(a64_div(x, false, rd, ra, rb)); break;
  case IR_SREM:
    E(a64_div(x, true, X0, ra, rb));
    E(a64_madd(x, true, rd, X0, rb, ra));
    break;
  case IR_UREM:
    E(a64_div(x, false, X0, ra, rb));
    E(a64_madd(x, true, rd, X0, rb, ra));
    break;
  case IR_AND: E(a64_logic_reg(LOG_AND, x, rd, ra, rb)); break;
  case IR_OR: E(a64_logic_reg(LOG_ORR, x, rd, ra, rb)); break;
  case IR_XOR: E(a64_logic_reg(LOG_EOR, x, rd, ra, rb)); break;
  case IR_SHL: E(a64_shiftv(SH_LSL, x, rd, ra, rb)); break;
  case IR_SHR: E(a64_shiftv(SH_LSR, x, rd, ra, rb)); break;
  case IR_SAR: E(a64_shiftv(SH_ASR, x, rd, ra, rb)); break;
  default: error("internal error: bad integer op in arm64 emitter");
  }
}

static void emit_int_binop(IrInst *in) {
  bool x = in->type == IRT_I64;
  int rd = gp_dst(in->dst);
  int ra = gp_src(in->a.vreg, X16);
  if (in->b.kind == IRO_IMM) {
    int64_t v = in->b.imm;
    bool done = false;
    switch (in->op) {
    case IR_ADD: done = addsub_imm(x, false, rd, ra, v); break;
    case IR_SUB: done = addsub_imm(x, true, rd, ra, v); break;
    case IR_AND: case IR_OR: case IR_XOR: done = logic_imm(in->op, x, rd, ra, v); break;
    case IR_MUL: done = mul_small_imm(x, rd, ra, v); break;
    case IR_SHL: case IR_SHR: case IR_SAR:
      shift_imm(in->op, x, rd, ra, v);
      done = true;
      break;
    default: break;
    }
    if (!done) {
      mov_imm(X17, v);
      binop_reg(in->op, x, rd, ra, X17);
    }
  } else {
    int rb = is_zero_vreg(in->b.vreg) ? XZR : gp_src(in->b.vreg, X17);
    if (rb == XZR && (in->op == IR_ADD || in->op == IR_SUB || in->op == IR_OR || in->op == IR_XOR ||
                      in->op == IR_SHL || in->op == IR_SHR || in->op == IR_SAR)) {
      // x OP 0 == x for these; the zero register is a valid rm for add/sub/logic.
      if (in->op == IR_SUB)
        E(a64_addsub_reg(x, true, false, rd, ra, XZR));
      else if (in->op == IR_ADD)
        E(a64_addsub_reg(x, false, false, rd, ra, XZR));
      else if (in->op == IR_XOR)
        E(a64_logic_reg(LOG_EOR, x, rd, ra, XZR));
      else if (in->op == IR_OR)
        E(a64_logic_reg(LOG_ORR, x, rd, ra, XZR));
      else
        mov_gp(true, rd, ra);
    } else {
      binop_reg(in->op, x, rd, ra, rb);
    }
  }
  gp_done(in->dst, rd);
}

// Bit operations (IR_CLZ, IR_CTZ, IR_POPCNT, IR_BSWAP), as the direct backend
// does them. POPCNT moves the value to d0 and sums its bytes with CNT/ADDV.
static void emit_bitop(IrInst *in) {
  bool x = in->type == IRT_I64;
  int ra = gp_src(in->a.vreg, X16);
  int rd = gp_dst(in->dst);
  switch (in->op) {
  case IR_CLZ:
    E(a64_clz(x, rd, ra));
    break;
  case IR_CTZ:
    E(a64_rbit(x, rd, ra));
    E(a64_clz(x, rd, rd));
    break;
  case IR_BSWAP:
    E(a64_rev(x, rd, ra));
    break;
  default: // IR_POPCNT
    if (!x) {
      // Zero-extend the 32-bit operand (its upper half is undefined).
      E(a64_logic_reg(LOG_ORR, false, X16, XZR, ra));
      ra = X16;
    }
    E(a64_fmov_to_fp(true, V0, ra));
    E(a64_cnt8b(V0, V0));
    E(a64_addv8b(V0, V0));
    E(a64_umov_b0(rd, V0));
    break;
  }
  gp_done(in->dst, rd);
}

// IR_ADDO / IR_SUBO / IR_MULO (see ir.h). The flags of adds/subs give the
// overflow of 32- and 64-bit add and sub directly; the multiplications compare
// the high part of the exact product with the sign (or zero) extension of
// the low part. Scratch: x0 (product or high part), x16 and x17 (operands).
static void emit_ovf(IrInst *in) {
  bool x = in->type == IRT_I64;
  bool sgn = in->is_signed;
  int rd = gp_dst(in->dst);
  int ra = gp_src(in->a.vreg, X16);
  if (in->op == IR_MULO) {
    int rb;
    if (in->b.kind == IRO_IMM) {
      mov_imm(X17, in->b.imm);
      rb = X17;
    } else {
      rb = is_zero_vreg(in->b.vreg) ? XZR : gp_src(in->b.vreg, X17);
    }
    if (!x) {
      if (sgn) {
        // x0 = signed 64-bit product; overflow iff x0 != sxtw(low word of x0).
        E(a64_mull(true, X0, ra, rb));
        E(a64_cmp_ext_w(true, X0, X0));
      } else {
        // x0 = unsigned 64-bit product; overflow iff the high word is nonzero.
        E(a64_mull(false, X0, ra, rb));
        E(a64_cmp_ext_w(false, X0, X0));
      }
    } else if (sgn) {
      // Overflow iff the high half differs from the sign of the low half.
      E(a64_mulh(true, X0, ra, rb));
      E(a64_mul(true, X16, ra, rb));
      E(a64_cmp_asr63(X0, X16));
    } else {
      E(a64_mulh(false, X0, ra, rb));
      E(a64_addsub_reg(true, true, true, XZR, X0, XZR));   // cmp x0, xzr
    }
    E(a64_cset(false, rd, CC_NE));
    gp_done(in->dst, rd);
    return;
  }
  bool sub = in->op == IR_SUBO;
  // Condition for an overflow: signed V, or unsigned carry (add) / borrow (sub).
  int cc = sgn ? CC_VS : (sub ? CC_CC : CC_CS);
  if (in->b.kind == IRO_IMM && in->b.imm >= 0 && in->b.imm <= 4095) {
    E(a64_addsub_imm(x, sub, true, XZR, ra, (uint32_t)in->b.imm, false));
  } else {
    int rb;
    if (in->b.kind == IRO_IMM) {
      mov_imm(X17, in->b.imm);
      rb = X17;
    } else {
      rb = is_zero_vreg(in->b.vreg) ? XZR : gp_src(in->b.vreg, X17);
    }
    E(a64_addsub_reg(x, sub, true, XZR, ra, rb));
  }
  E(a64_cset(false, rd, cc));
  gp_done(in->dst, rd);
}

// IR_SMULH / IR_UMULH: the high half of the double-width product. I64 uses
// smulh / umulh directly. I32 forms the 64-bit product of the two W operands
// (smull / umull into x0) and shifts its high word down (asr / lsr #32).
static void emit_mulh(IrInst *in) {
  bool sgn = in->op == IR_SMULH;
  int ra = gp_src(in->a.vreg, X16);
  int rb;
  if (in->b.kind == IRO_IMM) {
    mov_imm(X17, in->b.imm);
    rb = X17;
  } else {
    rb = is_zero_vreg(in->b.vreg) ? XZR : gp_src(in->b.vreg, X17);
  }
  int rd = gp_dst(in->dst);
  if (in->type == IRT_I64) {
    E(a64_mulh(sgn, rd, ra, rb));
  } else {
    E(a64_mull(sgn, X0, ra, rb));
    // The high word is the 32-bit result; its upper half is undefined anyway.
    E(a64_bfm(sgn ? BF_SBFM : BF_UBFM, true, rd, X0, 32, 63));
  }
  gp_done(in->dst, rd);
}

static void emit_fp_binop(IrInst *in) {
  bool dbl = in->type == IRT_F64;
  int fa = fp_src(in->a.vreg, V0);
  int fb = fp_src(in->b.vreg, V1);
  int fd = fp_dst(in->dst);
  int op = in->op == IR_FADD ? FOP_ADD : in->op == IR_FSUB ? FOP_SUB
         : in->op == IR_FMUL ? FOP_MUL : FOP_DIV;
  E(a64_fop(op, dbl, fd, fa, fb));
  fp_done(in->dst, fd);
}

// Writes the bit pattern of a floating constant into the result register.
static void emit_const(IrInst *in) {
  if (!irt_is_fp(in->type)) {
    if (loc_of(in->dst)->kind == IRL_REMAT)
      return;   // recomputed at its uses
    int rd = gp_dst(in->dst);
    mov_imm(rd, in->imm);
    if (in->imm == 0)
      ZSTAMP[in->dst] = ZBLK;
    gp_done(in->dst, rd);
    return;
  }
  bool dbl = in->type == IRT_F64;
  uint64_t bits;
  bits = dbl ? double_const_bits(in->fimm) : float_const_bits(in->fimm);
  int fd = fp_dst(in->dst);
  if (bits == 0) {
    E(a64_fmov_to_fp(dbl, fd, XZR));
  } else {
    mov_imm(X16, (int64_t)bits);
    E(a64_fmov_to_fp(dbl, fd, X16));
  }
  fp_done(in->dst, fd);
}

static void emit_convert(IrInst *in) {
  switch (in->op) {
  case IR_SEXT:
  case IR_ZEXT: {
    bool x = in->type == IRT_I64;
    int rs = gp_src(in->a.vreg, X16);
    int rd = gp_dst(in->dst);
    if (in->op == IR_SEXT) {
      E(a64_bfm(BF_SBFM, x, rd, rs, 0, in->bits - 1));
    } else if (in->bits == 32) {
      if (x)
        E(a64_bfm(BF_UBFM, true, rd, rs, 0, 31));   // UXTW
      else
        mov_gp(false, rd, rs);
    } else {
      E(a64_bfm(BF_UBFM, x, rd, rs, 0, in->bits - 1));
    }
    gp_done(in->dst, rd);
    break;
  }
  case IR_TRUNC: {
    int rs = gp_src(in->a.vreg, X16);
    int rd = gp_dst(in->dst);
    mov_gp(false, rd, rs);
    gp_done(in->dst, rd);
    break;
  }
  case IR_SITOF:
  case IR_UITOF: {
    int rs = gp_src(in->a.vreg, X16);
    int fd = fp_dst(in->dst);
    E(a64_cvt_int_to_fp(in->type == IRT_F64, in->from_type == IRT_I64, in->op == IR_UITOF, fd, rs));
    fp_done(in->dst, fd);
    break;
  }
  case IR_FTOSI:
  case IR_FTOUI: {
    int fs = fp_src(in->a.vreg, V0);
    int rd = gp_dst(in->dst);
    E(a64_cvt_fp_to_int(in->from_type == IRT_F64, in->type == IRT_I64, in->op == IR_FTOUI, rd, fs));
    gp_done(in->dst, rd);
    break;
  }
  case IR_FEXT:
  case IR_FTRUNC: {
    int fs = fp_src(in->a.vreg, V0);
    int fd = fp_dst(in->dst);
    E(a64_fcvt(in->op == IR_FEXT, fd, fs));
    fp_done(in->dst, fd);
    break;
  }
  case IR_BITCAST:
    if (irt_is_fp(in->from_type)) {
      int fs = fp_src(in->a.vreg, V0);
      int rd = gp_dst(in->dst);
      E(a64_fmov_from_fp(in->from_type == IRT_F64, rd, fs));
      gp_done(in->dst, rd);
    } else {
      int rs = gp_src(in->a.vreg, X16);
      int fd = fp_dst(in->dst);
      E(a64_fmov_to_fp(in->type == IRT_F64, fd, rs));
      fp_done(in->dst, fd);
    }
    break;
  default:
    error("internal error: bad conversion in arm64 emitter");
  }
}

// Resolves the address of a load or store of `size` bytes to a base register
// and a byte offset from it; with an index it yields either the register-offset
// form (*idx >= 0, *shifted when the index is scaled by the access size) or,
// when that form does not fit, a base of x16 that already holds base + index*scale.
// Symbols are materialized into x16; spilled pointers are loaded into x16.
static void mem_operand(IrAddr *ad, int size, int *base, int64_t *off, int *idx, bool *shifted) {
  *idx = -1;
  *shifted = false;
  switch (ad->kind) {
  case IRA_VREG:
    *base = gp_src(ad->vreg, X16);
    *off = ad->offset;
    break;
  case IRA_SLOT:
    *base = BASE;
    *off = slot_off(ad->slot) + ad->offset;
    break;
  case IRA_SYM:
    sym_addr(X16, ad->sym);
    *base = X16;
    *off = ad->offset;
    break;
  }
  if (!ad->has_index)
    return;
  int ri = gp_src(ad->index, X17);
  // [base, index, lsl #k] only with no offset and a scale of 1 (unshifted) or
  // equal to the access size (shifted); everything else adds first.
  if (*off == 0 && (ad->scale == 1 || ad->scale == size)) {
    *idx = ri;
    *shifted = ad->scale != 1;
    return;
  }
  add_scaled(X16, *base, ri, ad->scale);
  *base = X16;
}

static void emit_load(IrInst *in) {
  int base, idx;
  int64_t off;
  bool sh;
  mem_operand(&in->addr, in->mem_size, &base, &off, &idx, &sh);
  if (irt_is_fp(in->type)) {
    int fd = fp_dst(in->dst);
    mem_access(fp_mem_op(in->mem_size, false), in->mem_size, fd, base, off, idx, sh);
    fp_done(in->dst, fd);
  } else {
    int rd = gp_dst(in->dst);
    mem_access(gp_mem_op(in->mem_size, in->mem_signed, false), in->mem_size, rd, base, off, idx, sh);
    gp_done(in->dst, rd);
  }
}

static void emit_store(IrInst *in) {
  int base, idx;
  int64_t off;
  bool sh;
  // The value first: loading a spilled value can need a temporary for a large
  // frame offset, which must not overwrite the base or index in x16/x17.
  if (irt_is_fp(in->type)) {
    int fv = fp_src(in->a.vreg, V0);
    mem_operand(&in->addr, in->mem_size, &base, &off, &idx, &sh);
    mem_access(fp_mem_op(in->mem_size, true), in->mem_size, fv, base, off, idx, sh);
  } else {
    int rv = is_zero_vreg(in->a.vreg) ? XZR : gp_src(in->a.vreg, X0);
    mem_operand(&in->addr, in->mem_size, &base, &off, &idx, &sh);
    mem_access(gp_mem_op(in->mem_size, false, true), in->mem_size, rv, base, off, idx, sh);
  }
}

// Vectors (IR_V*, see ir.h). A V128 lives in a v register (its Q form); a
// spilled one takes a 16-byte slot. Addresses go through mem_operand with the
// 16-byte access size, so every IrAddr form works and nothing needs alignment
// (ldr q / str q accept any address; unaligned offsets use the unscaled or
// x17 forms of mem_imm).

static void emit_vload(IrInst *in) {
  int base, idx;
  int64_t off;
  bool sh;
  mem_operand(&in->addr, 16, &base, &off, &idx, &sh);
  int fd = fp_dst(in->dst);
  mem_access(fp_mem_op(16, false), 16, fd, base, off, idx, sh);
  fp_done(in->dst, fd);
}

static void emit_vstore(IrInst *in) {
  int base, idx;
  int64_t off;
  bool sh;
  int fv = fp_src(in->a.vreg, V0);   // before the address: see emit_store
  mem_operand(&in->addr, 16, &base, &off, &idx, &sh);
  mem_access(fp_mem_op(16, true), 16, fv, base, off, idx, sh);
}

// dst = every lane set to a. Integer lanes: dup from a GPR (an immediate is
// first built in x16); fp lanes: dup from lane 0 of the scalar register.
static void emit_vsplat(IrInst *in) {
  int fd = fp_dst(in->dst);
  if (irt_is_fp(in->lane)) {
    int fs = fp_src(in->a.vreg, V0);
    E(a64_vop3(in->lane == IRT_F32 ? V_DUP_S0_4S : V_DUP_D0_2D, fd, fs, 0));
  } else {
    int rs;
    if (in->a.kind == IRO_IMM) {
      mov_imm(X16, in->a.imm);
      rs = X16;
    } else {
      rs = is_zero_vreg(in->a.vreg) ? XZR : gp_src(in->a.vreg, X16);
    }
    // DUP Vd, Wn (.4S) or DUP Vd, Xn (.2D): the Rn field is rs.
    E(a64_vop3(in->lane == IRT_I32 ? V_DUP_W_4S : V_DUP_X_2D, fd, rs, 0));
  }
  fp_done(in->dst, fd);
}

// Lane-wise three-register operation on the lane type. Integer add/sub and
// the logical ops use .4S / .2D / .16B forms; fp uses .4S or .2D.
static A64 vec_binop_word(IrOp vop, IrType lane, int rd, int rn, int rm) {
  bool dbl = lane == IRT_I64 || lane == IRT_F64;
  switch (vop) {
  case IR_ADD: return a64_vop3(dbl ? V_ADD_2D : V_ADD_4S, rd, rn, rm);
  case IR_SUB: return a64_vop3(dbl ? V_SUB_2D : V_SUB_4S, rd, rn, rm);
  case IR_MUL: return a64_vop3(V_MUL_4S, rd, rn, rm);
  case IR_AND: return a64_vop3(V_AND, rd, rn, rm);
  case IR_OR: return a64_vop3(V_ORR, rd, rn, rm);
  case IR_XOR: return a64_vop3(V_EOR, rd, rn, rm);
  case IR_FADD: return a64_vop3(dbl ? V_FADD_2D : V_FADD_4S, rd, rn, rm);
  case IR_FSUB: return a64_vop3(dbl ? V_FSUB_2D : V_FSUB_4S, rd, rn, rm);
  case IR_FMUL: return a64_vop3(dbl ? V_FMUL_2D : V_FMUL_4S, rd, rn, rm);
  case IR_FDIV: return a64_vop3(dbl ? V_FDIV_2D : V_FDIV_4S, rd, rn, rm);
  default: break;
  }
  error("internal error: vector operation %d in arm64 emitter (%s)", (int)vop, F->fn->name);
  return 0;
}

// dst = a <vop> b. A shift takes an immediate count b below the lane width:
// SHL by n is SHL #n (immh:immb = esize + n); SAR / SHR by n are SSHR / USHR
// (immh:immb = 2*esize - n), which need n >= 1, so a zero count is a copy.
static void emit_vbin(IrInst *in) {
  int fd = fp_dst(in->dst);
  int fa = fp_src(in->a.vreg, V0);
  if (in->vop == IR_SITOF) {
    // SCVTF Vd.4S, Vn.4S / SCVTF Vd.2D, Vn.2D
    E((in->lane == IRT_F32 ? 0x4E21D800u : 0x4E61D800u) | (A64)fa << 5 | (A64)fd);
  } else if (in->vop == IR_SEXT || in->vop == IR_ZEXT) {
    // SXTL / SXTL2 / UXTL / UXTL2 Vd.2D, Vn.2S/4S (SSHLL / USHLL #0)
    A64 w = in->vop == IR_SEXT ? 0x0F20A400u : 0x2F20A400u;
    if (in->imm)
      w |= 0x40000000u;
    E(w | (A64)fa << 5 | (A64)fd);
  } else if (in->vop == IR_SHL || in->vop == IR_SAR || in->vop == IR_SHR) {
    int64_t n = in->b.imm;
    int esize = irt_size(in->lane) * 8;
    if (n == 0 && in->vop != IR_SHL) {
      mov_vec(fd, fa);
    } else {
      uint32_t field = in->vop == IR_SHL ? (uint32_t)(esize + n) : (uint32_t)(2 * esize - n);
      A64 base = in->vop == IR_SHL ? V_SHL : in->vop == IR_SAR ? V_SSHR : V_USHR;
      E(base | field << 16 | (A64)fa << 5 | (A64)fd);
    }
  } else {
    int fb = fp_src(in->b.vreg, V1);
    E(vec_binop_word(in->vop, in->lane, fd, fa, fb));
  }
  fp_done(in->dst, fd);
}

// dst (scalar of the lane type) = lane imm of a: umov for integer lanes, dup
// from the element for fp lanes.
static void emit_vextract(IrInst *in) {
  int k = (int)in->imm;
  int fa = fp_src(in->a.vreg, V0);
  if (irt_is_fp(in->lane)) {
    int fd = fp_dst(in->dst);
    uint32_t imm5 = in->lane == IRT_F64 ? (uint32_t)(k << 4 | 8) : (uint32_t)(k << 3 | 4);
    E(V_DUP_SCALAR | imm5 << 16 | (A64)fa << 5 | (A64)fd);
    fp_done(in->dst, fd);
  } else {
    int rd = gp_dst(in->dst);
    if (in->lane == IRT_I32) {
      uint32_t imm5 = (uint32_t)(k << 3 | 4);
      E(V_UMOV_W_S | imm5 << 16 | (A64)fa << 5 | (A64)rd);
    } else {
      uint32_t imm5 = (uint32_t)(k << 4 | 8);
      E(V_UMOV_X_D | imm5 << 16 | (A64)fa << 5 | (A64)rd);
    }
    gp_done(in->dst, rd);
  }
}

static void emit_addr(IrInst *in) {
  if (loc_of(in->dst)->kind == IRL_REMAT)
    return;   // recomputed at its uses
  int rd = gp_dst(in->dst);
  IrAddr *ad = &in->addr;
  int base;
  int64_t off;
  switch (ad->kind) {
  case IRA_VREG:
    base = gp_src(ad->vreg, X16);
    off = ad->offset;
    break;
  case IRA_SLOT:
    base = BASE;
    off = slot_off(ad->slot) + ad->offset;
    break;
  default:
    // Materialize the symbol in rd, or in x16 when an index follows.
    base = ad->has_index ? X16 : rd;
    sym_addr(base, ad->sym);
    off = ad->offset;
    break;
  }
  if (ad->has_index) {
    int ri = gp_src(ad->index, X17);
    add_scaled(rd, base, ri, ad->scale);
    base = rd;
  }
  add_imm(rd, base, off);
  gp_done(in->dst, rd);
}

// Stores (zero == true: XZR) or copies `n` bytes with the chunk sizes 8, 4,
// 2, 1 through x16. Offsets stay naturally aligned for every chunk.
static void copy_chunks(bool zero, int db, int64_t doff, int sb, int64_t soff, int64_t n) {
  if (!zero) {
    copy_bytes(X16, db, doff, sb, soff, n);
    return;
  }
  for (; n >= 16 && pair_off(doff); n -= 16, doff += 16)
    E(a64_pair(false, 0, XZR, XZR, db, doff));
  for (int sz = 8; sz; sz >>= 1)
    for (; n >= sz; n -= sz, doff += sz)
      st_gp(sz, XZR, db, doff);
}

// COPY and ZERO are inline for any size: no calls, since the allocator does
// not expect x0..x18 and v0..v31 to be clobbered here.
static void emit_copy_zero(IrInst *in) {
  bool zero = in->op == IR_ZERO;
  int64_t n = in->imm;
  if (n <= 0)
    return;
  mov_gp(true, X0, gp_src(in->a.vreg, X16));
  if (!zero)
    mov_gp(true, X1, gp_src(in->b.vreg, X16));
  if (n <= 64) {
    copy_chunks(zero, X0, 0, X1, 0, n);
    return;
  }
  // Loop over the whole pairs of words, then the remaining bytes.
  add_imm(X2, X0, n & ~15LL);
  int64_t loop = here();
  if (zero) {
    E(a64_pair(false, 2, XZR, XZR, X0, 16));            // stp xzr, xzr, [x0], #16
  } else {
    E(a64_pair(true, 2, X16, X17, X1, 16));             // ldp x16, x17, [x1], #16
    E(a64_pair(false, 2, X16, X17, X0, 16));
  }
  E(a64_addsub_reg(true, true, true, XZR, X0, X2));     // cmp x0, x2
  bcond_back(CC_NE, loop);
  copy_chunks(zero, X0, 0, X1, 0, n & 15);
}
static EhFunc EH;
static int64_t CALL_END;      // where the code of the last call ends

// Call. Order: result address saved (if the result comes back in registers),
// composite copies (x16 only), stack arguments (they may use x16 as a temp),
// register arguments straight into x0..x7 / v0..v7, x8 for an indirect result,
// then the indirect target into x17 (loaded last because x17 is also the
// large-offset temp). Address vregs are read from their own registers or
// spill slots; neither is an argument register, so the arguments can be
// written in any order.
static void emit_call(IrInst *in) {
  int64_t outgoing;
  ArgLoc *L = call_locs(in, &outgoing);
  bool regs_ret = in->aggr && !agg_indirect(in->aggr);
  if (regs_ret)
    st_gp(8, gp_src(in->b.vreg, X16), BASE, slot_off(ADDR_SLOT));

  for (int i = 0; i < in->nargs; i++) {
    ArgLoc *a = &L[i];
    if (!a->aggr || a->none)
      continue;
    if (a->byref)
      copy_bytes(X16, SP, a->copy, gp_src(in->args[i].vreg, X17), 0, a->size);
    else if (a->stack)
      copy_bytes(X16, SP, a->off, gp_src(in->args[i].vreg, X17), 0, a->size);
  }

  for (int i = 0; i < in->nargs; i++) {
    ArgLoc *a = &L[i];
    if (!a->stack)
      continue;
    IrOperand *o = &in->args[i];
    if (a->aggr) {
      if (a->byref) {
        add_imm(X16, SP, a->copy);
        st_gp(8, X16, SP, a->off);
      }
      continue;
    }
    if (o->kind == IRO_IMM) {
      mov_imm(X16, o->imm);
      st_gp(8, X16, SP, a->off);
    } else if (irt_is_fp(o->type)) {
      int fv = fp_src(o->vreg, V0);
      st_fp(fp_spill_size(o->vreg), fv, SP, a->off);
    } else {
      int rv = is_zero_vreg(o->vreg) ? XZR : gp_src(o->vreg, X16);
      st_gp(8, rv, SP, a->off);
    }
  }
  for (int i = 0; i < in->nargs; i++) {
    ArgLoc *a = &L[i];
    IrOperand *o = &in->args[i];
    if (a->stack || a->none)
      continue;
    if (a->aggr) {
      if (a->byref) {
        add_imm(a->reg, SP, a->copy);
      } else if (a->fp) {
        int sb = gp_src(o->vreg, X17);
        for (int k = 0; k < a->nregs; k++)
          ld_fp(a->esz, V0 + a->reg + k, sb, (int64_t)k * a->esz);
      } else {
        int sb = gp_src(o->vreg, X17);
        for (int w = 0; w < a->nregs; w++)
          load_bytes(a->reg + w, sb, 8 * (int64_t)w, a->size - 8 * (int64_t)w < 8 ? a->size - 8 * (int64_t)w : 8);
      }
      continue;
    }
    if (o->kind == IRO_IMM)
      mov_imm(a->reg, o->imm);
    else if (!a->fp && is_zero_vreg(o->vreg))
      E(a64_logic_reg(LOG_ORR, true, a->reg, XZR, XZR));   // mov xN, xzr
    else
      load_reg(o->vreg, a->fp, a->reg);
  }
  if (in->aggr && agg_indirect(in->aggr))
    load_reg(in->b.vreg, false, X8);
  if (!in->callee)
    load_reg(in->a.vreg, false, X17);
  int64_t begin = here();
  if (in->callee) {
    obj_reloc(SEC, here(), R_AARCH64_CALL26, obj_symbol(OUT, obj_symbol_name(in->callee)), 0);
    E(a64_bl(0));
  } else {
    E(a64_blr(X17));
  }
  CALL_END = here();
  if (in->terminates)
    eh_no_entry(&EH);
  else if (!in->nothrow)
    eh_call(&EH, begin, here(), in->target[1] ? in->target[1]->pad : NULL);
  if (in->has_dst) {
    if (irt_is_fp(in->type)) {
      int fd = fp_dst(in->dst);
      if (irt_is_vec(in->type))
        mov_vec(fd, V0);
      else
        mov_fp(fd, V0);
      fp_done(in->dst, fd);
    } else {
      int rd = gp_dst(in->dst);
      mov_gp(true, rd, X0);
      gp_done(in->dst, rd);
    }
  } else if (regs_ret) {
    // Returned in registers: store them through the saved result address.
    int esz = 0;
    int hfa = agg_hfa(in->aggr, &esz);
    ld_gp(8, false, X17, BASE, slot_off(ADDR_SLOT));
    if (hfa) {
      for (int k = 0; k < hfa; k++)
        st_fp(esz, V0 + k, X17, (int64_t)k * esz);
    } else {
      int64_t size = in->aggr->size;
      store_bytes(X0, X17, 0, size < 8 ? size : 8);
      if (size > 8)
        store_bytes(X1, X17, 8, size - 8);
    }
  }
}

// IR_PARAM: copies the incoming argument register (or stack slot) to the dst.
// For an aggregate, the value is stored into the slot Inst.addr (see ir.h).
static void emit_param_aggr(IrInst *in, ArgLoc *L) {
  if (L->none)
    return;
  int64_t dst = slot_off(in->addr.slot) + in->addr.offset;
  int64_t size = L->size;
  if (L->byref) {
    // The pointer is in an argument register, or in the incoming stack slot.
    int src = L->reg;
    if (L->stack) {
      ld_gp(8, false, X17, BASE, PARAM_OFF + L->off);
      src = X17;
    }
    copy_bytes(X16, BASE, dst, src, 0, size);
  } else if (L->stack) {
    copy_bytes(X16, BASE, dst, BASE, PARAM_OFF + L->off, size);
  } else if (L->fp) {
    for (int k = 0; k < L->nregs; k++)
      st_fp(L->esz, V0 + L->reg + k, BASE, dst + (int64_t)k * L->esz);
  } else {
    for (int w = 0; w < L->nregs; w++) {
      int64_t left = size - 8 * (int64_t)w;
      store_bytes(L->reg + w, BASE, dst + 8 * (int64_t)w, left < 8 ? left : 8);
    }
  }
}

// IR_PARAM: copies the incoming argument register (or stack slot) to the dst.
static void emit_param(IrInst *in) {
  ArgLoc *L = &PARAM_LOC[in->imm];
  if (in->aggr) {
    emit_param_aggr(in, L);
    return;
  }
  IrLoc *dl = loc_of(in->dst);
  bool fp = L->fp;
  int size = fp ? fp_spill_size(in->dst) : 8;
  if (!L->stack) {
    if (dl->kind == IRL_REG) {
      if (size == 16)
        mov_vec(dl->reg, L->reg);
      else if (fp)
        mov_fp(dl->reg, L->reg);
      else
        mov_gp(true, dl->reg, L->reg);
    } else if (fp) {
      st_fp(size, L->reg, BASE, slot_off(dl->slot));
    } else {
      st_gp(8, L->reg, BASE, slot_off(dl->slot));
    }
    return;
  }
  // Incoming stack arguments sit above the caller's frame (see PARAM_OFF).
  int64_t off = PARAM_OFF + L->off;
  if (dl->kind == IRL_REG) {
    if (fp)
      ld_fp(size, dl->reg, BASE, off);
    else
      ld_gp(8, false, dl->reg, BASE, off);
  } else if (fp) {
    ld_fp(size, V0, BASE, off);
    st_fp(size, V0, BASE, slot_off(dl->slot));
  } else {
    ld_gp(8, false, X16, BASE, off);
    st_gp(8, X16, BASE, slot_off(dl->slot));
  }
}

// The object's local function that calls the runtime function of an IR_CXMUL
// and preserves every register that may hold a vreg. x16 points to the four
// operands, which the two parts of the result replace.
static char *cxmul_thunk(IrType t) { return t == IRT_F32 ? ".Lcxmul_sc" : ".Lcxmul_dc"; }

static void emit_cxmul(IrInst *in) {
  if (loc_of(in->dst)->kind == IRL_NONE)
    return;
  int size = irt_size(in->type);
  int64_t area = slot_off(CXMUL_SLOT);
  for (int i = 0; i < 4; i++)
    st_fp(size, fp_src(in->args[i].vreg, V0), BASE, area + i * size);
  add_imm(X16, BASE, area);
  obj_reloc(SEC, here(), R_AARCH64_CALL26, obj_symbol(OUT, cxmul_thunk(in->type)), 0);
  E(a64_bl(0));
  int fd = fp_dst(in->dst);
  ld_fp(size, fd, BASE, area + in->imm * size);
  fp_done(in->dst, fd);
}

static void emit_cxmul_thunk(IrType t, Obj *callee) {
  enum { GP = 16, FP_REGS = GP + 64, FRAME = FP_REGS + 15 * 16 };   // x9-x16; q16-q30
  int size = irt_size(t);
  SEC = obj_section(OUT, ".text", SEC_PROGBITS, SECF_ALLOC | SECF_EXEC, 16);
  TXT = &SEC->data;
  while (TXT->len % 16)
    E(A64_NOP);
  int64_t start = here();
  E(a64_pair(false, 1, FP, LR, SP, -FRAME));                     // stp x29, x30, [sp, #-FRAME]!
  E(a64_addsub_imm(true, false, false, FP, SP, 0, false));       // mov x29, sp
  for (int i = 0; i < 8; i += 2)
    E(a64_pair(false, 0, 9 + i, 10 + i, SP, GP + 8 * i));
  for (int i = 0; i < 15; i++)
    st_fp(16, 16 + i, SP, FP_REGS + 16 * i);
  for (int i = 0; i < 4; i++)
    ld_fp(size, V0 + i, X16, i * size);
  obj_reloc(SEC, here(), R_AARCH64_CALL26, obj_symbol(OUT, obj_symbol_name(callee)), 0);
  E(a64_bl(0));
  for (int i = 0; i < 8; i += 2)
    E(a64_pair(true, 0, 9 + i, 10 + i, SP, GP + 8 * i));
  st_fp(size, V0, X16, 0);
  st_fp(size, V1, X16, size);
  for (int i = 0; i < 15; i++)
    ld_fp(16, 16 + i, SP, FP_REGS + 16 * i);
  E(a64_pair(true, 2, FP, LR, SP, FRAME));                       // ldp x29, x30, [sp], #FRAME
  E(a64_ret(LR));
  ObjSymbol *sym = obj_symbol(OUT, cxmul_thunk(t));
  obj_define(sym, SEC, start, here() - start, ST_FUNC);
  sym->bind = SB_LOCAL;
}

// Instructions with a text (IR_INSN; insn.h). An operand that has no register, or
// one that the instruction cannot name, goes to one of v0-v7, as do the vectors of
// a structure that are not in consecutive registers.

typedef struct {
  int reg[INSN_MAXOPS];
  uint32_t staged;             // operands that are moved to (or, the result, from) reg
  int out[4];                  // vregs of the result, -1: not needed
} InsnRegs;

static bool vreg_reg(int v, int *reg) {
  *reg = v >= 0 && F->vregs[v].loc.kind == IRL_REG ? F->vregs[v].loc.reg : -1;
  return *reg >= 0;
}

// The first register if the n operands (or vregs) are in consecutive ones, or -1.
static int consecutive(const IrOperand *o, int n) {
  int first = -1, r;
  for (int i = 0; i < n; i++) {
    if (o[i].kind != IRO_VREG || !vreg_reg(o[i].vreg, &r) || (i && r != first + i))
      return -1;
    if (!i)
      first = r;
  }
  return first;
}

// The highest n free registers in a row, or -1.
static int take(uint32_t *free, int n) {
  for (int r = 8 - n; r >= 0; r--) {
    uint32_t m = ((1u << n) - 1) << r;
    if ((*free & m) == m) {
      *free &= ~m;
      return r;
    }
  }
  return -1;
}

// Chooses the registers of the instruction k of b. False if there are too few.
static bool insn_regs(IrBlock *b, int k, InsnRegs *p) {
  IrInst *in = &b->insts[k];
  Insn *s = in->insn;
  uint32_t free = 0xff;
  memset(p, 0, sizeof *p);
  bool result = s->kind != INSN_STORE, fp = result && s->s.ops[0].cls == AC_FP;
  int nout = result ? s->nregs[0] : 0;
  IrOperand out[4] = {0};
  for (int i = 0; i < 4; i++)
    p->out[i] = -1;
  if (in->has_dst)
    p->out[0] = in->dst;
  for (int i = k + 1; nout > 1 && i < b->ninsts && b->insts[i].op == IR_ASMOUT; i++)
    p->out[b->insts[i].imm] = b->insts[i].dst;
  for (int i = 0; i < nout; i++)
    if (p->out[i] >= 0 && F->vregs[p->out[i]].loc.kind == IRL_NONE)
      p->out[i] = -1;
    else if (p->out[i] >= 0)
      out[i] = ir_vreg_op(F, p->out[i]);
  if (result) {
    int r = consecutive(out, nout);
    // Operands that are read after the result, or a part of it, is written.
    for (int j = 0; r >= 0 && s->early && j < in->nargs; j++) {
      IrOperand *o = &in->args[j];
      int x;
      if (o->kind != IRO_VREG || irt_is_fp(o->type) != fp || !vreg_reg(o->vreg, &x) || x < r || x >= r + nout)
        continue;
      if (s->tied && j < nout ? x == r + j || nout == 1 : s->tied && nout == 1 && in->args[0].kind == IRO_VREG && in->args[0].vreg == o->vreg)
        continue;
      r = -1;
    }
    int a;
    if (r >= 0 && s->early && !fp && in->insn_mem && vreg_reg(in->addr.vreg, &a) && a == r)
      r = -1;
    if (r < 0) {
      p->staged |= 1;
      r = !fp ? X0 : nout == 1 ? V31 : take(&free, nout);
    }
    p->reg[0] = r;
  }
  int j = 0, ng = X1;
  for (int pass = 0; pass < 2; pass++, j = 0)      // structures first
    for (int i = 0; i < s->nargs; i++) {
      int n = s->arg[i], cnt = s->nregs[n], r;
      AsmOperand *op = &s->s.ops[n];
      if (op->kind == AO_MEM) {
        if (pass && !vreg_reg(in->addr.vreg, &r)) {
          r = ng++;
          p->staged |= 1u << n;
        }
        if (pass)
          p->reg[n] = r;
        continue;
      }
      IrOperand *o = &in->args[j];
      bool tied = s->tied && !j;
      j += cnt;
      if (pass != (cnt == 1))
        continue;
      r = consecutive(o, cnt);
      if (tied) {
        if (r != p->reg[0])
          p->staged |= 1u << n;
        r = p->reg[0];
      } else if (r < 0 || (s->low >> n & 1 && r > 15)) {
        p->staged |= 1u << n;
        r = op->cls == AC_INT ? ng++ : take(&free, cnt);
        if (r < 0)
          return false;
      }
      p->reg[n] = r;
    }
  return true;
}

static void emit_insn(IrBlock *b, int k) {
  IrInst *in = &b->insts[k];
  Insn *s = in->insn;
  InsnRegs p;
  insn_regs(b, k, &p);      // (it has been checked: insns_ok)
  if (s->kind != INSN_STORE && p.out[0] < 0 && p.out[1] < 0 && p.out[2] < 0 && p.out[3] < 0)
    return;
  int j = 0;
  for (int i = 0; i < s->nargs; i++) {
    int n = s->arg[i];
    if (s->s.ops[n].kind == AO_MEM) {
      if (p.staged >> n & 1)
        load_reg(in->addr.vreg, false, p.reg[n]);
      continue;
    }
    for (int q = 0; q < s->nregs[n]; q++, j++) {
      IrOperand *o = &in->args[j];
      if (!(p.staged >> n & 1))
        continue;
      if (o->kind == IRO_IMM)
        mov_imm(p.reg[n], o->imm);
      else
        load_reg(o->vreg, irt_is_fp(o->type), p.reg[n] + q);
    }
  }
  insn_emit(OUT, SEC, s, p.reg, in->tok);
  for (int i = 0; i < 4; i++) {
    int r = p.reg[0] + i, v = p.out[i], d;
    if (v < 0 || !(p.staged & 1) || s->kind == INSN_STORE)
      continue;
    if (s->s.ops[0].cls == AC_INT) {
      d = gp_dst(v);
      mov_gp(true, d, r);
      gp_done(v, d);
    } else if (vreg_reg(v, &d)) {
      irt_is_vec(F->vregs[v].type) ? mov_vec(d, r) : mov_fp(d, r);
    } else {
      fp_done(v, r);
    }
  }
}

// Whether the scratch registers suffice for every instruction.
static bool insns_ok(void) {
  InsnRegs p;
  for (int i = 0; have_vectors && i < F->nblocks; i++)
    for (int k = 0; k < F->blocks[i]->ninsts; k++)
      if (F->blocks[i]->insts[k].op == IR_INSN && !insn_regs(F->blocks[i], k, &p))
        return false;
  return true;
}

// --- Atomic operations (see ir.h) --------------------------------------------
//
// As codegen_arm64.c has them: ldar, stlr, and loops of ldaxr and stlxr. No
// other memory access may be between those two, so all operands are in
// registers before the loop: the address in its own or x16, the operands in
// theirs or x1 and x2. The new value is made in x2, w3 has the status.

static int atomic_addr(IrAddr *ad, int size) {
  int base, idx;
  int64_t off;
  bool sh;
  mem_operand(ad, size, &base, &off, &idx, &sh);
  if (idx >= 0)
    add_scaled(X16, base, idx, sh ? size : 1);
  else if (off)
    add_imm(X16, base, off);
  else
    return base;
  return X16;
}

static int atomic_src(IrOperand *o, int scratch) {
  if (o->kind == IRO_VREG)
    return is_zero_vreg(o->vreg) ? XZR : gp_src(o->vreg, scratch);
  if (o->imm == 0)
    return XZR;
  mov_imm(scratch, o->imm);
  return scratch;
}

// Whether an immediate can do ra <op> v (as addsub_imm and logic_imm have it).
static bool atomic_imm(IrOp op, bool x, int64_t v) {
  int n, immr, imms;
  if (op != IR_ADD && op != IR_SUB)
    return bitmask_encode((uint64_t)v, x, &n, &immr, &imms);
  return (v >= -4095 && v <= 4095) || (v > 0 && v <= 4095 * 4096 && (v & 4095) == 0);
}

// Writes the old value from register r, which has it zero-extended.
static void atomic_result(IrInst *in, int r) {
  if (!in->has_dst || loc_of(in->dst)->kind == IRL_NONE)
    return;
  int rd = gp_dst(in->dst);
  if (in->mem_size < 4 && in->mem_signed)
    E(a64_bfm(BF_SBFM, false, rd, r, 0, 8 * in->mem_size - 1));
  else
    mov_gp(true, rd, r);
  gp_done(in->dst, rd);
}

static bool same_operand(const IrOperand *a, const IrOperand *b) {
  return a->kind == b->kind && (a->kind == IRO_VREG ? a->vreg == b->vreg : a->imm == b->imm);
}

static void emit_atomic(IrInst *in) {
  if (in->op == IR_FENCE) {
    E(A64_DMB_ISH);
    return;
  }
  int size = in->mem_size, sz = log2_size(size);
  bool x = size == 8;
  int addr = atomic_addr(&in->addr, size);
  if (in->op == IR_ALOAD && irt_is_fp(in->type)) {
    int fd = fp_dst(in->dst);
    E(a64_ldar(sz, X0, addr));
    E(a64_fmov_to_fp(x, fd, X0));
    fp_done(in->dst, fd);
    return;
  }
  int old = in->has_dst ? gp_dst(in->dst) : X0;
  if (in->op == IR_ALOAD) {
    E(a64_ldar(sz, old, addr));
    atomic_result(in, old);
    return;
  }
  IrOperand a = in->a;
  IrOp op = in->op == IR_RMW ? in->vop == IR_NOT ? IR_AND : in->vop : IR_MOV;
  if (a.kind == IRO_IMM && size < 8)      // as many equal bits as possible
    a.imm = size == 4 ? (int32_t)a.imm : size == 2 ? (int16_t)a.imm : (int8_t)a.imm;
  bool imm = a.kind == IRO_IMM && (in->op == IR_CAS ? in->a.imm >= 0 && in->a.imm <= 4095
                                                    : in->op == IR_RMW && atomic_imm(op, x, a.imm));
  int v = imm ? XZR : atomic_src(in->op == IR_CAS ? &in->a : &a, X1);
  if (in->op == IR_ASTORE) {
    E(a64_stlr(sz, v, addr));
    return;
  }
  int new = in->op == IR_CAS ? atomic_src(&in->b, X2) : in->op == IR_RMW ? X2 : v;
  if (old == addr || old == v || old == new)
    old = X0;
  int64_t loop = here(), skip = -1;
  E(a64_ldaxr(sz, old, addr));
  if (in->op == IR_CAS) {
    if (imm)
      E(a64_addsub_imm(x, true, true, XZR, old, (uint32_t)in->a.imm, false));
    else
      E(a64_addsub_reg(x, true, true, XZR, old, v));
    skip = here();
    E(0);
  } else if (in->op == IR_RMW) {
    if (!imm)
      binop_reg(op, x, X2, old, v);
    else if (op == IR_ADD || op == IR_SUB)
      addsub_imm(x, op == IR_SUB, X2, old, a.imm);
    else
      logic_imm(op, x, X2, old, a.imm);
    if (in->vop == IR_NOT)
      E(a64_logic_reg(LOG_ORN, x, X2, XZR, X2));
  }
  E(a64_stlxr(sz, X3, new, addr));
  E(a64_cbz(false, true, X3, (int32_t)((loop - here()) / 4)));
  if (skip >= 0) {
    buf_patch_u32(TXT, skip, a64_bcond(CC_NE, (int32_t)((here() - skip) / 4)));
    // The builder has the compare in the same block, next to it.
    const IrInst *c = in + 1;
    IrOperand d = {.kind = IRO_VREG, .vreg = in->dst};
    if (in->has_dst && (c->op == IR_CBR || c->op == IR_CMP) && (c->cond == IRC_EQ || c->cond == IRC_NE) &&
        ((same_operand(&c->a, &d) && same_operand(&c->b, &in->a)) ||
         (same_operand(&c->b, &d) && same_operand(&c->a, &in->a))))
      FLAGS_FOR = c;
  }
  atomic_result(in, old);
}

// A TLS descriptor: its call writes x0, x1, x30 and the flags.
static void emit_tlsaddr(IrInst *in) {
  ObjSymbol *sym = obj_symbol(OUT, obj_symbol_name(in->addr.sym));
  obj_reloc(SEC, here(), R_AARCH64_TLSDESC_ADR_PAGE21, sym, 0);
  E(a64_adr(true, X0, 0));
  obj_reloc(SEC, here(), R_AARCH64_TLSDESC_LD64_LO12, sym, 0);
  E(a64_ldst_uimm(MEM_LDRX, 3, X1, X0, 0));
  obj_reloc(SEC, here(), R_AARCH64_TLSDESC_ADD_LO12, sym, 0);
  E(a64_addsub_imm(true, false, false, X0, X0, 0, false));
  obj_reloc(SEC, here(), R_AARCH64_TLSDESC_CALL, sym, 0);
  E(a64_blr(X1));
  E(a64_mrs_tpidr(X1));
  int rd = gp_dst(in->dst);
  E(a64_addsub_reg(true, false, false, rd, X0, X1));
  gp_done(in->dst, rd);
}

static void emit_prologue(void);

static void emit_inst(IrInst *in) {
  switch (in->op) {
  case IR_CONST:
    emit_const(in);
    break;
  case IR_MOV:
    if (irt_is_vec(in->type)) {
      int fs = fp_src(in->a.vreg, V0);
      int fd = fp_dst(in->dst);
      mov_vec(fd, fs);
      fp_done(in->dst, fd);
    } else if (irt_is_fp(in->type)) {
      int fs = fp_src(in->a.vreg, V0);
      int fd = fp_dst(in->dst);
      mov_fp(fd, fs);
      fp_done(in->dst, fd);
    } else {
      int rs = gp_src(in->a.vreg, X16);
      int rd = gp_dst(in->dst);
      mov_gp(true, rd, rs);
      gp_done(in->dst, rd);
    }
    break;
  case IR_ADD: case IR_SUB: case IR_MUL:
  case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM:
  case IR_AND: case IR_OR: case IR_XOR:
  case IR_SHL: case IR_SAR: case IR_SHR:
    emit_int_binop(in);
    break;
  case IR_CLZ: case IR_CTZ: case IR_POPCNT: case IR_BSWAP:
    emit_bitop(in);
    break;
  case IR_ADDO: case IR_SUBO: case IR_MULO:
    emit_ovf(in);
    break;
  case IR_SMULH: case IR_UMULH:
    emit_mulh(in);
    break;
  case IR_NEG: case IR_NOT: {
    bool x = in->type == IRT_I64;
    int ra = gp_src(in->a.vreg, X16);
    int rd = gp_dst(in->dst);
    if (in->op == IR_NEG)
      E(a64_addsub_reg(x, true, false, rd, XZR, ra));
    else
      E(a64_logic_reg(LOG_ORN, x, rd, XZR, ra));
    gp_done(in->dst, rd);
    break;
  }
  case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV:
    emit_fp_binop(in);
    break;
  case IR_FNEG: {
    int fs = fp_src(in->a.vreg, V0);
    int fd = fp_dst(in->dst);
    E(a64_fneg(in->type == IRT_F64, fd, fs));
    fp_done(in->dst, fd);
    break;
  }
  case IR_CMP: {
    emit_flags(in);
    int rd = gp_dst(in->dst);
    E(a64_cset(false, rd, int_cc(in->cond)));
    gp_done(in->dst, rd);
    break;
  }
  case IR_SEXT: case IR_ZEXT: case IR_TRUNC: case IR_SITOF: case IR_UITOF:
  case IR_FTOSI: case IR_FTOUI: case IR_FEXT: case IR_FTRUNC: case IR_BITCAST:
    emit_convert(in);
    break;
  case IR_LOAD: emit_load(in); break;
  case IR_STORE: emit_store(in); break;
  case IR_ADDR: emit_addr(in); break;
  case IR_COPY: case IR_ZERO: emit_copy_zero(in); break;
  case IR_CALL: emit_call(in); break;
  case IR_ALOAD: case IR_ASTORE: case IR_XCHG: case IR_RMW: case IR_CAS: case IR_FENCE:
    emit_atomic(in);
    break;
  case IR_TLSADDR: emit_tlsaddr(in); break;
  case IR_PARAM: emit_param(in); break;
  case IR_ENTER: emit_prologue(); break;
  case IR_RES2: {   // nothing after the call wrote v1
    if (loc_of(in->dst)->kind == IRL_NONE)
      break;
    int fd = fp_dst(in->dst);
    mov_fp(fd, V1);
    fp_done(in->dst, fd);
    break;
  }
  case IR_LPAD:   // no vreg is in x0 or x1
    if (loc_of(in->dst)->kind != IRL_NONE) {
      int rd = gp_dst(in->dst);
      mov_gp(true, rd, in->imm ? X1 : X0);
      gp_done(in->dst, rd);
    }
    break;
  case IR_CXMUL: emit_cxmul(in); break;
  case IR_VLOAD: emit_vload(in); break;
  case IR_VSTORE: emit_vstore(in); break;
  case IR_VSPLAT: emit_vsplat(in); break;
  case IR_VBIN: emit_vbin(in); break;
  case IR_VEXTRACT: emit_vextract(in); break;
  default:
    error("internal error: unexpected IR op in arm64 emitter (%s)", F->fn->name);
  }
}

// Restores the callee-saved registers, then pops the frame in its shape.
// Saves or loads SAVED[i], together with the next one if one instruction can do
// both. Returns how many.
static int saved_pair(bool load, int i) {
  SavedReg *a = &SAVED[i], *b = a + 1;
  if (i + 1 < NSAVED && a->fp == b->fp && a->off >= -504 && a->off <= 496) {
    if (b->off < a->off) {      // they go down in the frame
      b = a;
      a++;
    }
    if (b->off == a->off + 8 && a->off >= -512) {
      A64 op = a64_pair(load, 0, a->reg, b->reg, BASE, a->off);
      E(a->fp ? op ^ 0xC4000000u : op);      // the form for d registers
      return 2;
    }
    a = &SAVED[i];
  }
  if (a->fp)
    load ? ld_fp(8, a->reg, BASE, a->off) : st_fp(8, a->reg, BASE, a->off);
  else
    load ? ld_gp(8, false, a->reg, BASE, a->off) : st_gp(8, a->reg, BASE, a->off);
  return 1;
}

static void emit_epilogue(void) {
  if (!FRAMED) {
    E(a64_ret(LR));
    return;
  }
  for (int i = 0; i < NSAVED;)
    i += saved_pair(true, i);
  switch (FRAME_MODE) {
  case FM_NONE:
    break;
  case FM_LEAF:
    add_imm(SP, SP, FRAME_SIZE);
    break;
  case FM_BOTTOM:
    E(a64_pair(true, 2, FP, LR, SP, FRAME_SIZE));       // ldp x29, x30, [sp], #FRAME
    break;
  case FM_TOP:
    if (FRAME_SIZE - 16 <= 504) {
      E(a64_pair(true, 0, FP, LR, SP, FRAME_SIZE - 16));
    } else {
      add_imm(X16, SP, FRAME_SIZE - 16);
      E(a64_pair(true, 0, FP, LR, X16, 0));
    }
    add_imm(SP, SP, FRAME_SIZE);
    break;
  }
  E(a64_ret(LR));
}

// IR_RET with an aggregate: the value at [a] goes to x0/x1 or v0..v3 (HFA),
// or is copied to the result pointer saved at entry (also returned in x0).
// Runs before the epilogue, so the callee-saved registers holding a are intact.
static void emit_ret_aggr(IrInst *in) {
  Type *ty = in->aggr;
  int64_t size = ty->size;
  int esz = 0;
  int hfa = agg_hfa(ty, &esz);
  int sb = gp_src(in->a.vreg, X17);
  if (agg_indirect(ty)) {
    ld_gp(8, false, X16, BASE, slot_off(X8_SLOT));
    copy_bytes(X1, X16, 0, sb, 0, size);
    ld_gp(8, false, X0, BASE, slot_off(X8_SLOT));
  } else if (hfa) {
    for (int k = 0; k < hfa; k++)
      ld_fp(esz, V0 + k, sb, (int64_t)k * esz);
  } else {
    load_bytes(X0, sb, 0, size < 8 ? size : 8);
    if (size > 8)
      load_bytes(X1, sb, 8, size - 8);
  }
}

// Terminators. `next` is the index of the block laid out after this one.
static void emit_terminator(IrInst *in, int next) {
  switch (in->op) {
  case IR_JMP:
    if (in->target[0]->id != next)
      b_block(in->target[0]->id);
    break;
  case IR_BR: {
    bool x = F->vregs[in->a.vreg].type == IRT_I64;
    int r = gp_src(in->a.vreg, X16);
    int t0 = in->target[0]->id, t1 = in->target[1]->id;
    if (t0 == next) {
      cbz_block(x, false, r, t1);
    } else {
      cbz_block(x, true, r, t0);
      if (t1 != next)
        b_block(t1);
    }
    break;
  }
  case IR_CBR: {
    int t0 = in->target[0]->id, t1 = in->target[1]->id;
    bool zero_rhs = in->b.kind == IRO_IMM ? in->b.imm == 0
                  : in->b.kind == IRO_VREG && is_zero_vreg(in->b.vreg);
    if (zero_rhs && in != FLAGS_FOR && (in->cond == IRC_EQ || in->cond == IRC_NE) && !irt_is_fp(in->type)) {
      // Compare with zero: cbz / cbnz, no flags. The taken sense of the
      // branch is "condition true", so it is cbnz when cond is NE.
      bool x = in->type == IRT_I64;
      int r = gp_src(in->a.vreg, X16);
      if (t0 == next) {
        // Branch to t1 when the condition is false: cbnz for EQ, cbz for NE.
        cbz_block(x, in->cond == IRC_EQ, r, t1);
      } else {
        cbz_block(x, in->cond == IRC_NE, r, t0);
        if (t1 != next)
          b_block(t1);
      }
      break;
    }
    emit_flags(in);
    int cc = int_cc(in->cond);
    // Inverting a condition code is exact even for FP: the codes are
    // functions of NZCV, so cc ^ 1 is the complement including unordered.
    if (t0 == next) {
      bcond_block(cc ^ 1, t1);
    } else {
      bcond_block(cc, t0);
      if (t1 != next)
        b_block(t1);
    }
    break;
  }
  case IR_RET:
    if (in->aggr)
      emit_ret_aggr(in);
    else if (in->has_a && in->b.kind == IRO_VREG) {   // two floating results
      load_reg(in->a.vreg, true, V0);
      load_reg(in->b.vreg, true, V1);
    } else if (in->has_a)
      load_reg(in->a.vreg, irt_is_fp(F->ret_type), irt_is_fp(F->ret_type) ? V0 : X0);
    emit_epilogue();
    break;
  case IR_RESUME: {
    load_reg(in->a.vreg, false, X0);
    int64_t begin = here();
    obj_reloc(SEC, begin, R_AARCH64_CALL26, obj_symbol(OUT, "_Unwind_Resume"), 0);
    E(a64_bl(0));
    if (in->terminates)
      eh_no_entry(&EH);
    else
      eh_call(&EH, begin, here(), NULL);
    break;
  }
  case IR_UNREACHABLE:
    if (here() != CALL_END)       // not after a call that does not return
      E(a64_brk(1000));
    break;
  case IR_TRAP:
    E(a64_brk(1000));
    break;
  default:
    error("internal error: bad terminator in arm64 emitter");
  }
}

// Resolves block branches. Returns false if a target is out of range.
static bool patch_fixups(void) {
  for (int i = 0; i < NFIXUPS; i++) {
    Fixup *fx = &FIXUPS[i];
    int64_t delta = BLOCK_POS[fx->block] - fx->at;
    int64_t words = delta / 4;
    uint32_t w = buf_read_u32(TXT, fx->at);
    if (fx->b26) {
      if (words < -(1 << 25) || words >= (1 << 25))
        return false;
      w |= (uint32_t)words & 0x3FFFFFF;
    } else {
      if (words < -(1 << 18) || words >= (1 << 18))
        return false;
      w |= ((uint32_t)words & 0x7FFFF) << 5;
    }
    buf_patch_u32(TXT, fx->at, w);
  }
  return true;
}

static void saved_frame_record(void) {
  eh_saved(&EH, here(), FP, false, -PARAM_OFF);
  eh_saved(&EH, here(), LR, false, -PARAM_OFF + 8);
}

// Prologue for the frame shape, then the callee-saved saves. The incoming
// stack arguments start at the CFA, so it is BASE + PARAM_OFF.
static void emit_prologue(void) {
  switch (FRAME_MODE) {
  case FM_NONE:
    break;
  case FM_LEAF:
    add_imm(SP, SP, -FRAME_SIZE);
    break;
  case FM_BOTTOM:
    E(a64_pair(false, 1, FP, LR, SP, -FRAME_SIZE));     // stp x29, x30, [sp, #-FRAME]!
    eh_cfa(&EH, here(), SP, FRAME_SIZE);
    saved_frame_record();
    E(a64_addsub_imm(true, false, false, FP, SP, 0, false));   // mov x29, sp
    break;
  case FM_TOP:
    add_imm(SP, SP, -FRAME_SIZE);
    eh_cfa(&EH, here(), SP, FRAME_SIZE);
    if (FRAME_SIZE - 16 <= 504) {
      E(a64_pair(false, 0, FP, LR, SP, FRAME_SIZE - 16));   // stp x29, x30, [sp, #FRAME-16]
      saved_frame_record();
      add_imm(FP, SP, FRAME_SIZE - 16);
    } else {
      add_imm(X16, SP, FRAME_SIZE - 16);
      E(a64_pair(false, 0, FP, LR, X16, 0));
      saved_frame_record();
      mov_gp(true, FP, X16);
    }
    break;
  }
  if (FRAME_MODE != FM_NONE)
    eh_cfa(&EH, here(), BASE, PARAM_OFF);
  if (X8_SLOT >= 0)
    st_gp(8, X8, BASE, slot_off(X8_SLOT));   // the result pointer, before anything can reuse x8
  for (int i = 0; i < NSAVED;)
    for (int n = saved_pair(false, i); n; n--, i++)
      eh_saved(&EH, here(), SAVED[i].reg, SAVED[i].fp, SAVED[i].off - PARAM_OFF);
}

// asm statements (ir_asm.c).
static int64_t asm_slot(int slot) { return slot_off(slot); }
static void asm_jump_block(IrBlock *b) { b_block(b->id); }
static uint64_t asm_block_pos(IrBlock *b) { return (uint64_t)BLOCK_POS[b->id]; }
static void asm_jump_to(uint64_t pos) {
  E(0x14000000u | ((uint32_t)(((int64_t)pos - here()) / 4) & 0x3FFFFFF));
}

// A parameter on the stack is read relative to the frame.
static bool param_in_frame(IrInst *in) { return in->op == IR_PARAM && (in->aggr || PARAM_LOC[in->imm].stack); }

static bool emit_body(void) {
  IrAsmEnv env = {.obj = OUT, .sec = SEC, .f = F, .base = BASE, .slot = asm_slot, .remat = remat_into,
                  .jump_block = asm_jump_block, .jump_to = asm_jump_to, .block_pos = asm_block_pos};
  NFIXUPS = 0;
  FLAGS_FOR = NULL;
  if (!LATE_FRAME)
    emit_prologue();
  for (int b = 0; b < F->nblocks; b++) {
    IrBlock *blk = F->blocks[b];
    ZBLK++;
    BLOCK_POS[b] = here();
    FRAMED = !LATE_FRAME || blk->framed;
    if (blk->pad)
      blk->pad->pos = here();
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      int d = ir_inst_def(in);
      if (d >= 0)
        ZSTAMP[d] = 0;
      if (in->op == IR_ASM)
        ir_asm_emit(&env, blk, k);
      if (in->op == IR_INSN)
        emit_insn(blk, k);
      if (in->op == IR_ASM || in->op == IR_ASMOUT || in->op == IR_INSN)
        continue;
      if (ir_is_terminator(in->op))
        emit_terminator(in, b + 1);
      else
        emit_inst(in);
    }
  }
  ir_asm_stubs(&env);
  return patch_fixups();
}

// Adds the frame slots that aggregate code needs (X8_SLOT, ADDR_SLOT), so the
// frame layout sees them. Calls do not nest, so one ADDR_SLOT serves them all.
static void make_aggr_slots(IrFunc *f) {
  X8_SLOT = ADDR_SLOT = CXMUL_SLOT = -1;
  if (f->ret_aggr && agg_indirect(f->ret_aggr))
    X8_SLOT = ir_new_slot(f, 8, 8, NULL);
  for (int b = 0; b < f->nblocks; b++)
    for (int i = 0; i < f->blocks[b]->ninsts; i++) {
      IrInst *in = &f->blocks[b]->insts[i];
      if (in->op == IR_CALL && in->aggr && !agg_indirect(in->aggr) && ADDR_SLOT < 0)
        ADDR_SLOT = ir_new_slot(f, 8, 8, NULL);
      if (in->op == IR_CXMUL && CXMUL_SLOT < 0)
        CXMUL_SLOT = ir_new_slot(f, 32, 8, NULL);
    }
}

static void set_binding(ObjSymbol *sym, Obj *var) {
  if (var->is_static)
    sym->bind = SB_LOCAL;
  else if (var->is_weak)
    sym->bind = SB_WEAK;
  else
    sym->bind = SB_GLOBAL;
  if (!var->is_static) {
    if (var->is_hidden)
      sym->vis = SV_HIDDEN;
    else if (var->is_protected)
      sym->vis = SV_PROTECTED;
  }
}

bool ir_emit_arm64(IrFunc *f, ObjFile *out) {
  F = f;   // before the allocator: arm64_remat_def reads the slots
  if (!getenv(ANDOC_IR_NO_RA_ENV))
    ir_regalloc(f, &ARM64_IR_TARGET);
  OUT = out;
  for (int b = 0; b < f->nblocks; b++)
    f->blocks[b]->id = b;
  if (!insns_ok())
    return false;

  Obj *fn = f->fn;
  SEC = text_section(out, fn);
  TXT = &SEC->data;

  // Everything below that can fail (only the branch ranges) is rolled back to
  // these values, so the section looks as it did on entry.
  size_t entry_len = TXT->len;
  int entry_nrel = SEC->nrelocs;

  while (TXT->len % 16)
    E(A64_NOP);
  int64_t start = here();
  eh_start(&EH, start);
  CALL_END = -1;
  ObjSymbol *sym = obj_symbol(out, obj_symbol_name(fn));

  make_aggr_slots(f);
  layout_frame();
  LATE_FRAME = ir_place_frame(f, callee_saved_reg, param_in_frame);
  BLOCK_POS = xcalloc(f->nblocks ? f->nblocks : 1, sizeof(int64_t));
  ZSTAMP = xcalloc(f->nvregs ? f->nvregs : 1, sizeof(int));
  ZBLK = 0;
  RDEF = xcalloc(f->nvregs + 1, sizeof(IrInst *));
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if (in->has_dst && in->dst >= 0 && f->vregs[in->dst].loc.kind == IRL_REMAT)
        RDEF[in->dst] = in;
    }
  if (!emit_body()) {
    TXT->len = entry_len;
    SEC->nrelocs = entry_nrel;
    free(RDEF);
    RDEF = NULL;
    return false;
  }
  free(RDEF);
  RDEF = NULL;
  obj_define(sym, SEC, start, here() - start, ST_FUNC);
  set_binding(sym, fn);
  eh_emit(out, SEC, &EH, here());
  fn->stack_size = (int)FRAME_SIZE;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if (in->op == IR_CXMUL && !obj_symbol(out, cxmul_thunk(in->type))->sec)
        emit_cxmul_thunk(in->type, in->callee);
    }
  return true;
}
