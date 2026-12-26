// asm_stmt.h - asm statements of C functions: operands, constraints, register
// choice and the text for the assembler. parse.c builds an AsmStmt; the direct
// back ends (codegen_*.c) and the IR (ir_asm.c) place its operands.
#ifndef ANDOC_ASM_STMT_H
#define ANDOC_ASM_STMT_H

#include "asm.h"

// Register classes. Numbers are the hardware's; 31 is sp on aarch64.
enum { AC_INT, AC_FP, AC_X87, AC_MMX, AC_NUM };

typedef enum {
  AO_REG,    // in a register of class cls
  AO_MEM,    // the memory at an address
  AO_IMM,    // a constant or the address of a symbol, no register
  AO_FLAG,   // =@cc: a condition, as 0 or 1 in an integer register
} AsmOpKind;

typedef struct {
  char *name;        // of [name], or NULL
  char *constraint;
  Token *tok;
  Type *ty;          // of the C expression
  int size;
  bool is_out;       // one of the outputs
  bool is_in;        // read: an input, or an output with '+'
  bool early;        // '&': written before the inputs are read
  int match;         // an input in the place of this output, or -1

  AsmOpKind kind;    // chosen from the constraint and the type
  int cls;
  uint32_t regs;     // AO_REG: the registers that may be used
  bool pair;         // two registers, the second one is the next (x86: rdx:rax)
  int list;          // aarch64: a structure of 2 to 4 vectors in this many consecutive registers, or 0
  bool mem_ok;       // AO_REG: a place in memory will do too
  bool base_only;    // AO_MEM: the address must be a register alone
  char *imm;         // AO_REG, AO_IMM: the letters for constants, or NULL
  char *flag;        // AO_FLAG: the condition

  int input;         // index in Node.asm_inputs of the value (AO_MEM: of the address), or -1
  Obj *var;          // the local variable that receives the output, or NULL
  bool has_imm;      // the value is a constant: imm_sym + imm_val
  int64_t imm_val;
  Obj *imm_sym;
} AsmOperand;

typedef struct AsmStmt {
  Token *tok;
  char *text;
  bool basic;        // no operand list: the text is used as it is
  bool is_volatile;  // (also without outputs, and with goto)
  bool is_goto;
  AsmOperand *ops;
  int nops, nout;
  uint32_t clobber[AC_NUM];
  bool clobber_mem;
  char **labels;     // the names of the goto labels
  int nlabels;
} AsmStmt;

// Where an operand is, for the template.
typedef struct {
  AsmOpKind kind;
  int reg;                  // AO_REG; -1 is a zero register for constant 0
  int base, index, scale;   // AO_MEM; -1 without
  Obj *sym;                 // AO_MEM (pc-relative), AO_IMM; or NULL
  int64_t val;              // displacement or constant
} AsmLoc;

// The number and class of a register by its name in a clobber list or a register
// variable; false if there is none. "cc" and the like have class AC_NUM.
bool asm_register(char *name, int *cls, int *reg);
int asm_sp(void);

// How many vectors, or 0 if ty is no vector or structure of one to four equal ones;
// *size is the size of one.
int vector_regs(Type *ty, int *size);
// Reads the constraints of all operands and chooses kinds and registers.
void asm_constraints(AsmStmt *s);
// Resolves %[name] and checks the operand numbers of the template.
void asm_check_template(AsmStmt *s);
// Operands that must be in the same register, or in one that is clobbered.
void asm_check_fixed(AsmStmt *s);
// Whether constant v (or an address, with sym) suits the constant letters imm.
bool asm_imm_ok(AsmOperand *op, Obj *sym, int64_t v);
// The text for the assembler. The label operand %lN becomes asm_label_name(id, N).
char *asm_text_of(AsmStmt *s, AsmLoc *loc, int id);
int asm_new_id(void);
char *asm_label_name(int id, int label);

// Choosing registers. One AsmPick is an operand (with its matching input) or an
// address register.
typedef struct {
  int cls;
  uint32_t allowed;
  bool in, out, early, pair;
  int list;          // > 1: that many consecutive registers
  int in_reg;        // the register that holds the value now, or -1
  bool in_dies;      // and is free after the statement
  int in_id;         // equal ids are the same value; -1: unknown
  int out_reg;       // where the result is wanted, or -1
  int reg;           // the choice
} AsmPick;
// busy: registers with other values that are needed later; owned: callee-saved
// ones that the function saves anyway. save receives the busy registers that
// the choice uses all the same. False if the registers do not suffice.
bool asm_pick(AsmPick *p, int n, const uint32_t *clobber, const uint32_t *busy,
              const uint32_t *owned, uint32_t *save);
bool asm_callee_saved(int cls, int reg);

// Text for moves around the statement.
typedef struct { int cls, dst, src; } AsmMove;
void asm_outf(ByteBuf *b, char *fmt, ...);
void asm_moves(ByteBuf *b, AsmMove *m, int n);        // as one parallel move
void asm_load(ByteBuf *b, int cls, int reg, int size, int base, int64_t disp);
void asm_store(ByteBuf *b, int cls, int reg, int size, int base, int64_t disp);
void asm_const(ByteBuf *b, int reg, int64_t v);       // integer register = v
void asm_flag(ByteBuf *b, AsmOperand *op, int reg);   // reg = the condition: on
void asm_extend8(ByteBuf *b, int reg);                // x86 only its low byte, until this
void asm_emit_buf(ObjFile *o, ObjSection *sec, ByteBuf *b, Token *tok);  // assembles and empties b

// References to goto labels in assembled statements.
typedef struct {
  ObjSection *sec;
  uint64_t offset;
  int reloc;
  int id, label;     // asm_label_name(id, label)
  int64_t addend;
} AsmRef;
typedef struct { AsmRef *ref; int n, cap; } AsmRefs;
void asm_emit(ObjFile *o, ObjSection *sec, AsmStmt *s, AsmLoc *loc, AsmRefs *refs, int id);
// Every reference to label of statement id is to offset pos of sec.
void asm_bind_label(ObjFile *o, AsmRefs *refs, int id, int label, ObjSection *sec, uint64_t pos);

// A statement in a function of a direct back end. All values are in the frame,
// at base + offset: in[i] is that of input i.
typedef struct {
  AsmPick *pick;     // per operand
  AsmLoc *loc;
  uint32_t save[2];  // callee-saved registers of operands, saved around the statement
  int nsave;
} AsmPlan;
// The callee-saved registers in the clobber lists of fn, which it saves at its
// start and restores at its end, not just around the statements: code that
// switches stacks names them all to have them in the frame. The number of
// 16-byte places, and the code.
int asm_fn_saves(Obj *fn);
void asm_fn_save(ObjFile *o, ObjSection *sec, Obj *fn, int64_t *save, bool restore);
void asm_fn_unwind(EhFunc *f, uint64_t at, Obj *fn, int64_t *save);   // says where they are, after the saves
AsmPlan asm_direct_plan(AsmStmt *s, Node *inputs);
// Whether memory operand i is (a part of) a local variable that is addressed
// from the frame register. in[] then has the offset of the variable.
bool asm_in_frame(AsmPlan *p, AsmStmt *s, int i);
void asm_direct(ObjFile *o, ObjSection *sec, AsmStmt *s, AsmPlan *p, int64_t *in, int64_t *save,
                AsmRefs *refs, int id);
void asm_direct_after(ObjFile *o, ObjSection *sec, AsmStmt *s, AsmPlan *p, int64_t *save);

#endif
