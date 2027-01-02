// codegen_x86_64.c - SysV AMD64 code generation straight to machine code.
// On Windows targets (target.ms_abi) the Microsoft x64 calling convention is
// used instead; see "Microsoft x64 calling convention" in section 3.
//
// Layout of this file:
//   1. instruction encoder: appends encoded instructions to a ByteBuf
//   2. labels and rel32 fixups (per function)
//   3. frame layout, spill temporaries and ABI classification
//   4. expression and statement lowering
//   5. calls, prologue/epilogue, builtins, atomics and va_* nodes
//
// Code model: an expression's value is in rax (integers, pointers, and the
// address of struct/union values), in rax:rdx (__int128: low and high halves),
// or in xmm0 (float, double, and long double as a 16-byte value: IEEE
// binary128 for quad targets such as Android, the x87 80-bit format in the
// low 10 bytes for x86_64 Linux). Every integer value in rax is kept
// extended to 64 bits according to its type, so arithmetic is done in 64 bits
// followed by normalize(). Intermediate values are spilled to 16-byte frame
// temporaries (temp k is at rbp - locals_size - 16*(k+1)), so rsp only moves
// for outgoing call arguments and alloca and is always 16-byte aligned.

#include <float.h>
#include "andoc.h"
#include "insn.h"
#include "ir.h"

// ===========================================================================
// 1. Instruction encoder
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
enum { GRP3_NOT = 2, GRP3_NEG = 3, GRP3_MUL = 4, GRP3_IMUL = 5, GRP3_DIV = 6, GRP3_IDIV = 7 };

#define NO_FIXUP ((size_t)-1)
#define PFX_66 0x66
#define PFX_F2 0xF2
#define PFX_F3 0xF3

// The r/m operand of an instruction.
enum { RM_REG, RM_MEM, RM_RIP };
typedef struct {
  int kind;     // RM_REG: register; RM_MEM: base register; RM_RIP: unused
  int reg;
  int32_t disp; // RM_MEM only
} Rm;

static Rm rm_reg(int r) { return (Rm){RM_REG, r, 0}; }
static Rm rm_mem(int base, int64_t disp) { return (Rm){RM_MEM, base, (int32_t)disp}; }
static Rm rm_rip(void) { return (Rm){RM_RIP, 0, 0}; }

// Byte registers 4..7 need a REX prefix to mean spl/bpl/sil/dil.
static bool is8hi(int r) { return r >= 4 && r <= 7; }

// Emit ModRM (+SIB, +displacement). Returns the offset of the disp32 for
// RIP-relative operands, otherwise NO_FIXUP.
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
  buf_u8(b, (uint8_t)((mod << 6) | r | base));
  if (base == 4)
    buf_u8(b, 0x24); // SIB: no index, base is rsp or r12
  if (mod == 1)
    buf_u8(b, (uint8_t)(int8_t)d);
  else if (mod == 2)
    buf_u32(b, (uint32_t)d);
  return NO_FIXUP;
}

// Emit [legacy prefix] [lock] [REX] opcode ModRM... for one instruction.
// `reg` is the ModRM.reg field (a register or an opcode extension).
static size_t e_insn(ByteBuf *b, bool lock, int pfx, bool w, bool force_rex,
                     const uint8_t *opc, int nopc, int reg, Rm rm) {
  uint8_t rex = (uint8_t)(0x40 | (w ? 8 : 0) | (((reg >> 3) & 1) << 2));
  if (rm.kind != RM_RIP)
    rex |= (uint8_t)((rm.reg >> 3) & 1);
  if (pfx)
    buf_u8(b, (uint8_t)pfx);
  if (lock)
    buf_u8(b, 0xF0);
  if (rex != 0x40 || force_rex)
    buf_u8(b, rex);
  for (int i = 0; i < nopc; i++)
    buf_u8(b, opc[i]);
  return e_modrm(b, reg, rm);
}

// mov between a register and r/m. sz is 1, 2, 4 or 8.
static size_t enc_mov_rm(ByteBuf *b, int sz, int reg, Rm rm, bool to_reg) {
  uint8_t op = sz == 1 ? (to_reg ? 0x8A : 0x88) : (to_reg ? 0x8B : 0x89);
  bool force = sz == 1 && (is8hi(reg) || (rm.kind == RM_REG && is8hi(rm.reg)));
  return e_insn(b, false, sz == 2 ? PFX_66 : 0, sz == 8, force, &op, 1, reg, rm);
}

static size_t enc_load(ByteBuf *b, int sz, int dst, Rm src) {
  return enc_mov_rm(b, sz, dst, src, true);
}

static size_t enc_store(ByteBuf *b, int sz, Rm dst, int src) {
  return enc_mov_rm(b, sz, src, dst, false);
}

static void enc_mov_rr(ByteBuf *b, int sz, int dst, int src) {
  enc_mov_rm(b, sz, src, rm_reg(dst), false);
}

// Zero/sign extension of a 1- or 2-byte source into a 32- or 64-bit register,
// or movsxd from a 4-byte source when sign && w.
static size_t enc_extend(ByteBuf *b, int from_sz, bool sign, bool w, int dst, Rm src) {
  if (from_sz == 4) {
    uint8_t op = 0x63;
    return e_insn(b, false, 0, true, false, &op, 1, dst, src);
  }
  uint8_t opc[2] = {0x0F, 0};
  if (from_sz == 1)
    opc[1] = sign ? 0xBE : 0xB6;
  else
    opc[1] = sign ? 0xBF : 0xB7;
  bool force = from_sz == 1 && src.kind == RM_REG && is8hi(src.reg);
  return e_insn(b, false, 0, w, force, opc, 2, dst, src);
}

static size_t enc_lea(ByteBuf *b, int dst, Rm src) {
  uint8_t op = 0x8D;
  return e_insn(b, false, 0, true, false, &op, 1, dst, src);
}

// Load a 64-bit constant with the shortest encoding.
static void enc_mov_imm(ByteBuf *b, int reg, int64_t v) {
  if (v >= 0 && v <= 0xFFFFFFFFLL) {
    if (reg >= 8)
      buf_u8(b, 0x41);
    buf_u8(b, (uint8_t)(0xB8 + (reg & 7)));
    buf_u32(b, (uint32_t)v);
  } else if (v >= INT32_MIN && v <= INT32_MAX) {
    uint8_t op = 0xC7;
    e_insn(b, false, 0, true, false, &op, 1, 0, rm_reg(reg));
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

// dst = dst op src (register forms). Opcode is op*8 + {0 (byte), 1}.
static void enc_alu_rr(ByteBuf *b, int op, int sz, int dst, int src) {
  uint8_t opc = (uint8_t)(op * 8 + (sz == 1 ? 0 : 1));
  bool force = sz == 1 && (is8hi(dst) || is8hi(src));
  e_insn(b, false, sz == 2 ? PFX_66 : 0, sz == 8, force, &opc, 1, src, rm_reg(dst));
}

// dst op= imm (immediate forms 80/81/83). imm must fit the operand size.
static void enc_alu_ri(ByteBuf *b, int op, int sz, Rm dst, int64_t imm) {
  bool force = sz == 1 && dst.kind == RM_REG && is8hi(dst.reg);
  if (sz == 1) {
    uint8_t opc = 0x80;
    e_insn(b, false, 0, false, force, &opc, 1, op, dst);
    buf_u8(b, (uint8_t)imm);
    return;
  }
  if (imm >= -128 && imm <= 127) {
    uint8_t opc = 0x83;
    e_insn(b, false, sz == 2 ? PFX_66 : 0, sz == 8, false, &opc, 1, op, dst);
    buf_u8(b, (uint8_t)(int8_t)imm);
    return;
  }
  uint8_t opc = 0x81;
  e_insn(b, false, sz == 2 ? PFX_66 : 0, sz == 8, false, &opc, 1, op, dst);
  if (sz == 2)
    buf_u16(b, (uint16_t)imm);
  else
    buf_u32(b, (uint32_t)(int32_t)imm);
}

static void enc_test_rr(ByteBuf *b, int sz, int a, int c) {
  uint8_t opc = sz == 1 ? 0x84 : 0x85;
  bool force = sz == 1 && (is8hi(a) || is8hi(c));
  e_insn(b, false, sz == 2 ? PFX_66 : 0, sz == 8, force, &opc, 1, c, rm_reg(a));
}

// dst = dst * src (64-bit)
static void enc_imul_rr(ByteBuf *b, int dst, Rm src) {
  uint8_t opc[2] = {0x0F, 0xAF};
  e_insn(b, false, 0, true, false, opc, 2, dst, src);
}

// dst = src * imm32 (64-bit)
static __attribute__((unused)) void enc_imul_rri(ByteBuf *b, int dst, int src, int32_t imm) {
  if (imm >= -128 && imm <= 127) {
    uint8_t opc = 0x6B;
    e_insn(b, false, 0, true, false, &opc, 1, dst, rm_reg(src));
    buf_u8(b, (uint8_t)(int8_t)imm);
    return;
  }
  uint8_t opc = 0x69;
  e_insn(b, false, 0, true, false, &opc, 1, dst, rm_reg(src));
  buf_u32(b, (uint32_t)imm);
}

// Group 3 on a 64-bit register: not, neg, mul, imul, div, idiv.
static void enc_grp3(ByteBuf *b, int ext, int reg) {
  uint8_t opc = 0xF7;
  e_insn(b, false, 0, true, false, &opc, 1, ext, rm_reg(reg));
}

static void enc_cqo(ByteBuf *b) {
  buf_u8(b, 0x48);
  buf_u8(b, 0x99);
}

// Shift a 64-bit register by cl.
static void enc_shift_cl(ByteBuf *b, int ext, int reg) {
  uint8_t opc = 0xD3;
  e_insn(b, false, 0, true, false, &opc, 1, ext, rm_reg(reg));
}

// Shift by an immediate; w selects 64-bit (true) or 32-bit operand size.
static void enc_shift_imm(ByteBuf *b, int ext, bool w, int reg, uint8_t imm) {
  uint8_t opc = 0xC1;
  e_insn(b, false, 0, w, false, &opc, 1, ext, rm_reg(reg));
  buf_u8(b, imm);
}

// Double-precision shifts by cl: shld / shrd r/m64, reg, cl.
static void enc_shld_cl(ByteBuf *b, Rm dst, int src) {
  uint8_t opc[2] = {0x0F, 0xA5};
  e_insn(b, false, 0, true, false, opc, 2, src, dst);
}

static void enc_shrd_cl(ByteBuf *b, Rm dst, int src) {
  uint8_t opc[2] = {0x0F, 0xAD};
  e_insn(b, false, 0, true, false, opc, 2, src, dst);
}

static void enc_setcc(ByteBuf *b, int cc, int reg) {
  uint8_t opc[2] = {0x0F, (uint8_t)(0x90 + cc)};
  e_insn(b, false, 0, false, is8hi(reg), opc, 2, 0, rm_reg(reg));
}

// dst = src if cc (64-bit)
static void enc_cmov(ByteBuf *b, int cc, int dst, Rm src) {
  uint8_t opc[2] = {0x0F, (uint8_t)(0x40 + cc)};
  e_insn(b, false, 0, true, false, opc, 2, dst, src);
}

// Branch forms: each returns the offset of the rel32 field to patch.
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
  e_insn(b, false, 0, false, false, &opc, 1, 2, rm_reg(reg));
}

static void enc_jmp_r(ByteBuf *b, int reg) {
  uint8_t opc = 0xFF;
  e_insn(b, false, 0, false, false, &opc, 1, 4, rm_reg(reg));
}

static void enc_ret(ByteBuf *b) { buf_u8(b, 0xC3); }
static void enc_leave(ByteBuf *b) { buf_u8(b, 0xC9); }
static void enc_ud2(ByteBuf *b) { buf_u8(b, 0x0F); buf_u8(b, 0x0B); }
static void enc_mfence(ByteBuf *b) { buf_u8(b, 0x0F); buf_u8(b, 0xAE); buf_u8(b, 0xF0); }
static void enc_rep_movsb(ByteBuf *b) { buf_u8(b, 0xF3); buf_u8(b, 0xA4); }
static void enc_rep_stosb(ByteBuf *b) { buf_u8(b, 0xF3); buf_u8(b, 0xAA); }

// Atomic read-modify-write forms (optionally locked).
static void enc_xchg(ByteBuf *b, bool lock, int sz, Rm mem, int reg) {
  uint8_t op = sz == 1 ? 0x86 : 0x87;
  bool force = sz == 1 && (is8hi(reg) || (mem.kind == RM_REG && is8hi(mem.reg)));
  e_insn(b, lock, sz == 2 ? PFX_66 : 0, sz == 8, force, &op, 1, reg, mem);
}

static void enc_cmpxchg(ByteBuf *b, bool lock, int sz, Rm mem, int reg) {
  uint8_t opc[2] = {0x0F, sz == 1 ? 0xB0 : 0xB1};
  bool force = sz == 1 && is8hi(reg);
  e_insn(b, lock, sz == 2 ? PFX_66 : 0, sz == 8, force, opc, 2, reg, mem);
}

static void enc_xadd(ByteBuf *b, bool lock, int sz, Rm mem, int reg) {
  uint8_t opc[2] = {0x0F, sz == 1 ? 0xC0 : 0xC1};
  bool force = sz == 1 && is8hi(reg);
  e_insn(b, lock, sz == 2 ? PFX_66 : 0, sz == 8, force, opc, 2, reg, mem);
}

static void enc_bsr(ByteBuf *b, int dst, Rm src) {
  uint8_t opc[2] = {0x0F, 0xBD};
  e_insn(b, false, 0, true, false, opc, 2, dst, src);
}

static void enc_bsf(ByteBuf *b, int dst, Rm src) {
  uint8_t opc[2] = {0x0F, 0xBC};
  e_insn(b, false, 0, true, false, opc, 2, dst, src);
}

static void enc_bswap(ByteBuf *b, bool w, int reg) {
  if (w || reg >= 8)
    buf_u8(b, (uint8_t)(0x40 | (w ? 8 : 0) | ((reg >= 8) ? 1 : 0)));
  buf_u8(b, 0x0F);
  buf_u8(b, (uint8_t)(0xC8 + (reg & 7)));
}

// SSE instruction "pfx [REX.W] 0F op /r". reg is an xmm register (or a GPR
// when the operation converts), rm is an xmm register or memory operand.
// In a function with AVX it is the VEX form, in which reg is also the first source.
static bool vex;

static size_t enc_vex(ByteBuf *b, int pfx, bool w, bool wide, uint8_t op, int src, int reg, Rm rm) {
  vex_prefix(b, pfx, 1, w, wide, src, reg, 0, rm.kind != RM_RIP ? rm.reg : 0);
  buf_u8(b, op);
  return e_modrm(b, reg, rm);
}

static size_t enc_sse(ByteBuf *b, int pfx, bool w, uint8_t op, int reg, Rm rm) {
  if (vex)
    return enc_vex(b, pfx, w, false, op, vex_reads_dst(pfx, op, rm.kind != RM_REG) ? reg : 0, reg, rm);
  uint8_t opc[2] = {0x0F, op};
  return e_insn(b, false, pfx, w, false, opc, 2, reg, rm);
}

static void enc_movq_xg(ByteBuf *b, bool w, int xmm, int gpr) {
  enc_sse(b, PFX_66, w, 0x6E, xmm, rm_reg(gpr));
}

static void enc_movq_gx(ByteBuf *b, bool w, int gpr, int xmm) {
  enc_sse(b, PFX_66, w, 0x7E, xmm, rm_reg(gpr));
}

// Unaligned 16-byte move (movups) between an xmm register and memory/xmm.
static size_t enc_movups_load(ByteBuf *b, int xmm, Rm src) {
  return enc_sse(b, 0, false, 0x10, xmm, src);
}

static size_t enc_movups_store(ByteBuf *b, Rm dst, int xmm) {
  return enc_sse(b, 0, false, 0x11, xmm, dst);
}

// The same with a value of type t, which may be a vector of 32 bytes.
static void enc_load_vec(ByteBuf *b, int xmm, Rm src, Type *t) {
  if (t->size == 32)
    enc_vex(b, 0, false, true, 0x10, 0, xmm, src);
  else
    enc_movups_load(b, xmm, src);
}

static void enc_store_vec(ByteBuf *b, Rm dst, int xmm, Type *t) {
  if (t->size == 32)
    enc_vex(b, 0, false, true, 0x11, 0, xmm, dst);
  else
    enc_movups_store(b, dst, xmm);
}

static __attribute__((unused)) void enc_movaps(ByteBuf *b, int dst, int src) {
  enc_sse(b, 0, false, 0x28, dst, rm_reg(src));
}

// x87 FPU instructions. Long double on x86_64 Linux is the x87 80-bit format
// (in memory: 8-byte significand with explicit integer bit, then 2 bytes of
// sign and 15-bit exponent; padded to 16 bytes). Each memory form is
// "opcode /ext" with the ModRM reg field holding the extension, so they take
// the same Rm operands as the integer encoders. Register forms name ST(i)
// with the Intel meaning. Arithmetic forms follow Intel's FSUBP/FDIVP
// semantics: DE E8+i is FSUBP ST(i),ST(0) (ST(i) = ST(i) - ST(0), pop) and
// DE E0+i is FSUBRP ST(i),ST(0) (ST(i) = ST(0) - ST(i), pop). Note that GNU as
// in AT&T syntax swaps these names (AT&T `fsubp` assembles to DE E1), so the
// tests assemble with Intel syntax.
//
// Each function is marked unused because the x87 long double lowering that
// uses them is not wired up yet; the attribute matches enc_movaps above.

// Memory operand forms: opcode, then ModRM.reg = extension.
static __attribute__((unused)) void enc_x87_mem(ByteBuf *b, uint8_t op, int ext, Rm m) {
  e_insn(b, false, 0, false, false, &op, 1, ext, m);
}

// fld/fstp m80 (extended precision: 10 bytes, the rest of a 16-byte slot is ignored).
static __attribute__((unused)) void enc_fld_m80(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xDB, 5, m); }
static __attribute__((unused)) void enc_fstp_m80(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xDB, 7, m); }
// fld/fstp m32 (binary32) and m64 (binary64): convert to/from ST(0).
static __attribute__((unused)) void enc_fld_m32(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xD9, 0, m); }
static __attribute__((unused)) void enc_fstp_m32(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xD9, 3, m); }
static __attribute__((unused)) void enc_fld_m64(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xDD, 0, m); }
static __attribute__((unused)) void enc_fstp_m64(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xDD, 3, m); }
// fild m32/m64 (signed integer to ST(0)); fistp m64 (ST(0) to signed int64, pop).
static __attribute__((unused)) void enc_fild_m32(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xDB, 0, m); }
static __attribute__((unused)) void enc_fild_m64(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xDF, 5, m); }
static __attribute__((unused)) void enc_fistp_m64(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xDF, 7, m); }
// Control word (rounding mode and precision control) save and load.
static __attribute__((unused)) void enc_fnstcw(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xD9, 7, m); }
static __attribute__((unused)) void enc_fldcw(ByteBuf *b, Rm m) { enc_x87_mem(b, 0xD9, 5, m); }

// Register forms without operands.
static __attribute__((unused)) void enc_fldz(ByteBuf *b) { buf_u8(b, 0xD9); buf_u8(b, 0xEE); }
static __attribute__((unused)) void enc_fld1(ByteBuf *b) { buf_u8(b, 0xD9); buf_u8(b, 0xE8); }
static __attribute__((unused)) void enc_fchs(ByteBuf *b) { buf_u8(b, 0xD9); buf_u8(b, 0xE0); }
static __attribute__((unused)) void enc_faddp(ByteBuf *b) { buf_u8(b, 0xDE); buf_u8(b, 0xC1); }  // ST(1) = ST(1) + ST(0), pop
static __attribute__((unused)) void enc_fmulp(ByteBuf *b) { buf_u8(b, 0xDE); buf_u8(b, 0xC9); }  // ST(1) = ST(1) * ST(0), pop
static __attribute__((unused)) void enc_fsubp(ByteBuf *b) { buf_u8(b, 0xDE); buf_u8(b, 0xE9); }  // ST(1) = ST(1) - ST(0), pop
static __attribute__((unused)) void enc_fsubrp(ByteBuf *b) { buf_u8(b, 0xDE); buf_u8(b, 0xE1); } // ST(1) = ST(0) - ST(1), pop
static __attribute__((unused)) void enc_fdivp(ByteBuf *b) { buf_u8(b, 0xDE); buf_u8(b, 0xF9); }  // ST(1) = ST(1) / ST(0), pop
static __attribute__((unused)) void enc_fdivrp(ByteBuf *b) { buf_u8(b, 0xDE); buf_u8(b, 0xF1); } // ST(1) = ST(0) / ST(1), pop

// Register forms with an index i in 0..7.
static __attribute__((unused)) void enc_fxch(ByteBuf *b, int i) { buf_u8(b, 0xD9); buf_u8(b, (uint8_t)(0xC8 + i)); }      // exchange ST(0), ST(i)
static __attribute__((unused)) void enc_fstp_st(ByteBuf *b, int i) { buf_u8(b, 0xDD); buf_u8(b, (uint8_t)(0xD8 + i)); }  // ST(i) = ST(0), pop
// Unordered compare of ST(0) with ST(i), result in EFLAGS (ZF, PF, CF), pop.
static __attribute__((unused)) void enc_fucomip(ByteBuf *b, int i) { buf_u8(b, 0xDF); buf_u8(b, (uint8_t)(0xE8 + i)); }

// ===========================================================================
// 2. Code-generation state, labels and fixups
// ===========================================================================

static ObjFile *out_obj;      // object being filled
static ObjSection *text_sec;  // section receiving the current function
static ByteBuf *code;         // text_sec->data
static Obj *cur_fn;           // function being generated

static int depth;             // spill temporaries in use
static int max_depth;        // high-water mark of depth in this function
// Functions that call setjmp-like functions return twice: code that runs
// between the setjmp and a longjmp must not overwrite spill slots that the
// setjmp call site still needs, so those functions give every spill site its
// own slot (slot_next) instead of reusing slots by depth.
static bool returns_twice_fn;
static int slot_next;
static int64_t locals_size;   // bytes of frame used below rbp by locals/scratch
static int ret_label;         // jump target for ND_RETURN
static bool uses_dynamic_stack(void);
static bool jumps_restore_sp(void);
static int label_stub(int id);
static void live_vla_push(int64_t off);
static EhFunc eh;             // unwind tables of the function
static void end_call(size_t at, bool nothrow);
static int64_t scratch_off;   // 16-byte scratch slot (struct returns, constants)
static int64_t hidden_ret_off;// saved hidden result pointer (MEMORY returns)
static int64_t va_save_off;   // register save area of variadic functions
// MS ABI: rdi, rsi and rbp are pushed in that order and rbp points at the
// saved rbp, so the return address is at rbp+24 and parameter slot s (home
// area or stack argument) at rbp+32+8s.
#define MS_PARAM_BASE 32
static int va_gp_named, va_fp_named;   // registers used by named parameters
static int64_t va_stack_named;         // stack bytes used by named parameters

// Over-aligned locals (align > 16) keep a pointer to an aligned region.
typedef struct { Obj *var; int64_t region_off; int align; } OverAligned;
static OverAligned *over_aligned;
static int nover_aligned, cap_over_aligned;

static int64_t *label_pos;
static int nlabels, cap_labels;

typedef struct { size_t at; int label; } Fixup;   // rel32 at `at` targets label
static Fixup *fixups;
static int nfixups, cap_fixups;

static HashMap str_labels;    // unique_label string / node key -> label id + 1

static int new_label(void) {
  if (nlabels == cap_labels) {
    cap_labels = cap_labels ? cap_labels * 2 : 64;
    label_pos = realloc(label_pos, sizeof(int64_t) * cap_labels);
  }
  label_pos[nlabels] = -1;
  return nlabels++;
}

static void define_label(int l) { label_pos[l] = (int64_t)code->len; }

static void add_fixup(size_t at, int l) {
  if (nfixups == cap_fixups) {
    cap_fixups = cap_fixups ? cap_fixups * 2 : 64;
    fixups = realloc(fixups, sizeof(Fixup) * cap_fixups);
  }
  fixups[nfixups++] = (Fixup){at, l};
}

// Label for a string name (goto/label/brk/cont); NULL gets a fresh label.
static int label_for_name(char *name) {
  if (!name)
    return new_label();
  void *v = hashmap_get(&str_labels, name);
  if (v)
    return (int)(intptr_t)v - 1;
  int id = new_label();
  hashmap_put(&str_labels, name, (void *)(intptr_t)(id + 1));
  return id;
}

// Label keyed by an AST node (switch case labels).
static int label_for_node(Node *n) {
  return label_for_name(format("#node%p", (void *)n));
}

static void resolve_fixups(void) {
  for (int i = 0; i < nfixups; i++) {
    int64_t target = label_pos[fixups[i].label];
    if (target < 0)
      error("internal error: undefined label in %s", cur_fn->name);
    int64_t rel = target - (int64_t)(fixups[i].at + 4);
    buf_patch_u32(code, fixups[i].at, (uint32_t)(int32_t)rel);
  }
}

static void emit_jcc(int cc, int l) { add_fixup(enc_jcc(code, cc), l); }
static void emit_jmp(int l) { add_fixup(enc_jmp(code), l); }

// Relocation against a symbol at a section offset.
static void reloc(size_t at, int type, char *name, int64_t addend) {
  obj_reloc(text_sec, at, type, obj_symbol(out_obj, name), addend);
}

// Call a runtime routine through the PLT (soft-float and TLS helpers).
static void call_rt(char *name) {
  if (target.ms_abi)
    enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), 32);   // the callee's home area
  size_t at = enc_call(code);
  reloc(at, R_X86_64_PLT32, name, -4);
  if (target.ms_abi)
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RSP), 32);
}

// ===========================================================================
// 3. Type helpers, frame temporaries and ABI classification
// ===========================================================================

// The kind of a floating type as code generation sees it: long double with
// the format of double (Windows, target.long_double_is_double) is generated
// exactly as double (SSE scalar double), so it maps to TY_DOUBLE.
// An 8-byte vector moves like a double too.
static TypeKind fpk(Type *t) {
  if (t->kind == TY_VECTOR && t->size == 8)
    return TY_DOUBLE;
  return t->kind == TY_LDOUBLE && target.long_double_is_double ? TY_DOUBLE : t->kind;
}
static bool is_fp(Type *t) {
  return t->kind == TY_FLOAT || t->kind == TY_DOUBLE || t->kind == TY_LDOUBLE || t->kind == TY_VECTOR;
}
static bool is_ldbl(Type *t) { return fpk(t) == TY_LDOUBLE; }
static bool is_agg(Type *t) { return t->kind == TY_STRUCT || t->kind == TY_UNION; }
// Pointers and bool count as unsigned.
static bool is_unsigned_ty(Type *t) {
  return t->kind == TY_BOOL || t->kind == TY_PTR || t->kind == TY_ARRAY || t->is_unsigned;
}

// Unsignedness of a binary comparison or division after the usual conversions.
static bool common_unsigned(Type *a, Type *b) {
  int s = MAX(a->size, b->size);
  return (a->size == s && is_unsigned_ty(a)) || (b->size == s && is_unsigned_ty(b));
}

static int64_t temp_disp(int k) { return -(locals_size + 16 * (int64_t)(k + 1)); }

// Reserve a spill slot (not written); returns its index for temp_disp().
static int push_slot(void) {
  int k = returns_twice_fn ? slot_next++ : depth;
  depth++;
  if (depth > max_depth)
    max_depth = depth;
  if (returns_twice_fn && slot_next > max_depth)
    max_depth = slot_next;
  return k;
}

// Spill rax / xmm0 into a new temporary; returns its index.
static int push_rax(void) {
  int k = push_slot();
  enc_store(code, 8, rm_mem(RBP, temp_disp(k)), RAX);
  return k;
}

static int push_xmm0(void) {
  int k = push_slot();
  enc_movups_store(code, rm_mem(RBP, temp_disp(k)), 0);
  return k;
}

// Spill a value of type t in xmm0, or ymm0. That takes two slots; the caller restores
// depth, not pop_temp.
static int push_vec(Type *t) {
  if (t->size != 32)
    return push_xmm0();
  push_slot();
  int k = push_slot();       // the lower address
  enc_store_vec(code, rm_mem(RBP, temp_disp(k)), 0, t);
  return k;
}

// Spill the __int128 value in rax:rdx (low, high) into a new temporary.
static int push_pair(void) {
  int k = push_slot();
  enc_store(code, 8, rm_mem(RBP, temp_disp(k)), RAX);
  enc_store(code, 8, rm_mem(RBP, temp_disp(k) + 8), RDX);
  return k;
}

static void pop_temp(int k) {
  (void)k;
  depth--;
}

static int64_t align_up(int64_t n, int64_t a) { return (n + a - 1) / a * a; }

// Allocate frame space below the current locals; returns its rbp offset.
static int64_t alloc_frame(int64_t size, int64_t align) {
  if (align < 1)
    align = 1;
  locals_size = (int64_t)align_to((uint64_t)(locals_size + size), (uint64_t)align);
  return -locals_size;
}

static bool is_overaligned(Obj *v) {
  int a = MAX(v->ty->align, v->align);
  return v->is_local && v->offset < 0 && a > 16;
}

// SysV classification of a value (psABI 3.2.3).
// CL_X87 / CL_X87UP: the two halves of an x87 long double (x86_64 Linux only).
// CL_SSEUP: the upper half of the register of the CL_SSE before it.
// CL_MEM is a merged class that forces the whole value into memory.
typedef enum { CL_NONE, CL_INT, CL_SSE, CL_SSEUP, CL_X87, CL_X87UP, CL_MEM } EightClass;
typedef struct {
  bool mem;        // MEMORY class: passed/returned in memory
  int n;           // eightbytes (0 for empty aggregates and void)
  EightClass cls[4];
  bool wide;       // a single SSE register holds all 16 bytes (binary128 long double), or 32 with AVX
  bool x87;        // x87 long double (scalar, or a struct whose only class is X87/X87UP):
                   // passed in memory, returned in st(0)
  bool x87_pair;   // x87 long double _Complex: passed in memory, returned in st(0) and st(1)
} ArgClass;

static bool is_x87_class(EightClass c) { return c == CL_X87 || c == CL_X87UP; }

// psABI 3.2.3 merge of two classes of one eightbyte.
static void merge_class(EightClass *slot, EightClass c) {
  EightClass s = *slot;
  if (c == CL_NONE || s == c)
    return;
  if (s == CL_NONE)
    *slot = c;
  else if (s == CL_MEM || c == CL_MEM)
    *slot = CL_MEM;
  else if (s == CL_INT || c == CL_INT)
    *slot = CL_INT;
  else if (is_x87_class(s) || is_x87_class(c))
    *slot = CL_MEM;
  else
    *slot = CL_SSE;
}

static void classify_into(Type *t, int64_t base, ArgClass *c) {
  if (c->mem)
    return;
  switch (t->kind) {
  case TY_STRUCT:
  case TY_UNION:
    for (Member *m = t->members; m; m = m->next) {
      if (!m->ty || m->ty->size <= 0)
        continue;
      int64_t off = base + m->offset;
      if (!m->is_bitfield && m->ty->align > 0 && off % m->ty->align != 0) {
        c->mem = true;
        return;
      }
      classify_into(m->ty, off, c);
    }
    return;
  case TY_ARRAY: {
    if (!t->base || t->base->size <= 0)
      return;
    for (int64_t i = 0; i < t->array_len; i++)
      classify_into(t->base, base + i * t->base->size, c);
    return;
  }
  case TY_HALF:
  case TY_FLOAT:
  case TY_DOUBLE:
    merge_class(&c->cls[base / 8 % 4], CL_SSE);
    return;
  case TY_LDOUBLE:
    if (target.long_double_is_quad) {
      merge_class(&c->cls[0], CL_SSE);
      merge_class(&c->cls[1], CL_SSEUP);
    } else if (base != 0) {
      c->mem = true;   // long double is 16-aligned, so this cannot happen
    } else {
      merge_class(&c->cls[0], CL_X87);
      merge_class(&c->cls[1], CL_X87UP);
    }
    return;
  case TY_VECTOR:
    if (base % MAX(t->size, 16) + t->size > MAX(t->size, 16)) {
      c->mem = true;
      return;
    }
    merge_class(&c->cls[base / 8 % 4], CL_SSE);
    for (int i = 8; i < t->size; i += 8)
      merge_class(&c->cls[(base + i) / 8 % 4], CL_SSEUP);
    return;
  case TY_INT128:
    merge_class(&c->cls[0], CL_INT);
    merge_class(&c->cls[1], CL_INT);
    return;
  default:
    merge_class(&c->cls[base / 8 % 4], CL_INT);
    return;
  }
}

// psABI cleanup after merging (x87 only): an X87UP must follow an X87, an X87
// that is not followed by X87UP, or any MEMORY eightbyte, makes the whole value
// MEMORY. A value of exactly {X87, X87UP} is an x87 long double.
static void classify_x87(ArgClass *c) {
  for (int i = 0; i < c->n; i++) {
    EightClass k = c->cls[i];
    bool bad = k == CL_MEM ||
               (k == CL_X87UP && (i == 0 || c->cls[i - 1] != CL_X87)) ||
               (k == CL_X87 && (i + 1 >= c->n || c->cls[i + 1] != CL_X87UP));
    if (bad) {
      c->mem = true;
      return;
    }
  }
  if (c->n == 2 && c->cls[0] == CL_X87)
    c->x87 = true;
}

static ArgClass classify(Type *t) {
  ArgClass c = {0};
  if (t->kind == TY_VOID)
    return c;
  if (fpk(t) == TY_LDOUBLE) {
    c.n = 1;
    c.cls[0] = CL_SSE;
    c.wide = true;
    if (!target.long_double_is_quad) {
      c.n = 2;
      c.cls[0] = CL_X87;
      c.cls[1] = CL_X87UP;
      c.wide = false;
      c.x87 = true;
    }
    return c;
  }
  if (t->kind == TY_INT128) {
    // Two INTEGER eightbytes (as a struct of two longs); rax:rdx on return.
    c.n = 2;
    c.cls[0] = c.cls[1] = CL_INT;
    return c;
  }
  if (!is_agg(t)) {
    c.wide = t->kind == TY_VECTOR && t->size >= 16;
    c.n = 1;
    c.cls[0] = is_fp(t) ? CL_SSE : CL_INT;
    return c;
  }
  if (t->size <= 0)
    return c;
  if (t->size == 32 && vex) {      // one ymm register?
    classify_into(t, 0, &c);
    if (!c.mem && c.cls[0] == CL_SSE && c.cls[1] == CL_SSEUP && c.cls[2] == CL_SSEUP && c.cls[3] == CL_SSEUP) {
      c.n = 1;
      c.wide = true;
      return c;
    }
    c = (ArgClass){0};
  }
  if (t->size > 16) {
    c.mem = true;
    c.x87_pair = t->is_complex && t->base->kind == TY_LDOUBLE && !target.long_double_is_quad;
    return c;
  }
  classify_into(t, 0, &c);
  if (c.mem)
    return c;
  c.n = (t->size + 7) / 8;
  for (int i = 0; i < c.n; i++)
    if (c.cls[i] == CL_NONE)
      c.cls[i] = CL_SSE;   // padding-only eightbyte
  c.wide = c.n == 2 && c.cls[0] == CL_SSE && c.cls[1] == CL_SSEUP;
  if (!target.long_double_is_quad)
    classify_x87(&c);
  return c;
}

// Number of integer and SSE registers a register-passed value needs.
static void regs_needed(ArgClass c, int *ng, int *ns) {
  *ng = *ns = 0;
  if (c.wide) {
    *ns = 1;
    return;
  }
  for (int i = 0; i < c.n; i++) {
    if (c.cls[i] == CL_INT)
      (*ng)++;
    else
      (*ns)++;
  }
}

#define NUM_SSE_ARG_REGS 8

// Decide where one argument goes. *gp / *sse are the registers used so far.
// Integer argument registers in call order.
static const int arg_gp_regs[6] = {RDI, RSI, RDX, RCX, R8, R9};

// Decide whether a value fits in the remaining argument registers.
// Returns true when the value is passed in registers.
static bool place_in_regs(ArgClass c, int *gp, int *sse) {
  if (c.mem || c.n == 0 || c.x87)
    return false;
  int ng, ns;
  regs_needed(c, &ng, &ns);
  if (*gp + ng > 6 || *sse + ns > NUM_SSE_ARG_REGS)
    return false;
  *gp += ng;
  *sse += ns;
  return true;
}

// Stack slot size of a value passed on the stack.
static int64_t stack_slot_size(Type *t) {
  if (is_agg(t))
    return align_up(t->size, 8);
  return (fpk(t) == TY_LDOUBLE || t->kind == TY_INT128 || t->kind == TY_VECTOR) ? MAX(t->size, 8) : 8;
}

// Alignment of a stack-passed argument: its full type alignment (attributes
// included, so aligned(32) gives 32), and at least 8. Like GCC, this is not
// capped at 16 and is measured from the start of the stack argument area.
static int64_t stack_slot_align(Type *t) {
  if (fpk(t) == TY_LDOUBLE)
    return 16;
  if (t->kind == TY_VECTOR)
    return t->size;   // whatever its typedef says
  return MAX(8, t->align);
}

// Byte layout of a MEMORY-class or non-fitting argument in the stack area.
static int64_t place_on_stack(Type *t, int64_t *used) {
  int64_t off = (int64_t)align_to((uint64_t)*used, (uint64_t)stack_slot_align(t));
  *used = off + stack_slot_size(t);
  return off;
}

// Microsoft x64 calling convention (target.ms_abi, Windows). Every argument
// takes one 8-byte slot by position: slots 0-3 travel in rcx, rdx, r8, r9 (or
// xmm0-xmm3 for floating values; a variadic or unprototyped call puts a
// floating value in both), the rest on the stack above the 32-byte home area
// that the caller always reserves. Scalars other than __int128 and aggregates
// of 1, 2, 4 or 8 bytes are passed as an integer of that size; anything else
// is passed as a pointer to a 16-byte aligned copy made by the caller. A
// result of that kind is written through a hidden pointer passed in slot 0
// (rcx) and returned in rax; __int128 results come back in xmm0 (as GCC does);
// small aggregates in rax. rdi, rsi, rbx, rbp, r12-r15 and xmm6-xmm15 are
// callee-saved. No red zone; frames and alloca touch every new 4 KiB page.
static const int ms_gp_regs[4] = {RCX, RDX, R8, R9};

static bool ms_by_value(Type *t) {
  if (is_agg(t))
    return t->size == 1 || t->size == 2 || t->size == 4 || t->size == 8;
  return t->kind != TY_INT128 && !(t->kind == TY_VECTOR && t->size > 8);
}

// Whether a value travels in an xmm register: 8-byte vectors do not.
static bool ms_in_xmm(Type *t) { return is_fp(t) && t->kind != TY_VECTOR; }

// Aggregate results that need the hidden result pointer, for either ABI.
static bool ret_in_mem(Type *t) {
  if (target.ms_abi)
    return is_agg(t) && !ms_by_value(t);
  ArgClass c = classify(t);
  return c.mem && !c.x87_pair;
}

// ===========================================================================
// 4. Loads, stores, normalization, copies and conversions
// ===========================================================================

static void copy_mem(int dbase, int64_t ddisp, int sbase, int64_t sdisp, int64_t size);
static void fp_to_bool(Type *t);

// Re-establish the canonical 64-bit form of the value in rax for type t.
static void normalize(Type *t) {
  switch (t->kind) {
  case TY_BOOL:
    enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
    return;
  case TY_CHAR: case TY_SHORT: case TY_INT: case TY_LONG: case TY_LLONG: case TY_ENUM:
    break;
  default:
    return;
  }
  bool sign = !is_unsigned_ty(t);
  if (t->size == 1)
    enc_extend(code, 1, sign, sign, RAX, rm_reg(RAX));
  else if (t->size == 2)
    enc_extend(code, 2, sign, sign, RAX, rm_reg(RAX));
  else if (t->size == 4) {
    if (sign)
      enc_extend(code, 4, true, true, RAX, rm_reg(RAX));
    else
      enc_mov_rr(code, 4, RAX, RAX);
  }
}

// Zero-extending load of an integer of `sz` bytes at mem into dst.
static void load_zext(int sz, int dst, Rm mem) {
  if (sz == 1 || sz == 2)
    enc_extend(code, sz, false, false, dst, mem);
  else
    enc_load(code, sz, dst, mem);
}

// rax holds an address; replace it with the value of type t (rax or xmm0).
static void load(Type *t) {
  switch (fpk(t)) {
  case TY_ARRAY: case TY_VLA: case TY_STRUCT: case TY_UNION: case TY_FUNC: case TY_VOID:
    return;
  case TY_FLOAT:
    enc_sse(code, PFX_F3, false, 0x10, 0, rm_mem(RAX, 0));
    return;
  case TY_DOUBLE:
    enc_sse(code, PFX_F2, false, 0x10, 0, rm_mem(RAX, 0));
    return;
  case TY_LDOUBLE: case TY_VECTOR:
    enc_load_vec(code, 0, rm_mem(RAX, 0), t);
    return;
  case TY_INT128:
    enc_load(code, 8, RDX, rm_mem(RAX, 8));   // high half first: rax is the base
    enc_load(code, 8, RAX, rm_mem(RAX, 0));
    return;
  default:
    break;
  }
  if (t->size == 8) {
    enc_load(code, 8, RAX, rm_mem(RAX, 0));
    return;
  }
  if (t->size == 4 && !is_unsigned_ty(t)) {
    enc_extend(code, 4, true, true, RAX, rm_mem(RAX, 0));
    return;
  }
  if (t->size == 4) {
    enc_load(code, 4, RAX, rm_mem(RAX, 0));
    return;
  }
  enc_extend(code, t->size, !is_unsigned_ty(t), true, RAX, rm_mem(RAX, 0));
}

// Store the value in rax / xmm0 to the address in rdi.
static void store(Type *t) {
  switch (fpk(t)) {
  case TY_FLOAT:
    enc_sse(code, PFX_F3, false, 0x11, 0, rm_mem(RDI, 0));
    return;
  case TY_DOUBLE:
    enc_sse(code, PFX_F2, false, 0x11, 0, rm_mem(RDI, 0));
    return;
  case TY_LDOUBLE: case TY_VECTOR:
    enc_store_vec(code, rm_mem(RDI, 0), 0, t);
    return;
  case TY_STRUCT: case TY_UNION:
    copy_mem(RDI, 0, RAX, 0, t->size);
    return;
  case TY_INT128:
    enc_store(code, 8, rm_mem(RDI, 0), RAX);
    enc_store(code, 8, rm_mem(RDI, 8), RDX);
    return;
  default:
    enc_store(code, t->size, rm_mem(RDI, 0), RAX);
    return;
  }
}

// Copy `size` bytes from [sbase+sdisp] to [dbase+ddisp]. Clobbers r10 (small
// copies) or rsi/rdi/rcx (large copies). Bases must not be rsi, rcx or r10.
static void copy_mem(int dbase, int64_t ddisp, int sbase, int64_t sdisp, int64_t size) {
  if (size <= 0)
    return;
  if (size <= 64) {
    int64_t off = 0;
    while (size - off >= 8) {
      enc_load(code, 8, R10, rm_mem(sbase, sdisp + off));
      enc_store(code, 8, rm_mem(dbase, ddisp + off), R10);
      off += 8;
    }
    if (size - off >= 4) {
      enc_load(code, 4, R10, rm_mem(sbase, sdisp + off));
      enc_store(code, 4, rm_mem(dbase, ddisp + off), R10);
      off += 4;
    }
    if (size - off >= 2) {
      enc_load(code, 2, R10, rm_mem(sbase, sdisp + off));
      enc_store(code, 2, rm_mem(dbase, ddisp + off), R10);
      off += 2;
    }
    if (size - off >= 1) {
      enc_load(code, 1, R10, rm_mem(sbase, sdisp + off));
      enc_store(code, 1, rm_mem(dbase, ddisp + off), R10);
    }
    return;
  }
  enc_lea(code, RSI, rm_mem(sbase, sdisp));
  enc_lea(code, RDI, rm_mem(dbase, ddisp));
  enc_mov_imm(code, RCX, size);
  enc_rep_movsb(code);
}

// x87 conversions (long double is the 80-bit format, used when
// !target.long_double_is_quad). Scratch layout while converting, relative to
// scratch_off: +0 value / result (16 bytes), +8 saved control word,
// +10 control word with truncation, +12 a float constant (2^63 or 2^64).

// Store the x87 top of stack (ST(0), popped) as a long double into xmm0. The
// 6 padding bytes are zeroed so the value is deterministic.
static void x87_pop_to_xmm0(void) {
  enc_mov_imm(code, RCX, 0);
  enc_store(code, 8, rm_mem(RBP, scratch_off + 8), RCX);
  enc_fstp_m80(code, rm_mem(RBP, scratch_off));
  enc_movups_load(code, 0, rm_mem(RBP, scratch_off));
}

// xmm0 (float, double or long double in x87 format) to ST(0) of the x87 stack.
static void x87_push_from_xmm0(TypeKind kind) {
  if (kind == TY_LDOUBLE) {
    enc_movups_store(code, rm_mem(RBP, scratch_off), 0);
    enc_fld_m80(code, rm_mem(RBP, scratch_off));
  } else if (kind == TY_FLOAT) {
    enc_sse(code, PFX_F3, false, 0x11, 0, rm_mem(RBP, scratch_off));
    enc_fld_m32(code, rm_mem(RBP, scratch_off));
  } else {
    enc_sse(code, PFX_F2, false, 0x11, 0, rm_mem(RBP, scratch_off));
    enc_fld_m64(code, rm_mem(RBP, scratch_off));
  }
}

// Long double (x87) in xmm0 -> int64 in rax, truncating toward zero. Unsigned
// values >= 2^63 are handled by subtracting 2^63 and flipping the top bit.
static void x87_ldbl_to_int64(bool uns) {
  x87_push_from_xmm0(TY_LDOUBLE);
  enc_fnstcw(code, rm_mem(RBP, scratch_off + 8));
  enc_load(code, 2, RAX, rm_mem(RBP, scratch_off + 8));
  enc_alu_ri(code, ALU_OR, 4, rm_reg(RAX), 0x0C00); // RC = truncate
  enc_store(code, 2, rm_mem(RBP, scratch_off + 10), RAX);
  enc_fldcw(code, rm_mem(RBP, scratch_off + 10));
  if (uns) {
    int big = new_label();
    int done = new_label();
    enc_mov_imm(code, RAX, 0x5f000000); // float 2^63
    enc_store(code, 4, rm_mem(RBP, scratch_off + 12), RAX);
    enc_fld_m32(code, rm_mem(RBP, scratch_off + 12)); // ST0 = 2^63, ST1 = value
    enc_fucomip(code, 1);                               // compare 2^63 with value, pop
    emit_jcc(CC_BE, big);                               // 2^63 <= value
    enc_fistp_m64(code, rm_mem(RBP, scratch_off));
    enc_load(code, 8, RAX, rm_mem(RBP, scratch_off));
    emit_jmp(done);
    define_label(big);
    enc_fld_m32(code, rm_mem(RBP, scratch_off + 12));
    enc_fsubp(code);                                    // value - 2^63
    enc_fistp_m64(code, rm_mem(RBP, scratch_off));
    enc_load(code, 8, RAX, rm_mem(RBP, scratch_off));
    enc_mov_imm(code, RCX, (int64_t)0x8000000000000000ULL);
    enc_alu_rr(code, ALU_XOR, 8, RAX, RCX);
    define_label(done);
  } else {
    enc_fistp_m64(code, rm_mem(RBP, scratch_off));
    enc_load(code, 8, RAX, rm_mem(RBP, scratch_off));
  }
  enc_fldcw(code, rm_mem(RBP, scratch_off + 8)); // restore the control word
}

// int64 in rax (unsigned if `uns`) -> long double in xmm0 (x87 format).
static void x87_int64_to_ldbl(bool uns) {
  enc_store(code, 8, rm_mem(RBP, scratch_off), RAX);
  enc_fild_m64(code, rm_mem(RBP, scratch_off));
  if (uns) {
    // fild reads the value as signed; a set sign bit means the value is
    // (value - 2^64), so add 2^64 back (exact in the 64-bit significand).
    int done = new_label();
    enc_test_rr(code, 8, RAX, RAX);
    emit_jcc(CC_NS, done);
    enc_mov_imm(code, RCX, 0x5f800000); // float 2^64
    enc_store(code, 4, rm_mem(RBP, scratch_off + 12), RCX);
    enc_fld_m32(code, rm_mem(RBP, scratch_off + 12));
    enc_faddp(code);
    define_label(done);
  }
  x87_pop_to_xmm0();
}

// MS ABI call of an __int128 runtime helper (libgcc convention on Windows):
// each __int128 operand is passed by pointer to a copy, a floating operand in
// xmm0, and an __int128 result comes back in xmm0, moved here to rax:rdx.
// The operands: npairs = 0 (a float/double in xmm0), 1 (rax:rdx) or 2
// (rax:rdx and r8:r9).
static void ms_i128_call(char *name, int npairs, bool ret_i128) {
  enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), 64);   // home area, then the copies
  if (npairs >= 1) {
    enc_store(code, 8, rm_mem(RSP, 32), RAX);
    enc_store(code, 8, rm_mem(RSP, 40), RDX);
    enc_lea(code, RCX, rm_mem(RSP, 32));
  }
  if (npairs >= 2) {
    enc_store(code, 8, rm_mem(RSP, 48), R8);
    enc_store(code, 8, rm_mem(RSP, 56), R9);
    enc_lea(code, RDX, rm_mem(RSP, 48));
  }
  size_t at = enc_call(code);
  reloc(at, R_X86_64_PLT32, name, -4);
  enc_alu_ri(code, ALU_ADD, 8, rm_reg(RSP), 64);
  if (ret_i128) {
    enc_movups_store(code, rm_mem(RBP, scratch_off), 0);
    enc_load(code, 8, RAX, rm_mem(RBP, scratch_off));
    enc_load(code, 8, RDX, rm_mem(RBP, scratch_off + 8));
  }
}

// Convert the value in rax / xmm0 from type `from` to type `to`.
static void convert_fp_to_int(Type *from, Type *to) {
  if (fpk(from) == TY_LDOUBLE) {
    if (!target.long_double_is_quad) {
      x87_ldbl_to_int64(is_unsigned_ty(to) && to->size == 8);
      normalize(to);
      return;
    }
    call_rt(is_unsigned_ty(to) ? "__fixunstfdi" : "__fixtfdi");
    normalize(to);
    return;
  }
  bool sd = fpk(from) == TY_DOUBLE;
  if (is_unsigned_ty(to) && to->size == 8) {
    // Values >= 2^63 are converted after subtracting 2^63 and flipping the top bit.
    int big = new_label();
    int done = new_label();
    enc_mov_imm(code, RAX, sd ? 0x43E0000000000000LL : 0x5F000000LL);
    if (sd)
      enc_movq_xg(code, true, 1, RAX);
    else
      enc_movq_xg(code, false, 1, RAX);
    enc_sse(code, sd ? PFX_66 : 0, false, 0x2E, 0, rm_reg(1)); // ucomisd/ucomiss xmm0, xmm1
    emit_jcc(CC_AE, big);
    enc_sse(code, sd ? PFX_F2 : PFX_F3, true, 0x2C, RAX, rm_reg(0)); // cvtt* rax, xmm0
    emit_jmp(done);
    define_label(big);
    enc_sse(code, sd ? PFX_F2 : PFX_F3, false, 0x5C, 0, rm_reg(1)); // sub xmm0, xmm1
    enc_sse(code, sd ? PFX_F2 : PFX_F3, true, 0x2C, RAX, rm_reg(0));
    enc_mov_imm(code, RCX, (int64_t)0x8000000000000000ULL);
    enc_alu_rr(code, ALU_XOR, 8, RAX, RCX);
    define_label(done);
    return;
  }
  // Targets narrower than int, and signed int, convert through the 32-bit cvtt
  // form (out-of-range inputs give 0x80000000 "integer indefinite", then
  // truncate), as gcc and clang do. unsigned int keeps the 64-bit form.
  bool wide = to->size > 4 || (to->size == 4 && is_unsigned_ty(to));
  enc_sse(code, sd ? PFX_F2 : PFX_F3, wide, 0x2C, RAX, rm_reg(0));
  normalize(to);
}

static void convert_int_to_fp(Type *from, Type *to) {
  bool uns64 = is_unsigned_ty(from) && from->size == 8;
  if (fpk(to) == TY_LDOUBLE) {
    if (!target.long_double_is_quad) {
      x87_int64_to_ldbl(uns64);
      return;
    }
    enc_mov_rr(code, 8, RDI, RAX);
    call_rt(uns64 ? "__floatunditf" : "__floatditf");
    return;
  }
  bool sd = fpk(to) == TY_DOUBLE;
  uint8_t pfx = sd ? PFX_F2 : PFX_F3;
  if (!uns64) {
    enc_sse(code, pfx, true, 0x2A, 0, rm_reg(RAX));
    return;
  }
  // Unsigned 64-bit: halve (keeping the low bit for rounding), convert, double.
  int big = new_label();
  int done = new_label();
  enc_test_rr(code, 8, RAX, RAX);
  emit_jcc(CC_S, big);
  enc_sse(code, pfx, true, 0x2A, 0, rm_reg(RAX));
  emit_jmp(done);
  define_label(big);
  enc_mov_rr(code, 8, RCX, RAX);
  enc_shift_imm(code, SHIFT_SHR, true, RCX, 1);
  enc_alu_ri(code, ALU_AND, 4, rm_reg(RAX), 1);
  enc_alu_rr(code, ALU_OR, 8, RCX, RAX);
  enc_sse(code, pfx, true, 0x2A, 0, rm_reg(RCX));
  enc_sse(code, pfx, false, 0x58, 0, rm_reg(0)); // add xmm0, xmm0
  define_label(done);
}

// Conversions with an __int128 end. An __int128 is rax:rdx; a 64-bit integer
// is rax alone, extended here to the high half by its own signedness.
static void convert_i128(Type *from, Type *to) {
  if (to->kind == TY_INT128) {
    if (fpk(from) == TY_LDOUBLE)
      error("internal error: __int128 from long double is not supported yet");
    if (is_fp(from)) {
      bool uns = is_unsigned_ty(to), sd = fpk(from) == TY_DOUBLE;
      if (target.ms_abi) {
        ms_i128_call(sd ? (uns ? "__fixunsdfti" : "__fixdfti") : (uns ? "__fixunssfti" : "__fixsfti"),
                     0, true);
        return;
      }
      if (sd)
        call_rt(uns ? "__fixunsdfti" : "__fixdfti");
      else
        call_rt(uns ? "__fixunssfti" : "__fixsfti");
      return;
    }
    if (from->kind == TY_INT128)
      return;
    if (is_unsigned_ty(from)) {
      enc_alu_rr(code, ALU_XOR, 4, RDX, RDX);
    } else {
      enc_mov_rr(code, 8, RDX, RAX);
      enc_shift_imm(code, SHIFT_SAR, true, RDX, 63);
    }
    return;
  }
  // from is __int128 and to is a floating type.
  if (fpk(to) == TY_LDOUBLE)
    error("internal error: __int128 to long double is not supported yet");
  if (target.ms_abi) {
    bool uns = is_unsigned_ty(from);
    ms_i128_call(fpk(to) == TY_DOUBLE ? (uns ? "__floatuntidf" : "__floattidf")
                                      : (uns ? "__floatuntisf" : "__floattisf"), 1, false);
    return;
  }
  enc_mov_rr(code, 8, RDI, RAX);
  enc_mov_rr(code, 8, RSI, RDX);
  bool uns = is_unsigned_ty(from);
  if (fpk(to) == TY_DOUBLE)
    call_rt(uns ? "__floatuntidf" : "__floattidf");
  else
    call_rt(uns ? "__floatuntisf" : "__floattisf");
}

// Convert between types; the value is in rax (integers, pointers) or xmm0.
static void convert(Type *from, Type *to) {
  if (from->kind == TY_VECTOR || to->kind == TY_VECTOR)
    return;   // vector.c leaves only those that change nothing
  if (to->kind == TY_VOID || is_agg(to))
    return;
  if (to->kind == TY_INT128 || (from->kind == TY_INT128 && is_fp(to))) {
    convert_i128(from, to);
    return;
  }
  if (to->kind == TY_BOOL) {
    if (is_fp(from)) {
      fp_to_bool(from);
      return;
    }
    if (from->kind == TY_INT128)
      enc_alu_rr(code, ALU_OR, 8, RAX, RDX);   // nonzero in either half
    enc_test_rr(code, 8, RAX, RAX);
    enc_setcc(code, CC_NE, RAX);
    enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
    return;
  }
  bool ff = is_fp(from), tf = is_fp(to);
  if (ff && tf) {
    if (fpk(from) == fpk(to))
      return;
    if (!target.long_double_is_quad && (fpk(from) == TY_LDOUBLE || fpk(to) == TY_LDOUBLE)) {
      // x87 long double: load the source onto the x87 stack, store it as the
      // target format (rounded per the control word), reload into xmm0.
      x87_push_from_xmm0(from->kind);
      if (fpk(to) == TY_LDOUBLE) {
        x87_pop_to_xmm0();
      } else if (to->kind == TY_FLOAT) {
        enc_fstp_m32(code, rm_mem(RBP, scratch_off));
        enc_sse(code, PFX_F3, false, 0x10, 0, rm_mem(RBP, scratch_off));
      } else {
        enc_fstp_m64(code, rm_mem(RBP, scratch_off));
        enc_sse(code, PFX_F2, false, 0x10, 0, rm_mem(RBP, scratch_off));
      }
      return;
    }
    if (from->kind == TY_FLOAT && fpk(to) == TY_DOUBLE)
      enc_sse(code, PFX_F3, false, 0x5A, 0, rm_reg(0));
    else if (fpk(from) == TY_DOUBLE && to->kind == TY_FLOAT)
      enc_sse(code, PFX_F2, false, 0x5A, 0, rm_reg(0));
    else if (fpk(to) == TY_LDOUBLE)
      call_rt(from->kind == TY_FLOAT ? "__extendsftf2" : "__extenddftf2");
    else
      call_rt(to->kind == TY_FLOAT ? "__trunctfsf2" : "__trunctfdf2");
    return;
  }
  if (ff) {
    convert_fp_to_int(from, to);
    return;
  }
  if (tf) {
    convert_int_to_fp(from, to);
    return;
  }
  if (to->kind == TY_PTR || to->kind == TY_FUNC || to->kind == TY_ARRAY)
    return;
  normalize(to);
}

// rax = (xmm0 != 0) as 0/1 for float, double or long double.
static void fp_to_bool(Type *t) {
  if (fpk(t) == TY_LDOUBLE && !target.long_double_is_quad) {
    // x87: compare x with 0 (NaN is unordered, so it counts as true).
    enc_movups_store(code, rm_mem(RBP, scratch_off), 0);
    enc_fldz(code);                                  // st0 = 0
    enc_fld_m80(code, rm_mem(RBP, scratch_off));     // st0 = x, st1 = 0
    enc_fucomip(code, 1);                            // x vs 0, pop
    enc_fstp_st(code, 0);                            // pop 0
    enc_setcc(code, CC_NE, RAX);
    enc_setcc(code, CC_P, RCX);
    enc_alu_rr(code, ALU_OR, 1, RAX, RCX);
    enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
    return;
  }
  if (fpk(t) == TY_LDOUBLE) {
    enc_sse(code, 0, false, 0x57, 1, rm_reg(1)); // xorps xmm1, xmm1
    call_rt("__netf2");
    enc_alu_ri(code, ALU_CMP, 4, rm_reg(RAX), 0);
    enc_setcc(code, CC_NE, RAX);
    enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
    return;
  }
  bool sd = fpk(t) == TY_DOUBLE;
  enc_sse(code, 0, false, 0x57, 1, rm_reg(1)); // xorps xmm1, xmm1
  enc_sse(code, sd ? PFX_66 : 0, false, 0x2E, 0, rm_reg(1)); // ucomis xmm0, xmm1
  enc_setcc(code, CC_NE, RAX);
  enc_setcc(code, CC_P, RCX);
  enc_alu_rr(code, ALU_OR, 1, RAX, RCX);
  enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
}

// ===========================================================================
// 5. Addresses, constants and expressions
// ===========================================================================

// Pointer arithmetic is already scaled by type.c, so plain integer ops apply.

static void gen_expr(Node *n);
static void gen_stmt(Node *n);
static void gen_funcall(Node *n);
static void gen_builtin(Node *n);
static void gen_atomic(Node *n);
static void gen_va_arg(Node *n);
static void gen_va_start(Node *n);

static bool is_local_binding(Obj *v) {
  if (startswith(obj_symbol_name(v), ".L"))
    return true;
  if (!target.pic)
    return true;   // no GOT (Windows: the PE linker resolves every address)
  return v->is_definition && (v->is_static || v->is_hidden || v->is_protected || exe_variable(v));
}

// Address of a global function or variable into rax.
static void gen_global_addr(Obj *v) {
  char *name = obj_symbol_name(v);
  if (v->is_tls) {
    // data16 lea sym@tlsgd(%rip), %rdi; data16 data16 rex.W call __tls_get_addr@PLT
    buf_u8(code, 0x66);
    buf_u8(code, 0x48);
    buf_u8(code, 0x8D);
    buf_u8(code, 0x3D);
    size_t at = code->len;
    buf_u32(code, 0);
    reloc(at, R_X86_64_TLSGD, name, -4);
    buf_u8(code, 0x66);
    buf_u8(code, 0x66);
    buf_u8(code, 0x48);
    buf_u8(code, 0xE8);
    at = code->len;
    buf_u32(code, 0);
    reloc(at, R_X86_64_PLT32, "__tls_get_addr", -4);
    return;
  }
  if (is_local_binding(v)) {
    size_t at = enc_lea(code, RAX, rm_rip());
    reloc(at, R_X86_64_PC32, name, -4);
  } else {
    size_t at = enc_load(code, 8, RAX, rm_rip());
    reloc(at, R_X86_64_REX_GOTPCRELX, name, -4);
  }
}

// Loads the address of local v into reg. Over-aligned locals and VLAs keep a
// pointer in their frame slot (the object itself lives in an aligned region),
// so their address is read from that slot, never computed from rbp.
static void local_lea(int reg, Obj *v) {
  if (v->ty->kind == TY_VLA || is_overaligned(v))
    enc_load(code, 8, reg, rm_mem(RBP, v->offset));
  else
    enc_lea(code, reg, rm_mem(RBP, v->offset));
}

static void local_addr(Obj *v) { local_lea(RAX, v); }

// Address of an lvalue (or of a struct/union-valued expression) into rax.
static void gen_addr(Node *n) {
  switch (n->kind) {
  case ND_VAR:
    if (n->var->is_local)
      local_addr(n->var);
    else
      gen_global_addr(n->var);
    return;
  case ND_VLA_PTR:
    // The VLA's pointer slot itself (see Node in andoc.h).
    enc_lea(code, RAX, rm_mem(RBP, n->var->offset));
    return;
  case ND_DEREF:
    gen_expr(n->lhs);
    return;
  case ND_MEMBER:
    gen_addr(n->lhs);
    if (n->member->offset)
      enc_alu_ri(code, ALU_ADD, 8, rm_reg(RAX), n->member->offset);
    return;
  case ND_COMMA:
    gen_expr(n->lhs);
    gen_addr(n->rhs);
    return;
  default:
    if (is_agg(n->ty)) {
      gen_expr(n);   // struct values are represented by their address
      return;
    }
    error_tok(n->tok, "not an lvalue");
  }
}

// Constant bits of a long double in the target's format (lo, hi): IEEE
// binary128 for quad targets, x87 80-bit (zero-padded) for x86_64 Linux.
static void ldbl_bits(long double v, uint64_t *lo, uint64_t *hi) {
  uint8_t bytes[16];
  ldouble_target_bytes(v, bytes);
  memcpy(lo, bytes, 8);
  memcpy(hi, bytes + 8, 8);
}

static void gen_num(Node *n) {
  Type *t = n->ty;
  if (t->kind == TY_INT128) {
    // The node holds 64 bits: a signed type sign-extends them, unsigned zeroes.
    enc_mov_imm(code, RAX, n->val);
    enc_mov_imm(code, RDX, !is_unsigned_ty(t) && n->val < 0 ? -1 : 0);
  } else if (t->kind == TY_FLOAT) {
    enc_mov_imm(code, RAX, float_const_bits(nx(n)->fval));
    enc_movq_xg(code, false, 0, RAX);
  } else if (fpk(t) == TY_DOUBLE) {
    enc_mov_imm(code, RAX, (int64_t)double_const_bits(nx(n)->fval));
    enc_movq_xg(code, true, 0, RAX);
  } else if (fpk(t) == TY_LDOUBLE) {
    uint64_t lo, hi;
    if (!ldouble_literal_bits(n, &lo, &hi))
      ldbl_bits(nx(n)->fval, &lo, &hi);
    enc_mov_imm(code, RAX, (int64_t)lo);
    enc_store(code, 8, rm_mem(RBP, scratch_off), RAX);
    enc_mov_imm(code, RAX, (int64_t)hi);
    enc_store(code, 8, rm_mem(RBP, scratch_off + 8), RAX);
    enc_movups_load(code, 0, rm_mem(RBP, scratch_off));
  } else {
    enc_mov_imm(code, RAX, n->val);
    normalize(t);
  }
}

// Value of a bit-field: unit address in rax on entry, value in rax on exit.
static void bf_extend(int reg, int w, bool sign) {
  if (w >= 64)
    return;
  enc_shift_imm(code, SHIFT_SHL, true, reg, (uint8_t)(64 - w));
  enc_shift_imm(code, sign ? SHIFT_SAR : SHIFT_SHR, true, reg, (uint8_t)(64 - w));
}

// Bytes a bit-field occupies from its unit address. A packed field can
// overhang its declared type (e.g. unsigned b:30 at bit 4), so this can exceed
// sizeof(type) or reach past the structure; such fields are accessed byte by byte over exactly this span.
static int bf_span(Member *m) {
  return (m->bit_offset + m->bit_width + 7) / 8;
}

static bool bf_overhangs(Member *m) {
  return !m->bf_unit;
}

static void gen_bitfield_load(Node *n) {
  Member *m = n->member;
  gen_addr(n);
  if (!bf_overhangs(m)) {
    load_zext(m->bf_unit, RAX, rm_mem(RAX, 0));
    if (m->bit_offset)
      enc_shift_imm(code, SHIFT_SHR, true, RAX, (uint8_t)m->bit_offset);
    bf_extend(RAX, m->bit_width, !is_unsigned_ty(m->ty));
    return;
  }
  // Gather the span into rcx (bytes 0..7 little-endian), then shift out the
  // bit offset; a ninth byte, if any, supplies the top bits.
  int nb = bf_span(m);
  enc_mov_rr(code, 8, RDX, RAX);
  enc_alu_rr(code, ALU_XOR, 4, RCX, RCX);
  for (int i = MIN(nb, 8) - 1; i >= 0; i--) {
    enc_shift_imm(code, SHIFT_SHL, true, RCX, 8);
    load_zext(1, R8, rm_mem(RDX, i));
    enc_alu_rr(code, ALU_OR, 8, RCX, R8);
  }
  if (m->bit_offset)
    enc_shift_imm(code, SHIFT_SHR, true, RCX, (uint8_t)m->bit_offset);
  if (nb > 8) {
    // nb == 9 implies bit_offset >= 1, so the shift count is 1..63.
    load_zext(1, R8, rm_mem(RDX, 8));
    enc_shift_imm(code, SHIFT_SHL, true, R8, (uint8_t)(64 - m->bit_offset));
    enc_alu_rr(code, ALU_OR, 8, RCX, R8);
  }
  enc_mov_rr(code, 8, RAX, RCX);
  bf_extend(RAX, m->bit_width, !is_unsigned_ty(m->ty));
}

static void gen_bitfield_assign(Node *n) {
  Member *m = n->lhs->member;
  int sz = m->bf_unit, bo = m->bit_offset, w = m->bit_width;
  gen_addr(n->lhs);                 // storage unit address
  int ka = push_rax();
  gen_expr(n->rhs);                 // value in rax
  enc_mov_rr(code, 8, RSI, RAX);    // rsi: value
  enc_mov_rr(code, 8, RDX, RAX);    // rdx: value, shifted below
  enc_load(code, 8, RDI, rm_mem(RBP, temp_disp(ka)));
  pop_temp(ka);
  if (!bf_overhangs(m)) {
    uint64_t mask = (w >= 64 ? ~0ULL : ((1ULL << w) - 1)) << bo;
    load_zext(sz, RCX, rm_mem(RDI, 0));
    enc_mov_imm(code, R8, (int64_t)~mask);
    enc_alu_rr(code, ALU_AND, 8, RCX, R8);
    if (bo)
      enc_shift_imm(code, SHIFT_SHL, true, RDX, (uint8_t)bo);
    enc_mov_imm(code, R9, (int64_t)mask);
    enc_alu_rr(code, ALU_AND, 8, RDX, R9);
    enc_alu_rr(code, ALU_OR, 8, RCX, RDX);
    enc_store(code, sz, rm_mem(RDI, 0), RCX);
  } else {
    // Read-modify-write each byte of the span. Constant per byte: the field
    // bits it holds (bm) and the value's bit that lands on its bit 0 (sh).
    // Bits of rdx above the field never reach a byte mask, so no pre-masking.
    int nb = bf_span(m);
    for (int i = 0; i < nb; i++) {
      int lo = MAX(bo, 8 * i), hi = MIN(bo + w, 8 * i + 8);
      unsigned bm = ((1u << (hi - lo)) - 1) << (lo - 8 * i);
      int sh = 8 * i - bo;
      enc_mov_rr(code, 8, RCX, RDX);
      if (sh > 0)
        enc_shift_imm(code, SHIFT_SHR, true, RCX, (uint8_t)sh);
      else if (sh < 0)
        enc_shift_imm(code, SHIFT_SHL, true, RCX, (uint8_t)-sh);
      enc_alu_ri(code, ALU_AND, 8, rm_reg(RCX), (int64_t)bm);
      load_zext(1, R8, rm_mem(RDI, i));
      enc_alu_ri(code, ALU_AND, 4, rm_reg(R8), (int64_t)(~bm & 0xff));
      enc_alu_rr(code, ALU_OR, 8, R8, RCX);
      enc_store(code, 1, rm_mem(RDI, i), R8);
    }
  }
  enc_mov_rr(code, 8, RAX, RSI);
  bf_extend(RAX, w, !is_unsigned_ty(m->ty));
}

static void gen_assign(Node *n) {
  Node *l = n->lhs;
  if (l->kind == ND_MEMBER && l->member->is_bitfield) {
    gen_bitfield_assign(n);
    return;
  }
  gen_addr(l);
  int k = push_rax();
  gen_expr(n->rhs);
  enc_load(code, 8, RDI, rm_mem(RBP, temp_disp(k)));
  pop_temp(k);
  if (is_agg(l->ty)) {
    enc_mov_rr(code, 8, RDX, RDI);
    copy_mem(RDX, 0, RAX, 0, l->ty->size);
    enc_mov_rr(code, 8, RAX, RDX);
    return;
  }
  store(l->ty);
}

// rax = integer-valued truth of n (0 or 1 for float), then test the result.
static void gen_truth(Node *n) {
  gen_expr(n);
  if (is_fp(n->ty))
    fp_to_bool(n->ty);
  else if (n->ty->kind == TY_INT128)
    enc_alu_rr(code, ALU_OR, 8, RAX, RDX);   // zero iff both halves are zero
}

static void branch_if_zero(Node *n, int l) {
  gen_truth(n);
  enc_test_rr(code, 8, RAX, RAX);
  emit_jcc(CC_E, l);
}

static void branch_if_nonzero(Node *n, int l) {
  gen_truth(n);
  enc_test_rr(code, 8, RAX, RAX);
  emit_jcc(CC_NE, l);
}

// __int128 shift of rax:rdx by the count in r8. The count is taken modulo 128
// (out-of-range counts are undefined in C, so any stable choice is fine).
static void i128_shift(int kind, bool uns) {
  int big = new_label(), done = new_label();
  enc_mov_rr(code, 8, RCX, R8);
  enc_alu_ri(code, ALU_AND, 4, rm_reg(RCX), 127);
  enc_alu_ri(code, ALU_CMP, 4, rm_reg(RCX), 64);
  emit_jcc(CC_AE, big);
  if (kind == ND_SHL) {
    enc_shld_cl(code, rm_reg(RDX), RAX);      // hi = hi << c | lo >> (64 - c)
    enc_shift_cl(code, SHIFT_SHL, RAX);
  } else {
    enc_shrd_cl(code, rm_reg(RAX), RDX);      // lo = lo >> c | hi << (64 - c)
    enc_shift_cl(code, uns ? SHIFT_SHR : SHIFT_SAR, RDX);
  }
  emit_jmp(done);
  define_label(big);                          // c in 64..127: the low word moves up
  enc_alu_ri(code, ALU_SUB, 4, rm_reg(RCX), 64);
  if (kind == ND_SHL) {
    enc_mov_rr(code, 8, RDX, RAX);
    enc_shift_cl(code, SHIFT_SHL, RDX);
    enc_alu_rr(code, ALU_XOR, 4, RAX, RAX);
  } else {
    enc_mov_rr(code, 8, RAX, RDX);
    if (uns) {
      enc_shift_cl(code, SHIFT_SHR, RAX);
      enc_alu_rr(code, ALU_XOR, 4, RDX, RDX);
    } else {
      enc_shift_cl(code, SHIFT_SAR, RAX);
      enc_shift_imm(code, SHIFT_SAR, true, RDX, 63);
    }
  }
  define_label(done);
}

// __int128 binary operator. rhs is spilled first, then lhs is computed into
// rax:rdx; the rhs pair is reloaded into r8:r9 (lo, hi). For shifts only the
// low word of rhs is the count.
static void gen_i128_binop(Node *n) {
  gen_expr(n->rhs);
  int k = push_pair();
  gen_expr(n->lhs);
  enc_load(code, 8, R8, rm_mem(RBP, temp_disp(k)));
  enc_load(code, 8, R9, rm_mem(RBP, temp_disp(k) + 8));
  pop_temp(k);
  bool uns = is_unsigned_ty(n->ty);
  switch (n->kind) {
  case ND_ADD:
    enc_alu_rr(code, ALU_ADD, 8, RAX, R8);
    enc_alu_rr(code, ALU_ADC, 8, RDX, R9);
    return;
  case ND_SUB:
    enc_alu_rr(code, ALU_SUB, 8, RAX, R8);
    enc_alu_rr(code, ALU_SBB, 8, RDX, R9);
    return;
  case ND_BITAND:
    enc_alu_rr(code, ALU_AND, 8, RAX, R8);
    enc_alu_rr(code, ALU_AND, 8, RDX, R9);
    return;
  case ND_BITOR:
    enc_alu_rr(code, ALU_OR, 8, RAX, R8);
    enc_alu_rr(code, ALU_OR, 8, RDX, R9);
    return;
  case ND_BITXOR:
    enc_alu_rr(code, ALU_XOR, 8, RAX, R8);
    enc_alu_rr(code, ALU_XOR, 8, RDX, R9);
    return;
  case ND_MUL:
    // (h1:l1) * (h2:l2) mod 2^128 = l1*l2 + ((h1*l2 + h2*l1) << 64)
    enc_mov_rr(code, 8, R10, RDX);
    enc_imul_rr(code, R10, rm_reg(R8));       // r10 = h1 * l2
    enc_imul_rr(code, R9, rm_reg(RAX));       // r9 = h2 * l1
    enc_alu_rr(code, ALU_ADD, 8, R10, R9);
    enc_grp3(code, GRP3_MUL, R8);             // rdx:rax = l1 * l2 (unsigned)
    enc_alu_rr(code, ALU_ADD, 8, RDX, R10);
    return;
  case ND_SHL:
  case ND_SHR:
    i128_shift(n->kind, is_unsigned_ty(n->ty));
    return;
  case ND_DIV:
  case ND_MOD:
    if (target.ms_abi) {
      ms_i128_call(n->kind == ND_DIV ? (uns ? "__udivti3" : "__divti3")
                                     : (uns ? "__umodti3" : "__modti3"), 2, true);
      return;
    }
    // libgcc helpers: a in rdi:rsi, b in rdx:rcx, result in rax:rdx.
    enc_mov_rr(code, 8, RDI, RAX);
    enc_mov_rr(code, 8, RSI, RDX);
    enc_mov_rr(code, 8, RDX, R8);
    enc_mov_rr(code, 8, RCX, R9);
    if (n->kind == ND_DIV)
      call_rt(uns ? "__udivti3" : "__divti3");
    else
      call_rt(uns ? "__umodti3" : "__modti3");
    return;
  default:
    unreachable();
  }
}

// Integer binary operator: rax = lhs, rdi = rhs.
static void gen_int_binop(Node *n) {
  gen_expr(n->rhs);
  int k = push_rax();
  gen_expr(n->lhs);
  enc_load(code, 8, RDI, rm_mem(RBP, temp_disp(k)));
  pop_temp(k);
  switch (n->kind) {
  case ND_ADD:
    enc_alu_rr(code, ALU_ADD, 8, RAX, RDI);
    break;
  case ND_SUB:
    enc_alu_rr(code, ALU_SUB, 8, RAX, RDI);
    break;
  case ND_MUL:
    enc_imul_rr(code, RAX, rm_reg(RDI));
    break;
  case ND_DIV:
  case ND_MOD:
    if (is_unsigned_ty(n->ty)) {
      enc_alu_rr(code, ALU_XOR, 4, RDX, RDX);
      enc_grp3(code, GRP3_DIV, RDI);
    } else {
      enc_cqo(code);
      enc_grp3(code, GRP3_IDIV, RDI);
    }
    if (n->kind == ND_MOD)
      enc_mov_rr(code, 8, RAX, RDX);
    break;
  case ND_BITAND:
    enc_alu_rr(code, ALU_AND, 8, RAX, RDI);
    break;
  case ND_BITOR:
    enc_alu_rr(code, ALU_OR, 8, RAX, RDI);
    break;
  case ND_BITXOR:
    enc_alu_rr(code, ALU_XOR, 8, RAX, RDI);
    break;
  case ND_SHL:
    enc_mov_rr(code, 8, RCX, RDI);
    enc_shift_cl(code, SHIFT_SHL, RAX);
    break;
  case ND_SHR:
    enc_mov_rr(code, 8, RCX, RDI);
    enc_shift_cl(code, is_unsigned_ty(n->ty) ? SHIFT_SHR : SHIFT_SAR, RAX);
    break;
  default:
    unreachable();
  }
  normalize(n->ty);
}

// x87 long double (x86_64 Linux): lhs is in xmm0, rhs is in the temp slot k.
// Both are loaded as 80-bit values, operated on, and the result is stored
// back into xmm0 with the 6 unused bytes zeroed.
static void x87_binop(Node *n, int k) {
  uint8_t op;
  switch (n->kind) {
  case ND_ADD: op = 0; break;
  case ND_MUL: op = 1; break;
  case ND_SUB: op = 2; break;
  case ND_DIV: op = 3; break;
  default: error_tok(n->tok, "invalid operands to long double");
  }
  enc_movups_store(code, rm_mem(RBP, scratch_off), 0);
  enc_fld_m80(code, rm_mem(RBP, temp_disp(k)));    // st0 = rhs
  enc_fld_m80(code, rm_mem(RBP, scratch_off));     // st0 = lhs, st1 = rhs
  switch (op) {
  case 0: enc_faddp(code); break;   // st1 = rhs + lhs, pop
  case 1: enc_fmulp(code); break;   // st1 = rhs * lhs, pop
  case 2: enc_fsubrp(code); break;  // st1 = lhs - rhs, pop
  case 3: enc_fdivrp(code); break;  // st1 = lhs / rhs, pop
  }
  enc_sse(code, 0, false, 0x57, 0, rm_reg(0)); // xorps xmm0, xmm0
  enc_movups_store(code, rm_mem(RBP, scratch_off), 0);
  enc_fstp_m80(code, rm_mem(RBP, scratch_off));
  enc_movups_load(code, 0, rm_mem(RBP, scratch_off));
}

// Floating binary operator: xmm0 = lhs, xmm1 = rhs.
static void gen_fp_binop(Node *n) {
  gen_expr(n->rhs);
  int k = push_xmm0();
  gen_expr(n->lhs);
  if (is_ldbl(n->ty) && !target.long_double_is_quad) {
    x87_binop(n, k);
    pop_temp(k);
    return;
  }
  enc_movups_load(code, 1, rm_mem(RBP, temp_disp(k)));
  pop_temp(k);
  if (is_ldbl(n->ty)) {
    char *fn = NULL;
    switch (n->kind) {
    case ND_ADD: fn = "__addtf3"; break;
    case ND_SUB: fn = "__subtf3"; break;
    case ND_MUL: fn = "__multf3"; break;
    case ND_DIV: fn = "__divtf3"; break;
    default: error_tok(n->tok, "invalid operands to long double");
    }
    call_rt(fn);
    return;
  }
  uint8_t pfx = fpk(n->ty) == TY_DOUBLE ? PFX_F2 : PFX_F3;
  uint8_t op;
  switch (n->kind) {
  case ND_ADD: op = 0x58; break;
  case ND_MUL: op = 0x59; break;
  case ND_SUB: op = 0x5C; break;
  case ND_DIV: op = 0x5E; break;
  default: error_tok(n->tok, "invalid operands to floating point");
  }
  enc_sse(code, pfx, false, op, 0, rm_reg(1));
}

// Common comparison type for two operands (float/double/long double).
static Type *fp_common(Type *a, Type *b) {
  if (is_ldbl(a))
    return a;
  if (is_ldbl(b))
    return b;
  if (fpk(a) == TY_DOUBLE)
    return a;
  return fpk(b) == TY_DOUBLE ? b : a;
}

// Set al from the EFLAGS left by an unordered compare of the pair (rhs, lhs)
// for ND_LT/ND_LE, or (lhs, rhs) for ND_EQ/ND_NE. Ordered compares are false
// on NaN because ucomis/fucomip set ZF,PF,CF = 1,1,1 for unordered operands.
static void fp_flags_to_bool(int kind) {
  switch (kind) {
  case ND_EQ:
    enc_setcc(code, CC_E, RAX);
    enc_setcc(code, CC_NP, RCX);
    enc_alu_rr(code, ALU_AND, 1, RAX, RCX);
    break;
  case ND_NE:
    enc_setcc(code, CC_NE, RAX);
    enc_setcc(code, CC_P, RCX);
    enc_alu_rr(code, ALU_OR, 1, RAX, RCX);
    break;
  case ND_LT:
    enc_setcc(code, CC_A, RAX);
    break;
  case ND_LE:
    enc_setcc(code, CC_AE, RAX);
    break;
  default:
    unreachable();
  }
  enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
}

static void gen_fp_compare(Node *n) {
  Type *ct = fp_common(n->lhs->ty, n->rhs->ty);
  gen_expr(n->rhs);
  convert(n->rhs->ty, ct);
  int k = push_xmm0();
  gen_expr(n->lhs);
  convert(n->lhs->ty, ct);
  if (is_ldbl(ct) && !target.long_double_is_quad) {
    // x87: st0 = rhs, st1 = lhs, so fucomip sets flags for (rhs, lhs).
    enc_movups_store(code, rm_mem(RBP, scratch_off), 0);
    enc_fld_m80(code, rm_mem(RBP, scratch_off));     // st0 = lhs
    enc_fld_m80(code, rm_mem(RBP, temp_disp(k)));    // st0 = rhs, st1 = lhs
    enc_fucomip(code, 1);                            // rhs vs lhs, pop
    enc_fstp_st(code, 0);                            // pop lhs
    pop_temp(k);
    fp_flags_to_bool(n->kind);
    return;
  }
  enc_movups_load(code, 1, rm_mem(RBP, temp_disp(k)));
  pop_temp(k);
  if (is_ldbl(ct)) {
    char *fn;
    switch (n->kind) {
    case ND_EQ: fn = "__eqtf2"; break;
    case ND_NE: fn = "__netf2"; break;
    case ND_LT: fn = "__lttf2"; break;
    case ND_LE: fn = "__letf2"; break;
    default: unreachable();
    }
    call_rt(fn);
    enc_alu_ri(code, ALU_CMP, 4, rm_reg(RAX), 0);
    int cc = n->kind == ND_EQ ? CC_E : n->kind == ND_NE ? CC_NE : n->kind == ND_LT ? CC_L : CC_LE;
    enc_setcc(code, cc, RAX);
    enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
    return;
  }
  uint8_t pfx = fpk(ct) == TY_DOUBLE ? PFX_66 : 0;
  switch (n->kind) {
  case ND_EQ:
  case ND_NE:
    enc_sse(code, pfx, false, 0x2E, 0, rm_reg(1)); // ucomis xmm0, xmm1
    break;
  case ND_LT:
  case ND_LE:
    enc_sse(code, pfx, false, 0x2E, 1, rm_reg(0)); // ucomis xmm1, xmm0
    break;
  default:
    unreachable();
  }
  fp_flags_to_bool(n->kind);
}

// __int128 comparison: equality by xor/or of the halves; ordering from the
// flags of a 128-bit subtraction (cmp on the low words, sbb on the high ones).
static void gen_i128_compare(Node *n) {
  gen_expr(n->rhs);
  int k = push_pair();
  gen_expr(n->lhs);
  enc_load(code, 8, R8, rm_mem(RBP, temp_disp(k)));
  enc_load(code, 8, R9, rm_mem(RBP, temp_disp(k) + 8));
  pop_temp(k);
  bool uns = common_unsigned(n->lhs->ty, n->rhs->ty);
  int cc;
  switch (n->kind) {
  case ND_EQ:
  case ND_NE:
    enc_alu_rr(code, ALU_XOR, 8, RAX, R8);
    enc_alu_rr(code, ALU_XOR, 8, RDX, R9);
    enc_alu_rr(code, ALU_OR, 8, RAX, RDX);
    cc = n->kind == ND_EQ ? CC_E : CC_NE;
    break;
  case ND_LT:   // lhs - rhs
    enc_alu_rr(code, ALU_CMP, 8, RAX, R8);
    enc_alu_rr(code, ALU_SBB, 8, RDX, R9);
    cc = uns ? CC_B : CC_L;
    break;
  case ND_LE:   // lhs <= rhs is rhs - lhs >= 0
    enc_alu_rr(code, ALU_CMP, 8, R8, RAX);
    enc_alu_rr(code, ALU_SBB, 8, R9, RDX);
    cc = uns ? CC_AE : CC_GE;
    break;
  default:
    unreachable();
  }
  enc_setcc(code, cc, RAX);
  enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
}

static void gen_compare(Node *n) {
  if (is_fp(n->lhs->ty) || is_fp(n->rhs->ty)) {
    gen_fp_compare(n);
    return;
  }
  if (n->lhs->ty->kind == TY_INT128 || n->rhs->ty->kind == TY_INT128) {
    gen_i128_compare(n);
    return;
  }
  gen_expr(n->rhs);
  int k = push_rax();
  gen_expr(n->lhs);
  enc_load(code, 8, RDI, rm_mem(RBP, temp_disp(k)));
  pop_temp(k);
  enc_alu_rr(code, ALU_CMP, 8, RAX, RDI);
  bool uns = common_unsigned(n->lhs->ty, n->rhs->ty);
  int cc;
  switch (n->kind) {
  case ND_EQ: cc = CC_E; break;
  case ND_NE: cc = CC_NE; break;
  case ND_LT: cc = uns ? CC_B : CC_L; break;
  case ND_LE: cc = uns ? CC_BE : CC_LE; break;
  default: unreachable();
  }
  enc_setcc(code, cc, RAX);
  enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
}

static void gen_neg(Node *n) {
  gen_expr(n->lhs);
  Type *t = n->ty;
  if (t->kind == TY_FLOAT) {
    enc_movq_gx(code, false, RAX, 0);
    enc_alu_ri(code, ALU_XOR, 4, rm_reg(RAX), (int64_t)INT32_MIN);
    enc_movq_xg(code, false, 0, RAX);
  } else if (fpk(t) == TY_DOUBLE) {
    enc_movq_gx(code, true, RAX, 0);
    enc_mov_imm(code, RCX, (int64_t)0x8000000000000000ULL);
    enc_alu_rr(code, ALU_XOR, 8, RAX, RCX);
    enc_movq_xg(code, true, 0, RAX);
  } else if (fpk(t) == TY_LDOUBLE) {
    // Sign bit: bit 127 for binary128, bit 79 (byte 9) for x87 extended.
    enc_movups_store(code, rm_mem(RBP, scratch_off), 0);
    enc_alu_ri(code, ALU_XOR, 1, rm_mem(RBP, scratch_off + (target.long_double_is_quad ? 15 : 9)), 0x80);
    enc_movups_load(code, 0, rm_mem(RBP, scratch_off));
  } else if (t->kind == TY_INT128) {
    // -(h:l) = ~(h:l) + 1: neg low (CF = low was nonzero), add CF to high, neg high.
    enc_grp3(code, GRP3_NEG, RAX);
    enc_alu_ri(code, ALU_ADC, 8, rm_reg(RDX), 0);
    enc_grp3(code, GRP3_NEG, RDX);
  } else {
    enc_grp3(code, GRP3_NEG, RAX);
    normalize(t);
  }
}

static void gen_cond(Node *n) {
  int lelse = new_label(), lend = new_label();
  branch_if_zero(nx(n)->cond, lelse);
  gen_expr(nx(n)->then);
  emit_jmp(lend);
  define_label(lelse);
  gen_expr(nx(n)->els);
  define_label(lend);
}

static void gen_logical(Node *n) {
  int lfalse = new_label(), lend = new_label();
  if (n->kind == ND_LOGAND) {
    branch_if_zero(n->lhs, lfalse);
    branch_if_zero(n->rhs, lfalse);
    enc_mov_imm(code, RAX, 1);
    emit_jmp(lend);
    define_label(lfalse);
    enc_mov_imm(code, RAX, 0);
  } else {
    int ltrue = new_label();
    branch_if_nonzero(n->lhs, ltrue);
    branch_if_zero(n->rhs, lfalse);
    define_label(ltrue);
    enc_mov_imm(code, RAX, 1);
    emit_jmp(lend);
    define_label(lfalse);
    enc_mov_imm(code, RAX, 0);
  }
  define_label(lend);
}

static void gen_stmt_expr(Node *n) {
  Node *b = n->body;
  Node *list = (b && b->kind == ND_BLOCK) ? b->body : b;
  for (Node *s = list; s; s = s->next) {
    if (!s->next && s->kind == ND_EXPR_STMT && s->lhs)
      gen_expr(s->lhs);
    else
      gen_stmt(s);
  }
}

// __builtin_alloca: move rsp down, return the new bottom.
// Keeps rsp for the landing pads of a function that moves it (see gen_try).
static int64_t cur_sp_off;    // its frame slot, or 0

static void note_sp(void) {
  if (cur_sp_off)
    enc_store(code, 8, rm_mem(RBP, cur_sp_off), RSP);
}

static void gen_alloca(Node *n) {
  gen_expr(n->lhs);
  enc_alu_ri(code, ALU_ADD, 8, rm_reg(RAX), 15);
  enc_alu_ri(code, ALU_AND, 8, rm_reg(RAX), -16);
  if (target.ms_abi) {
    // Move down a page at a time, touching each page (see ms_probe_stub).
    int loop = new_label(), done = new_label();
    define_label(loop);
    enc_alu_ri(code, ALU_CMP, 8, rm_reg(RAX), 4096);
    emit_jcc(CC_B, done);
    enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), 4096);
    enc_alu_ri(code, ALU_OR, 4, rm_mem(RSP, 0), 0);
    enc_alu_ri(code, ALU_SUB, 8, rm_reg(RAX), 4096);
    emit_jmp(loop);
    define_label(done);
  }
  enc_alu_rr(code, ALU_SUB, 8, RSP, RAX);
  if (target.ms_abi)
    enc_alu_ri(code, ALU_OR, 4, rm_mem(RSP, 0), 0);
  if (n->var) {
    // Frame slot kept by scan_expr: rsp after this allocation, used by jumps.
    enc_store(code, 8, rm_mem(RBP, n->var->offset), RSP);
    if (n->vla_storage)
      live_vla_push(n->var->offset);
  }
  note_sp();
  enc_mov_rr(code, 8, RAX, RSP);
}

// asm statements (asm_stmt.c): the inputs are evaluated into temporaries, then
// loaded into the registers that the plan gives them.
static void gen_asm(Node *n) {
  AsmStmt *s = nx(n)->asm_stmt;
  int depth0 = depth, nin = 0;
  AsmPlan plan = asm_direct_plan(s, nx(n)->asm_inputs);
  int64_t *in = xcalloc(s->nops + 1, sizeof(int64_t)), *save = xcalloc(plan.nsave + 1, sizeof(int64_t));
  for (Node *e = nx(n)->asm_inputs; e; e = e->next, nin++) {
    int i = 0;
    while (s->ops[i].input != nin)
      i++;
    if (asm_in_frame(&plan, s, i)) {
      Node *v = e->lhs;
      while (v->kind == ND_MEMBER)
        v = v->lhs;
      in[nin] = v->var->offset;
      continue;
    }
    if (plan.loc[i].kind == AO_IMM)
      continue;
    gen_expr(e);
    if (e->ty->size == 32)
      push_slot();
    int k = push_slot();
    in[nin] = temp_disp(k);
    Rm slot = rm_mem(RBP, in[nin]);
    if (is_fp(e->ty)) {
      enc_store_vec(code, slot, 0, e->ty);
    } else {
      enc_store(code, 8, slot, RAX);
      if (e->ty->kind == TY_INT128)
        enc_store(code, 8, rm_mem(RBP, in[nin] + 8), RDX);
    }
  }
  for (int i = 0; i < plan.nsave; i++)
    save[i] = temp_disp(push_slot());
  AsmRefs refs = {0};
  int id = asm_new_id();
  asm_direct(out_obj, text_sec, s, &plan, in, save, &refs, id);
  asm_direct_after(out_obj, text_sec, s, &plan, save);
  depth = depth0;
  if (!nx(n)->asm_labels)
    return;
  int done = new_label(), k = 0;
  emit_jmp(done);
  for (Node *g = nx(n)->asm_labels; g; g = g->next, k++) {
    asm_bind_label(out_obj, &refs, id, k, text_sec, code->len);
    asm_direct_after(out_obj, text_sec, s, &plan, save);
    gen_stmt(g);
  }
  define_label(done);
}

// An instruction with its operands in the registers insn_direct_regs() names.
static void gen_insn(Node *n) {
  Insn *in = vex ? insn_vex(nx(n)->insn) : nx(n)->insn;
  int reg[INSN_MAXOPS], tmp[INSN_MAXOPS], depth0 = depth, k = 0;
  for (Node *a = n->args; a; a = a->next, k++) {
    gen_expr(a);
    if (is_agg(a->ty))   // of one vector
      enc_load_vec(code, 0, rm_mem(RAX, 0), a->ty);
    tmp[k] = is_fp(a->ty) || is_agg(a->ty) ? push_vec(a->ty) : push_rax();
  }
  insn_direct_regs(in, reg);
  for (k = 0; k < in->nargs; k++) {
    Rm slot = rm_mem(RBP, temp_disp(tmp[k]));
    AsmOperand *op = &in->s.ops[in->arg[k]];
    if (op->kind == AO_REG && op->cls == AC_FP)
      enc_load_vec(code, reg[in->arg[k]], slot, op->ty);
    else
      enc_load(code, 8, reg[in->arg[k]], slot);
  }
  insn_emit(out_obj, text_sec, in, reg, n->tok);
  depth = depth0;
  if (is_agg(n->ty)) {
    local_lea(RAX, n->ret_buffer);
    enc_mov_rr(code, 8, RDI, RAX);
    if (n->ty->size >= 16)
      enc_store_vec(code, rm_mem(RDI, 0), 0, n->ty);
    else
      enc_sse(code, PFX_F2, false, 0x11, 0, rm_mem(RDI, 0));
  } else if (!is_fp(n->ty) && n->ty->kind != TY_VOID) {
    normalize(n->ty);
  }
}

static void gen_expr(Node *n) {
  switch (n->kind) {
  case ND_INSN:
    gen_insn(n);
    return;
  case ND_NULL_EXPR:
    return;
  case ND_EH_SEL:
    enc_mov_imm(code, RAX, eh_type_id(n->var));
    return;
  case ND_NUM:
    gen_num(n);
    return;
  case ND_VAR:
    gen_addr(n);
    load(n->ty);
    return;
  case ND_MEMBER:
    if (n->member->is_bitfield) {
      gen_bitfield_load(n);
      return;
    }
    gen_addr(n);
    load(n->ty);
    return;
  case ND_DEREF:
    gen_expr(n->lhs);
    load(n->ty);
    return;
  case ND_ADDR:
    gen_addr(n->lhs);
    return;
  case ND_CAST:
    gen_expr(n->lhs);
    convert(n->lhs->ty, n->ty);
    return;
  case ND_ASSIGN:
    gen_assign(n);
    return;
  case ND_COMMA:
    gen_expr(n->lhs);
    gen_expr(n->rhs);
    return;
  case ND_COND:
    gen_cond(n);
    return;
  case ND_LOGAND:
  case ND_LOGOR:
    gen_logical(n);
    return;
  case ND_NOT:
    gen_truth(n->lhs);
    enc_test_rr(code, 8, RAX, RAX);
    enc_setcc(code, CC_E, RAX);
    enc_extend(code, 1, false, false, RAX, rm_reg(RAX));
    return;
  case ND_BITNOT:
    gen_expr(n->lhs);
    enc_grp3(code, GRP3_NOT, RAX);
    if (n->ty->kind == TY_INT128)
      enc_grp3(code, GRP3_NOT, RDX);
    normalize(n->ty);
    return;
  case ND_NEG:
    gen_neg(n);
    return;
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD:
  case ND_BITAND: case ND_BITOR: case ND_BITXOR: case ND_SHL: case ND_SHR:
    if (is_fp(n->ty))
      gen_fp_binop(n);
    else if (n->ty->kind == TY_INT128)
      gen_i128_binop(n);
    else
      gen_int_binop(n);
    return;
  case ND_EQ: case ND_NE: case ND_LT: case ND_LE:
    gen_compare(n);
    return;
  case ND_FUNCALL:
    gen_funcall(n);
    return;
  case ND_STMT_EXPR:
    gen_stmt_expr(n);
    return;
  case ND_LABEL_VAL: {
    size_t at = enc_lea(code, RAX, rm_rip());
    int target = label_for_name(nx(n)->unique_label);
    add_fixup(at, jumps_restore_sp() ? label_stub(target) : target);
    return;
  }
  case ND_CAS: case ND_EXCH: case ND_ATOMIC_RMW: case ND_ATOMIC_LOAD:
  case ND_ATOMIC_STORE: case ND_FENCE:
    gen_atomic(n);
    return;
  case ND_VA_START:
    gen_va_start(n);
    return;
  case ND_VA_ARG:
    gen_va_arg(n);
    return;
  case ND_VA_COPY: {
    gen_expr(n->rhs);
    int kc = push_rax();
    gen_expr(n->lhs);
    enc_mov_rr(code, 8, RDI, RAX);
    enc_load(code, 8, R11, rm_mem(RBP, temp_disp(kc)));
    pop_temp(kc);
    copy_mem(RDI, 0, R11, 0, target.ms_abi ? 8 : 24);
    return;
  }
  case ND_ALLOCA:
    gen_alloca(n);
    return;
  case ND_VLA_PTR:
    // The VLA's data pointer, stored by the declaration's ND_ALLOCA.
    enc_load(code, 8, RAX, rm_mem(RBP, n->var->offset));
    return;
  case ND_MEMZERO: {
    local_addr(n->var);
    enc_mov_rr(code, 8, RDI, RAX);
    enc_alu_rr(code, ALU_XOR, 4, RAX, RAX);
    enc_mov_imm(code, RCX, n->var->ty->size);
    enc_rep_stosb(code);
    return;
  }
  case ND_BUILTIN:
    gen_builtin(n);
    return;
  case ND_ASM:
    gen_asm(n);
    return;
  case ND_EXPR_STMT:
    if (n->lhs)
      gen_expr(n->lhs);
    return;
  default:
    error_tok(n->tok, "internal error: unsupported expression kind %d", (int)n->kind);
  }
}

// ===========================================================================
// 6. Calls (SysV psABI argument passing and result handling)
// ===========================================================================

// Pass one value: its class decides the registers, or the stack.
typedef struct {
  Type *ty;
  ArgClass cls;
  bool in_regs;
  int gp[2], sse[2];   // registers for each eightbyte (INT -> gp, SSE -> sse)
  int ngp, nsse;
  int64_t stack_off;   // when !in_regs and the value goes on the stack
  int64_t slot_size;   // bytes of the stack area used by the value
  int tmp;             // frame temporary holding the value (or its address)
  bool addr_only;      // tmp holds the address of a MEMORY-class struct
} ArgPlace;

// Whether a value travels in a ymm register.
static bool in_ymm(Type *t) { return t->size == 32 && t->kind != TY_VOID && classify(t).wide; }

// The upper halves of the ymm registers may be in use somewhere in the function: then
// vzeroupper comes before calls and returns (see clean_upper in ir_emit_x86_64.c).
static bool upper;

static void clean_upper(void) {
  if (upper) {
    buf_u8(code, 0xC5);
    buf_u8(code, 0xF8);
    buf_u8(code, 0x77);
  }
}

// Assign register/stack places. `gp` and `sse` start at the first free
// registers; stack offsets accumulate in *stack_used.
// named: false for an argument of a variadic function after the named ones, which
// has no ymm register.
static void place_arg(ArgPlace *p, bool named, int *gp, int *sse, int64_t *stack_used) {
  p->cls = classify(p->ty);
  if (p->cls.n == 0 && !p->cls.mem)
    return;
  if ((named || !in_ymm(p->ty)) && place_in_regs(p->cls, gp, sse)) {
    p->in_regs = true;
    // Recompute the registers this value got (place_in_regs advanced the counters).
    int g = *gp, s = *sse;
    int ng, ns;
    regs_needed(p->cls, &ng, &ns);
    int g0 = g - ng, s0 = s - ns;
    if (p->cls.wide) {
      p->sse[0] = s0;
      p->nsse = 1;
    } else {
      for (int i = 0; i < p->cls.n; i++) {
        if (p->cls.cls[i] == CL_INT)
          p->gp[p->ngp++] = arg_gp_regs[g0++];
        else
          p->sse[p->nsse++] = s0++;
      }
    }
    return;
  }
  p->in_regs = false;
  p->addr_only = p->cls.mem;
  p->stack_off = place_on_stack(p->ty, stack_used);
}

// A call with the Microsoft x64 convention (see ms_by_value). The outgoing
// area at rsp: max(4, slots) 8-byte slots (the first four are the callee's
// home area), then the 16-byte aligned copies of the by-pointer arguments.
static void gen_funcall_ms(Node *n) {
  Type *rty = n->ty;
  bool ret_mem = ret_in_mem(rty);
  bool direct = n->lhs->kind == ND_VAR && n->lhs->var->ty->kind == TY_FUNC;
  Type *ft = n->func_ty;
  // Floating values in the first four slots also go in the integer register
  // when the callee may read them with va_arg.
  bool dup = !ft || ft->is_variadic || ft->is_oldstyle;
  int depth0 = depth;

  int kcallee = -1;
  if (!direct) {
    gen_expr(n->lhs);
    kcallee = push_rax();
  }

  int nargs = 0;
  for (Node *a = n->args; a; a = a->next)
    nargs++;
  int na = nargs ? nargs : 1;
  Type **ty = xcalloc(na, sizeof(Type *));
  int *tmp = xcalloc(na, sizeof(int));
  int64_t *copy_off = xcalloc(na, sizeof(int64_t));

  int i = 0;
  for (Node *a = n->args; a; a = a->next, i++) {
    ty[i] = a->ty;
    gen_expr(a);
    if (is_fp(a->ty))
      tmp[i] = push_vec(a->ty);
    else if (a->ty->kind == TY_INT128)
      tmp[i] = push_pair();
    else
      tmp[i] = push_rax();   // integers, pointers, and aggregate addresses
  }

  int first = ret_mem ? 1 : 0;
  int nslots = MAX(4, nargs + first);
  int64_t args_area = align_up(8 * (int64_t)nslots, 16);
  int64_t copies = 0, calign = 16;
  for (i = 0; i < nargs; i++) {
    if (ms_by_value(ty[i]))
      continue;
    int64_t a = MAX(16, ty[i]->align);
    copies = align_up(copies, a);
    copy_off[i] = args_area + copies;
    copies += align_up(MAX(ty[i]->size, 1), 16);
    calign = MAX(calign, a);
  }
  int64_t area = align_up(args_area + copies, calign);
  if (calign > 16) {
    // Copies aligned above 16: align rsp itself (as gen_funcall does).
    if (!n->var)
      error_tok(n->tok, "internal error: over-aligned call without rsp slot");
    enc_store(code, 8, rm_mem(RBP, n->var->offset), RSP);
    enc_alu_ri(code, ALU_AND, 8, rm_reg(RSP), -calign);
  }
  enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), area);

  // Copies of the by-pointer arguments.
  for (i = 0; i < nargs; i++) {
    if (ms_by_value(ty[i]))
      continue;
    if (is_agg(ty[i])) {
      enc_load(code, 8, R11, rm_mem(RBP, temp_disp(tmp[i])));
      copy_mem(RSP, copy_off[i], R11, 0, ty[i]->size);
    } else {
      copy_mem(RSP, copy_off[i], RBP, temp_disp(tmp[i]), ty[i]->size);
    }
  }

  // Each slot's 8-byte value into reg (rcx/rdx/r8/r9 or rax for the stack).
  for (int pass = 0; pass < 2; pass++) {
    for (i = 0; i < nargs; i++) {
      int s = first + i;
      bool in_reg = s < 4;
      if (in_reg != (pass == 1))
        continue;   // stack slots first: they use rax, r11 as scratch
      int reg = in_reg ? ms_gp_regs[s] : RAX;
      Rm src = rm_mem(RBP, temp_disp(tmp[i]));
      if (!ms_by_value(ty[i])) {
        enc_lea(code, reg, rm_mem(RSP, copy_off[i]));
      } else if (is_agg(ty[i])) {
        enc_load(code, 8, R11, src);
        load_zext(ty[i]->size, reg, rm_mem(R11, 0));
      } else if (ms_in_xmm(ty[i])) {
        if (in_reg) {
          enc_sse(code, PFX_F2, false, 0x10, s, src);   // movsd xmm<s>
          if (!dup)
            continue;
        }
        enc_load(code, 8, reg, src);
      } else {
        enc_load(code, 8, reg, src);
      }
      if (!in_reg)
        enc_store(code, 8, rm_mem(RSP, 8 * s), RAX);
    }
  }
  if (ret_mem) {
    if (!n->ret_buffer)
      error_tok(n->tok, "internal error: struct call without ret_buffer");
    local_lea(RCX, n->ret_buffer);
  }

  clean_upper();
  if (!direct)
    enc_load(code, 8, R11, rm_mem(RBP, temp_disp(kcallee)));
  size_t call = code->len;
  if (direct) {
    size_t at = enc_call(code);
    reloc(at, R_X86_64_PLT32, obj_symbol_name(n->lhs->var), -4);
  } else {
    enc_call_r(code, R11);
  }
  end_call(call, n->nothrow);
  if (calign > 16)
    enc_load(code, 8, RSP, rm_mem(RBP, n->var->offset));
  else
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RSP), area);
  depth = depth0;
  free(ty);
  free(tmp);
  free(copy_off);

  if (rty->kind == TY_VOID)
    return;
  if (is_agg(rty)) {
    if (!n->ret_buffer)
      error_tok(n->tok, "internal error: struct call without ret_buffer");
    if (!ret_mem && rty->size > 0) {
      local_lea(R11, n->ret_buffer);
      enc_store(code, (int)rty->size, rm_mem(R11, 0), RAX);
    }
    local_lea(RAX, n->ret_buffer);
    return;
  }
  if (rty->kind == TY_INT128) {
    enc_movups_store(code, rm_mem(RBP, scratch_off), 0);
    enc_load(code, 8, RAX, rm_mem(RBP, scratch_off));
    enc_load(code, 8, RDX, rm_mem(RBP, scratch_off + 8));
    return;
  }
  if (rty->kind == TY_VECTOR && rty->size == 8)
    enc_movq_xg(code, true, 0, RAX);
  if (is_fp(rty))
    return;
  normalize(rty);
}

static void gen_funcall(Node *n) {
  if (target.ms_abi) {
    gen_funcall_ms(n);
    return;
  }
  Type *rty = n->ty;
  ArgClass rc = classify(rty);
  bool ret_mem = rc.mem && !rc.x87_pair;
  // Declared-only functions have is_function == false; test the type.
  bool direct = n->lhs->kind == ND_VAR && n->lhs->var->ty->kind == TY_FUNC;
  int depth0 = depth;

  // Indirect callee first; it is reloaded into r11 right before the call.
  int kcallee = -1;
  if (!direct) {
    gen_expr(n->lhs);
    kcallee = push_rax();
  }

  int nargs = 0;
  for (Node *a = n->args; a; a = a->next)
    nargs++;
  ArgPlace *pl = xcalloc(nargs ? nargs : 1, sizeof(ArgPlace));

  // Evaluate every argument and spill it to a temporary.
  int i = 0;
  for (Node *a = n->args; a; a = a->next, i++) {
    pl[i].ty = a->ty;
    gen_expr(a);
    ArgClass c = classify(a->ty);
    if (is_agg(a->ty) && c.mem) {
      pl[i].tmp = push_rax();              // copied from its address later
    } else if (is_agg(a->ty)) {
      pl[i].tmp = push_slot();              // reserve a slot
      if (a->ty->size == 32)
        pl[i].tmp = push_slot();
      if (c.n)
        copy_mem(RBP, temp_disp(pl[i].tmp), RAX, 0, a->ty->size);
    } else if (is_fp(a->ty)) {
      pl[i].tmp = push_vec(a->ty);
    } else if (a->ty->kind == TY_INT128) {
      pl[i].tmp = push_pair();
    } else {
      pl[i].tmp = push_rax();
    }
  }

  // Register and stack placement.
  int gp = 0, sse = 0;
  int64_t stack_used = 0;
  if (ret_mem) {
    gp = 1;   // rdi carries the hidden result pointer
  }
  int nnamed = nargs;
  if (n->func_ty && n->func_ty->is_variadic) {
    nnamed = 0;
    for (Type *t = n->func_ty->params; t; t = t->next)
      nnamed++;
  }
  bool ymm_args = false;
  for (i = 0; i < nargs; i++) {
    place_arg(&pl[i], i < nnamed, &gp, &sse, &stack_used);
    ymm_args |= pl[i].in_regs && in_ymm(pl[i].ty);
  }
  int64_t area = align_up(stack_used, 16);

  // Stack arguments aligned above 16 bytes: align rsp itself for the call, so
  // the argument area is aligned absolutely. The old rsp is restored after.
  int64_t realign = 0;
  for (i = 0; i < nargs; i++)
    if (!pl[i].in_regs && (pl[i].cls.n || pl[i].cls.mem))
      realign = MAX(realign, stack_slot_align(pl[i].ty));
  if (realign > 16) {
    if (!n->var)
      error_tok(n->tok, "internal error: over-aligned call without rsp slot");
    enc_store(code, 8, rm_mem(RBP, n->var->offset), RSP);
    enc_alu_ri(code, ALU_AND, 8, rm_reg(RSP), -realign);
    // The area is subtracted after the AND, so it must be a multiple of the
    // alignment too, or the argument area would start at 16 mod 32.
    area = align_up(stack_used, realign);
  } else {
    realign = 0;
  }

  if (area)
    enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), area);

  // Stack arguments.
  for (i = 0; i < nargs; i++) {
    ArgPlace *p = &pl[i];
    if (p->in_regs || (p->cls.n == 0 && !p->cls.mem))
      continue;
    if (p->addr_only) {
      enc_load(code, 8, R11, rm_mem(RBP, temp_disp(p->tmp)));
      copy_mem(RSP, p->stack_off, R11, 0, p->ty->size);
    } else {
      int64_t sz = stack_slot_size(p->ty);
      copy_mem(RSP, p->stack_off, RBP, temp_disp(p->tmp), sz);
    }
  }

  // Hidden result pointer.
  if (ret_mem) {
    if (!n->ret_buffer)
      error_tok(n->tok, "internal error: struct call without ret_buffer");
    local_lea(RDI, n->ret_buffer);
  }

  // Register arguments.
  for (i = 0; i < nargs; i++) {
    ArgPlace *p = &pl[i];
    if (!p->in_regs)
      continue;
    if (p->cls.wide) {
      enc_load_vec(code, p->sse[0], rm_mem(RBP, temp_disp(p->tmp)), p->ty);
      continue;
    }
    int gi = 0, si = 0;
    for (int e = 0; e < p->cls.n; e++) {
      Rm src = rm_mem(RBP, temp_disp(p->tmp) + 8 * e);
      if (p->cls.cls[e] == CL_INT) {
        enc_load(code, 8, p->gp[gi++], src);
      } else {
        enc_sse(code, PFX_F2, false, 0x10, p->sse[si++], src);
      }
    }
  }

  if (kcallee >= 0)
    enc_load(code, 8, R11, rm_mem(RBP, temp_disp(kcallee)));
  enc_mov_imm(code, RAX, sse);
  if (!ymm_args)
    clean_upper();
  size_t call = code->len;
  if (direct) {
    size_t at = enc_call(code);
    reloc(at, R_X86_64_PLT32, obj_symbol_name(n->lhs->var), -4);
  } else {
    enc_call_r(code, R11);
  }
  end_call(call, n->nothrow);

  if (realign)
    enc_load(code, 8, RSP, rm_mem(RBP, n->var->offset));   // undoes the area and the alignment
  else if (area)
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RSP), area);
  depth = depth0;

  // Result.
  if (rty->kind == TY_VOID)
    return;
  if (is_agg(rty)) {
    if (!n->ret_buffer)
      error_tok(n->tok, "internal error: struct call without ret_buffer");
    Obj *rb = n->ret_buffer;
    if (ret_mem) {
      local_lea(RAX, rb);
      return;
    }
    if (rc.n == 0 && !rc.x87_pair)
      return;
    local_lea(R11, rb);   // r11 = the return buffer, whatever its alignment
    if (rc.x87_pair) {    // the real part is st(0)
      enc_mov_imm(code, RCX, 0);
      for (int k = 0; k < 2; k++) {
        enc_store(code, 8, rm_mem(R11, 16 * k + 8), RCX);
        enc_fstp_m80(code, rm_mem(R11, 16 * k));
      }
      local_lea(RAX, rb);
      return;
    }
    if (rc.x87) {
      // st(0) -> the buffer; zero the 6 padding bytes first (fstp writes 10).
      enc_mov_imm(code, RCX, 0);
      enc_store(code, 8, rm_mem(R11, 8), RCX);
      enc_fstp_m80(code, rm_mem(R11, 0));
    } else if (rc.wide) {
      enc_store_vec(code, rm_mem(R11, 0), 0, rty);
    } else {
      int gi = 0, si = 0;
      static const int ret_gp[2] = {RAX, RDX};
      for (int e = 0; e < rc.n; e++) {
        Rm dst = rm_mem(R11, 8 * e);
        if (rc.cls[e] == CL_INT)
          enc_store(code, 8, dst, ret_gp[gi++]);
        else
          enc_sse(code, PFX_F2, false, 0x11, si++, dst);
      }
    }
    local_lea(RAX, rb);
    return;
  }
  if (fpk(rty) == TY_LDOUBLE && !target.long_double_is_quad) {
    x87_pop_to_xmm0();   // st(0) -> xmm0; this also empties the x87 stack
    return;
  }
  if (is_fp(rty))
    return;
  normalize(rty);
}

// ===========================================================================
// 7. Builtins, atomics and variadic arguments
// ===========================================================================

// rax = count of leading zeros of the zero-extended w-byte value in rax.
static void emit_clz(int w) {
  enc_mov_imm(code, RCX, -1);
  enc_bsr(code, RDX, rm_reg(RAX));
  enc_cmov(code, CC_E, RDX, rm_reg(RCX));
  enc_mov_imm(code, RAX, w * 8 - 1);
  enc_alu_rr(code, ALU_SUB, 8, RAX, RDX);
}

// rax = number of set bits of rax (SWAR).
static void emit_popcount(void) {
  enc_mov_rr(code, 8, RDX, RAX);
  enc_shift_imm(code, SHIFT_SHR, true, RDX, 1);
  enc_mov_imm(code, RCX, (int64_t)0x5555555555555555ULL);
  enc_alu_rr(code, ALU_AND, 8, RDX, RCX);
  enc_alu_rr(code, ALU_SUB, 8, RAX, RDX);
  enc_mov_imm(code, RCX, (int64_t)0x3333333333333333ULL);
  enc_mov_rr(code, 8, RDX, RAX);
  enc_alu_rr(code, ALU_AND, 8, RDX, RCX);
  enc_shift_imm(code, SHIFT_SHR, true, RAX, 2);
  enc_alu_rr(code, ALU_AND, 8, RAX, RCX);
  enc_alu_rr(code, ALU_ADD, 8, RAX, RDX);
  enc_mov_rr(code, 8, RDX, RAX);
  enc_shift_imm(code, SHIFT_SHR, true, RDX, 4);
  enc_alu_rr(code, ALU_ADD, 8, RAX, RDX);
  enc_mov_imm(code, RCX, (int64_t)0x0F0F0F0F0F0F0F0FULL);
  enc_alu_rr(code, ALU_AND, 8, RAX, RCX);
  enc_mov_imm(code, RCX, (int64_t)0x0101010101010101ULL);
  enc_imul_rr(code, RAX, rm_reg(RCX));
  enc_shift_imm(code, SHIFT_SHR, true, RAX, 56);
}

// __builtin_{add,sub,mul}_overflow: the exact result is formed in 128 bits
// (hi:lo) and checked against the range of the result type.
static void gen_overflow(Node *n) {
  Node *a = n->lhs, *b = n->rhs;
  Type *t = nx(n)->cond->ty->base;
  int sz = t->size;
  if (sz > 8)
    error_tok(n->tok, "__builtin_*_overflow on __int128 is not supported yet");
  bool tsigned = !is_unsigned_ty(t);
  bool asigned = !is_unsigned_ty(a->ty), bsigned = !is_unsigned_ty(b->ty);

  gen_expr(b);
  int kb = push_rax();
  gen_expr(a);
  int ka = push_rax();
  gen_expr(nx(n)->cond);
  int kr = push_rax();
  enc_load(code, 8, RDI, rm_mem(RBP, temp_disp(kr)));
  enc_load(code, 8, RAX, rm_mem(RBP, temp_disp(ka)));
  enc_load(code, 8, RCX, rm_mem(RBP, temp_disp(kb)));
  depth -= 3;

  // r8 = sign mask of a, r9 = sign mask of b (the high halves of the operands)
  if (asigned) {
    enc_mov_rr(code, 8, R8, RAX);
    enc_shift_imm(code, SHIFT_SAR, true, R8, 63);
  } else {
    enc_alu_rr(code, ALU_XOR, 4, R8, R8);
  }
  if (bsigned) {
    enc_mov_rr(code, 8, R9, RCX);
    enc_shift_imm(code, SHIFT_SAR, true, R9, 63);
  } else {
    enc_alu_rr(code, ALU_XOR, 4, R9, R9);
  }

  switch (n->builtin) {
  case BI_ADD_OVERFLOW:
    enc_alu_rr(code, ALU_ADD, 8, RAX, RCX);
    enc_alu_rr(code, ALU_ADC, 8, R8, R9);
    enc_mov_rr(code, 8, RDX, R8);
    break;
  case BI_SUB_OVERFLOW:
    enc_alu_rr(code, ALU_SUB, 8, RAX, RCX);
    enc_alu_rr(code, ALU_SBB, 8, R8, R9);
    enc_mov_rr(code, 8, RDX, R8);
    break;
  default: {
    // Magnitudes, unsigned product, then negate when the signs differ.
    enc_alu_rr(code, ALU_XOR, 8, RAX, R8);
    enc_alu_rr(code, ALU_SUB, 8, RAX, R8);
    enc_alu_rr(code, ALU_XOR, 8, RCX, R9);
    enc_alu_rr(code, ALU_SUB, 8, RCX, R9);
    enc_grp3(code, GRP3_MUL, RCX);
    enc_mov_rr(code, 8, R10, R8);
    enc_alu_rr(code, ALU_XOR, 8, R10, R9);     // m = -1 if the result is negative
    enc_alu_rr(code, ALU_XOR, 8, RAX, R10);
    enc_alu_rr(code, ALU_XOR, 8, RDX, R10);
    enc_mov_rr(code, 8, R11, R10);
    enc_alu_ri(code, ALU_AND, 8, rm_reg(R11), 1);
    enc_alu_rr(code, ALU_ADD, 8, RAX, R11);
    enc_alu_ri(code, ALU_ADC, 8, rm_reg(RDX), 0);
    break;
  }
  }

  // r8 = 1 when the exact 128-bit result does not fit the result type.
  int lovf = new_label(), lok = new_label();
  enc_alu_rr(code, ALU_XOR, 4, R8, R8);
  if (tsigned) {
    enc_mov_rr(code, 8, RCX, RAX);
    enc_shift_imm(code, SHIFT_SAR, true, RCX, 63);
    enc_alu_rr(code, ALU_CMP, 8, RDX, RCX);
    emit_jcc(CC_NE, lovf);
    if (sz < 8) {
      int64_t hi = (int64_t)((1ULL << (sz * 8 - 1)) - 1);
      enc_mov_imm(code, RCX, hi);
      enc_alu_rr(code, ALU_CMP, 8, RAX, RCX);
      emit_jcc(CC_G, lovf);
      enc_mov_imm(code, RCX, -hi - 1);
      enc_alu_rr(code, ALU_CMP, 8, RAX, RCX);
      emit_jcc(CC_L, lovf);
    }
  } else {
    enc_test_rr(code, 8, RDX, RDX);
    emit_jcc(CC_NE, lovf);
    if (sz < 8) {
      enc_mov_imm(code, RCX, (int64_t)((1ULL << (sz * 8)) - 1));
      enc_alu_rr(code, ALU_CMP, 8, RAX, RCX);
      emit_jcc(CC_A, lovf);
    }
  }
  emit_jmp(lok);
  define_label(lovf);
  enc_mov_imm(code, R8, 1);
  define_label(lok);

  enc_store(code, sz, rm_mem(RDI, 0), RAX);
  enc_mov_rr(code, 8, RAX, R8);
}

static void gen_builtin(Node *n) {
  switch (n->builtin) {
  case BI_TRAP:
  case BI_UNREACHABLE:
    enc_ud2(code);
    return;
  case BI_UMULH: {
    gen_expr(n->rhs);
    int k = push_rax();
    gen_expr(n->lhs);
    enc_load(code, 8, RDI, rm_mem(RBP, temp_disp(k)));
    pop_temp(k);
    enc_grp3(code, GRP3_MUL, RDI);
    enc_mov_rr(code, 8, RAX, RDX);
    return;
  }
  case BI_CLZ:
    gen_expr(n->lhs);
    emit_clz(n->lhs->ty->size);
    return;
  case BI_CTZ: {
    gen_expr(n->lhs);
    enc_mov_imm(code, RCX, n->lhs->ty->size * 8);
    enc_bsf(code, RDX, rm_reg(RAX));
    enc_cmov(code, CC_E, RDX, rm_reg(RCX));
    enc_mov_rr(code, 8, RAX, RDX);
    return;
  }
  case BI_POPCOUNT:
    gen_expr(n->lhs);
    emit_popcount();
    return;
  case BI_PARITY:
    gen_expr(n->lhs);
    emit_popcount();
    enc_alu_ri(code, ALU_AND, 4, rm_reg(RAX), 1);
    return;
  case BI_FFS:
    gen_expr(n->lhs);
    enc_mov_imm(code, RCX, -1);
    enc_bsf(code, RDX, rm_reg(RAX));
    enc_cmov(code, CC_E, RDX, rm_reg(RCX));
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RDX), 1);
    enc_mov_rr(code, 8, RAX, RDX);
    return;
  case BI_BSWAP16:
    gen_expr(n->lhs);
    enc_bswap(code, false, RAX);
    enc_shift_imm(code, SHIFT_SHR, false, RAX, 16);
    return;
  case BI_BSWAP32:
    gen_expr(n->lhs);
    enc_bswap(code, false, RAX);
    return;
  case BI_BSWAP64:
    gen_expr(n->lhs);
    enc_bswap(code, true, RAX);
    return;
  case BI_CLRSB: {
    // clz_W(x ^ (x >> (W-1))) - 1 where W is the operand width in bits.
    // Sign-extend the operand to 64 bits first, so the 64-bit clz of the
    // xor'd value differs from the W-bit clz by a constant (64 - W).
    gen_expr(n->lhs);
    int w = n->lhs->ty->size;
    if (w < 8)
      enc_extend(code, w, true, true, RAX, rm_reg(RAX));
    enc_mov_rr(code, 8, RDX, RAX);
    enc_shift_imm(code, SHIFT_SAR, true, RDX, 63);
    enc_alu_rr(code, ALU_XOR, 8, RAX, RDX);
    emit_clz(8);
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RAX), w * 8 - 65);
    return;
  }
  case BI_FRAME_ADDRESS:
    enc_mov_rr(code, 8, RAX, RBP);
    return;
  case BI_RETURN_ADDRESS:
    // MS ABI: rdi and rsi are pushed before rbp (see emit_prologue_ms).
    enc_load(code, 8, RAX, rm_mem(RBP, target.ms_abi ? MS_PARAM_BASE - 8 : 8));
    return;
  case BI_ADD_OVERFLOW:
  case BI_SUB_OVERFLOW:
  case BI_MUL_OVERFLOW:
    gen_overflow(n);
    return;
  case BI_PREFETCH:
    gen_expr(n->lhs);
    return;
  default:
    error_tok(n->tok, "unsupported builtin");
  }
}

// Atomic operations on 1, 2, 4 or 8-byte objects. The memory operations are
// sequentially consistent: locked instructions, or mfence after plain stores.
static void check_atomic_size(Node *n, int sz) {
  if (sz != 1 && sz != 2 && sz != 4 && sz != 8)
    error_tok(n->tok, "unsupported atomic operand size");
}

// The atomic instructions take a floating value as its bits in rax.
static void gen_atomic_operand(Node *n) {
  gen_expr(n);
  if (is_fp(n->ty))
    enc_movq_gx(code, n->ty->size == 8, RAX, 0);
}

static void gen_atomic(Node *n) {
  switch (n->kind) {
  case ND_FENCE:
    enc_mfence(code);
    return;
  case ND_ATOMIC_LOAD:
    gen_expr(n->lhs);
    load(n->ty);
    return;
  case ND_ATOMIC_STORE: {
    Type *vt = n->rhs->ty;
    gen_expr(n->rhs);
    int k = is_fp(vt) ? push_xmm0() : push_rax();
    gen_expr(n->lhs);
    enc_mov_rr(code, 8, RDI, RAX);
    if (is_fp(vt))
      enc_movups_load(code, 0, rm_mem(RBP, temp_disp(k)));
    else
      enc_load(code, 8, RAX, rm_mem(RBP, temp_disp(k)));
    pop_temp(k);
    store(vt);
    enc_mfence(code);
    return;
  }
  case ND_EXCH: {
    int sz = n->rhs->ty->size;
    check_atomic_size(n, sz);
    gen_atomic_operand(n->rhs);
    int k = push_rax();
    gen_expr(n->lhs);
    enc_mov_rr(code, 8, RDI, RAX);
    enc_load(code, 8, RDX, rm_mem(RBP, temp_disp(k)));
    pop_temp(k);
    enc_xchg(code, true, sz, rm_mem(RDI, 0), RDX);
    enc_mov_rr(code, 8, RAX, RDX);
    if (is_fp(n->ty))
      enc_movq_xg(code, sz == 8, 0, RAX);
    else
      normalize(n->ty);
    return;
  }
  case ND_CAS: {
    int sz = nx(n)->cas_new->ty->size;
    check_atomic_size(n, sz);
    gen_atomic_operand(nx(n)->cas_new);
    int kn = push_rax();
    gen_expr(nx(n)->cas_old);
    int ke = push_rax();
    gen_expr(nx(n)->cas_addr);
    enc_mov_rr(code, 8, RDI, RAX);
    enc_load(code, 8, RSI, rm_mem(RBP, temp_disp(ke)));
    enc_load(code, 8, RDX, rm_mem(RBP, temp_disp(kn)));
    depth -= 2;
    load_zext(sz, RAX, rm_mem(RSI, 0));
    enc_cmpxchg(code, true, sz, rm_mem(RDI, 0), RDX);
    int lskip = new_label();
    enc_setcc(code, CC_E, RCX);
    emit_jcc(CC_E, lskip);
    enc_store(code, sz, rm_mem(RSI, 0), RAX);   // failure: expected := current
    define_label(lskip);
    enc_extend(code, 1, false, false, RAX, rm_reg(RCX));
    return;
  }
  case ND_ATOMIC_RMW: {
    int sz = n->rhs->ty->size;
    check_atomic_size(n, sz);
    gen_expr(n->rhs);
    int k = push_rax();
    gen_expr(n->lhs);
    enc_mov_rr(code, 8, RDI, RAX);
    enc_load(code, 8, RDX, rm_mem(RBP, temp_disp(k)));
    pop_temp(k);
    bool fetch_first = n->atomic_fetch_first;
    if (nx(n)->atomic_op == AT_ADD || nx(n)->atomic_op == AT_SUB) {
      if (nx(n)->atomic_op == AT_SUB)
        enc_grp3(code, GRP3_NEG, RDX);
      enc_mov_rr(code, 8, RCX, RDX);
      enc_xadd(code, true, sz, rm_mem(RDI, 0), RCX);   // rcx = old value
      if (sz < 8) {
        if (sz == 4)
          enc_mov_rr(code, 4, RCX, RCX);
        else
          enc_extend(code, sz, false, false, RCX, rm_reg(RCX));
      }
      if (!fetch_first)
        enc_alu_rr(code, ALU_ADD, 8, RCX, RDX);
      enc_mov_rr(code, 8, RAX, RCX);
    } else {
      int lloop = new_label();
      load_zext(sz, RAX, rm_mem(RDI, 0));
      define_label(lloop);
      enc_mov_rr(code, 8, RCX, RAX);
      switch (nx(n)->atomic_op) {
      case AT_AND: case AT_NAND: enc_alu_rr(code, ALU_AND, 8, RCX, RDX); break;
      case AT_OR: enc_alu_rr(code, ALU_OR, 8, RCX, RDX); break;
      case AT_XOR: enc_alu_rr(code, ALU_XOR, 8, RCX, RDX); break;
      default: unreachable();
      }
      if (nx(n)->atomic_op == AT_NAND)
        enc_grp3(code, GRP3_NOT, RCX);
      enc_cmpxchg(code, true, sz, rm_mem(RDI, 0), RCX);
      emit_jcc(CC_NE, lloop);
      if (!fetch_first)
        enc_mov_rr(code, 8, RAX, RCX);
    }
    normalize(n->ty);
    return;
  }
  default:
    unreachable();
  }
}

// va_start: fill the va_list at lhs (its address) for this function.
static void gen_va_start(Node *n) {
  gen_expr(n->lhs);
  if (target.ms_abi) {
    // va_list is a char * to the slot after the named parameters' slots.
    enc_lea(code, RCX, rm_mem(RBP, MS_PARAM_BASE + 8 * (int64_t)va_gp_named));
    enc_store(code, 8, rm_mem(RAX, 0), RCX);
    return;
  }
  enc_mov_imm(code, RCX, va_gp_named * 8);
  enc_store(code, 4, rm_mem(RAX, 0), RCX);
  enc_mov_imm(code, RCX, 48 + 16 * va_fp_named);
  enc_store(code, 4, rm_mem(RAX, 4), RCX);
  enc_lea(code, RCX, rm_mem(RBP, 16 + va_stack_named));
  enc_store(code, 8, rm_mem(RAX, 8), RCX);
  enc_lea(code, RCX, rm_mem(RBP, va_save_off));
  enc_store(code, 8, rm_mem(RAX, 16), RCX);
}

// va_arg (SysV psABI 3.5.7): leaves the argument's address in rax.
static void gen_va_arg(Node *n) {
  Type *t = n->ty->base;
  if (target.ms_abi) {
    // One 8-byte slot per argument; a by-pointer value's slot holds its address.
    gen_expr(n->lhs);
    enc_load(code, 8, RDX, rm_mem(RAX, 0));
    enc_lea(code, RCX, rm_mem(RDX, 8));
    enc_store(code, 8, rm_mem(RAX, 0), RCX);
    if (!ms_by_value(t))
      enc_load(code, 8, RDX, rm_mem(RDX, 0));
    enc_mov_rr(code, 8, RAX, RDX);
    return;
  }
  ArgClass c = classify(t);
  int lover = new_label(), ldone = new_label();
  gen_expr(n->lhs);
  enc_mov_rr(code, 8, R11, RAX);   // r11 = address of the va_list
  if (c.mem || c.n == 0 || c.x87 || in_ymm(t)) {
    emit_jmp(lover);
  } else if (t->kind == TY_INT128) {
    // Both halves come from two consecutive GP save slots, so the value is
    // contiguous in the register save area: its address is the result.
    enc_load(code, 4, RCX, rm_mem(R11, 0));
    enc_alu_ri(code, ALU_CMP, 4, rm_reg(RCX), 32);
    emit_jcc(CC_A, lover);
    enc_load(code, 8, RDX, rm_mem(R11, 16));
    enc_alu_rr(code, ALU_ADD, 8, RDX, RCX);
    enc_alu_ri(code, ALU_ADD, 4, rm_reg(RCX), 16);
    enc_store(code, 4, rm_mem(R11, 0), RCX);
    emit_jmp(ldone);
  } else if (is_fp(t) || c.wide) {
    enc_load(code, 4, RCX, rm_mem(R11, 4));
    enc_alu_ri(code, ALU_CMP, 4, rm_reg(RCX), 160);
    emit_jcc(CC_A, lover);
    enc_load(code, 8, RDX, rm_mem(R11, 16));
    enc_alu_rr(code, ALU_ADD, 8, RDX, RCX);
    enc_alu_ri(code, ALU_ADD, 4, rm_reg(RCX), 16);
    enc_store(code, 4, rm_mem(R11, 4), RCX);
    emit_jmp(ldone);
  } else if (!is_agg(t)) {
    enc_load(code, 4, RCX, rm_mem(R11, 0));
    enc_alu_ri(code, ALU_CMP, 4, rm_reg(RCX), 40);
    emit_jcc(CC_A, lover);
    enc_load(code, 8, RDX, rm_mem(R11, 16));
    enc_alu_rr(code, ALU_ADD, 8, RDX, RCX);
    enc_alu_ri(code, ALU_ADD, 4, rm_reg(RCX), 8);
    enc_store(code, 4, rm_mem(R11, 0), RCX);
    emit_jmp(ldone);
  } else {
    // Struct in registers: gather its eightbytes into the per-node scratch.
    int ng, ns;
    regs_needed(c, &ng, &ns);
    enc_load(code, 4, RCX, rm_mem(R11, 0));
    enc_alu_ri(code, ALU_CMP, 4, rm_reg(RCX), 48 - 8 * ng);
    emit_jcc(CC_A, lover);
    enc_load(code, 4, RCX, rm_mem(R11, 4));
    enc_alu_ri(code, ALU_CMP, 4, rm_reg(RCX), 176 - 16 * ns);
    emit_jcc(CC_A, lover);
    local_lea(RDI, n->var);
    enc_load(code, 8, RSI, rm_mem(R11, 16));
    enc_load(code, 4, RCX, rm_mem(R11, 0));
    enc_alu_rr(code, ALU_ADD, 8, RSI, RCX);
    enc_load(code, 8, R8, rm_mem(R11, 16));
    enc_load(code, 4, RCX, rm_mem(R11, 4));
    enc_alu_rr(code, ALU_ADD, 8, R8, RCX);
    int gi = 0, si = 0;
    for (int e = 0; e < c.n; e++) {
      if (c.cls[e] == CL_INT)
        enc_load(code, 8, RCX, rm_mem(RSI, 8 * gi++));
      else
        enc_load(code, 8, RCX, rm_mem(R8, 16 * si++));
      enc_store(code, 8, rm_mem(RDI, 8 * e), RCX);
    }
    enc_alu_ri(code, ALU_ADD, 4, rm_mem(R11, 0), 8 * ng);
    enc_alu_ri(code, ALU_ADD, 4, rm_mem(R11, 4), 16 * ns);
    local_lea(RDX, n->var);
    emit_jmp(ldone);
  }

  // Overflow area (stack-passed arguments). The pointer is aligned to the
  // type's alignment (8, 16, 32, ...), as GCC does for over-aligned types.
  define_label(lover);
  enc_load(code, 8, RDX, rm_mem(R11, 8));
  if (t->align > 8) {
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RDX), t->align - 1);
    enc_alu_ri(code, ALU_AND, 8, rm_reg(RDX), -t->align);
  }
  enc_lea(code, RCX, rm_mem(RDX, stack_slot_size(t)));
  enc_store(code, 8, rm_mem(R11, 8), RCX);
  define_label(ldone);
  enc_mov_rr(code, 8, RAX, RDX);
}

// ===========================================================================
// 8. Statements
// ===========================================================================

static void cmp_imm64(int reg, int64_t v) {
  if (v >= INT32_MIN && v <= INT32_MAX) {
    enc_alu_ri(code, ALU_CMP, 8, rm_reg(reg), v);
  } else {
    enc_mov_imm(code, RCX, v);
    enc_alu_rr(code, ALU_CMP, 8, reg, RCX);
  }
}

// Return a struct/union value (address in rax) from the function.
static void gen_agg_return(Type *rt) {
  if (target.ms_abi) {
    if (ret_in_mem(rt)) {
      enc_load(code, 8, RDX, rm_mem(RBP, hidden_ret_off));
      copy_mem(RDX, 0, RAX, 0, rt->size);
      enc_mov_rr(code, 8, RAX, RDX);
    } else {
      load_zext((int)rt->size, RAX, rm_mem(RAX, 0));
    }
    return;
  }
  ArgClass c = classify(rt);
  if (c.x87_pair) {
    enc_fld_m80(code, rm_mem(RAX, 16));
    enc_fld_m80(code, rm_mem(RAX, 0));
    return;
  }
  if (c.mem) {
    enc_load(code, 8, RDX, rm_mem(RBP, hidden_ret_off));
    copy_mem(RDX, 0, RAX, 0, rt->size);
    enc_mov_rr(code, 8, RAX, RDX);
    return;
  }
  if (c.n == 0)
    return;
  if (in_ymm(rt)) {
    enc_load_vec(code, 0, rm_mem(RAX, 0), rt);
    return;
  }
  copy_mem(RBP, scratch_off, RAX, 0, rt->size);
  if (c.x87) {
    enc_fld_m80(code, rm_mem(RBP, scratch_off));
    return;
  }
  if (c.wide) {
    enc_movups_load(code, 0, rm_mem(RBP, scratch_off));
    return;
  }
  static const int ret_gp[2] = {RAX, RDX};
  int gi = 0, si = 0;
  for (int e = 0; e < c.n; e++) {
    Rm src = rm_mem(RBP, scratch_off + 8 * e);
    if (c.cls[e] == CL_INT)
      enc_load(code, 8, ret_gp[gi++], src);
    else
      enc_sse(code, PFX_F2, false, 0x10, si++, src);
  }
}

// VLAs or alloca() move rsp at run time. A block that declares a VLA records
// rsp on entry and puts it back on exit; in functions with VLAs only, loops and
// switches do the same for their break/continue targets, and labels for gotos.
// What alloca() returned lasts until the function returns, so in a function
// that calls it only the exit of a VLA's own block releases anything (which
// frees later alloca() storage too, as GCC documents); jumps out of such a
// block leave the storage in place. The saved rsp lives in a spill
// slot (rbp-relative, so moving rsp never disturbs expression temporaries).
static bool uses_dynamic_stack(void) {
  return cur_fn && cur_fn->alloca_bottom;
}

// Jumps, loops and switches release VLA storage.
static bool jumps_restore_sp(void) {
  return uses_dynamic_stack() && !cur_fn->calls_alloca;
}

static int save_sp(void) {
  int k = push_slot();
  enc_mov_rr(code, 8, RAX, RSP);
  enc_store(code, 8, rm_mem(RBP, temp_disp(k)), RAX);
  return k;
}

static void restore_sp(int k) {
  enc_load(code, 8, RSP, rm_mem(RBP, temp_disp(k)));
  note_sp();
}

// Jumps out of VLA scopes (C11 6.2.4: a VLA's storage lasts until its scope
// ends). A label's rsp level is the rsp just after the innermost VLA allocated
// before it in lexical order, or the function's base level if none is live.
// Each label in a function that uses the dynamic stack gets a stub that
// reloads rsp from that level and then jumps to the label. Gotos and &&label
// values in such functions go through the stub, so they also cover computed
// goto. Functions without dynamic storage are unaffected.
typedef struct {
  int64_t level;    // rbp offset of the saved rsp (after the VLA allocation); 0 = base
  bool has_stub;
  int stub;         // label of the stub, valid if has_stub
} LabelSp;

static LabelSp *label_sp;
static int cap_label_sp;
static int64_t *live_vla;         // rbp offsets of saved rsp for live VLA allocations
static int nlive_vla, cap_live_vla;
static int64_t base_sp_off;       // rbp offset of rsp right after the prologue

static LabelSp *label_info(int id) {
  if (id >= cap_label_sp) {
    int ncap = MAX(id + 1, 2 * cap_label_sp);
    label_sp = realloc(label_sp, sizeof(LabelSp) * ncap);
    memset(label_sp + cap_label_sp, 0, sizeof(LabelSp) * (ncap - cap_label_sp));
    cap_label_sp = ncap;
  }
  return &label_sp[id];
}

static void live_vla_push(int64_t off) {
  if (nlive_vla == cap_live_vla) {
    cap_live_vla = cap_live_vla ? cap_live_vla * 2 : 8;
    live_vla = realloc(live_vla, sizeof(int64_t) * cap_live_vla);
  }
  live_vla[nlive_vla++] = off;
}

// Stub that restores rsp to label `id`'s level and jumps there.
static int label_stub(int id) {
  if (!label_info(id)->has_stub) {
    int stub = new_label();
    LabelSp *ls = label_info(id);
    ls->has_stub = true;
    ls->stub = stub;
  }
  return label_info(id)->stub;
}

static void emit_label_stubs(void) {
  for (int id = 0; id < cap_label_sp; id++) {
    LabelSp ls = label_sp[id];
    if (!ls.has_stub)
      continue;
    define_label(ls.stub);
    enc_load(code, 8, RSP, rm_mem(RBP, ls.level ? ls.level : base_sp_off));
    note_sp();
    emit_jmp(id);
  }
}

// ND_TRY. The unwinder enters a function at a landing pad, with the registers
// that the function saved, rbp above all, as they were at the call; rax is the
// exception's pointer and edx the selector. The pads of a function come after
// its last instruction. A pad restores rsp, stores the two values in the
// variables of its ND_TRY and jumps to the handler if the exception is meant
// for it: the selector may be that of an ND_TRY further out.
typedef struct Try Try;
struct Try {
  Try *next;        // the function's next ND_TRY
  Try *outer;       // the ND_TRY around this one
  Node *node;
  EhPad pad;
  int enter;        // label: rax and rdx hold the pointer and the selector
  int handler;
};

static Try *all_try, **last_try;
static Try *cur_try;       // the ND_TRY whose body the code is in
static Try *cur_handler;   // the ND_TRY whose handler the code is in

// The code since `at` was a call.
static void end_call(size_t at, bool nothrow) {
  if (!nothrow)
    eh_call(&eh, at, code->len, cur_try ? &cur_try->pad : NULL);
}

static void gen_try(Node *n) {
  Try *t = xcalloc(1, sizeof(Try)), *handler = cur_handler;
  t->outer = cur_try;
  t->node = n;
  t->pad.cleanup = n->eh_cleanup;
  eh_pad_types(&t->pad, nx(n)->eh_types, nx(n)->eh_ntypes);
  if (cur_try)
    eh_pad_add(&t->pad, &cur_try->pad);
  t->enter = new_label();
  t->handler = new_label();
  *last_try = t;
  last_try = &t->next;

  int end = new_label();
  cur_try = t;
  gen_stmt(nx(n)->then);
  cur_try = t->outer;
  emit_jmp(end);
  define_label(t->handler);
  cur_handler = t;
  gen_stmt(nx(n)->els);
  cur_handler = handler;
  define_label(end);
}

// Goes on with the exception of t outside of it.
static void gen_resume(Try *t) {
  enc_load(code, 8, RAX, rm_mem(RBP, nx(t->node)->eh_ptr->offset));
  enc_load(code, 4, RDX, rm_mem(RBP, nx(t->node)->eh_sel->offset));
  if (t->outer) {
    emit_jmp(t->outer->enter);
    return;
  }
  enc_mov_rr(code, 8, target.ms_abi ? RCX : RDI, RAX);
  if (target.ms_abi)
    enc_alu_ri(code, ALU_SUB, 8, rm_reg(RSP), 32);   // the callee's home area
  size_t call = code->len, at = enc_call(code);
  reloc(at, R_X86_64_PLT32, "_Unwind_Resume", -4);
  eh_call(&eh, call, code->len, NULL);
  enc_ud2(code);
}

static void emit_landing_pads(int64_t frame) {
  for (Try *t = all_try; t; t = t->next) {
    Node *n = t->node;
    t->pad.pos = code->len;
    if (cur_sp_off)
      enc_load(code, 8, RSP, rm_mem(RBP, cur_sp_off));
    else
      enc_lea(code, RSP, rm_mem(RBP, -frame));
    define_label(t->enter);
    enc_store(code, 8, rm_mem(RBP, nx(n)->eh_ptr->offset), RAX);
    enc_store(code, 4, rm_mem(RBP, nx(n)->eh_sel->offset), RDX);
    if (n->eh_cleanup) {
      emit_jmp(t->handler);
      continue;
    }
    for (int i = 0; i < nx(n)->eh_ntypes; i++) {
      enc_alu_ri(code, ALU_CMP, 4, rm_reg(RDX), eh_type_id(nx(n)->eh_types[i]));
      emit_jcc(CC_E, t->handler);
    }
    gen_resume(t);
  }
}

// Set by gen_switch for its body block: case labels jump into that block past
// its entry, so the switch's own save/restore covers it instead.
static bool switch_body_pending;

static void gen_switch(Node *n) {
  int lbrk = label_for_name(nx(n)->brk_label);
  int sp_slot = jumps_restore_sp() ? save_sp() : -1;
  gen_expr(nx(n)->cond);
  bool wide = nx(n)->cond->ty->kind == TY_INT128;
  for (Node *c = nx(n)->case_next; c; c = nx(c)->case_next) {
    int lc = label_for_node(c);
    if (wide) {
      // A case label holds 64 bits; its 128-bit value sign-extends them. The
      // high half of the scrutinee (rdx) must match that extension too.
      if (nx(c)->begin != nx(c)->end)
        error_tok(c->tok, "case ranges on __int128 are not supported yet");
      int skip = new_label();
      cmp_imm64(RAX, nx(c)->begin);
      emit_jcc(CC_NE, skip);
      enc_alu_ri(code, ALU_CMP, 8, rm_reg(RDX), nx(c)->begin < 0 ? -1 : 0);
      emit_jcc(CC_E, lc);
      define_label(skip);
    } else if (nx(c)->begin == nx(c)->end) {
      cmp_imm64(RAX, nx(c)->begin);
      emit_jcc(CC_E, lc);
    } else {
      // begin <= x <= end as one unsigned comparison of x - begin
      enc_mov_rr(code, 8, RDX, RAX);
      enc_mov_imm(code, RCX, nx(c)->begin);
      enc_alu_rr(code, ALU_SUB, 8, RDX, RCX);
      enc_mov_imm(code, RCX, nx(c)->end - nx(c)->begin);
      enc_alu_rr(code, ALU_CMP, 8, RDX, RCX);
      emit_jcc(CC_BE, lc);
    }
  }
  if (nx(n)->default_case)
    emit_jmp(label_for_node(nx(n)->default_case));
  else
    emit_jmp(lbrk);
  switch_body_pending = uses_dynamic_stack() && nx(n)->then->kind == ND_BLOCK;
  gen_stmt(nx(n)->then);
  define_label(lbrk);
  if (sp_slot >= 0) {
    restore_sp(sp_slot);
    pop_temp(sp_slot);
  }
}

static void gen_stmt(Node *n) {
  switch (n->kind) {
  case ND_NULL_EXPR:
    return;
  case ND_BLOCK: {
    bool skip_save = switch_body_pending;
    switch_body_pending = false;
    int sp_slot = uses_dynamic_stack() && !skip_save ? save_sp() : -1;
    int live_outer = nlive_vla;   // VLAs declared in this block end with it
    for (Node *s = n->body; s; s = s->next)
      gen_stmt(s);
    bool has_vla = nlive_vla > live_outer;
    nlive_vla = live_outer;
    if (sp_slot >= 0) {
      if (has_vla)
        restore_sp(sp_slot);
      pop_temp(sp_slot);
    }
    return;
  }
  case ND_IF: {
    int lelse = new_label();
    branch_if_zero(nx(n)->cond, lelse);
    gen_stmt(nx(n)->then);
    if (nx(n)->els) {
      int lend = new_label();
      emit_jmp(lend);
      define_label(lelse);
      gen_stmt(nx(n)->els);
      define_label(lend);
    } else {
      define_label(lelse);
    }
    return;
  }
  case ND_FOR: {
    int lbegin = new_label();
    int lcont = label_for_name(nx(n)->cont_label);
    int lbrk = label_for_name(nx(n)->brk_label);
    if (nx(n)->init)
      gen_stmt(nx(n)->init);
    int sp_slot = jumps_restore_sp() ? save_sp() : -1;
    define_label(lbegin);
    if (nx(n)->cond)
      branch_if_zero(nx(n)->cond, lbrk);
    gen_stmt(nx(n)->then);
    define_label(lcont);
    if (sp_slot >= 0)
      restore_sp(sp_slot);
    if (nx(n)->inc)
      gen_stmt(nx(n)->inc);
    emit_jmp(lbegin);
    define_label(lbrk);
    if (sp_slot >= 0) {
      restore_sp(sp_slot);
      pop_temp(sp_slot);
    }
    return;
  }
  case ND_DO: {
    int lbegin = new_label();
    int lcont = label_for_name(nx(n)->cont_label);
    int lbrk = label_for_name(nx(n)->brk_label);
    int sp_slot = jumps_restore_sp() ? save_sp() : -1;
    define_label(lbegin);
    gen_stmt(nx(n)->then);
    define_label(lcont);
    if (sp_slot >= 0)
      restore_sp(sp_slot);
    branch_if_nonzero(nx(n)->cond, lbegin);
    define_label(lbrk);
    if (sp_slot >= 0) {
      restore_sp(sp_slot);
      pop_temp(sp_slot);
    }
    return;
  }
  case ND_SWITCH:
    gen_switch(n);
    return;
  case ND_CASE:
    define_label(label_for_node(n));
    if (n->lhs)
      gen_stmt(n->lhs);
    return;
  case ND_RETURN:
    if (n->lhs) {
      Type *rt = cur_fn->ty->return_ty;
      gen_expr(n->lhs);
      if (is_agg(rt))
        gen_agg_return(rt);
      else if (target.ms_abi && rt->kind == TY_INT128) {
        enc_store(code, 8, rm_mem(RBP, scratch_off), RAX);   // returned in xmm0
        enc_store(code, 8, rm_mem(RBP, scratch_off + 8), RDX);
        enc_movups_load(code, 0, rm_mem(RBP, scratch_off));
      } else if (target.ms_abi && rt->kind == TY_VECTOR && rt->size == 8)
        enc_movq_gx(code, true, RAX, 0);
      else if (fpk(rt) == TY_LDOUBLE && !target.long_double_is_quad)
        x87_push_from_xmm0(TY_LDOUBLE);
    }
    emit_jmp(ret_label);
    return;
  case ND_GOTO: {
    int target = label_for_name(nx(n)->unique_label);
    emit_jmp(jumps_restore_sp() ? label_stub(target) : target);
    return;
  }
  case ND_GOTO_EXPR:
    gen_expr(n->lhs);
    enc_jmp_r(code, RAX);
    return;
  case ND_LABEL:
    {
      int id = label_for_name(nx(n)->unique_label);
      define_label(id);
      label_info(id)->level = nlive_vla ? live_vla[nlive_vla - 1] : 0;
    }
    if (nx(n)->unique_label) {
      // &&label in a static initializer relocates against this label, so
      // give it a local symbol at the label's offset.
      ObjSymbol *lsym = obj_symbol(out_obj, nx(n)->unique_label);
      obj_define(lsym, text_sec, code->len, 0, ST_NOTYPE);
      lsym->bind = SB_LOCAL;
    }
    if (n->lhs)
      gen_stmt(n->lhs);
    return;
  case ND_TRY:
    gen_try(n);
    return;
  case ND_EH_RESUME:
    gen_resume(cur_handler);
    return;
  default:
    gen_expr(n);
    return;
  }
}

// ===========================================================================
// 9. Frame scan, layout and functions
// ===========================================================================

// Objects that need frame space but are not in Obj.locals: ret_buffer
// temporaries, VLA size objects and va_arg scratch areas.
static Obj **extra_objs;
static int nextra, cap_extra;

static void add_extra(Obj *v) {
  if (nextra == cap_extra) {
    cap_extra = cap_extra ? cap_extra * 2 : 16;
    extra_objs = realloc(extra_objs, sizeof(Obj *) * cap_extra);
  }
  extra_objs[nextra++] = v;
}

// A call whose arguments include an aggregate aligned above 16 bytes may pass
// it on the stack at a 32-byte (or larger) boundary. The caller then aligns
// rsp for the call, because the callee's va_arg aligns the overflow area
// absolutely (as GCC's callee does). gen_funcall keeps the saved rsp in n->var.
static bool call_needs_realign(Node *n) {
  for (Node *a = n->args; a; a = a->next)
    if ((is_agg(a->ty) && a->ty->align > 16) || (a->ty->kind == TY_VECTOR && a->ty->size > 16))
      return true;
  return false;
}

// Type of the saved-rsp slot: 8 bytes, 8-aligned. Only kind, size and align
// are read by frame allocation, so a file-local type keeps this unit-testable.
static Type call_slot_ty = {.kind = TY_LONG, .size = 8, .align = 8};

static bool has_try;   // scan_expr saw an ND_TRY

static void scan_expr(Node *n) {
  for (; n; n = n->next) {
    if (n->kind == ND_VAR && n->var->is_local)
      add_extra(n->var);
    if (n->kind == ND_FUNCALL && n->lhs->kind == ND_VAR && n->lhs->var->ty->kind == TY_FUNC &&
        strstr(n->lhs->var->name, "setjmp"))
      returns_twice_fn = true;
    if ((n->kind == ND_FUNCALL || n->kind == ND_INSN) && n->ret_buffer)
      add_extra(n->ret_buffer);
    if (n->kind == ND_TRY) {
      has_try = true;
      add_extra(nx(n)->eh_ptr);
      add_extra(nx(n)->eh_sel);
    }
    if (n->kind == ND_FUNCALL && call_needs_realign(n)) {
      Obj *s = xcalloc(1, sizeof(Obj));
      s->ty = &call_slot_ty;   // saved rsp
      s->align = 8;
      s->is_local = true;
      n->var = s;
      add_extra(s);
    }
    if (n->kind == ND_ALLOCA && !n->var) {
      // Saved rsp after this allocation (see gen_alloca and label_info).
      Obj *s = xcalloc(1, sizeof(Obj));
      s->ty = n->ty;   // the allocation's pointer type: 8 bytes, 8-aligned
      s->align = 8;
      s->is_local = true;
      n->var = s;
      add_extra(s);
    }
    if (n->kind == ND_VLA_PTR) {
      add_extra(n->var);
      if (tx(n->var->ty)->vla_size)
        add_extra(tx(n->var->ty)->vla_size);
    }
    if (n->kind == ND_VA_ARG && !n->var && is_agg(n->ty->base)) {
      Obj *s = xcalloc(1, sizeof(Obj));
      s->ty = n->ty->base;
      s->align = 16;
      s->is_local = true;
      n->var = s;
      add_extra(s);
    }
    upper |= vex && ((n->ty && n->ty->kind == TY_VECTOR && n->ty->size == 32) ||
                     (n->kind == ND_INSN && nx(n)->insn->wide) || n->kind == ND_ASM);
    scan_expr(n->lhs);
    scan_expr(n->rhs);
    scan_expr(nx(n)->cond);
    scan_expr(nx(n)->then);
    scan_expr(nx(n)->els);
    scan_expr(nx(n)->init);
    scan_expr(nx(n)->inc);
    scan_expr(n->body);
    scan_expr(n->args);
    scan_expr(nx(n)->asm_outputs);
    scan_expr(nx(n)->asm_inputs);
    scan_expr(nx(n)->cas_addr);
    scan_expr(nx(n)->cas_old);
    scan_expr(nx(n)->cas_new);
  }
}

// Frame slot for a local. Offsets are negative from rbp; stack-passed
// parameters already have positive offsets and are skipped.
static void assign_local(Obj *v) {
  if (v->offset != 0)
    return;
  int64_t size = v->ty->kind == TY_VLA ? 8 : MAX(v->ty->size, 0);
  int64_t align = MAX(v->ty->align, v->align);
  if (align < 1)
    align = 1;
  if (align > 16) {
    // Pointer slot plus a region big enough to hold an aligned copy.
    v->offset = (int)alloc_frame(8, 8);
    int64_t region = alloc_frame(align_up(size, 8) + align - 1, 16);
    if (nover_aligned == cap_over_aligned) {
      cap_over_aligned = cap_over_aligned ? cap_over_aligned * 2 : 8;
      over_aligned = realloc(over_aligned, sizeof(OverAligned) * cap_over_aligned);
    }
    over_aligned[nover_aligned++] = (OverAligned){v, region, (int)align};
    return;
  }
  v->offset = (int)alloc_frame(align_up(size, 8), align);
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

// A frame of 4096 bytes or more (MS ABI) touches each page from the top, in
// order, so that the guard page below the committed stack is hit first. The
// prologue reserves a 5-byte nop (at probe_at) before its `sub rsp, imm32`;
// for a large frame it becomes a jump to a stub at the end of the function
// that touches the pages below rsp through r11, without moving rsp (as
// __chkstk does), and jumps back to the sub. The unwind info then still
// describes the prologue exactly: rsp changes only in the single sub. rax
// and r11 are free at that point.
static void ms_probe_stub(size_t probe_at, int64_t alloc) {
  size_t stub = code->len;
  enc_mov_rr(code, 8, R11, RSP);
  enc_mov_imm(code, RAX, alloc / 4096);
  size_t loop = code->len;
  enc_alu_ri(code, ALU_SUB, 8, rm_reg(R11), 4096);
  enc_alu_ri(code, ALU_OR, 4, rm_mem(R11, 0), 0);
  enc_alu_ri(code, ALU_SUB, 4, rm_reg(RAX), 1);
  size_t at = enc_jcc(code, CC_NE);
  buf_patch_u32(code, at, (uint32_t)(int32_t)((int64_t)loop - (int64_t)(at + 4)));
  at = enc_jmp(code);
  buf_patch_u32(code, at, (uint32_t)(int32_t)((int64_t)(probe_at + 5) - (int64_t)(at + 4)));
  code->data[probe_at] = 0xE9;
  buf_patch_u32(code, probe_at + 1, (uint32_t)(int32_t)((int64_t)stub - (int64_t)(probe_at + 5)));
}

// MS ABI prologue, in the shape the Windows unwind info describes (see
// win_unwind_emit): the register parameters go to their home slots first,
// addressed from rsp (floating ones from xmm, so each slot holds its
// parameter's value; these stores do not move rsp, so they may precede the
// described part); then
//   push rdi; push rsi; push rbp       (rdi and rsi: callee-saved on Windows,
//                                       scratch here)
//   mov rbp, rsp                       (UWOP_SET_FPREG, frame offset 0)
//   nop5                               (jmp to the page probe, ms_probe_stub)
//   sub rsp, imm32                     (the frame)
// The frame offset is 0 so that the establisher frame Windows computes is
// rbp, the value of __builtin_frame_address(0): msvcrt's _setjmp(buf, frame)
// and longjmp unwind to exactly that frame. By-pointer parameters are copied
// into their locals after the prologue.
static WinUnwind ms_unw;
static size_t ms_fn_start, ms_probe_at;

static void emit_prologue_ms(Obj *fn, ArgPlace *pp, int np, bool ret_mem, size_t *frame_imm) {
  int nreg = ret_mem ? 1 : 0;
  for (int i = 0; i < np; i++)
    if (pp[i].in_regs)
      nreg++;
  if (fn->is_variadic_def)
    nreg = 4;
  // At entry, slot s is at rsp+8+8s (rbp+32+8s once the three pushes are done).
  for (int s = 0; s < nreg && s < 4; s++)
    enc_store(code, 8, rm_mem(RSP, 8 + 8 * s), ms_gp_regs[s]);
  for (int i = 0; i < np; i++)
    if (pp[i].in_regs && !pp[i].addr_only && ms_in_xmm(pp[i].ty))
      enc_sse(code, PFX_F2, false, 0x11, (int)(pp[i].stack_off - MS_PARAM_BASE) / 8,
              rm_mem(RSP, pp[i].stack_off - MS_PARAM_BASE + 8));
  memset(&ms_unw, 0, sizeof(ms_unw));
  static const int pushed[3] = {RDI, RSI, RBP};
  for (int i = 0; i < 3; i++) {
    enc_push(code, pushed[i]);
    win_unwind_op(&ms_unw, WU_PUSH, (int)(code->len - ms_fn_start), pushed[i], 0);
  }
  enc_mov_rr(code, 8, RBP, RSP);
  ms_unw.frame_reg = RBP;
  ms_unw.frame_off = 0;
  win_unwind_op(&ms_unw, WU_SET_FPREG, (int)(code->len - ms_fn_start), RBP, 0);
  ms_probe_at = code->len;
  static const uint8_t nop5[5] = {0x0F, 0x1F, 0x44, 0x00, 0x00};
  for (int i = 0; i < 5; i++)
    buf_u8(code, nop5[i]);
  buf_u8(code, 0x48);          // sub rsp, imm32 (patched with the frame size)
  buf_u8(code, 0x81);
  buf_u8(code, 0xEC);
  *frame_imm = code->len;
  buf_u32(code, 0);
  win_unwind_op(&ms_unw, WU_ALLOC, (int)(code->len - ms_fn_start), 0, 0);   // size set in gen_function

  for (int i = 0; i < nover_aligned; i++) {
    OverAligned *o = &over_aligned[i];
    enc_lea(code, RAX, rm_mem(RBP, o->region_off));
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RAX), o->align - 1);
    enc_alu_ri(code, ALU_AND, 8, rm_reg(RAX), -o->align);
    enc_store(code, 8, rm_mem(RBP, o->var->offset), RAX);
  }

  Obj *p = fn->params;
  for (int i = 0; i < np && p; i++, p = p->next) {
    if (!pp[i].addr_only)
      continue;
    enc_load(code, 8, R11, rm_mem(RBP, pp[i].stack_off));
    if (is_overaligned(p)) {
      enc_load(code, 8, RDX, rm_mem(RBP, p->offset));
      copy_mem(RDX, 0, R11, 0, p->ty->size);
    } else {
      copy_mem(RBP, p->offset, R11, 0, p->ty->size);
    }
  }
}

static void emit_prologue(Obj *fn, ArgPlace *pp, int np, bool ret_mem, size_t *frame_imm) {
  if (target.ms_abi) {
    emit_prologue_ms(fn, pp, np, ret_mem, frame_imm);
    return;
  }
  enc_push(code, RBP);
  eh_cfa(&eh, code->len, RSP, 16);
  eh_saved(&eh, code->len, RBP, false, -16);
  enc_mov_rr(code, 8, RBP, RSP);
  eh_cfa(&eh, code->len, RBP, 16);
  buf_u8(code, 0x48);          // sub rsp, imm32 (patched with the frame size)
  buf_u8(code, 0x81);
  buf_u8(code, 0xEC);
  *frame_imm = code->len;
  buf_u32(code, 0);

  for (int i = 0; i < nover_aligned; i++) {
    OverAligned *o = &over_aligned[i];
    enc_lea(code, RAX, rm_mem(RBP, o->region_off));
    enc_alu_ri(code, ALU_ADD, 8, rm_reg(RAX), o->align - 1);
    enc_alu_ri(code, ALU_AND, 8, rm_reg(RAX), -o->align);
    enc_store(code, 8, rm_mem(RBP, o->var->offset), RAX);
  }

  if (ret_mem)
    enc_store(code, 8, rm_mem(RBP, hidden_ret_off), RDI);

  if (fn->is_variadic_def) {
    for (int i = 0; i < 6; i++)
      enc_store(code, 8, rm_mem(RBP, va_save_off + 8 * i), arg_gp_regs[i]);
    for (int i = 0; i < NUM_SSE_ARG_REGS; i++)
      enc_movups_store(code, rm_mem(RBP, va_save_off + 48 + 16 * i), i);
  }

  Obj *p = fn->params;
  for (int i = 0; i < np && p; i++, p = p->next) {
    ArgPlace *a = &pp[i];
    if (!a->in_regs)
      continue;
    Rm base = rm_mem(RBP, p->offset);
    if (is_overaligned(p)) {
      enc_load(code, 8, R11, rm_mem(RBP, p->offset));
      base = rm_mem(R11, 0);
    }
    if (a->cls.wide) {
      enc_store_vec(code, base, a->sse[0], a->ty);
      continue;
    }
    int gi = 0, si = 0;
    for (int e = 0; e < a->cls.n; e++) {
      Rm dst = base;
      dst.disp += 8 * e;
      if (a->cls.cls[e] == CL_INT)
        enc_store(code, 8, dst, a->gp[gi++]);
      else
        enc_sse(code, PFX_F2, false, 0x11, a->sse[si++], dst);
    }
  }
}

static void gen_function(Obj *fn) {
  cur_fn = fn;
  opt_isa = fn->isa;
  vex = opt_isa & ISA_AVX;
  upper = false;
  depth = 0;
  max_depth = 0;
  slot_next = 0;
  returns_twice_fn = false;
  nlabels = 0;
  nfixups = 0;
  nover_aligned = 0;
  nextra = 0;
  locals_size = 0;
  memset(&str_labels, 0, sizeof(str_labels));

  Type *rt = fn->ty->return_ty;
  bool ret_mem = ret_in_mem(rt);

  text_sec = text_section(out_obj, fn);
  code = &text_sec->data;
  buf_align(code, 16);
  size_t start = code->len;
  ms_fn_start = start;
  ret_label = new_label();

  // Parameter places (stack-passed ones get positive frame offsets).
  int np = 0;
  for (Obj *p = fn->params; p; p = p->next)
    np++;
  ArgPlace *pp = xcalloc(np ? np : 1, sizeof(ArgPlace));
  int gp = ret_mem ? 1 : 0, sse = 0;
  int64_t stack_used = 0;
  int i = 0;
  if (target.ms_abi) {
    // Parameter slot s is at rbp+32+8s (MS_PARAM_BASE): the home area (where
    // the prologue stores the register parameters) or the caller's stack
    // arguments. A by-value parameter lives in its slot; a by-pointer one is
    // copied to a local (addr_only, stack_off is the slot holding the pointer).
    int s = gp;
    for (Obj *p = fn->params; p; p = p->next, i++, s++) {
      pp[i].ty = p->ty;
      pp[i].in_regs = s < 4;
      pp[i].stack_off = MS_PARAM_BASE + 8 * (int64_t)s;
      pp[i].addr_only = !ms_by_value(p->ty);
      if (!pp[i].addr_only)
        p->offset = (int)pp[i].stack_off;
    }
    va_gp_named = s;
  } else {
    for (Obj *p = fn->params; p; p = p->next, i++) {
      pp[i].ty = p->ty;
      place_arg(&pp[i], true, &gp, &sse, &stack_used);
      if (!pp[i].in_regs && (pp[i].cls.mem || pp[i].cls.n))
        p->offset = (int)(16 + pp[i].stack_off);
    }
    va_gp_named = gp;
    va_fp_named = sse;
    va_stack_named = align_up(stack_used, 8);
  }

  // Frame: fixed slots first, then parameters, locals and scanned objects.
  nextra = 0;
  has_try = false;
  scan_expr(fn->body);
  for (Obj *p = fn->params; vex && p; p = p->next)
    upper |= in_ymm(p->ty);
  if (target.ms_abi) {
    if (ret_mem)
      hidden_ret_off = MS_PARAM_BASE;   // the home slot of rcx
  } else {
    if (fn->is_variadic_def)
      va_save_off = alloc_frame(176, 16);
    if (ret_mem)
      hidden_ret_off = alloc_frame(8, 8);
  }
  scratch_off = alloc_frame(16, 16);
  for (Obj *p = fn->params; p; p = p->next)
    assign_local(p);
  for (Obj *v = fn->locals; v; v = v->next)
    assign_local(v);
  for (int k = 0; k < nextra; k++)
    assign_local(extra_objs[k]);
  nlive_vla = 0;
  if (label_sp)
    memset(label_sp, 0, sizeof(LabelSp) * cap_label_sp);
  if (uses_dynamic_stack())
    base_sp_off = alloc_frame(8, 8);
  cur_sp_off = has_try && uses_dynamic_stack() ? alloc_frame(8, 8) : 0;
  all_try = cur_try = cur_handler = NULL;
  last_try = &all_try;

  size_t frame_imm;
  eh_start(&eh, start);
  emit_prologue(fn, pp, np, ret_mem, &frame_imm);
  if (uses_dynamic_stack())
    enc_store(code, 8, rm_mem(RBP, base_sp_off), RSP);
  note_sp();

  int nsaves = asm_fn_saves(fn);
  int64_t *saves = xcalloc(nsaves + 1, sizeof(int64_t));
  for (int k = 0; k < nsaves; k++)
    saves[k] = alloc_frame(16, 16);
  asm_fn_save(out_obj, text_sec, fn, saves, false);
  asm_fn_unwind(&eh, code->len, fn, saves);

  gen_stmt(fn->body);

  // Falling off the end of main returns 0 (C99 5.1.2.2.3).
  if (!strcmp(fn->name, "main") && rt->kind == TY_INT)
    enc_mov_imm(code, RAX, 0);
  define_label(ret_label);
  asm_fn_save(out_obj, text_sec, fn, saves, true);
  if (target.ms_abi ? rt->kind != TY_VECTOR || rt->size != 32 : !in_ymm(rt))
    clean_upper();
  if (target.ms_abi) {
    // The canonical x64 epilogue: lea rsp, [rbp+0]; pops; ret (`leave` and
    // `mov rsp, rbp` are not forms the unwinder recognises).
    enc_lea(code, RSP, rm_mem(RBP, 0));
    enc_pop(code, RBP);
    enc_pop(code, RSI);
    enc_pop(code, RDI);
  } else {
    enc_leave(code);
  }
  enc_ret(code);
  if (uses_dynamic_stack())
    emit_label_stubs();

  int64_t frame = align_to((uint64_t)(locals_size + 16 * (int64_t)max_depth), 16);
  emit_landing_pads(frame);
  buf_patch_u32(code, frame_imm, (uint32_t)frame);
  if (target.ms_abi) {
    ms_unw.ops[ms_unw.nops - 1].val = (uint32_t)frame;   // the sub (>= 16: the scratch slot)
    if (frame >= 4096)
      ms_probe_stub(ms_probe_at, frame);
  }
  fn->stack_size = (int)frame;
  resolve_fixups();

  ObjSymbol *sym = obj_symbol(out_obj, obj_symbol_name(fn));
  obj_define(sym, text_sec, start, code->len - start, ST_FUNC);
  set_func_binding(sym, fn);
  if (target.ms_abi)
    win_unwind_emit(out_obj, text_sec, start, code->len, &ms_unw, &eh);
  eh_emit(out_obj, text_sec, &eh, code->len);
}

void codegen_x86_64(Obj *prog, ObjFile *out) {
  out_obj = out;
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
