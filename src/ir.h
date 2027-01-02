// ir.h - the optimizing backend's intermediate representation.
//
// Used at -O1 and above. Pipeline for one function:
//
//   ir_build.c         Obj (typed AST) -> IrFunc, or NULL when the function
//                      uses something the IR does not cover; the function is
//                      then compiled by the original backend (codegen_*.c).
//   ir_opt.c           IrFunc -> IrFunc (folding, propagation, dead code,
//                      CFG cleanup, compare/branch fusion).
//   ir_complex.c       IrFunc -> IrFunc, only with complex arguments or
//                      results: their parts as the ABI passes them.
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
// Value types. Every vreg has one of five types. 8- and 16-bit C values are
// held extended to I32 (loads extend, stores truncate). Pointers are I64.
//
// Semantics of an I32 value in a 64-bit register: the upper 32 bits are
// undefined. Emitters must use 32-bit operations for I32 (they zero the
// upper half on both targets anyway) and extend explicitly with IR_SEXT /
// IR_ZEXT when an I32 is used as I64.

#ifndef ANDOC_IR_H
#define ANDOC_IR_H

#include "andoc.h"

// IRT_V128 is a 128-bit SIMD value (SSE2 xmm / NEON q register). It lives
// in the fp/vector register class (irt_is_fp is true for it, irt_is_vec
// tells it apart) and is spilled to 16-byte slots aligned to 16. A C vector of
// 16 bytes is one; it is loaded, stored, moved, passed and returned like any
// scalar, and IR_INSN computes with it. (A vector of 8 bytes is an F64.) The
// vectorizer makes others, which it uses in the instructions IR_V* only. Their
// lane type is a property of each instruction (Inst.lane), not of the vreg.
//
// IRT_V256 is a vector of 32 bytes (ymm), only in x86_64 functions with AVX: the
// same, but nothing of the vectorizer, and its spill slots have no more than an
// alignment of 16.
typedef enum { IRT_I32, IRT_I64, IRT_F32, IRT_F64, IRT_V128, IRT_V256 } IrType;

static inline bool irt_is_vec(IrType t) { return t >= IRT_V128; }
static inline bool irt_is_fp(IrType t) { return t >= IRT_F32; }
static inline int irt_size(IrType t) {
  return t == IRT_V256 ? 32 : t == IRT_V128 ? 16 : (t == IRT_I32 || t == IRT_F32) ? 4 : 8;
}
// Lanes of a V128 with lane type t (I32/F32: 4, I64/F64: 2).
static inline int irt_lanes(IrType t) { return 16 / irt_size(t); }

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
  // High half of the full product: dst = (a * b) >> width, computed in
  // double width, signed (SMULH) or unsigned (UMULH). Used by the optimizer
  // for division and remainder by constants. b may be an immediate.
  IR_SMULH, IR_UMULH,

  // Bit operations, dst/a of Inst.type (IRT_I32 or IRT_I64), unary.
  // CLZ/CTZ of 0 are undefined (as for the C builtins); POPCNT counts set
  // bits; BSWAP reverses the bytes of the whole I32/I64.
  IR_CLZ, IR_CTZ, IR_POPCNT, IR_BSWAP,

  // Overflow checks (C23 ckd_*, __builtin_*_overflow): dst (IRT_I32, 0 or
  // 1) = whether a <op> b, computed exactly, is outside the range of
  // Inst.type (IRT_I32 or IRT_I64) read as signed (Inst.is_signed) or
  // unsigned. a and b have Inst.type and are read with the same signedness;
  // b may be an immediate. The wrapped result itself is computed separately
  // with IR_ADD/IR_SUB/IR_MUL (emitters may share the work when the two are
  // adjacent).
  IR_ADDO, IR_SUBO, IR_MULO,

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
  // 4, 8 or (V128, V256) 16, 32; Inst.mem_signed says whether a narrow load sign-extends.
  // Inst.exact: the address of a V128 is known to be a multiple of 16.
  // LOAD: dst (Inst.type) = *(addr). A load of mem_size 4 into I64 extends
  // by mem_signed; an F32/F64 load has mem_size 4/8.
  // STORE: *(addr) = a, truncated to mem_size (Inst.type is a's type).
  IR_LOAD, IR_STORE,
  // dst (I64) = address of Inst.addr (frame slot, symbol, or vreg+offset).
  IR_ADDR,
  // memcpy(a, b, Inst.imm) / memset(a, 0, Inst.imm): a, b are I64 addresses.
  // The regions do not overlap. Emitters may inline small sizes.
  IR_COPY, IR_ZERO,

  // Atomic operations on the object of Inst.mem_size bytes (1, 2, 4, 8) at
  // Inst.addr, all sequentially consistent. For every pass each of them is a call
  // that may read and write all memory (ir_is_atomic): never removed, repeated or
  // moved, and no other access moves over it. Unlike a call it writes no register
  // that the allocator gives out. The address is never that of a slot: an
  // IR_ADDR has that, so that the slot counts as escaped.
  // An old value is dst (none: nobody wants it), extended by mem_signed like that
  // of a narrow load. Of a and b, integers of Inst.type or immediates, the low
  // mem_size bytes count.
  // ALOAD:  dst = *addr. Inst.type may be F32 or F64.
  // ASTORE: *addr = a.
  // XCHG:   dst = *addr, *addr = a.
  // RMW:    dst = *addr, *addr = dst <Inst.vop> a. vop is IR_ADD, IR_SUB, IR_AND,
  //         IR_OR, IR_XOR, or IR_NOT for ~(dst & a).
  // CAS:    dst = *addr, if (dst == a) *addr = b. a is zero-extended from mem_size
  //         bytes, and so is dst: comparing the two tells whether it stored. The
  //         emitters use the flags for an IR_CBR or IR_CMP that does so next.
  IR_ALOAD, IR_ASTORE, IR_XCHG, IR_RMW, IR_CAS,
  // A full memory barrier.
  IR_FENCE,
  // dst (I64) = the address of the thread-local variable Inst.addr.sym (IRA_SYM,
  // without an offset), which is the same in all of the function. Pure, but a call
  // on x86_64 (ir_is_call).
  IR_TLSADDR,

  // Call. Inst.callee is a symbol (direct call) or NULL with the target
  // address in operand a. Arguments are Inst.args[0..nargs) (vregs or
  // immediates, each with its IrType in IrOperand.type); Inst.nfixed is the
  // number of named parameters (== nargs unless the callee is variadic,
  // Inst.variadic). Result in dst when Inst.type is valid (has_dst).
  //
  // Aggregates (struct/union by value; long double never reaches the IR):
  // - argument i with args[i].aggr != NULL: args[i] is an I64 vreg holding
  //   the ADDRESS of the aggregate (args[i].type is IRT_I64); the emitter
  //   copies it into registers / the stack area / a caller-made copy, as the
  //   ABI classifies args[i].aggr, reading the memory at the call.
  // - Inst.aggr != NULL: the call returns that aggregate; it has no dst, and
  //   operand b (an I64 vreg) is the address the emitter writes the result
  //   to (passed as the hidden result pointer when the ABI returns it in
  //   memory: rdi on x86_64, x8 on aarch64). The region does not overlap any
  //   argument's memory.
  // A call reads and writes memory, so passes already keep these in order.
  //
  // Complex numbers (float and double parts) are two values, not an aggregate:
  // - an argument is two operands that follow each other, the real part first,
  //   both with IrOperand.cx set. nargs and nfixed count both;
  // - a result is in dst (the real part) and in the dst of an IR_RES2 that
  //   follows the call.
  //
  // An exception that leaves the call enters the landing pad target[1], if
  // that is set (see "Exceptions" below).
  //
  // ir_lower_complex_abi turns them into what the ABI passes before register
  // allocation. After it no operand has cx, and an IR_RES2 means that the
  // call returns two values, in the first two floating result registers.
  IR_CALL,

  // dst (F32/F64) = the imaginary part of the complex result of the IR_CALL
  // just before this instruction.
  IR_RES2,

  // An asm statement (Inst.as; ir_asm.c). args[] are the values of the
  // operands in registers and the addresses of the operands in memory (I64);
  // IrAsm.arg has the index for each operand. An integer argument may be an
  // immediate. The statement reads and writes memory if it has the "memory"
  // clobber, and else that of its memory operands.
  IR_ASM,
  // A result of the IR_ASM before it, with no other instruction than more of
  // these between: dst = operand Inst.imm of the statement. For
  // Inst.imm >= nops (asm goto) dst (I32) is whether the statement left by its
  // label Inst.imm - nops; an IR_BR on it follows. Inst.bits is 1 for a value
  // that is 0 or 1 (this one, and a condition). Inst.nfixed is the number of the
  // register for an operand in several ones (AsmOperand.list); its value is as
  // many arguments of the statement.
  // It also follows an IR_INSN with several results: Inst.imm is then the number
  // of the register.
  IR_ASMOUT,

  // One machine instruction, or a few, with a text (Inst.insn; insn.h). args[]
  // are the operands in registers, those of a structure of vectors one after
  // another, without the memory of a load or store. An integer one may be an
  // immediate. dst is the result, unless it has several registers (IR_ASMOUT).
  // There is no effect but dst for INSN_PURE: equal ones can be merged and moved.
  // INSN_LOAD reads and INSN_STORE writes Inst.mem_size bytes (0: any number) at
  // Inst.addr. With Inst.insn_mem set, the last operand of an INSN_PURE is not in
  // args but in memory at Inst.addr (ir_insn.c).
  IR_INSN,

  // Part Inst.imm (0 real, 1 imaginary) of the complex product of args[0..4)
  // = a, b, c, d of Inst.type, as the runtime function Inst.callee (__mulsc3,
  // __muldc3) returns it. This is for the unlikely path of a multiplication:
  // no effect but dst, and no register is clobbered.
  IR_CXMUL,

  // A float _Complex packed in one F64 register, the real part in the low half.
  IR_FPAIR,          // dst (F64) = the pair of a and b (F32); x86_64 only
  IR_FPART,          // dst (F32) = part Inst.imm of a (F64)

  // The incoming argument number Inst.imm of the function, counting every
  // C parameter in order (scalars and aggregates; never the hidden result
  // pointer). Only in the entry block, before any other instruction except
  // other IR_PARAMs.
  // - Scalar (Inst.aggr == NULL): dst = the argument.
  // - Aggregate (Inst.aggr != NULL): no dst; the emitter stores the incoming
  //   value into Inst.addr (always an IRA_SLOT address of a slot at least
  //   aggr->size bytes, aligned for it). This is a store to that slot.
  // - A complex parameter is two scalar ones (IrFunc.param_cx).
  IR_PARAM,

  // The prologue, when it is not at the entry (ir_shrink.c). Only after the
  // register allocation.
  IR_ENTER,

  // The first instructions of a landing pad: dst = the exception's pointer
  // (Inst.imm 0, I64) or its selector (Inst.imm 1, I32). Unused ones are
  // removed.
  IR_LPAD,

  // Vectors (128-bit, see IRT_V128). Inst.lane is the lane type (I32, I64,
  // F32 or F64). These are the only instructions that read or write V128
  // values besides IR_MOV; existing scalar passes must leave them alone.
  // - IR_VLOAD:  dst (V128) = the 16 bytes at Inst.addr (any IrAddr form,
  //   indexed included). No alignment is assumed (movups / ldr q).
  // - IR_VSTORE: the 16 bytes at Inst.addr = a (V128). Unaligned.
  // - IR_VSPLAT: dst (V128) = every lane set to a (a scalar vreg of the lane
  //   type, or an integer immediate for integer lanes).
  // - IR_VBIN:   dst (V128) = lane-wise a <Inst.vop> b. vop is one of
  //   IR_ADD, IR_SUB, IR_AND, IR_OR, IR_XOR (integer lanes),
  //   IR_MUL (I32 lanes only; SSE2 has no pmulld, so the x86 emitter
  //   emulates it), IR_SHL, IR_SAR, IR_SHR (integer lanes, b an immediate
  //   count < lane width), IR_FADD, IR_FSUB, IR_FMUL, IR_FDIV (F32/F64
  //   lanes), IR_SITOF (lane F32 from I32 lanes, or F64 from I64 lanes; a
  //   only, b is IRO_NONE; SSE2 has no I64 -> F64 form, so the x86 emitter
  //   accepts only F32), IR_SEXT / IR_ZEXT (lane I64: the I32 lanes 2*imm
  //   and 2*imm+1 of a, i.e. Inst.imm 0 the low half and 1 the high half,
  //   sign- or zero-extended to two I64 lanes; a only, b is IRO_NONE).
  //   a and b are V128 vregs except for the shift count.
  // - IR_VEXTRACT: dst (scalar of the lane type) = lane Inst.imm of a.
  // Vectors never cross calls in a register: ir_regalloc spills a V128 that
  // is live across a call (AAPCS64 only preserves the low 64 bits of v8-v15,
  // and SysV preserves no xmm register).
  IR_VLOAD, IR_VSTORE, IR_VSPLAT, IR_VBIN, IR_VEXTRACT,

  // Terminators.
  IR_JMP,            // goto target[0]
  IR_BR,             // if (a != 0) goto target[0] else target[1]; a is I32/I64
  IR_CBR,            // if (a <cond> b) goto target[0] else target[1]
  IR_RET,            // return a (if Inst.has_a) / return. With Inst.aggr
                     // != NULL, a is an I64 vreg holding the address of the
                     // aggregate to return (a read of that memory); the
                     // emitter loads it into the result registers or copies
                     // it to the hidden result pointer (and returns that
                     // pointer in rax on x86_64). A complex result has its
                     // imaginary part in b (IrFunc.ret_cx).
  IR_RESUME,         // goes on with the exception a (I64) with selector b (I32)
                     // outside the function: _Unwind_Resume(a)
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

// The structs below are kept small (enums in one byte): a large file has
// hundreds of thousands of instructions, several copies of each.
typedef struct {
  IrOperandKind kind : 8;
  IrType type : 8;   // the operand's type (for call arguments)
  bool cx;           // call arguments only: a part of a complex argument
  int vreg;          // IRO_VREG
  int64_t imm;       // IRO_IMM (integers only; fp constants use IR_CONST)
  Type *aggr;        // call arguments only: non-NULL = aggregate passed by
                     // value, the vreg holds its address (see IR_CALL)
} IrOperand;

// Address: base + index * scale + offset, where the index part is present
// only when has_index is set (index: an I64 vreg; scale: 1, 2, 4 or 8).
// The optimizer forms indexed addresses; emitters must accept them with any
// base kind (materializing parts in scratch registers when the target has no
// matching addressing mode). Exactly one base:
//   IRA_VREG: an I64 vreg holding a pointer;
//   IRA_SLOT: a frame slot of this function (IrFunc.slots[slot]);
//   IRA_SYM:  a global object or function (Obj *sym, emitted with the same
//             symbol name and the same PC-relative / GOT rules as the
//             original backend; an is_tls object only in IR_TLSADDR).
typedef enum { IRA_VREG, IRA_SLOT, IRA_SYM } IrAddrKind;

typedef struct {
  IrAddrKind kind : 8;
  bool has_index;
  int8_t scale;      // 1, 2, 4 or 8, when has_index
  int index;         // vreg (I64), when has_index
  int vreg;
  int slot;
  Obj *sym;
  int64_t offset;
} IrAddr;

typedef struct IrBlock IrBlock;

// Shared by the copies of an instruction until ir_asm_prep.
typedef struct IrAsm {
  struct AsmStmt *s;
  int *arg;          // per operand: index in Inst.args, or -1
  struct IrAsmPlan *plan;
} IrAsm;

#define IR_ALIAS_CLASSES 7

typedef struct IrInst {
  IrOp op : 8;
  IrType type : 8;
  bool has_dst;      // dst is defined by this instruction
  IrCond cond : 8;   // IR_CMP, IR_CBR
  int dst;           // vreg
  IrOperand a, b;
  IrAddr addr;       // IR_LOAD / IR_STORE / IR_ADDR
  int64_t imm;       // IR_CONST (integers), IR_COPY/ZERO size, IR_PARAM index
  double fimm;       // IR_CONST (F32/F64; an F32 constant is (float)fimm)
  IrType from_type : 8;  // conversions
  uint8_t bits;      // IR_SEXT / IR_ZEXT
  uint8_t mem_size;
  bool mem_signed;
  uint8_t alias;     // IR_LOAD / IR_STORE: what the object is accessed as; two
                     // accesses with different classes are to different objects.
                     // 0: it may be to any object (alias_class in ir_build.c)
  bool is_volatile;  // a volatile access: never removed, merged or reordered
  bool is_signed;    // IR_ADDO / IR_SUBO / IR_MULO
  IrType lane : 8;   // IR_V*: lane type
  IrOp vop : 8;      // IR_VBIN: the lane-wise operation; IR_RMW
  union {
    Obj *callee;     // IR_CALL, IR_CXMUL
    struct IrAsm *as;  // IR_ASM
    struct Insn *insn; // IR_INSN
  };
  IrOperand *args;
  int nargs, nfixed;
  // terminators
  IrBlock *target[2];
  Type *aggr;        // IR_CALL result / IR_PARAM / IR_RET: the aggregate
                     // type, NULL for scalars (see those ops)
  Token *tok;        // for error messages; may be NULL
  int8_t hint;       // IR_CBR: +1 target[0] is the likely successor, -1
                     // target[1] is, 0 no hint (__builtin_expect; a pass
                     // that swaps the targets must negate it)
  bool has_a;        // IR_RET with a value
  bool variadic;
  bool unproto;      // IR_CALL: the callee has no prototype (MS ABI: its
                     // floating arguments also go in integer registers)
  bool is_noreturn;
  bool is_sret;      // IR_CALL: the first argument is the address of a C++ class
                     // result (Type.is_sret)
  bool is_bool;      // IR_LOAD, IR_ZEXT, IR_PARAM: the result is a bool, 0 or 1
  bool nothrow;      // IR_CALL: no exception leaves it
  bool terminates;   // IR_CALL, with nothrow set, and IR_RESUME: because an exception ends the program there
  bool exact;        // IR_SDIV: no remainder; IR_SAR: the bits shifted out are 0;
                     // IR_LOAD, IR_STORE of a V128: aligned
  bool insn_mem;     // IR_INSN: addr is used
  bool split_copy;   // IR_MOV: a copy that split_loops (ir_regalloc.c) put
                     // on a loop's entry or exit edge. The allocator's copy
                     // coalescing, copy sinking and rotation sinking leave
                     // it alone (merging v' back into v would undo the
                     // split). Set only inside ir_regalloc, after the IR
                     // passes; false everywhere else (ir_append zeroes it).
} IrInst;

// Exceptions. A call in an ND_TRY that can throw ends its block: the call has
// the landing pad as target[1], and only its IR_RES2 and the IR_JMP to the next
// block, or an IR_UNREACHABLE, follow it. ir_compute_edges makes the pad the
// second successor. What the passes rely on (ir_verify checks it):
//  - the next block has no other predecessor, so nothing has to be put between
//    the call and the jump: a pass puts it there;
//  - the results of the call are not live in the pad;
//  - only unwinding enters a pad.
// In the pad, a register has the value that it had at the call only if it is
// callee-saved. That is so for all values that are live out of the call's block.
struct IrBlock {
  int id;            // index in IrFunc.blocks
  EhPad *pad;        // set in a landing pad: the exceptions that enter it
  IrInst *insts;
  int ninsts, cap;
  // Filled by ir_compute_cfg():
  IrBlock **preds;
  int npreds, cap_preds;
  IrBlock *succs[2];
  int nsuccs;
  int loop_depth;    // 0 outside loops (natural loops; ir_compute_cfg)
  bool iv_done;      // ir_opt.c: its loop has had an IV step in this round
  bool framed;       // the prologue has run when it is reached (ir_place_frame)
  bool cold;         // rarely run (ir_layout): reached only through unlikely
                     // branches, or bound for a noreturn call
};

// Physical location of a vreg after register allocation.
// IRL_REMAT: the vreg has one definition, an IR_CONST or an IR_ADDR of a
// symbol or frame slot, and no storage; the emitter recomputes the value at
// each use (and emits nothing for the definition). See ir_regalloc.c.
typedef enum { IRL_NONE, IRL_REG, IRL_SPILL, IRL_REMAT } IrLocKind;

typedef struct {
  IrLocKind kind;
  int reg;           // target register number (see IrTarget)
  int slot;          // IRL_SPILL: frame slot index in IrFunc.slots
} IrLoc;

typedef struct {
  IrType type;
  IrLoc loc;
  bool also_read;    // read by a move that needs no code and was removed with its
                     // block (ir_regalloc): no count of the uses shows that
  char *name;        // C variable name for promoted locals (debug dumps)
} IrVreg;

typedef struct {
  int64_t size;
  int align;         // at most 16
  int64_t offset;    // assigned by the emitter (frame layout)
  Obj *var;          // the C object, if the slot holds one (debug dumps)
  bool whole;        // ir_sroa made it: an aggregate as the ABI passes it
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
  Type *ret_aggr;    // non-NULL: returns this aggregate (has_ret is false)
  int nparams;       // all C parameters (IR_PARAM indices 0..nparams-1)
  IrType *param_types;  // nparams entries; set by ir_build for EVERY parameter,
                        // even ones whose IR_PARAM is later removed;
                        // IRT_I64 for an aggregate parameter
  Type **param_aggr;    // nparams entries (or NULL when the function has no
                        // aggregate parameter): the aggregate's type, else NULL
  bool *param_cx;       // nparams entries (or NULL): the parameter is a part
                        // of a complex one; the two parts follow each other
  bool ret_cx;          // returns two values of type ret_type: IR_RET's a and b
  bool idle;            // in the list of those to pack when there are too many (ir.c)
  uint8_t *packed;      // the instructions and vregs, while ir_pack() has put them away
  bool called_once;     // static, address never taken, and exactly one call
                        // site in the module's built IR (set by the module
                        // driver): ir_inline_once inlines it whatever its size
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

// The landing pad of the call that ends b, or NULL.
IrBlock *ir_unwind(IrBlock *b);

// Block layout (ir_layout.c): marks cold blocks and moves them after the hot
// ones, keeping each group in its current order. Run by ir_regalloc at -O2.
// Sets IrBlock.cold.
void ir_mark_cold(IrFunc *f);
void ir_layout(IrFunc *f);

// ir_shrink.c: the prologue only where something needs it. ir_split_frame comes
// before the register allocation (remat: a flag per vreg, or NULL). ir_place_frame
// comes after it: if it returns true, the prologue is where IR_ENTER is, and an
// IR_RET in a block without `framed` has no frame to undo. The code for the blocks
// is to be in the order of f->blocks: from the first IR_ENTER on, all have the frame.
// saved tells the callee-saved registers, needs which other instructions need the frame.
void ir_split_frame(IrFunc *f, const bool *remat);
bool ir_place_frame(IrFunc *f, bool (*saved)(int reg, bool fp), bool (*needs)(IrInst *in));
// ir_regalloc.c: the vregs live into each block, in rows of W words.
uint64_t *ir_live_in(IrFunc *f, size_t W);

// Rebuild preds/succs (and loop_depth estimates) from the terminators.
void ir_compute_cfg(IrFunc *f);
// The same without the loop depths, which are stale afterwards.
void ir_compute_edges(IrFunc *f);
// Remove blocks unreachable from the entry and renumber ids.
void ir_remove_unreachable(IrFunc *f);     // then ir_compute_cfg
void ir_compact(IrFunc *f);

// Puts the instructions and vregs of f away in about a sixth of the room, until
// ir_unpack(). Nothing but ir_free() may be done to f in between. Neither does
// anything if it has been done already.
void ir_pack(IrFunc *f);
void ir_unpack(IrFunc *f);
void ir_own_args(IrInst *in);               // of a copied instruction: its registers can be renamed
void ir_drop_unreachable(IrFunc *f);       // then ir_compute_edges

// The order in which to place the frame slots: the most used ones first, for
// short offsets. Those that nothing in f refers to are left out, unless used[s]
// is set. Returns how many order[] has.
int ir_slot_order(IrFunc *f, const bool *used, int *order);

// Reads and writes of one instruction, as vreg numbers. ir_inst_uses
// returns the full number of uses (call arguments included, so it can exceed
// IR_MAX_USES) and writes pointers for the first `max` of them. Covers
// operands a/b, an IRA_VREG address and call arguments.
#define IR_MAX_USES 4
bool ir_same_addr(const IrAddr *a, const IrAddr *b);
int ir_inst_uses(IrInst *in, int **out_ptrs, int max);  // pointers into in (for rewriting)
int ir_inst_def(IrInst *in);                             // dst vreg or -1

static inline bool ir_is_atomic(const IrInst *in) { return in->op >= IR_ALOAD && in->op <= IR_FENCE; }
// Whether the emitter makes a call of in, which writes all caller-saved registers.
// (A TLS descriptor of arm64 keeps all but x0, x1 and x30.)
static inline bool ir_is_call(const IrInst *in) {
  return in->op == IR_CALL || (in->op == IR_TLSADDR && target.arch == ARCH_X86_64);
}
// Whether in uses Inst.addr (IR_PARAM's is not counted), and args.
static inline bool ir_has_addr(const IrInst *in) {
  return in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR || in->op == IR_VLOAD ||
         in->op == IR_VSTORE || (in->op == IR_INSN && in->insn_mem) || in->op == IR_TLSADDR ||
         (ir_is_atomic(in) && in->op != IR_FENCE);
}
static inline bool ir_has_args(const IrInst *in) {
  return in->op == IR_CALL || in->op == IR_CXMUL || in->op == IR_ASM || in->op == IR_INSN;
}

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

// ir_complex.c. ir_complex_seen notes that the module has a complex argument
// or result with parts of type t (F32 or F64); ty is its type, a structure
// for the ABI. ir_lower_complex_abi runs after ir_optimize.
void ir_complex_seen(IrType t, Type *ty);
void ir_lower_complex_abi(IrFunc *f);

// ir_asm.c: asm statements. See there.
bool ir_asm_writes_mem(IrInst *in);
bool ir_asm_removable(IrInst *in);
void ir_asm_prep(IrFunc *f);
void ir_asm_avoid(IrInst *in, uint32_t avoid[2]);        // [0] integer, [1] floating registers
int ir_asm_wants(IrInst *in, int arg, int out);
int ir_asm_tied(IrInst *in, IrInst *out);
int ir_asm_outs(IrBlock *b, int k);                      // IR_ASMOUTs after instruction k
void ir_asm_assign(IrFunc *f, IrInst *in, int nout, const uint32_t busy[2], uint32_t owned[2]);
bool ir_asm_frame(IrInst *in, uint32_t used[2], bool *slot_used);
bool ir_asm_calls(IrInst *in);
// What an emitter provides.
typedef struct {
  ObjFile *obj;
  ObjSection *sec;
  IrFunc *f;
  int base;                               // the register that slots are relative to
  int64_t (*slot)(int slot);              // offset of a slot from it
  void (*remat)(int vreg, int reg);       // reg = the value of an IRL_REMAT vreg
  void (*jump_block)(IrBlock *b);
  void (*jump_to)(uint64_t pos);          // to a place before in the section
  uint64_t (*block_pos)(IrBlock *b);
} IrAsmEnv;
void ir_asm_emit(IrAsmEnv *e, IrBlock *b, int k);
void ir_asm_stubs(IrAsmEnv *e);

// ir_opt.c. level is the -O level (1, 2, 3, or 's'==2).
void ir_optimize(IrFunc *f, int level);
// Scalar cleanup only (propagation, folding, CFG, DCE, LICM and, at level
// >= 2, load forwarding; no IV steps, loop rotation or vectorization): run on a callee before it is offered for
// inlining, so its size is measured on cleaned-up IR (see ir_compile_module).
void ir_optimize_early(IrFunc *f, int level);

// ir_sroa.c: splits small aggregates into vregs. Called in the rounds of
// ir_optimize and ir_optimize_early.
bool ir_sroa(IrFunc *f);

// ir_insn.c: vectors and IR_INSN.
void ir_vex(IrFunc *f);
void ir_vec_zero(IrInst *in);       // in, which defines a V128, becomes one that sets it to 0
bool ir_aligned16(IrFunc *f, IrInst *in);   // the address is a multiple of 16 for sure
void ir_fold_insn_mem(IrFunc *f);   // loads into instructions; before the register allocation, for x86_64

// ir_vec.c: loop vectorizer, called from ir_optimize (level >= 2). Turns
// suitable loops into 128-bit vector loops (IR_V*) with a scalar remainder.
// Floating-point reductions, which reorder the additions, only with
// opt_fast_math.
void ir_vectorize(IrFunc *f, int level);
void ir_count_regs(IrFunc *f, int **uses, int **defs);   // ir_insn.c
void ir_fuse(IrFunc *f);        // ir_fma.c: a * b + c in one instruction
void ir_carry_loads(IrFunc *f); // ir_carry.c: a stored value that the next iteration loads
void ir_vec_loops(IrFunc *f);   // ir_vecloop.c: counters and addresses in loops with vectors

// ir_vec.c: outer-loop vectorizer (level >= 2), called by ir_optimize for
// functions with a loop nest after a first optimization pass WITHOUT
// induction-variable strength reduction, so addresses are still in their
// source form (base + sext(i*n + j) * size, with promoted locals as
// counters) and loops are not yet rotated. Vectorizes an outer loop over
// lanes when its body (including inner loops) is uniform across lanes
// (e.g. matmul's j loop), keeping each lane's operations in source order.
// Returns true when it changed f. ir_optimize optimizes f again afterwards.
bool ir_vectorize_outer(IrFunc *f, int level);

// ir_inline.c. Module-level transformations run before ir_optimize.
// ir_inline replaces calls in f whose callee has IR (lookup returns the
// callee's IrFunc after its own tail recursion, inlining and early cleanup,
// which the inliner only reads; NULL when it has none) with a copy of the callee's body, by the inliner's own size and
// depth heuristics; it must not inline a function into itself more than its
// recursion limit and must leave f verifying. ir_tail_recursion turns
// self-recursive calls in tail position (and `return self(...) op x` for
// associative, commutative integer op, with an accumulator) into loops.
typedef IrFunc *(*IrLookup)(Obj *callee);
void ir_inline(IrFunc *f, IrLookup lookup, int level);
bool ir_never_inlined(IrFunc *f);   // too big for ir_inline at any call, but not for ir_inline_once
void ir_inline_once(IrFunc *f, IrLookup lookup, int level);  // called_once callees (ir_inline.c)
void ir_tail_recursion(IrFunc *f, int level);
EhPad *ir_copy_pad(EhPad *p);
// Deep copy of a function's IR (blocks, instructions, vregs, slots).
IrFunc *ir_clone(IrFunc *f);
// Frees what a function's IR takes, apart from the arguments of calls, which
// the inliner's copies share. No other use of f may follow.
void ir_free(IrFunc *f);

// Register allocation target description (filled by each emitter).
typedef struct {
  // Allocatable registers, in preference order. Register numbers are the
  // emitter's own (hardware encodings).
  const int *int_regs;  int n_int_regs;
  const int *fp_regs;   int n_fp_regs;
  // For each allocatable register: preserved across calls?
  bool (*callee_saved)(int reg, bool is_fp);
  // Mask of allocatable fp registers that call setup writes one after another:
  // not for a vreg that is live at a call, as one that it passes.
  uint32_t call_fp;
  // Sets want[v] to the register that the ABI passes v in, as a parameter or an
  // argument of a call; a vreg with -1 there has no such wish. NULL: none.
  void (*wants)(const IrFunc *f, int *want);
  // Rematerialization (both NULL: never). remat_def: may the value defined
  // by this IR_CONST / IR_ADDR be recomputed at its uses? remat_use: may the
  // vreg operand at `use` (a pointer into `in`, as ir_inst_uses gives it)
  // be read as a recomputed value? A vreg is rematerializable only when it
  // has one definition that remat_def accepts and every use is accepted.
  bool (*remat_def)(const IrInst *def);
  bool (*remat_use)(const IrInst *in, const int *use);
  // Is recomputing the value that def defines at this use as cheap as reading
  // it from a register? A vreg with only such uses gets no register.
  bool (*remat_free)(const IrInst *def, const IrInst *in, const int *use);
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

// Driver (ir.c). ir_compile_module builds the IR of every function of prog
// that the IR supports, runs the module-level passes (inlining, tail
// recursion), optimizes and emits them; static functions left without any
// reference are not emitted. ir_handled(fn) then says whether fn was taken
// care of (emitted or dropped); the caller compiles the rest with the old
// backend.
void ir_compile_module(Obj *prog, ObjFile *out);
bool ir_handled(Obj *fn);
bool ir_compile_function(Obj *fn, ObjFile *out);

#endif
