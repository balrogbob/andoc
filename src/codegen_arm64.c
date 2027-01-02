// codegen_arm64.c - AAPCS64 code generation straight to machine code.
//
// Layout of this file:
//   1. instruction encoder: every function returns one 32-bit instruction word
//   2. emission state, labels and fixups, frame allocation
//   3. memory and constant helpers
//   4. AAPCS64 argument/return classification
//   5. expressions
//   6. statements
//   7. calls, prologue/epilogue, variadic functions
//   8. builtins, atomics, TLS, inline asm
//   9. the codegen_arm64() entry point
//
// Code generation model: a stack machine. An expression's value is left in
// x0 (integers and pointers, always normalized to their type: sign- or
// zero-extended to 64 bits), d0/s0 (float, double), or q0 (long double).
// __int128 values are the pair x0 (low half) and x1 (high half).
// Struct/union/array values are addresses in x0. Temporaries are spilled to
// 16-byte frame slots indexed by a static push depth (x29-relative, so
// alloca() and calls never disturb them). Registers x9-x17 are scratch;
// x19-x28 and d8-d15 are never used, so no callee-saved state is needed
// beyond x29/x30 and the x8 result pointer saved in the frame.

#include "andoc.h"
#include "insn.h"
#include "ir.h"
#include <float.h>
#include <string.h>

//
// 1. Instruction encoder
//

typedef uint32_t A64;
#define A64_UNUSED __attribute__((unused))   // encoders not used by the code generator yet

enum { XZR = 31, SP = 31, LR = 30, FP = 29, IP0 = 16, IP1 = 17 };
enum {
  CC_EQ, CC_NE, CC_CS, CC_CC, CC_MI, CC_PL, CC_VS, CC_VC,
  CC_HI, CC_LS, CC_GE, CC_LT, CC_GT, CC_LE, CC_AL, CC_NV,
};
#define CC_HS CC_CS
#define CC_LO CC_CC

// Move wide. hw is the 16-bit lane index (0..3; 0..1 for 32-bit forms).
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

// add/sub shifted register (no shift); rd/rn are XZR, not SP.
static A64 a64_addsub_reg(bool x, bool sub, bool setf, int rd, int rn, int rm) {
  A64 base = sub ? (setf ? 0x6B000000u : 0x4B000000u) : (setf ? 0x2B000000u : 0x0B000000u);
  return (x ? 0x80000000u : 0) | base | (uint32_t)rm << 16 | rn << 5 | rd;
}

// add/sub extended register, UXTX #0: rd and rn may be SP (rm is 64-bit).
static A64 a64_addsub_uxtx(bool x, bool sub, int rd, int rn, int rm) {
  A64 base = sub ? 0x4B206000u : 0x0B206000u;
  return (x ? 0x80000000u : 0) | base | (uint32_t)rm << 16 | rn << 5 | rd;
}

// add/sub with carry.
static A64 a64_adc(bool x, bool sub, bool setf, int rd, int rn, int rm) {
  A64 base = sub ? (setf ? 0x7A000000u : 0x5A000000u) : (setf ? 0x3A000000u : 0x1A000000u);
  return (x ? 0x80000000u : 0) | base | (uint32_t)rm << 16 | rn << 5 | rd;
}

enum { LOG_AND, LOG_ORR, LOG_EOR, LOG_ANDS, LOG_BIC, LOG_ORN, LOG_EON, LOG_BICS };

// Logical shifted register. rn/rd are XZR, not SP.
static A64 a64_logic_reg(int op, bool x, int rd, int rn, int rm) {
  static const uint32_t base[] = {
    0x0A000000u, 0x2A000000u, 0x4A000000u, 0x6A000000u,
    0x0A200000u, 0x2A200000u, 0x4A200000u, 0x6A200000u,
  };
  return (x ? 0x80000000u : 0) | base[op] | (uint32_t)rm << 16 | rn << 5 | rd;
}

// Logical immediate (AND/ORR/EOR/ANDS only). rd may be SP for AND/ORR/EOR.
static A64 a64_logic_imm(int op, bool x, int rd, int rn, int n, int immr, int imms) {
  static const uint32_t base[] = {0x12000000u, 0x32000000u, 0x52000000u, 0x72000000u};
  return (x ? 0x80000000u : 0) | base[op] | (uint32_t)n << 22 | (uint32_t)immr << 16 |
         (uint32_t)imms << 10 | rn << 5 | rd;
}

// Encodes v as an AArch64 bitmask immediate. Returns false if v is not one.
static bool a64_bitmask_encode(uint64_t v, bool x, int *n, int *immr, int *imms) {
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
    uint64_t pat = (1ull << ones) - 1;
    if (ones == 64)
      pat = ~0ull;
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

// Bitfield move: SBFM / BFM / UBFM.
enum { BF_SBFM = 0x13000000, BF_BFM = 0x33000000, BF_UBFM = 0x53000000 };
static A64 a64_bfm(uint32_t kind, bool x, int rd, int rn, int immr, int imms) {
  return (x ? 0x80400000u : 0) | kind | (uint32_t)immr << 16 | (uint32_t)imms << 10 | rn << 5 | rd;
}

enum { SH_LSL, SH_LSR, SH_ASR, SH_ROR };
static A64 a64_shiftv(int kind, bool x, int rd, int rn, int rm) {
  static const uint32_t base[] = {0x1AC02000u, 0x1AC02400u, 0x1AC02800u, 0x1AC02C00u};
  return (x ? 0x80000000u : 0) | base[kind] | (uint32_t)rm << 16 | rn << 5 | rd;
}

// Multiply-add/subtract: rd = ra +/- rn*rm.
static A64 a64_madd(bool x, bool sub, int rd, int rn, int rm, int ra) {
  return (x ? 0x80000000u : 0) | (sub ? 0x1B008000u : 0x1B000000u) | (uint32_t)rm << 16 |
         (uint32_t)ra << 10 | rn << 5 | rd;
}
static A64 a64_mul(bool x, int rd, int rn, int rm) { return a64_madd(x, false, rd, rn, rm, XZR); }
static A64 a64_umulh(int rd, int rn, int rm) { return 0x9BC07C00u | (uint32_t)rm << 16 | rn << 5 | rd; }
A64_UNUSED static A64 a64_smulh(int rd, int rn, int rm) { return 0x9B407C00u | (uint32_t)rm << 16 | rn << 5 | rd; }
static A64 a64_div(bool x, bool sgn, int rd, int rn, int rm) {
  return (x ? 0x80000000u : 0) | (sgn ? 0x1AC00C00u : 0x1AC00800u) | (uint32_t)rm << 16 | rn << 5 | rd;
}
static A64 a64_rbit(bool x, int rd, int rn) { return (x ? 0xDAC00000u : 0x5AC00000u) | rn << 5 | rd; }
static A64 a64_clz(bool x, int rd, int rn) { return (x ? 0xDAC01000u : 0x5AC01000u) | rn << 5 | rd; }
static A64 a64_rev(bool x, int rd, int rn) { return (x ? 0xDAC00C00u : 0x5AC00800u) | rn << 5 | rd; }
static A64 a64_rev16(bool x, int rd, int rn) { return (x ? 0xDAC00400u : 0x5AC00400u) | rn << 5 | rd; }
A64_UNUSED static A64 a64_rev32(int rd, int rn) { return 0xDAC00800u | rn << 5 | rd; }

// Conditional select family.
static A64 a64_csel(bool x, int rd, int rn, int rm, int cond) {
  return (x ? 0x80000000u : 0) | 0x1A800000u | (uint32_t)rm << 16 | (uint32_t)cond << 12 | rn << 5 | rd;
}
static A64 a64_csneg(bool x, int rd, int rn, int rm, int cond) {
  return (x ? 0x80000000u : 0) | 0x5A800400u | (uint32_t)rm << 16 | (uint32_t)cond << 12 | rn << 5 | rd;
}
// CSET rd, cond  (alias of CSINC rd, zr, zr, invert(cond))
static A64 a64_cset(bool x, int rd, int cond) {
  return (x ? 0x80000000u : 0) | 0x1A9F07E0u | (uint32_t)(cond ^ 1) << 12 | rd;
}

// Branches (offsets in instructions, i.e. bytes / 4).
static A64 a64_b(int32_t imm26) { return 0x14000000u | ((uint32_t)imm26 & 0x3FFFFFFu); }
static A64 a64_bl(int32_t imm26) { return 0x94000000u | ((uint32_t)imm26 & 0x3FFFFFFu); }
static A64 a64_bcond(int cond, int32_t imm19) {
  return 0x54000000u | ((uint32_t)imm19 & 0x7FFFFu) << 5 | (uint32_t)cond;
}
static A64 a64_cbz(bool x, bool nz, int rt, int32_t imm19) {
  return (x ? 0x80000000u : 0) | (nz ? 0x35000000u : 0x34000000u) | ((uint32_t)imm19 & 0x7FFFFu) << 5 | rt;
}
static A64 a64_br(int rn) { return 0xD61F0000u | rn << 5; }
static A64 a64_blr(int rn) { return 0xD63F0000u | rn << 5; }
static A64 a64_ret(int rn) { return 0xD65F0000u | rn << 5; }

// ADR (page=false, byte offset) and ADRP (page=true, offset in pages).
static A64 a64_adr(bool page, int rd, int64_t imm) {
  uint32_t u = (uint32_t)imm & 0x1FFFFFu;
  return (page ? 0x90000000u : 0x10000000u) | (u & 3) << 29 | (u >> 2) << 5 | rd;
}

// Single-register loads/stores. The base opcode selects size, direction and
// signedness; see the table below.
enum {
  MEM_STRB = 0x39000000, MEM_LDRB = 0x39400000, MEM_LDRSB64 = 0x39800000, MEM_LDRSB32 = 0x39C00000,
  MEM_STRH = 0x79000000, MEM_LDRH = 0x79400000, MEM_LDRSH64 = 0x79800000, MEM_LDRSH32 = 0x79C00000,
  MEM_STRW = 0xB9000000, MEM_LDRW = 0xB9400000, MEM_LDRSW = 0xB9800000,
  MEM_STRX = 0xF9000000, MEM_LDRX = 0xF9400000,
  MEM_STRHF = 0x7D000000, MEM_LDRHF = 0x7D400000,
  MEM_STRS = 0xBD000000, MEM_LDRS = 0xBD400000,
  MEM_STRD = 0xFD000000, MEM_LDRD = 0xFD400000,
  MEM_STRQ = 0x3D800000, MEM_LDRQ = 0x3DC00000,
};

// Unsigned scaled 12-bit immediate. byteoff must be a multiple of 1<<scale.
static A64 a64_ldst_uimm(uint32_t op, int scale, int rt, int rn, uint32_t byteoff) {
  return op | ((byteoff >> scale) & 0xFFF) << 10 | (uint32_t)rn << 5 | rt;
}
// Unscaled signed 9-bit immediate (LDUR/STUR): -256..255 bytes.
static A64 a64_ldst_unscaled(uint32_t op, int rt, int rn, int64_t off) {
  return (op & ~0x01000000u) | ((uint32_t)off & 0x1FF) << 12 | (uint32_t)rn << 5 | rt;
}
// Register offset, LSL #0 (rm is a 64-bit index register).
static A64 a64_ldst_reg(uint32_t op, int rt, int rn, int rm) {
  return (op & ~0x01000000u) | 0x00206800u | (uint32_t)rm << 16 | (uint32_t)rn << 5 | rt;
}

// LDP/STP of 64-bit registers. mode: 0 signed offset, 1 pre-index, 2 post-index.
static A64 a64_pair(bool load, int mode, int rt, int rt2, int rn, int64_t off) {
  uint32_t type = mode == 0 ? 2 : mode == 1 ? 3 : 1;
  return 0xA8000000u | type << 23 | (load ? 1u << 22 : 0) | (((uint32_t)(off >> 3)) & 0x7F) << 15 |
         (uint32_t)rt2 << 10 | (uint32_t)rn << 5 | rt;
}

// Exclusive and acquire/release accesses. sz: 0 byte, 1 half, 2 word, 3 dword.
static A64 a64_ldxr(int sz, bool acq, int rt, int rn) {
  return (acq ? 0x085FFC00u : 0x085F7C00u) | (uint32_t)sz << 30 | rn << 5 | rt;
}
static A64 a64_stxr(int sz, bool rel, int rs, int rt, int rn) {
  return (rel ? 0x0800FC00u : 0x08007C00u) | (uint32_t)sz << 30 | (uint32_t)rs << 16 | rn << 5 | rt;
}
static A64 a64_ldar(int sz, int rt, int rn) { return 0x08DFFC00u | (uint32_t)sz << 30 | rn << 5 | rt; }
static A64 a64_stlr(int sz, int rt, int rn) { return 0x089FFC00u | (uint32_t)sz << 30 | rn << 5 | rt; }

// Scalar floating point. dbl selects d (true) or s (false) registers.
enum { FOP_MUL, FOP_DIV, FOP_ADD, FOP_SUB };
static A64 a64_fop(int op, bool dbl, int rd, int rn, int rm) {
  static const uint32_t base[] = {0x1E200800u, 0x1E201800u, 0x1E202800u, 0x1E203800u};
  return base[op] | (dbl ? 0x00400000u : 0) | (uint32_t)rm << 16 | rn << 5 | rd;
}
static A64 a64_fmov_reg(bool dbl, int rd, int rn) { return 0x1E204000u | (dbl ? 0x00400000u : 0) | rn << 5 | rd; }
static A64 a64_fneg(bool dbl, int rd, int rn) { return 0x1E214000u | (dbl ? 0x00400000u : 0) | rn << 5 | rd; }
A64_UNUSED static A64 a64_fabs(bool dbl, int rd, int rn) { return 0x1E20C000u | (dbl ? 0x00400000u : 0) | rn << 5 | rd; }
A64_UNUSED static A64 a64_fsqrt(bool dbl, int rd, int rn) { return 0x1E21C000u | (dbl ? 0x00400000u : 0) | rn << 5 | rd; }
// FCMP rn, rm (or rn, #0.0 when zero is true).
static A64 a64_fcmp(bool dbl, int rn, int rm, bool zero) {
  return 0x1E202000u | (dbl ? 0x00400000u : 0) | (zero ? 0u : (uint32_t)rm << 16) | (zero ? 8u : 0) | rn << 5;
}
// FCVT: to_dbl true converts single -> double; false converts double -> single.
static A64 a64_fcvt(bool to_dbl, int rd, int rn) { return (to_dbl ? 0x1E22C000u : 0x1E624000u) | rn << 5 | rd; }
// FMOV between a GPR (w or x) and an FP register (s or d).
static A64 a64_fmov_to_fp(bool dbl, int rd, int rn) { return (dbl ? 0x9E670000u : 0x1E270000u) | rn << 5 | rd; }
static A64 a64_fmov_from_fp(bool dbl, int rd, int rn) { return (dbl ? 0x9E660000u : 0x1E260000u) | rn << 5 | rd; }
// SCVTF / UCVTF: integer (w or x source) -> s or d.
static A64 a64_cvt_int_to_fp(bool dbl, bool src64, bool uns, int rd, int rn) {
  return (src64 ? 0x80000000u : 0) | 0x1E200000u | (dbl ? 0x00400000u : 0) |
         (uns ? 0x00030000u : 0x00020000u) | rn << 5 | rd;
}
// FCVTZS / FCVTZU: s or d -> integer (w or x destination).
static A64 a64_cvt_fp_to_int(bool dbl, bool dst64, bool uns, int rd, int rn) {
  return (dst64 ? 0x80000000u : 0) | 0x1E200000u | (dbl ? 0x00400000u : 0) | 0x00180000u |
         (uns ? 0x00010000u : 0) | rn << 5 | rd;
}

// Vector helpers used for popcount and q-register moves.
static A64 a64_cnt8b(int rd, int rn) { return 0x0E205800u | rn << 5 | rd; }      // CNT Vd.8B, Vn.8B
static A64 a64_addv8b(int rd, int rn) { return 0x0E31B800u | rn << 5 | rd; }     // ADDV Bd, Vn.8B
static A64 a64_umov_b0(int rd, int rn) { return 0x0E013C00u | rn << 5 | rd; }    // UMOV Wd, Vn.B[0]
static A64 a64_mov_q(int rd, int rn) { return 0x4EA01C00u | (uint32_t)rn << 16 | rn << 5 | rd; }
static A64 a64_movi_zero_q(int rd) { return 0x6F00E400u | rd; }                 // MOVI Vd.2D, #0

// Miscellaneous.
#define A64_NOP 0xD503201Fu
#define A64_DMB_ISH 0xD5033BBFu
#define A64_DMB_ISHLD 0xD50339BFu
#define A64_CLREX 0xD5033F5Fu   // CLREX with the default operand (#15)
static A64 a64_brk(uint32_t imm) { return 0xD4200000u | (imm & 0xFFFF) << 5; }
static A64 a64_mrs_tpidr(int rt) { return 0xD53BD040u | rt; }   // MRS Xt, TPIDR_EL0

//
// 2. Emission state, labels and fixups
//

static ObjFile *OUT;            // the object being filled
static ObjSection *TEXT;        // section receiving the current function
static ByteBuf *TXT;            // its bytes
static Obj *CUR_FN;             // function being generated
static int CUR_FRAME;           // bytes of frame allocated below x29 so far
static int64_t NEXT_LABEL;      // counter for internal label names

typedef struct Label Label;
typedef struct Fixup Fixup;
struct Label {
  char *name;
  int64_t pos;      // byte offset in TXT, or -1 when not defined yet
  Fixup *fixups;    // uses waiting for this label
  int64_t sp_slot; // frame slot of the saved sp this label expects (0 = base)
  char *stub;       // stub that restores sp before jumping here, if any
};
enum { FIX_B26, FIX_B19, FIX_ADR21 };
struct Fixup {
  Fixup *next;
  int64_t at;       // byte offset of the instruction word
  int kind;
};

static HashMap LABELS;      // per function
static Label **ALL_LABELS;  // for resolution at the end of a function
static int NUM_ALL_LABELS, CAP_ALL_LABELS;

// Dynamic stack (VLAs, alloca) in functions that use it: sp is saved in frame
// slots. LIVE_VLA lists the slots of the allocations whose scope is still open
// (in lexical order); BASE_SP_SLOT holds sp after the prologue.
static int64_t *LIVE_VLA;
static int NLIVE_VLA, CAP_LIVE_VLA;
static int64_t BASE_SP_SLOT;
static char *jump_target(char *name);
static bool uses_dynamic_stack(void);

// ND_TRY. The unwinder enters a function at a landing pad, with the registers
// that the function saved, x29 above all, as they were at the call; x0 is the
// exception's pointer and w1 the selector. The pads of a function come after
// its last instruction. A pad restores sp, stores the two values in the
// variables of its ND_TRY and jumps to the handler if the exception is meant
// for it: the selector may be that of an ND_TRY further out.
typedef struct Try Try;
struct Try {
  Try *next;        // the function's next ND_TRY
  Try *outer;       // the ND_TRY around this one
  Node *node;
  EhPad pad;
  char *enter;      // label: x0 and x1 hold the pointer and the selector
  char *handler;
};

static EhFunc EH;          // unwind tables of the function
static Try *ALL_TRY, **LAST_TRY;
static Try *CUR_TRY;       // the ND_TRY whose body the code is in
static Try *CUR_HANDLER;   // the ND_TRY whose handler the code is in
static bool HAS_TRY;
// Frame slot with the current sp for the landing pads of a function that moves
// it, or 0.
static int64_t CUR_SP_SLOT;
static void note_sp(void);
static void live_vla_push(int64_t slot);

static uint32_t cur_word_at(int64_t at) { return buf_read_u32(TXT, at); }
static int64_t here(void) { return (int64_t)TXT->len; }

static void E(A64 w) { buf_u32(TXT, w); }

static Label *get_label(char *name) {
  Label *l = hashmap_get(&LABELS, name);
  if (!l) {
    l = xcalloc(1, sizeof(Label));
    l->name = name;
    l->pos = -1;
    hashmap_put(&LABELS, name, l);
    if (NUM_ALL_LABELS == CAP_ALL_LABELS) {
      CAP_ALL_LABELS = CAP_ALL_LABELS ? CAP_ALL_LABELS * 2 : 64;
      ALL_LABELS = realloc(ALL_LABELS, sizeof(Label *) * CAP_ALL_LABELS);
    }
    ALL_LABELS[NUM_ALL_LABELS++] = l;
  }
  return l;
}

static char *new_label_name(char *prefix) {
  return format(".Lcg.%s.%ld", prefix, (long)NEXT_LABEL++);
}

static void define_label(char *name) {
  Label *l = get_label(name);
  if (l->pos >= 0)
    error("internal error: label defined twice: %s", name);
  l->pos = here();
}

// Emits a branch word whose immediate is filled in when the label is known.
static void emit_fixup(char *name, int kind, A64 word) {
  Label *l = get_label(name);
  Fixup *f = xcalloc(1, sizeof(Fixup));
  f->at = here();
  f->kind = kind;
  f->next = l->fixups;
  l->fixups = f;
  E(word);
}

static void b_label(char *name) { emit_fixup(name, FIX_B26, a64_b(0)); }
static void bcond_label(int cond, char *name) { emit_fixup(name, FIX_B19, a64_bcond(cond, 0)); }
static void cbz_label(bool x, bool nz, int rt, char *name) { emit_fixup(name, FIX_B19, a64_cbz(x, nz, rt, 0)); }
static void adr_label(int rd, char *name) { emit_fixup(name, FIX_ADR21, a64_adr(false, rd, 0)); }

// Resolves every fixup of the labels used by the current function.
static void resolve_labels(void) {
  for (int i = 0; i < NUM_ALL_LABELS; i++) {
    Label *l = ALL_LABELS[i];
    for (Fixup *f = l->fixups; f; f = f->next) {
      if (l->pos < 0)
        error("internal error: undefined label '%s'", l->name);
      int64_t delta = l->pos - f->at;
      uint32_t w = cur_word_at(f->at);
      if (f->kind == FIX_B26) {
        if (delta / 4 < -(1 << 25) || delta / 4 >= (1 << 25))
          error("function too large for a branch");
        w |= (uint32_t)(delta / 4) & 0x3FFFFFF;
      } else if (f->kind == FIX_B19) {
        if (delta / 4 < -(1 << 18) || delta / 4 >= (1 << 18))
          error("function too large for a conditional branch");
        w |= ((uint32_t)(delta / 4) & 0x7FFFF) << 5;
      } else {
        if (delta < -(1 << 20) || delta >= (1 << 20))
          error("function too large for adr");
        uint32_t u = (uint32_t)delta & 0x1FFFFF;
        w |= (u & 3) << 29 | (u >> 2) << 5;
      }
      buf_patch_u32(TXT, f->at, w);
    }
  }
  NUM_ALL_LABELS = 0;
  memset(&LABELS, 0, sizeof(LABELS));
}

// Backward branch to a position already emitted.
static void bcond_back(int cond, int64_t target) { E(a64_bcond(cond, (int32_t)((target - here()) / 4))); }

// Frame allocation. Returns the offset from x29 (negative) of a block of
// `size` bytes aligned to `align`. Alignments above 16 reserve extra room;
// the address is then rounded up at run time (see obj_frame_addr).
static int alloc_frame(int64_t size, int align) {
  if (size < 0)
    size = 0;
  int64_t need = size + (align > 16 ? align - 1 : 0);
  CUR_FRAME = (int)align_to(CUR_FRAME + need, 16);
  return -CUR_FRAME;
}

//
// 3. Memory and constant helpers
//

static int log2_size(int size) {
  switch (size) {
  case 1: return 0;
  case 2: return 1;
  case 4: return 2;
  case 8: return 3;
  case 16: return 4;
  }
  unreachable();
}

// rd = imm (any 64-bit constant) with the shortest movz/movn/movk sequence.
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
    // Use MOVN for the first lane that is not all ones, then MOVK the rest.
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

// rd = rn + off, where rn may be SP. rd must differ from rn unless off fits.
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
  mov_imm(IP1, off);
  E(a64_addsub_uxtx(true, false, rd, rn, IP1));
}

// Loads `size` bytes (signed or zero-extended) from [rn + off] into rt.
// Signed loads of less than 8 bytes always produce a 64-bit result.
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
    add_imm(IP1, rn, off);
    E(a64_ldst_uimm(op, scale, rt, IP1, 0));
  }
}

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
    add_imm(IP1, rn, off);
    E(a64_ldst_uimm(op, scale, rt, IP1, 0));
  }
}

// Floating point loads/stores of s (4), d (8) or q (16) registers.
static void ld_fp(int size, int rt, int rn, int64_t off) {
  uint32_t op = size == 2 ? MEM_LDRHF : size == 4 ? MEM_LDRS : size == 8 ? MEM_LDRD : MEM_LDRQ;
  int scale = log2_size(size);
  if (off >= 0 && off % size == 0 && off / size < 4096)
    E(a64_ldst_uimm(op, scale, rt, rn, (uint32_t)off));
  else if (off >= -256 && off <= 255)
    E(a64_ldst_unscaled(op, rt, rn, off));
  else {
    add_imm(IP1, rn, off);
    E(a64_ldst_uimm(op, scale, rt, IP1, 0));
  }
}

static void st_fp(int size, int rt, int rn, int64_t off) {
  uint32_t op = size == 2 ? MEM_STRHF : size == 4 ? MEM_STRS : size == 8 ? MEM_STRD : MEM_STRQ;
  int scale = log2_size(size);
  if (off >= 0 && off % size == 0 && off / size < 4096)
    E(a64_ldst_uimm(op, scale, rt, rn, (uint32_t)off));
  else if (off >= -256 && off <= 255)
    E(a64_ldst_unscaled(op, rt, rn, off));
  else {
    add_imm(IP1, rn, off);
    E(a64_ldst_uimm(op, scale, rt, IP1, 0));
  }
}

// rd = rn + off for any offset (x17 is used for large ones).
static void mem_addr(int rd, int rn, int64_t off) { add_imm(rd, rn, off); }

// Operand stack: 16-byte slots at x29-relative offsets, one per push depth.
static int PUSH_DEPTH;
static int *PUSH_SLOT;     // frame offset of slot i
static int PUSH_CAP;

// Functions that call setjmp-like functions return twice: the code between
// the setjmp call and a longjmp must not overwrite operand slots that the
// setjmp call site still reads after the second return. Such functions give
// every push its own slot instead of reusing slots by depth.
static bool RETURNS_TWICE;

static void scan_returns_twice(Node *n) {
  for (; n; n = n->next) {
    if (n->kind == ND_FUNCALL && n->lhs && n->lhs->kind == ND_VAR && n->lhs->var->ty->kind == TY_FUNC &&
        strstr(n->lhs->var->name, "setjmp"))
      RETURNS_TWICE = true;
    if (n->kind == ND_TRY)
      HAS_TRY = true;
    scan_returns_twice(n->lhs);
    scan_returns_twice(n->rhs);
    scan_returns_twice(nx(n)->cond);
    scan_returns_twice(nx(n)->then);
    scan_returns_twice(nx(n)->els);
    scan_returns_twice(nx(n)->init);
    scan_returns_twice(nx(n)->inc);
    scan_returns_twice(n->body);
    scan_returns_twice(n->args);
    scan_returns_twice(nx(n)->asm_outputs);
    scan_returns_twice(nx(n)->asm_inputs);
    scan_returns_twice(nx(n)->cas_addr);
    scan_returns_twice(nx(n)->cas_old);
    scan_returns_twice(nx(n)->cas_new);
  }
}

static int push_slot(int depth) {
  if (depth >= PUSH_CAP) {
    int newcap = PUSH_CAP ? PUSH_CAP * 2 : 64;
    while (newcap <= depth)
      newcap *= 2;
    PUSH_SLOT = realloc(PUSH_SLOT, sizeof(int) * newcap);
    for (int i = PUSH_CAP; i < newcap; i++)
      PUSH_SLOT[i] = 0;
    PUSH_CAP = newcap;
  }
  if (RETURNS_TWICE || PUSH_SLOT[depth] == 0)
    PUSH_SLOT[depth] = alloc_frame(16, 16);
  return PUSH_SLOT[depth];
}

static void push_gp(void) { st_gp(8, 0, FP, push_slot(PUSH_DEPTH)); PUSH_DEPTH++; }
static void push_fp(bool dbl) { st_fp(dbl ? 8 : 4, 0, FP, push_slot(PUSH_DEPTH)); PUSH_DEPTH++; }
static void push_q(void) { st_fp(16, 0, FP, push_slot(PUSH_DEPTH)); PUSH_DEPTH++; }

// Pops into a register; the pop reads the slot the matching push wrote.
static void pop_gp(int rt) {
  PUSH_DEPTH--;
  ld_gp(8, false, rt, FP, PUSH_SLOT[PUSH_DEPTH]);
}
static void pop_fp(int rt, bool dbl) {
  PUSH_DEPTH--;
  ld_fp(dbl ? 8 : 4, rt, FP, PUSH_SLOT[PUSH_DEPTH]);
}
static void pop_q(int rt) {
  PUSH_DEPTH--;
  ld_fp(16, rt, FP, PUSH_SLOT[PUSH_DEPTH]);
}

// __int128 values live in x0 (low half) and x1 (high half). The pair is
// spilled to one 16-byte slot: low at +0, high at +8.
static void push_gp2(void) {
  int slot = push_slot(PUSH_DEPTH);
  st_gp(8, 0, FP, slot);
  st_gp(8, 1, FP, slot + 8);
  PUSH_DEPTH++;
}
static void pop_gp2(void) {
  PUSH_DEPTH--;
  ld_gp(8, false, 1, FP, PUSH_SLOT[PUSH_DEPTH] + 8);
  ld_gp(8, false, 0, FP, PUSH_SLOT[PUSH_DEPTH]);
}

// Stores the pair x0:x1 to [rn + 0 .. +15]. rn must not be x0 or x1.
static void store_gp2(int rn) {
  st_gp(8, 0, rn, 0);
  st_gp(8, 1, rn, 8);
}

static void mov_x(int rd, int rm) { E(a64_logic_reg(LOG_ORR, true, rd, XZR, rm)); }
// Reads a slot without popping it.

// Copies n bytes from [sb + soff] to [db + doff]. Bases must not be x13,
// x14, x16 or x17 (scratch). Uses x14 for data and x13 as an index.
static void copy_bytes(int db, int64_t doff, int sb, int64_t soff, int64_t n) {
  if (n <= 0)
    return;
  if (n <= 128) {
    int64_t k = 0;
    while (k < n) {
      int64_t rem = n - k;
      int sz = rem >= 8 ? 8 : rem >= 4 ? 4 : rem >= 2 ? 2 : 1;
      ld_gp(sz, false, 14, sb, soff + k);
      st_gp(sz, 14, db, doff + k);
      k += sz;
    }
    return;
  }
  mem_addr(IP0, sb, soff);
  mem_addr(IP1, db, doff);
  int64_t whole = n & ~7LL;
  E(a64_movz(true, 13, 0, 0));
  int64_t loop = here();
  E(a64_ldst_reg(MEM_LDRX, 14, IP0, 13));
  E(a64_ldst_reg(MEM_STRX, 14, IP1, 13));
  E(a64_addsub_imm(true, false, false, 13, 13, 8, false));
  mov_imm(14, whole);
  E(a64_addsub_reg(true, true, true, XZR, 13, 14));   // cmp x13, x14
  bcond_back(CC_LO, loop);
  for (int64_t k = whole; k < n;) {
    int64_t rem = n - k;
    int sz = rem >= 8 ? 8 : rem >= 4 ? 4 : rem >= 2 ? 2 : 1;
    ld_gp(sz, false, 14, IP0, k);
    st_gp(sz, 14, IP1, k);
    k += sz;
  }
}

// Zeroes n bytes at [base + off]. base must not be x13, x16 or x17.
static void zero_bytes(int base, int64_t off, int64_t n) {
  if (n <= 0)
    return;
  if (n <= 128) {
    int64_t k = 0;
    while (k < n) {
      int64_t rem = n - k;
      int sz = rem >= 8 ? 8 : rem >= 4 ? 4 : rem >= 2 ? 2 : 1;
      if (sz == 8)
        st_gp(8, XZR, base, off + k);
      else
        st_gp(sz, XZR, base, off + k);
      k += sz;
    }
    return;
  }
  mem_addr(IP0, base, off);
  int64_t whole = n & ~7LL;
  E(a64_movz(true, 13, 0, 0));
  int64_t loop = here();
  E(a64_ldst_reg(MEM_STRX, XZR, IP0, 13));
  E(a64_addsub_imm(true, false, false, 13, 13, 8, false));
  mov_imm(14, whole);
  E(a64_addsub_reg(true, true, true, XZR, 13, 14));
  bcond_back(CC_LO, loop);
  for (int64_t k = whole; k < n;) {
    int64_t rem = n - k;
    int sz = rem >= 8 ? 8 : rem >= 4 ? 4 : rem >= 2 ? 2 : 1;
    st_gp(sz, XZR, IP0, k);
    k += sz;
  }
}

// Loads n (1..8) bytes at [base + off] into rt, zero-extended, as a little
// endian integer. base must not be rt.
static void gather_bytes(int rt, int base, int64_t off, int64_t n) {
  if (n == 8 || n == 4 || n == 2 || n == 1) {
    ld_gp((int)n, false, rt, base, off);
    return;
  }
  E(a64_movz(true, rt, 0, 0));
  for (int64_t i = n - 1; i >= 0; i--) {
    ld_gp(1, false, 11, base, off + i);
    E(a64_bfm(BF_UBFM, true, rt, rt, 56, 55));  // lsl #8 (rt <<= 8)
    E(a64_logic_reg(LOG_ORR, true, rt, rt, 11));
  }
}

// Stores the low n (1..8) bytes of rt to [base + off]. rt is not changed.
static void scatter_bytes(int rt, int base, int64_t off, int64_t n) {
  if (n == 8 || n == 4 || n == 2 || n == 1) {
    st_gp((int)n, rt, base, off);
    return;
  }
  E(a64_logic_reg(LOG_ORR, true, 11, XZR, rt));   // mov x11, rt
  for (int64_t i = 0; i < n; i++) {
    st_gp(1, 11, base, off + i);
    E(a64_bfm(BF_UBFM, true, 11, 11, 8, 63));     // x11 >>= 8
  }
}

// Brings x0 to the normalized form of an integer type of the given size.
static void normalize_int(int size, bool is_unsigned) {
  switch (size) {
  case 1:
    if (is_unsigned) E(a64_bfm(BF_UBFM, false, 0, 0, 0, 7));
    else E(a64_bfm(BF_SBFM, true, 0, 0, 0, 7));
    break;
  case 2:
    if (is_unsigned) E(a64_bfm(BF_UBFM, false, 0, 0, 0, 15));
    else E(a64_bfm(BF_SBFM, true, 0, 0, 0, 15));
    break;
  case 4:
    if (is_unsigned) E(a64_bfm(BF_UBFM, false, 0, 0, 0, 31));
    else E(a64_bfm(BF_SBFM, true, 0, 0, 0, 31));
    break;
  default:
    break;
  }
}

// Address of the frame block at x29 + off, rounded up to align. Blocks with
// alignments above 16 were reserved with extra room by alloc_frame. Every
// address of such a block must come through here, never FP + off directly.
static void frame_addr(int rd, int64_t off, int align) {
  if (align <= 16) {
    mem_addr(rd, FP, off);
    return;
  }
  mem_addr(rd, FP, off + (align - 1));
  mov_imm(IP1, -(int64_t)align);
  E(a64_logic_reg(LOG_AND, true, rd, rd, IP1));
}

// Address of a local variable into rd (see frame_addr).
static void obj_frame_addr(int rd, Obj *v) {
  frame_addr(rd, v->offset, v->align > 1 ? v->align : 1);
}

// Frame offset of a local, assigning one if the parser never did.
static void ensure_local(Obj *v) {
  if (v->offset == 0)
    v->offset = alloc_frame(v->ty->kind == TY_VLA ? 8 : v->ty->size, v->align > 1 ? v->align : 1);
}

//
// 4. AAPCS64 classification
//

typedef struct {
  int ngrn;     // next general register (0..8)
  int nsrn;     // next SIMD/FP register (0..8)
  int64_t nsaa; // next stack argument offset
} ArgState;

enum { LOC_NONE, LOC_GP, LOC_FP, LOC_STACK };
typedef struct {
  int kind;         // LOC_*
  int reg;          // first register
  int nregs;        // number of registers (GP: 1 or 2; FP: HFA members)
  int fp_size;      // FP element size: 4, 8 or 16
  bool hfa;         // composite passed in consecutive FP registers
  bool byref;       // composite > 16 bytes: the register or stack slot holds a pointer
  int64_t stack_off;
  int64_t stack_size;
} ArgLoc;

// Counts the scalar leaves of an HFA. Returns false if ty is not an HFA.
// Elements are float (4), double (8), long double (16, quad precision) or
// vectors of one size, whatever is in them (VEC_LEAF + 8 or 16).
enum { VEC_LEAF = 32 };
static bool hfa_scan(Type *ty, int *kind, int *count) {
  switch (ty->kind) {
  case TY_HALF:
  case TY_FLOAT:
  case TY_DOUBLE:
  case TY_LDOUBLE:
  case TY_VECTOR: {
    int k = ty->kind == TY_VECTOR ? VEC_LEAF + ty->size : ty->kind == TY_HALF ? 2 : ty->kind == TY_FLOAT ? 4 : ty->kind == TY_DOUBLE ? 8 : 16;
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

// AAPCS64 alignment of a type for argument passing. A composite's alignment is
// the largest alignment of its members; an __attribute__((aligned)) on the
// composite itself does not raise it. GCC and Clang agree, and tests/abi checks
// it. Scalars use their own alignment.
static int arg_align(Type *ty) {
  if (ty->kind == TY_ARRAY)
    return ty->base->align ? ty->base->align : 1;
  if (ty->kind != TY_STRUCT && ty->kind != TY_UNION)
    return ty->align ? ty->align : 1;
  int a = 1;
  for (Member *m = ty->members; m; m = m->next) {
    int ma = m->align > 0 ? m->align : arg_align(m->ty);
    if (ma > a)
      a = ma;
  }
  return a;
}

// Returns the number of FP members (1..4) if ty is an HFA, else 0.
static int hfa_count(Type *ty, int *elt_size) {
  if (ty->kind != TY_STRUCT && ty->kind != TY_UNION && ty->kind != TY_ARRAY)
    return 0;
  int kind = 0, count = 0;
  if (!hfa_scan(ty, &kind, &count) || count == 0)
    return 0;
  kind %= VEC_LEAF;
  // The members must fill the whole type. An aligned() attribute that pads
  // the type out is not an HFA: gcc passes struct { double d; } aligned(32)
  // (size 32) by reference, not in d0.
  if (ty->size != count * kind)
    return 0;
  *elt_size = kind;
  return count;
}

static bool is_agg(Type *ty) {
  // A VLA is pointer-valued (its value is the address of its storage), so it
  // is not an aggregate for the purposes of passing and copying.
  return ty->kind == TY_STRUCT || ty->kind == TY_UNION || ty->kind == TY_ARRAY;
}

static bool is_fp_ty(Type *ty) {
  return ty->kind == TY_FLOAT || ty->kind == TY_DOUBLE || ty->kind == TY_LDOUBLE || ty->kind == TY_VECTOR;
}

// The address of a C++ class result, the first parameter, goes in x8.
static void classify_sret(ArgLoc *loc) {
  memset(loc, 0, sizeof(*loc));
  loc->kind = LOC_GP;
  loc->reg = 8;
  loc->nregs = 1;
}

static bool is_i128(Type *ty) {
  return ty && ty->kind == TY_INT128;
}

// Places one argument (or return value) of type ty. For stack arguments the
// stack offset is relative to the caller's sp at the call.
static void classify_arg(Type *ty, ArgState *st, ArgLoc *loc) {
  memset(loc, 0, sizeof(*loc));
  int size = ty->size < 0 ? 0 : ty->size;
  if (ty->kind == TY_VOID) {
    loc->kind = LOC_NONE;
    return;
  }
  if (is_fp_ty(ty)) {
    loc->fp_size = ty->kind == TY_LDOUBLE ? 16 : ty->size;
    if (st->nsrn < 8) {
      loc->kind = LOC_FP;
      loc->reg = st->nsrn++;
      loc->nregs = 1;
      return;
    }
    int64_t align = loc->fp_size == 16 ? 16 : 8;
    st->nsaa = align_to(st->nsaa, align);
    loc->kind = LOC_STACK;
    loc->stack_off = st->nsaa;
    loc->stack_size = 8;
    if (loc->fp_size == 16) {
      loc->stack_size = 16;
    }
    st->nsaa += loc->stack_size;
    return;
  }
  if (ty->kind == TY_INT128) {
    // AAPCS64 C.13: 16-byte alignment, so the value starts at an even GP
    // register (an odd NGRN is skipped), or goes to the stack if the pair
    // does not fit (then NGRN = 8 and NSAA is rounded up to 16).
    if (st->ngrn <= 6) {
      st->ngrn += st->ngrn & 1;
      loc->kind = LOC_GP;
      loc->reg = st->ngrn;
      loc->nregs = 2;
      st->ngrn += 2;
      return;
    }
    st->ngrn = 8;
    st->nsaa = align_to(st->nsaa, 16);
    loc->kind = LOC_STACK;
    loc->stack_off = st->nsaa;
    loc->stack_size = 16;
    st->nsaa += 16;
    return;
  }
  if (!is_agg(ty)) {
    // Integers, pointers, enums, bool.
    if (st->ngrn < 8) {
      loc->kind = LOC_GP;
      loc->reg = st->ngrn++;
      loc->nregs = 1;
      return;
    }
    st->nsaa = align_to(st->nsaa, 8);
    loc->kind = LOC_STACK;
    loc->stack_off = st->nsaa;
    loc->stack_size = 8;
    st->nsaa += 8;
    return;
  }
  // Composites.
  if (size == 0) {
    loc->kind = LOC_NONE;
    return;
  }
  int elt = 0;
  int hfa = hfa_count(ty, &elt);
  bool align16 = arg_align(ty) >= 16;
  if (hfa && st->nsrn + hfa <= 8) {
    loc->kind = LOC_FP;
    loc->reg = st->nsrn;
    loc->nregs = hfa;
    loc->fp_size = elt;
    loc->hfa = true;
    st->nsrn += hfa;
    return;
  }
  if (hfa) {
    // Did not fit in the SIMD registers: the HFA itself (by value, not by
    // reference) goes on the stack, and no more SIMD registers are used.
    st->nsrn = 8;
    st->nsaa = align_to(st->nsaa, align16 ? 16 : 8);
    loc->kind = LOC_STACK;
    loc->stack_off = st->nsaa;
    loc->stack_size = align_to(size, 8);
    st->nsaa += loc->stack_size;
    return;
  }
  if (size > 16) {
    // Passed by reference: the caller copies it and passes a pointer.
    loc->byref = true;
    if (st->ngrn < 8) {
      loc->kind = LOC_GP;
      loc->reg = st->ngrn++;
      loc->nregs = 1;
      return;
    }
    st->nsaa = align_to(st->nsaa, 8);
    loc->kind = LOC_STACK;
    loc->stack_off = st->nsaa;
    loc->stack_size = 8;
    st->nsaa += 8;
    return;
  }
  if (hfa) {
    // HFA that did not fit: passed on the stack as a whole.
    st->nsaa = align_to(st->nsaa, align16 ? 16 : 8);
    loc->kind = LOC_STACK;
    loc->stack_off = st->nsaa;
    loc->stack_size = align_to(size, 8);
    st->nsaa += loc->stack_size;
    return;
  }
  int words = (size + 7) / 8;
  if (align16 && (st->ngrn & 1))
    st->ngrn++;
  if (st->ngrn + words <= 8) {
    loc->kind = LOC_GP;
    loc->reg = st->ngrn;
    loc->nregs = words;
    st->ngrn += words;
    return;
  }
  st->ngrn = 8;
  st->nsaa = align_to(st->nsaa, align16 ? 16 : 8);
  loc->kind = LOC_STACK;
  loc->stack_off = st->nsaa;
  loc->stack_size = align_to(size, 8);
  st->nsaa += loc->stack_size;
}

// A composite returned in memory through x8 (larger than 16 bytes).
bool arm64_ret_indirect(Type *ty) {
  return is_agg(ty) && ty->size > 16 && !(hfa_count(ty, &(int){0}) > 0);
}

//
// 5. Expressions
//

static void gen_expr(Node *node);
static void gen_addr(Node *node);
static void gen_stmt(Node *node);

// Emits an external call to a runtime routine (soft-float, etc.).
static void call_sym(char *name) {
  ObjSymbol *sym = obj_symbol(OUT, name);
  obj_reloc(TEXT, here(), R_AARCH64_CALL26, sym, 0);
  E(a64_bl(0));
}

// Address of a global symbol into rd (x0 normally).
static void global_addr(int rd, Obj *var, char *name) {
  ObjSymbol *sym = obj_symbol(OUT, name);
  bool local = (var->is_static || var->is_hidden || var->is_protected || exe_variable(var) || startswith(name, ".L")) &&
               var->is_definition;
  if (local) {
    obj_reloc(TEXT, here(), R_AARCH64_ADR_PREL_PG_HI21, sym, 0);
    E(a64_adr(true, rd, 0));
    obj_reloc(TEXT, here(), R_AARCH64_ADD_ABS_LO12_NC, sym, 0);
    E(a64_addsub_imm(true, false, false, rd, rd, 0, false));
  } else {
    obj_reloc(TEXT, here(), R_AARCH64_ADR_GOT_PAGE, sym, 0);
    E(a64_adr(true, rd, 0));
    obj_reloc(TEXT, here(), R_AARCH64_LD64_GOT_LO12_NC, sym, 0);
    E(a64_ldst_uimm(MEM_LDRX, 3, rd, rd, 0));
  }
}

// Thread-local variable address (general dynamic / TLS descriptor) into x0.
static void tls_addr(Obj *var, char *name) {
  ObjSymbol *sym = obj_symbol(OUT, name);
  obj_reloc(TEXT, here(), R_AARCH64_TLSDESC_ADR_PAGE21, sym, 0);
  E(a64_adr(true, 0, 0));
  obj_reloc(TEXT, here(), R_AARCH64_TLSDESC_LD64_LO12, sym, 0);
  E(a64_ldst_uimm(MEM_LDRX, 3, 1, 0, 0));
  obj_reloc(TEXT, here(), R_AARCH64_TLSDESC_ADD_LO12, sym, 0);
  E(a64_addsub_imm(true, false, false, 0, 0, 0, false));
  obj_reloc(TEXT, here(), R_AARCH64_TLSDESC_CALL, sym, 0);
  E(a64_blr(1));
  E(a64_mrs_tpidr(1));
  E(a64_addsub_reg(true, false, false, 0, 0, 1));
  (void)var;
}

// Address of a variable or function into x0.
static void var_addr(Obj *var) {
  if (var->is_local) {
    ensure_local(var);
    obj_frame_addr(0, var);
    return;
  }
  char *name = obj_symbol_name(var);
  if (var->is_tls)
    tls_addr(var, name);
  else
    global_addr(0, var, name);
}

// Loads a value of type ty from the address in x0 into x0/d0/q0. Aggregates
// stay as addresses.
static void load(Type *ty) {
  switch (ty->kind) {
  case TY_BOOL:
    ld_gp(1, false, 0, 0, 0);
    return;
  case TY_CHAR:
  case TY_SHORT:
  case TY_INT:
  case TY_LONG:
  case TY_LLONG:
  case TY_ENUM:
  case TY_PTR:
    ld_gp(ty->size, !ty->is_unsigned, 0, 0, 0);
    return;
  case TY_VLA:
    // An array-like value is its own address (as for TY_ARRAY): a VLA
    // element such as m[r] of type int[cols] yields the address of the row.
    return;
  case TY_FLOAT:
    ld_fp(4, 0, 0, 0);
    return;
  case TY_DOUBLE:
    ld_fp(8, 0, 0, 0);
    return;
  case TY_VECTOR:
    ld_fp(ty->size, 0, 0, 0);
    return;
  case TY_LDOUBLE:
    ld_fp(16, 0, 0, 0);
    return;
  case TY_INT128:
    // Loads the high half first: the low load overwrites the address in x0.
    ld_gp(8, false, 1, 0, 8);
    ld_gp(8, false, 0, 0, 0);
    return;
  }
}

// Stores the value in x0/d0/q0 to the address in x1.
static void store(Type *ty) {
  switch (ty->kind) {
  case TY_BOOL:
    st_gp(1, 0, 1, 0);
    return;
  case TY_CHAR:
  case TY_SHORT:
  case TY_INT:
  case TY_LONG:
  case TY_LLONG:
  case TY_ENUM:
  case TY_PTR:
    st_gp(ty->size, 0, 1, 0);
    return;
  case TY_FLOAT:
    st_fp(4, 0, 1, 0);
    return;
  case TY_DOUBLE:
    st_fp(8, 0, 1, 0);
    return;
  case TY_VECTOR:
    st_fp(ty->size, 0, 1, 0);
    return;
  case TY_LDOUBLE:
    st_fp(16, 0, 1, 0);
    return;
  case TY_STRUCT:
  case TY_UNION:
    copy_bytes(1, 0, 0, 0, ty->size);
    return;
  }
}

// Sets flags so that NE means "the value is non-zero" for ty in x0/d0/q0.
static void test_nonzero(Type *ty) {
  if (ty->kind == TY_FLOAT) {
    E(a64_fcmp(false, 0, 0, true));
  } else if (ty->kind == TY_DOUBLE) {
    E(a64_fcmp(true, 0, 0, true));
  } else if (ty->kind == TY_LDOUBLE) {
    E(a64_movi_zero_q(1));
    call_sym("__netf2");
    E(a64_addsub_imm(false, true, true, XZR, 0, 0, false));   // cmp w0, #0
  } else if (ty->kind == TY_INT128) {
    E(a64_logic_reg(LOG_ORR, true, 9, 0, 1));                 // x9 = lo | hi
    E(a64_addsub_imm(true, true, true, XZR, 9, 0, false));    // cmp x9, #0
  } else {
    E(a64_addsub_imm(true, true, true, XZR, 0, 0, false));    // cmp x0, #0
  }
}

// Converts the value in x0/d0/q0 from type `from` to type `to`.
static void cast(Type *from, Type *to) {
  if (to->kind == TY_VOID || from->kind == TY_VOID)
    return;
  if (is_agg(from) || is_agg(to) || from->kind == TY_VECTOR || to->kind == TY_VECTOR)
    return;     // vector.c leaves only casts that change nothing
  bool from_fp = is_fp_ty(from), to_fp = is_fp_ty(to);

  bool from128 = from->kind == TY_INT128, to128 = to->kind == TY_INT128;

  if (!from_fp && !to_fp) {
    if (to->kind == TY_BOOL) {
      if (from128) {
        E(a64_logic_reg(LOG_ORR, true, 9, 0, 1));               // x9 = lo | hi
        E(a64_addsub_imm(true, true, true, XZR, 9, 0, false));  // cmp x9, #0
      } else {
        E(a64_addsub_imm(true, true, true, XZR, 0, 0, false));
      }
      E(a64_cset(true, 0, CC_NE));
    } else if (to128 && !from128) {
      // Widen: x0 is already the 64-bit normalized value; x1 is its sign
      // (asr #63) or zero extension.
      bool uns = from->is_unsigned || from->kind == TY_PTR;
      if (uns)
        mov_imm(1, 0);
      else
        E(a64_bfm(BF_SBFM, true, 1, 0, 63, 63));
    } else if (!to128 && to->size < 8) {
      normalize_int(to->size, to->is_unsigned);
    }
    return;
  }

  if (!from_fp) {
    // integer -> floating point
    bool uns = from->is_unsigned || from->kind == TY_PTR;
    if (from128) {
      if (to->kind == TY_LDOUBLE)
        error("__int128 to long double conversion is not supported on aarch64 yet");
      if (to->kind == TY_DOUBLE)
        call_sym(uns ? "__floatuntidf" : "__floattidf");
      else
        call_sym(uns ? "__floatuntisf" : "__floattisf");
      return;
    }
    if (to->kind == TY_LDOUBLE) {
      call_sym(uns ? "__floatunditf" : "__floatditf");
      return;
    }
    E(a64_cvt_int_to_fp(to->kind == TY_DOUBLE, true, uns, 0, 0));
    return;
  }

  if (!to_fp) {
    // floating point -> integer (or _Bool)
    if (to->kind == TY_BOOL) {
      if (from->kind == TY_LDOUBLE) {
        test_nonzero(from);
      } else {
        test_nonzero(from);
      }
      E(a64_cset(true, 0, CC_NE));
      return;
    }
    bool uns = to->is_unsigned;
    if (to128) {
      if (from->kind == TY_LDOUBLE)
        error("long double to __int128 conversion is not supported on aarch64 yet");
      if (from->kind == TY_DOUBLE)
        call_sym(uns ? "__fixunsdfti" : "__fixdfti");
      else
        call_sym(uns ? "__fixunssfti" : "__fixsfti");
      return;
    }
    if (from->kind == TY_LDOUBLE) {
      call_sym(uns ? "__fixunstfdi" : "__fixtfdi");
    } else {
      // Results up to 32 bits use the W-register form, which saturates to the
      // 32-bit range (as gcc does for out-of-range values), then truncates.
      bool dst64 = to->size == 8;
      E(a64_cvt_fp_to_int(from->kind == TY_DOUBLE, dst64, uns, 0, 0));
    }
    if (to->size < 8)
      normalize_int(to->size, to->is_unsigned);
    return;
  }

  // floating point -> floating point
  if (from->kind == to->kind)
    return;
  if (from->kind == TY_LDOUBLE) {
    call_sym(to->kind == TY_FLOAT ? "__trunctfsf2" : "__trunctfdf2");
    return;
  }
  if (to->kind == TY_LDOUBLE) {
    call_sym(from->kind == TY_FLOAT ? "__extendsftf2" : "__extenddftf2");
    return;
  }
  E(a64_fcvt(to->kind == TY_DOUBLE, 0, 0));
}

// Materializes a floating constant (given as its bit pattern) into d0/s0/q0.
static void load_fp_bits(Type *ty, uint64_t lo, uint64_t hi) {
  if (ty->kind == TY_LDOUBLE) {
    int slot = alloc_frame(16, 16);
    mov_imm(9, (int64_t)lo);
    st_gp(8, 9, FP, slot);
    mov_imm(9, (int64_t)hi);
    st_gp(8, 9, FP, slot + 8);
    ld_fp(16, 0, FP, slot);
    return;
  }
  if (ty->kind == TY_FLOAT) {
    mov_imm(9, (int64_t)(lo & 0xFFFFFFFFu));
    E(a64_fmov_to_fp(false, 0, 9));
    return;
  }
  mov_imm(9, (int64_t)lo);
  E(a64_fmov_to_fp(true, 0, 9));
}

// Bit pattern of a long double in the target's format (lo, hi). aarch64 is
// always a quad target, so this is IEEE binary128 whatever the host format.
static void ldouble_bits(long double v, uint64_t *lo, uint64_t *hi) {
  uint8_t bytes[16];
  ldouble_target_bytes(v, bytes);
  memcpy(lo, bytes, 8);
  memcpy(hi, bytes + 8, 8);
}

// Integer literal of an arbitrary integer type, or a floating literal.
static void gen_num(Node *node) {
  Type *ty = node->ty;
  if (is_fp_ty(ty)) {
    uint64_t lo, hi;
    if (ty->kind == TY_LDOUBLE) {
      if (!ldouble_literal_bits(node, &lo, &hi))
        ldouble_bits(nx(node)->fval, &lo, &hi);
    } else if (ty->kind == TY_FLOAT) {
      lo = float_const_bits(nx(node)->fval);
      hi = 0;
    } else {
      lo = double_const_bits(nx(node)->fval);
      hi = 0;
    }
    load_fp_bits(ty, lo, hi);
    return;
  }
  mov_imm(0, node->val);
  if (ty->kind == TY_INT128) {
    // The node holds a 64-bit value: extend it to the 128-bit type.
    if (ty->is_unsigned || node->val >= 0)
      mov_imm(1, 0);
    else
      mov_imm(1, -1);
    return;
  }
  if (ty->size < 8)
    normalize_int(ty->size, ty->is_unsigned);
}

// Lvalue address of a member (struct address in x0 + offset).
static void member_addr(Node *node) {
  gen_expr(node->lhs);   // struct value is its address
  if (node->member->offset)
    add_imm(0, 0, node->member->offset);
}

// Bytes a bit-field occupies from its unit address. A packed field can
// overhang its declared type (e.g. unsigned b:30 at bit 4), so this can exceed
// sizeof(type) or reach past the structure; such fields are accessed byte by byte over exactly this span.
static int bf_span(Member *m) { return (m->bit_offset + m->bit_width + 7) / 8; }

static bool bf_overhangs(Member *m) { return !m->bf_unit; }

// Loads a bitfield (address in x0) and extracts it into x0.
static void load_bitfield(Member *m) {
  int w = m->bit_width, bo = m->bit_offset;
  if (bf_overhangs(m)) {
    // Gather the span into x2 (bytes 0..7, little-endian); a ninth byte, if
    // any, goes to x5 and supplies the top bits. Then shift out the offset.
    int nb = bf_span(m);
    mov_imm(2, 0);
    for (int i = MIN(nb, 8) - 1; i >= 0; i--) {
      E(a64_bfm(BF_UBFM, true, 2, 2, 56, 55));   // x2 <<= 8
      ld_gp(1, false, 4, 0, i);
      E(a64_logic_reg(LOG_ORR, true, 2, 2, 4));
    }
    if (nb > 8) {
      // nb == 9 implies bo >= 1, so the shifts below are 1..63 bits.
      ld_gp(1, false, 5, 0, 8);
      E(a64_bfm(BF_UBFM, true, 5, 5, bo, bo - 1));           // x5 <<= 64 - bo
      E(a64_bfm(BF_UBFM, true, 2, 2, bo, 63));               // x2 >>= bo
      E(a64_logic_reg(LOG_ORR, true, 2, 2, 5));
    } else if (bo) {
      E(a64_bfm(BF_UBFM, true, 2, 2, bo, 63));               // x2 >>= bo
    }
    if (w >= 64)
      E(a64_logic_reg(LOG_ORR, true, 0, XZR, 2));
    else if (m->ty->is_unsigned)
      E(a64_bfm(BF_UBFM, true, 0, 2, 0, w - 1));
    else
      E(a64_bfm(BF_SBFM, true, 0, 2, 0, w - 1));
    return;
  }
  ld_gp(m->bf_unit, false, 0, 0, 0);
  if (m->ty->is_unsigned)
    E(a64_bfm(BF_UBFM, true, 0, 0, bo, bo + w - 1));
  else
    E(a64_bfm(BF_SBFM, true, 0, 0, bo, bo + w - 1));
}

// Stores x0 into the bitfield at the address in x1 and leaves the stored
// (truncated and extended) value in x0.
static void store_bitfield(Member *m) {
  int w = m->bit_width, bo = m->bit_offset;
  E(a64_logic_reg(LOG_ORR, true, 3, XZR, 0));       // x3 = value
  if (bf_overhangs(m)) {
    // Read-modify-write each byte of the span. For byte i, the field bits it
    // holds are bm (bit j of the byte is absolute bit 8i + j), and the value
    // bit that lands on its bit 0 is at offset sh = 8i - bo.
    int nb = bf_span(m);
    for (int i = 0; i < nb; i++) {
      int lo = MAX(bo, 8 * i), hi = MIN(bo + w, 8 * i + 8);
      uint32_t bm = ((1u << (hi - lo)) - 1) << (lo - 8 * i);
      int sh = 8 * i - bo;
      if (sh >= 0)
        E(a64_bfm(BF_UBFM, true, 4, 3, sh, 63));                  // x4 = value >> sh
      else
        E(a64_bfm(BF_UBFM, true, 4, 3, (64 + sh) & 63, 63 + sh)); // x4 = value << -sh
      mov_imm(5, bm);
      E(a64_logic_reg(LOG_AND, true, 4, 4, 5));
      ld_gp(1, false, 2, 1, i);                                   // x2 = old byte
      mov_imm(5, (~bm) & 0xff);
      E(a64_logic_reg(LOG_AND, true, 2, 2, 5));
      E(a64_logic_reg(LOG_ORR, true, 2, 2, 4));
      st_gp(1, 2, 1, i);
    }
  } else {
    uint64_t mask = (w >= 64 ? ~0ull : ((1ull << w) - 1)) << bo;
    int unit = m->bf_unit;
    ld_gp(unit, false, 2, 1, 0);                    // x2 = storage unit
    mov_imm(4, (int64_t)mask);
    // x5 = (value << bo) & mask   (LSL #bo is UBFM #((64 - bo) % 64), #(63 - bo))
    E(a64_bfm(BF_UBFM, true, 5, 3, (64 - bo) & 63, 63 - bo));
    E(a64_logic_reg(LOG_AND, true, 5, 5, 4));
    E(a64_logic_reg(LOG_BIC, true, 2, 2, 4));       // x2 &= ~mask
    E(a64_logic_reg(LOG_ORR, true, 2, 2, 5));
    st_gp(unit, 2, 1, 0);
  }
  // result: value truncated to the field, extended per its type
  if (w >= 64) {
    E(a64_logic_reg(LOG_ORR, true, 0, XZR, 3));
  } else if (m->ty->is_unsigned) {
    E(a64_bfm(BF_UBFM, true, 0, 3, 0, w - 1));
  } else {
    E(a64_bfm(BF_SBFM, true, 0, 3, 0, w - 1));
  }
}

static bool is_bitfield_node(Node *node) {
  return node->kind == ND_MEMBER && node->member && node->member->is_bitfield;
}

// Address of an lvalue (or of a struct-valued expression) into x0.
static void gen_addr(Node *node) {
  switch (node->kind) {
  case ND_VAR:
    var_addr(node->var);
    return;
  case ND_VLA_PTR:
    ensure_local(node->var);
    mem_addr(0, FP, node->var->offset);
    return;
  case ND_DEREF:
    gen_expr(node->lhs);
    return;
  case ND_MEMBER:
    member_addr(node);
    return;
  case ND_COMMA:
    gen_expr(node->lhs);
    gen_addr(node->rhs);
    return;
  case ND_COND: {
    char *els = new_label_name("condaddr.else");
    char *end = new_label_name("condaddr.end");
    gen_expr(nx(node)->cond);
    test_nonzero(nx(node)->cond->ty);
    bcond_label(CC_EQ, els);
    gen_addr(nx(node)->then);
    b_label(end);
    define_label(els);
    gen_addr(nx(node)->els);
    define_label(end);
    return;
  }
  case ND_ASSIGN:
  case ND_FUNCALL:
  case ND_STMT_EXPR:
    if (is_agg(node->ty)) {
      gen_expr(node);
      return;
    }
    break;
  }
  if (is_agg(node->ty)) {
    gen_expr(node);
    return;
  }
  error_tok(node->tok, "internal error: not an lvalue");
}

// Declared in section 7.
static void gen_funcall(Node *node);
static void gen_va_arg(Node *node);
static void gen_builtin(Node *node);
static void gen_atomic(Node *node);
static void gen_cas(Node *node);
static void gen_asm(Node *node);
static void gen_overflow(Node *node);

// Integer or pointer binary operation: lhs in x0, rhs in x1.
static void gen_int_binop(Node *node) {
  Type *ty = node->lhs->ty;
  bool uns = ty->is_unsigned || ty->kind == TY_PTR;
  bool x = true;
  (void)x;
  switch (node->kind) {
  case ND_ADD:
    E(a64_addsub_reg(true, false, false, 0, 0, 1));
    break;
  case ND_SUB:
    E(a64_addsub_reg(true, true, false, 0, 0, 1));
    break;
  case ND_MUL:
    E(a64_mul(true, 0, 0, 1));
    break;
  case ND_DIV:
    E(a64_div(true, !uns, 0, 0, 1));
    break;
  case ND_MOD:
    E(a64_div(true, !uns, 2, 0, 1));
    E(a64_madd(true, true, 0, 2, 1, 0));   // x0 = x0 - x2 * x1
    break;
  case ND_BITAND:
    E(a64_logic_reg(LOG_AND, true, 0, 0, 1));
    break;
  case ND_BITOR:
    E(a64_logic_reg(LOG_ORR, true, 0, 0, 1));
    break;
  case ND_BITXOR:
    E(a64_logic_reg(LOG_EOR, true, 0, 0, 1));
    break;
  case ND_SHL:
    E(a64_shiftv(SH_LSL, true, 0, 0, 1));
    break;
  case ND_SHR:
    E(a64_shiftv(uns ? SH_LSR : SH_ASR, true, 0, 0, 1));
    break;
  case ND_EQ:
  case ND_NE:
  case ND_LT:
  case ND_LE: {
    E(a64_addsub_reg(true, true, true, XZR, 0, 1));   // cmp x0, x1
    int cond;
    if (node->kind == ND_EQ)
      cond = CC_EQ;
    else if (node->kind == ND_NE)
      cond = CC_NE;
    else if (node->kind == ND_LT)
      cond = uns ? CC_LO : CC_LT;
    else
      cond = uns ? CC_LS : CC_LE;
    E(a64_cset(true, 0, cond));
    return;
  }
  default:
    unreachable();
  }
  if (node->ty->size < 8)
    normalize_int(node->ty->size, node->ty->is_unsigned);
}

// Floating point binary operation: lhs in d0, rhs in d1.
static void gen_fp_binop(Node *node) {
  Type *ty = node->lhs->ty;
  bool dbl = ty->kind == TY_DOUBLE;
  if (ty->kind == TY_LDOUBLE) {
    char *name = NULL;
    switch (node->kind) {
    case ND_ADD: name = "__addtf3"; break;
    case ND_SUB: name = "__subtf3"; break;
    case ND_MUL: name = "__multf3"; break;
    case ND_DIV: name = "__divtf3"; break;
    default: error_tok(node->tok, "invalid operands to a long double expression");
    }
    call_sym(name);
    return;
  }
  switch (node->kind) {
  case ND_ADD: E(a64_fop(FOP_ADD, dbl, 0, 0, 1)); return;
  case ND_SUB: E(a64_fop(FOP_SUB, dbl, 0, 0, 1)); return;
  case ND_MUL: E(a64_fop(FOP_MUL, dbl, 0, 0, 1)); return;
  case ND_DIV: E(a64_fop(FOP_DIV, dbl, 0, 0, 1)); return;
  default: unreachable();
  }
}

// Comparisons of floating operands: lhs in d0/q0, rhs in d1/q1. Result in x0.
static void gen_fp_compare(Node *node) {
  Type *ty = node->lhs->ty;
  if (ty->kind == TY_LDOUBLE) {
    char *name;
    int cond;
    switch (node->kind) {
    case ND_EQ: name = "__eqtf2"; cond = CC_EQ; break;
    case ND_NE: name = "__netf2"; cond = CC_NE; break;
    case ND_LT: name = "__lttf2"; cond = CC_LT; break;
    case ND_LE: name = "__letf2"; cond = CC_LE; break;
    default: error_tok(node->tok, "unsupported long double comparison");
    }
    if (node->kind == ND_LT || node->kind == ND_LE) {
      // libgcc: the result is < 0 / <= 0 when ordered and less; unordered
      // returns a value that makes these false.
    }
    call_sym(name);
    E(a64_addsub_imm(false, true, true, XZR, 0, 0, false));   // cmp w0, #0
    E(a64_cset(true, 0, cond));
    return;
  }
  bool dbl = ty->kind == TY_DOUBLE;
  // Ordered comparisons are written so that unordered operands make them
  // false: a < b is b > a, a <= b is b >= a.
  int a = 0, b = 1, cond;
  switch (node->kind) {
  case ND_EQ: cond = CC_EQ; break;
  case ND_NE: cond = CC_NE; break;
  case ND_LT: a = 1; b = 0; cond = CC_GT; break;
  case ND_LE: a = 1; b = 0; cond = CC_GE; break;
  default: unreachable();
  }
  E(a64_fcmp(dbl, a, b, false));
  E(a64_cset(true, 0, cond));
}

// __int128 operation: lhs in x0:x1, rhs in x2:x3 (for shifts, x2 holds the
// count). The result is left in x0:x1. Add, subtract, logic, multiply and
// compare are inline, using the carry flags. Division, remainder and shifts
// call the libgcc-compatible helpers from runtime/int128.c.
static void gen_i128_binop(Node *node) {
  bool uns = node->lhs->ty->is_unsigned;
  switch (node->kind) {
  case ND_ADD:
    E(a64_addsub_reg(true, false, true, 0, 0, 2));    // adds x0, x0, x2
    E(a64_adc(true, false, false, 1, 1, 3));          // adc  x1, x1, x3
    return;
  case ND_SUB:
    E(a64_addsub_reg(true, true, true, 0, 0, 2));     // subs x0, x0, x2
    E(a64_adc(true, true, false, 1, 1, 3));           // sbc  x1, x1, x3
    return;
  case ND_BITAND:
    E(a64_logic_reg(LOG_AND, true, 0, 0, 2));
    E(a64_logic_reg(LOG_AND, true, 1, 1, 3));
    return;
  case ND_BITOR:
    E(a64_logic_reg(LOG_ORR, true, 0, 0, 2));
    E(a64_logic_reg(LOG_ORR, true, 1, 1, 3));
    return;
  case ND_BITXOR:
    E(a64_logic_reg(LOG_EOR, true, 0, 0, 2));
    E(a64_logic_reg(LOG_EOR, true, 1, 1, 3));
    return;
  case ND_MUL:
    // lo = alo*blo; hi = umulh(alo, blo) + alo*bhi + ahi*blo (mod 2^64).
    E(a64_mul(true, 9, 0, 2));
    E(a64_umulh(10, 0, 2));
    E(a64_madd(true, false, 10, 0, 3, 10));
    E(a64_madd(true, false, 10, 1, 2, 10));
    mov_x(0, 9);
    mov_x(1, 10);
    return;
  case ND_DIV:
    call_sym(uns ? "__udivti3" : "__divti3");
    return;
  case ND_MOD:
    call_sym(uns ? "__umodti3" : "__modti3");
    return;
  case ND_SHL:
    call_sym("__ashlti3");
    return;
  case ND_SHR:
    call_sym(uns ? "__lshrti3" : "__ashrti3");
    return;
  case ND_EQ:
  case ND_NE:
    E(a64_logic_reg(LOG_EOR, true, 0, 0, 2));
    E(a64_logic_reg(LOG_EOR, true, 1, 1, 3));
    E(a64_logic_reg(LOG_ORR, true, 0, 0, 1));          // zero iff equal
    E(a64_addsub_imm(true, true, true, XZR, 0, 0, false));
    E(a64_cset(true, 0, node->kind == ND_EQ ? CC_EQ : CC_NE));
    return;
  case ND_LT:
  case ND_LE:
    // cmp lo, then sbcs hi: N, V and C are those of the full 128-bit
    // subtraction, but ADC/SBC set Z from the high word alone, so the Z-based
    // conditions (LE, LS) are not valid. Use the N/V and C conditions only:
    // a < b is lhs - rhs < 0, and a <= b is b - a >= 0 (operands swapped).
    if (node->kind == ND_LT) {
      E(a64_addsub_reg(true, true, true, XZR, 0, 2));  // cmp  x0, x2
      E(a64_adc(true, true, true, XZR, 1, 3));         // sbcs xzr, x1, x3
      E(a64_cset(true, 0, uns ? CC_LO : CC_LT));
    } else {
      E(a64_addsub_reg(true, true, true, XZR, 2, 0));  // cmp  x2, x0
      E(a64_adc(true, true, true, XZR, 3, 1));         // sbcs xzr, x3, x1
      E(a64_cset(true, 0, uns ? CC_HS : CC_GE));
    }
    return;
  default:
    unreachable();
  }
}

// Integer or floating comparison/arith dispatch for ND_ADD..ND_LE.
static void gen_binary(Node *node) {
  Type *ty = node->lhs->ty;
  bool fp = is_fp_ty(ty);
  if (is_i128(ty)) {   // the operand type decides (a shift's result is its lhs type)
    gen_expr(node->lhs);
    push_gp2();
    gen_expr(node->rhs);
    // The shift count (or the right operand) moves to x2:x3.
    mov_x(2, 0);
    mov_x(3, 1);
    pop_gp2();
    gen_i128_binop(node);
    return;
  }
  // lhs first, then rhs; the value of lhs lives in a slot while rhs is computed.
  if (fp) {
    gen_expr(node->lhs);
    if (ty->kind == TY_LDOUBLE) {
      push_q();
      gen_expr(node->rhs);
      E(a64_mov_q(1, 0));
      pop_q(0);
    } else {
      push_fp(ty->kind == TY_DOUBLE);
      gen_expr(node->rhs);
      E(a64_fmov_reg(ty->kind == TY_DOUBLE, 1, 0));
      pop_fp(0, ty->kind == TY_DOUBLE);
    }
    bool cmp = node->kind == ND_EQ || node->kind == ND_NE || node->kind == ND_LT || node->kind == ND_LE;
    if (cmp)
      gen_fp_compare(node);
    else
      gen_fp_binop(node);
    return;
  }
  gen_expr(node->lhs);
  push_gp();
  gen_expr(node->rhs);
  E(a64_logic_reg(LOG_ORR, true, 1, XZR, 0));   // x1 = rhs
  pop_gp(0);
  gen_int_binop(node);
}

// Logical negation: !x is 1 when x is zero.
static void gen_not(Node *node) {
  gen_expr(node->lhs);
  test_nonzero(node->lhs->ty);
  E(a64_cset(true, 0, CC_EQ));
}

static void gen_negate(Node *node) {
  Type *ty = node->ty;
  if (is_i128(ty)) {
    E(a64_addsub_reg(true, true, true, 0, XZR, 0));    // negs x0, xzr, x0
    E(a64_adc(true, true, false, 1, XZR, 1));          // ngc  x1, x1 (sbc xzr, x1)
    return;
  }
  if (ty->kind == TY_FLOAT || ty->kind == TY_DOUBLE) {
    E(a64_fneg(ty->kind == TY_DOUBLE, 0, 0));
    return;
  }
  if (ty->kind == TY_LDOUBLE) {
    // Flip bit 127 of q0 through the stack slot.
    push_q();
    ld_gp(8, false, 9, FP, PUSH_SLOT[PUSH_DEPTH - 1] + 8);
    mov_imm(10, (int64_t)0x8000000000000000ull);
    E(a64_logic_reg(LOG_EOR, true, 9, 9, 10));
    st_gp(8, 9, FP, PUSH_SLOT[PUSH_DEPTH - 1] + 8);
    PUSH_DEPTH--;
    ld_fp(16, 0, FP, PUSH_SLOT[PUSH_DEPTH]);
    return;
  }
  E(a64_addsub_reg(true, true, false, 0, XZR, 0));
  normalize_int(ty->size, ty->is_unsigned);
}

static void gen_bitnot(Node *node) {
  E(a64_logic_reg(LOG_ORN, true, 0, XZR, 0));
  if (is_i128(node->ty))
    E(a64_logic_reg(LOG_ORN, true, 1, XZR, 1));
  normalize_int(node->ty->size, node->ty->is_unsigned);
}

static void gen_logical(Node *node) {
  char *f = new_label_name("logic.false");
  char *end = new_label_name("logic.end");
  gen_expr(node->lhs);
  test_nonzero(node->lhs->ty);
  if (node->kind == ND_LOGAND) {
    bcond_label(CC_EQ, f);
    gen_expr(node->rhs);
    test_nonzero(node->rhs->ty);
    bcond_label(CC_EQ, f);
    E(a64_movz(true, 0, 1, 0));
    b_label(end);
    define_label(f);
    E(a64_movz(true, 0, 0, 0));
  } else {
    char *t = new_label_name("logic.true");
    bcond_label(CC_NE, t);
    gen_expr(node->rhs);
    test_nonzero(node->rhs->ty);
    bcond_label(CC_NE, t);
    E(a64_movz(true, 0, 0, 0));
    b_label(end);
    define_label(t);
    E(a64_movz(true, 0, 1, 0));
  }
  define_label(end);
}

// Assignment expression: lhs = rhs; the value is the stored lhs value.
static void gen_assign(Node *node) {
  Type *lty = node->lhs->ty;
  if (is_bitfield_node(node->lhs)) {
    gen_addr(node->lhs);
    push_gp();
    gen_expr(node->rhs);
    pop_gp(1);
    store_bitfield(node->lhs->member);
    return;
  }
  if (is_agg(lty)) {
    gen_addr(node->lhs);
    push_gp();
    gen_expr(node->rhs);
    pop_gp(1);
    copy_bytes(1, 0, 0, 0, lty->size);
    E(a64_logic_reg(LOG_ORR, true, 0, XZR, 1));
    return;
  }
  if (is_i128(lty)) {
    // The value is in x0:x1, so the address goes through x2.
    gen_addr(node->lhs);
    push_gp();
    gen_expr(node->rhs);
    cast(node->rhs->ty, lty);
    pop_gp(2);
    store_gp2(2);
    return;
  }
  gen_addr(node->lhs);
  push_gp();
  gen_expr(node->rhs);
  cast(node->rhs->ty, lty);
  pop_gp(1);
  store(lty);
}

// An instruction with its operands in the registers insn_direct_regs() names.
static void gen_insn(Node *node) {
  Insn *in = nx(node)->insn;
  int reg[INSN_MAXOPS], slot[INSN_MAXOPS], base = PUSH_DEPTH, k = 0;
  for (Node *a = node->args; a; a = a->next, k++) {
    gen_expr(a);
    if (is_fp_ty(a->ty))
      push_q();
    else
      push_gp();           // aggregates: the address, of a value that stays
    slot[k] = PUSH_SLOT[PUSH_DEPTH - 1];
  }
  insn_direct_regs(in, reg);
  k = 0;
  for (Node *a = node->args; a; a = a->next, k++) {
    int i = in->arg[k];
    AsmOperand *op = &in->s.ops[i];
    if (op->kind != AO_REG || op->cls != AC_FP) {
      ld_gp(8, false, reg[i], FP, slot[k]);
    } else if (is_agg(a->ty)) {
      ld_gp(8, false, 9, FP, slot[k]);
      for (int j = 0; j < in->nregs[i]; j++)
        ld_fp(op->size, reg[i] + j, 9, j * op->size);
    } else {
      ld_fp(is_fp_ty(a->ty) ? a->ty->size : 8, reg[i], FP, slot[k]);
    }
  }
  PUSH_DEPTH = base;
  insn_emit(OUT, TEXT, in, reg, node->tok);
  if (is_agg(node->ty)) {
    ensure_local(node->ret_buffer);
    int align = MAX(16, node->ret_buffer->align);
    frame_addr(9, node->ret_buffer->offset, align);
    for (int j = 0; j < in->nregs[0]; j++)
      st_fp(in->s.ops[0].size, j, 9, j * in->s.ops[0].size);
    frame_addr(0, node->ret_buffer->offset, align);
  } else if (!is_fp_ty(node->ty) && node->ty->kind != TY_VOID && node->ty->size < 8) {
    normalize_int(node->ty->size, node->ty->is_unsigned);
  }
}

// Value of an expression. Aggregates yield their address.
static void gen_expr(Node *node) {
  switch (node->kind) {
  case ND_INSN:
    gen_insn(node);
    return;
  case ND_NULL_EXPR:
    return;
  case ND_EH_SEL:
    mov_imm(0, eh_type_id(node->var));
    return;
  case ND_NUM:
    gen_num(node);
    return;
  case ND_ADD:
  case ND_SUB:
  case ND_MUL:
  case ND_DIV:
  case ND_MOD:
  case ND_BITAND:
  case ND_BITOR:
  case ND_BITXOR:
  case ND_SHL:
  case ND_SHR:
  case ND_EQ:
  case ND_NE:
  case ND_LT:
  case ND_LE:
    gen_binary(node);
    return;
  case ND_NEG:
    gen_expr(node->lhs);
    gen_negate(node);
    return;
  case ND_BITNOT:
    gen_expr(node->lhs);
    gen_bitnot(node);
    return;
  case ND_NOT:
    gen_not(node);
    return;
  case ND_LOGAND:
  case ND_LOGOR:
    gen_logical(node);
    return;
  case ND_ASSIGN:
    gen_assign(node);
    return;
  case ND_COND: {
    char *els = new_label_name("cond.else");
    char *end = new_label_name("cond.end");
    gen_expr(nx(node)->cond);
    test_nonzero(nx(node)->cond->ty);
    bcond_label(CC_EQ, els);
    gen_expr(nx(node)->then);
    b_label(end);
    define_label(els);
    gen_expr(nx(node)->els);
    define_label(end);
    return;
  }
  case ND_COMMA:
    gen_expr(node->lhs);
    gen_expr(node->rhs);
    return;
  case ND_MEMBER:
    gen_addr(node);
    if (is_bitfield_node(node)) {
      load_bitfield(node->member);
      return;
    }
    load(node->ty);
    return;
  case ND_ADDR:
    gen_addr(node->lhs);
    return;
  case ND_DEREF:
    gen_expr(node->lhs);
    load(node->ty);
    return;
  case ND_VAR:
    gen_addr(node);
    if (node->ty->kind == TY_VLA)
      ld_gp(8, false, 0, 0, 0);   // the variable's slot holds the data pointer
    else
      load(node->ty);
    return;
  case ND_VLA_PTR:
    gen_addr(node);
    load(&(Type){.kind = TY_PTR, .size = 8});
    return;
  case ND_CAST:
    gen_expr(node->lhs);
    cast(node->lhs->ty, node->ty);
    return;
  case ND_FUNCALL:
    gen_funcall(node);
    return;
  case ND_STMT_EXPR:
    gen_stmt(node->body);
    return;
  case ND_MEMZERO:
    ensure_local(node->var);
    obj_frame_addr(0, node->var);
    zero_bytes(0, 0, node->var->ty->size);
    return;
  case ND_CAS:
    gen_cas(node);
    return;
  case ND_EXCH:
  case ND_ATOMIC_RMW:
  case ND_ATOMIC_LOAD:
  case ND_ATOMIC_STORE:
  case ND_FENCE:
    gen_atomic(node);
    return;
  case ND_VA_START:
  case ND_VA_ARG:
  case ND_VA_COPY:
    if (node->kind == ND_VA_ARG)
      gen_va_arg(node);
    else
      gen_builtin(node);
    return;
  case ND_ALLOCA:
    gen_expr(node->lhs);
    E(a64_addsub_imm(true, false, false, 0, 0, 15, false));
    mov_imm(IP1, -16);
    E(a64_logic_reg(LOG_AND, true, 0, 0, IP1));
    E(a64_addsub_uxtx(true, true, SP, SP, 0));   // sub sp, sp, x0
    if (uses_dynamic_stack()) {
      // Remember sp after this allocation: jumps out of its scope restore it.
      int slot = alloc_frame(8, 8);
      E(a64_addsub_imm(true, false, false, 9, SP, 0, false));   // mov x9, sp
      st_gp(8, 9, FP, slot);
      if (node->vla_storage)
        live_vla_push(slot);
    }
    note_sp();
    E(a64_addsub_imm(true, false, false, 0, SP, 0, false));   // mov x0, sp
    return;
  case ND_BUILTIN:
    gen_builtin(node);
    return;
  case ND_ASM:
    gen_asm(node);
    return;
  case ND_LABEL_VAL:
    adr_label(0, jump_target(nx(node)->unique_label));
    return;
  }
  error_tok(node->tok, "internal error: unsupported expression kind %d", (int)node->kind);
}

// Leaves of an HFA: scalar float/double/long double members with their offsets.
typedef struct {
  int64_t off;
  int size;
} Leaf;

static void leaves_of(Type *ty, int64_t off, Leaf *out, int *n) {
  if (is_fp_ty(ty) || ty->kind == TY_HALF) {
    out[*n].off = off;
    out[*n].size = ty->size;
    (*n)++;
    return;
  }
  if (ty->kind == TY_ARRAY) {
    for (int i = 0; i < ty->array_len; i++)
      leaves_of(ty->base, off + (int64_t)i * ty->base->size, out, n);
    return;
  }
  if (ty->kind == TY_UNION) {   // of its largest member
    Member *most = ty->members;
    for (Member *m = ty->members; m; m = m->next)
      if (m->ty->size > most->ty->size)
        most = m;
    leaves_of(most->ty, off + most->offset, out, n);
    return;
  }
  for (Member *m = ty->members; m; m = m->next)
    leaves_of(m->ty, off + m->offset, out, n);
}

// rd = the logical AND/ORR/EOR of rn and an immediate (any 64-bit value).
static void logic_imm(int op, bool x, int rd, int rn, uint64_t imm) {
  int n, immr, imms;
  if (a64_bitmask_encode(imm, x, &n, &immr, &imms)) {
    E(a64_logic_imm(op, x, rd, rn, n, immr, imms));
    return;
  }
  mov_imm(IP0, (int64_t)imm);
  E(a64_logic_reg(op, x, rd, rn, IP0));
}

static void call_sym_obj(ObjSymbol *sym) {
  obj_reloc(TEXT, here(), R_AARCH64_CALL26, sym, 0);
  E(a64_bl(0));
}

//
// 6. Statements
//

static char *case_label(Node *c) { return nx(c)->unique_label ? nx(c)->unique_label : nx(c)->label; }

static int X8_SLOT;          // frame slot holding the caller's x8 (indirect result)
static int VA_SAVE;          // frame area: x0-x7 then q0-q7 (variadic functions)
static int VA_NGP, VA_NFP;   // named GP / FP argument registers
static int64_t VA_STACK;     // bytes of named stack arguments
static char *CUR_RET_LABEL;

// Returns a composite value (address in x0) through the ABI for its type.
static void return_aggregate(Type *rt) {
  if (rt->size == 0)
    return;
  if (arm64_ret_indirect(rt)) {
    ld_gp(8, false, 10, FP, X8_SLOT);
    E(a64_logic_reg(LOG_ORR, true, 9, XZR, 0));
    copy_bytes(10, 0, 9, 0, rt->size);
    E(a64_logic_reg(LOG_ORR, true, 0, XZR, 10));
    return;
  }
  E(a64_logic_reg(LOG_ORR, true, 9, XZR, 0));
  int elt = 0;
  if (hfa_count(rt, &elt)) {
    Leaf lv[4];
    int nl = 0;
    leaves_of(rt, 0, lv, &nl);
    for (int j = 0; j < nl; j++)
      ld_fp(lv[j].size, j, 9, lv[j].off);
    return;
  }
  gather_bytes(0, 9, 0, MIN(8, rt->size));
  if (rt->size > 8)
    gather_bytes(1, 9, 8, rt->size - 8);
}

static void gen_return(Node *node) {
  Type *rt = CUR_FN->ty->return_ty;
  if (node->lhs) {
    gen_expr(node->lhs);
    if (is_agg(rt))
      return_aggregate(rt);
    else if (rt->kind != TY_VOID)
      cast(node->lhs->ty, rt);
  }
  b_label(CUR_RET_LABEL);
}

// VLAs or alloca() move sp at run time. A block that declares a VLA records
// sp on entry and puts it back on exit; in functions with VLAs only, loops and
// switches do the same for their break/continue targets, and labels for gotos.
// What alloca() returned lasts until the function returns, so in a function
// that calls it only the exit of a VLA's own block releases anything (which
// frees later alloca() storage too, as GCC documents); jumps out of such a
// block leave the storage in place.
static bool uses_dynamic_stack(void) {
  return CUR_FN && CUR_FN->alloca_bottom;
}

// Jumps, loops and switches release VLA storage.
static bool jumps_restore_sp(void) {
  return uses_dynamic_stack() && !CUR_FN->calls_alloca;
}

static void note_sp(void) {
  if (!CUR_SP_SLOT)
    return;
  E(a64_addsub_imm(true, false, false, 9, SP, 0, false));   // mov x9, sp
  st_gp(8, 9, FP, CUR_SP_SLOT);
}

static int save_sp(void) {
  int slot = alloc_frame(8, 8);
  E(a64_addsub_imm(true, false, false, 9, SP, 0, false));   // mov x9, sp
  st_gp(8, 9, FP, slot);
  return slot;
}

static void restore_sp(int slot) {
  ld_gp(8, false, 9, FP, slot);
  E(a64_addsub_imm(true, false, false, SP, 9, 0, false));   // mov sp, x9
  note_sp();
}

// Jumps out of VLA scopes (C11 6.2.4: a VLA's storage lasts until its scope
// ends). A label's sp level is the sp saved by the innermost VLA or alloca
// allocated before it in lexical order, or the base level if none is live.
// In a function that uses the dynamic stack, a jump to a label goes through a
// stub that reloads sp from that level and then branches to the label; the
// stubs are emitted after the function's epilogue. Other functions are unchanged.
static void live_vla_push(int64_t slot) {
  if (NLIVE_VLA == CAP_LIVE_VLA) {
    CAP_LIVE_VLA = CAP_LIVE_VLA ? CAP_LIVE_VLA * 2 : 8;
    LIVE_VLA = realloc(LIVE_VLA, sizeof(int64_t) * CAP_LIVE_VLA);
  }
  LIVE_VLA[NLIVE_VLA++] = slot;
}

// Target for a jump or &&label to `name`: the label itself, or its stub.
static char *jump_target(char *name) {
  if (!jumps_restore_sp())
    return name;
  Label *l = get_label(name);
  if (!l->stub)
    l->stub = new_label_name("vla.stub");
  return l->stub;
}

static void emit_label_stubs(void) {
  for (int i = 0; i < NUM_ALL_LABELS; i++) {
    Label *l = ALL_LABELS[i];
    if (!l->stub)
      continue;
    define_label(l->stub);
    restore_sp(l->sp_slot ? l->sp_slot : BASE_SP_SLOT);
    b_label(l->name);
  }
}

static void gen_try(Node *node) {
  Try *t = xcalloc(1, sizeof(Try)), *handler = CUR_HANDLER;
  t->outer = CUR_TRY;
  t->node = node;
  t->pad.cleanup = node->eh_cleanup;
  eh_pad_types(&t->pad, nx(node)->eh_types, nx(node)->eh_ntypes);
  if (CUR_TRY)
    eh_pad_add(&t->pad, &CUR_TRY->pad);
  t->enter = new_label_name("eh.enter");
  t->handler = new_label_name("eh.handler");
  *LAST_TRY = t;
  LAST_TRY = &t->next;
  ensure_local(nx(node)->eh_ptr);
  ensure_local(nx(node)->eh_sel);

  char *end = new_label_name("eh.end");
  CUR_TRY = t;
  gen_stmt(nx(node)->then);
  CUR_TRY = t->outer;
  b_label(end);
  define_label(t->handler);
  CUR_HANDLER = t;
  gen_stmt(nx(node)->els);
  CUR_HANDLER = handler;
  define_label(end);
}

// Goes on with the exception of t outside of it.
static void gen_resume(Try *t) {
  obj_frame_addr(9, nx(t->node)->eh_ptr);
  ld_gp(8, false, 0, 9, 0);
  obj_frame_addr(9, nx(t->node)->eh_sel);
  ld_gp(4, false, 1, 9, 0);
  if (t->outer) {
    b_label(t->outer->enter);
    return;
  }
  int64_t call = here();
  call_sym("_Unwind_Resume");
  eh_call(&EH, call, here(), NULL);
  E(a64_brk(1000));
}

static void emit_landing_pads(int frame) {
  for (Try *t = ALL_TRY; t; t = t->next) {
    Node *n = t->node;
    t->pad.pos = here();
    if (CUR_SP_SLOT)
      ld_gp(8, false, 9, FP, CUR_SP_SLOT);
    else
      add_imm(9, FP, -frame);
    E(a64_addsub_imm(true, false, false, SP, 9, 0, false));   // mov sp, x9
    define_label(t->enter);
    obj_frame_addr(9, nx(n)->eh_ptr);
    st_gp(8, 0, 9, 0);
    obj_frame_addr(9, nx(n)->eh_sel);
    st_gp(4, 1, 9, 0);
    if (n->eh_cleanup) {
      b_label(t->handler);
      continue;
    }
    for (int i = 0; i < nx(n)->eh_ntypes; i++) {
      mov_imm(9, eh_type_id(nx(n)->eh_types[i]));
      E(a64_addsub_reg(false, true, true, XZR, 1, 9));   // cmp w1, w9
      bcond_label(CC_EQ, t->handler);
    }
    gen_resume(t);
  }
}

// Set for the body block of a switch: case labels jump into that block past
// its entry, so the switch's own save/restore covers it instead.
static bool switch_body_pending;

static void gen_stmt(Node *node) {
  switch (node->kind) {
  case ND_BLOCK:
    if (uses_dynamic_stack()) {
      bool skip_save = switch_body_pending;
      switch_body_pending = false;
      int slot = skip_save ? 0 : save_sp();
      int live_outer = NLIVE_VLA;   // VLAs declared in this block end with it
      for (Node *n = node->body; n; n = n->next)
        gen_stmt(n);
      bool has_vla = NLIVE_VLA > live_outer;
      NLIVE_VLA = live_outer;
      if (has_vla && slot)
        restore_sp(slot);
      return;
    }
    for (Node *n = node->body; n; n = n->next)
      gen_stmt(n);
    return;
  case ND_EXPR_STMT:
    gen_expr(node->lhs);
    return;
  case ND_NULL_EXPR:
    return;
  case ND_RETURN:
    gen_return(node);
    return;
  case ND_IF: {
    char *els = new_label_name("if.else");
    gen_expr(nx(node)->cond);
    test_nonzero(nx(node)->cond->ty);
    bcond_label(CC_EQ, els);
    gen_stmt(nx(node)->then);
    if (nx(node)->els) {
      char *end = new_label_name("if.end");
      b_label(end);
      define_label(els);
      gen_stmt(nx(node)->els);
      define_label(end);
    } else {
      define_label(els);
    }
    return;
  }
  case ND_FOR: {
    char *begin = new_label_name("for.begin");
    char *brk = nx(node)->brk_label ? nx(node)->brk_label : new_label_name("for.end");
    char *cont = nx(node)->cont_label ? nx(node)->cont_label : new_label_name("for.cont");
    if (nx(node)->init)
      gen_stmt(nx(node)->init);
    int sp_slot = jumps_restore_sp() ? save_sp() : 0;
    define_label(begin);
    if (nx(node)->cond) {
      gen_expr(nx(node)->cond);
      test_nonzero(nx(node)->cond->ty);
      bcond_label(CC_EQ, brk);
    }
    gen_stmt(nx(node)->then);
    define_label(cont);
    if (sp_slot)
      restore_sp(sp_slot);
    if (nx(node)->inc)
      gen_stmt(nx(node)->inc);
    b_label(begin);
    define_label(brk);
    if (sp_slot)
      restore_sp(sp_slot);
    return;
  }
  case ND_DO: {
    char *begin = new_label_name("do.begin");
    char *brk = nx(node)->brk_label ? nx(node)->brk_label : new_label_name("do.end");
    char *cont = nx(node)->cont_label ? nx(node)->cont_label : new_label_name("do.cont");
    int sp_slot = jumps_restore_sp() ? save_sp() : 0;
    define_label(begin);
    gen_stmt(nx(node)->then);
    define_label(cont);
    if (sp_slot)
      restore_sp(sp_slot);
    gen_expr(nx(node)->cond);
    test_nonzero(nx(node)->cond->ty);
    bcond_label(CC_NE, begin);
    define_label(brk);
    if (sp_slot)
      restore_sp(sp_slot);
    return;
  }
  case ND_SWITCH: {
    char *brk = nx(node)->brk_label ? nx(node)->brk_label : new_label_name("sw.end");
    bool uns = nx(node)->cond->ty->is_unsigned;
    int sp_slot = jumps_restore_sp() ? save_sp() : 0;
    gen_expr(nx(node)->cond);
    bool wide = nx(node)->cond->ty->kind == TY_INT128;
    for (Node *c = nx(node)->case_next; c; c = nx(c)->case_next) {
      char *lbl = case_label(c);
      if (wide) {
        // A case label holds 64 bits; its 128-bit value sign-extends them.
        // The scrutinee is x0 (low) : x1 (high), so both halves must match.
        if (nx(c)->begin != nx(c)->end)
          error_tok(c->tok, "case ranges on __int128 are not supported yet");
        char *skip = new_label_name("sw.skip");
        mov_imm(9, nx(c)->begin);
        E(a64_addsub_reg(true, true, true, XZR, 0, 9));   // cmp x0, x9
        bcond_label(CC_NE, skip);
        mov_imm(10, nx(c)->begin < 0 ? -1 : 0);
        E(a64_addsub_reg(true, true, true, XZR, 1, 10));  // cmp x1, x10
        bcond_label(CC_EQ, lbl);
        define_label(skip);
      } else if (nx(c)->begin == nx(c)->end) {
        mov_imm(9, nx(c)->begin);
        E(a64_addsub_reg(true, true, true, XZR, 0, 9));   // cmp x0, x9
        bcond_label(CC_EQ, lbl);
      } else {
        char *skip = new_label_name("sw.skip");
        mov_imm(9, nx(c)->begin);
        E(a64_addsub_reg(true, true, true, XZR, 0, 9));
        bcond_label(uns ? CC_LO : CC_LT, skip);
        mov_imm(9, nx(c)->end);
        E(a64_addsub_reg(true, true, true, XZR, 0, 9));
        bcond_label(uns ? CC_LS : CC_LE, lbl);
        define_label(skip);
      }
    }
    if (nx(node)->default_case)
      b_label(case_label(nx(node)->default_case));
    else
      b_label(brk);
    switch_body_pending = uses_dynamic_stack() && nx(node)->then->kind == ND_BLOCK;
    gen_stmt(nx(node)->then);
    define_label(brk);
    if (sp_slot)
      restore_sp(sp_slot);
    return;
  }
  case ND_CASE:
    define_label(case_label(node));
    if (node->lhs)
      gen_stmt(node->lhs);
    return;
  case ND_LABEL:
    define_label(nx(node)->unique_label ? nx(node)->unique_label : nx(node)->label);
    get_label(nx(node)->unique_label ? nx(node)->unique_label : nx(node)->label)->sp_slot =
        NLIVE_VLA ? LIVE_VLA[NLIVE_VLA - 1] : 0;
    if (nx(node)->unique_label) {
      // &&label in a static initializer relocates against this label, so
      // give it a symbol (a local one: it is only used within this object).
      ObjSymbol *lsym = obj_symbol(OUT, nx(node)->unique_label);
      obj_define(lsym, TEXT, here(), 0, ST_NOTYPE);
      lsym->bind = SB_LOCAL;
    }
    if (node->lhs)
      gen_stmt(node->lhs);
    return;
  case ND_GOTO:
    b_label(jump_target(nx(node)->unique_label ? nx(node)->unique_label : nx(node)->label));
    return;
  case ND_GOTO_EXPR:
    gen_expr(node->lhs);
    E(a64_br(0));
    return;
  case ND_ASM:
    gen_asm(node);
    return;
  case ND_TRY:
    gen_try(node);
    return;
  case ND_EH_RESUME:
    gen_resume(CUR_HANDLER);
    return;
  default:
    gen_expr(node);
    return;
  }
}

//
// 7. Calls, prologue and epilogue, variadic functions
//

// Type of an argument after array/function decay (arguments in the variadic
// part of a call are not converted by the parser, so decay them here).
// Only the class of a decayed argument matters (an 8-byte pointer), so one
// shared pointer-shaped Type serves all of them.
static Type DECAYED_PTR;

static Type *arg_type(Node *a) {
  if (a->ty->kind == TY_ARRAY || a->ty->kind == TY_FUNC) {
    if (DECAYED_PTR.kind != TY_PTR) {
      DECAYED_PTR.kind = TY_PTR;
      DECAYED_PTR.size = 8;
      DECAYED_PTR.align = 8;
      DECAYED_PTR.is_unsigned = true;
    }
    return &DECAYED_PTR;
  }
  return a->ty;
}

static void gen_funcall(Node *node) {
  int nargs = 0;
  for (Node *a = node->args; a; a = a->next)
    nargs++;
  ArgLoc *locs = xcalloc(nargs ? nargs : 1, sizeof(ArgLoc));
  ArgState st = {0, 0, 0};
  int i = 0;
  for (Node *a = node->args; a; a = a->next, i++)
    if (!i && node->func_ty->is_sret)
      classify_sret(&locs[i]);
    else
      classify_arg(arg_type(a), &st, &locs[i]);
  int64_t S = align_to(st.nsaa, 16);

  Obj *direct = (node->lhs->kind == ND_VAR && node->lhs->var->is_function) ? node->lhs->var : NULL;
  int base = PUSH_DEPTH;
  int callee_slot = 0;
  if (!direct) {
    gen_expr(node->lhs);
    push_gp();
    callee_slot = PUSH_SLOT[PUSH_DEPTH - 1];
  }

  bool retagg = is_agg(node->ty) && node->ty->size > 0;
  int ret_off = 0, ret_align = 16;
  if (retagg) {
    if (node->ret_buffer) {
      ensure_local(node->ret_buffer);
      ret_off = node->ret_buffer->offset;
      ret_align = MAX(16, node->ret_buffer->align);
    } else {
      ret_align = MAX(16, node->ty->align);
      ret_off = alloc_frame(node->ty->size, ret_align);
    }
  }

  // Evaluate every argument into its own slot, left to right.
  int argbase = PUSH_DEPTH;
  i = 0;
  for (Node *a = node->args; a; a = a->next, i++) {
    Type *t = arg_type(a);
    gen_expr(a);
    if (is_agg(t)) {
      if (locs[i].byref) {
        // Pass a private copy: the callee may modify its argument. The copy
        // has the argument type's alignment.
        int talign = MAX(16, t->align);
        int tmp = alloc_frame(t->size, talign);
        E(a64_logic_reg(LOG_ORR, true, 9, XZR, 0));
        frame_addr(10, tmp, talign);
        copy_bytes(10, 0, 9, 0, t->size);
        frame_addr(0, tmp, talign);
      }
      push_gp();
    } else if (t->kind == TY_LDOUBLE || t->kind == TY_VECTOR) {
      push_q();
    } else if (is_fp_ty(t)) {
      push_fp(t->kind == TY_DOUBLE);
    } else if (is_i128(t)) {
      push_gp2();
    } else {
      push_gp();
    }
  }

  if (S)
    add_imm(SP, SP, -S);

  // Stack arguments are copied from their slots to the outgoing area.
  i = 0;
  for (Node *a = node->args; a; a = a->next, i++) {
    ArgLoc *L = &locs[i];
    if (L->kind != LOC_STACK)
      continue;
    int slot = PUSH_SLOT[argbase + i];
    if (is_agg(arg_type(a)) && !L->byref) {
      ld_gp(8, false, 9, FP, slot);
      copy_bytes(SP, L->stack_off, 9, 0, arg_type(a)->size);
    } else {
      copy_bytes(SP, L->stack_off, FP, slot, L->stack_size);
    }
  }

  // Register arguments.
  i = 0;
  for (Node *a = node->args; a; a = a->next, i++) {
    ArgLoc *L = &locs[i];
    int slot = PUSH_SLOT[argbase + i];
    if (L->kind == LOC_GP) {
      if (is_agg(arg_type(a)) && !L->byref) {
        ld_gp(8, false, 9, FP, slot);
        for (int w = 0; w < L->nregs; w++)
          gather_bytes(L->reg + w, 9, 8 * w, MIN(8, arg_type(a)->size - 8 * w));
      } else if (is_i128(arg_type(a))) {
        ld_gp(8, false, L->reg, FP, slot);
        ld_gp(8, false, L->reg + 1, FP, slot + 8);
      } else {
        ld_gp(8, false, L->reg, FP, slot);
      }
    } else if (L->kind == LOC_FP) {
      if (L->hfa) {
        Leaf lv[4];
        int nl = 0;
        leaves_of(arg_type(a), 0, lv, &nl);
        ld_gp(8, false, 9, FP, slot);
        for (int j = 0; j < nl; j++)
          ld_fp(lv[j].size, L->reg + j, 9, lv[j].off);
      } else {
        ld_fp(L->fp_size, L->reg, FP, slot);
      }
    }
  }

  if (retagg && arm64_ret_indirect(node->ty))
    frame_addr(8, ret_off, ret_align);
  if (!direct)
    ld_gp(8, false, IP0, FP, callee_slot);

  PUSH_DEPTH = base;
  int64_t call = here();
  if (direct)
    call_sym_obj(obj_symbol(OUT, obj_symbol_name(direct)));
  else
    E(a64_blr(IP0));
  if (!node->nothrow)
    eh_call(&EH, call, here(), CUR_TRY ? &CUR_TRY->pad : NULL);
  if (S)
    add_imm(SP, SP, S);

  // Result.
  Type *rt = node->ty;
  if (retagg) {
    if (arm64_ret_indirect(rt)) {
      frame_addr(0, ret_off, ret_align);
    } else {
      int elt = 0;
      frame_addr(9, ret_off, ret_align);
      if (hfa_count(rt, &elt)) {
        Leaf lv[4];
        int nl = 0;
        leaves_of(rt, 0, lv, &nl);
        for (int j = 0; j < nl; j++)
          st_fp(lv[j].size, j, 9, lv[j].off);
      } else {
        scatter_bytes(0, 9, 0, MIN(8, rt->size));
        if (rt->size > 8)
          scatter_bytes(1, 9, 8, rt->size - 8);
      }
      frame_addr(0, ret_off, ret_align);
    }
  } else if (rt->kind == TY_BOOL) {
    E(a64_addsub_imm(true, true, true, XZR, 0, 0, false));
    E(a64_cset(true, 0, CC_NE));
  } else if (!is_fp_ty(rt) && rt->kind != TY_VOID && rt->size < 8) {
    normalize_int(rt->size, rt->is_unsigned);
  }
}

// Stores an incoming parameter (in registers or on the stack) into its local.
static void store_param(Obj *p, ArgLoc *L) {
  int64_t size = p->ty->size < 0 ? 0 : p->ty->size;
  switch (L->kind) {
  case LOC_NONE:
    return;
  case LOC_GP:
    if (is_agg(p->ty) && !L->byref) {
      obj_frame_addr(10, p);
      for (int w = 0; w < L->nregs; w++)
        scatter_bytes(L->reg + w, 10, 8 * w, MIN(8, size - 8 * w));
    } else if (is_i128(p->ty)) {
      obj_frame_addr(10, p);
      st_gp(8, L->reg, 10, 0);
      st_gp(8, L->reg + 1, 10, 8);
    } else if (L->byref) {
      obj_frame_addr(10, p);
      copy_bytes(10, 0, L->reg, 0, size);
    } else {
      obj_frame_addr(10, p);
      st_gp((int)size, L->reg, 10, 0);
    }
    return;
  case LOC_FP:
    if (L->hfa) {
      Leaf lv[4];
      int nl = 0;
      obj_frame_addr(10, p);
      leaves_of(p->ty, 0, lv, &nl);
      for (int j = 0; j < nl; j++)
        st_fp(lv[j].size, L->reg + j, 10, lv[j].off);
    } else {
      obj_frame_addr(10, p);
      st_fp(L->fp_size, L->reg, 10, 0);
    }
    return;
  case LOC_STACK:
    if (L->byref)
      ld_gp(8, false, 9, FP, 16 + L->stack_off);
    else
      mem_addr(9, FP, 16 + L->stack_off);
    obj_frame_addr(10, p);
    copy_bytes(10, 0, 9, 0, size);
    return;
  }
}

// Emits the stack path of va_arg: the next stack argument, aligned.
static void va_stack_path(int64_t size, bool align16, bool byref, char *end) {
  ld_gp(8, false, 11, 15, 0);                  // __stack
  if (align16) {
    add_imm(11, 11, 15);
    logic_imm(LOG_AND, true, 11, 11, ~15ull);
  }
  int64_t adv = byref ? 8 : align_to(size, 8);
  add_imm(12, 11, adv);
  st_gp(8, 12, 15, 0);
  if (byref)
    ld_gp(8, false, 11, 11, 0);
  E(a64_logic_reg(LOG_ORR, true, 0, XZR, 11));
  b_label(end);
}

// va_arg(ap, T): leaves a pointer to the argument in x0 (AAPCS64 B.4).
static void gen_va_arg(Node *node) {
  Type *T = node->ty->base;  // node->ty is pointer_to(argument type)
  int64_t size = T->size;
  int elt = 0;
  int hfa = hfa_count(T, &elt);
  bool fp_class = is_fp_ty(T) || hfa;
  bool byref = is_agg(T) && size > 16 && !hfa;
  bool align16 = arg_align(T) >= 16 && !byref;   // a pointer is aligned as one
  char *end = new_label_name("va.end");
  char *stk = new_label_name("va.stack");

  gen_expr(node->lhs);
  E(a64_logic_reg(LOG_ORR, true, 15, XZR, 0));    // x15 = &ap

  if (fp_class) {
    int nregs = hfa ? hfa : 1;
    ld_gp(4, true, 9, 15, 28);                     // __vr_offs
    add_imm(10, 9, 16 * nregs);
    E(a64_addsub_imm(true, true, true, XZR, 10, 0, false));
    bcond_label(CC_GT, stk);
    ld_gp(8, false, 11, 15, 16);                   // __vr_top
    E(a64_addsub_reg(true, false, false, 11, 11, 9));
    st_gp(4, 10, 15, 28);
    if (hfa > 1) {
      // HFA members are 16 bytes apart in the save area: gather them.
      Leaf lv[4];
      int nl = 0;
      leaves_of(T, 0, lv, &nl);
      int talign = MAX(16, T->align);
      int tmp = alloc_frame(size, talign);
      frame_addr(10, tmp, talign);
      for (int j = 0; j < nl; j++)
        copy_bytes(10, lv[j].off, 11, 16 * j, lv[j].size);
      frame_addr(0, tmp, talign);
    } else {
      E(a64_logic_reg(LOG_ORR, true, 0, XZR, 11));
    }
    b_label(end);
    define_label(stk);
    // Once an argument goes to the stack, the caller has used up NSRN (AAPCS64
    // C.5 / C.13 set NSRN = 8 when an HFA does not fit), so every later
    // floating point argument is on the stack too.
    st_gp(4, XZR, 15, 28);                         // __vr_offs = 0
    va_stack_path(size, align16, false, end);
    define_label(end);
    return;
  }

  int nregs = byref ? 1 : (int)((size + 7) / 8);
  if (nregs == 0)
    nregs = 1;
  ld_gp(4, true, 9, 15, 24);                       // __gr_offs
  if (align16) {
    add_imm(9, 9, 15);
    logic_imm(LOG_AND, true, 9, 9, ~15ull);
  }
  add_imm(10, 9, 8 * nregs);
  E(a64_addsub_imm(true, true, true, XZR, 10, 0, false));
  bcond_label(CC_GT, stk);
  ld_gp(8, false, 11, 15, 8);                      // __gr_top
  E(a64_addsub_reg(true, false, false, 11, 11, 9));
  st_gp(4, 10, 15, 24);
  if (byref)
    ld_gp(8, false, 11, 11, 0);
  E(a64_logic_reg(LOG_ORR, true, 0, XZR, 11));
  b_label(end);
  define_label(stk);
  // As above for NGRN: a composite that does not fit leaves NGRN = 8.
  st_gp(4, XZR, 15, 24);                           // __gr_offs = 0
  va_stack_path(size, align16, byref, end);
  define_label(end);
}

static void gen_va_start(Node *node) {
  gen_expr(node->lhs);
  E(a64_logic_reg(LOG_ORR, true, 15, XZR, 0));    // x15 = &ap
  add_imm(9, FP, 16 + VA_STACK);
  st_gp(8, 9, 15, 0);                              // __stack
  add_imm(9, FP, VA_SAVE + 64);
  st_gp(8, 9, 15, 8);                              // __gr_top
  add_imm(9, FP, VA_SAVE + 192);
  st_gp(8, 9, 15, 16);                             // __vr_top
  mov_imm(9, -(int64_t)(8 - VA_NGP) * 8);
  st_gp(4, 9, 15, 24);                             // __gr_offs
  mov_imm(9, -(int64_t)(8 - VA_NFP) * 16);
  st_gp(4, 9, 15, 28);                             // __vr_offs
}

static void gen_va_copy(Node *node) {
  gen_expr(node->lhs);
  push_gp();
  gen_expr(node->rhs);                             // x0 = source
  pop_gp(1);                                       // x1 = destination
  copy_bytes(1, 0, 0, 0, 32);
}

static void gen_builtin_va(Node *node) {
  if (node->kind == ND_VA_START)
    gen_va_start(node);
  else
    gen_va_copy(node);
}

// Symbol binding and visibility, as codegen_common.c does for data.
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

// Prologue, parameters, body and epilogue of one function.
static void gen_function(Obj *fn) {
  CUR_FN = fn;
  CUR_FRAME = 0;
  PUSH_DEPTH = 0;
  for (int i = 0; i < PUSH_CAP; i++)
    PUSH_SLOT[i] = 0;
  memset(&LABELS, 0, sizeof(LABELS));
  NUM_ALL_LABELS = 0;
  X8_SLOT = 0;
  VA_SAVE = 0;
  VA_NGP = VA_NFP = 0;
  VA_STACK = 0;
  RETURNS_TWICE = HAS_TRY = false;
  if (fn->body)
    scan_returns_twice(fn->body);
  CUR_RET_LABEL = new_label_name("ret");
  NLIVE_VLA = 0;
  CUR_SP_SLOT = 0;
  ALL_TRY = CUR_TRY = CUR_HANDLER = NULL;
  LAST_TRY = &ALL_TRY;

  ObjSection *sec = text_section(OUT, fn);
  while (sec->data.len % 16)
    buf_u32(&sec->data, A64_NOP);
  TEXT = sec;
  TXT = &sec->data;
  int64_t start = here();
  ObjSymbol *sym = obj_symbol(OUT, obj_symbol_name(fn));

  // Prologue: stp x29, x30, [sp, #-16]!; mov x29, sp; sub sp, sp, #frame
  eh_start(&EH, start);
  E(a64_pair(false, 1, FP, LR, SP, -16));
  eh_cfa(&EH, here(), SP, 16);
  eh_saved(&EH, here(), FP, false, -16);
  eh_saved(&EH, here(), LR, false, -8);
  E(a64_addsub_imm(true, false, false, FP, SP, 0, false));
  eh_cfa(&EH, here(), FP, 16);
  int64_t patch = here();
  E(a64_movz(true, IP0, 0, 0));
  E(a64_movk(true, IP0, 0, 1));
  E(a64_addsub_uxtx(true, true, SP, SP, IP0));
  if (uses_dynamic_stack()) {
    BASE_SP_SLOT = alloc_frame(8, 8);
    E(a64_addsub_imm(true, false, false, 9, SP, 0, false));   // mov x9, sp
    st_gp(8, 9, FP, BASE_SP_SLOT);
    if (HAS_TRY)
      CUR_SP_SLOT = alloc_frame(8, 8);
    note_sp();
  }

  Type *rt = fn->ty->return_ty;
  if (arm64_ret_indirect(rt)) {
    X8_SLOT = alloc_frame(8, 8);
    st_gp(8, 8, FP, X8_SLOT);
  }

  for (Obj *v = fn->locals; v; v = v->next) {
    int64_t size = v->ty->kind == TY_VLA ? 8 : (v->ty->size < 0 ? 0 : v->ty->size);
    v->offset = alloc_frame(size, v->align > 1 ? v->align : 1);
  }

  for (Obj *p = fn->params; p; p = p->next)
    ensure_local(p);

  if (fn->is_variadic_def) {
    VA_SAVE = alloc_frame(192, 16);
    for (int r = 0; r < 8; r++)
      st_gp(8, r, FP, VA_SAVE + 8 * r);
    for (int r = 0; r < 8; r++)
      st_fp(16, r, FP, VA_SAVE + 64 + 16 * r);
  }

  ArgState ast = {0, 0, 0};
  for (Obj *p = fn->params; p; p = p->next) {
    ArgLoc L;
    if (p == fn->params && fn->ty->is_sret)
      classify_sret(&L);
    else
      classify_arg(p->ty, &ast, &L);
    store_param(p, &L);
  }
  if (fn->is_variadic_def) {
    VA_NGP = ast.ngrn;
    VA_NFP = ast.nsrn;
    VA_STACK = ast.nsaa;
  }

  int nsaves = asm_fn_saves(fn);
  int64_t *saves = xcalloc(nsaves + 1, sizeof(int64_t));
  for (int i = 0; i < nsaves; i++)
    saves[i] = alloc_frame(16, 16);
  asm_fn_save(OUT, TEXT, fn, saves, false);
  asm_fn_unwind(&EH, here(), fn, saves);

  if (fn->body)
    gen_stmt(fn->body);
  if (!strcmp(obj_symbol_name(fn), "main"))
    E(a64_movz(true, 0, 0, 0));
  define_label(CUR_RET_LABEL);
  asm_fn_save(OUT, TEXT, fn, saves, true);
  E(a64_addsub_imm(true, false, false, SP, FP, 0, false));   // mov sp, x29
  E(a64_pair(true, 2, FP, LR, SP, 16));                       // ldp x29, x30, [sp], #16
  E(a64_ret(LR));
  emit_label_stubs();

  int total = (int)align_to(CUR_FRAME, 16);
  emit_landing_pads(total);
  buf_patch_u32(TXT, patch, a64_movz(true, IP0, total & 0xFFFF, 0));
  buf_patch_u32(TXT, patch + 4, a64_movk(true, IP0, (total >> 16) & 0xFFFF, 1));
  resolve_labels();

  obj_define(sym, TEXT, start, here() - start, ST_FUNC);
  set_binding(sym, fn);
  eh_emit(OUT, TEXT, &EH, here());
}

//
// 8. Builtins, atomics, inline assembly
//

static void gen_popcount(void) {
  E(a64_fmov_to_fp(true, 0, 0));          // d0 = x0
  E(a64_cnt8b(0, 0));
  E(a64_addv8b(0, 0));
  E(a64_umov_b0(0, 0));
}

// Overflow-checked arithmetic. Operands are taken with their own signedness;
// the exact result is computed in 128 bits (add/sub) or as a magnitude with a
// sign (mul) and then checked against the result type.
static void gen_overflow(Node *node) {
  Type *at = node->lhs->ty, *bt = node->rhs->ty;
  Type *T = nx(node)->cond->ty->base;
  if (is_i128(at) || is_i128(bt) || is_i128(T))
    error_tok(node->tok, "__int128 overflow builtins are not supported on aarch64 yet");
  bool sa = !at->is_unsigned && at->kind != TY_PTR;
  bool sb = !bt->is_unsigned && bt->kind != TY_PTR;
  int bits = T->size * 8;

  gen_expr(node->lhs);
  push_gp();
  gen_expr(node->rhs);
  push_gp();
  gen_expr(nx(node)->cond);
  push_gp();
  pop_gp(4);    // x4 = result pointer
  pop_gp(3);    // x3 = b
  pop_gp(2);    // x2 = a

  // x9 = overflow flag (1 = overflow); x5 = low result word.
  if (node->builtin != BI_MUL_OVERFLOW) {
    // 128-bit exact value: (x6:x5) = a +/- b.
    if (sa)
      E(a64_bfm(BF_SBFM, true, 7, 2, 63, 63));   // x7 = a >> 63 (arithmetic)
    if (sb)
      E(a64_bfm(BF_SBFM, true, 8, 3, 63, 63));   // x8 = b >> 63
    int ahi = sa ? 7 : XZR, bhi = sb ? 8 : XZR;
    if (node->builtin == BI_ADD_OVERFLOW) {
      E(a64_addsub_reg(true, false, true, 5, 2, 3));
      E(a64_adc(true, false, false, 6, ahi, bhi));
    } else {
      E(a64_addsub_reg(true, true, true, 5, 2, 3));
      E(a64_adc(true, true, false, 6, ahi, bhi));
    }
    // overflow if the value does not fit T
    if (!T->is_unsigned) {
      if (T->size == 8) {
        E(a64_bfm(BF_SBFM, true, 11, 5, 63, 63));
        E(a64_addsub_reg(true, true, true, XZR, 6, 11));
        E(a64_cset(true, 9, CC_NE));
      } else {
        E(a64_bfm(BF_SBFM, true, 10, 5, 0, bits - 1));   // sign-extend low bits
        E(a64_addsub_reg(true, true, true, XZR, 10, 5));
        E(a64_cset(true, 9, CC_NE));
        E(a64_bfm(BF_SBFM, true, 11, 5, 63, 63));
        E(a64_addsub_reg(true, true, true, XZR, 6, 11));
        E(a64_cset(true, 12, CC_NE));
        E(a64_logic_reg(LOG_ORR, true, 9, 9, 12));
      }
    } else {
      E(a64_addsub_reg(true, true, true, XZR, 6, XZR));  // cmp x6, #0
      E(a64_cset(true, 9, CC_NE));
      if (bits < 64) {
        E(a64_bfm(BF_UBFM, true, 10, 5, bits, 63));      // x10 = lo >> bits
        E(a64_addsub_reg(true, true, true, XZR, 10, XZR));
        E(a64_cset(true, 12, CC_NE));
        E(a64_logic_reg(LOG_ORR, true, 9, 9, 12));
      }
    }
  } else {
    // magnitudes: x5 = |a|, x6 = |b|, x7/x8 = sign bits, x9:x10 = |a|*|b|
    if (sa) {
      E(a64_bfm(BF_UBFM, true, 7, 2, 63, 63));        // x7 = sign bit of a
      E(a64_addsub_imm(true, true, true, XZR, 2, 0, false));
      E(a64_csneg(true, 5, 2, 2, CC_GE));           // x5 = a < 0 ? -a : a
    } else {
      E(a64_movz(true, 7, 0, 0));
      E(a64_logic_reg(LOG_ORR, true, 5, XZR, 2));
    }
    if (sb) {
      E(a64_bfm(BF_UBFM, true, 8, 3, 63, 63));
      E(a64_addsub_imm(true, true, true, XZR, 3, 0, false));
      E(a64_csneg(true, 6, 3, 3, CC_GE));
    } else {
      E(a64_movz(true, 8, 0, 0));
      E(a64_logic_reg(LOG_ORR, true, 6, XZR, 3));
    }
    E(a64_umulh(9, 5, 6));
    E(a64_mul(true, 10, 5, 6));
    E(a64_addsub_reg(true, true, true, XZR, 9, XZR));
    E(a64_cset(true, 9, CC_NE));                       // high part non-zero
    E(a64_logic_reg(LOG_EOR, true, 13, 7, 8));         // x13 = result is negative
    if (!T->is_unsigned) {
      uint64_t pos = bits == 64 ? (1ull << 63) - 1 : (1ull << (bits - 1)) - 1;
      uint64_t neg = bits == 64 ? (1ull << 63) : (1ull << (bits - 1));
      mov_imm(11, (int64_t)pos);
      mov_imm(12, (int64_t)neg);
      E(a64_addsub_reg(true, true, true, XZR, 13, XZR));
      E(a64_csel(true, 11, 12, 11, CC_NE));           // x11 = limit
      E(a64_addsub_reg(true, true, true, XZR, 10, 11));
      E(a64_cset(true, 12, CC_HI));
      E(a64_logic_reg(LOG_ORR, true, 9, 9, 12));
    } else {
      E(a64_addsub_reg(true, true, true, XZR, 13, XZR));
      E(a64_cset(true, 12, CC_NE));                   // negative
      E(a64_addsub_reg(true, true, true, XZR, 10, XZR));
      E(a64_cset(true, 11, CC_NE));                   // magnitude non-zero
      E(a64_logic_reg(LOG_AND, true, 12, 12, 11));    // negative and non-zero
      E(a64_logic_reg(LOG_ORR, true, 9, 9, 12));
      uint64_t max = bits == 64 ? ~0ull : ((1ull << bits) - 1);
      mov_imm(11, (int64_t)max);
      E(a64_addsub_reg(true, true, true, XZR, 10, 11));
      E(a64_cset(true, 12, CC_HI));
      E(a64_logic_reg(LOG_ORR, true, 9, 9, 12));
    }
    // value = negative ? -|r| : |r|
    E(a64_addsub_reg(true, true, true, XZR, 13, XZR));
    E(a64_csneg(true, 5, 10, 10, CC_EQ));
  }
  st_gp(T->size, 5, 4, 0);
  E(a64_addsub_imm(true, true, true, XZR, 9, 0, false));   // cmp x9, #0
  E(a64_cset(true, 0, CC_NE));                              // result: overflow (x9 != 0)
}

// __builtin_* that compute on lhs; result in x0 or w0.
static void gen_builtin(Node *node) {
  if (node->kind == ND_VA_START || node->kind == ND_VA_COPY) {
    gen_builtin_va(node);
    return;
  }
  bool x = node->lhs ? node->lhs->ty->size == 8 : true;
  switch (node->builtin) {
  case BI_TRAP:
  case BI_UNREACHABLE:
    E(a64_brk(1000));
    return;
  case BI_UMULH:
    gen_expr(node->lhs);
    push_gp();
    gen_expr(node->rhs);
    E(a64_logic_reg(LOG_ORR, true, 1, XZR, 0));   // x1 = rhs
    pop_gp(0);
    E(a64_umulh(0, 0, 1));
    return;
  case BI_CLZ:
    gen_expr(node->lhs);
    E(a64_clz(x, 0, 0));
    return;
  case BI_CTZ:
    gen_expr(node->lhs);
    E(a64_rbit(x, 0, 0));
    E(a64_clz(x, 0, 0));
    return;
  case BI_POPCOUNT:
    gen_expr(node->lhs);
    gen_popcount();
    return;
  case BI_PARITY:
    gen_expr(node->lhs);
    gen_popcount();
    logic_imm(LOG_AND, false, 0, 0, 1);
    return;
  case BI_FFS:
    // ffs(x) = x == 0 ? 0 : ctz(x) + 1
    gen_expr(node->lhs);
    E(a64_rbit(x, 1, 0));
    E(a64_clz(x, 1, 1));
    E(a64_addsub_imm(x, false, false, 1, 1, 1, false));
    E(a64_addsub_imm(x, true, true, XZR, 0, 0, false));
    E(a64_csel(x, 0, XZR, 1, CC_EQ));
    return;
  case BI_CLRSB:
    // clrsb(x) = clz(x ^ (x >> (w-1))) - 1
    gen_expr(node->lhs);
    E(a64_bfm(BF_SBFM, x, 1, 0, x ? 63 : 31, x ? 63 : 31));
    E(a64_logic_reg(LOG_EOR, x, 1, 0, 1));
    E(a64_clz(x, 0, 1));
    E(a64_addsub_imm(false, true, false, 0, 0, 1, false));
    return;
  case BI_BSWAP16:
    gen_expr(node->lhs);
    E(a64_rev16(false, 0, 0));
    normalize_int(2, true);
    return;
  case BI_BSWAP32:
    gen_expr(node->lhs);
    E(a64_rev(false, 0, 0));
    return;
  case BI_BSWAP64:
    gen_expr(node->lhs);
    E(a64_rev(true, 0, 0));
    return;
  case BI_FRAME_ADDRESS:
    E(a64_addsub_imm(true, false, false, 0, FP, 0, false));
    return;
  case BI_RETURN_ADDRESS:
    ld_gp(8, false, 0, FP, 8);
    return;
  case BI_ADD_OVERFLOW:
  case BI_SUB_OVERFLOW:
  case BI_MUL_OVERFLOW:
    gen_overflow(node);
    return;
  case BI_PREFETCH:
    gen_expr(node->lhs);
    return;
  }
  error_tok(node->tok, "internal error: unsupported builtin %d", (int)node->builtin);
}

// Atomic access helpers. sz is log2 of the access size.
static int size_log2_of(Type *ty) { return log2_size(ty->size); }

// Moves a floating value in d0/s0 into x0 (its bit pattern), or does nothing.
static void fp_to_bits(Type *ty) {
  if (ty->kind == TY_DOUBLE)
    E(a64_fmov_from_fp(true, 0, 0));
  else if (ty->kind == TY_FLOAT)
    E(a64_fmov_from_fp(false, 0, 0));
}

static void bits_to_fp(Type *ty) {
  if (ty->kind == TY_DOUBLE)
    E(a64_fmov_to_fp(true, 0, 0));
  else if (ty->kind == TY_FLOAT)
    E(a64_fmov_to_fp(false, 0, 0));
}

static void gen_atomic(Node *node) {
  if (is_i128(node->ty))
    error_tok(node->tok, "__int128 atomic operations are not supported on aarch64 yet");
  switch (node->kind) {
  case ND_FENCE:
    E(A64_DMB_ISH);
    return;
  case ND_ATOMIC_LOAD: {
    Type *T = node->ty;
    int sz = size_log2_of(T);
    gen_expr(node->lhs);
    E(a64_logic_reg(LOG_ORR, true, 9, XZR, 0));
    E(a64_ldar(sz, 0, 9));
    if (is_fp_ty(T)) {
      bits_to_fp(T);
      return;
    }
    if (T->size < 8)
      normalize_int(T->size, T->is_unsigned);
    return;
  }
  case ND_ATOMIC_STORE: {
    Type *T = node->rhs->ty;
    int sz = size_log2_of(node->lhs->ty->base);
    gen_expr(node->lhs);
    push_gp();
    gen_expr(node->rhs);
    cast(node->rhs->ty, node->lhs->ty->base);
    fp_to_bits(node->lhs->ty->base);
    (void)T;
    pop_gp(9);
    E(a64_stlr(sz, 0, 9));
    return;
  }
  case ND_EXCH: {
    Type *T = node->lhs->ty->base;
    int sz = size_log2_of(T);
    gen_expr(node->lhs);
    push_gp();
    gen_expr(node->rhs);
    cast(node->rhs->ty, T);
    fp_to_bits(T);
    E(a64_logic_reg(LOG_ORR, true, 11, XZR, 0));  // x11 = new value
    pop_gp(9);                                     // x9 = address
    char *loop = new_label_name("xchg.loop");
    define_label(loop);
    E(a64_ldxr(sz, true, 10, 9));
    E(a64_stxr(sz, true, 12, 11, 9));
    cbz_label(false, true, 12, loop);              // cbnz w12, loop
    E(a64_logic_reg(LOG_ORR, true, 0, XZR, 10));
    if (is_fp_ty(T)) {
      bits_to_fp(T);
    } else if (T->size < 8) {
      normalize_int(T->size, T->is_unsigned);
    }
    return;
  }
  case ND_ATOMIC_RMW: {
    Type *T = node->lhs->ty->base;
    int sz = size_log2_of(T);
    gen_expr(node->lhs);
    push_gp();
    gen_expr(node->rhs);
    cast(node->rhs->ty, T);
    fp_to_bits(T);
    E(a64_logic_reg(LOG_ORR, true, 11, XZR, 0));  // x11 = operand
    pop_gp(9);
    char *loop = new_label_name("rmw.loop");
    define_label(loop);
    E(a64_ldxr(sz, true, 10, 9));                  // x10 = old
    switch (nx(node)->atomic_op) {
    case AT_ADD: E(a64_addsub_reg(true, false, false, 12, 10, 11)); break;
    case AT_SUB: E(a64_addsub_reg(true, true, false, 12, 10, 11)); break;
    case AT_AND: E(a64_logic_reg(LOG_AND, true, 12, 10, 11)); break;
    case AT_OR: E(a64_logic_reg(LOG_ORR, true, 12, 10, 11)); break;
    case AT_XOR: E(a64_logic_reg(LOG_EOR, true, 12, 10, 11)); break;
    case AT_NAND:
      E(a64_logic_reg(LOG_AND, true, 12, 10, 11));
      E(a64_logic_reg(LOG_ORN, true, 12, XZR, 12));   // x12 = ~(x10 & x11)
      break;
    }
    E(a64_stxr(sz, true, 13, 12, 9));
    cbz_label(false, true, 13, loop);
    E(a64_logic_reg(LOG_ORR, true, 0, XZR, node->atomic_fetch_first ? 10 : 12));
    if (T->size < 8)
      normalize_int(T->size, T->is_unsigned);
    return;
  }
  default:
    unreachable();
  }
}

// __atomic_compare_exchange: returns 1 on success, else 0 and stores the
// current value through the expected pointer.
static void gen_cas(Node *node) {
  Type *T = nx(node)->cas_addr->ty->base;
  if (is_i128(T))
    error_tok(node->tok, "__int128 atomic operations are not supported on aarch64 yet");
  int sz = size_log2_of(T);
  int size = T->size;
  gen_expr(nx(node)->cas_addr);
  push_gp();
  gen_expr(nx(node)->cas_old);
  push_gp();
  gen_expr(nx(node)->cas_new);
  cast(nx(node)->cas_new->ty, T);
  fp_to_bits(T);
  E(a64_logic_reg(LOG_ORR, true, 11, XZR, 0));   // x11 = desired
  pop_gp(15);                                     // x15 = expected pointer
  pop_gp(9);                                      // x9 = address
  ld_gp(size, false, 10, 15, 0);                  // x10 = expected value
  char *loop = new_label_name("cas.loop");
  char *fail = new_label_name("cas.fail");
  char *done = new_label_name("cas.done");
  define_label(loop);
  E(a64_ldxr(sz, true, 12, 9));                   // x12 = current
  E(a64_addsub_reg(true, true, true, XZR, 12, 10));
  bcond_label(CC_NE, fail);
  E(a64_stxr(sz, true, 13, 11, 9));
  cbz_label(false, true, 13, loop);
  E(a64_movz(true, 0, 1, 0));
  b_label(done);
  define_label(fail);
  E(A64_CLREX);
  st_gp(size, 12, 15, 0);
  E(a64_movz(true, 0, 0, 0));
  define_label(done);
}

// asm statements (asm_stmt.c): the inputs are evaluated into frame slots, then
// loaded into the registers that the plan gives them.
static void gen_asm(Node *node) {
  AsmStmt *s = nx(node)->asm_stmt;
  int nin = 0;
  AsmPlan plan = asm_direct_plan(s, nx(node)->asm_inputs);
  int64_t *in = xcalloc(s->nops + 1, sizeof(int64_t)), *save = xcalloc(plan.nsave + 1, sizeof(int64_t));
  for (Node *e = nx(node)->asm_inputs; e; e = e->next, nin++) {
    int i = 0;
    while (s->ops[i].input != nin)
      i++;
    if (plan.loc[i].kind == AO_IMM)
      continue;
    gen_expr(e);
    if (s->ops[i].list && s->ops[i].kind == AO_REG) {   // the structure's address
      in[nin] = alloc_frame(e->ty->size, 16);
      for (int k = 0; k < e->ty->size; k += 8) {
        ld_gp(8, false, 1, 0, k);
        st_gp(8, 1, FP, in[nin] + k);
      }
      continue;
    }
    in[nin] = alloc_frame(16, 16);
    if (is_fp_ty(e->ty)) {
      st_fp(e->ty->size, 0, FP, in[nin]);
    } else {
      st_gp(8, 0, FP, in[nin]);
      if (e->ty->kind == TY_INT128)
        st_gp(8, 1, FP, in[nin] + 8);
    }
  }
  for (int i = 0; i < plan.nsave; i++)
    save[i] = alloc_frame(16, 16);
  AsmRefs refs = {0};
  int id = asm_new_id();
  asm_direct(OUT, TEXT, s, &plan, in, save, &refs, id);
  asm_direct_after(OUT, TEXT, s, &plan, save);
  if (!nx(node)->asm_labels)
    return;
  char *done = new_label_name("asm.done");
  int k = 0;
  b_label(done);
  for (Node *g = nx(node)->asm_labels; g; g = g->next, k++) {
    asm_bind_label(OUT, &refs, id, k, TEXT, TXT->len);
    asm_direct_after(OUT, TEXT, s, &plan, save);
    gen_stmt(g);
  }
  define_label(done);
}

//
// 9. Entry point
//

void codegen_arm64(Obj *prog, ObjFile *out) {
  OUT = out;
  TEXT = obj_section(out, ".text", SEC_PROGBITS, SECF_ALLOC | SECF_EXEC, 16);
  TXT = &TEXT->data;
  if (opt_level > 0)
    ir_compile_module(prog, out);
  for (Obj *fn = prog; fn; fn = fn->next) {
    if (!fn->is_function || !fn->is_definition || !fn->is_live || fn->alias_target)
      continue;
    if (opt_level > 0 && ir_handled(fn))
      continue;
    gen_function(fn);
  }
  eh_finish();
  emit_global_data(prog, out);
}
