// ir_emit_x86_64.c - allocated IR -> x86_64 machine code (see ir.h).
//
// Target: SysV AMD64, always position-independent (Linux and Android), or the
// Microsoft x64 convention without a GOT (Windows, target.ms_abi: see
// "Microsoft x64 placement", ms_target and layout_frame; differences from the
// description below: rdi/rsi and xmm6-xmm15 are callee-saved, the fp pool is
// xmm4 and xmm6-xmm15 (leaf: also xmm2, xmm3), the fp scratch is xmm5, the
// hidden result pointer is rcx, no red zone, and frames of 4 KiB or more are
// probed page by page).
//
// Register use (see x86_target below):
//   int pool     r10 r8 r9 rdi rsi (caller-saved), rbx rbp r12 r13 r14 r15
//                (callee-saved). Caller-saved come first: a vreg that does
//                not cross a call takes one (ir_regalloc.c), and a function
//                that fits in them pushes nothing. rbp is allocatable: no
//                frame pointer is kept (every frame address is rsp-relative).
//   fp pool       xmm2..xmm14 (all caller-saved in SysV; xmm2..xmm7, which
//                 are argument registers, not for a vreg live at a call)
//   scratch       rax rcx rdx r11 xmm0 xmm1 xmm15 (never allocated; rcx, rdx
//                 and r11 are the addressing and division scratches)
//                 A scratch register never holds a vreg across IR instructions.
//                 Argument registers (rdi rsi r8 r9, and rcx rdx which are
//                 never allocated) are written only at call setup and at
//                 entry. Call setup is a parallel move (see emit_call), so a
//                 vreg may sit in an argument register that another argument
//                 overwrites. Entry is a parallel move too (emit_pmoves).
//
// Aggregates by value follow the SysV classification (INTEGER / SSE
// eightbytes, MEMORY class on the stack, hidden result pointer in rdi). A call
// with an aggregate result keeps operand b across the call (in a frame slot
// when it is in a caller-saved register).
//
// Frame (no frame pointer: every address is rsp-relative, see layout_frame):
//   [entry rsp+8..]   stack-passed incoming arguments
//   [entry rsp]       return address
//   below it         the callee-saved pool registers the function uses, pushed
//                     in the order of saved_regs
//   below those       frame_sub bytes: [rsp+0..out) is the outgoing
//                     stack-argument area (8 bytes per argument); slots and
//                     spill slots lie above it, each aligned. A function that
//                     calls (or has a 16-byte slot) has rsp 16-byte aligned, so
//                     the padding below the slots is 8 bytes when an even
//                     number of registers is pushed. Entry rsp is 8 mod 16.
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
#include "insn.h"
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
// The fp scratch register: xmm15 (SysV), xmm5 under the MS ABI, where xmm15
// is callee-saved (see ms_target). Set per function in ir_emit_x86_64.
static int xmm_scratch = 15;
#define XMM_SCRATCH xmm_scratch

enum { RM_REG, RM_MEM, RM_RIP, RM_REMAT };
typedef struct {
  int kind;      // RM_REG: register; RM_MEM: base register; RM_RIP: unused;
                 // RM_REMAT: the vreg (IRL_REMAT; never encoded, see remat_into)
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
  if (rm.kind == RM_MEM && rm.reg < 0) {
    // [index*scale + disp32]: mod 00 with SIB base 101 (no base register).
    buf_u8(b, (uint8_t)(r | 4));
    int ss = rm.scale == 8 ? 3 : rm.scale == 4 ? 2 : rm.scale == 2 ? 1 : 0;
    buf_u8(b, (uint8_t)((ss << 6) | ((rm.index & 7) << 3) | 5));
    buf_u32(b, (uint32_t)rm.disp);
    return NO_FIXUP;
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
  if (rm.kind == RM_REMAT)
    error("internal error: rematerialized vreg used as a memory operand");
  uint8_t rex = (uint8_t)(0x40 | (w ? 8 : 0) | (((reg >> 3) & 1) << 2));
  if (rm.kind != RM_RIP && rm.reg >= 0)   // reg < 0: no base (see e_modrm)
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

// mov [dst], imm (sign-extended from 32 bits for 8 bytes).
static size_t enc_store_imm(ByteBuf *b, int sz, Rm dst, int64_t v) {
  uint8_t op = sz == 1 ? 0xC6 : 0xC7;
  size_t at = e_insn(b, sz == 2 ? PFX_66 : 0, sz == 8, false, &op, 1, 0, dst);
  for (int i = 0; i < (sz < 4 ? sz : 4); i++)
    buf_u8(b, (uint8_t)(v >> (8 * i)));
  return at;
}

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
static size_t enc_alu_rm(ByteBuf *b, int op, int sz, int dst, Rm src) {
  uint8_t opc = (uint8_t)(op * 8 + (sz == 1 ? 2 : 3));
  bool force = sz == 1 && (is8hi(dst) || (src.kind == RM_REG && is8hi(src.reg)));
  return e_insn(b, 0, sz == 8, force, &opc, 1, dst, src);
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

// test r/m, imm: sz 1 takes an imm8 (F6 /0), sz 4 or 8 an imm32 (F7 /0; for
// sz 8 it is sign-extended). The caller passes an immediate that fits.
static void enc_test_ri(ByteBuf *b, int sz, Rm dst, uint32_t imm) {
  if (sz == 1) {
    uint8_t opc = 0xF6;
    e_insn(b, 0, false, dst.kind == RM_REG && is8hi(dst.reg), &opc, 1, 0, dst);
    buf_u8(b, (uint8_t)imm);
    return;
  }
  uint8_t opc = 0xF7;
  e_insn(b, 0, sz == 8, false, &opc, 1, 0, dst);
  buf_u32(b, imm);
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

// call r/m64 (FF /2). rm is a register or an rsp-relative slot; a RIP-relative
// operand would need a relocation, which no caller passes (vrm never yields one).
static void enc_call_rm(ByteBuf *b, Rm rm) {
  uint8_t opc = 0xFF;
  e_insn(b, 0, false, false, &opc, 1, 2, rm);
}

static void enc_ret(ByteBuf *b) { buf_u8(b, 0xC3); }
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

// SSE "pfx [REX.W] 0F op /r". reg is an xmm register (or a GPR for the
// conversions that name one); rm is an xmm/GPR register or memory.
// In a function with AVX it is the VEX form, in which dst is also the first source.
static bool vex;
static bool *upper_in;             // see clean_upper
static void clean_upper(void);

// pfx VEX op /r. src: the register of the additional operand, 0 without one.
static size_t enc_vex(ByteBuf *b, int pfx, int map, bool w, bool wide, uint8_t op, int src, int reg, Rm rm) {
  if (rm.kind == RM_REMAT)
    error("internal error: rematerialized vreg used as a memory operand");
  vex_prefix(b, pfx, map, w, wide, src, reg, rm.kind == RM_MEM && rm.index >= 0 ? rm.index : 0,
             rm.kind != RM_RIP && rm.reg >= 0 ? rm.reg : 0);
  buf_u8(b, op);
  return e_modrm(b, reg, rm);
}

static size_t enc_sse(ByteBuf *b, int pfx, bool w, uint8_t op, int reg, Rm rm) {
  if (vex) {
    int src = !vex_reads_dst(pfx, op, rm.kind != RM_REG) ? 0 : op >= 0x71 && op <= 0x73 ? rm.reg : reg;
    return enc_vex(b, pfx, 1, w, false, op, src, reg, rm);
  }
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

// Caller-saved first (r10, and the argument registers rdi rsi r8 r9), then
// the callee-saved ones. The argument registers are allocatable in every
// function, calls included: call setup and entry are parallel moves, which
// handle a vreg that sits in an argument register that another argument
// overwrites. rcx and rdx are argument registers too but stay scratch.
static const int int_pool[] = {RSI, RDI, R10, R9, R8, RBX, RBP, R12, R13, R14, R15};
// xmm2..xmm7 are argument registers in SysV: a vreg that is live at an IR_CALL
// gets none of them (call_fp; IR_CXMUL clobbers nothing). xmm0 and xmm1 stay
// out: fneg and ftoui use them as scratch.
static const int fp_pool[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
static const int arg_gp[6] = {RDI, RSI, RDX, RCX, R8, R9};

static bool x86_callee_saved(int reg, bool is_fp) {
  if (target.ms_abi) {
    if (is_fp)
      return reg >= 6;
    return reg == RBX || reg == RBP || reg == RDI || reg == RSI || reg >= R12;
  }
  return !is_fp && (reg == RBX || reg == RBP || reg == R12 || reg == R13 || reg == R14 ||
                    reg == R15);
}

// Rematerialization (see ir_regalloc.c). A constant or a symbol / frame slot
// address with no register is recomputed where it is read: mov imm, lea, or
// a load of the GOT entry. Only the operands below read a recomputed value;
// a vreg with any other use is spilled normally. The recomputing code
// touches no flags.
static bool x86_remat_def(const IrInst *d) {
  if (d->op == IR_CONST)
    return d->type == IRT_I32 || d->type == IRT_I64;
  if (d->op != IR_ADDR || d->addr.has_index)
    return false;
  return (d->addr.kind == IRA_SLOT || d->addr.kind == IRA_SYM) && fits32(d->addr.offset);
}

static bool x86_remat_use(const IrInst *in, const int *use) {
  switch (in->op) {
  case IR_CMP: case IR_CBR:
    return !irt_is_fp(in->type) && (use == &in->a.vreg || use == &in->b.vreg);
  case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR:
    return use == &in->a.vreg || use == &in->b.vreg;
  case IR_MOV:
    return use == &in->a.vreg && !irt_is_fp(in->type) && !irt_is_vec(in->type);
  case IR_STORE:
    if (use == &in->a.vreg)
      return !irt_is_fp(in->type);
    return in->addr.kind == IRA_VREG && use == &in->addr.vreg;
  case IR_LOAD: case IR_ADDR:
    return in->addr.kind == IRA_VREG && use == &in->addr.vreg;
  case IR_CALL:
    for (int i = 0; i < in->nargs; i++)
      if (use == &in->args[i].vreg)
        return !in->args[i].aggr && !irt_is_fp(in->args[i].type);
    return false;
  case IR_ASM:
    return true;
  case IR_RET:
    return !in->aggr && use == &in->a.vreg;
  case IR_COPY: case IR_ZERO:
    return true;
  case IR_ALOAD: case IR_ASTORE: case IR_XCHG: case IR_RMW: case IR_CAS:
    return use != &in->addr.index;
  default:
    return false;
  }
}

static bool is_local_binding(Obj *sym);

static bool x86_remat_free(const IrInst *def, const IrInst *in, const int *use) {
  bool konst = def->op == IR_CONST;
  switch (in->op) {
  case IR_MOV:
    return true;
  case IR_CALL:
    return konst || def->addr.kind == IRA_SLOT || is_local_binding(def->addr.sym);
  case IR_RET:
    return konst;
  case IR_STORE:
    return use == &in->a.vreg ? konst && fits32(def->imm) : def->addr.kind == IRA_SLOT;
  case IR_LOAD: case IR_COPY: case IR_ZERO:
    return def->op == IR_ADDR && def->addr.kind == IRA_SLOT;
  default:
    return false;
  }
}

static void x86_wants(const IrFunc *f, int *want);

static const IrTarget x86_target = {
  .int_regs = int_pool, .n_int_regs = 11,
  .fp_regs = fp_pool, .n_fp_regs = 13, .call_fp = 0xfc, .wants = x86_wants,
  .callee_saved = x86_callee_saved,
  .remat_def = x86_remat_def, .remat_use = x86_remat_use, .remat_free = x86_remat_free,
};

// Microsoft x64 (target.ms_abi): rdi and rsi are callee-saved, so the integer
// pool is the same registers with two more to save. xmm6-xmm15 are
// callee-saved (all 128 bits; see layout_frame), xmm0-xmm5 caller-saved.
// xmm0-xmm3 are the argument registers and xmm5 is the fp scratch, so a
// function that calls gets xmm4 (caller-saved) and xmm6-xmm15; a leaf also
// gets xmm2 and xmm3.
static const int ms_fp_pool[] = {4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
static const int ms_leaf_fp_pool[] = {2, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
static const int ms_arg_gp[4] = {RCX, RDX, R8, R9};

static const IrTarget ms_target = {
  .int_regs = int_pool, .n_int_regs = 11,
  .fp_regs = ms_fp_pool, .n_fp_regs = 11,
  .callee_saved = x86_callee_saved,
  .remat_def = x86_remat_def, .remat_use = x86_remat_use, .remat_free = x86_remat_free,
};

static const IrTarget ms_leaf_target = {
  .int_regs = int_pool, .n_int_regs = 11,
  .fp_regs = ms_leaf_fp_pool, .n_fp_regs = 13,
  .callee_saved = x86_callee_saved,
  .remat_def = x86_remat_def, .remat_use = x86_remat_use, .remat_free = x86_remat_free,
};

// The allocation pool of the function being emitted (set before its precheck).
static const IrTarget *cur_target;

// Where an argument or parameter is passed (SysV, see place_arg).
enum { PK_EMPTY, PK_REGS, PK_STACK };
enum { EC_NONE, EC_INT, EC_SSE, EC_SSEUP, EC_VEC, EC_YMM };   // EC_VEC: both eightbytes, a vector; EC_YMM: all four
typedef struct {
  int kind;       // PK_*
  int ncl;        // PK_REGS: eightbytes in registers (1 for a scalar)
  int cls[2];     // EC_INT / EC_SSE per eightbyte, or one EC_VEC or EC_YMM
  int reg[2];     // PK_REGS: GPR or xmm number per eightbyte
  int64_t off;    // PK_STACK: offset in the stack argument area
                  // (parameters: offset from the entry rsp, return address included)
  int64_t size;   // aggregates: their size in bytes
  // MS ABI only:
  bool ref;       // an aggregate passed as a pointer to a copy: the register
                  // or stack slot holds the pointer
  int64_t copy;   // calls, ref: offset of the copy in the outgoing area
  int dup_gp;     // calls: a floating argument also goes in this GPR (variadic
                  // or unprototyped callee), else -1
} PLoc;

// Frame slots the emitter adds itself (see ir_emit_x86_64). -1 when unused.
static int sret_slot = -1;      // holds the hidden result pointer from entry
static int call_tmp_slot = -1;  // keeps an aggregate call's result address across the call
// Five consecutive 8-byte slots from stash_slot, used only by call setup when a
// source is in an argument register that the setup overwrites: index 0..3 is
// rdi, rsi, r8, r9 (see stash_index), 4 is an indirect call's target.
static int stash_slot = -1;
static int cxmul_slot = -1;     // operands and result of IR_CXMUL

static int64_t align_up(int64_t x, int64_t a) { return (x + a - 1) / a * a; }
static int64_t eight_size(int64_t size, int e) {
  int64_t r = size - 8 * (int64_t)e;
  return r > 8 ? 8 : r;
}
typedef struct { size_t at; int lab; } Fixup;

static IrFunc *F;               // function being emitted
static ObjFile *O;              // object receiving the function
static ObjSection *sec;         // text section receiving the function
static ByteBuf *code;           // sec->data
static IrBlock *next_blk;       // block laid out after the current one (or NULL)
static int saved_regs[8], nsaved;
static int saved_xmm[10], nsaved_xmm;   // MS ABI: xmm6-xmm15 used, saved at xmm_save_off
static int64_t xmm_save_off;
static PLoc *ploc;              // one per scalar parameter (F->nparams)

// Frame. There is no frame pointer: every frame address is rsp-relative, and
// rsp is fixed after the prologue. A leaf (no IR_CALL, no 16-byte slot) keeps
// its slots in the red zone below rsp when they fit in 128 bytes, else above a
// `sub rsp`. Any other function reserves its outgoing argument area at rsp+0,
// puts its slots above it, and keeps rsp 16-byte aligned.
static bool late_frame;         // the prologue is where IR_ENTER is
static int frame_base;          // always RSP (kept as a name for the address helpers)
static int64_t frame_sub;       // bytes subtracted from rsp after the pushes
static int64_t frame_align;     // the alignment of rsp in the body: 16, or more for vectors of 32 bytes
static int64_t old_rsp_off;     // frame_align > 16: where rsp after the pushes is kept
static int64_t entry_adj;       // bytes between the entry rsp and rsp in the body

// The address off bytes above the entry rsp. In a frame with a larger alignment r11
// gets the entry rsp for it.
static Rm entry_mem(int64_t off);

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
  if (!target.pic)
    return true;   // no GOT (Windows: the PE linker resolves every address)
  return v->is_definition && (v->is_static || v->is_hidden || v->is_protected || exe_variable(v));
}

// Relocation at `at` against sym with the given addend.
static void add_reloc(size_t at, int type, Obj *sym, int64_t addend) {
  obj_reloc(sec, at, type, obj_symbol(O, obj_symbol_name(sym)), addend);
}

// ===========================================================================
// 3. Operand access
// ===========================================================================

// No result to write: unreferenced, or rematerialized (its IR_CONST / IR_ADDR
// definition emits nothing; the value is recomputed at each use).
static bool vdead(int v) {
  IrLocKind k = F->vregs[v].loc.kind;
  return k == IRL_NONE || k == IRL_REMAT;
}

// Defining IR_CONST / IR_ADDR of each IRL_REMAT vreg (NULL for the others).
static IrInst **rdef;
// Number of reads of each vreg in the function (every operand, call arguments
// included): emit_and_test needs a vreg read exactly once.
static int *nuse;

// Location of a live vreg as an Rm (register or rsp-relative slot). A
// rematerialized vreg is an RM_REMAT whose reg is the vreg: no encoder takes
// it. Every reader handles it: remat_into, gpr_of, mov_int, addr_mem and the
// operand sites that fold it (x86_remat_use lists the operands that may see one).
static int fold_v = -1;   // the vreg that fold_load reads from memory
static Rm fold_rm;

static Rm vrm(int v) {
  if (v == fold_v)
    return fold_rm;
  IrLoc *l = &F->vregs[v].loc;
  if (l->kind == IRL_REG)
    return rm_reg(l->reg);
  if (l->kind == IRL_REMAT)
    return (Rm){RM_REMAT, v, 0, -1, 1};
  return rm_mem(frame_base, F->slots[l->slot].offset);
}

// Is rematerialized vreg v a constant? (Its value then reads as an immediate.)
static bool remat_const(int v, int64_t *k) {
  if (F->vregs[v].loc.kind != IRL_REMAT || rdef[v]->op != IR_CONST)
    return false;
  *k = rdef[v]->type == IRT_I32 ? (int64_t)(int32_t)rdef[v]->imm : rdef[v]->imm;
  return true;
}

// A remat constant operand as an immediate operand.
static void remat_imm(IrOperand *o) {
  int64_t k;
  if (o->kind == IRO_VREG && remat_const(o->vreg, &k)) {
    o->kind = IRO_IMM;
    o->imm = k;
    o->type = IRT_I64;
  }
}

// Remat vreg v is the address of a symbol that is reached through the GOT
// (not a local binding), with offset 0: the GOT entry itself holds the value,
// so `op reg, [rip + sym@GOTPCREL]` reads it with no register.
static bool remat_got(int v, Obj **sym) {
  if (F->vregs[v].loc.kind != IRL_REMAT || rdef[v]->op != IR_ADDR)
    return false;
  IrAddr *ad = &rdef[v]->addr;
  if (ad->kind != IRA_SYM || ad->offset != 0 || is_local_binding(ad->sym))
    return false;
  *sym = ad->sym;
  return true;
}

// Recomputes remat vreg v into register r (mov, lea, or a GOT load). No flags.
static bool flags_dead;   // no flags are live in the instruction being emitted

static void remat_into(int v, int r) {
  IrInst *d = rdef[v];
  if (d->op == IR_CONST) {
    int64_t k;
    remat_const(v, &k);
    if (k == 0 && flags_dead)
      enc_zero(code, r);
    else
      enc_mov_imm(code, r, k);
    return;
  }
  IrAddr *ad = &d->addr;
  if (ad->kind == IRA_SLOT) {
    enc_lea(code, r, rm_mem(frame_base, F->slots[ad->slot].offset + ad->offset));
  } else if (is_local_binding(ad->sym)) {
    size_t at = enc_lea(code, r, rm_rip());
    add_reloc(at, R_X86_64_PC32, ad->sym, ad->offset - 4);
  } else {
    size_t at = enc_load(code, 8, r, rm_rip());
    add_reloc(at, R_X86_64_REX_GOTPCRELX, ad->sym, -4);
    if (ad->offset)
      enc_lea(code, r, rm_mem(r, ad->offset));
  }
}

// dst = dst op remat vreg v (a 64-bit op: compare, add, ...). A GOT symbol is
// read straight from its GOT entry; plain GOTPCREL, not the relaxable
// REX_GOTPCRELX, since the linker could turn an ALU form into an immediate
// or lea one. Else the value goes through rcx.
static void alu_remat(int op, int sz, int dst, int v) {
  Obj *sym;
  if (sz == 8 && remat_got(v, &sym)) {
    size_t at = enc_alu_rm(code, op, sz, dst, rm_rip());
    add_reloc(at, R_X86_64_GOTPCREL, sym, -4);
  } else {
    remat_into(v, RCX);
    enc_alu_rr(code, op, sz, dst, RCX);
  }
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
  if (m.kind == RM_REMAT) {
    remat_into(m.reg, scratch);
    return scratch;
  }
  enc_load(code, 8, scratch, m);
  return scratch;
}

// Move between two integer locations (8 bytes; spill slots are 8 bytes).
// `scratch` is used only for memory-to-memory moves.
static void mov_int(int sz, Rm d, Rm s, int scratch) {
  if (s.kind == RM_REMAT) {
    int r = d.kind == RM_REG ? d.reg : scratch;
    if (r < 0)
      error("internal error: no scratch for a rematerialized vreg in %s", F->fn->name);
    remat_into(s.reg, r);
    if (d.kind != RM_REG)
      enc_store(code, sz, d, r);
    return;
  }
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
// movups or movaps (0F op) of a vector of type t.
static size_t enc_move(IrType t, uint8_t op, int reg, Rm rm) {
  return t == IRT_V256 ? enc_vex(code, 0, 1, false, true, op, 0, reg, rm) : enc_sse(code, 0, false, op, reg, rm);
}

// The move (0F op) of a part of an aggregate: n bytes of class cls.
static void enc_part(int cls, int64_t n, uint8_t op, int reg, Rm rm) {
  if (cls == EC_YMM)
    enc_move(IRT_V256, op, reg, rm);
  else
    enc_sse(code, cls == EC_VEC ? 0 : n == 8 ? PFX_F2 : PFX_F3, false, op, reg, rm);
}

static void mov_vector(IrType t, Rm d, Rm s, int scratch);
static void put_vec(int v, int x);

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
    if (p.kind == RM_REMAT) {
      // The address of a slot or a local symbol folds into the operand.
      IrInst *d = rdef[p.reg];
      if (d->op == IR_ADDR && d->addr.kind == IRA_SLOT &&
          fits32(F->slots[d->addr.slot].offset + d->addr.offset + ad->offset)) {
        m.rm = rm_sib(frame_base, idx, scale, F->slots[d->addr.slot].offset + d->addr.offset + ad->offset);
        break;
      }
      if (d->op == IR_ADDR && d->addr.kind == IRA_SYM && idx < 0 && is_local_binding(d->addr.sym) &&
          fits32(d->addr.offset + ad->offset)) {
        m.rm = rm_rip();
        m.sym = d->addr.sym;
        m.addend = d->addr.offset + ad->offset;
        break;
      }
    }
    int base = p.kind == RM_REG ? p.reg : RCX;
    if (p.kind == RM_REMAT)
      remat_into(p.reg, RCX);
    else if (p.kind != RM_REG)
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

// The vreg whose value the flags (ZF) reflect after the last instruction,
// set by the add/sub/and/or/xor forms that compute the result with a flag-
// setting ALU op (the moves that follow do not touch flags). emit_inst
// clears it per instruction; prev_flags_v holds the value for a branch.
// flags_cmp: the flags are those of a test or cmp with 0 (OF and CF clear),
// which hold for every condition; an ALU result sets OF too, so only ZF is
// reusable from it.
static IrBlock *cur_block;   // the block being emitted
static int flags_v = -1, flags_sz, prev_flags_v = -1, prev_flags_sz;
static bool flags_cmp, prev_flags_cmp;

static void emit_alu(IrInst *in, int op) {
  int v = in->dst;
  if (vdead(v))
    return;
  int sz = size_of(in->type);
  IrOperand a = in->a, b = in->b;
  Rm d = vrm(v);
  // A remat constant is an immediate, as the second operand.
  {
    int64_t k;
    bool ac = a.kind == IRO_VREG && remat_const(a.vreg, &k);
    bool bc = b.kind == IRO_VREG && remat_const(b.vreg, &k);
    if (ac && !bc && b.kind == IRO_VREG &&
        (op == ALU_ADD || op == ALU_AND || op == ALU_OR || op == ALU_XOR)) {
      IrOperand t = a;
      a = b;
      b = t;
    }
    remat_imm(&b);
  }
  // On a spill slot, in place: op [slot], b.
  if (d.kind == RM_MEM && a.kind == IRO_VREG && F->vregs[a.vreg].loc.kind == IRL_SPILL &&
      F->vregs[a.vreg].loc.slot == F->vregs[v].loc.slot && a.vreg != fold_v) {
    Rm bm = b.kind == IRO_VREG ? vrm(b.vreg) : rm_reg(-1);
    if (b.kind == IRO_IMM ? sz == 4 || fits32(imm_of(&b)) : bm.kind == RM_REG) {
      if (b.kind == IRO_IMM)
        enc_alu_ri(code, op, sz, d, imm_of(&b));
      else
        enc_alu_mr(code, op, sz, d, bm.reg);
      flags_v = v;
      flags_sz = sz;
      return;
    }
  }
  // k - b with a remat constant k: mov t, k; sub t, b (or neg, add k in b's register).
  {
    int64_t k;
    if (op == ALU_SUB && a.kind == IRO_VREG && b.kind == IRO_VREG && remat_const(a.vreg, &k) &&
        (sz == 4 || fits32(k))) {
      int t = d.kind == RM_REG ? d.reg : RAX;
      Rm bm = vrm(b.vreg);
      if (bm.kind == RM_REG && bm.reg == t) {
        enc_grp3_rm(code, sz, GRP3_NEG, rm_reg(t));
        if (k != 0)
          enc_alu_ri(code, ALU_ADD, sz, rm_reg(t), k);
      } else {
        enc_mov_imm(code, t, k);
        if (bm.kind == RM_REG)
          enc_alu_rr(code, ALU_SUB, sz, t, bm.reg);
        else if (bm.kind == RM_REMAT)
          alu_remat(ALU_SUB, sz, t, b.vreg);
        else
          enc_alu_rm(code, ALU_SUB, sz, t, bm);
      }
      put_gpr(v, t);
      flags_v = v;
      flags_sz = sz;
      return;
    }
  }
  if (op == ALU_AND && a.kind == IRO_VREG && b.kind == IRO_IMM && (b.imm == 0xFF || b.imm == 0xFFFF)) {
    int t = pick_gpr(v, NULL);
    enc_extend(code, b.imm == 0xFF ? 1 : 2, false, false, t, vrm(a.vreg));
    put_gpr(v, t);
    return;
  }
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
  // dst = a - dst: negate in place and add a (a may stay in memory).
  if (op == ALU_SUB && d.kind == RM_REG && a.kind == IRO_VREG && b.kind == IRO_VREG) {
    Rm am = vrm(a.vreg), bm = vrm(b.vreg);
    if (bm.kind == RM_REG && bm.reg == d.reg && !(am.kind == RM_REG && am.reg == d.reg)) {
      enc_grp3_rm(code, sz, GRP3_NEG, d);
      if (am.kind == RM_REG)
        enc_alu_rr(code, ALU_ADD, sz, d.reg, am.reg);
      else if (am.kind == RM_REMAT)
        alu_remat(ALU_ADD, sz, d.reg, am.reg);
      else
        enc_alu_rm(code, ALU_ADD, sz, d.reg, am);
      flags_v = v;
      flags_sz = sz;
      return;
    }
  }
  int t = pick_gpr(v, &b);
  mov_int(a.vreg == fold_v ? sz : 8, rm_reg(t), vrm(a.vreg), -1);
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
    else if (bm.kind == RM_REMAT)
      alu_remat(op, sz, t, b.vreg);
    else
      enc_alu_rm(code, op, sz, t, bm); // op reg, [slot]: no load into a scratch
  }
  put_gpr(v, t);
  flags_v = v;
  flags_sz = sz;
}

// x * m for a small constant m, with x in register xr and the product in
// register t, as leas (and one sub): x*3, x*5, x*9 are one lea
// [x + x*(m-1)]; x*7 is lea [x*8] then sub x (needs t != xr; the flags are
// not used); x*15 is two leas, 5x and then 3*5x. Returns false when no
// form applies, and the caller keeps the imul.
static bool emit_mul_small(int t, int xr, int64_t m, int sz) {
  switch (m) {
  case 3: case 5: case 9:
    enc_lea(code, t, rm_sib(xr, xr, (int)(m - 1), 0));
    return true;
  case 7:
    if (t == xr)
      return false;
    enc_lea(code, t, rm_sib(-1, xr, 8, 0));
    enc_alu_rr(code, ALU_SUB, sz, t, xr);
    return true;
  case 15:
    enc_lea(code, t, rm_sib(xr, xr, 4, 0));
    enc_lea(code, t, rm_sib(t, t, 2, 0));
    return true;
  default:
    return false;
  }
}

static void emit_mul(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  int sz = size_of(in->type);
  IrOperand *b = &in->b;
  // b already in dst's register: multiply in place by a.
  if (b->kind == IRO_VREG && in->a.kind == IRO_VREG && vrm(v).kind == RM_REG) {
    Rm bm = vrm(b->vreg), d = vrm(v);
    if (bm.kind == RM_REG && bm.reg == d.reg) {
      enc_imul_rr(code, sz, d.reg, vrm(in->a.vreg));
      return;
    }
  }
  int t = pick_gpr(v, b);
  if (b->kind == IRO_IMM && in->a.kind == IRO_VREG && vrm(in->a.vreg).kind == RM_REG &&
      imm_of(b) > 0 && imm_of(b) <= 15 && emit_mul_small(t, vrm(in->a.vreg).reg, imm_of(b), sz)) {
    put_gpr(v, t);
    return;
  }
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
  IrOperand a = in->a, b = in->b;
  if (vex) {
    int x = pick_xmm(v, NULL);
    Rm m = vrm(a.vreg);
    if (m.kind != RM_REG)
      mov_xmm(rm_reg(XMM_SCRATCH), m, XMM_SCRATCH);
    enc_vex(code, dbl ? PFX_F2 : PFX_F3, 1, false, false, op, m.kind == RM_REG ? m.reg : XMM_SCRATCH, x, vrm(b.vreg));
    put_xmm(v, x);
    return;
  }
  // add / mul with b already in dst's register: done in place, swapped.
  if ((op == 0x58 || op == 0x59) && vrm(v).kind == RM_REG && vrm(b.vreg).kind == RM_REG &&
      vrm(b.vreg).reg == vrm(v).reg) {
    IrOperand t = a;
    a = b;
    b = t;
  }
  int x = pick_xmm(v, &b);
  mov_xmm(rm_reg(x), vrm(a.vreg), XMM_SCRATCH);
  enc_sse(code, dbl ? PFX_F2 : PFX_F3, false, op, x, vrm(b.vreg));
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
  bits = dbl ? double_const_bits(in->fimm) : float_const_bits(in->fimm);
  int x = pick_xmm(v, NULL);
  if (bits == 0) {
    enc_sse(code, 0, false, 0x57, x, rm_reg(x));   // xorps
  } else {
    enc_mov_imm(code, RAX, (int64_t)bits);
    enc_movq_xg(code, dbl, x, RAX);
  }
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
static void emit_int_cmp(IrOperand *a, IrOperand *b0, int sz) {
  IrOperand bcopy = *b0, *b = &bcopy;
  remat_imm(b);
  bool zero = a->kind == IRO_VREG && b->kind == IRO_IMM && imm_of(b) == 0;
  // The previous instruction left the flags of a compare or ALU result of
  // this vreg with 0 (flags_v): they still hold, so the test is skipped.
  // Nothing in between changed them (setcc and movzx do not).
  if (zero && a->vreg == prev_flags_v && sz == prev_flags_sz && prev_flags_cmp) {
    flags_v = a->vreg;
    flags_sz = sz;
    flags_cmp = true;
    return;
  }
  Rm am = vrm(a->vreg);
  if (am.kind == RM_REMAT) {
    remat_into(am.reg, RAX);
    am = rm_reg(RAX);
  }
  if (b->kind == IRO_IMM && (sz == 4 || fits32(imm_of(b)))) {
    // cmp r, 0 sets the same flags for every condition as test r, r.
    if (imm_of(b) == 0 && am.kind == RM_REG)
      enc_test_rr(code, sz, am.reg, am.reg);
    else
      enc_alu_ri(code, ALU_CMP, sz, am, imm_of(b));
    if (zero) {
      flags_v = a->vreg;
      flags_sz = sz;
      flags_cmp = true;
    }
  } else if (am.kind == RM_REG) {
    if (b->kind == IRO_VREG) {
      Rm bm = vrm(b->vreg);
      if (bm.kind == RM_REG)
        enc_alu_rr(code, ALU_CMP, sz, am.reg, bm.reg);
      else if (bm.kind == RM_REMAT)
        alu_remat(ALU_CMP, sz, am.reg, b->vreg);   // cmp reg, sym@GOTPCREL(%rip)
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
    // emit_int_cmp records that the flags describe a (against 0). When the
    // result overwrites a (x = x == 0, a loop-carried flag), they describe
    // the old value, so the record must not survive.
    if (in->a.kind == IRO_VREG && in->a.vreg == v) {
      flags_v = -1;
      flags_cmp = false;
    }
    Rm d = vrm(v);
    if (d.kind == RM_REG) {
      // setcc / movzx straight into the destination register.
      enc_setcc(code, int_cc(in->cond), d.reg);
      enc_extend(code, 1, false, false, d.reg, rm_reg(d.reg));
      return;
    }
    enc_setcc(code, int_cc(in->cond), RAX);
  }
  enc_extend(code, 1, false, false, RAX, rm_reg(RAX)); // movzx eax, al
  put_gpr(v, RAX);
}

static void emit_branch(IrInst *in) {
  IrBlock *t = in->target[0], *f = in->target[1];
  if (in->op == IR_BR) {
    if (in->a.kind == IRO_VREG && in->a.vreg == prev_flags_v &&
        size_of(in->a.type) == prev_flags_sz) {
      branch_cc(CC_NE, t, f);   // the flags already reflect a
      return;
    }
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
    if (in->cond == IRC_FNE && in->b.kind == IRO_VREG && in->a.vreg == in->b.vreg) {
      emit_ucomis(in->cond, &in->a, &in->b, in->type == IRT_F64);
      branch_cc(CC_P, t, f);   // x != x: unordered
      return;
    }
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
  if ((in->cond == IRC_EQ || in->cond == IRC_NE) && in->a.kind == IRO_VREG &&
      in->a.vreg == prev_flags_v && size_of(in->type) == prev_flags_sz &&
      in->b.kind == IRO_IMM && imm_of(&in->b) == 0) {
    branch_cc(int_cc(in->cond), t, f);   // ZF already reflects a
    return;
  }
  emit_int_cmp(&in->a, &in->b, size_of(in->type));
  branch_cc(int_cc(in->cond), t, f);
}

// `t = and x, imm` followed by `cbr eq/ne t, 0`, where that branch is the only
// read of t: the branch needs only ZF, which `test x, imm` sets as the and
// would. Emits the test and the branch, and not the and, so t is never
// written (nothing else reads it). Returns false when the pattern does not
// hold, and then nothing is emitted. x must be an integer of the and's type
// with a location (a remat x is not a register or slot). A mask that fits
// no test immediate is left to the general path.
static bool emit_and_test(IrBlock *b, int k) {
  IrInst *in = &b->insts[k];
  if (k + 1 >= b->ninsts || in->op != IR_AND || !in->has_dst || in->a.kind != IRO_VREG ||
      in->b.kind != IRO_IMM || irt_is_fp(in->type) || irt_is_vec(in->type))
    return false;
  IrInst *c = &b->insts[k + 1];
  int v = in->dst, x = in->a.vreg;
  if (c->op != IR_CBR || c->a.kind != IRO_VREG || c->a.vreg != v || nuse[v] != 1 ||
      (c->cond != IRC_EQ && c->cond != IRC_NE) || c->b.kind != IRO_IMM || imm_of(&c->b) != 0 ||
      c->type != in->type || F->vregs[x].type != in->type)
    return false;
  int sz = size_of(in->type);
  Rm xm = vrm(x);
  if (xm.kind == RM_REMAT)
    return false;
  int64_t imm = imm_of(&in->b);
  uint64_t m = sz == 4 ? (uint32_t)imm : (uint64_t)imm;
  if (m <= 0xff)
    enc_test_ri(code, 1, xm, (uint32_t)m);
  else if (sz == 4)
    enc_test_ri(code, 4, xm, (uint32_t)imm);
  else if (fits32(imm))
    enc_test_ri(code, 8, xm, (uint32_t)(int32_t)imm);
  else
    return false;
  branch_cc(int_cc(c->cond), c->target[0], c->target[1]);
  return true;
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
    // An `and` of 32 bits has done it.
    if (in->bits == 32 && dst64 && s.kind == RM_REG && s.reg == t && in > cur_block->insts && in[-1].op == IR_AND &&
        in[-1].has_dst && in[-1].dst == in->a.vreg && in[-1].type == IRT_I32 && !vdead(in->a.vreg)) {
      put_gpr(v, t);
      break;
    }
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
  int64_t k;
  if (in->a.kind == IRO_VREG && remat_const(in->a.vreg, &k) && (fits32(k) || in->mem_size < 8)) {
    Mem m = addr_mem(&in->addr);
    size_t at = enc_store_imm(code, in->mem_size, m.rm, k);
    m.addend -= in->mem_size < 4 ? in->mem_size : 4;   // the constant follows the displacement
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
  IrAddr *ad = &in->addr;
  if (ad->kind == IRA_SYM && !ad->has_index && !is_local_binding(ad->sym) && fits32(ad->offset)) {
    // The GOT entry holds the address: load it into the result directly.
    size_t at = enc_load(code, 8, t, rm_rip());
    add_reloc(at, R_X86_64_REX_GOTPCRELX, ad->sym, -4);
    if (ad->offset)
      enc_lea(code, t, rm_mem(t, ad->offset));
    put_gpr(v, t);
    return;
  }
  Mem m = addr_mem(&in->addr);
  size_t at = enc_lea(code, t, m.rm);
  mem_fix(&m, at);
  put_gpr(v, t);
}

// ===========================================================================
// 6. Aggregates by value (SysV psABI 3.2.3): classification, placement,
//    block copies, partial stores and loads
// ===========================================================================

// Classification of an aggregate: MEMORY, or one class per eightbyte.
typedef struct { bool mem; int n; int cls[4]; } Cls;

static void merge_cls(int *slot, int c) {
  if (c == EC_INT)
    *slot = EC_INT;
  else if (*slot == EC_NONE || (*slot == EC_SSEUP && c == EC_SSE))
    *slot = c;
}

static void cls_walk(Type *t, int64_t base, Cls *c) {
  switch (t->kind) {
  case TY_STRUCT:
  case TY_UNION:
    for (Member *m = t->members; m && !c->mem; m = m->next) {
      if (!m->ty || m->ty->size <= 0)
        continue;
      int64_t off = base + m->offset;
      if (!m->is_bitfield && m->ty->align > 0 && off % m->ty->align != 0) {
        c->mem = true;   // unaligned field
        return;
      }
      cls_walk(m->ty, off, c);
    }
    return;
  case TY_ARRAY:
    if (!t->base || t->base->size <= 0)
      return;
    for (int64_t i = 0; i < t->array_len && !c->mem; i++)
      cls_walk(t->base, base + i * t->base->size, c);
    return;
  case TY_HALF:
  case TY_FLOAT:
  case TY_DOUBLE:
    merge_cls(&c->cls[base / 8 % 4], EC_SSE);
    return;
  case TY_VECTOR:
    merge_cls(&c->cls[base / 8 % 4], EC_SSE);
    for (int i = 8; i < t->size; i += 8)
      merge_cls(&c->cls[(base + i) / 8 % 4], EC_SSEUP);
    return;
  case TY_LDOUBLE:
    c->mem = true;     // X87 class: MEMORY for arguments and results
    return;
  default:
    merge_cls(&c->cls[base / 8 % 4], EC_INT);
    return;
  }
}

static Cls classify_agg(Type *t) {
  Cls c = {0};
  if (t->size <= 0)
    return c;          // empty: no registers, no stack
  bool wide = t->size == 32 && (opt_isa & ISA_AVX);
  if (t->size > 16 && !wide) {
    c.mem = true;
    return c;
  }
  cls_walk(t, 0, &c);
  if (wide) {        // one ymm register, or memory
    c.mem |= c.cls[0] != EC_SSE || c.cls[1] != EC_SSEUP || c.cls[2] != EC_SSEUP || c.cls[3] != EC_SSEUP;
    c.n = 1;
    c.cls[0] = EC_YMM;
  }
  if (c.mem || wide)
    return c;
  c.n = (t->size + 7) / 8;
  if (c.cls[1] == EC_SSEUP) {
    if (c.cls[0] == EC_SSE) {
      c.cls[0] = EC_VEC;
      c.n = 1;
    }
    c.cls[1] = EC_SSE;
  }
  for (int i = 0; i < c.n; i++)
    if (c.cls[i] == EC_NONE)
      c.cls[i] = EC_SSE;   // padding-only eightbyte
  return c;
}

// Whether the emitter handles an aggregate of type t. An SSE eightbyte is a
// float or a double, so it holds 4 or 8 bytes; a stack slot is at most
// 16-aligned, and a block copy needs its size to fit a 32-bit compare.
static bool agg_ok(Type *t) {
  if (t->size > (1 << 30))
    return false;
  if (target.ms_abi)
    return t->align <= 16;   // a by-pointer copy is at most 16-aligned
  Cls c = classify_agg(t);
  if (c.mem)
    return t->align <= 16 || vex;
  if (c.cls[0] == EC_YMM)
    return true;
  for (int e = 0; e < c.n; e++)
    if (c.cls[e] == EC_SSE && eight_size(t->size, e) != 4 && eight_size(t->size, e) != 8)
      return false;
  return true;
}

// Places one argument or parameter. gi / xi: next free GP and SSE register
// numbers; stk: bytes of the stack argument area used so far. Aggregates in
// MEMORY class, or those that do not fit the remaining registers, go on the
// stack as a whole, and the later arguments may still use registers.
// Whether an aggregate travels in a ymm register.
static bool in_ymm(Type *aggr) {
  if (!aggr || aggr->size != 32)
    return false;
  Cls c = classify_agg(aggr);
  return !c.mem && c.n && c.cls[0] == EC_YMM;
}

static void place_arg(PLoc *p, Type *aggr, IrType t, int *gi, int *xi, int64_t *stk) {
  bool fp = irt_is_fp(t);
  memset(p, 0, sizeof *p);
  if (aggr) {
    Cls c = classify_agg(aggr);
    p->size = aggr->size;
    if (c.n == 0 && !c.mem) {
      p->kind = PK_EMPTY;
      return;
    }
    if (!c.mem) {
      int ng = 0, ns = 0;
      for (int e = 0; e < c.n; e++) {
        if (c.cls[e] == EC_INT) ng++;
        else ns++;
      }
      if (*gi + ng <= 6 && *xi + ns <= 8) {
        p->kind = PK_REGS;
        p->ncl = c.n;
        for (int e = 0; e < c.n; e++) {
          p->cls[e] = c.cls[e];
          p->reg[e] = c.cls[e] == EC_INT ? arg_gp[(*gi)++] : (*xi)++;
        }
        return;
      }
    }
    int64_t a = aggr->align > 8 ? aggr->align : 8;
    p->kind = PK_STACK;
    p->off = align_up(*stk, a);
    *stk = p->off + align_up(aggr->size, 8);
    return;
  }
  if (fp ? *xi < 8 : *gi < 6) {
    p->kind = PK_REGS;
    p->ncl = 1;
    p->cls[0] = fp ? EC_SSE : EC_INT;
    p->reg[0] = fp ? (*xi)++ : arg_gp[(*gi)++];
    return;
  }
  p->kind = PK_STACK;
  int size = irt_is_vec(t) ? irt_size(t) : 8;
  p->off = align_up(*stk, size);
  *stk = p->off + size;
}

// Places the arguments of a call, one PLoc each in pl. Returns the size of the
// stack argument area (a multiple of 16); *nvec gets the SSE registers used.
static int64_t ms_place_call(IrInst *in, PLoc *pl);

static int64_t place_call(IrInst *in, PLoc *pl, int *nvec) {
  if (target.ms_abi) {
    *nvec = 0;
    return ms_place_call(in, pl);
  }
  int gi = (in->aggr && classify_agg(in->aggr).mem) ? 1 : 0;  // rdi: hidden result pointer
  int xi = 0;
  int64_t stk = 0;
  for (int j = 0; j < in->nargs; j++) {
    IrOperand *o = &in->args[j];
    int full = 8, *x = &xi;      // variable arguments get no ymm registers
    if (vex && in->variadic && j >= in->nfixed && (o->aggr ? in_ymm(o->aggr) : o->type == IRT_V256))
      x = &full;
    if (o->aggr)
      place_arg(&pl[j], o->aggr, IRT_I64, &gi, x, &stk);
    else
      place_arg(&pl[j], NULL, o->type, &gi, x, &stk);
  }
  *nvec = xi;
  return align_up(stk, 16);
}

// --- Microsoft x64 placement (target.ms_abi) --------------------------------
//
// Every argument takes one 8-byte slot by position: slots 0-3 are rcx, rdx,
// r8, r9 (or xmm0-xmm3 for a floating value), the others are on the stack
// above the 32-byte home area the caller always reserves. An aggregate of 1,
// 2, 4 or 8 bytes is passed as an integer of that size; any other is passed
// as a pointer to a 16-byte aligned copy that the caller makes in its
// outgoing area (PLoc.ref). Aggregate results other than 1, 2, 4 or 8 bytes
// are written through a hidden pointer in slot 0 (rcx), which the callee
// returns in rax; small ones come back in rax.

static bool ms_by_value(Type *aggr) {
  return aggr->size == 1 || aggr->size == 2 || aggr->size == 4 || aggr->size == 8;
}

// Whether an aggregate result goes through the hidden result pointer.
static bool agg_ret_mem(Type *t) {
  if (target.ms_abi)
    return !ms_by_value(t);
  return classify_agg(t).mem;
}

// Places slot s. off is the slot's offset in the outgoing area (calls); for
// parameters compute_param_locs adds the return address.
static void ms_place(PLoc *p, Type *aggr, bool fp, int s) {
  memset(p, 0, sizeof *p);
  p->dup_gp = -1;
  if (aggr) {
    p->size = aggr->size;
    p->ref = !ms_by_value(aggr);
    fp = false;
  }
  p->off = 8 * (int64_t)s;
  if (s < 4) {
    p->kind = PK_REGS;
    p->ncl = 1;
    p->cls[0] = fp ? EC_SSE : EC_INT;
    p->reg[0] = fp ? s : ms_arg_gp[s];
  } else {
    p->kind = PK_STACK;
  }
}

// Places the arguments of a call. Returns the size of the outgoing area: the
// slots (at least four), then the copies of the by-pointer aggregates.
static int64_t ms_place_call(IrInst *in, PLoc *pl) {
  int first = (in->aggr && agg_ret_mem(in->aggr)) ? 1 : 0;
  int nslots = first + in->nargs < 4 ? 4 : first + in->nargs;
  int64_t area = align_up(8 * (int64_t)nslots, 16);
  for (int j = 0; j < in->nargs; j++) {
    IrOperand *o = &in->args[j];
    bool fp = !o->aggr && irt_is_fp(o->type);
    ms_place(&pl[j], o->aggr, fp, first + j);
    if (pl[j].ref) {
      pl[j].copy = area;
      area += align_up(pl[j].size > 0 ? pl[j].size : 1, 16);
    }
    if (fp && pl[j].kind == PK_REGS && (in->variadic || in->unproto))
      pl[j].dup_gp = ms_arg_gp[first + j];
  }
  return area;
}

// Copies n bytes from [sb + sO] to [db + dO], or zeroes them when zero is set.
// db and sb are registers other than rax and rcx. The data goes through rax;
// rcx is the index of the loop used above 64 bytes (128 in a loop).

static void block_move(bool zero, int db, int64_t dO, int sb, int64_t sO, int64_t n) {
  int64_t off = 0;
  // 16 bytes at a time, but not for a small copy: its source has often just
  // been written in smaller pieces, which a wide load has to wait for.
  if (zero ? n >= 16 : n > 32) {
    if (zero)
      enc_sse(code, 0, false, 0x57, XMM_SCRATCH, rm_reg(XMM_SCRATCH));   // xorps
    int top = -1;
    int64_t n16 = n & ~(int64_t)15;
    if (n > (cur_block->loop_depth > 0 ? 128 : 64)) {
      enc_zero(code, RCX);
      bind_label(top = new_label());
    }
    do {
      Rm src = top < 0 ? rm_mem(sb, sO + off) : rm_sib(sb, RCX, 1, sO);
      Rm dst = top < 0 ? rm_mem(db, dO + off) : rm_sib(db, RCX, 1, dO);
      if (!zero)
        enc_sse(code, 0, false, 0x10, XMM_SCRATCH, src);   // movups
      enc_sse(code, 0, false, 0x11, XMM_SCRATCH, dst);
      off += 16;
    } while (top < 0 && off < n16);
    if (top >= 0) {
      enc_alu_ri(code, ALU_ADD, 8, rm_reg(RCX), 16);
      enc_alu_ri(code, ALU_CMP, 8, rm_reg(RCX), n16);
      emit_jcc_l(CC_B, top);
      off = n16;
    }
  }
  if (zero && off < n)
    enc_zero(code, RAX);
  while (off < n) {
    int64_t s = n - off >= 8 ? 8 : n - off >= 4 ? 4 : n - off >= 2 ? 2 : 1;
    if (!zero)
      enc_load(code, (int)s, RAX, rm_mem(sb, sO + off));
    enc_store(code, (int)s, rm_mem(db, dO + off), RAX);
    off += s;
  }
}

// Chunks of an n-byte (n < 8) access, low to high: 4, 2 and 1 byte pieces.
static int part_chunks(int64_t n, int64_t *co, int64_t *cs) {
  int nc = 0;
  for (int64_t k = 0; k < n;) {
    int64_t s = n - k >= 4 ? 4 : n - k >= 2 ? 2 : 1;
    co[nc] = k;
    cs[nc++] = s;
    k += s;
  }
  return nc;
}

// Stores the low n bytes (1..8) of reg at [base + off]. reg is shifted in the
// process, so it must not be needed afterwards.
static void store_part(int base, int64_t off, int reg, int64_t n) {
  for (int64_t k = 0; k < n;) {
    int64_t s = n - k >= 8 ? 8 : n - k >= 4 ? 4 : n - k >= 2 ? 2 : 1;
    enc_store(code, (int)s, rm_mem(base, off + k), reg);
    k += s;
    if (k < n)
      enc_shift_imm(code, 8, SHIFT_SHR, reg, (uint8_t)(8 * s));
  }
}

static void load_zx(int dst, int64_t s, Rm m) {
  if (s == 8)
    enc_load(code, 8, dst, m);
  else if (s == 4)
    enc_load(code, 4, dst, m);
  else
    enc_extend(code, (int)s, false, false, dst, m);
}

// Loads n bytes (1..8) from [base + off] into dst, zero-extended, reading no
// byte past the n. tmp is clobbered and must differ from dst and base.
static void load_part(int dst, int base, int64_t off, int64_t n, int tmp) {
  if (n == 8) {
    enc_load(code, 8, dst, rm_mem(base, off));
    return;
  }
  int64_t co[8], cs[8];
  int nc = part_chunks(n, co, cs);
  int last = nc - 1;
  load_zx(dst, cs[last], rm_mem(base, off + co[last]));
  // dst = chunk_j | (dst << 8*size_j), from the top chunk down.
  for (int j = last - 1; j >= 0; j--) {
    enc_shift_imm(code, 8, SHIFT_SHL, dst, (uint8_t)(8 * cs[j]));
    load_zx(tmp, cs[j], rm_mem(base, off + co[j]));
    enc_alu_rr(code, ALU_OR, 8, dst, tmp);
  }
}

// --- Parallel moves of the incoming scalar parameters -------------------------

// One move: dst <- src, each a register number or (-1) a memory operand.
typedef struct { int dst, src; Rm dm, sm; bool done; IrType t; } PMove;

static void pmove_do(PMove *m, bool fp) {
  Rm d = m->dst >= 0 ? rm_reg(m->dst) : m->dm;
  Rm s = m->src >= 0 ? rm_reg(m->src) : m->sm;
  if (irt_is_vec(m->t))
    mov_vector(m->t, d, s, XMM_SCRATCH);
  else if (fp)
    mov_xmm(d, s, XMM_SCRATCH);
  else
    mov_int(8, d, s, RAX);
}

// Performs n moves as one parallel move. A move waits while another pending
// move still reads its destination register. When every pending move waits
// (a cycle), the first one's destination is saved in a scratch register and
// the moves that read it read the scratch register instead.
static void emit_pmoves(PMove *m, int n, bool fp) {
  int tmp = fp ? XMM_SCRATCH : RAX;
  int left = n;
  while (left > 0) {
    bool progress = false;
    for (int i = 0; i < n; i++) {
      if (m[i].done)
        continue;
      bool blocked = false;
      for (int j = 0; j < n && !blocked; j++)
        if (j != i && !m[j].done && m[i].dst >= 0 && m[j].src == m[i].dst)
          blocked = true;
      if (blocked)
        continue;
      pmove_do(&m[i], fp);
      m[i].done = true;
      left--;
      progress = true;
    }
    if (progress)
      continue;
    int i = 0;
    while (m[i].done)
      i++;
    int r = m[i].dst;
    if (fp)
      enc_move(upper_in ? IRT_V256 : IRT_V128, 0x28, tmp, rm_reg(r));
    else
      enc_mov_rr(code, 8, tmp, r);
    for (int j = 0; j < n; j++)
      if (!m[j].done && m[j].src == r)
        m[j].src = tmp;
  }
}

static Rm entry_mem(int64_t off) {
  if (frame_align <= 16)
    return rm_mem(frame_base, off + entry_adj);
  enc_load(code, 8, R11, rm_mem(RSP, old_rsp_off));
  return rm_mem(R11, off + 8 * nsaved);
}

// Incoming arguments, at entry, before any other instruction. The stores of the
// hidden result pointer and of register-passed aggregates only read argument
// registers; the scalar parameters are one parallel move; stack-passed
// aggregates are copied last, as the copy uses rcx.
static void emit_entry(IrBlock *b) {
  if (sret_slot >= 0)
    enc_store(code, 8, rm_mem(frame_base, F->slots[sret_slot].offset), target.ms_abi ? RCX : RDI);
  // MS ABI: the pointer of a by-pointer aggregate that arrives in a register
  // goes to its home slot (copied last, from there, like a stack-passed one).
  for (int k = 0; k < b->ninsts; k++) {
    IrInst *in = &b->insts[k];
    if (in->op == IR_PARAM && in->aggr && ploc[in->imm].ref && ploc[in->imm].kind == PK_REGS)
      enc_store(code, 8, entry_mem(ploc[in->imm].off), ploc[in->imm].reg[0]);
  }
  for (int k = 0; k < b->ninsts; k++) {
    IrInst *in = &b->insts[k];
    if (in->op != IR_PARAM || !in->aggr || ploc[in->imm].kind != PK_REGS || ploc[in->imm].ref)
      continue;
    PLoc *p = &ploc[in->imm];
    int64_t so = F->slots[in->addr.slot].offset + in->addr.offset;
    for (int e = 0; e < p->ncl; e++) {
      int64_t ne = eight_size(p->size, e);
      if (p->cls[e] == EC_INT) {
        // store_part shifts its register: a partial eightbyte is shifted in a
        // copy, since the register may be a parameter read by the move below.
        int src = p->reg[e];
        if (ne < 8) {
          enc_mov_rr(code, 8, RAX, src);
          src = RAX;
        }
        store_part(frame_base, so + 8 * e, src, ne);
      }
      else
        enc_part(p->cls[e], ne, 0x11, p->reg[e], rm_mem(frame_base, so + 8 * e));
    }
  }

  PMove *gm = calloc(F->nparams + 1, sizeof(PMove));
  PMove *fm = calloc(F->nparams + 1, sizeof(PMove));
  int ng = 0, nf = 0;
  bool based = false;         // r11 is the base of the arguments on the stack
  Rm base = rm_mem(frame_base, entry_adj);
  for (int k = 0; k < b->ninsts; k++) {
    IrInst *in = &b->insts[k];
    if (in->op != IR_PARAM || in->aggr || vdead(in->dst))
      continue;
    PLoc *p = &ploc[in->imm];
    bool fp = irt_is_fp(F->vregs[in->dst].type);
    Rm d = vrm(in->dst);
    PMove *m = fp ? &fm[nf++] : &gm[ng++];
    m->dst = d.kind == RM_REG ? d.reg : -1;
    m->dm = d;
    m->src = p->kind == PK_REGS ? p->reg[0] : -1;
    if (p->kind == PK_STACK && !based) {
      base = entry_mem(0);
      based = true;
    }
    m->sm = rm_mem(base.reg, p->off + base.disp);
    m->done = false;
    m->t = F->vregs[in->dst].type;
  }
  emit_pmoves(gm, ng, false);
  emit_pmoves(fm, nf, true);
  free(gm);
  free(fm);

  for (int k = 0; k < b->ninsts; k++) {
    IrInst *in = &b->insts[k];
    if (in->op != IR_PARAM || !in->aggr || (ploc[in->imm].kind != PK_STACK && !ploc[in->imm].ref))
      continue;
    PLoc *p = &ploc[in->imm];
    int64_t so = F->slots[in->addr.slot].offset + in->addr.offset;
    if (p->ref) {
      enc_load(code, 8, R11, entry_mem(p->off));
      block_move(false, frame_base, so, R11, 0, p->size);
    } else {
      Rm from = entry_mem(p->off);
      block_move(false, frame_base, so, from.reg, from.disp, p->size);
    }
  }
}

// IR_RET with an aggregate: the address is in a.
static void emit_ret_aggr(IrInst *in) {
  Type *t = in->aggr;
  Cls c = classify_agg(t);
  int base = gpr_of(&in->a, R11);
  if (target.ms_abi && !agg_ret_mem(t)) {
    load_part(RAX, base, 0, t->size, RCX);
    return;
  }
  if (c.mem || target.ms_abi) {
    enc_load(code, 8, RDX, rm_mem(frame_base, F->slots[sret_slot].offset));
    block_move(false, RDX, 0, base, 0, t->size);
    enc_mov_rr(code, 8, RAX, RDX);
    return;
  }
  static const int rg[2] = {RAX, RDX};
  int gi = 0, si = 0;
  for (int e = 0; e < c.n; e++) {
    int64_t ne = eight_size(t->size, e);
    if (c.cls[e] == EC_INT)
      load_part(rg[gi++], base, 8 * e, ne, RCX);
    else
      enc_part(c.cls[e], ne, 0x10, si++, rm_mem(base, 8 * e));
  }
}

// --- Complex numbers ----------------------------------------------------------

// dst (F64) = the floats a and b, a in the low half.
static void emit_fpair(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  int x = pick_xmm(v, &in->b);
  int y = 1;
  Rm b = vrm(in->b.vreg);
  if (b.kind == RM_REG)
    y = b.reg;
  else
    enc_sse(code, PFX_F3, false, 0x10, y, b);         // movss
  mov_xmm(rm_reg(x), vrm(in->a.vreg), XMM_SCRATCH);
  enc_sse(code, 0, false, 0x14, x, rm_reg(y));        // unpcklps x, y
  put_xmm(v, x);
}

static void emit_fpart(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  Rm a = vrm(in->a.vreg);
  if (in->imm == 0) {
    mov_xmm(vrm(v), a, XMM_SCRATCH);
    return;
  }
  int x = pick_xmm(v, NULL);
  if (a.kind == RM_REG) {
    if (a.reg != x)
      enc_sse(code, 0, false, 0x28, x, a);            // movaps
    enc_sse(code, 0, false, 0xC6, x, rm_reg(x));      // shufps x, x, 0x55
    buf_u8(code, 0x55);
  } else {
    a.disp += 4;
    enc_sse(code, PFX_F3, false, 0x10, x, a);         // movss
  }
  put_xmm(v, x);
}

// The object's local function that calls the runtime function of an IR_CXMUL
// and preserves every register that may hold a vreg. r11 points to the four
// operands, which the two parts of the result replace.
static char *cxmul_thunk(IrType t) { return t == IRT_F32 ? ".Lcxmul_sc" : ".Lcxmul_dc"; }

static void emit_cxmul(IrInst *in) {
  if (vdead(in->dst))
    return;
  int size = irt_size(in->type), pfx = in->type == IRT_F32 ? PFX_F3 : PFX_F2;
  int64_t area = F->slots[cxmul_slot].offset;
  for (int i = 0; i < 4; i++) {
    Rm s = vrm(in->args[i].vreg);
    int x = XMM_SCRATCH;
    if (s.kind == RM_REG)
      x = s.reg;
    else
      enc_sse(code, pfx, false, 0x10, x, s);
    enc_sse(code, pfx, false, 0x11, x, rm_mem(frame_base, area + i * size));
  }
  enc_lea(code, R11, rm_mem(frame_base, area));
  clean_upper();
  size_t at = enc_call(code);
  obj_reloc(sec, at, R_X86_64_PLT32, obj_symbol(O, cxmul_thunk(in->type)), -4);
  int x = pick_xmm(in->dst, NULL);
  enc_sse(code, pfx, false, 0x10, x, rm_mem(frame_base, area + in->imm * size));
  put_xmm(in->dst, x);
}

static void emit_cxmul_thunk(IrType t, Obj *callee) {
  static const int sysv_gp[] = {RDI, RSI, R8, R9, R10, R11}, ms_gp[] = {R8, R9, R10, R11};
  bool ms = target.ms_abi, ref = ms && t == IRT_F64;   // result by reference
  const int *gp = ms ? ms_gp : sysv_gp;
  int ngp = ms ? 4 : 6;
  int first = 2, nxmm = ms ? 3 : 13;                   // caller-saved and allocatable
  int64_t save = ms ? 48 : 0;                          // home area and a fifth argument
  int64_t gp_at = save + 16 * nxmm;
  int64_t frame = gp_at + 8 * ngp + 8;                 // entry rsp is 8 mod 16, ngp is even
  int size = irt_size(t), pfx = t == IRT_F32 ? PFX_F3 : PFX_F2;
  WinUnwind unw;
  memset(&unw, 0, sizeof unw);

  sec = obj_section(O, ".text", SEC_PROGBITS, SECF_ALLOC | SECF_EXEC, 16);
  code = &sec->data;
  buf_align(code, 16);
  size_t start = code->len;
  enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), frame);
  win_unwind_op(&unw, WU_ALLOC, (int)(code->len - start), 0, (uint32_t)frame);
  for (int i = 0; i < ngp; i++)
    enc_store(code, 8, rm_mem(RSP, gp_at + 8 * i), gp[i]);
  for (int i = 0; i < nxmm; i++)
    enc_sse(code, 0, false, 0x11, first + i, rm_mem(RSP, save + 16 * i));   // movups
  if (ref) {
    enc_sse(code, pfx, false, 0x10, 0, rm_mem(R11, 3 * size));
    enc_sse(code, pfx, false, 0x11, 0, rm_mem(RSP, 32));
    enc_mov_rr(code, 8, RCX, R11);
  }
  for (int i = 0; i < 4 - ref; i++)
    enc_sse(code, pfx, false, 0x10, i + ref, rm_mem(R11, i * size));
  size_t at = enc_call(code);
  obj_reloc(sec, at, R_X86_64_PLT32, obj_symbol(O, obj_symbol_name(callee)), -4);
  if (!ref) {
    enc_load(code, 8, R11, rm_mem(RSP, gp_at + 8 * (ngp - 1)));   // the last of gp
    if (ms)
      enc_store(code, 8, rm_mem(R11, 0), RAX);
    else
      enc_sse(code, PFX_F2, false, 0x11, 0, rm_mem(R11, 0));   // two floats or one double
    if (!ms && t == IRT_F64)
      enc_sse(code, PFX_F2, false, 0x11, 1, rm_mem(R11, 8));
  }
  for (int i = 0; i < nxmm; i++)
    enc_sse(code, 0, false, 0x10, first + i, rm_mem(RSP, save + 16 * i));
  for (int i = 0; i < ngp; i++)
    enc_load(code, 8, gp[i], rm_mem(RSP, gp_at + 8 * i));
  enc_alu_ri(code, ALU_ADD, 8, rm_reg(RSP), frame);
  enc_ret(code);
  ObjSymbol *sym = obj_symbol(O, cxmul_thunk(t));
  obj_define(sym, sec, start, code->len - start, ST_FUNC);
  sym->bind = SB_LOCAL;
  if (ms)
    win_unwind_emit(O, sec, start, code->len, &unw, NULL);
}

// --- Copies, zeroing and calls -------------------------------------------------

// The address in o as a register and an offset: a recomputed slot address needs
// no register but the frame's.
static int base_of(IrOperand *o, int scratch, int64_t *off) {
  *off = 0;
  if (o->kind == IRO_VREG && F->vregs[o->vreg].loc.kind == IRL_REMAT && rdef[o->vreg]->op == IR_ADDR &&
      rdef[o->vreg]->addr.kind == IRA_SLOT) {
    IrAddr *ad = &rdef[o->vreg]->addr;
    *off = F->slots[ad->slot].offset + ad->offset;
    return frame_base;
  }
  return gpr_of(o, scratch);
}

static void emit_copy_zero(IrInst *in, bool is_copy) {
  if (in->imm <= 0)
    return;
  int64_t dO, sO = 0;
  int db = base_of(&in->a, RDX, &dO);
  int sb = is_copy ? base_of(&in->b, R11, &sO) : -1;
  block_move(!is_copy, db, dO, sb, sO, in->imm);
}

// Stores a call argument that is passed on the stack (scratch: rax, rcx, r11).
static void emit_stack_arg(IrOperand *o, PLoc *p) {
  if (p->ref) {
    enc_lea(code, RAX, rm_mem(RSP, p->copy));
    enc_store(code, 8, rm_mem(RSP, p->off), RAX);
  } else if (o->aggr) {
    int sb = gpr_of(o, R11);
    block_move(false, RSP, p->off, sb, 0, o->aggr->size);
  } else if (irt_is_vec(o->type)) {
    mov_vector(o->type, rm_mem(RSP, p->off), vrm(o->vreg), XMM_SCRATCH);
  } else if (irt_is_fp(o->type)) {
    Rm s = vrm(o->vreg);
    if (s.kind == RM_REG) {
      enc_sse(code, PFX_F2, false, 0x11, s.reg, rm_mem(RSP, p->off));
    } else {
      mov_int(8, rm_reg(RAX), s, -1);
      enc_store(code, 8, rm_mem(RSP, p->off), RAX);
    }
  } else {
    enc_store(code, 8, rm_mem(RSP, p->off), gpr_of(o, RAX));
  }
}

// --- Call setup -------------------------------------------------------------
//
// The register arguments (and the hidden result pointer, in rdi) are one
// parallel move. A unit is one argument: it writes the argument registers of
// its eightbytes (scalar: one; aggregate: one per eightbyte) and reads at most
// one general register, the vreg's register (scalar) or the aggregate's base.
// A unit may run once no pending unit still reads a register it writes. Only
// argument registers are written, so only a cycle among them blocks (a read
// of a register that no pending unit writes is never a conflict). On a cycle,
// one register of it is stashed in memory, and the units that read it read the
// stash instead.
//
// Why memory and not a scratch register: rax is the temporary of load_part
// (aggregate eightbytes) and r11 holds a spilled aggregate's base or an
// indirect call's target, while rcx and rdx are argument registers themselves.
// The stash slots (stash_slot) cost nothing unless a cycle occurs, and a
// function whose calls read no argument register has none.

static bool is_arg_reg(int r) {
  if (target.ms_abi)
    return r == R8 || r == R9;   // rcx and rdx are never allocated
  return r == RDI || r == RSI || r == R8 || r == R9;
}

// Index of the stash slot of argument register r (0..3); 4 holds an indirect
// call's target (see emit_call).
static int stash_index(int r) { return r == RDI ? 0 : r == RSI ? 1 : r == R8 ? 2 : 3; }
static Rm stash_rm(int idx) { return rm_mem(RSP, F->slots[stash_slot + idx].offset); }

// Registers stashed by the call being set up.
static bool stashed[16];

// Where vreg v is read by call setup: its register, unless stashed, else its
// location (spill slot).
static Rm setup_src(int v) {
  Rm m = vrm(v);
  if (m.kind == RM_REG && stashed[m.reg])
    return stash_rm(stash_index(m.reg));
  return m;
}

// The vreg of a unit: an argument (index u < nargs) or the result pointer (u == nargs).
static int unit_vreg(IrInst *in, int u) { return u == in->nargs ? in->b.vreg : in->args[u].vreg; }

// General registers a unit writes.
static int unit_dst_mask(IrInst *in, PLoc *pl, int u) {
  if (u == in->nargs)
    return 1 << (target.ms_abi ? RCX : RDI);
  int m = 0;
  for (int e = 0; e < pl[u].ncl; e++)
    if (pl[u].cls[e] == EC_INT)
      m |= 1 << pl[u].reg[e];
  return m;
}

// The general register a unit reads, or -1 (none, or stashed).
static int unit_src(IrInst *in, PLoc *pl, int u) {
  if (u < in->nargs && (in->args[u].kind == IRO_IMM || (!in->args[u].aggr && irt_is_fp(in->args[u].type))))
    return -1;
  if (u < in->nargs && pl[u].ref)
    return -1;   // the address of its copy: reads no register
  Rm m = vrm(unit_vreg(in, u));
  if (m.kind != RM_REG || stashed[m.reg])
    return -1;
  return m.reg;
}

// Emits unit u: its registers are written from sources that are read first.
static void emit_setup_unit(IrInst *in, PLoc *pl, int u) {
  if (u == in->nargs) {
    mov_int(8, rm_reg(target.ms_abi ? RCX : RDI), setup_src(in->b.vreg), -1);
    return;
  }
  IrOperand *o = &in->args[u];
  PLoc *p = &pl[u];
  if (p->ref) {
    enc_lea(code, p->reg[0], rm_mem(RSP, p->copy));
  } else if (o->aggr) {
    Rm m = vrm(o->vreg);
    int base = R11;
    if (m.kind == RM_REG && !stashed[m.reg]) {
      base = m.reg;
      // An eightbyte written below may be the base: copy it first.
      if (unit_dst_mask(in, pl, u) & (1 << base)) {
        enc_mov_rr(code, 8, R11, base);
        base = R11;
      }
    } else {
      enc_load(code, 8, R11, setup_src(o->vreg));
    }
    for (int e = 0; e < p->ncl; e++) {
      int64_t ne = eight_size(o->aggr->size, e);
      if (p->cls[e] == EC_INT)
        load_part(p->reg[e], base, 8 * e, ne, RAX);
      else
        enc_part(p->cls[e], ne, 0x10, p->reg[e], rm_mem(base, 8 * e));
    }
  } else if (irt_is_vec(o->type)) {
    mov_vector(o->type, rm_reg(p->reg[0]), vrm(o->vreg), XMM_SCRATCH);
  } else if (irt_is_fp(o->type)) {
    mov_xmm(rm_reg(p->reg[0]), vrm(o->vreg), XMM_SCRATCH);
  } else if (o->kind == IRO_IMM) {
    if (imm_of(o) == 0)
      enc_zero(code, p->reg[0]);
    else
      enc_mov_imm(code, p->reg[0], imm_of(o));
  } else {
    mov_int(8, rm_reg(p->reg[0]), setup_src(o->vreg), -1);
  }
}

static bool unit_ready(IrInst *in, PLoc *pl, const bool *pend, int n, int u) {
  int dm = unit_dst_mask(in, pl, u);
  for (int v = 0; v < n; v++) {
    if (v == u || !pend[v])
      continue;
    int s = unit_src(in, pl, v);
    if (s >= 0 && (dm & (1 << s)))
      return false;
  }
  return true;
}

// Runs the parallel move of the register arguments of a call (and of the
// result pointer when ret_mem).
static void emit_call_setup(IrInst *in, PLoc *pl, bool ret_mem) {
  int n = in->nargs + 1;
  bool *pend = calloc(n, sizeof(bool));
  int left = 0;
  for (int u = 0; u < in->nargs; u++)
    if (pl[u].kind == PK_REGS) {
      pend[u] = true;
      left++;
    }
  if (ret_mem) {
    pend[in->nargs] = true;
    left++;
  }
  while (left > 0) {
    bool progress = false;
    for (int u = 0; u < n; u++) {
      if (!pend[u] || !unit_ready(in, pl, pend, n, u))
        continue;
      emit_setup_unit(in, pl, u);
      pend[u] = false;
      left--;
      progress = true;
    }
    if (progress)
      continue;
    // A cycle: stash a register that a pending unit reads and another
    // pending unit writes. Nothing has been written since the last progress.
    int r = -1;
    for (int u = 0; u < n && r < 0; u++) {
      int s = pend[u] ? unit_src(in, pl, u) : -1;
      if (s < 0)
        continue;
      for (int v = 0; v < n; v++)
        if (v != u && pend[v] && (unit_dst_mask(in, pl, v) & (1 << s))) {
          r = s;
          break;
        }
    }
    if (r < 0)
      error("internal error: unresolved call setup in %s", F->fn->name);
    enc_store(code, 8, stash_rm(stash_index(r)), r);
    stashed[r] = true;
  }
  free(pend);
}

// True when a vreg operand of the call sits in an argument register.
static bool in_arg_reg(int v) {
  IrLoc *l = &F->vregs[v].loc;
  return l->kind == IRL_REG && is_arg_reg(l->reg);
}

// Whether the call's setup may need the stash slots: for an indirect target, or a
// cycle, which has two that read the argument register of another.
static bool call_needs_stash(IrInst *in) {
  if (!in->callee && in_arg_reg(in->a.vreg))
    return true;
  int readers = in->aggr && agg_ret_mem(in->aggr) && in_arg_reg(in->b.vreg);
  for (int j = 0; j < in->nargs; j++)
    readers += in->args[j].kind == IRO_VREG && in_arg_reg(in->args[j].vreg);
  if (readers < 2)
    return false;
  PLoc *pl = calloc(in->nargs, sizeof(PLoc));
  int nvec = 0;
  place_call(in, pl, &nvec);
  for (int j = 0; j < in->nargs; j++)
    readers -= in->args[j].kind == IRO_VREG && in_arg_reg(in->args[j].vreg) &&
               (pl[j].kind == PK_STACK ||
                (!in->args[j].aggr && pl[j].reg[0] == F->vregs[in->args[j].vreg].loc.reg));
  free(pl);
  return readers > 1;
}

static EhFunc eh;
static size_t call_end;       // where the code of the last call ends

// The upper halves of the ymm registers: while one may be in use, instructions
// in the SSE encoding are slow on many processors. As the code that is called,
// or returned to, may have such, vzeroupper comes before calls and returns,
// unless a ymm register is an argument or the result.
static bool upper;           // they may be in use here; upper_in: at the start of each block,
                             // NULL if the function never uses them

static void clean_upper(void) {
  if (!upper)
    return;
  buf_u8(code, 0xC5);
  buf_u8(code, 0xF8);
  buf_u8(code, 0x77);
  upper = false;
}

static bool is_v256(IrOperand *o) { return o->kind == IRO_VREG && F->vregs[o->vreg].type == IRT_V256; }

// Whether they may be in use after in, if they are (or not) before it.
static bool upper_after(IrInst *in, bool before) {
  switch (in->op) {
  case IR_CALL:
    return (in->has_dst && F->vregs[in->dst].type == IRT_V256) || in_ymm(in->aggr);
  case IR_CXMUL: case IR_RESUME: case IR_TLSADDR:
    return false;
  case IR_ASM:
    if (strstr(in->as->s->text, "vzero"))
      return false;
    for (int i = 0; i < in->nargs; i++)
      before |= is_v256(&in->args[i]);
    return before || strstr(in->as->s->text, "ymm");
  case IR_INSN:
    before |= in->insn->wide;
    break;
  case IR_PARAM:
    before |= in_ymm(in->aggr);
    break;
  default:
    break;
  }
  return before || (in->has_dst && F->vregs[in->dst].type == IRT_V256) || is_v256(&in->a) || is_v256(&in->b);
}

static void find_upper(void) {
  free(upper_in);
  upper_in = NULL;
  upper = false;
  bool any = false;
  for (int i = 0; vex && i < F->nblocks && !any; i++)
    for (int k = 0; k < F->blocks[i]->ninsts && !any; k++)
      any = upper_after(&F->blocks[i]->insts[k], false);
  if (!any)
    return;
  upper_in = calloc(F->nblocks + 1, sizeof(bool));
  for (bool again = true; again;) {
    again = false;
    for (int i = 0; i < F->nblocks; i++) {
      IrBlock *b = F->blocks[i];
      bool u = upper_in[i];
      for (int k = 0; k < b->ninsts; k++) {
        IrInst *in = &b->insts[k];
        u = upper_after(in, u);
        for (int t = 0; u && t < 2; t++)     // of a call, the landing pad
          if (in->target[t] && !upper_in[in->target[t]->id])
            upper_in[in->target[t]->id] = again = true;
      }
    }
  }
}

static void emit_resume(IrInst *in) {
  mov_int(8, rm_reg(target.ms_abi ? RCX : RDI), vrm(in->a.vreg), RAX);
  clean_upper();
  size_t begin = code->len;
  size_t at = enc_call(code);
  obj_reloc(sec, at, R_X86_64_PLT32, obj_symbol(O, "_Unwind_Resume"), -4);
  if (in->terminates)
    eh_no_entry(&eh);
  else
    eh_call(&eh, begin, code->len, NULL);
}

static void emit_call(IrInst *in) {
  int nargs = in->nargs;
  PLoc *pl = calloc(nargs ? nargs : 1, sizeof(PLoc));
  int nvec = 0;
  place_call(in, pl, &nvec);
  bool ret_mem = in->aggr && agg_ret_mem(in->aggr);

  // MS ABI: the copies of by-pointer aggregates (through rax and rcx).
  for (int j = 0; j < nargs; j++)
    if (pl[j].ref)
      block_move(false, RSP, pl[j].copy, gpr_of(&in->args[j], R11), 0, pl[j].size);

  // Stack arguments first: they only read their sources (through rax, rcx
  // and r11), so no argument register has been written yet.
  for (int j = 0; j < nargs; j++)
    if (pl[j].kind == PK_STACK)
      emit_stack_arg(&in->args[j], &pl[j]);

  // An indirect target in an argument register is saved before the setup
  // writes that register; it is loaded into r11 after the setup.
  memset(stashed, 0, sizeof stashed);
  bool save_target = false;
  if (!in->callee) {
    Rm m = vrm(in->a.vreg);
    int written = ret_mem ? unit_dst_mask(in, pl, nargs) : 0;
    for (int j = 0; j < nargs; j++) {
      if (pl[j].kind == PK_REGS)
        written |= unit_dst_mask(in, pl, j);
      if (target.ms_abi && pl[j].dup_gp >= 0)
        written |= 1 << pl[j].dup_gp;
    }
    save_target = m.kind == RM_REG && is_arg_reg(m.reg) && (written >> m.reg & 1);
    if (save_target)
      enc_store(code, 8, stash_rm(4), m.reg);
  }
  emit_call_setup(in, pl, ret_mem);
  // MS ABI, variadic or unprototyped callee: floating register arguments are
  // also passed in the integer register of their slot. Every unit is done,
  // so nothing reads those registers any more.
  for (int j = 0; j < nargs; j++)
    if (target.ms_abi && pl[j].dup_gp >= 0)
      enc_movq_gx(code, true, pl[j].dup_gp, pl[j].reg[0]);

  // An aggregate result is written after the call, through b. A caller-saved
  // register does not survive the call, so its value goes to a frame slot.
  Rm bm = rm_reg(RAX);
  bool saved = false;
  if (in->aggr && !ret_mem) {
    bm = vrm(in->b.vreg);
    if (bm.kind == RM_REG && !x86_callee_saved(bm.reg, false)) {
      mov_int(8, rm_mem(RSP, F->slots[call_tmp_slot].offset), bm, RAX);
      saved = true;
    }
  }

  if (in->variadic && !target.ms_abi) {
    // al = number of vector registers used
    if (nvec == 0)
      enc_zero(code, RAX);
    else
      enc_mov_imm(code, RAX, nvec);
  }
  // An indirect target is called through its own location: a register that
  // no setup or variadic write touches, its frame slot (rsp is fixed across the
  // call), or where fold_load found it. A target whose register the setup
  // writes was stashed before that and is reloaded into r11. RAX, RCX,
  // RDX and R11 are never allocated, so a target cannot sit in them.
  Rm tgt = rm_reg(R11);
  if (!in->callee) {
    if (save_target) {
      enc_load(code, 8, R11, stash_rm(4));
    } else {
      tgt = vrm(in->a.vreg);
      if (tgt.kind == RM_REG && (tgt.reg == RAX || tgt.reg == RCX || tgt.reg == RDX || tgt.reg == R11))
        error("internal error: indirect call target in scratch r%d in %s", tgt.reg, F->fn->name);
    }
  }
  for (int j = 0; j < nargs; j++)
    if (pl[j].kind == PK_REGS && (in->args[j].aggr ? in_ymm(in->args[j].aggr) : in->args[j].type == IRT_V256))
      upper = false;
  clean_upper();
  size_t begin = code->len;
  if (in->callee) {
    size_t at = enc_call(code);
    obj_reloc(sec, at, R_X86_64_PLT32, obj_symbol(O, obj_symbol_name(in->callee)), -4);
  } else {
    enc_call_rm(code, tgt);
  }
  call_end = code->len;
  if (in->terminates)
    eh_no_entry(&eh);
  else if (!in->nothrow)
    eh_call(&eh, begin, code->len, in->target[1] ? in->target[1]->pad : NULL);

  if (in->has_dst && !vdead(in->dst)) {
    if (irt_is_vec(F->vregs[in->dst].type))
      put_vec(in->dst, 0);
    else if (irt_is_fp(F->vregs[in->dst].type))
      put_xmm(in->dst, 0);
    else
      put_gpr(in->dst, RAX);
  }
  if (in->aggr && !ret_mem) {
    int base;
    if (saved) {
      enc_load(code, 8, R11, rm_mem(RSP, F->slots[call_tmp_slot].offset));
      base = R11;
    } else if (bm.kind == RM_REG) {
      base = bm.reg;
    } else {
      enc_load(code, 8, R11, bm);
      base = R11;
    }
    if (target.ms_abi) {
      store_part(base, 0, RAX, in->aggr->size);
      free(pl);
      return;
    }
    Cls c = classify_agg(in->aggr);
    static const int rg[2] = {RAX, RDX};
    int gi = 0, si = 0;
    for (int e = 0; e < c.n; e++) {
      int64_t ne = eight_size(in->aggr->size, e);
      if (c.cls[e] == EC_INT)
        store_part(base, 8 * e, rg[gi++], ne);
      else
        enc_part(c.cls[e], ne, 0x11, si++, rm_mem(base, 8 * e));
    }
  }
  free(pl);
}

// Restores the callee-saved registers and returns: the frame is dropped
// (add rsp), then the pushes are popped in reverse order.
static void emit_prologue(void);

static void emit_epilogue(void) {
  if (late_frame && !cur_block->framed) {
    enc_ret(code);
    return;
  }
  for (int i = 0; i < nsaved_xmm; i++)
    enc_sse(code, 0, false, 0x10, saved_xmm[i], rm_mem(RSP, xmm_save_off + 16 * i));   // movups
  if (frame_align > 16)
    enc_load(code, 8, RSP, rm_mem(RSP, old_rsp_off));
  else if (frame_sub == 8 && !target.ms_abi)
    enc_pop(code, RCX);           // shorter
  else if (frame_sub)
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RSP), frame_sub);
  for (int i = nsaved - 1; i >= 0; i--)
    enc_pop(code, saved_regs[i]);
  enc_ret(code);
}

// ===========================================================================
// 5b. 128-bit vectors (IRT_V128, see ir.h). SSE2 only: no SSE3 and later.
//
// Scratch: xmm0 (VS0), xmm1 (VS1) and xmm15 (XMM_SCRATCH). A spilled V128 is
// loaded into a register with movups before any packed op uses it: the
// legacy SSE forms with a memory operand need 16-byte alignment, and the leaf
// frame does not guarantee it.
// ===========================================================================

#define VS0 0
#define VS1 1

// Packed op with an immediate: prefix 0F op /ext ib (the shifts and pshufd).
static void enc_sse_ib(ByteBuf *b, int pfx, uint8_t op, int reg, Rm rm, uint8_t imm) {
  enc_sse(b, pfx, false, op, reg, rm);
  buf_u8(b, imm);
}

// Packed register-register op: pfx 0F op /r with reg = x, rm = y.
static void vop_rr(int pfx, uint8_t op, int x, int y) { enc_sse(code, pfx, false, op, x, rm_reg(y)); }

// Copies a vector of type t (movaps reg,reg; movups otherwise).
static void mov_vector(IrType t, Rm d, Rm s, int scratch) {
  if (d.kind == RM_REG && s.kind == RM_REG && d.reg == s.reg)
    return;
  if (d.kind == RM_REG) {
    enc_move(t, s.kind == RM_REG ? 0x28 : 0x10, d.reg, s);
  } else {
    if (s.kind != RM_REG)
      enc_move(t, 0x10, scratch, s);
    enc_move(t, 0x11, s.kind == RM_REG ? s.reg : scratch, d);
  }
}

static void mov_vec(Rm d, Rm s, int scratch) { mov_vector(IRT_V128, d, s, scratch); }

// Register holding vector vreg v: its own, or `scratch` after a load.
static int vec_src(int v, int scratch) {
  Rm m = vrm(v);
  if (m.kind == RM_REG)
    return m.reg;
  enc_move(F->vregs[v].type, 0x10, scratch, m);
  return scratch;
}

// Stores register x into vector vreg v (no-op for dead vregs).
static void put_vec(int v, int x) {
  if (vdead(v))
    return;
  mov_vector(F->vregs[v].type, vrm(v), rm_reg(x), XMM_SCRATCH);
}

// I32 lanes: a * b mod 2^32 without pmulld. pmuludq multiplies the low dwords
// of each qword (lanes 0 and 2); the same on the shifted operands gives lanes
// 1 and 3. Then the low dwords are gathered back in lane order.
static void vec_mul32(IrInst *in, int v) {
  mov_vec(rm_reg(VS0), vrm(in->a.vreg), VS0);
  mov_vec(rm_reg(VS1), vrm(in->b.vreg), VS1);
  mov_vec(rm_reg(XMM_SCRATCH), rm_reg(VS0), VS0);
  vop_rr(PFX_66, 0xF4, XMM_SCRATCH, VS1);                  // pmuludq: t1 = a0b0, a2b2
  enc_sse_ib(code, PFX_66, 0x73, 2, rm_reg(VS0), 32);      // psrlq a, 32
  enc_sse_ib(code, PFX_66, 0x73, 2, rm_reg(VS1), 32);      // psrlq b, 32
  vop_rr(PFX_66, 0xF4, VS0, VS1);                          // pmuludq: t2 = a1b1, a3b3
  enc_sse_ib(code, PFX_66, 0x70, XMM_SCRATCH, rm_reg(XMM_SCRATCH), 0x08); // pshufd t1 -> d0 d2 d0 d0
  enc_sse_ib(code, PFX_66, 0x70, VS0, rm_reg(VS0), 0x08);                 // pshufd t2 -> d0 d2 d0 d0
  vop_rr(PFX_66, 0x62, XMM_SCRATCH, VS0);                  // punpckldq: d0 t2_0 d1 t2_1
  put_vec(v, XMM_SCRATCH);
}

// I64 arithmetic shift right by an immediate, without psraq (SSE2 has none).
// The sign of each qword is copied into a mask (psrad, then pshufd to the high
// dword of each qword), shifted to the top c bits, and or-ed into the logical
// shift. A count of 0 shifts the mask out (psllq 64 clears it).
static void vec_sar64(IrInst *in, int v) {
  int c = (int)in->b.imm;
  mov_vec(rm_reg(VS1), vrm(in->a.vreg), VS1);
  mov_vec(rm_reg(VS0), rm_reg(VS1), VS0);
  enc_sse_ib(code, PFX_66, 0x72, 4, rm_reg(VS0), 31);      // psrad 31: dword sign masks
  enc_sse_ib(code, PFX_66, 0x70, VS0, rm_reg(VS0), 0xF5);  // pshufd 1,1,3,3: qword sign masks
  enc_sse_ib(code, PFX_66, 0x73, 6, rm_reg(VS0), (uint8_t)(64 - c)); // psllq 64-c
  enc_sse_ib(code, PFX_66, 0x73, 2, rm_reg(VS1), (uint8_t)c);        // psrlq c
  vop_rr(PFX_66, 0xEB, VS1, VS0);                          // por
  put_vec(v, VS1);
}

static void emit_vbin(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  IrType L = in->lane;
  if (in->vop == IR_MUL) {
    vec_mul32(in, v);
    return;
  }
  if (in->vop == IR_SAR && L == IRT_I64) {
    vec_sar64(in, v);
    return;
  }
  if (in->vop == IR_SITOF) {
    // I32 lanes -> F32 lanes (cvtdq2ps). SSE2 has no I64 -> F64 form; the
    // vectorizer does not produce one for x86_64.
    if (L != IRT_F32)
      error("internal error: vector I64 -> F64 conversion in x86_64 emitter (%s)", F->fn->name);
    // A spilled a is loaded with movups first: legacy SSE memory operands
    // must be 16-byte aligned.
    int x = pick_xmm(v, NULL);
    mov_vec(rm_reg(VS0), vrm(in->a.vreg), XMM_SCRATCH);
    enc_sse(code, 0, false, 0x5B, x, rm_reg(VS0));        // cvtdq2ps x, a
    put_vec(v, x);
    return;
  }
  if (in->vop == IR_SEXT || in->vop == IR_ZEXT) {
    // Two I32 lanes (low or high half) to I64 lanes: interleave with their
    // sign masks (psrad 31) or with zero (punpckldq / punpckhdq).
    int x = pick_xmm(v, NULL);
    mov_vec(rm_reg(x), vrm(in->a.vreg), XMM_SCRATCH);
    if (in->vop == IR_SEXT) {
      enc_sse(code, 0, false, 0x28, VS1, rm_reg(x));        // movaps xmm1, x
      enc_sse_ib(code, PFX_66, 0x72, 4, rm_reg(VS1), 31);   // psrad xmm1, 31
    } else {
      vop_rr(PFX_66, 0xEF, VS1, VS1);                       // pxor xmm1, xmm1
    }
    vop_rr(PFX_66, in->imm ? 0x6A : 0x62, x, VS1);          // punpckh/ldq x, xmm1
    put_vec(v, x);
    return;
  }
  if (in->vop == IR_SHL || in->vop == IR_SHR || in->vop == IR_SAR) {
    // Immediate count, in place: group 0F 72 for dwords, 0F 73 for qwords.
    int x = pick_xmm(v, NULL);
    mov_vec(rm_reg(x), vrm(in->a.vreg), XMM_SCRATCH);
    uint8_t grp = L == IRT_I32 ? 0x72 : 0x73;
    int ext = in->vop == IR_SHL ? 6 : in->vop == IR_SHR ? 2 : 4; // psll / psrl / psra
    enc_sse_ib(code, PFX_66, grp, ext, rm_reg(x), (uint8_t)in->b.imm);
    put_vec(v, x);
    return;
  }
  // Two-operand forms. x is the destination register unless it is b's, in
  // which case scratch is used (or, for a commutative operation, the
  // operands swap). a is copied to x first, then b is read.
  IrOperand a = in->a, b = in->b;
  bool comm = in->vop == IR_ADD || in->vop == IR_AND || in->vop == IR_OR ||
              in->vop == IR_XOR || in->vop == IR_FADD || in->vop == IR_FMUL;
  if (comm && vrm(v).kind == RM_REG && vrm(b.vreg).kind == RM_REG &&
      vrm(b.vreg).reg == vrm(v).reg) {
    IrOperand t = a;
    a = b;
    b = t;
  }
  int x = pick_xmm(v, vex ? NULL : &b), from = x;
  if (vex)
    from = vec_src(a.vreg, XMM_SCRATCH);
  else
    mov_vec(rm_reg(x), vrm(a.vreg), XMM_SCRATCH);
  int y = vec_src(b.vreg, VS1);
  uint8_t op;
  int pfx = 0x66;
  switch (in->vop) {
  case IR_ADD: op = L == IRT_I32 ? 0xFE : 0xD4; break;  // paddd / paddq
  case IR_SUB: op = L == IRT_I32 ? 0xFA : 0xFB; break;  // psubd / psubq
  case IR_AND: op = 0xDB; break;                        // pand
  case IR_OR: op = 0xEB; break;                         // por
  case IR_XOR: op = 0xEF; break;                        // pxor
  case IR_FADD: op = 0x58; pfx = L == IRT_F64 ? 0x66 : 0; break; // addps / addpd
  case IR_FMUL: op = 0x59; pfx = L == IRT_F64 ? 0x66 : 0; break; // mulps / mulpd
  case IR_FSUB: op = 0x5C; pfx = L == IRT_F64 ? 0x66 : 0; break; // subps / subpd
  case IR_FDIV: op = 0x5E; pfx = L == IRT_F64 ? 0x66 : 0; break; // divps / divpd
  default: return; // rejected by ir_verify
  }
  if (vex)
    enc_vex(code, pfx, 1, false, false, op, from, x, rm_reg(y));
  else
    vop_rr(pfx, op, x, y);
  put_vec(v, x);
}

static void emit_vsplat(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  IrType L = in->lane;
  int x = pick_xmm(v, NULL);
  if (L == IRT_I32 || L == IRT_I64) {
    bool w = L == IRT_I64;
    if (in->a.kind == IRO_IMM) {
      int64_t k = w ? in->a.imm : (int64_t)(int32_t)in->a.imm;
      enc_mov_imm(code, RAX, k);
      enc_movq_xg(code, w, x, RAX);                       // movd / movq x, rax
    } else {
      enc_sse(code, PFX_66, w, 0x6E, x, vrm(in->a.vreg)); // movd / movq x, r/m
    }
    if (L == IRT_I32)
      enc_sse_ib(code, PFX_66, 0x70, x, rm_reg(x), 0);    // pshufd $0
    else
      vop_rr(PFX_66, 0x6C, x, x);                         // punpcklqdq x, x
  } else {
    Rm s = vrm(in->a.vreg);
    if (s.kind == RM_REG) {
      if (s.reg != x)
        enc_sse(code, 0, false, 0x28, x, rm_reg(s.reg));  // movaps
    } else {
      enc_sse(code, L == IRT_F32 ? PFX_F3 : PFX_F2, false, 0x10, x, s); // movss / movsd
    }
    if (L == IRT_F32)
      enc_sse_ib(code, 0, 0xC6, x, rm_reg(x), 0);         // shufps $0
    else
      enc_sse(code, 0, false, 0x16, x, rm_reg(x));        // movlhps x, x
  }
  put_vec(v, x);
}

static void emit_vextract(IrInst *in) {
  int v = in->dst;
  if (vdead(v))
    return;
  IrType L = in->lane;
  int k = (int)in->imm;
  int s = vec_src(in->a.vreg, VS0);
  if (L == IRT_I32 || L == IRT_I64) {
    int src = s;
    if (L == IRT_I32 && k != 0) {
      enc_sse_ib(code, PFX_66, 0x70, VS1, rm_reg(s), (uint8_t)(k * 0x55)); // pshufd: lane k to all
      src = VS1;
    } else if (L == IRT_I64 && k != 0) {
      enc_sse_ib(code, PFX_66, 0x70, VS1, rm_reg(s), 0xEE);                // pshufd: qword 1 to both
      src = VS1;
    }
    int r = pick_gpr(v, NULL);
    enc_movq_gx(code, L == IRT_I64, r, src);             // movd / movq r, x
    put_gpr(v, r);
  } else {
    int x = pick_xmm(v, NULL);
    if (k == 0) {
      if (x != s)
        enc_sse(code, 0, false, 0x28, x, rm_reg(s));    // movaps
    } else if (L == IRT_F32) {
      enc_sse_ib(code, PFX_66, 0x70, x, rm_reg(s), (uint8_t)(k * 0x55)); // pshufd: lane k to all
    } else {
      enc_sse(code, 0, false, 0x12, x, rm_reg(s));      // movhlps x, s: lane 1 down
    }
    put_xmm(v, x);
  }
}

static void emit_vload(IrInst *in) {
  int v = in->dst;
  int x = pick_xmm(v, NULL);                             // scratch when dead
  Mem m = addr_mem(&in->addr);
  size_t at = enc_move(in->type, 0x10, x, m.rm);         // movups x, [addr]
  mem_fix(&m, at);
  put_vec(v, x);
}

static void emit_vstore(IrInst *in) {
  int s = vec_src(in->a.vreg, XMM_SCRATCH);
  Mem m = addr_mem(&in->addr);
  size_t at = enc_move(in->type, 0x11, s, m.rm);         // movups [addr], s
  mem_fix(&m, at);
}

// ===========================================================================
// 5c. Instructions with a text (IR_INSN)
// ===========================================================================

#define INSN_XMM(n) ((n) ? (n) - 1 : XMM_SCRATCH)
static const int insn_gpr[4] = {RAX, RDX, R11, RCX};   // rcx: of a memory operand's address

// The register that the instruction writes: that of dst, if no operand is in it
// that is still needed then.
static int insn_result(IrInst *in) {
  Insn *s = in->insn;
  bool fp = s->s.ops[0].cls == AC_FP;
  int scratch = fp ? INSN_XMM(0) : insn_gpr[0];
  Rm d = vrm(in->dst);
  if (d.kind != RM_REG)
    return scratch;
  int tie = s->tied && in->nargs && in->args[0].kind == IRO_VREG ? in->args[0].vreg : -1;
  for (int j = 0; s->early && j < in->nargs; j++) {
    IrOperand *o = &in->args[j];
    if ((j == 0 && s->tied) || o->kind != IRO_VREG || o->vreg == tie || irt_is_fp(o->type) != fp)
      continue;
    Rm m = vrm(o->vreg);
    if (m.kind == RM_REG && m.reg == d.reg)
      return scratch;
  }
  if (s->early && !fp && in->insn_mem) {
    Rm m = in->addr.kind == IRA_VREG ? vrm(in->addr.vreg) : rm_reg(-1);
    if ((m.kind == RM_REG && m.reg == d.reg) || (in->addr.has_index && vrm(in->addr.index).kind == RM_REG && vrm(in->addr.index).reg == d.reg))
      return scratch;
  }
  return d.reg;
}

// Whether the last operand, which has no register, can be read from its spill slot.
static bool insn_spilled_mem(IrInst *in) {
  Insn *s = in->insn;
  IrOperand *o = &in->args[in->nargs - 1];
  if (s->kind != INSN_PURE || !s->mem_size || in->insn_mem || !in->nargs || (s->tied && in->nargs == 1) ||
      strpbrk(s->s.text, ";\n") || o->kind != IRO_VREG)
    return false;
  return irt_is_vec(o->type) && vrm(o->vreg).kind == RM_MEM;
}

// Whether the scratch register of the result can be that of an argument, too.
static bool insn_shares(Insn *s) { return vex && !s->tied && !s->early; }

// Whether the scratch registers suffice.
static bool insn_ok(IrInst *in) {
  if (in->has_dst && vdead(in->dst))
    return true;
  int nfp = 0, nint = 0;
  if (in->has_dst) {
    int r = insn_result(in);
    if (in->insn->s.ops[0].cls == AC_FP)
      nfp += r == INSN_XMM(0) && !insn_shares(in->insn);
    else
      nint += r == insn_gpr[0];
  }
  for (int j = in->insn->tied; j < in->nargs - insn_spilled_mem(in); j++) {
    IrOperand *o = &in->args[j];
    bool own = o->kind == IRO_VREG && vrm(o->vreg).kind == RM_REG;
    if (irt_is_fp(o->type))
      nfp += !own;
    else
      nint += !own;
  }
  return nfp <= 3 && nint <= 3;
}

// The instruction with operand number n in memory: the form with registers, whose
// ModRM byte is made anew.
static void insn_emit_mem(Insn *s, int *reg, int n, Mem m, Token *tok) {
  size_t start = code->len;
  reg[n] = 0;
  insn_emit(O, sec, s, reg, tok);
  uint8_t buf[16];
  int len = (int)(code->len - start), i = 0, pfx = 0, rex = 0, nopc = 1;
  if (len > 15)
    error_tok(tok, "internal error: an instruction with {m} that is too long");
  memcpy(buf, code->data + start, len);
  buf[len] = 0;
  code->len = start;
  bool is_vex = buf[0] == 0xC5 || buf[0] == 0xC4;
  while (buf[i] == 0x66 || buf[i] == 0xF2 || buf[i] == 0xF3)
    pfx = buf[i++];
  if ((buf[i] & 0xF0) == 0x40)
    rex = buf[i++];
  uint8_t map = 1, last = 0;   // of VEX
  if (is_vex) {
    rex = ~buf[1] >> 5 & 4;    // R; and as in REX, X and B, which have to be 0
    if (buf[0] == 0xC4) {
      rex |= ~buf[1] >> 5 & 3;
      map = buf[1] & 31;
    }
    last = buf[buf[0] == 0xC4 ? 2 : 1] & (buf[0] == 0xC4 ? 0xff : 0x7f);
    i = buf[0] == 0xC4 ? 3 : 2;
  }
  int opc = i;
  if (!is_vex && buf[i] == 0x0F)
    nopc = buf[i + 1] == 0x38 || buf[i + 1] == 0x3A ? 3 : 2;
  i += nopc;
  int modrm = buf[i++];
  if ((nopc == 1 && !is_vex) || modrm >> 6 != 3 || modrm & 7 || rex & 3)
    error_tok(tok, "the last operand of '%s' cannot be in memory", s->s.text);
  int r = (modrm >> 3 & 7) | (rex << 1 & 8);
  size_t at;
  if (is_vex)
    at = enc_vex(code, (int[]){0, PFX_66, PFX_F3, PFX_F2}[last & 3], map, last >> 7, last >> 2 & 1, buf[opc],
                 ~last >> 3 & 15, r, m.rm);
  else
    at = e_insn(code, pfx, rex >> 3 & 1, false, &buf[opc], nopc, r, m.rm);
  m.addend -= len - i;
  mem_fix(&m, at);
  buf_write(code, &buf[i], len - i);
}

static void emit_insn(IrInst *in) {
  Insn *s = in->insn;
  if (in->has_dst && vdead(in->dst))
    return;
  int reg[INSN_MAXOPS] = {0}, nx = 0, ng = 0, memop = -1;
  Mem mem = {0};
  if (in->has_dst) {
    reg[0] = insn_result(in);
    if (s->s.ops[0].cls == AC_FP)
      nx = reg[0] == INSN_XMM(0) && !insn_shares(s);
    else
      ng = reg[0] == insn_gpr[0];
  }
  bool spilled = in->nargs && insn_spilled_mem(in);
  if (in->insn_mem && s->kind == INSN_PURE) {
    memop = s->arg[s->nargs - 1];
    mem = addr_mem(&in->addr);
  } else if (spilled) {
    memop = s->arg[s->nargs - 1];
    mem.rm = vrm(in->args[in->nargs - 1].vreg);
  }
  int j = 0;
  for (int k = 0; k < s->nargs; k++) {
    int n = s->arg[k];
    if (n == memop)
      continue;
    if (s->s.ops[n].kind == AO_MEM) {
      IrOperand p = {.kind = IRO_VREG, .type = IRT_I64, .vreg = in->addr.vreg};
      reg[n] = gpr_of(&p, RCX);
      continue;
    }
    IrOperand *o = &in->args[j++];
    bool tied = s->tied && j == 1;
    if (!irt_is_fp(o->type)) {
      if (!tied) {
        bool own = o->kind == IRO_VREG && vrm(o->vreg).kind == RM_REG;
        reg[n] = own ? vrm(o->vreg).reg : gpr_of(o, insn_gpr[ng++]);
        continue;
      }
      reg[n] = reg[0];
      if (o->kind == IRO_IMM)
        enc_mov_imm(code, reg[0], imm_of(o));
      else
        mov_int(8, rm_reg(reg[0]), vrm(o->vreg), -1);
      continue;
    }
    Rm m = vrm(o->vreg);
    if (!tied && m.kind == RM_REG) {
      reg[n] = m.reg;
      continue;
    }
    reg[n] = tied ? reg[0] : INSN_XMM(nx);
    nx += !tied;
    if (irt_is_vec(o->type))
      mov_vector(o->type, rm_reg(reg[n]), m, XMM_SCRATCH);
    else
      mov_xmm(rm_reg(reg[n]), m, XMM_SCRATCH);
  }
  if (memop >= 0)
    insn_emit_mem(s, reg, memop, mem, in->tok);
  else
    insn_emit(O, sec, s, reg, in->tok);
  if (!in->has_dst)
    return;
  if (irt_is_vec(in->type))
    put_vec(in->dst, reg[0]);
  else if (irt_is_fp(in->type))
    put_xmm(in->dst, reg[0]);
  else
    put_gpr(in->dst, reg[0]);
}

// True when every machine instruction emit_store emits for `in` leaves the
// flags alone. The value must be a vreg: an immediate may be materialized
// with xor (enc_zero), and gpr_of's enc_mov_imm is a mov, but the restriction
// is kept regardless. A large IRA_VREG offset is folded into the base with an
// add (addr_mem), which writes the flags. Everything else in emit_store and
// addr_mem is a mov, lea or sse move; spilled operands are loaded with movs.
static bool store_keeps_flags(IrInst *in) {
  if (in->a.kind != IRO_VREG)
    return false;
  if (in->addr.kind == IRA_VREG && !fits32(in->addr.offset))
    return false;
  return true;
}

// --- Atomic operations (see ir.h) --------------------------------------------
//
// The address comes first: addr_mem uses rcx, rdx and r11, and leaves rax and
// r11 free. All of them are sequentially consistent: a locked instruction (xchg
// is one) is a full barrier, and a load needs nothing.

// An instruction with the memory operand m, before nimm bytes of an immediate.
// op has one byte, or two (0F xx). reg: the register, or a part of the opcode.
static void enc_atomic(bool lock, int op, int sz, bool is_reg, int reg, Mem m, int nimm) {
  uint8_t opc[2] = {0x0F, (uint8_t)op};
  bool two = op > 0xFF;
  if (lock)
    buf_u8(code, 0xF0);
  size_t at = e_insn(code, sz == 2 ? PFX_66 : 0, sz == 8, sz == 1 && is_reg && is8hi(reg), two ? opc : opc + 1,
                     two + 1, reg, m.rm);
  m.addend -= nimm;
  mem_fix(&m, at);
}

// op [m], imm for the ALU operation op.
static void enc_atomic_ri(bool lock, int op, int sz, Mem m, int64_t k) {
  bool small = k >= -128 && k <= 127;
  int n = small || sz == 1 ? 1 : sz == 2 ? 2 : 4;
  enc_atomic(lock, sz == 1 ? 0x80 : small ? 0x83 : 0x81, sz, false, op, m, n);
  for (int i = 0; i < n; i++)
    buf_u8(code, (uint8_t)(k >> (8 * i)));
}

// k as the value of sz bytes, extended.
static int64_t ext_imm(int64_t k, int sz, bool sign) {
  int s = 64 - 8 * sz;
  return sign ? (int64_t)((uint64_t)k << s) >> s : (int64_t)((uint64_t)k << s >> s);
}

static void atomic_val(IrOperand *o, int sz, int r) {
  int64_t k = o->kind == IRO_IMM ? ext_imm(o->imm, sz, sz == 8) : 1;
  if (k == 0)
    enc_zero(code, r);
  else if (o->kind == IRO_IMM)
    enc_mov_imm(code, r, k);
  else
    mov_int(8, rm_reg(r), vrm(o->vreg), -1);
}

// Where to compute the old value: the register of dst, if m does not use it.
static int atomic_reg(IrInst *in, Mem *m) {
  Rm d = vrm(in->dst);
  bool used = d.kind != RM_REG || (m->rm.kind == RM_MEM && (m->rm.reg == d.reg || m->rm.index == d.reg));
  return used ? RAX : d.reg;
}

static void atomic_result(IrInst *in, int t) {
  if (in->mem_size < 4) {
    int d = atomic_reg(in, &(Mem){.rm = rm_rip()});
    enc_extend(code, in->mem_size, in->mem_signed, false, d, rm_reg(t));
    t = d;
  }
  put_gpr(in->dst, t);
}

static void emit_rmw(IrInst *in, bool res) {
  static const int alu[] = {[IR_ADD] = ALU_ADD, [IR_SUB] = ALU_SUB, [IR_AND] = ALU_AND,
                            [IR_OR] = ALU_OR, [IR_XOR] = ALU_XOR, [IR_NOT] = ALU_AND};
  int sz = in->mem_size, op = alu[in->vop];
  Mem m = addr_mem(&in->addr);
  IrOperand a = in->a;
  remat_imm(&a);
  if (a.kind == IRO_IMM) {
    if (op == ALU_SUB) {
      op = ALU_ADD;
      a.imm = (int64_t)-(uint64_t)a.imm;
    }
    a.imm = ext_imm(a.imm, sz, true);
  }
  bool imm = a.kind == IRO_IMM && fits32(a.imm);
  if (!res && in->vop != IR_NOT) {
    if (imm && op == ALU_ADD && (a.imm == 1 || a.imm == -1))
      enc_atomic(true, sz == 1 ? 0xFE : 0xFF, sz, false, a.imm < 0, m, 0);   // inc, dec
    else if (imm && op == ALU_ADD && a.imm == 128)
      enc_atomic_ri(true, ALU_SUB, sz, m, -128);
    else if (imm)
      enc_atomic_ri(true, op, sz, m, a.imm);
    else
      enc_atomic(true, op << 3 | (sz > 1), sz, true, gpr_of(&a, RAX), m, 0);
    return;
  }
  if (op == ALU_ADD || op == ALU_SUB) {
    int t = atomic_reg(in, &m);
    atomic_val(&a, sz, t);
    if (op == ALU_SUB)
      enc_grp3(code, sz == 8 ? 8 : 4, GRP3_NEG, t);
    enc_atomic(true, sz == 1 ? 0x0FC0 : 0x0FC1, sz, true, t, m, 0);          // xadd
    atomic_result(in, t);
    return;
  }
  int loop = new_label(), w = sz == 8 ? 8 : 4;
  mem_fix(&m, sz < 4 ? enc_extend(code, sz, false, false, RAX, m.rm) : enc_load(code, sz, RAX, m.rm));
  bind_label(loop);
  if (imm) {
    enc_mov_rr(code, w, R11, RAX);
    enc_alu_ri(code, op, w, rm_reg(R11), a.imm);
  } else {
    atomic_val(&a, sz, R11);
    enc_alu_rr(code, op, w, R11, RAX);
  }
  if (in->vop == IR_NOT)
    enc_grp3(code, w, GRP3_NOT, R11);
  enc_atomic(true, sz == 1 ? 0x0FB0 : 0x0FB1, sz, true, R11, m, 0);          // cmpxchg
  emit_jcc_l(CC_NE, loop);
  if (res)
    atomic_result(in, RAX);
}

// res: whether to write dst.
static void emit_atomic(IrInst *in, bool res) {
  int sz = in->mem_size;
  res = res && in->has_dst && !vdead(in->dst);
  if (in->op == IR_FENCE) {
    buf_u8(code, 0x0F);                                                      // mfence
    buf_u8(code, 0xAE);
    buf_u8(code, 0xF0);
    return;
  }
  if (in->op == IR_RMW) {
    emit_rmw(in, res);
    return;
  }
  if (in->op == IR_ALOAD && res) {
    emit_load(in);
    return;
  }
  Mem m = addr_mem(&in->addr);
  if (in->op == IR_ALOAD) {
    mem_fix(&m, sz < 4 ? enc_extend(code, sz, false, false, RAX, m.rm) : enc_load(code, sz, RAX, m.rm));
  } else if (in->op == IR_CAS) {
    int r = gpr_of(&in->b, R11);
    atomic_val(&in->a, sz, RAX);
    enc_atomic(true, sz == 1 ? 0x0FB0 : 0x0FB1, sz, true, r, m, 0);          // cmpxchg
    if (res)
      put_gpr(in->dst, RAX);     // extended, as a was
  } else {
    int t = res ? atomic_reg(in, &m) : RAX;
    atomic_val(&in->a, sz, t);
    enc_atomic(false, sz == 1 ? 0x86 : 0x87, sz, true, t, m, 0);             // xchg
    if (res)
      atomic_result(in, t);
  }
}

// The condition cc as a value.
static void put_cc(int v, int cc) {
  Rm d = vrm(v);
  int r = d.kind == RM_REG ? d.reg : RAX;
  enc_setcc(code, cc, r);
  enc_extend(code, 1, false, false, r, rm_reg(r));
  put_gpr(v, r);
}

static bool same_operand(IrOperand *a, IrOperand *b) {
  return a->kind == b->kind && (a->kind == IRO_VREG ? a->vreg == b->vreg : a->imm == b->imm);
}

// Whether n computes from the old value the new one that the IR_RMW in stored.
static bool makes_new(IrInst *in, IrInst *n) {
  IrOperand a = in->a, b = n->b;
  if (in->vop == IR_NOT || in->mem_size < 4 || nuse[in->dst] != 1 || n->a.kind != IRO_VREG || n->a.vreg != in->dst)
    return false;
  remat_imm(&a);
  remat_imm(&b);
  if (a.kind == IRO_IMM && b.kind == IRO_IMM && (in->vop == IR_ADD || in->vop == IR_SUB) &&
      (n->op == IR_ADD || n->op == IR_SUB))
    return ext_imm(a.imm, in->mem_size, true) ==
           ext_imm(n->op == in->vop ? b.imm : (int64_t)-(uint64_t)b.imm, in->mem_size, true);
  return n->op == in->vop && same_operand(&a, &b);
}

// An atomic operation whose flags answer the compare or branch after it: whether a
// compare-exchange stored, whether the new value is 0, or the compare of a load.
// Emits them all and returns how many instructions that are, or 0.
static int emit_atomic_test(IrBlock *b, int k) {
  IrInst *in = &b->insts[k], *c = in + 1;
  if (k + 1 >= b->ninsts || !ir_is_atomic(in) || !in->has_dst || irt_is_fp(in->type))
    return 0;
  bool made = in->op == IR_RMW && k + 2 < b->ninsts && c->has_dst && nuse[c->dst] == 1 && makes_new(in, c);
  c += made;
  if ((c->op != IR_CMP && c->op != IR_CBR && c->op != IR_BR) || c->a.kind != IRO_VREG)
    return 0;
  int v = made ? c[-1].dst : in->dst, sz = in->mem_size;
  IrCond cond = c->op == IR_BR ? IRC_NE : c->cond;
  bool eq = cond == IRC_EQ || cond == IRC_NE;
  IrOperand x = c->a, y = c->op == IR_BR ? ir_imm_op(0, in->type) : c->b, a = in->a;
  if (eq && y.kind == IRO_VREG && y.vreg == v) {
    y = x;
    x = c->b;
  }
  if (x.vreg != v || (y.kind == IRO_VREG && y.vreg == v))
    return 0;
  if (in->op == IR_CAS) {
    if (!eq || !same_operand(&y, &a))
      return 0;
    emit_atomic(in, nuse[v] > 1);
  } else {
    if (nuse[v] != 1)
      return 0;
    bool sign = sz >= 4 || in->mem_signed;
    remat_imm(&y);
    if (made) {
      if (!eq || y.kind != IRO_IMM || y.imm != 0)
        return 0;
      emit_atomic(in, false);
    } else if (in->op == IR_RMW && eq && (in->vop == IR_ADD || in->vop == IR_SUB)) {
      remat_imm(&a);
      int64_t zero = a.kind != IRO_IMM ? 0 : ext_imm(in->vop == IR_SUB ? a.imm : (int64_t)-(uint64_t)a.imm, sz, sign);
      if (y.kind == IRO_IMM ? a.kind != IRO_IMM || y.imm != zero
                            : sz < 4 || in->vop != IR_SUB || !same_operand(&y, &a))
        return 0;
      emit_atomic(in, false);
    } else if (in->op == IR_ALOAD && y.kind == IRO_IMM && fits32(y.imm) &&
               (sz >= 4 || (eq && y.imm == ext_imm(y.imm, sz, sign)))) {
      enc_atomic_ri(false, ALU_CMP, sz, addr_mem(&in->addr), ext_imm(y.imm, sz, true));
    } else {
      return 0;
    }
  }
  flags_v = -1;
  flags_cmp = false;
  if (c->op != IR_CMP)
    branch_cc(int_cc(cond), c->target[0], c->target[1]);
  else if (!vdead(c->dst))
    put_cc(c->dst, int_cc(cond));
  return made + 2;
}

// The general dynamic model, as codegen_x86_64.c has it: a linker recognizes the
// 16 bytes, prefixes included, and replaces them in a program.
static void emit_tlsaddr(IrInst *in) {
  static const uint8_t lea[] = {0x66, 0x48, 0x8D, 0x3D}, call[] = {0x66, 0x66, 0x48, 0xE8};
  clean_upper();
  buf_write(code, lea, 4);
  buf_u32(code, 0);
  add_reloc(code->len - 4, R_X86_64_TLSGD, in->addr.sym, -4);
  buf_write(code, call, 4);
  buf_u32(code, 0);
  obj_reloc(sec, code->len - 4, R_X86_64_PLT32, obj_symbol(O, "__tls_get_addr"), -4);
  put_gpr(in->dst, RAX);
}

static void emit_inst(IrInst *in) {
  prev_flags_v = flags_v;
  prev_flags_sz = flags_sz;
  prev_flags_cmp = flags_cmp;
  flags_v = -1;
  flags_cmp = false;
  flags_dead = in->op == IR_CALL || in->op == IR_RET || in->op == IR_MOV;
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
    if (irt_is_vec(in->type))
      mov_vector(in->type, vrm(in->dst), vrm(in->a.vreg), XMM_SCRATCH);
    else if (irt_is_fp(in->type))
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
  case IR_LOAD: irt_is_vec(in->type) ? emit_vload(in) : emit_load(in); break;
  case IR_INSN: emit_insn(in); break;
  case IR_STORE:
    irt_is_vec(in->type) ? emit_vstore(in) : emit_store(in);
    if (store_keeps_flags(in)) {
      flags_v = prev_flags_v;
      flags_sz = prev_flags_sz;
      flags_cmp = prev_flags_cmp;
    }
    break;
  case IR_ADDR: emit_addr(in); break;
  case IR_LPAD: put_gpr(in->dst, in->imm ? RDX : RAX); break;
  case IR_RESUME: emit_resume(in); break;
  case IR_ENTER: emit_prologue(); break;
  case IR_VLOAD: emit_vload(in); break;
  case IR_VSTORE: emit_vstore(in); break;
  case IR_VSPLAT: emit_vsplat(in); break;
  case IR_VBIN: emit_vbin(in); break;
  case IR_VEXTRACT: emit_vextract(in); break;
  case IR_COPY: emit_copy_zero(in, true); break;
  case IR_ZERO: emit_copy_zero(in, false); break;
  case IR_CALL: emit_call(in); break;
  case IR_ALOAD: case IR_ASTORE: case IR_XCHG: case IR_RMW: case IR_CAS: case IR_FENCE:
    emit_atomic(in, true);
    break;
  case IR_TLSADDR: emit_tlsaddr(in); break;
  case IR_RES2: put_xmm(in->dst, 1); break;   // nothing after the call wrote xmm1
  case IR_CXMUL: emit_cxmul(in); break;
  case IR_FPAIR: emit_fpair(in); break;
  case IR_FPART: emit_fpart(in); break;
  case IR_PARAM: break;  // stored by emit_entry, before the first block
  case IR_JMP:
    jmp_block(in->target[0]);
    break;
  case IR_BR:
  case IR_CBR:
    emit_branch(in);
    break;
  case IR_RET:
    if (in->aggr) {
      emit_ret_aggr(in);
    } else if (in->has_a) {
      if (in->b.kind == IRO_VREG)
        mov_xmm(rm_reg(1), vrm(in->b.vreg), XMM_SCRATCH);
      if (irt_is_vec(F->vregs[in->a.vreg].type))
        mov_vector(F->vregs[in->a.vreg].type, rm_reg(0), vrm(in->a.vreg), XMM_SCRATCH);
      else if (irt_is_fp(F->vregs[in->a.vreg].type))
        mov_xmm(rm_reg(0), vrm(in->a.vreg), XMM_SCRATCH);
      else
        mov_int(8, rm_reg(RAX), vrm(in->a.vreg), -1);
    }
    if (!in_ymm(in->aggr) && !(in->has_a && !in->aggr && is_v256(&in->a)))
      clean_upper();
    emit_epilogue();
    break;
  case IR_UNREACHABLE:
    // Not after a call that does not return. (On Windows, the return address
    // of a call at the end would belong to the next function.)
    if (code->len != call_end || target.ms_abi)
      enc_ud2(code);
    break;
  case IR_TRAP:
    enc_ud2(code);
    break;
  default:
    break;
  }
}

// ===========================================================================
// 7. Pre-checks, frame layout and the entry point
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
    return fp ? in_list(l->reg, cur_target->fp_regs, cur_target->n_fp_regs)
              : in_list(l->reg, cur_target->int_regs, cur_target->n_int_regs);
  if (l->kind == IRL_SPILL)
    return l->slot >= 0 && l->slot < F->nslots;
  if (l->kind == IRL_REMAT)
    return !fp && rdef[v] != NULL && x86_remat_def(rdef[v]);
  return false;
}

static bool operand_ok(IrOperand *o) {
  return o->kind != IRO_VREG || valid_loc(o->vreg);
}

// Everything the emitter needs is validated here, before any byte is written.
static bool precheck(void) {
  if (F->nparams > 0 && !F->param_types)
    return false;
  if (F->ret_aggr && !agg_ok(F->ret_aggr))
    return false;
  for (int k = 0; F->param_aggr && k < F->nparams; k++)
    if (F->param_aggr[k] && !agg_ok(F->param_aggr[k]) && !(target.ms_abi && F->param_aggr[k]->kind == TY_VECTOR))
      return false;
  for (int i = 0; i < F->nblocks; i++) {
    IrBlock *b = F->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (!operand_ok(&in->a) || !operand_ok(&in->b))
        return false;
      if (ir_has_addr(in) &&
          in->addr.kind == IRA_VREG && !valid_loc(in->addr.vreg))
        return false;
      if (ir_has_addr(in) && in->addr.has_index &&
          (!valid_loc(in->addr.index) || !(in->addr.scale == 1 || in->addr.scale == 2 ||
                                           in->addr.scale == 4 || in->addr.scale == 8)))
        return false;
      if (in->op == IR_COPY || in->op == IR_ZERO) {
        if (!operand_ok(&in->a) || (in->op == IR_COPY && !operand_ok(&in->b)))
          return false;
        if (in->imm > (1 << 30))
          return false;
      }
      if (ir_has_args(in)) {
        for (int j = 0; j < in->nargs; j++) {
          if (!operand_ok(&in->args[j]))
            return false;
          if (in->args[j].aggr && !agg_ok(in->args[j].aggr))
            return false;
        }
        if (in->aggr && (!agg_ok(in->aggr) || in->b.kind != IRO_VREG || !valid_loc(in->b.vreg)))
          return false;
      }
      if (in->has_dst && !vdead(in->dst) && !valid_loc(in->dst))
        return false;
      if (in->op == IR_INSN && !insn_ok(in))
        return false;
      if (in->op == IR_CXMUL && vex)     // its function keeps only 16 bytes of each register
        for (int v = 0; v < F->nvregs; v++)
          if (F->vregs[v].type == IRT_V256)
            return false;
      // Symbol and slot addresses are disp32 operands. A vreg base with a big
      // offset is handled in addr_mem with an add.
      if (ir_has_addr(in) &&
          in->addr.kind != IRA_VREG && !fits32(in->addr.offset))
        return false;
      if (in->op == IR_PARAM && (in->imm < 0 || in->imm >= F->nparams))
        return false;
      if (in->op == IR_PARAM && i != 0)
        return false;
      if (in->op == IR_PARAM && in->aggr &&
          (in->addr.kind != IRA_SLOT || !F->param_aggr || !F->param_aggr[in->imm]))
        return false;
      if (in->op == IR_CALL && !in->callee && in->a.kind != IRO_VREG)
        return false;
      if (in->op == IR_RET && in->has_a && !valid_loc(in->a.vreg))
        return false;
      if (in->op == IR_RET && in->aggr && !in->has_a)
        return false;
    }
  }
  return true;
}

// Where each parameter arrives. The hidden result pointer takes rdi when the
// function returns an aggregate in memory, so the parameters start at rsi.
static void compute_param_locs(void);

// Parameters stay in the registers they arrive in, and a vreg is computed where
// a call takes it (IrTarget.wants).
static void x86_wants(const IrFunc *f, int *want) {
  compute_param_locs();
  const IrBlock *e = f->blocks[0];
  for (int k = 0; k < e->ninsts; k++) {
    const IrInst *in = &e->insts[k];
    if (in->op == IR_PARAM && !in->aggr && ploc[in->imm].kind == PK_REGS)
      want[in->dst] = ploc[in->imm].reg[0];
  }
  free(ploc);
  ploc = NULL;
  PLoc *pl = NULL;
  int cap = 0;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if (in->op != IR_CALL)
        continue;
      // An indirect target, and the table that it is loaded from, where no
      // argument goes.
      if (!in->callee && want[in->a.vreg] < 0) {
        want[in->a.vreg] = R10;
        const IrInst *ld = in - 1;
        if (k > 0 && ld->op == IR_LOAD && ld->dst == in->a.vreg && ld->addr.kind == IRA_VREG && want[ld->addr.vreg] < 0)
          want[ld->addr.vreg] = R10;
      }
      if (in->nargs > cap)
        pl = realloc(pl, sizeof(PLoc) * (cap = in->nargs * 2));
      int nvec;
      place_call(in, pl, &nvec);
      for (int j = 0; j < in->nargs; j++) {
        IrOperand *o = &in->args[j];
        if (o->kind == IRO_VREG && !o->aggr && pl[j].kind == PK_REGS && pl[j].cls[0] == EC_INT &&
            want[o->vreg] < 0)
          want[o->vreg] = pl[j].reg[0];
      }
    }
  free(pl);
}

static void compute_param_locs(void) {
  ploc = F->nparams ? calloc(F->nparams, sizeof(PLoc)) : NULL;
  if (target.ms_abi) {
    // Slot s is at entry rsp + 8 + 8s (home area or stack argument).
    int first = (F->ret_aggr && agg_ret_mem(F->ret_aggr)) ? 1 : 0;
    for (int k = 0; k < F->nparams; k++) {
      Type *a = F->param_aggr ? F->param_aggr[k] : NULL;
      ms_place(&ploc[k], a, !a && irt_is_fp(F->param_types[k]), first + k);
      ploc[k].off += 8;
    }
    return;
  }
  int gi = (F->ret_aggr && agg_ret_mem(F->ret_aggr)) ? 1 : 0;
  int xi = 0;
  int64_t stk = 0;
  for (int k = 0; k < F->nparams; k++) {
    Type *a = F->param_aggr ? F->param_aggr[k] : NULL;
    place_arg(&ploc[k], a, a ? IRT_I64 : F->param_types[k], &gi, &xi, &stk);
    if (ploc[k].kind == PK_STACK)
      ploc[k].off += 8;  // the return address comes first
  }
}


// Callee-saved registers used, slot offsets and the frame. Returns the number
// of bytes between the entry rsp and the value of rsp in the body (the
// return address is not counted), for the stack-size report. Sets frame_sub,
// entry_adj and the offsets of the slots (relative to the body rsp).
//
// Entry rsp is 8 mod 16 (the return address sits on a 16-byte aligned call
// site). Pushing nsaved registers and subtracting frame_sub leaves rsp 16-byte
// aligned when frame_sub = top + pad, where top is a multiple of 16 holding the
// outgoing area and the slots, and pad = 8 when nsaved is even (0 when odd).
static int64_t layout_frame(void) {
  frame_base = RSP;
  bool used[16] = {false};
  for (int v = 0; v < F->nvregs; v++) {
    IrLoc *l = &F->vregs[v].loc;
    if (l->kind == IRL_REG && x86_callee_saved(l->reg, irt_is_fp(F->vregs[v].type)))
      used[l->reg] = true;
  }
  uint32_t asm_regs[2] = {0};
  bool asm_code = false, asm_calls = false;
  bool *slot_used = calloc(F->nslots ? F->nslots : 1, sizeof(bool));
  for (int k = 0; k < F->nblocks; k++)
    for (int i = 0; i < F->blocks[k]->ninsts; i++)
      if (F->blocks[k]->insts[i].op == IR_ASM) {
        asm_code |= ir_asm_frame(&F->blocks[k]->insts[i], asm_regs, slot_used);
        asm_calls |= ir_asm_calls(&F->blocks[k]->insts[i]);
      }
  for (int r = 0; r < 16; r++)
    if (asm_regs[0] >> r & 1 && x86_callee_saved(r, false))
      used[r] = true;
  nsaved = 0;
  static const int cs[6] = {RBX, RBP, R12, R13, R14, R15};
  for (int i = 0; i < 6; i++)
    if (used[cs[i]])
      saved_regs[nsaved++] = cs[i];
  // MS ABI: rdi and rsi are pushed too; xmm6-xmm15 are saved in the frame.
  nsaved_xmm = 0;
  if (target.ms_abi) {
    if (used[RDI])
      saved_regs[nsaved++] = RDI;
    if (used[RSI])
      saved_regs[nsaved++] = RSI;
    bool xused[16] = {false};
    for (int v = 0; v < F->nvregs; v++) {
      IrLoc *l = &F->vregs[v].loc;
      if (l->kind == IRL_REG && (irt_is_fp(F->vregs[v].type) || irt_is_vec(F->vregs[v].type)) &&
          l->reg >= 6)
        xused[l->reg] = true;
    }
    for (int r = 6; r < 16; r++)
      xused[r] |= asm_regs[1] >> r & 1;
    for (int r = 6; r < 16; r++)
      if (xused[r])
        saved_xmm[nsaved_xmm++] = r;
  }

  // Slots that something references: spill slots of allocated vregs, slots
  // whose address is taken, and the slots the emitter added. The others get
  // no space.
  bool has_call = asm_calls;
  int64_t maxout = 0, args_align = 16;
  if (sret_slot >= 0)
    slot_used[sret_slot] = true;
  if (call_tmp_slot >= 0)
    slot_used[call_tmp_slot] = true;
  if (cxmul_slot >= 0) {
    slot_used[cxmul_slot] = true;
    has_call = true;   // the frame of a function that calls: rsp aligned, no red zone
  }
  if (stash_slot >= 0)
    for (int i = 0; i < 5; i++)
      slot_used[stash_slot + i] = true;
  for (int k = 0; k < F->nblocks; k++) {
    IrBlock *b = F->blocks[k];
    for (int i = 0; i < b->ninsts; i++) {
      IrInst *in = &b->insts[i];
      has_call |= ir_is_call(in) || in->op == IR_RESUME;
      if (in->op == IR_CALL) {
        PLoc *pl = calloc(in->nargs ? in->nargs : 1, sizeof(PLoc));
        int nvec;
        int64_t n = place_call(in, pl, &nvec);
        for (int j = 0; j < in->nargs; j++)
          if (pl[j].kind == PK_STACK && !target.ms_abi)
            args_align = MAX(args_align, in->args[j].aggr ? in->args[j].aggr->align : irt_is_vec(in->args[j].type) ? irt_size(in->args[j].type) : 8);
        free(pl);
        if (n > maxout)
          maxout = n;
      }
    }
  }

  int *order = malloc(sizeof(int) * (F->nslots + 1));
  int nslots = ir_slot_order(F, slot_used, order);
  for (int s = 0; s < F->nslots; s++)
    slot_used[s] = false;
  for (int k = 0; k < nslots; k++)
    slot_used[order[k]] = true;

  // A slot needing 16-byte alignment (a V128 spill) is addressed from rsp, so
  // such a function must keep rsp 16-aligned, as a function that calls does.
  bool need16 = false;
  for (int s = 0; s < F->nslots; s++)
    if (slot_used[s] && F->slots[s].align > 8)
      need16 = true;

  // MS ABI: no red zone, so a leaf with slots or saved xmm registers takes
  // the framed layout too; a call always reserves the 32-byte home area.
  bool ms_frame = false;
  if (target.ms_abi) {
    if (has_call && maxout < 32)
      maxout = 32;
    for (int s = 0; s < F->nslots; s++)
      if (slot_used[s])
        ms_frame = true;
    if (nsaved_xmm)
      ms_frame = true;
  }
  // Only functions with AVX align their frame to more: for variables, and
  // for arguments on the stack.
  frame_align = 16;
  for (int s = 0; vex && !target.ms_abi && s < F->nslots; s++)
    if (slot_used[s] && F->slots[s].align > frame_align)
      frame_align = F->slots[s].align;
  frame_align = MAX(frame_align, args_align);
  if (has_call || need16 || ms_frame) {
    // Framed: the outgoing area at rsp+0, the slots above it.
    int64_t cur = maxout;
    for (int k = 0; k < nslots; k++) {
      IrSlot *sl = &F->slots[order[k]];
      int64_t a = MIN(sl->align, frame_align);
      cur = align_up(cur, a);
      sl->offset = cur;
      cur += sl->size;
    }
    if (nsaved_xmm) {
      xmm_save_off = align_up(cur, 16);
      cur = xmm_save_off + 16 * nsaved_xmm;
    }
    if (frame_align > 16) {
      old_rsp_off = align_up(cur, 8);
      cur = old_rsp_off + 8;
    }
    frame_sub = align_up(cur, frame_align) + (nsaved % 2 == 0 && frame_align == 16 ? 8 : 0);
  } else {
    // Leaf: nothing is called, so the stack alignment is not needed. The
    // slot area is at most 128 bytes: it goes in the red zone below rsp, with
    // no sub. Larger areas are reserved with sub rsp, rounded to 16.
    int64_t cur = 0;
    for (int k = 0; k < nslots; k++) {
      IrSlot *sl = &F->slots[order[k]];
      int64_t a = sl->align > 16 ? 16 : sl->align;
      cur = align_up(cur + sl->size, a);
      sl->offset = -cur; // relative to the top of the area for now
    }
    // An asm statement may push something: it gets no red zone.
    int64_t top = cur <= 128 && !asm_code ? 0 : align_up(cur, 16);
    for (int s = 0; s < F->nslots; s++)
      if (slot_used[s])
        F->slots[s].offset += top;
    frame_sub = top;
  }
  entry_adj = 8 * nsaved + frame_sub;
  free(slot_used);
  free(order);
  return entry_adj;
}

// Pushes the callee-saved registers, then the rest of the frame. On Windows
// the prologue is exactly what the unwind info (ms_unw) describes: the pushes,
// one `sub rsp`, then the movups saves of xmm6-xmm15. A frame of 4096 bytes
// or more first touches each new page from the top, in order (no red zone,
// guard page below the committed stack), through r11 below rsp without
// moving it, as __chkstk does; rax counts the pages. r11 and rax are free at
// entry and the loop changes neither rsp nor a nonvolatile register.
static WinUnwind ms_unw;
static size_t fn_start;

static int pro_off(void) { return (int)(code->len - fn_start); }

static void emit_prologue(void) {
  memset(&ms_unw, 0, sizeof(ms_unw));
  for (int i = 0; i < nsaved; i++) {
    enc_push(code, saved_regs[i]);
    win_unwind_op(&ms_unw, WU_PUSH, pro_off(), saved_regs[i], 0);
    eh_cfa(&eh, code->len, RSP, 8 * i + 16);
    eh_saved(&eh, code->len, saved_regs[i], false, -8 * i - 16);
  }
  if (target.ms_abi && frame_sub >= 4096) {
    int top = new_label();
    enc_mov_rr(code, 8, R11, RSP);
    enc_mov_imm(code, RAX, frame_sub / 4096);
    bind_label(top);
    enc_alu_ri(code, ALU_SUB, 8, rm_reg(R11), 4096);
    enc_alu_ri(code, ALU_OR, 4, rm_mem(R11, 0), 0);
    enc_alu_ri(code, ALU_SUB, 4, rm_reg(RAX), 1);
    emit_jcc_l(CC_NE, top);
  }
  if (frame_align > 16) {
    enc_mov_rr(code, 8, R11, RSP);
    enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), frame_sub);
    enc_alu_ri(code, ALU_AND, 8, rm_reg(RSP), -frame_align);
    enc_store(code, 8, rm_mem(RSP, old_rsp_off), R11);
    eh_cfa_kept(&eh, code->len, RSP, old_rsp_off, 8 * nsaved + 8);
  } else if (frame_sub) {
    if (frame_sub == 8 && !target.ms_abi)
      enc_push(code, RAX);        // shorter
    else
      enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), frame_sub);
    win_unwind_op(&ms_unw, WU_ALLOC, pro_off(), 0, (uint32_t)frame_sub);
    eh_cfa(&eh, code->len, RSP, 8 * nsaved + frame_sub + 8);
  }
  for (int i = 0; i < nsaved_xmm; i++) {
    enc_sse(code, 0, false, 0x11, saved_xmm[i], rm_mem(RSP, xmm_save_off + 16 * i));   // movups
    win_unwind_op(&ms_unw, WU_SAVE_XMM, pro_off(), saved_xmm[i], (uint32_t)(xmm_save_off + 16 * i));
  }
}

// A parameter on the stack is read relative to the frame.
static bool param_in_frame(IrInst *in) {
  return in->op == IR_PARAM && (in->aggr || ploc[in->imm].kind == PK_STACK || ploc[in->imm].ref);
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

// asm statements (ir_asm.c).
static int64_t asm_slot(int slot) { return F->slots[slot].offset; }
static void asm_jump_block(IrBlock *b) { emit_jmp_l(b->id); }
static uint64_t asm_block_pos(IrBlock *b) { return (uint64_t)lab_pos[b->id]; }
static void asm_jump_to(uint64_t pos) {
  int l = new_label();
  lab_pos[l] = (int64_t)pos;
  emit_jmp_l(l);
}

// Whether vreg v is in register r.
static bool in_reg(int v, int r) { return F->vregs[v].loc.kind == IRL_REG && F->vregs[v].loc.reg == r; }

// Moves that need no code go to before the loads and ALU operations that they
// follow: fold_load and emit_op_mem look for instructions next to each other.
static void lift_empty_moves(IrFunc *f) {
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 1; k < b->ninsts; k++) {
      IrInst mv = b->insts[k];
      if (mv.op != IR_MOV || mv.a.kind != IRO_VREG || !mv.has_dst || f->vregs[mv.dst].type != f->vregs[mv.a.vreg].type)
        continue;
      IrLoc *d = &f->vregs[mv.dst].loc, *a = &f->vregs[mv.a.vreg].loc;
      if (d->kind != IRL_REG || a->kind != IRL_REG || d->reg != a->reg)
        continue;
      int to = k;
      while (to > 0 && (b->insts[to - 1].op == IR_LOAD || b->insts[to - 1].op == IR_STORE ||
                        (b->insts[to - 1].op >= IR_ADD && b->insts[to - 1].op <= IR_XOR)) &&
             !(b->insts[to - 1].has_dst && b->insts[to - 1].dst == mv.a.vreg))
        to--;
      if (to == k)
        continue;
      memmove(&b->insts[to + 1], &b->insts[to], sizeof(IrInst) * (k - to));
      b->insts[to] = mv;
    }
  }
}

// v = load [m] as instruction k, and the next instruction is the only one that
// reads v: that one can take [m] as its operand, as it does a spilled vreg.
// Sets fold_v and returns true if so.
static bool fold_load(IrBlock *b, int k) {
  IrInst *ld = &b->insts[k], *in = ld + 1;
  if (k + 1 >= b->ninsts || ld->op != IR_LOAD || ld->is_volatile || irt_is_vec(ld->type) ||
      ld->mem_size != size_of(ld->type) || nuse[ld->dst] != 1 || (in->type != ld->type && in->op != IR_CALL))
    return false;
  int v = ld->dst;
  bool ina = in->a.kind == IRO_VREG && in->a.vreg == v, inb = in->b.kind == IRO_VREG && in->b.vreg == v;
  switch (in->op) {
  case IR_CALL: {
    // call [m]: the setup must not write what m reads.
    if (in->callee || !ina || ld->addr.kind != IRA_VREG || ld->addr.has_index || inb)
      return false;
    for (int i = 0; i < in->nargs; i++)
      if (in->args[i].kind == IRO_VREG && in->args[i].vreg == v)
        return false;
    IrLoc *l = &F->vregs[ld->addr.vreg].loc;
    if (l->kind != IRL_REG || is_arg_reg(l->reg))
      return false;
    break;
  }
  case IR_ADD: case IR_MUL: case IR_AND: case IR_OR: case IR_XOR: case IR_FADD: case IR_FMUL:
    if (ina && in->b.kind == IRO_VREG && !inb) {
      IrOperand t = in->a;
      in->a = in->b;
      in->b = t;
      inb = true;
    }
    if (!inb && !(ina && in->op == IR_AND && in->b.kind == IRO_IMM))
      return false;
    break;
  case IR_SUB: case IR_FSUB: case IR_FDIV:
    if (!inb)
      return false;
    break;
  case IR_CMP: case IR_CBR: {
    if (ina == inb)
      return false;
    // The other operand must be the one in a register: a spilled one takes the
    // scratch, and loading this one there would read a whole spill slot.
    IrOperand *o = ina ? &in->b : &in->a;
    if (irt_is_fp(in->type) ? ina != (in->cond == IRC_FLT || in->cond == IRC_FLE) || vrm(o->vreg).kind != RM_REG
                            : inb && vrm(o->vreg).kind == RM_MEM)
      return false;
    break;
  }
  default:
    return false;
  }
  const IrAddr *ad = &ld->addr;
  int rb = -1, rx = -1;
  if (ad->kind == IRA_SYM || (ad->kind == IRA_VREG && F->vregs[ad->vreg].loc.kind != IRL_REG) ||
      (ad->has_index && F->vregs[ad->index].loc.kind != IRL_REG) || !fits32(ad->offset))
    return false;
  if (ad->kind == IRA_VREG)
    rb = F->vregs[ad->vreg].loc.reg;
  if (ad->has_index)
    rx = F->vregs[ad->index].loc.reg;
  // The result may be written before the memory is read.
  if (in->has_dst && in->op != IR_CALL && !irt_is_fp(F->vregs[in->dst].type) && ((rb >= 0 && in_reg(in->dst, rb)) || (rx >= 0 && in_reg(in->dst, rx))))
    return false;
  fold_rm = addr_mem(&ld->addr).rm;
  fold_v = v;
  return true;
}

// t = load [m]; u = t op x; store [m] u, as instructions k to k + 2, with no other
// use of t and u: one instruction on memory. A branch on u == 0 may follow, and
// takes the flags. Emits it and returns the number of instructions, or 0.
static int emit_op_mem(IrBlock *b, int k) {
  if (k + 2 >= b->ninsts)
    return 0;
  IrInst *ld = &b->insts[k], *in = ld + 1, *st = ld + 2;
  static const int alu[] = {[IR_ADD] = ALU_ADD + 1, [IR_SUB] = ALU_SUB + 1, [IR_AND] = ALU_AND + 1,
                            [IR_OR] = ALU_OR + 1, [IR_XOR] = ALU_XOR + 1};
  if (ld->op != IR_LOAD || st->op != IR_STORE || in->op > IR_XOR || !alu[in->op] || ld->is_volatile ||
      st->is_volatile || irt_is_fp(ld->type) || ld->mem_size != st->mem_size || in->type != ld->type ||
      st->type != in->type || nuse[ld->dst] != 1 || st->a.kind != IRO_VREG || st->a.vreg != in->dst ||
      !ir_same_addr(&ld->addr, &st->addr))
    return 0;
  IrInst *br = k + 3 < b->ninsts ? ld + 3 : NULL;
  if (br && !(br->op == IR_CBR && (br->cond == IRC_EQ || br->cond == IRC_NE) && br->a.kind == IRO_VREG &&
              br->a.vreg == in->dst && br->b.kind == IRO_IMM && br->b.imm == 0 && ld->mem_size == size_of(ld->type)))
    br = NULL;
  if (nuse[in->dst] != 1 + (br != NULL))
    return 0;
  IrOperand x = in->b;
  if (in->a.kind != IRO_VREG || in->a.vreg != ld->dst) {
    if (in->op == IR_SUB || in->b.kind != IRO_VREG || in->b.vreg != ld->dst)
      return 0;
    x = in->a;
  }
  int sz = ld->mem_size;
  remat_imm(&x);
  if (x.kind == IRO_IMM) {
    x.imm = ext_imm(x.imm, sz, true);
    if (!fits32(x.imm) || (sz == 2 && (x.imm < -128 || x.imm > 127)))   // 16-bit constants decode slowly
      return 0;
    enc_atomic_ri(false, alu[in->op] - 1, sz, addr_mem(&ld->addr), x.imm);
  } else {
    int r = gpr_of(&x, RAX);
    enc_atomic(false, (alu[in->op] - 1) << 3 | (sz > 1), sz, true, r, addr_mem(&ld->addr), 0);
  }
  if (br)
    branch_cc(br->cond == IRC_EQ ? CC_E : CC_NE, br->target[0], br->target[1]);
  return br ? 4 : 3;
}

// The number of fixups before offset pos.
static int fixups_before(int64_t pos) {
  int lo = 0, hi = nfix;
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if ((int64_t)fixups[mid].at < pos)
      lo = mid + 1;
    else
      hi = mid;
  }
  return lo;
}

// Gives the jumps whose target is near the 2-byte form: all jumps start long,
// and shortening one only brings the others nearer to their targets. Then
// moves the code together, and with it everything that holds an offset in it
// (relocs from number rel0 on belong to this function). Clears nfix.
static void shorten_jumps(int rel0) {
  if (!nfix)
    return;
  bool *small = calloc(nfix, sizeof(bool));
  int *to = malloc(sizeof(int) * nfix);             // the fixups before each target
  int64_t *saved = calloc(nfix + 1, sizeof(int64_t));   // bytes saved before each fixup
  for (int i = 0; i < nfix; i++) {
    if (lab_pos[fixups[i].lab] < 0)
      error("internal error: unbound label in %s", F->fn->name);
    to[i] = fixups_before(lab_pos[fixups[i].lab]);
  }
  for (bool again = true; again;) {
    again = false;
    for (int i = 0; i < nfix; i++) {
      int64_t end = (int64_t)fixups[i].at + 4;
      int64_t rel = (lab_pos[fixups[i].lab] - saved[to[i]]) - (end - saved[i]);
      if (!small[i] && rel >= -128 && rel <= 127)
        small[i] = again = true;
      saved[i + 1] = saved[i] + (!small[i] ? 0 : code->data[fixups[i].at - 1] == 0xE9 ? 3 : 4);
    }
  }
  size_t w = 0, r = 0;   // the next byte to write, and to read
  for (int i = 0; i < nfix; i++) {
    size_t at = fixups[i].at, end = at + 4;
    int op = code->data[at - 1];
    int64_t rel = (lab_pos[fixups[i].lab] - saved[to[i]]) - ((int64_t)end - saved[i + 1]);
    size_t n = !small[i] ? at : op == 0xE9 ? at - 1 : at - 2;
    if (i == 0)
      w = n;
    else
      memmove(code->data + w, code->data + r, n - r), w += n - r;
    if (small[i]) {
      code->data[w++] = (uint8_t)(op == 0xE9 ? 0xEB : op - 0x10);
      code->data[w++] = (uint8_t)rel;
    } else {
      buf_patch_u32(code, w, (uint32_t)(int32_t)rel);
      w += 4;
    }
    r = end;
  }
  memmove(code->data + w, code->data + r, code->len - r);
  code->len -= saved[nfix];
#define MOVED(p) ((p) -= (uint64_t)saved[fixups_before((int64_t)(p))])
  for (int i = rel0; i < sec->nrelocs; i++)
    MOVED(sec->relocs[i].offset);
  for (int i = 0; i < eh.ncalls; i++) {
    MOVED(eh.calls[i].begin);
    MOVED(eh.calls[i].end);
  }
  for (int i = 0; i < eh.ncfi; i++)         // of a prologue after the entry
    MOVED(eh.cfi[i].at);
  for (int i = 0; i < F->nblocks; i++)
    if (F->blocks[i]->pad)
      MOVED(F->blocks[i]->pad->pos);
  for (int i = 0; i < ms_unw.nops; i++) {   // the prologue has a loop in it if the frame is large
    uint64_t end = fn_start + ms_unw.ops[i].end;
    ms_unw.ops[i].end = (int)(MOVED(end) - fn_start);
  }
#undef MOVED
  sec->size = code->len;
  nfix = 0;
  free(small);
  free(to);
  free(saved);
}

bool ir_emit_x86_64(IrFunc *f, ObjFile *out) {
  F = f;
  opt_isa = f->fn->isa;
  vex = opt_isa & ISA_AVX;
  for (int i = 0; i < f->nblocks; i++)
    f->blocks[i]->id = i;

  // MS ABI: a function that makes no call is a leaf and may also use xmm2 and xmm3.
  bool leaf = true;
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++)
      if (ir_is_call(&f->blocks[i]->insts[k]))
        leaf = false;
  if (target.ms_abi)
    cur_target = leaf ? &ms_leaf_target : &ms_target;
  else
    cur_target = &x86_target;
  xmm_scratch = target.ms_abi ? 5 : 15;
  ir_fold_insn_mem(f);
  if (!getenv("ANDOC_IR_TEST_NO_RA"))
    ir_regalloc(f, cur_target);
  lift_empty_moves(f);

  // The definitions of the rematerialized vregs.
  rdef = calloc(f->nvregs + 1, sizeof(IrInst *));
  nuse = calloc(f->nvregs + 1, sizeof(int));
  for (int v = 0; v < f->nvregs; v++)
    nuse[v] = f->vregs[v].also_read;
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      if (in->has_dst && in->dst >= 0 && f->vregs[in->dst].loc.kind == IRL_REMAT)
        rdef[in->dst] = in;
      int n = ir_inst_uses(in, NULL, 0);
      int **ptrs = malloc(sizeof(int *) * (n ? n : 1));
      ir_inst_uses(in, ptrs, n);
      for (int u = 0; u < n; u++)
        nuse[*ptrs[u]]++;
      free(ptrs);
    }

  if (!precheck()) {
    free(rdef);
    free(nuse);
    rdef = NULL;
    nuse = NULL;
    F = NULL;
    return false;
  }

  // Frame slots the emitter needs on its own.
  sret_slot = call_tmp_slot = stash_slot = cxmul_slot = -1;
  Obj *cxmul[2] = {NULL, NULL};   // IR_CXMUL's functions, for float and double
  if (f->ret_aggr && agg_ret_mem(f->ret_aggr))
    sret_slot = ir_new_slot(f, 8, 8, NULL);
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      if (in->op == IR_CALL && in->aggr && !agg_ret_mem(in->aggr) && call_tmp_slot < 0)
        call_tmp_slot = ir_new_slot(f, 8, 8, NULL);
      if (in->op == IR_CXMUL) {
        cxmul[in->type == IRT_F64] = in->callee;
        if (cxmul_slot < 0)
          cxmul_slot = ir_new_slot(f, 32, 8, NULL);
      }
    }

  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      if (in->op == IR_CALL && stash_slot < 0 && call_needs_stash(in)) {
        stash_slot = ir_new_slot(f, 8, 8, NULL);
        for (int j = 1; j < 5; j++)
          ir_new_slot(f, 8, 8, NULL);  // consecutive with stash_slot
      }
    }

  compute_param_locs();
  late_frame = ir_place_frame(f, x86_callee_saved, param_in_frame);
  find_upper();
  int64_t frame = layout_frame();

  O = out;
  sec = text_section(out, f->fn);
  code = &sec->data;
  buf_align(code, 16);
  size_t start = code->len;
  int rel0 = sec->nrelocs;
  bool has_asm = false;
  fn_start = start;
  eh_start(&eh, start);
  call_end = 0;

  nlab = nfix = 0;
  for (int i = 0; i < f->nblocks; i++)
    new_label();
  cur_block = f->blocks[0];
  if (!late_frame)
    emit_prologue();
  emit_entry(f->blocks[0]);
  IrAsmEnv asm_env = {.obj = out, .sec = sec, .f = f, .base = RSP, .slot = asm_slot, .remat = remat_into,
                      .jump_block = asm_jump_block, .jump_to = asm_jump_to, .block_pos = asm_block_pos};

  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    bind_label(i);
    if (b->pad)
      b->pad->pos = code->len;
    cur_block = b;
    next_blk = i + 1 < f->nblocks ? f->blocks[i + 1] : NULL;
    // A block can be entered from elsewhere: no flags carry in from the
    // block laid out before it (a terminator may have left some).
    flags_v = -1;
    flags_cmp = false;
    upper = upper_in && upper_in[i];
    for (int k = 0; k < b->ninsts; k++) {
      if (b->insts[k].op == IR_ASM) {
        flags_dead = false;
        ir_asm_emit(&asm_env, b, k);
        has_asm = true;
        upper = upper_in && upper_after(&b->insts[k], upper);
        k += ir_asm_outs(b, k);
        flags_v = -1;
        flags_cmp = false;
        continue;
      }
      int n = emit_op_mem(b, k);
      if (n) {
        k += n - 1;
        flags_v = -1;
        flags_cmp = false;
        continue;
      }
      if (fold_load(b, k))
        k++;
      int done;
      if (emit_and_test(b, k))
        k++;   // the branch (a terminator) was emitted with the test
      else if ((done = emit_atomic_test(b, k)) > 0)
        k += done - 1;
      else
        emit_inst(&b->insts[k]);
      fold_v = -1;
      upper = upper_in && upper_after(&b->insts[k], upper);
    }
  }

  ir_asm_stubs(&asm_env);
  if (!has_asm)
    shorten_jumps(rel0);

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
  if (target.ms_abi)
    win_unwind_emit(out, sec, start, code->len, &ms_unw, &eh);
  eh_emit(out, sec, &eh, code->len);
  f->fn->stack_size = (int)frame;
  vex = false;     // the function serves all callers
  for (int k = 0; k < 2; k++)
    if (cxmul[k] && !obj_symbol(out, cxmul_thunk(k ? IRT_F64 : IRT_F32))->sec)
      emit_cxmul_thunk(k ? IRT_F64 : IRT_F32, cxmul[k]);
  free(rdef);
  free(nuse);
  rdef = NULL;
  nuse = NULL;
  F = NULL;
  return true;
}
