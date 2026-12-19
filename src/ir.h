// ir.h - the optimizing backend's intermediate representation.
//
// Used at -O1 and above. Pipeline for one function:
//
//   ir_build.c         Obj (typed AST) -> IrFunc, or NULL when the function
//                      uses something the IR does not cover; the function is
//                      then compiled by the original backend (codegen_*.c).
//   ir_opt.c           IrFunc -> IrFunc (folding, propagation, dead code,
//                      CFG cleanup, compare/branch fusion).
//   ir_regalloc.c      liveness and linear-scan register allocation: every
//                      virtual register gets a physical register or a spill
//                      slot (IrVreg.loc).
//   ir_emit_x86_64.c   allocated IrFunc -> machine code in the ObjFile
//   ir_emit_arm64.c
//
// Ownership: this header and ir.c belong to the orchestrator. Module authors
// must not change declarations here; private helpers stay static.
//
// The IR is NOT in SSA form. A virtual register (vreg) may be assigned in
// several places (a promoted C local variable is one vreg). Control flow is
// a list of basic blocks; each block ends in exactly one terminator
// (IR_JMP, IR_BR, IR_CBR, IR_RET, IR_UNREACHABLE, IR_TRAP) and has no other control
// flow inside it. Calls are ordinary instructions.
//
// Value types. Every vreg has one of four types. 8- and 16-bit C values are
// held extended to I32 (loads extend, stores truncate). Pointers are I64.
//
// Semantics of an I32 value in a 64-bit register: the upper 32 bits are
// undefined. Emitters must use 32-bit operations for I32 (they zero the
// upper half on both targets anyway) and extend explicitly with IR_SEXT /
// IR_ZEXT when an I32 is used as I64.

#ifndef ANDOC_IR_H
#define ANDOC_IR_H

#include "andoc.h"

typedef enum { IRT_I32, IRT_I64, IRT_F32, IRT_F64 } IrType;

static inline bool irt_is_fp(IrType t) { return t == IRT_F32 || t == IRT_F64; }
static inline int irt_size(IrType t) { return (t == IRT_I32 || t == IRT_F32) ? 4 : 8; }

typedef enum {
  // dst = constant. I32/I64: Inst.imm. F32/F64: Inst.fimm.
  IR_CONST,
  // dst = a (same type)
  IR_MOV,

  // Integer arithmetic, dst/a/b all of Inst.type (IRT_I32 or IRT_I64).
  // b may be an immediate (operand kind IRO_IMM).
  IR_ADD, IR_SUB, IR_MUL,
  IR_SDIV, IR_UDIV, IR_SREM, IR_UREM,  // division by zero is undefined
  IR_AND, IR_OR, IR_XOR,
  IR_SHL, IR_SAR, IR_SHR,              // count is b mod width (C UB otherwise)
  IR_NEG, IR_NOT,                      // unary: dst = -a, dst = ~a

  // Bit operations, dst/a of Inst.type (IRT_I32 or IRT_I64), unary.
  // CLZ/CTZ of 0 are undefined (as for the C builtins); POPCNT counts set
  // bits; BSWAP reverses the bytes of the whole I32/I64.
  IR_CLZ, IR_CTZ, IR_POPCNT, IR_BSWAP,

  // Floating point, dst/a/b of Inst.type (IRT_F32 or IRT_F64).
  IR_FADD, IR_FSUB, IR_FMUL, IR_FDIV,
  IR_FNEG,                             // unary

  // dst (IRT_I32, 0 or 1) = a <cond> b. Inst.type is the type of a and b.
  // b may be an immediate for integer compares.
  IR_CMP,

  // Conversions. Inst.type is the destination type; Inst.from_type the
  // source type. Inst.bits (8, 16 or 32) for SEXT/ZEXT: extend the low
  // `bits` of a (I32 or I64) to the destination (I32 or I64).
  IR_SEXT, IR_ZEXT,
  IR_TRUNC,          // I64 -> I32 (low half)
  IR_SITOF,          // signed int (I32/I64) -> F32/F64
  IR_UITOF,          // unsigned int (I32/I64) -> F32/F64
  IR_FTOSI,          // F32/F64 -> signed I32/I64, truncating toward zero
  IR_FTOUI,          // F32/F64 -> unsigned I32/I64
  IR_FEXT,           // F32 -> F64
  IR_FTRUNC,         // F64 -> F32
  IR_BITCAST,        // same size reinterpretation: I32<->F32, I64<->F64

  // Memory. Inst.addr is the address (see IrAddr). Inst.mem_size is 1, 2,
  // 4 or 8; Inst.mem_signed says whether a narrow load sign-extends.
  // LOAD: dst (Inst.type) = *(addr). A load of mem_size 4 into I64 extends
  // by mem_signed; an F32/F64 load has mem_size 4/8.
  // STORE: *(addr) = a, truncated to mem_size (Inst.type is a's type).
  IR_LOAD, IR_STORE,
  // dst (I64) = address of Inst.addr (frame slot, symbol, or vreg+offset).
  IR_ADDR,
  // memcpy(a, b, Inst.imm) / memset(a, 0, Inst.imm): a, b are I64 addresses.
  // The regions do not overlap. Emitters may inline small sizes.
  IR_COPY, IR_ZERO,

  // Call. Inst.callee is a symbol (direct call) or NULL with the target
  // address in operand a. Arguments are Inst.args[0..nargs) (vregs or
  // immediates, each with its IrType in IrOperand.type); Inst.nfixed is the
  // number of named parameters (== nargs unless the callee is variadic,
  // Inst.variadic). Result in dst when Inst.type is valid (has_dst).
  // Only scalar arguments and results: aggregates never reach the IR.
  IR_CALL,

  // dst = the incoming argument number Inst.imm of the function (scalar,
  // in ABI order counting only scalar params). Only in the entry block,
  // before any other instruction except other IR_PARAMs.
  IR_PARAM,

  // Terminators.
  IR_JMP,            // goto target[0]
  IR_BR,             // if (a != 0) goto target[0] else target[1]; a is I32/I64
  IR_CBR,            // if (a <cond> b) goto target[0] else target[1]
  IR_RET,            // return a (if Inst.has_a) / return
  IR_UNREACHABLE,    // __builtin_unreachable(); also after noreturn calls
  IR_TRAP,           // __builtin_trap(): executes a trap instruction (ud2 / brk).
                     // Unlike IR_UNREACHABLE it is reached at run time, so
                     // passes must keep the paths that lead to it.

  IR_NUM_OPS
} IrOp;

typedef enum {
  IRC_EQ, IRC_NE,
  IRC_SLT, IRC_SLE, IRC_SGT, IRC_SGE,
  IRC_ULT, IRC_ULE, IRC_UGT, IRC_UGE,
  // Floating point. FEQ/FLT/FLE/FGT/FGE are false when either side is NaN;
  // FNE is true when either side is NaN (C's != semantics).
  IRC_FEQ, IRC_FNE, IRC_FLT, IRC_FLE, IRC_FGT, IRC_FGE,
} IrCond;

typedef enum { IRO_NONE, IRO_VREG, IRO_IMM } IrOperandKind;

typedef struct {
  IrOperandKind kind;
  int vreg;          // IRO_VREG
  int64_t imm;       // IRO_IMM (integers only; fp constants use IR_CONST)
  IrType type;       // the operand's type (for call arguments)
} IrOperand;

// Address: base + offset. Exactly one base:
//   IRA_VREG: an I64 vreg holding a pointer;
//   IRA_SLOT: a frame slot of this function (IrFunc.slots[slot]);
//   IRA_SYM:  a global object or function (Obj *sym, emitted with the same
//             symbol name and the same PC-relative / GOT rules as the
//             original backend; is_tls objects never reach the IR).
typedef enum { IRA_VREG, IRA_SLOT, IRA_SYM } IrAddrKind;

typedef struct {
  IrAddrKind kind;
  int vreg;
  int slot;
  Obj *sym;
  int64_t offset;
} IrAddr;

typedef struct IrBlock IrBlock;

typedef struct IrInst {
  IrOp op;
  IrType type;
  bool has_dst;      // dst is defined by this instruction
  int dst;           // vreg
  IrOperand a, b;
  IrCond cond;       // IR_CMP, IR_CBR
  int64_t imm;       // IR_CONST (integers), IR_COPY/ZERO size, IR_PARAM index
  double fimm;       // IR_CONST (F32/F64; an F32 constant is (float)fimm)
  IrType from_type;  // conversions
  int bits;          // IR_SEXT / IR_ZEXT
  IrAddr addr;       // IR_LOAD / IR_STORE / IR_ADDR
  int mem_size;
  bool mem_signed;
  bool is_volatile;  // a volatile access: never removed, merged or reordered
  // IR_CALL
  Obj *callee;
  IrOperand *args;
  int nargs, nfixed;
  bool variadic;
  bool is_noreturn;
  // terminators
  IrBlock *target[2];
  bool has_a;        // IR_RET with a value
  Token *tok;        // for error messages; may be NULL
} IrInst;

struct IrBlock {
  int id;            // index in IrFunc.blocks
  IrInst *insts;
  int ninsts, cap;
  // Filled by ir_compute_cfg():
  IrBlock **preds;
  int npreds;
  IrBlock *succs[2];
  int nsuccs;
  int loop_depth;    // 0 outside loops (ir_compute_cfg estimates it)
};

// Physical location of a vreg after register allocation.
typedef enum { IRL_NONE, IRL_REG, IRL_SPILL } IrLocKind;

typedef struct {
  IrLocKind kind;
  int reg;           // target register number (see IrTarget)
  int slot;          // IRL_SPILL: frame slot index in IrFunc.slots
} IrLoc;

typedef struct {
  IrType type;
  IrLoc loc;
  char *name;        // C variable name for promoted locals (debug dumps)
} IrVreg;

typedef struct {
  int64_t size;
  int align;         // at most 16
  int64_t offset;    // assigned by the emitter (frame layout)
  Obj *var;          // the C object, if the slot holds one (debug dumps)
} IrSlot;

typedef struct {
  Obj *fn;
  IrBlock **blocks;  // blocks[0] is the entry; order is the layout order
  int nblocks, cap_blocks;
  IrVreg *vregs;
  int nvregs, cap_vregs;
  IrSlot *slots;
  int nslots, cap_slots;
  IrType ret_type;
  bool has_ret;      // returns a scalar value
  int nparams;       // scalar parameters (IR_PARAM indices 0..nparams-1)
  IrType *param_types;  // nparams entries; set by ir_build for EVERY parameter,
                        // even ones whose IR_PARAM is later removed
} IrFunc;

// --- Construction (ir.c) -------------------------------------------------

IrFunc *ir_new_func(Obj *fn);
IrBlock *ir_new_block(IrFunc *f);          // appended to f->blocks
int ir_new_vreg(IrFunc *f, IrType t, char *name);
int ir_new_slot(IrFunc *f, int64_t size, int align, Obj *var);
IrInst *ir_append(IrBlock *b, IrOp op);    // zeroed instruction at the end
bool ir_is_terminator(IrOp op);
IrOperand ir_vreg_op(IrFunc *f, int vreg);
IrOperand ir_imm_op(int64_t v, IrType t);

// Rebuild preds/succs (and loop_depth estimates) from the terminators.
void ir_compute_cfg(IrFunc *f);
// Remove blocks unreachable from the entry and renumber ids.
void ir_remove_unreachable(IrFunc *f);

// Reads and writes of one instruction, as vreg numbers. ir_inst_uses
// returns the full number of uses (call arguments included, so it can exceed
// IR_MAX_USES) and writes pointers for the first `max` of them. Covers
// operands a/b, an IRA_VREG address and call arguments.
#define IR_MAX_USES 4
int ir_inst_uses(IrInst *in, int **out_ptrs, int max);  // pointers into in (for rewriting)
int ir_inst_def(IrInst *in);                             // dst vreg or -1

// Checks structural invariants (terminators, operand types, targets);
// on failure prints the function and calls error().
void ir_verify(IrFunc *f, const char *when);
// Human-readable dump (used by -fdump-ir and in tests).
void ir_print(IrFunc *f, FILE *out);

// --- Passes --------------------------------------------------------------

// ir_build.c. Returns NULL (and builds nothing visible) when fn uses a
// construct the IR does not support; the caller then uses the old backend.
// Sets *why to a short reason when it returns NULL (for -fdump-ir).
IrFunc *ir_build(Obj *fn, const char **why);

// ir_opt.c. level is the -O level (1, 2, 3, or 's'==2).
void ir_optimize(IrFunc *f, int level);

// Register allocation target description (filled by each emitter).
typedef struct {
  // Allocatable registers, in preference order. Register numbers are the
  // emitter's own (hardware encodings).
  const int *int_regs;  int n_int_regs;
  const int *fp_regs;   int n_fp_regs;
  // For each allocatable register: preserved across calls?
  bool (*callee_saved)(int reg, bool is_fp);
} IrTarget;

// ir_regalloc.c. Assigns IrVreg.loc for every vreg that is used. A vreg
// live across a call gets a callee-saved register or a spill slot. Creates
// spill slots with ir_new_slot. Never assigns registers outside the target's
// lists, so emitters may use the remaining registers as scratch.
void ir_regalloc(IrFunc *f, const IrTarget *t);

// Emitters. Each calls ir_regalloc(f, <its IrTarget>) first, then lays out
// the frame and emits the function (symbol, binding and section exactly as
// codegen_*.c's gen_function does). Return false only for an internal limitation discovered late
// (the caller then falls back to the old backend for this function; the
// emitter must not have written anything to `out` in that case).
bool ir_emit_x86_64(IrFunc *f, ObjFile *out);
bool ir_emit_arm64(IrFunc *f, ObjFile *out);

// Driver (ir.c): build, optimize, allocate and emit fn. Returns false when
// the function must go through the old backend.
bool ir_compile_function(Obj *fn, ObjFile *out);

#endif
