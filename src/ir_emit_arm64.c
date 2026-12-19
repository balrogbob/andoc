// ir_emit_arm64.c - allocated IR -> AArch64 machine code (see ir.h).
//
// ABI: AAPCS64 as on Linux and Android, always position-independent. Variadic
// calls use the normal convention (Apple's stack-only variadics do not apply).
//
// Register use inside this file:
//   allocatable int:  x9..x15 (caller-saved), x19..x28 (callee-saved)
//   allocatable fp:   d16..d30 (caller-saved), d8..d15 (callee-saved; only the
//                     low 64 bits are preserved, which is all a vreg uses)
//   scratch int:      x16  first operand, address base, spilled pointer
//                     x17  second operand / immediate, large frame offsets,
//                          indirect call target
//                     x0   result temp (also quotient temp, COPY/ZERO base)
//                     x1, x2  COPY/ZERO loop pointers
//   scratch fp:       v0   first operand / stored value
//                     v1   second operand
//                     v31  result temp
//   argument regs:    x0..x7, v0..v7. Only written while setting up a call,
//                     at function entry (IR_PARAM) and for IR_RET. No pool
//                     register is an argument register, so moving the
//                     arguments in any order is safe.
// x18 (the platform register; the shadow call stack on Android), x29, x30 and
// sp are never allocated.
//
// Frame (x29 points at the saved x29/x30 pair):
//   [x29 + 16 ...]       incoming stack arguments (8 bytes per scalar)
//   [x29 + 8, x29]       saved x30, saved x29
//   [x29 - 8*(i+1)]      callee-saved registers used by the allocation
//   below that           IrSlot objects and spill slots, IrSlot.offset (x29-relative)
//   [sp, sp + O)         outgoing stack arguments of the largest call
// sp is fixed after the prologue and 16-byte aligned, so calls never move it.
//
// ANDOC_IR_TEST_NO_RA: when this environment variable is set, ir_emit_arm64
// does not call ir_regalloc. It uses the IrLoc values already in f->vregs
// (the unit test assigns registers and spill slots by hand). The caller must
// then create every spill slot itself with ir_new_slot.

#include "ir.h"
#include <string.h>

typedef uint32_t A64;

enum { X0 = 0, X1 = 1, X2 = 2, X16 = 16, X17 = 17, XZR = 31, SP = 31, LR = 30, FP = 29 };
enum { V0 = 0, V1 = 1, V31 = 31 };
enum {
  CC_EQ, CC_NE, CC_CS, CC_CC, CC_MI, CC_PL, CC_VS, CC_VC,
  CC_HI, CC_LS, CC_GE, CC_LT, CC_GT, CC_LE,
};
enum { LOG_AND, LOG_ORR, LOG_EOR, LOG_ORN };
enum { SH_LSL, SH_LSR, SH_ASR };
enum { BF_SBFM = 0x13000000, BF_UBFM = 0x53000000 };
enum { FOP_MUL, FOP_DIV, FOP_ADD, FOP_SUB };

// Memory opcodes (unsigned-immediate forms; LDUR/STUR clear bit 24).
enum {
  MEM_STRB = 0x39000000, MEM_LDRB = 0x39400000, MEM_LDRSB64 = 0x39800000,
  MEM_STRH = 0x79000000, MEM_LDRH = 0x79400000, MEM_LDRSH64 = 0x79800000,
  MEM_STRW = 0xB9000000, MEM_LDRW = 0xB9400000, MEM_LDRSW = 0xB9800000,
  MEM_STRX = 0xF9000000, MEM_LDRX = 0xF9400000,
  MEM_STRS = 0xBD000000, MEM_LDRS = 0xBD400000,
  MEM_STRD = 0xFD000000, MEM_LDRD = 0xFD400000,
};

#define ANDOC_IR_NO_RA_ENV "ANDOC_IR_TEST_NO_RA"
#define A64_NOP 0xD503201Fu

//
// 1. Instruction encoders (copied from codegen_arm64.c; each returns one word)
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

// Encodes v as an AArch64 bitmask immediate. Returns false if v is not one.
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
static A64 a64_brk(uint32_t imm) { return 0xD4200000u | (imm & 0xFFFF) << 5; }
static A64 a64_rbit(bool x, int rd, int rn) { return (x ? 0xDAC00000u : 0x5AC00000u) | rn << 5 | rd; }
static A64 a64_clz(bool x, int rd, int rn) { return (x ? 0xDAC01000u : 0x5AC01000u) | rn << 5 | rd; }
static A64 a64_rev(bool x, int rd, int rn) { return (x ? 0xDAC00C00u : 0x5AC00800u) | rn << 5 | rd; }
static A64 a64_cnt8b(int rd, int rn) { return 0x0E205800u | rn << 5 | rd; }    // CNT Vd.8B, Vn.8B
static A64 a64_addv8b(int rd, int rn) { return 0x0E31B800u | rn << 5 | rd; }   // ADDV Bd, Vn.8B
static A64 a64_umov_b0(int rd, int rn) { return 0x0E013C00u | rn << 5 | rd; }  // UMOV Wd, Vn.B[0]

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
  bool stack;     // passed on the stack at offset `off` from sp (caller) / x29+16 (callee)
  bool fp;
  int reg;        // x or v register number when !stack
  int64_t off;    // stack offset when stack
} ArgLoc;

typedef struct {
  int reg;
  bool fp;
  int64_t off;    // x29-relative save slot
} SavedReg;

static ObjFile *OUT;
static ObjSection *SEC;
static ByteBuf *TXT;
static IrFunc *F;
static int64_t *BLOCK_POS;
static Fixup *FIXUPS;
static int NFIXUPS, CAP_FIXUPS;
static ArgLoc *PARAM_LOC;
static SavedReg *SAVED;
static int NSAVED;
static int64_t FRAME_SIZE;

// Allocation order: caller-saved first, so callee-saved registers are only
// used (and saved) when a value must survive a call or the pool runs out.
static const int INT_POOL[] = {9, 10, 11, 12, 13, 14, 15, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28};
static const int FP_POOL[] = {16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30,
                              8, 9, 10, 11, 12, 13, 14, 15};

static bool callee_saved_reg(int reg, bool is_fp) {
  return is_fp ? (reg >= 8 && reg <= 15) : (reg >= 19 && reg <= 28);
}

static const IrTarget ARM64_IR_TARGET = {
  .int_regs = INT_POOL,
  .n_int_regs = sizeof(INT_POOL) / sizeof(INT_POOL[0]),
  .fp_regs = FP_POOL,
  .n_fp_regs = sizeof(FP_POOL) / sizeof(FP_POOL[0]),
  .callee_saved = callee_saved_reg,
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

// Integer load of `size` bytes from [rn + off] into rt. Signed narrow loads
// always produce a 64-bit result (the low 32 bits are right for I32 users).
static void ld_gp(int size, bool is_signed, int rt, int rn, int64_t off) {
  uint32_t op;
  int scale = log2_size(size);
  switch (size) {
  case 1: op = is_signed ? MEM_LDRSB64 : MEM_LDRB; break;
  case 2: op = is_signed ? MEM_LDRSH64 : MEM_LDRH; break;
  case 4: op = is_signed ? MEM_LDRSW : MEM_LDRW; break;
  default: op = MEM_LDRX; break;
  }
  if (off >= 0 && off % size == 0 && off / size < 4096)
    E(a64_ldst_uimm(op, scale, rt, rn, (uint32_t)off));
  else if (off >= -256 && off <= 255)
    E(a64_ldst_unscaled(op, rt, rn, off));
  else {
    add_imm(X17, rn, off);
    E(a64_ldst_uimm(op, scale, rt, X17, 0));
  }
}

// Integer store of `size` bytes. rt may be XZR (31) to store zeros.
static void st_gp(int size, int rt, int rn, int64_t off) {
  uint32_t op;
  int scale = log2_size(size);
  switch (size) {
  case 1: op = MEM_STRB; break;
  case 2: op = MEM_STRH; break;
  case 4: op = MEM_STRW; break;
  default: op = MEM_STRX; break;
  }
  if (off >= 0 && off % size == 0 && off / size < 4096)
    E(a64_ldst_uimm(op, scale, rt, rn, (uint32_t)off));
  else if (off >= -256 && off <= 255)
    E(a64_ldst_unscaled(op, rt, rn, off));
  else {
    add_imm(X17, rn, off);
    E(a64_ldst_uimm(op, scale, rt, X17, 0));
  }
}

// FP load/store of 4 (s) or 8 (d) bytes.
static void ld_fp(int size, int rt, int rn, int64_t off) {
  uint32_t op = size == 4 ? MEM_LDRS : MEM_LDRD;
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

static void st_fp(int size, int rt, int rn, int64_t off) {
  uint32_t op = size == 4 ? MEM_STRS : MEM_STRD;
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

// Address of a global object or function into rd. Same rules as
// codegen_arm64.c's global_addr: static, hidden, protected or .L symbols that
// are defined here use adrp + add; everything else goes through the GOT.
static void sym_addr(int rd, Obj *var) {
  char *name = obj_symbol_name(var);
  ObjSymbol *sym = obj_symbol(OUT, name);
  bool local = (var->is_static || var->is_hidden || var->is_protected || startswith(name, ".L")) &&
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

// Register holding an integer vreg: its own register, or `scratch` after a load.
static int gp_src(int v, int scratch) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_REG)
    return l->reg;
  ld_gp(8, false, scratch, FP, slot_off(l->slot));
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
    st_gp(8, reg, FP, slot_off(l->slot));
}

static int fp_src(int v, int scratch) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_REG)
    return l->reg;
  ld_fp(8, scratch, FP, slot_off(l->slot));
  return scratch;
}

static int fp_dst(int v) {
  IrLoc *l = loc_of(v);
  return l->kind == IRL_REG ? l->reg : V31;
}

static void fp_done(int v, int reg) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_SPILL)
    st_fp(8, reg, FP, slot_off(l->slot));
}

// Copies vreg v into the fixed register dst (an argument register).
static void load_reg(int v, bool fp, int dst) {
  IrLoc *l = loc_of(v);
  if (l->kind == IRL_REG) {
    if (fp)
      mov_fp(dst, l->reg);
    else
      mov_gp(true, dst, l->reg);
  } else if (fp) {
    ld_fp(8, dst, FP, slot_off(l->slot));
  } else {
    ld_gp(8, false, dst, FP, slot_off(l->slot));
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

// AAPCS64 for scalars: integers in x0..x7, floats in v0..v7, the rest on the
// stack in 8-byte slots in argument order. Returns the stack bytes needed.
static int64_t classify_args(const IrType *types, int n, ArgLoc *out) {
  int ngrn = 0, nsrn = 0;
  int64_t nsaa = 0;
  for (int i = 0; i < n; i++) {
    bool fp = irt_is_fp(types[i]);
    if (fp && nsrn < 8)
      out[i] = (ArgLoc){false, true, nsrn++, 0};
    else if (!fp && ngrn < 8)
      out[i] = (ArgLoc){false, false, ngrn++, 0};
    else {
      out[i] = (ArgLoc){true, fp, -1, nsaa};
      nsaa += 8;
    }
  }
  return nsaa;
}

static ArgLoc *call_locs(IrInst *in, int64_t *nsaa) {
  int n = in->nargs;
  IrType *types = xcalloc(n ? n : 1, sizeof(IrType));
  ArgLoc *locs = xcalloc(n ? n : 1, sizeof(ArgLoc));
  for (int i = 0; i < n; i++)
    types[i] = in->args[i].type;
  *nsaa = classify_args(types, n, locs);
  return locs;
}

// Chooses the callee-saved registers the allocation uses, lays out the slots
// and the outgoing argument area, and classifies the incoming parameters.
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
  for (int i = 0; i < NSAVED; i++)
    SAVED[i].off = -8 * (i + 1);

  int64_t cur = 8 * (int64_t)NSAVED;
  for (int s = 0; s < F->nslots; s++) {
    IrSlot *sl = &F->slots[s];
    int64_t align = sl->align < 1 ? 1 : sl->align > 16 ? 16 : sl->align;
    cur = (int64_t)align_to((uint64_t)(cur + sl->size), (uint64_t)align);
    sl->offset = -cur;
  }
  int64_t locals = cur;

  int64_t outgoing = 0;
  for (int b = 0; b < F->nblocks; b++)
    for (int i = 0; i < F->blocks[b]->ninsts; i++) {
      IrInst *in = &F->blocks[b]->insts[i];
      if (in->op != IR_CALL)
        continue;
      int64_t nsaa;
      ArgLoc *locs = call_locs(in, &nsaa);
      (void)locs;
      if (nsaa > outgoing)
        outgoing = nsaa;
    }
  FRAME_SIZE = (int64_t)align_to((uint64_t)(locals + align_to((uint64_t)outgoing, 16)), 16);

  PARAM_LOC = xcalloc(F->nparams ? F->nparams : 1, sizeof(ArgLoc));
  classify_args(F->param_types, F->nparams, PARAM_LOC);
}

//
// 5. Instructions
//

static void emit_flags(IrInst *in) {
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
    int rb = gp_src(in->b.vreg, X17);
    binop_reg(in->op, x, rd, ra, rb);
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
    int rd = gp_dst(in->dst);
    mov_imm(rd, in->imm);
    gp_done(in->dst, rd);
    return;
  }
  bool dbl = in->type == IRT_F64;
  uint64_t bits;
  if (dbl) {
    double d = in->fimm;
    memcpy(&bits, &d, 8);
  } else {
    float fl = (float)in->fimm;
    uint32_t b32;
    memcpy(&b32, &fl, 4);
    bits = b32;
  }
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

// Base register and offset of an address. Symbols are materialized into
// `scratch`; spilled pointers are loaded into it.
static void mem_base(IrAddr *ad, int *base, int64_t *off, int scratch) {
  switch (ad->kind) {
  case IRA_VREG:
    *base = gp_src(ad->vreg, scratch);
    *off = ad->offset;
    break;
  case IRA_SLOT:
    *base = FP;
    *off = slot_off(ad->slot) + ad->offset;
    break;
  case IRA_SYM:
    sym_addr(scratch, ad->sym);
    *base = scratch;
    *off = ad->offset;
    break;
  }
}

static void emit_load(IrInst *in) {
  int base;
  int64_t off;
  mem_base(&in->addr, &base, &off, X16);
  if (irt_is_fp(in->type)) {
    int fd = fp_dst(in->dst);
    ld_fp(in->mem_size, fd, base, off);
    fp_done(in->dst, fd);
  } else {
    int rd = gp_dst(in->dst);
    ld_gp(in->mem_size, in->mem_signed, rd, base, off);
    gp_done(in->dst, rd);
  }
}

static void emit_store(IrInst *in) {
  int base;
  int64_t off;
  mem_base(&in->addr, &base, &off, X16);
  if (irt_is_fp(in->type)) {
    int fv = fp_src(in->a.vreg, V0);
    st_fp(in->mem_size, fv, base, off);
  } else {
    int rv = gp_src(in->a.vreg, X0);
    st_gp(in->mem_size, rv, base, off);
  }
}

static void emit_addr(IrInst *in) {
  int rd = gp_dst(in->dst);
  IrAddr *ad = &in->addr;
  switch (ad->kind) {
  case IRA_VREG: {
    int rb = gp_src(ad->vreg, X16);
    add_imm(rd, rb, ad->offset);
    break;
  }
  case IRA_SLOT:
    add_imm(rd, FP, slot_off(ad->slot) + ad->offset);
    break;
  case IRA_SYM:
    sym_addr(rd, ad->sym);
    add_imm(rd, rd, ad->offset);
    break;
  }
  gp_done(in->dst, rd);
}

// Stores (zero == true: XZR) or copies `n` bytes with the chunk sizes 8, 4,
// 2, 1 through x16. Offsets stay naturally aligned for every chunk.
static void copy_chunks(bool zero, int db, int64_t doff, int sb, int64_t soff, int64_t n) {
  for (int sz = 8; sz; sz >>= 1)
    for (; n >= sz; n -= sz, doff += sz, soff += sz) {
      if (zero) {
        st_gp(sz, XZR, db, doff);
      } else {
        ld_gp(sz, false, X16, sb, soff);
        st_gp(sz, X16, db, doff);
      }
    }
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
  // Loop over the whole 8-byte words, then the remaining bytes.
  int64_t words = n & ~7LL;
  add_imm(X2, X0, words);
  int64_t loop = here();
  if (zero) {
    st_gp(8, XZR, X0, 0);
  } else {
    ld_gp(8, false, X16, X1, 0);
    st_gp(8, X16, X0, 0);
    add_imm(X1, X1, 8);
  }
  add_imm(X0, X0, 8);
  E(a64_addsub_reg(true, true, true, XZR, X0, X2));   // cmp x0, x2
  bcond_back(CC_NE, loop);
  copy_chunks(zero, X0, 0, X1, 0, n & 7);
}

// Call: stack arguments first (they may use x16/v0 as temps), then register
// arguments straight into x0..x7 / v0..v7, then the indirect target into x17
// (loaded last because x17 is also the large-offset temp).
static void emit_call(IrInst *in) {
  int64_t nsaa;
  ArgLoc *L = call_locs(in, &nsaa);
  for (int i = 0; i < in->nargs; i++) {
    if (!L[i].stack)
      continue;
    IrOperand *o = &in->args[i];
    if (o->kind == IRO_IMM) {
      mov_imm(X16, o->imm);
      st_gp(8, X16, SP, L[i].off);
    } else if (irt_is_fp(o->type)) {
      int fv = fp_src(o->vreg, V0);
      st_fp(8, fv, SP, L[i].off);
    } else {
      int rv = gp_src(o->vreg, X16);
      st_gp(8, rv, SP, L[i].off);
    }
  }
  for (int i = 0; i < in->nargs; i++) {
    if (L[i].stack)
      continue;
    IrOperand *o = &in->args[i];
    if (o->kind == IRO_IMM)
      mov_imm(L[i].reg, o->imm);
    else
      load_reg(o->vreg, L[i].fp, L[i].reg);
  }
  if (!in->callee)
    load_reg(in->a.vreg, false, X17);
  if (in->callee) {
    obj_reloc(SEC, here(), R_AARCH64_CALL26, obj_symbol(OUT, obj_symbol_name(in->callee)), 0);
    E(a64_bl(0));
  } else {
    E(a64_blr(X17));
  }
  if (in->has_dst) {
    if (irt_is_fp(in->type)) {
      int fd = fp_dst(in->dst);
      mov_fp(fd, V0);
      fp_done(in->dst, fd);
    } else {
      int rd = gp_dst(in->dst);
      mov_gp(true, rd, X0);
      gp_done(in->dst, rd);
    }
  }
}

// IR_PARAM: copies the incoming argument register (or stack slot) to the dst.
static void emit_param(IrInst *in) {
  ArgLoc *L = &PARAM_LOC[in->imm];
  IrLoc *dl = loc_of(in->dst);
  bool fp = L->fp;
  if (!L->stack) {
    if (dl->kind == IRL_REG) {
      if (fp)
        mov_fp(dl->reg, L->reg);
      else
        mov_gp(true, dl->reg, L->reg);
    } else if (fp) {
      st_fp(8, L->reg, FP, slot_off(dl->slot));
    } else {
      st_gp(8, L->reg, FP, slot_off(dl->slot));
    }
    return;
  }
  // Incoming stack arguments sit above the saved x29/x30 pair.
  int64_t off = 16 + L->off;
  if (dl->kind == IRL_REG) {
    if (fp)
      ld_fp(8, dl->reg, FP, off);
    else
      ld_gp(8, false, dl->reg, FP, off);
  } else if (fp) {
    ld_fp(8, V0, FP, off);
    st_fp(8, V0, FP, slot_off(dl->slot));
  } else {
    ld_gp(8, false, X16, FP, off);
    st_gp(8, X16, FP, slot_off(dl->slot));
  }
}

static void emit_inst(IrInst *in) {
  switch (in->op) {
  case IR_CONST:
    emit_const(in);
    break;
  case IR_MOV:
    if (irt_is_fp(in->type)) {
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
  case IR_PARAM: emit_param(in); break;
  default:
    error("internal error: unexpected IR op in arm64 emitter (%s)", F->fn->name);
  }
}

static void emit_epilogue(void) {
  for (int i = 0; i < NSAVED; i++) {
    if (SAVED[i].fp)
      ld_fp(8, SAVED[i].reg, FP, SAVED[i].off);
    else
      ld_gp(8, false, SAVED[i].reg, FP, SAVED[i].off);
  }
  E(a64_addsub_imm(true, false, false, SP, FP, 0, false));   // mov sp, x29
  E(a64_pair(true, 2, FP, LR, SP, 16));                        // ldp x29, x30, [sp], #16
  E(a64_ret(LR));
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
    emit_flags(in);
    int cc = int_cc(in->cond);
    int t0 = in->target[0]->id, t1 = in->target[1]->id;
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
    if (in->has_a)
      load_reg(in->a.vreg, irt_is_fp(F->ret_type), irt_is_fp(F->ret_type) ? V0 : X0);
    emit_epilogue();
    break;
  case IR_UNREACHABLE:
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

static bool emit_body(void) {
  NFIXUPS = 0;
  // Prologue: stp x29, x30, [sp, #-16]!; mov x29, sp; sub sp, sp, #frame
  E(a64_pair(false, 1, FP, LR, SP, -16));
  E(a64_addsub_imm(true, false, false, FP, SP, 0, false));
  if (FRAME_SIZE > 0) {
    if (FRAME_SIZE <= 4095) {
      E(a64_addsub_imm(true, true, false, SP, SP, (uint32_t)FRAME_SIZE, false));
    } else {
      mov_imm(X16, FRAME_SIZE);
      E(a64_addsub_uxtx(true, true, SP, SP, X16));
    }
  }
  for (int i = 0; i < NSAVED; i++) {
    if (SAVED[i].fp)
      st_fp(8, SAVED[i].reg, FP, SAVED[i].off);
    else
      st_gp(8, SAVED[i].reg, FP, SAVED[i].off);
  }
  for (int b = 0; b < F->nblocks; b++) {
    IrBlock *blk = F->blocks[b];
    BLOCK_POS[b] = here();
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      if (ir_is_terminator(in->op))
        emit_terminator(in, b + 1);
      else
        emit_inst(in);
    }
  }
  return patch_fixups();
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
  if (!getenv(ANDOC_IR_NO_RA_ENV))
    ir_regalloc(f, &ARM64_IR_TARGET);
  F = f;
  OUT = out;
  for (int b = 0; b < f->nblocks; b++)
    f->blocks[b]->id = b;

  Obj *fn = f->fn;
  ObjSection *text = obj_section(out, ".text", SEC_PROGBITS, SECF_ALLOC | SECF_EXEC, 16);
  SEC = fn->section ? obj_section(out, fn->section, SEC_PROGBITS, SECF_ALLOC | SECF_EXEC, 16) : text;
  TXT = &SEC->data;

  // Everything below that can fail (only the branch ranges) is rolled back to
  // these values, so the section looks as it did on entry.
  size_t entry_len = TXT->len;
  int entry_nrel = SEC->nrelocs;

  while (TXT->len % 16)
    E(A64_NOP);
  int64_t start = here();
  ObjSymbol *sym = obj_symbol(out, obj_symbol_name(fn));

  layout_frame();
  BLOCK_POS = xcalloc(f->nblocks ? f->nblocks : 1, sizeof(int64_t));
  if (!emit_body()) {
    TXT->len = entry_len;
    SEC->nrelocs = entry_nrel;
    return false;
  }
  obj_define(sym, SEC, start, here() - start, ST_FUNC);
  set_binding(sym, fn);
  fn->stack_size = (int)FRAME_SIZE;
  return true;
}
