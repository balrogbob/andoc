// ir_emit_x86_64.c - allocated IR -> x86_64 machine code (see ir.h).
//
// Target: SysV AMD64, always position-independent (Linux and Android).
//
// Register use (see x86_target below):
//   integer pool  rbx r12 r13 r14 r15 (callee-saved), r10 (caller-saved)
//   fp pool       xmm8..xmm14 (all caller-saved in SysV)
//   scratch       rax rcx rdx rsi rdi r8 r9 r11 xmm0..xmm7 xmm15
//                 A scratch register never holds a vreg across IR instructions.
//                 Argument registers (rdi..r9, xmm0..7) are only written during
//                 call setup and parameter moves, never allocated.
//
// Frame (rbp-based, rsp fixed after the prologue):
//   [rbp+16..]        stack-passed incoming arguments
//   [rbp+8]           return address
//   [rbp]             saved rbp
//   [rbp-8*(i+1)]     the i-th callee-saved pool register the function uses
//   below those       IrSlot objects and spill slots, each aligned
//   [rsp..rsp+out)    outgoing stack-argument area (8 bytes per argument)
// rsp is 16-byte aligned at every call because rbp is, and the frame size is
// a multiple of 16.
//
// Symbols follow codegen_x86_64.c: local bindings are addressed rip-relative
// (R_X86_64_PC32), everything else through the GOT (R_X86_64_REX_GOTPCRELX),
// direct calls through the PLT (R_X86_64_PLT32).
//
// Test hook: when the environment variable ANDOC_IR_TEST_NO_RA is set, the
// emitter does not run ir_regalloc and uses the IrVreg.loc values already in
// the function. tests/unit/test_ir_emit_x86_64.c uses it to exercise register
// assignments by hand. Production code never sets it.

#include <stdlib.h>
#include <string.h>
#include "ir.h"

// ===========================================================================
// 1. Instruction encoder (copied from codegen_x86_64.c; see there for notes)
// ===========================================================================

enum {
  RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI,
  R8, R9, R10, R11, R12, R13, R14, R15,
};

enum {
  CC_O, CC_NO, CC_B, CC_AE, CC_E, CC_NE, CC_BE, CC_A,
  CC_S, CC_NS, CC_P, CC_NP, CC_L, CC_GE, CC_LE, CC_G,
};

enum { ALU_ADD, ALU_OR, ALU_ADC, ALU_SBB, ALU_AND, ALU_SUB, ALU_XOR, ALU_CMP };
enum { SHIFT_SHL = 4, SHIFT_SHR = 5, SHIFT_SAR = 7 };
enum { GRP3_NOT = 2, GRP3_NEG = 3, GRP3_MUL = 4, GRP3_IMUL1 = 5, GRP3_DIV = 6, GRP3_IDIV = 7 };

#define NO_FIXUP ((size_t)-1)
#define PFX_66 0x66
#define PFX_F2 0xF2
#define PFX_F3 0xF3
#define XMM_SCRATCH 15

enum { RM_REG, RM_MEM, RM_RIP };
typedef struct {
  int kind;      // RM_REG: register; RM_MEM: base register; RM_RIP: unused
  int reg;
  int32_t disp;  // RM_MEM only
  int index;     // RM_MEM: index register, or -1 for none (no SIB index)
  int scale;     // RM_MEM with an index: 1, 2, 4 or 8
} Rm;

static Rm rm_reg(int r) { return (Rm){RM_REG, r, 0, -1, 1}; }
static Rm rm_mem(int base, int64_t disp) { return (Rm){RM_MEM, base, (int32_t)disp, -1, 1}; }
static Rm rm_rip(void) { return (Rm){RM_RIP, 0, 0, -1, 1}; }
static Rm rm_sib(int base, int index, int scale, int64_t disp) {
  return (Rm){RM_MEM, base, (int32_t)disp, index, scale};
}

static bool is8hi(int r) { return r >= 4 && r <= 7; }
static bool fits32(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }

// ModRM (+SIB, +disp). Returns the offset of the disp32 for RIP-relative
// operands, otherwise NO_FIXUP.
//
// SIB rules: an index field of 100b (rsp) means "no index", and rsp itself
// is never an index here (the pools exclude it). A base of rsp/r12 (low bits
// 100b) needs a SIB byte; a base of rbp/r13 (101b) cannot use mod 00, so it
// always gets a disp8 (the mod choice below already does that).
static size_t e_modrm(ByteBuf *b, int reg, Rm rm) {
  uint8_t r = (uint8_t)((reg & 7) << 3);
  if (rm.kind == RM_REG) {
    buf_u8(b, 0xC0 | r | (rm.reg & 7));
    return NO_FIXUP;
  }
  if (rm.kind == RM_RIP) {
    buf_u8(b, r | 5);
    size_t pos = b->len;
    buf_u32(b, 0);
    return pos;
  }
  int base = rm.reg & 7;
  int32_t d = rm.disp;
  int mod;
  if (d == 0 && base != 5)
    mod = 0;
  else if (d >= -128 && d <= 127)
    mod = 1;
  else
    mod = 2;
  bool sib = rm.index >= 0 || base == 4;
  buf_u8(b, (uint8_t)((mod << 6) | r | (sib ? 4 : base)));
  if (sib) {
    int ss = rm.scale == 8 ? 3 : rm.scale == 4 ? 2 : rm.scale == 2 ? 1 : 0;
    int idx = rm.index >= 0 ? (rm.index & 7) : 4;
    buf_u8(b, (uint8_t)((ss << 6) | (idx << 3) | base));
  }
  if (mod == 1)
    buf_u8(b, (uint8_t)(int8_t)d);
  else if (mod == 2)
    buf_u32(b, (uint32_t)d);
  return NO_FIXUP;
}

// [prefix] [REX] opcode ModRM...; reg is ModRM.reg (register or extension).
static size_t e_insn(ByteBuf *b, int pfx, bool w, bool force_rex, const uint8_t *opc, int nopc,
                      int reg, Rm rm) {
  uint8_t rex = (uint8_t)(0x40 | (w ? 8 : 0) | (((reg >> 3) & 1) << 2));
  if (rm.kind != RM_RIP)
    rex |= (uint8_t)((rm.reg >> 3) & 1);
  if (rm.kind == RM_MEM && rm.index >= 0)
    rex |= (uint8_t)(((rm.index >> 3) & 1) << 1); // REX.X
  if (pfx)
    buf_u8(b, (uint8_t)pfx);
  if (rex != 0x40 || force_rex)
    buf_u8(b, rex);
  for (int i = 0; i < nopc; i++)
    buf_u8(b, opc[i]);
  return e_modrm(b, reg, rm);
}

// mov between a register and r/m (sz 1, 2, 4 or 8).
static size_t enc_mov_rm(ByteBuf *b, int sz, int reg, Rm rm, bool to_reg) {
  uint8_t op = sz == 1 ? (to_reg ? 0x8A : 0x88) : (to_reg ? 0x8B : 0x89);
  bool force = sz == 1 && (is8hi(reg) || (rm.kind == RM_REG && is8hi(rm.reg)));
  return e_insn(b, sz == 2 ? PFX_66 : 0, sz == 8, force, &op, 1, reg, rm);
}

static size_t enc_load(ByteBuf *b, int sz, int dst, Rm src) { return enc_mov_rm(b, sz, dst, src, true); }
static size_t enc_store(ByteBuf *b, int sz, Rm dst, int src) { return enc_mov_rm(b, sz, src, dst, false); }

static void enc_mov_rr(ByteBuf *b, int sz, int dst, int src) { enc_mov_rm(b, sz, src, rm_reg(dst), false); }

// Zero/sign extension of a 1- or 2-byte source (or movsxd from 4 bytes).
static size_t enc_extend(ByteBuf *b, int from_sz, bool sign, bool w, int dst, Rm src) {
  if (from_sz == 4) {
    uint8_t op = 0x63; // movsxd
    return e_insn(b, 0, true, false, &op, 1, dst, src);
  }
  uint8_t opc[2] = {0x0F, 0};
  opc[1] = from_sz == 1 ? (sign ? 0xBE : 0xB6) : (sign ? 0xBF : 0xB7);
  bool force = from_sz == 1 && src.kind == RM_REG && is8hi(src.reg);
  return e_insn(b, 0, w, force, opc, 2, dst, src);
}

static size_t enc_lea(ByteBuf *b, int dst, Rm src) {
  uint8_t op = 0x8D;
  return e_insn(b, 0, true, false, &op, 1, dst, src);
}

// Shortest encoding of a 64-bit constant.
static void enc_mov_imm(ByteBuf *b, int reg, int64_t v) {
  if (v >= 0 && v <= 0xFFFFFFFFLL) {
    if (reg >= 8)
      buf_u8(b, 0x41);
    buf_u8(b, (uint8_t)(0xB8 + (reg & 7)));
    buf_u32(b, (uint32_t)v);
  } else if (fits32(v)) {
    uint8_t op = 0xC7;
    e_insn(b, 0, true, false, &op, 1, 0, rm_reg(reg));
    buf_u32(b, (uint32_t)(int32_t)v);
  } else {
    buf_u8(b, (uint8_t)(0x48 | (reg >= 8 ? 1 : 0)));
    buf_u8(b, (uint8_t)(0xB8 + (reg & 7)));
    buf_u64(b, (uint64_t)v);
  }
}

static void enc_push(ByteBuf *b, int reg) {
  if (reg >= 8)
    buf_u8(b, 0x41);
  buf_u8(b, (uint8_t)(0x50 + (reg & 7)));
}

static void enc_pop(ByteBuf *b, int reg) {
  if (reg >= 8)
    buf_u8(b, 0x41);
  buf_u8(b, (uint8_t)(0x58 + (reg & 7)));
}

// dst = dst op src (register forms, sz 1/4/8).
static void enc_alu_rr(ByteBuf *b, int op, int sz, int dst, int src) {
  uint8_t opc = (uint8_t)(op * 8 + (sz == 1 ? 0 : 1));
  bool force = sz == 1 && (is8hi(dst) || is8hi(src));
  e_insn(b, 0, sz == 8, force, &opc, 1, src, rm_reg(dst));
}

// r/m = r/m op src (memory-destination form: cmp [m], reg).
static void enc_alu_mr(ByteBuf *b, int op, int sz, Rm dst, int src) {
  uint8_t opc = (uint8_t)(op * 8 + (sz == 1 ? 0 : 1));
  bool force = sz == 1 && is8hi(src);
  e_insn(b, 0, sz == 8, force, &opc, 1, src, dst);
}

// dst op= [r/m] (register-destination form: add reg, r/m). sz 1/4/8.
static void enc_alu_rm(ByteBuf *b, int op, int sz, int dst, Rm src) {
  uint8_t opc = (uint8_t)(op * 8 + (sz == 1 ? 2 : 3));
  bool force = sz == 1 && (is8hi(dst) || (src.kind == RM_REG && is8hi(src.reg)));
  e_insn(b, 0, sz == 8, force, &opc, 1, dst, src);
}

// dst op= imm (80/81/83 forms). imm must fit the operand size.
static void enc_alu_ri(ByteBuf *b, int op, int sz, Rm dst, int64_t imm) {
  if (imm >= -128 && imm <= 127) {
    uint8_t opc = 0x83;
    e_insn(b, 0, sz == 8, false, &opc, 1, op, dst);
    buf_u8(b, (uint8_t)(int8_t)imm);
    return;
  }
  uint8_t opc = 0x81;
  e_insn(b, 0, sz == 8, false, &opc, 1, op, dst);
  buf_u32(b, (uint32_t)(int32_t)imm);
}

static void enc_test_rr(ByteBuf *b, int sz, int a, int c) {
  uint8_t opc = 0x85;
  e_insn(b, 0, sz == 8, false, &opc, 1, c, rm_reg(a));
}

// dst = dst * src (sz 4 or 8).
static void enc_imul_rr(ByteBuf *b, int sz, int dst, Rm src) {
  uint8_t opc[2] = {0x0F, 0xAF};
  e_insn(b, 0, sz == 8, false, opc, 2, dst, src);
}

// dst = src * imm32 (src: register or memory; the 3-operand form).
static void enc_imul_rmi(ByteBuf *b, int sz, int dst, Rm src, int32_t imm) {
  if (imm >= -128 && imm <= 127) {
    uint8_t opc = 0x6B;
    e_insn(b, 0, sz == 8, false, &opc, 1, dst, src);
    buf_u8(b, (uint8_t)(int8_t)imm);
    return;
  }
  uint8_t opc = 0x69;
  e_insn(b, 0, sz == 8, false, &opc, 1, dst, src);
  buf_u32(b, (uint32_t)imm);
}

// Group 3 (not, neg, mul, div, idiv) on a register or memory operand of size sz.
static void enc_grp3_rm(ByteBuf *b, int sz, int ext, Rm rm) {
  uint8_t opc = 0xF7;
  e_insn(b, 0, sz == 8, false, &opc, 1, ext, rm);
}
static void enc_grp3(ByteBuf *b, int sz, int ext, int reg) { enc_grp3_rm(b, sz, ext, rm_reg(reg)); }

// xor r32, r32: zero a register (clobbers the flags).
static void enc_zero(ByteBuf *b, int reg) { enc_alu_rr(b, ALU_XOR, 4, reg, reg); }

// Sign-extend the dividend: cdq (sz 4) or cqo (sz 8).
static void enc_cdq(ByteBuf *b, int sz) {
  if (sz == 8)
    buf_u8(b, 0x48);
  buf_u8(b, 0x99);
}

// Shift a register by cl (sz 4 or 8).
static void enc_shift_cl(ByteBuf *b, int sz, int ext, int reg) {
  uint8_t opc = 0xD3;
  e_insn(b, 0, sz == 8, false, &opc, 1, ext, rm_reg(reg));
}

// Shift by an immediate.
static void enc_shift_imm(ByteBuf *b, int sz, int ext, int reg, uint8_t imm) {
  uint8_t opc = 0xC1;
  e_insn(b, 0, sz == 8, false, &opc, 1, ext, rm_reg(reg));
  buf_u8(b, imm);
}

static void enc_setcc(ByteBuf *b, int cc, int reg) {
  uint8_t opc[2] = {0x0F, (uint8_t)(0x90 + cc)};
  e_insn(b, 0, false, is8hi(reg), opc, 2, 0, rm_reg(reg));
}

static size_t enc_jcc(ByteBuf *b, int cc) {
  buf_u8(b, 0x0F);
  buf_u8(b, (uint8_t)(0x80 + cc));
  size_t pos = b->len;
  buf_u32(b, 0);
  return pos;
}

static size_t enc_jmp(ByteBuf *b) {
  buf_u8(b, 0xE9);
  size_t pos = b->len;
  buf_u32(b, 0);
  return pos;
}

static size_t enc_call(ByteBuf *b) {
  buf_u8(b, 0xE8);
  size_t pos = b->len;
  buf_u32(b, 0);
  return pos;
}

static void enc_call_r(ByteBuf *b, int reg) {
  uint8_t opc = 0xFF;
  e_insn(b, 0, false, false, &opc, 1, 2, rm_reg(reg));
}

static void enc_ret(ByteBuf *b) { buf_u8(b, 0xC3); }
static void enc_leave(ByteBuf *b) { buf_u8(b, 0xC9); }
static void enc_ud2(ByteBuf *b) { buf_u8(b, 0x0F); buf_u8(b, 0x0B); }

// bsr (op2 0xBD) / bsf (op2 0xBC): reg = index of the highest / lowest set bit
// of r/m (sz 4 or 8). The result is undefined for a zero source.
static void enc_bitscan(ByteBuf *b, int sz, uint8_t op2, int reg, Rm rm) {
  uint8_t opc[2] = {0x0F, op2};
  e_insn(b, 0, sz == 8, false, opc, 2, reg, rm);
}

// bswap r32 / r64.
static void enc_bswap_r(ByteBuf *b, int sz, int reg) {
  if (sz == 8 || reg >= 8)
    buf_u8(b, (uint8_t)(0x40 | (sz == 8 ? 8 : 0) | (reg >= 8 ? 1 : 0)));
  buf_u8(b, 0x0F);
  buf_u8(b, (uint8_t)(0xC8 + (reg & 7)));
}
static void enc_rep_movsb(ByteBuf *b) { buf_u8(b, 0xF3); buf_u8(b, 0xA4); }
static void enc_rep_stosb(ByteBuf *b) { buf_u8(b, 0xF3); buf_u8(b, 0xAA); }

// SSE "pfx [REX.W] 0F op /r". reg is an xmm register (or a GPR for the
// conversions that name one); rm is an xmm/GPR register or memory.
static size_t enc_sse(ByteBuf *b, int pfx, bool w, uint8_t op, int reg, Rm rm) {
  uint8_t opc[2] = {0x0F, op};
  return e_insn(b, pfx, w, false, opc, 2, reg, rm);
}

// movd/movq xmm <- gpr (w selects movq).
static void enc_movq_xg(ByteBuf *b, bool w, int xmm, int gpr) { enc_sse(b, PFX_66, w, 0x6E, xmm, rm_reg(gpr)); }
// movd/movq gpr <- xmm.
static void enc_movq_gx(ByteBuf *b, bool w, int gpr, int xmm) { enc_sse(b, PFX_66, w, 0x7E, xmm, rm_reg(gpr)); }

// ===========================================================================
// 2. Register description, emitter state, labels and fixups
// ===========================================================================

static const int int_pool[] = {RBX, R12, R13, R14, R15, R10};
static const int fp_pool[] = {8, 9, 10, 11, 12, 13, 14};
static const int arg_gp[6] = {RDI, RSI, RDX, RCX, R8, R9};

static bool x86_callee_saved(int reg, bool is_fp) {
  return !is_fp && (reg == RBX || reg == R12 || reg == R13 || reg == R14 || reg == R15);
}

static const IrTarget x86_target = {
  .int_regs = int_pool, .n_int_regs = 6,
  .fp_regs = fp_pool, .n_fp_regs = 7,
  .callee_saved = x86_callee_saved,
};

// Where an incoming scalar parameter arrives.
enum { PL_GPR, PL_XMM, PL_STK };
typedef struct {
  int kind;
  int reg;       // PL_GPR / PL_XMM
  int64_t off;   // PL_STK: offset from the entry rsp (the return address is at 0)
} PLoc;

typedef struct { size_t at; int lab; } Fixup;

static IrFunc *F;               // function being emitted
static ObjFile *O;              // object receiving the function
static ObjSection *sec;         // text section receiving the function
static ByteBuf *code;           // sec->data
static IrBlock *next_blk;       // block laid out after the current one (or NULL)
static int saved_regs[5], nsaved;
static PLoc *ploc;              // one per scalar parameter (F->nparams)

// Frame. A function that makes no call is a leaf: it has no frame pointer,
// its slots are addressed from rsp (below rsp in the red zone when they fit
// in 128 bytes, else above a `sub rsp`), and it pushes only the callee-saved
// registers it uses. Any other function keeps the rbp frame, so the rbp
// chain stays intact for debuggers and profilers.
static int frame_base;          // RBP (framed function) or RSP (leaf)
static int64_t frame_sub;       // bytes subtracted from rsp after the pushes
static int64_t entry_adj;       // bytes between the entry rsp and frame_base

// Labels: 0..nblocks-1 are the blocks (label id == block id); larger ids are
// local labels for multi-instruction sequences. Positions are offsets in sec->data.
static int64_t *lab_pos;
static int nlab, caplab;
static Fixup *fixups;
static int nfix, capfix;

static int new_label(void) {
  if (nlab == caplab) {
    caplab = caplab ? caplab * 2 : 64;
    lab_pos = realloc(lab_pos, sizeof(int64_t) * caplab);
  }
  lab_pos[nlab] = -1;
  return nlab++;
}

static void bind_label(int l) { lab_pos[l] = (int64_t)code->len; }

static void add_fixup(size_t at, int lab) {
  if (nfix == capfix) {
    capfix = capfix ? capfix * 2 : 64;
    fixups = realloc(fixups, sizeof(Fixup) * capfix);
  }
  fixups[nfix++] = (Fixup){at, lab};
}

static void emit_jcc_l(int cc, int lab) { add_fixup(enc_jcc(code, cc), lab); }
static void emit_jmp_l(int lab) { add_fixup(enc_jmp(code), lab); }

// Jump to block t unless it is the next block in layout order.
static void jmp_block(IrBlock *t) {
  if (t != next_blk)
    emit_jmp_l(t->id);
}

// Conditional branch on cc (integer or ordered fp condition): taken -> t.
static void branch_cc(int cc, IrBlock *t, IrBlock *f) {
  if (t == next_blk) {
    emit_jcc_l(cc ^ 1, f->id); // cc pairs differ in bit 0
  } else {
    emit_jcc_l(cc, t->id);
    jmp_block(f);
  }
}

// --- Symbol helpers (same rules as codegen_x86_64.c) ------------------------

static bool is_local_binding(Obj *v) {
  if (startswith(obj_symbol_name(v), ".L"))
    return true;
  return v->is_definition && (v->is_static || v->is_hidden || v->is_protected);
}

// Relocation at `at` against sym with the given addend.
static void add_reloc(size_t at, int type, Obj *sym, int64_t addend) {
  obj_reloc(sec, at, type, obj_symbol(O, obj_symbol_name(sym)), addend);
}

// ===========================================================================
// 3. Operand access
// ===========================================================================

static bool vdead(int v) { return F->vregs[v].loc.kind == IRL_NONE; }

// Location of a live vreg as an Rm (register or rbp-relative slot).
static Rm vrm(int v) {
  IrLoc *l = &F->vregs[v].loc;
  if (l->kind == IRL_REG)
    return rm_reg(l->reg);
  return rm_mem(frame_base, F->slots[l->slot].offset);
}

static int64_t imm_of(IrOperand *o) {
  return o->type == IRT_I32 ? (int64_t)(int32_t)o->imm : o->imm;
}

static int size_of(IrType t) { return t == IRT_I32 ? 4 : 8; }

// A register holding operand o's value: its own register, or `scratch`
// after a load (memory operand or immediate).
static int gpr_of(IrOperand *o, int scratch) {
  if (o->kind == IRO_IMM) {
    enc_mov_imm(code, scratch, imm_of(o));
    return scratch;
  }
  Rm m = vrm(o->vreg);
  if (m.kind == RM_REG)
    return m.reg;
  enc_load(code, 8, scratch, m);
  return scratch;
}

// Move between two integer locations (8 bytes; spill slots are 8 bytes).
// `scratch` is used only for memory-to-memory moves.
static void mov_int(int sz, Rm d, Rm s, int scratch) {
  if (d.kind == RM_REG && s.kind == RM_REG) {
    if (d.reg != s.reg)
      enc_mov_rr(code, sz, d.reg, s.reg);
  } else if (d.kind == RM_REG) {
    enc_load(code, sz, d.reg, s);
  } else if (s.kind == RM_REG) {
    enc_store(code, sz, d, s.reg);
  } else {
    enc_load(code, sz, scratch, s);
    enc_store(code, sz, d, scratch);
  }
}

// Move between two xmm locations. Memory forms use movsd (8 bytes), which
// covers both float and double spill slots.
static void mov_xmm(Rm d, Rm s, int scratch) {
  if (d.kind == RM_REG && s.kind == RM_REG) {
    if (d.reg != s.reg)
      enc_sse(code, 0, false, 0x28, d.reg, rm_reg(s.reg)); // movaps
  } else if (d.kind == RM_REG) {
    enc_sse(code, PFX_F2, false, 0x10, d.reg, s);          // movsd load
  } else if (s.kind == RM_REG) {
    enc_sse(code, PFX_F2, false, 0x11, s.reg, d);          // movsd store
  } else {
    enc_sse(code, PFX_F2, false, 0x10, scratch, s);
    enc_sse(code, PFX_F2, false, 0x11, scratch, d);
  }
}

// Store a 64-bit GPR result into vreg v (no-op for dead vregs).
static void put_gpr(int v, int r) {
  if (vdead(v))
    return;
  mov_int(8, vrm(v), rm_reg(r), -1);
}

static void put_xmm(int v, int x) {
  if (vdead(v))
    return;
  mov_xmm(vrm(v), rm_reg(x), XMM_SCRATCH);
}

// Register to compute an integer result in: the destination's register when
// that is safe (not the register of b), else rax.
static int pick_gpr(int v, IrOperand *b) {
  if (vdead(v))
    return RAX;
  Rm d = vrm(v);
  if (d.kind != RM_REG)
    return RAX;
  if (b && b->kind == IRO_VREG) {
    Rm bm = vrm(b->vreg);
    if (bm.kind == RM_REG && bm.reg == d.reg)
      return RAX;
  }
  return d.reg;
}

// As pick_gpr, for xmm results; scratch xmm15 otherwise.
static int pick_xmm(int v, IrOperand *b) {
  if (vdead(v))
    return XMM_SCRATCH;
  Rm d = vrm(v);
  if (d.kind != RM_REG)
    return XMM_SCRATCH;
  if (b && b->kind == IRO_VREG) {
    Rm bm = vrm(b->vreg);
    if (bm.kind == RM_REG && bm.reg == d.reg)
      return XMM_SCRATCH;
  }
  return d.reg;
}

// Memory operand for a load/store/address, with the symbol relocation (if
// any) pending on the instruction emitted with it.
typedef struct {
  Rm rm;
  Obj *sym;      // non-NULL: rm is RIP-relative to sym
  int64_t addend;
} Mem;

static void mem_fix(Mem *m, size_t at) {
  if (m->sym && at != NO_FIXUP)
    add_reloc(at, R_X86_64_PC32, m->sym, m->addend - 4);
}

// Address of an IrAddr: base + index * scale + offset (see ir.h). Scratch
// registers are fixed so that callers can rely on them: RCX holds a spilled
// or materialized base, RDX a spilled index, R11 a large offset. None of them
// is ever a vreg's register, and no caller keeps a value in them across this.
static Mem addr_mem(IrAddr *ad) {
  Mem m = {0};
  int idx = -1, scale = 1;
  if (ad->has_index) {
    Rm ix = vrm(ad->index);
    if (ix.kind == RM_REG) {
      idx = ix.reg;
    } else {
      enc_load(code, 8, RDX, ix);
      idx = RDX;
    }
    scale = ad->scale;
  }
  switch (ad->kind) {
  case IRA_VREG: {
    Rm p = vrm(ad->vreg);
    int base = p.kind == RM_REG ? p.reg : RCX;
    if (p.kind != RM_REG)
      enc_load(code, 8, RCX, p);
    int64_t disp = ad->offset;
    if (!fits32(disp)) {
      // Fold the offset into the base first: rcx = base + offset.
      if (base != RCX)
        enc_mov_rr(code, 8, RCX, base);
      enc_mov_imm(code, R11, disp);
      enc_alu_rr(code, ALU_ADD, 8, RCX, R11);
      base = RCX;
      disp = 0;
    }
    m.rm = rm_sib(base, idx, scale, disp);
    break;
  }
  case IRA_SLOT:
    // The slot's frame-base offset plus the access offset (fits32, see precheck).
    m.rm = rm_sib(frame_base, idx, scale, F->slots[ad->slot].offset + ad->offset);
    break;
  case IRA_SYM:
    if (is_local_binding(ad->sym) && idx < 0) {
      m.rm = rm_rip();
      m.sym = ad->sym;
      m.addend = ad->offset;
    } else if (is_local_binding(ad->sym)) {
      // RIP-relative operands cannot take an index: lea the address into rcx.
      Mem t = {rm_rip(), ad->sym, ad->offset};
      size_t at = enc_lea(code, RCX, t.rm);
      mem_fix(&t, at);
      m.rm = rm_sib(RCX, idx, scale, 0);
    } else {
      // Address of the object from its GOT entry, then [rcx + index*scale + offset].
      size_t at = enc_load(code, 8, RCX, rm_rip());
      add_reloc(at, R_X86_64_REX_GOTPCRELX, ad->sym, -4);
      m.rm = rm_sib(RCX, idx, scale, ad->offset);
    }
    break;
  }
  return m;
}

// ===========================================================================
// 4. Instruction emission
// ===========================================================================

static void emit_alu(IrInst *in, int op) {
  int v = in->dst;
  if (vdead(v))
    return;
  int sz = size_of(in->type);
  IrOperand a = in->a, b = in->b;
  Rm d = vrm(v);
  // A commutative op whose b already sits in dst's register is done in place
  // with the operands swapped.
  bool comm = op == ALU_ADD || op == ALU_AND || op == ALU_OR || op == ALU_XOR;
  if (comm && d.kind == RM_REG && a.kind == IRO_VREG && b.kind == IRO_VREG) {
    Rm bm = vrm(b.vreg);
    if (bm.kind == RM_REG && bm.reg == d.reg) {
      IrOperand t = a;
      a = b;
      b = t;
    }
  }
  // dst = a + b or a - imm into a different register: one lea, flags untouched.
  if (d.kind == RM_REG && a.kind == IRO_VREG && (op == ALU_ADD || op == ALU_SUB)) {
    Rm am = vrm(a.vreg);
    if (am.kind == RM_REG && am.reg != d.reg) {
      if (b.kind == IRO_IMM && fits32(imm_of(&b)) && fits32(op == ALU_ADD ? imm_of(&b) : -imm_of(&b))) {
        int64_t k = op == ALU_ADD ? imm_of(&b) : -imm_of(&b);
        enc_lea(code, d.reg, rm_sib(am.reg, -1, 1, k));
        return;
      }
      if (op == ALU_ADD && b.kind == IRO_VREG) {
        Rm bm = vrm(b.vreg);
        if (bm.kind == RM_REG) {
          enc_lea(code, d.reg, rm_sib(am.reg, bm.reg, 1, 0));
          return;
        }
      }
    }
  }
  int t = pick_gpr(v, &b);
  mov_int(8, rm_reg(t), vrm(a.vreg), -1);
  if (b.kind == IRO_IMM) {
    if (sz == 4 || fits32(imm_of(&b))) {
      enc_alu_ri(code, op, sz, rm_reg(t), imm_of(&b));
    } else {
      enc_mov_imm(code, RCX, imm_of(&b));
      enc_alu_rr(code, op, sz, t, RCX);
    }
  } else {
    Rm bm = vrm(b.vreg);
    if (bm.kind == RM_REG)
      enc_alu_rr(code, op, sz, t, bm.reg);
    else
      enc_alu_rm(code, op, sz, t, bm); // op reg, [slot]: no load into a scratch
  }
  put_gpr(v, t);
}

static void emit_mul(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  int sz = size_of(in->type);
  IrOperand *b = &in->b;
  int t = pick_gpr(v, b);
  if (b->kind == IRO_IMM && (sz == 4 || fits32(imm_of(b)))) {
    // imul dst, src, imm: the 3-operand form, which needs no copy of a.
    enc_imul_rmi(code, sz, t, vrm(in->a.vreg), (int32_t)imm_of(b));
  } else {
    mov_int(8, rm_reg(t), vrm(in->a.vreg), -1);
    if (b->kind == IRO_IMM) {
      enc_mov_imm(code, RCX, imm_of(b));
      enc_imul_rr(code, sz, t, rm_reg(RCX));
    } else {
      enc_imul_rr(code, sz, t, vrm(b->vreg));
    }
  }
  put_gpr(v, t);
}

// Overflow checks (IR_ADDO, IR_SUBO, IR_MULO; ir.h). The operation runs on
// rax (and rdx for the unsigned multiply), the flags of the operation are
// read right after it. Add and sub: CF is the unsigned carry / borrow, OF
// the signed overflow. Multiply: imul sets OF=CF when the signed product
// does not fit; mul sets OF=CF when the high half is nonzero.
static void emit_ovf(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  int sz = size_of(in->type);
  bool sg = in->is_signed;
  IrOperand *b = &in->b;
  bool imm32 = b->kind == IRO_IMM && (sz == 4 || fits32(imm_of(b)));
  mov_int(8, rm_reg(RAX), vrm(in->a.vreg), -1);
  int cc;
  if (in->op == IR_MULO) {
    if (sg) {
      if (imm32) {
        enc_imul_rmi(code, sz, RAX, rm_reg(RAX), (int32_t)imm_of(b));
      } else {
        if (b->kind == IRO_IMM) {
          enc_mov_imm(code, RCX, imm_of(b));
          enc_imul_rr(code, sz, RAX, rm_reg(RCX));
        } else {
          enc_imul_rr(code, sz, RAX, vrm(b->vreg));
        }
      }
    } else {
      // mul r/m: rdx:rax = rax * src. A 32-bit operand uses edx:eax.
      if (b->kind == IRO_IMM) {
        enc_mov_imm(code, RCX, imm_of(b));
        enc_grp3_rm(code, sz, GRP3_MUL, rm_reg(RCX));
      } else {
        enc_grp3_rm(code, sz, GRP3_MUL, vrm(b->vreg));
      }
    }
    cc = CC_O; // mul/imul: OF = CF
  } else {
    int op = in->op == IR_ADDO ? ALU_ADD : ALU_SUB;
    if (imm32) {
      enc_alu_ri(code, op, sz, rm_reg(RAX), imm_of(b));
    } else if (b->kind == IRO_IMM) {
      enc_mov_imm(code, RCX, imm_of(b));
      enc_alu_rr(code, op, sz, RAX, RCX);
    } else {
      Rm bm = vrm(b->vreg);
      if (bm.kind == RM_REG)
        enc_alu_rr(code, op, sz, RAX, bm.reg);
      else
        enc_alu_rm(code, op, sz, RAX, bm);
    }
    cc = sg ? CC_O : CC_B; // unsigned: carry out (add) or borrow (sub)
  }
  enc_setcc(code, cc, RAX);
  enc_extend(code, 1, false, false, RAX, rm_reg(RAX)); // movzx eax, al
  put_gpr(v, RAX);
}

// High half of the product (IR_SMULH / IR_UMULH; ir.h). I64 uses the
// one-operand mul/imul: rdx:rax = rax * src, dst = rdx. I32 widens both
// operands to 64 bits (movsxd for signed, a 32-bit mov for unsigned), does
// a 64-bit imul, and takes the high 32 bits of the product with a shift.
// The 64-bit product of two 32-bit values never wraps in the signed case
// and the low 64 bits are exact in the unsigned case, so the shift is right.
static void emit_mulh(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  bool sg = in->op == IR_SMULH;
  IrOperand *b = &in->b;
  Rm am = vrm(in->a.vreg);
  if (in->type == IRT_I64) {
    mov_int(8, rm_reg(RAX), am, -1);
    Rm bm;
    if (b->kind == IRO_IMM) {
      enc_mov_imm(code, RCX, imm_of(b));
      bm = rm_reg(RCX);
    } else {
      bm = vrm(b->vreg);
    }
    enc_grp3_rm(code, 8, sg ? GRP3_IMUL1 : GRP3_MUL, bm);
    put_gpr(v, RDX);
    return;
  }
  if (sg)
    enc_extend(code, 4, true, true, RAX, am);   // movsxd rax, a
  else
    enc_load(code, 4, RAX, am);                 // mov eax, a (zero-extends)
  if (b->kind == IRO_IMM) {
    enc_mov_imm(code, RCX, sg ? imm_of(b) : (int64_t)(uint32_t)imm_of(b));
  } else {
    Rm bm = vrm(b->vreg);
    if (sg)
      enc_extend(code, 4, true, true, RCX, bm);
    else
      enc_load(code, 4, RCX, bm);
  }
  enc_imul_rr(code, 8, RAX, rm_reg(RCX));
  enc_shift_imm(code, 8, sg ? SHIFT_SAR : SHIFT_SHR, RAX, 32);
  put_gpr(v, RAX);
}

// Division uses rax:rdx, so the dividend is in rax and the divisor in rcx.
static void emit_div(IrInst *in, bool is_signed, bool is_rem) {
  int v = in->dst;
  if (vdead(v))
    return;
  int sz = size_of(in->type);
  mov_int(8, rm_reg(RAX), vrm(in->a.vreg), -1);
  if (in->b.kind == IRO_IMM)
    enc_mov_imm(code, RCX, imm_of(&in->b));
  else
    mov_int(8, rm_reg(RCX), vrm(in->b.vreg), -1);
  if (is_signed) {
    enc_cdq(code, sz);
    enc_grp3(code, sz, GRP3_IDIV, RCX);
  } else {
    enc_alu_rr(code, ALU_XOR, 4, RDX, RDX);
    enc_grp3(code, sz, GRP3_DIV, RCX);
  }
  put_gpr(v, is_rem ? RDX : RAX);
}

static void emit_shift(IrInst *in, int ext) {
  int v = in->dst;
  if (vdead(v))
    return;
  int sz = size_of(in->type);
  int t = pick_gpr(v, &in->b);
  mov_int(8, rm_reg(t), vrm(in->a.vreg), -1);
  if (in->b.kind == IRO_IMM) {
    enc_shift_imm(code, sz, ext, t, (uint8_t)(in->b.imm & (sz * 8 - 1)));
  } else {
    mov_int(8, rm_reg(RCX), vrm(in->b.vreg), -1);
    enc_shift_cl(code, sz, ext, t);
  }
  put_gpr(v, t);
}

static void emit_unary(IrInst *in, int ext) {
  int v = in->dst;
  if (vdead(v))
    return;
  int t = pick_gpr(v, NULL);
  mov_int(8, rm_reg(t), vrm(in->a.vreg), -1);
  enc_grp3(code, size_of(in->type), ext, t);
  put_gpr(v, t);
}

// Bit operations (IR_CLZ, IR_CTZ, IR_POPCNT, IR_BSWAP). The work is done in
// RAX/RDX/RCX, which are never allocated, so dst may share a register with a.
static void emit_bitop(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  int sz = size_of(in->type);
  mov_int(8, rm_reg(RAX), vrm(in->a.vreg), -1);
  switch (in->op) {
  case IR_CLZ:
    // Leading zeros = (width - 1) - index of the highest set bit; for a
    // power-of-two width that is index ^ (width - 1). Zero input is undefined.
    enc_bitscan(code, sz, 0xBD, RDX, rm_reg(RAX));
    enc_alu_ri(code, ALU_XOR, sz, rm_reg(RDX), sz == 8 ? 63 : 31);
    put_gpr(v, RDX);
    break;
  case IR_CTZ:
    enc_bitscan(code, sz, 0xBC, RDX, rm_reg(RAX));
    put_gpr(v, RDX);
    break;
  case IR_POPCNT:
    // SWAR popcount (baseline x86-64 has no POPCNT). A 32-bit operand is
    // zero-extended first: its upper half is undefined.
    if (sz == 4)
      enc_mov_rr(code, 4, RAX, RAX);
    enc_mov_rr(code, 8, RDX, RAX);
    enc_shift_imm(code, 8, SHIFT_SHR, RDX, 1);
    enc_mov_imm(code, RCX, (int64_t)0x5555555555555555ULL);
    enc_alu_rr(code, ALU_AND, 8, RDX, RCX);
    enc_alu_rr(code, ALU_SUB, 8, RAX, RDX);
    enc_mov_imm(code, RCX, (int64_t)0x3333333333333333ULL);
    enc_mov_rr(code, 8, RDX, RAX);
    enc_alu_rr(code, ALU_AND, 8, RDX, RCX);
    enc_shift_imm(code, 8, SHIFT_SHR, RAX, 2);
    enc_alu_rr(code, ALU_AND, 8, RAX, RCX);
    enc_alu_rr(code, ALU_ADD, 8, RAX, RDX);
    enc_mov_rr(code, 8, RDX, RAX);
    enc_shift_imm(code, 8, SHIFT_SHR, RDX, 4);
    enc_alu_rr(code, ALU_ADD, 8, RAX, RDX);
    enc_mov_imm(code, RCX, (int64_t)0x0F0F0F0F0F0F0F0FULL);
    enc_alu_rr(code, ALU_AND, 8, RAX, RCX);
    enc_mov_imm(code, RCX, (int64_t)0x0101010101010101ULL);
    enc_imul_rr(code, 8, RAX, rm_reg(RCX));
    enc_shift_imm(code, 8, SHIFT_SHR, RAX, 56);
    put_gpr(v, RAX);
    break;
  default: // IR_BSWAP
    enc_bswap_r(code, sz, RAX);
    put_gpr(v, RAX);
    break;
  }
}

static void emit_fbin(IrInst *in, uint8_t op) {
  int v = in->dst;
  if (vdead(v))
    return;
  bool dbl = in->type == IRT_F64;
  int x = pick_xmm(v, &in->b);
  mov_xmm(rm_reg(x), vrm(in->a.vreg), XMM_SCRATCH);
  enc_sse(code, dbl ? PFX_F2 : PFX_F3, false, op, x, vrm(in->b.vreg));
  put_xmm(v, x);
}

static void emit_fneg(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  bool dbl = in->type == IRT_F64;
  int x = pick_xmm(v, NULL);
  mov_xmm(rm_reg(x), vrm(in->a.vreg), XMM_SCRATCH);
  // Sign mask built in xmm0 (scratch): movabs rax, mask; movq xmm0, rax.
  enc_mov_imm(code, RAX, dbl ? (int64_t)0x8000000000000000ULL : (int64_t)0x80000000);
  enc_movq_xg(code, dbl, 0, RAX);
  enc_sse(code, 0, false, 0x57, x, rm_reg(0)); // xorps x, xmm0
  put_xmm(v, x);
}

static void emit_fconst(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  bool dbl = in->type == IRT_F64;
  uint64_t bits;
  if (dbl) {
    double d = in->fimm;
    memcpy(&bits, &d, 8);
  } else {
    float f = (float)in->fimm;
    uint32_t b32;
    memcpy(&b32, &f, 4);
    bits = b32;
  }
  enc_mov_imm(code, RAX, (int64_t)bits);
  int x = pick_xmm(v, NULL);
  enc_movq_xg(code, dbl, x, RAX);
  put_xmm(v, x);
}

// ucomis for the fp condition c. The first operand must be a register; the
// swapped conditions (FLT, FLE) compare b with a so the "above" codes apply.
static void emit_ucomis(IrCond c, IrOperand *a, IrOperand *b, bool dbl) {
  bool swap = c == IRC_FLT || c == IRC_FLE;
  IrOperand *x = swap ? b : a;
  IrOperand *y = swap ? a : b;
  Rm xm = vrm(x->vreg);
  int xr;
  if (xm.kind == RM_REG) {
    xr = xm.reg;
  } else {
    mov_xmm(rm_reg(XMM_SCRATCH), xm, XMM_SCRATCH);
    xr = XMM_SCRATCH;
  }
  enc_sse(code, dbl ? PFX_66 : 0, false, 0x2E, xr, vrm(y->vreg));
}

// rax = condition from the flags of the last ucomis, as 0/1 in al.
// NaN: ucomis sets ZF=PF=CF=1, so the ordered codes (a/ae) are false and
// FEQ needs PF=0 and FNE accepts PF=1.
static void emit_fp_setcc(IrCond c) {
  switch (c) {
  case IRC_FEQ:
    enc_setcc(code, CC_E, RAX);
    enc_setcc(code, CC_NP, RCX);
    enc_alu_rr(code, ALU_AND, 1, RAX, RCX);
    break;
  case IRC_FNE:
    enc_setcc(code, CC_NE, RAX);
    enc_setcc(code, CC_P, RCX);
    enc_alu_rr(code, ALU_OR, 1, RAX, RCX);
    break;
  case IRC_FGT: case IRC_FLT:
    enc_setcc(code, CC_A, RAX);
    break;
  default: // FGE, FLE
    enc_setcc(code, CC_AE, RAX);
    break;
  }
}

static int int_cc(IrCond c) {
  switch (c) {
  case IRC_EQ: return CC_E;
  case IRC_NE: return CC_NE;
  case IRC_SLT: return CC_L;
  case IRC_SLE: return CC_LE;
  case IRC_SGT: return CC_G;
  case IRC_SGE: return CC_GE;
  case IRC_ULT: return CC_B;
  case IRC_ULE: return CC_BE;
  case IRC_UGT: return CC_A;
  default: return CC_AE; // UGE
  }
}

// cmp a, b for integer operands of size sz.
static void emit_int_cmp(IrOperand *a, IrOperand *b, int sz) {
  Rm am = vrm(a->vreg);
  if (b->kind == IRO_IMM && (sz == 4 || fits32(imm_of(b)))) {
    // cmp r, 0 sets the same flags for every condition as test r, r.
    if (imm_of(b) == 0 && am.kind == RM_REG)
      enc_test_rr(code, sz, am.reg, am.reg);
    else
      enc_alu_ri(code, ALU_CMP, sz, am, imm_of(b));
  } else if (am.kind == RM_REG) {
    if (b->kind == IRO_VREG) {
      Rm bm = vrm(b->vreg);
      if (bm.kind == RM_REG)
        enc_alu_rr(code, ALU_CMP, sz, am.reg, bm.reg);
      else
        enc_alu_rm(code, ALU_CMP, sz, am.reg, bm);
    } else {
      enc_alu_rr(code, ALU_CMP, sz, am.reg, gpr_of(b, RCX));
    }
  } else {
    enc_alu_mr(code, ALU_CMP, sz, am, gpr_of(b, RCX));
  }
}

static void emit_cmp(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  if (irt_is_fp(in->type)) {
    emit_ucomis(in->cond, &in->a, &in->b, in->type == IRT_F64);
    emit_fp_setcc(in->cond);
  } else {
    emit_int_cmp(&in->a, &in->b, size_of(in->type));
    enc_setcc(code, int_cc(in->cond), RAX);
  }
  enc_extend(code, 1, false, false, RAX, rm_reg(RAX)); // movzx eax, al
  put_gpr(v, RAX);
}

static void emit_branch(IrInst *in) {
  IrBlock *t = in->target[0], *f = in->target[1];
  if (in->op == IR_BR) {
    Rm am = in->a.kind == IRO_VREG ? vrm(in->a.vreg) : rm_reg(gpr_of(&in->a, RAX));
    if (am.kind == RM_MEM)
      enc_alu_ri(code, ALU_CMP, size_of(in->a.type), am, 0); // cmp [slot], 0
    else
      enc_test_rr(code, size_of(in->a.type), am.reg, am.reg);
    branch_cc(CC_NE, t, f);
    return;
  }
  // IR_CBR
  if (irt_is_fp(in->type)) {
    emit_ucomis(in->cond, &in->a, &in->b, in->type == IRT_F64);
    switch (in->cond) {
    case IRC_FEQ:
      // taken iff ZF=1 and PF=0
      if (t == next_blk) {
        emit_jcc_l(CC_P, f->id);
        emit_jcc_l(CC_NE, f->id);
      } else {
        emit_jcc_l(CC_P, f->id);
        emit_jcc_l(CC_E, t->id);
        jmp_block(f);
      }
      break;
    case IRC_FNE:
      // taken iff ZF=0 or PF=1
      emit_jcc_l(CC_P, t->id);
      emit_jcc_l(CC_NE, t->id);
      jmp_block(f);
      break;
    case IRC_FGT: case IRC_FLT:
      branch_cc(CC_A, t, f);
      break;
    default: // FGE, FLE
      branch_cc(CC_AE, t, f);
      break;
    }
    return;
  }
  emit_int_cmp(&in->a, &in->b, size_of(in->type));
  branch_cc(int_cc(in->cond), t, f);
}

// --- Conversions -----------------------------------------------------------

static void emit_conv(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  bool dst64 = in->type == IRT_I64;
  Rm s = vrm(in->a.vreg);
  switch (in->op) {
  case IR_SEXT: {
    int t = pick_gpr(v, NULL);
    if (in->bits == 32) {
      if (dst64)
        enc_extend(code, 4, true, true, t, s);   // movsxd
      else
        mov_int(8, rm_reg(t), s, -1);
    } else {
      enc_extend(code, in->bits / 8, true, dst64, t, s);
    }
    put_gpr(v, t);
    break;
  }
  case IR_ZEXT: {
    int t = pick_gpr(v, NULL);
    if (in->bits == 32) {
      if (dst64)
        enc_load(code, 4, t, s);                 // mov r32, r/m32 zero-extends
      else
        mov_int(8, rm_reg(t), s, -1);
    } else {
      enc_extend(code, in->bits / 8, false, dst64, t, s);
    }
    put_gpr(v, t);
    break;
  }
  case IR_TRUNC: {
    int t = pick_gpr(v, NULL);
    mov_int(8, rm_reg(t), s, -1);
    put_gpr(v, t);
    break;
  }
  case IR_SITOF: {
    bool dbl = in->type == IRT_F64;
    int x = pick_xmm(v, NULL);
    enc_sse(code, dbl ? PFX_F2 : PFX_F3, in->from_type == IRT_I64, 0x2A, x, s); // cvtsi2sd/ss
    put_xmm(v, x);
    break;
  }
  case IR_UITOF: {
    bool dbl = in->type == IRT_F64;
    uint8_t pfx = dbl ? PFX_F2 : PFX_F3;
    int x = pick_xmm(v, NULL);
    if (in->from_type == IRT_I32) {
      // zero-extend the 32-bit value, then convert as a 64-bit signed integer
      enc_load(code, 4, RAX, s);
      enc_sse(code, pfx, true, 0x2A, x, rm_reg(RAX));
    } else {
      // unsigned 64-bit: halve (keeping the low bit for rounding), convert, double
      int big = new_label(), done = new_label();
      mov_int(8, rm_reg(RAX), s, -1);
      enc_test_rr(code, 8, RAX, RAX);
      emit_jcc_l(CC_S, big);
      enc_sse(code, pfx, true, 0x2A, x, rm_reg(RAX));
      emit_jmp_l(done);
      bind_label(big);
      enc_mov_rr(code, 8, RCX, RAX);
      enc_shift_imm(code, 8, SHIFT_SHR, RCX, 1);
      enc_alu_ri(code, ALU_AND, 4, rm_reg(RAX), 1);
      enc_alu_rr(code, ALU_OR, 8, RCX, RAX);
      enc_sse(code, pfx, true, 0x2A, x, rm_reg(RCX));
      enc_sse(code, pfx, false, 0x58, x, rm_reg(x)); // addsd x, x
      bind_label(done);
    }
    put_xmm(v, x);
    break;
  }
  case IR_FTOSI: {
    int t = pick_gpr(v, NULL);
    enc_sse(code, in->from_type == IRT_F64 ? PFX_F2 : PFX_F3, dst64, 0x2C, t, s); // cvtt*
    put_gpr(v, t);
    break;
  }
  case IR_FTOUI: {
    bool dbl = in->from_type == IRT_F64;
    uint8_t pfx = dbl ? PFX_F2 : PFX_F3;
    if (!dst64) {
      // unsigned 32-bit: the 64-bit truncating convert holds the value
      int t = pick_gpr(v, NULL);
      mov_xmm(rm_reg(XMM_SCRATCH), s, XMM_SCRATCH);
      enc_sse(code, pfx, true, 0x2C, t, rm_reg(XMM_SCRATCH));
      put_gpr(v, t);
      break;
    }
    // unsigned 64-bit: values >= 2^63 are converted after subtracting 2^63
    // and flipping the top bit.
    int big = new_label(), done = new_label();
    mov_xmm(rm_reg(0), s, XMM_SCRATCH);
    enc_mov_imm(code, RAX, dbl ? (int64_t)0x43E0000000000000LL : 0x5F000000LL);
    enc_movq_xg(code, dbl, 1, RAX);
    enc_sse(code, dbl ? PFX_66 : 0, false, 0x2E, 0, rm_reg(1)); // ucomis xmm0, xmm1
    emit_jcc_l(CC_AE, big);
    enc_sse(code, pfx, true, 0x2C, RAX, rm_reg(0));
    emit_jmp_l(done);
    bind_label(big);
    enc_sse(code, pfx, false, 0x5C, 0, rm_reg(1));  // sub xmm0, xmm1
    enc_sse(code, pfx, true, 0x2C, RAX, rm_reg(0));
    enc_mov_imm(code, RCX, (int64_t)0x8000000000000000ULL);
    enc_alu_rr(code, ALU_XOR, 8, RAX, RCX);
    bind_label(done);
    put_gpr(v, RAX);
    break;
  }
  case IR_FEXT: {
    int x = pick_xmm(v, NULL);
    enc_sse(code, PFX_F3, false, 0x5A, x, s); // cvtss2sd
    put_xmm(v, x);
    break;
  }
  case IR_FTRUNC: {
    int x = pick_xmm(v, NULL);
    enc_sse(code, PFX_F2, false, 0x5A, x, s); // cvtsd2ss
    put_xmm(v, x);
    break;
  }
  case IR_BITCAST: {
    // Through rax: movq/movd between xmm and gpr, or a plain 8-byte move.
    if (irt_is_fp(in->from_type) && s.kind == RM_REG)
      enc_movq_gx(code, in->from_type == IRT_F64, RAX, s.reg);
    else
      mov_int(8, rm_reg(RAX), s, -1);
    if (irt_is_fp(in->type)) {
      int x = pick_xmm(v, NULL);
      enc_movq_xg(code, in->type == IRT_F64, x, RAX);
      put_xmm(v, x);
    } else {
      put_gpr(v, RAX);
    }
    break;
  }
  default:
    break;
  }
}

// --- Memory, copies, calls, parameters ------------------------------------

static void emit_load(IrInst *in) {
  int v = in->dst;
  bool dead = vdead(v);
  Mem m = addr_mem(&in->addr);
  if (irt_is_fp(in->type)) {
    int x = pick_xmm(v, NULL);
    size_t at = enc_sse(code, in->mem_size == 4 ? PFX_F3 : PFX_F2, false, 0x10, x, m.rm);
    mem_fix(&m, at);
    put_xmm(v, x);
    return;
  }
  int t = dead ? RAX : pick_gpr(v, NULL);
  size_t at;
  switch (in->mem_size) {
  case 8:
    at = enc_load(code, 8, t, m.rm);
    break;
  case 4:
    if (in->type == IRT_I64 && in->mem_signed)
      at = enc_extend(code, 4, true, true, t, m.rm); // movsxd
    else
      at = enc_load(code, 4, t, m.rm);                // mov r32 zero-extends
    break;
  default: // 1 or 2
    at = enc_extend(code, in->mem_size, in->mem_signed, in->type == IRT_I64, t, m.rm);
    break;
  }
  mem_fix(&m, at);
  put_gpr(v, t);
}

static void emit_store(IrInst *in) {
  if (irt_is_fp(in->type)) {
    Rm src = vrm(in->a.vreg);
    int x = src.kind == RM_REG ? src.reg : XMM_SCRATCH;
    if (src.kind != RM_REG)
      mov_xmm(rm_reg(XMM_SCRATCH), src, XMM_SCRATCH);
    Mem m = addr_mem(&in->addr);
    size_t at = enc_sse(code, in->mem_size == 4 ? PFX_F3 : PFX_F2, false, 0x11, x, m.rm);
    mem_fix(&m, at);
    return;
  }
  int r = gpr_of(&in->a, RAX);
  Mem m = addr_mem(&in->addr);
  size_t at = enc_store(code, in->mem_size, m.rm, r);
  mem_fix(&m, at);
}

static void emit_addr(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  int t = pick_gpr(v, NULL);
  Mem m = addr_mem(&in->addr);
  size_t at = enc_lea(code, t, m.rm);
  mem_fix(&m, at);
  put_gpr(v, t);
}

// Inline copies of up to 64 bytes through rcx; larger ones use rep movsb/stosb.
static void emit_copy_zero(IrInst *in, bool is_copy) {
  int64_t n = in->imm;
  if (n <= 64) {
    mov_int(8, rm_reg(RDI), vrm(in->a.vreg), -1);
    if (is_copy)
      mov_int(8, rm_reg(RSI), vrm(in->b.vreg), -1);
    else
      enc_alu_rr(code, ALU_XOR, 4, RCX, RCX);
    for (int64_t off = 0; off < n;) {
      int s = n - off >= 8 ? 8 : n - off >= 4 ? 4 : n - off >= 2 ? 2 : 1;
      if (is_copy)
        enc_load(code, s, RCX, rm_mem(RSI, off));
      enc_store(code, s, rm_mem(RDI, off), RCX);
      off += s;
    }
    return;
  }
  mov_int(8, rm_reg(RDI), vrm(in->a.vreg), -1);
  if (is_copy) {
    mov_int(8, rm_reg(RSI), vrm(in->b.vreg), -1);
    enc_mov_imm(code, RCX, n);
    enc_rep_movsb(code);
  } else {
    enc_alu_rr(code, ALU_XOR, 4, RAX, RAX);
    enc_mov_imm(code, RCX, n);
    enc_rep_stosb(code);
  }
}

// Argument classes in call order: fp args use xmm0..7, integer args rdi..r9,
// the rest go to 8-byte stack slots in order.
static int call_stack_args(IrInst *in) {
  int gi = 0, xi = 0, stk = 0;
  for (int j = 0; j < in->nargs; j++) {
    if (irt_is_fp(in->args[j].type)) {
      if (xi < 8) xi++; else stk++;
    } else {
      if (gi < 6) gi++; else stk++;
    }
  }
  return stk;
}

static void emit_call(IrInst *in) {
  // The indirect target goes to r11, which no argument uses.
  if (!in->callee)
    mov_int(8, rm_reg(R11), vrm(in->a.vreg), -1);

  // Stack arguments: through rax (or the xmm register) into [rsp+8k].
  int gi = 0, xi = 0, si = 0;
  for (int j = 0; j < in->nargs; j++) {
    IrOperand *o = &in->args[j];
    if (irt_is_fp(o->type)) {
      if (xi < 8) { xi++; continue; }
      Rm dst = rm_mem(RSP, 8 * si++);
      Rm src = vrm(o->vreg);
      if (src.kind == RM_REG) {
        enc_sse(code, PFX_F2, false, 0x11, src.reg, dst);
      } else {
        mov_int(8, rm_reg(RAX), src, -1);
        enc_store(code, 8, dst, RAX);
      }
    } else {
      if (gi < 6) { gi++; continue; }
      Rm dst = rm_mem(RSP, 8 * si++);
      enc_store(code, 8, dst, gpr_of(o, RAX));
    }
  }

  // Register arguments. Sources are never argument registers, so the moves
  // cannot clobber each other.
  gi = 0; xi = 0;
  for (int j = 0; j < in->nargs; j++) {
    IrOperand *o = &in->args[j];
    if (irt_is_fp(o->type)) {
      if (xi < 8)
        mov_xmm(rm_reg(xi++), vrm(o->vreg), XMM_SCRATCH);
    } else if (gi < 6) {
      int dst = arg_gp[gi++];
      if (o->kind == IRO_IMM)
        enc_mov_imm(code, dst, imm_of(o));
      else
        mov_int(8, rm_reg(dst), vrm(o->vreg), -1);
    }
  }
  if (in->variadic) {
    // al = number of vector registers used
    if (xi == 0)
      enc_zero(code, RAX);
    else
      enc_mov_imm(code, RAX, xi);
  }

  if (in->callee) {
    size_t at = enc_call(code);
    obj_reloc(sec, at, R_X86_64_PLT32, obj_symbol(O, obj_symbol_name(in->callee)), -4);
  } else {
    enc_call_r(code, R11);
  }

  if (in->has_dst && !vdead(in->dst)) {
    if (irt_is_fp(F->vregs[in->dst].type))
      put_xmm(in->dst, 0);
    else
      put_gpr(in->dst, RAX);
  }
}

static void emit_param(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  PLoc *p = &ploc[in->imm];
  Rm d = vrm(v);
  bool fp = irt_is_fp(F->vregs[v].type);
  switch (p->kind) {
  case PL_GPR:
    mov_int(8, d, rm_reg(p->reg), RAX);
    break;
  case PL_XMM:
    mov_xmm(d, rm_reg(p->reg), XMM_SCRATCH);
    break;
  default: {
    Rm src = rm_mem(frame_base, p->off + entry_adj);
    if (fp)
      mov_xmm(d, src, XMM_SCRATCH);
    else
      mov_int(8, d, src, RAX);
    break;
  }
  }
}

// Restores the callee-saved registers and returns. A framed function points
// rsp at its save area (rbp - 8*nsaved) and pops them, then `leave` drops the
// frame. A leaf adds back its sub, then pops.
static void emit_epilogue(void) {
  if (frame_base == RBP) {
    if (nsaved)
      enc_lea(code, RSP, rm_mem(RBP, -8 * nsaved));
    for (int i = nsaved - 1; i >= 0; i--)
      enc_pop(code, saved_regs[i]);
    enc_leave(code);
  } else {
    if (frame_sub)
      enc_alu_ri(code, ALU_ADD, 8, rm_reg(RSP), frame_sub);
    for (int i = nsaved - 1; i >= 0; i--)
      enc_pop(code, saved_regs[i]);
  }
  enc_ret(code);
}

static void emit_inst(IrInst *in) {
  switch (in->op) {
  case IR_CONST:
    if (irt_is_fp(in->type)) {
      emit_fconst(in);
    } else if (!vdead(in->dst)) {
      int t = pick_gpr(in->dst, NULL);
      int64_t k = in->type == IRT_I32 ? (int64_t)(int32_t)in->imm : in->imm;
      if (k == 0)
        enc_zero(code, t); // flags are never live across a constant
      else
        enc_mov_imm(code, t, k);
      put_gpr(in->dst, t);
    }
    break;
  case IR_MOV:
    if (vdead(in->dst))
      break;
    if (irt_is_fp(in->type))
      mov_xmm(vrm(in->dst), vrm(in->a.vreg), XMM_SCRATCH);
    else
      mov_int(8, vrm(in->dst), vrm(in->a.vreg), RAX);
    break;
  case IR_ADD: emit_alu(in, ALU_ADD); break;
  case IR_SUB: emit_alu(in, ALU_SUB); break;
  case IR_AND: emit_alu(in, ALU_AND); break;
  case IR_OR: emit_alu(in, ALU_OR); break;
  case IR_XOR: emit_alu(in, ALU_XOR); break;
  case IR_MUL: emit_mul(in); break;
  case IR_ADDO: case IR_SUBO: case IR_MULO: emit_ovf(in); break;
  case IR_SMULH: case IR_UMULH: emit_mulh(in); break;
  case IR_SDIV: emit_div(in, true, false); break;
  case IR_UDIV: emit_div(in, false, false); break;
  case IR_SREM: emit_div(in, true, true); break;
  case IR_UREM: emit_div(in, false, true); break;
  case IR_SHL: emit_shift(in, SHIFT_SHL); break;
  case IR_SAR: emit_shift(in, SHIFT_SAR); break;
  case IR_SHR: emit_shift(in, SHIFT_SHR); break;
  case IR_NEG: emit_unary(in, GRP3_NEG); break;
  case IR_NOT: emit_unary(in, GRP3_NOT); break;
  case IR_CLZ: case IR_CTZ: case IR_POPCNT: case IR_BSWAP: emit_bitop(in); break;
  case IR_FADD: emit_fbin(in, 0x58); break;
  case IR_FMUL: emit_fbin(in, 0x59); break;
  case IR_FSUB: emit_fbin(in, 0x5C); break;
  case IR_FDIV: emit_fbin(in, 0x5E); break;
  case IR_FNEG: emit_fneg(in); break;
  case IR_CMP: emit_cmp(in); break;
  case IR_SEXT: case IR_ZEXT: case IR_TRUNC: case IR_SITOF: case IR_UITOF:
  case IR_FTOSI: case IR_FTOUI: case IR_FEXT: case IR_FTRUNC: case IR_BITCAST:
    emit_conv(in);
    break;
  case IR_LOAD: emit_load(in); break;
  case IR_STORE: emit_store(in); break;
  case IR_ADDR: emit_addr(in); break;
  case IR_COPY: emit_copy_zero(in, true); break;
  case IR_ZERO: emit_copy_zero(in, false); break;
  case IR_CALL: emit_call(in); break;
  case IR_PARAM: emit_param(in); break;
  case IR_JMP:
    jmp_block(in->target[0]);
    break;
  case IR_BR:
  case IR_CBR:
    emit_branch(in);
    break;
  case IR_RET:
    if (in->has_a) {
      if (irt_is_fp(F->vregs[in->a.vreg].type))
        mov_xmm(rm_reg(0), vrm(in->a.vreg), XMM_SCRATCH);
      else
        mov_int(8, rm_reg(RAX), vrm(in->a.vreg), -1);
    }
    emit_epilogue();
    break;
  case IR_UNREACHABLE:
  case IR_TRAP:
    enc_ud2(code);
    break;
  default:
    break;
  }
}

// ===========================================================================
// 5. Pre-checks, frame layout and the entry point
// ===========================================================================

static bool in_list(int r, const int *l, int n) {
  for (int i = 0; i < n; i++)
    if (l[i] == r)
      return true;
  return false;
}

static bool valid_loc(int v) {
  IrLoc *l = &F->vregs[v].loc;
  bool fp = irt_is_fp(F->vregs[v].type);
  if (l->kind == IRL_REG)
    return fp ? in_list(l->reg, fp_pool, 7) : in_list(l->reg, int_pool, 6);
  if (l->kind == IRL_SPILL)
    return l->slot >= 0 && l->slot < F->nslots;
  return false;
}

static bool operand_ok(IrOperand *o) {
  return o->kind != IRO_VREG || valid_loc(o->vreg);
}

// Everything the emitter needs is validated here, before any byte is written.
static bool precheck(void) {
  for (int i = 0; i < F->nblocks; i++) {
    IrBlock *b = F->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (!operand_ok(&in->a) || !operand_ok(&in->b))
        return false;
      if ((in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR) &&
          in->addr.kind == IRA_VREG && !valid_loc(in->addr.vreg))
        return false;
      if ((in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR) && in->addr.has_index &&
          (!valid_loc(in->addr.index) || !(in->addr.scale == 1 || in->addr.scale == 2 ||
                                           in->addr.scale == 4 || in->addr.scale == 8)))
        return false;
      if (in->op == IR_COPY || in->op == IR_ZERO)
        if (!operand_ok(&in->a) || (in->op == IR_COPY && !operand_ok(&in->b)))
          return false;
      if (in->op == IR_CALL) {
        for (int j = 0; j < in->nargs; j++)
          if (!operand_ok(&in->args[j]))
            return false;
        }
      if (in->has_dst && !vdead(in->dst) && !valid_loc(in->dst))
        return false;
      // Symbol and slot addresses are disp32 operands. A vreg base with a big
      // offset is handled in addr_mem with an add.
      if ((in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR) &&
          in->addr.kind != IRA_VREG && !fits32(in->addr.offset))
        return false;
      if (in->op == IR_PARAM && (in->imm < 0 || in->imm >= F->nparams))
        return false;
      if (in->op == IR_PARAM && i != 0)
        return false;
      if (in->op == IR_CALL && !in->callee && in->a.kind != IRO_VREG)
        return false;
      if (in->op == IR_RET && in->has_a && !valid_loc(in->a.vreg))
        return false;
    }
  }
  if (F->nparams > 0 && !F->param_types)
    return false;
  return true;
}

// Scalar parameters in SysV order (the same walk as call_stack_args).
static void compute_param_locs(void) {
  ploc = F->nparams ? calloc(F->nparams, sizeof(PLoc)) : NULL;
  int gi = 0, xi = 0;
  int64_t stk = 0;
  for (int k = 0; k < F->nparams; k++) {
    PLoc *p = &ploc[k];
    if (irt_is_fp(F->param_types[k])) {
      if (xi < 8) { p->kind = PL_XMM; p->reg = xi++; }
      else { p->kind = PL_STK; p->off = 8 + 8 * stk++; }
    } else {
      if (gi < 6) { p->kind = PL_GPR; p->reg = arg_gp[gi++]; }
      else { p->kind = PL_STK; p->off = 8 + 8 * stk++; }
    }
  }
}

static int64_t align_up(int64_t x, int64_t a) { return (x + a - 1) / a * a; }

// Callee-saved registers used, slot offsets and the frame. Returns the number
// of bytes between the entry rsp and the value of rsp in the body (the
// return address is not counted), for the stack-size report. Sets frame_base,
// frame_sub and entry_adj (see the globals above).
static int64_t layout_frame(void) {
  bool used[16] = {false};
  for (int v = 0; v < F->nvregs; v++) {
    IrLoc *l = &F->vregs[v].loc;
    if (l->kind == IRL_REG && x86_callee_saved(l->reg, irt_is_fp(F->vregs[v].type)))
      used[l->reg] = true;
  }
  nsaved = 0;
  static const int cs[5] = {RBX, R12, R13, R14, R15};
  for (int i = 0; i < 5; i++)
    if (used[cs[i]])
      saved_regs[nsaved++] = cs[i];

  // Slots that something references: spill slots of allocated vregs and
  // slots whose address is taken. The others get no space.
  bool *slot_used = calloc(F->nslots ? F->nslots : 1, sizeof(bool));
  bool has_call = false;
  int64_t maxout = 0;
  for (int v = 0; v < F->nvregs; v++)
    if (F->vregs[v].loc.kind == IRL_SPILL)
      slot_used[F->vregs[v].loc.slot] = true;
  for (int k = 0; k < F->nblocks; k++) {
    IrBlock *b = F->blocks[k];
    for (int i = 0; i < b->ninsts; i++) {
      IrInst *in = &b->insts[i];
      if ((in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR) && in->addr.kind == IRA_SLOT)
        slot_used[in->addr.slot] = true;
      if (in->op == IR_CALL) {
        has_call = true;
        int64_t n = 8 * call_stack_args(in);
        if (n > maxout)
          maxout = n;
      }
    }
  }

  int64_t total;
  if (has_call) {
    // Framed: slots sit below the saved registers, offsets from rbp.
    frame_base = RBP;
    entry_adj = 8;
    int64_t cur = 8 * nsaved;
    for (int s = 0; s < F->nslots; s++) {
      IrSlot *sl = &F->slots[s];
      if (!slot_used[s])
        continue;
      int64_t a = sl->align > 16 ? 16 : sl->align;
      cur = align_up(cur + sl->size, a);
      sl->offset = -cur;
    }
    // The outgoing stack-argument area sits at the bottom, at rsp + 0.
    total = align_up(cur + maxout, 16);
    frame_sub = total - 8 * nsaved;
  } else {
    // Leaf: nothing is called, so the stack alignment is not needed. The
    // slot area is at most 128 bytes: it goes in the red zone below rsp, with
    // no sub. Larger areas are reserved with sub rsp, rounded to 16.
    frame_base = RSP;
    int64_t cur = 0;
    for (int s = 0; s < F->nslots; s++) {
      IrSlot *sl = &F->slots[s];
      if (!slot_used[s])
        continue;
      int64_t a = sl->align > 16 ? 16 : sl->align;
      cur = align_up(cur + sl->size, a);
      sl->offset = -cur; // relative to the top of the area for now
    }
    int64_t top = cur <= 128 ? 0 : align_up(cur, 16);
    for (int s = 0; s < F->nslots; s++)
      if (slot_used[s])
        F->slots[s].offset += top;
    frame_sub = top;
    entry_adj = 8 * nsaved + frame_sub;
    total = entry_adj;
  }
  free(slot_used);
  return total;
}

// Pushes the frame: rbp frame first, then the callee-saved registers (each
// push is one 8-byte save), then the rest of the frame.
static void emit_prologue(void) {
  if (frame_base == RBP) {
    enc_push(code, RBP);
    enc_mov_rr(code, 8, RBP, RSP);
  }
  for (int i = 0; i < nsaved; i++)
    enc_push(code, saved_regs[i]);
  if (frame_sub)
    enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), frame_sub);
}

static void set_func_binding(ObjSymbol *sym, Obj *fn) {
  if (fn->is_static)
    sym->bind = SB_LOCAL;
  else if (fn->is_weak)
    sym->bind = SB_WEAK;
  else
    sym->bind = SB_GLOBAL;
  if (!fn->is_static) {
    if (fn->is_hidden)
      sym->vis = SV_HIDDEN;
    else if (fn->is_protected)
      sym->vis = SV_PROTECTED;
  }
}

bool ir_emit_x86_64(IrFunc *f, ObjFile *out) {
  if (!getenv("ANDOC_IR_TEST_NO_RA"))
    ir_regalloc(f, &x86_target);
  F = f;
  for (int i = 0; i < f->nblocks; i++)
    f->blocks[i]->id = i;

  if (!precheck()) {
    F = NULL;
    return false;
  }
  compute_param_locs();
  int64_t frame = layout_frame();

  O = out;
  sec = obj_section(out, f->fn->section ? f->fn->section : ".text", SEC_PROGBITS,
                    SECF_ALLOC | SECF_EXEC, 16);
  code = &sec->data;
  buf_align(code, 16);
  size_t start = code->len;

  nlab = nfix = 0;
  for (int i = 0; i < f->nblocks; i++)
    new_label();
  emit_prologue();

  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    bind_label(i);
    next_blk = i + 1 < f->nblocks ? f->blocks[i + 1] : NULL;
    for (int k = 0; k < b->ninsts; k++)
      emit_inst(&b->insts[k]);
  }

  for (int i = 0; i < nfix; i++) {
    int64_t target = lab_pos[fixups[i].lab];
    if (target < 0)
      error("internal error: unbound label in %s", f->fn->name);
    int64_t rel = target - (int64_t)(fixups[i].at + 4);
    buf_patch_u32(code, fixups[i].at, (uint32_t)(int32_t)rel);
  }

  ObjSymbol *sym = obj_symbol(out, obj_symbol_name(f->fn));
  obj_define(sym, sec, start, code->len - start, ST_FUNC);
  set_func_binding(sym, f->fn);
  f->fn->stack_size = (int)frame;
  F = NULL;
  return true;
}
