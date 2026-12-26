// insn.h - one machine instruction (or a few) as an expression:
// __builtin_andoc_insn and its kin, and the operations on vectors that vector.c
// writes as instructions. See docs/SIMD.md, "Instructions".
#ifndef ANDOC_INSN_H
#define ANDOC_INSN_H

#include "asm_stmt.h"

#define INSN_MAXOPS 8

typedef enum { INSN_PURE, INSN_LOAD, INSN_STORE } InsnKind;

// A text with the kinds and sizes of its operands and the values of the constant
// ones. There is one object for equal instructions, so pointers can be compared.
typedef struct Insn {
  AsmStmt s;            // its operands: %0 the result (INSN_STORE: the memory), %1 ...
                        // (INSN_LOAD: %1 is the memory)
  InsnKind kind;
  int nregs[INSN_MAXOPS];  // per operand: how many registers (vectors in a structure)
  uint32_t low;         // bit n: operand n must be in v0-v15 (arm64: %n.h[lane])
  int nargs;            // the operands that are not constant, in the order of Node.args
  int arg[INSN_MAXOPS]; // ... and their numbers
  bool tied;            // the first argument that is a value has the result's register
  bool early;           // the result shares no register with other arguments
  bool is_move;         // no text: the result is argument 0
  int mem_size;         // the last argument may be so many bytes of memory, or 0
  bool mem_aligned;     // ... at a multiple of 16 (never with AVX)
  bool wide;            // an operand is a vector of 32 bytes
  struct Insn *vex;     // the instruction with AVX, once known
  int mem_modrm;        // offset of the ModRM byte in the register form, once known
  struct InsnCode *code;  // the bytes, by registers
} Insn;

// The memory operand's number, or -1.
int insn_mem_op(Insn *in);
// ret: the result's type (NULL: INSN_STORE). args: operands with their types, the
// lvalue of the memory first for INSN_LOAD and INSN_STORE. Constant ones are taken
// out of the list.
Insn *new_insn(InsnKind kind, char *text, Type *ret, Node **args, Token *tok);
// The same for a function with AVX: in the VEX encoding, where the result has a
// register of its own. An instruction without that encoding is returned as it is.
Insn *insn_vex(Insn *in);
// The other way, for a comparison that SSE has too, else NULL.
Insn *insn_sse(Insn *in);
// Appends the instruction to sec. reg: the (first) register of each operand by its number;
// of the memory operand, the register with its address.
void insn_emit(ObjFile *o, ObjSection *sec, Insn *in, const int *reg, Token *tok);

// VEX prefixes (vex.c).
bool vex_reads_dst(int pfx, uint8_t op, bool mem);
void vex_prefix(ByteBuf *b, int pfx, int map, bool w, bool wide, int src, int reg, int index, int base);

// For the direct back ends: a register for each operand. All are free there.
void insn_direct_regs(Insn *in, int *reg);

#endif
