// ir_build.c - typed AST -> IR (see ir.h).
//
// One function at a time. A pre-scan rejects what the IR does not model;
// the build itself can still bail for an internal limit. Bailing is a
// longjmp back to ir_build, which returns NULL with *why set, so the
// original backend (codegen_x86_64.c) compiles the function instead.
//
// Semantics follow codegen_x86_64.c. In particular:
//  - an integer value is kept extended to 32 bits (I32) or 64 bits (I64),
//    so ND_CAST between integer widths is extension or truncation, and
//    narrowing to char/short re-extends the low bits (normalize() there);
//  - the rhs of a binary operator or comparison is evaluated before the lhs,
//    and an assignment evaluates its address before its value;
//  - a struct value is its address;
//  - a complex number with float or double parts (a structure for the other
//    back ends) is two values: gen_pair.
//
// Layout: blocks are numbered in the order they are placed in the function,
// and a block is placed when code starts filling it, so loops are contiguous
// (ir_compute_cfg estimates loop depth from layout order).
#include <setjmp.h>
#include "insn.h"
#include "ir.h"

// Overflow builtins are lowered to IR_ADDO/SUBO/MULO. Set to false to leave
// them to the direct backends (for example while the emitters lack the ops).
static const bool lower_overflow = true;

typedef struct {
  bool promoted;   // true: the variable lives in `vreg`; false: in `slot`
  int vreg;        // (a complex variable: its real part)
  int im;          // a promoted complex variable: its imaginary part
  int slot;
} VarInfo;

typedef struct {
  Obj *fn;
  IrFunc *f;
  IrBlock *cur;          // block receiving instructions; NULL after a terminator
  jmp_buf jb;
  const char *why;
  HashMap addr_taken;    // Obj * -> (void *)1: locals whose address is taken
  HashMap seen;          // Obj * -> (void *)1: locals referenced in the body
  Obj **seen_list;       // the same locals, in first-reference order
  int nseen, cap_seen;
  HashMap vars;          // Obj * -> VarInfo *
  HashMap labels;        // unique_label string -> IrBlock *
  HashMap cases;         // ND_CASE node * -> IrBlock *
  struct Try *cur_try;       // the ND_TRY whose body is being built
  struct Try *cur_handler;   // the ND_TRY whose handler is being built
  IrInst *last_cbr;      // the IR_CBR emit_cbr made last (gen_cond_br_h sets its hint)
  Obj *tls;              // the thread-local variable whose address tls_blk computed last,
  int tls_vreg;          // and that address
  IrBlock *tls_blk;
} Ctx;

typedef struct Try {
  struct Try *outer;     // the ND_TRY around this one
  Node *node;
  EhPad pad;             // what enters it
  IrBlock *lpad;         // its landing pad, once a call needs one
  IrBlock *enter;        // where the variables have the pointer and the selector
  bool ends;             // instead, an exception ends the program (IrInst.terminates)
} Try;

// The two parts of a complex value.
typedef struct { int re, im; } Pair;

static noreturn void bail(Ctx *c, const char *why) {
  c->why = why;
  longjmp(c->jb, 1);
}

// --- Pointer-keyed maps ----------------------------------------------------

// HashMap keys are byte strings that are not copied; pointer keys get a
// private copy of the pointer's bytes.
static void *ptr_get(HashMap *m, const void *p) {
  return hashmap_get2(m, (char *)&p, sizeof(p));
}

static void ptr_put(HashMap *m, const void *p, void *val) {
  char *key = xcalloc(1, sizeof(p));
  memcpy(key, &p, sizeof(p));
  hashmap_put2(m, key, sizeof(p), val);
}

// --- Types -----------------------------------------------------------------

// The kind of a floating type as the IR sees it: long double with the format
// of double (Windows, target.long_double_is_double) is built exactly as
// double. Other long doubles are not built (type_problem).
static TypeKind fpk(Type *t) {
  return t->kind == TY_LDOUBLE && target.long_double_is_double ? TY_DOUBLE : t->kind;
}
static bool is_fp_ty(Type *t) { return t->kind == TY_FLOAT || fpk(t) == TY_DOUBLE; }
static bool is_agg_ty(Type *t) { return t->kind == TY_STRUCT || t->kind == TY_UNION; }

// A complex type whose values are two vregs. Integer parts stay structures.
static bool is_pair_ty(Type *t) { return t->is_complex && is_fp_ty(t->base); }

// Pointers, arrays and bool count as unsigned (as in codegen_x86_64.c).
static bool is_uns(Type *t) {
  return t->kind == TY_BOOL || t->kind == TY_PTR || t->kind == TY_ARRAY || t->is_unsigned;
}

static bool is_intlike(Type *t) {
  switch (t->kind) {
  case TY_BOOL: case TY_CHAR: case TY_SHORT: case TY_INT: case TY_LONG: case TY_LLONG:
  case TY_ENUM:
    return true;
  default:
    return false;
  }
}

// Types that live in a vreg when they are local variables.
static bool is_scalar_ty(Type *t) {
  return is_intlike(t) || t->kind == TY_PTR || is_fp_ty(t) || t->kind == TY_VECTOR;
}

// Windows x64 passes vectors of 16 bytes by reference, as it does structures, and
// those of 8 bytes in integer registers. (Results: xmm0 and rax.)
static bool vector_by_ref(Type *t) { return target.ms_abi && t->kind == TY_VECTOR && t->size >= 16; }
static bool vector_as_int(Type *t) { return target.ms_abi && t->kind == TY_VECTOR && t->size == 8; }

// Aggregates (struct/union by value) in calls, parameters and results are
// only built when ANDOC_IR_AGGR is set (and not "0"): the emitters for them
// are being brought up, and until then such functions bail as before. The
// orchestrator removes the gate at integration.
static bool aggr_enabled(void) {
  static int on = -1;
  if (on < 0) {
    // On by default; ANDOC_IR_AGGR=0 keeps aggregates on the direct backend
    // (for bisecting).
    const char *e = getenv("ANDOC_IR_AGGR");
    on = !(e && strcmp(e, "0") == 0);
  }
  return on;
}

// Whether a structure of this size is passed and returned in memory whatever
// its members are.
static bool agg_always_mem(Type *t) {
  return target.arch == ARCH_X86_64 ? t->size > 16 : t->size > 64;
}

// The largest alignment of an object in the frame. Only functions with AVX align
// theirs to more than 16.
static int max_align(void) {
  return target.arch == ARCH_X86_64 && !target.ms_abi && (opt_isa & ISA_AVX) ? 4096 : 16;
}

// Reason an aggregate passed or returned by value cannot be built, or NULL.
// Flexible array members, zero-sized and over-aligned types keep the old
// backend (its frame and ABI code treat them specially).
static const char *agg_problem(Type *t, int depth, bool mem) {
  if (!t)
    return NULL;
  if (depth > 32)
    return "type nested too deeply";
  switch (t->kind) {
  case TY_ARRAY:
    return agg_problem(t->base, depth + 1, mem);
  case TY_LDOUBLE:
    return target.long_double_is_double || mem ? NULL : "long double by value";
  case TY_INT128:
    return "__int128 by value";
  case TY_STRUCT: case TY_UNION:
    if (t->is_flexible)
      return "struct or union with a flexible array member by value";
    for (Member *m = t->members; m; m = m->next) {
      const char *p = agg_problem(m->ty, depth + 1, mem);
      if (p)
        return p;
    }
    return NULL;
  default:
    return NULL;
  }
}

// The same check for a top-level aggregate type.
static const char *agg_value_problem(Type *t) {
  if (t->size <= 0)
    return "zero-sized struct or union by value";
  if (t->align > max_align())
    return "over-aligned struct or union by value";
  return agg_problem(t, 0, agg_always_mem(t));
}

static bool only_integers(Type *t, int64_t base, int depth) {
  if (depth > 32)
    return false;
  switch (t->kind) {
  case TY_STRUCT: case TY_UNION:
    if (t->is_complex)
      return false;
    for (Member *m = t->members; m; m = m->next) {
      if (m->ty->size <= 0)
        continue;
      // One that is not aligned is passed in memory on x86_64.
      if (!m->is_bitfield && m->ty->align > 0 && (base + m->offset) % m->ty->align)
        return false;
      if (!only_integers(m->ty, base + m->offset, depth + 1))
        return false;
    }
    return true;
  case TY_ARRAY:
    return only_integers(t->base, base, depth + 1);
  case TY_PTR: case TY_BOOL: case TY_CHAR: case TY_SHORT: case TY_INT: case TY_LONG: case TY_LLONG: case TY_ENUM:
    return true;
  default:
    return false;
  }
}

// The unsigned type as which an aggregate is passed and returned, or NULL. Every
// ABI passes a small one that has only integers and pointers as one integer. As
// such it needs no memory for the call.
static Type *agg_as_int(Type *t) {
  if (t->kind != TY_STRUCT && t->kind != TY_UNION)
    return NULL;
  Type *i = t->size == 8 ? ty_ullong : t->size == 4 ? ty_uint : t->size == 2 ? ty_ushort : t->size == 1 ? ty_uchar : NULL;
  return i && only_integers(t, 0, 0) ? i : NULL;
}

// Unsignedness of a comparison after the usual conversions.
static bool common_unsigned(Type *a, Type *b) {
  int s = MAX(a->size, b->size);
  return (a->size == s && is_uns(a)) || (b->size == s && is_uns(b));
}

// Whether a function is built though a structure that it uses has a member of a
// type that the IR does not model. That is always possible: only an access to
// the member is not, and it is an expression of its own (by value:
// agg_problem). But it is not free: src/parse.c, where half of the functions use
// such a structure (Node), then takes 2.6 times as long to compile at -O2, for
// code of half the size. So it is only done for C++, and in C with
// ANDOC_IR_MEMBERS=1.
static bool members_in_ir(void) {
  static int on = -1;
  if (on < 0) {
    const char *e = getenv("ANDOC_IR_MEMBERS");
    on = e ? strcmp(e, "0") != 0 : opt_cxx_version != 0;
  }
  return on;
}

// Reason the function cannot be built when it has an expression of type t, or
// NULL.
static const char *type_problem(Type *t, int depth) {
  if (!t)
    return NULL;
  if (depth > 32)
    return "type nested too deeply";
  switch (t->kind) {
  case TY_LDOUBLE:
    return target.long_double_is_double ? NULL : "long double";
  case TY_INT128:
    return "__int128";
  case TY_VLA:
    return "variable-length array";
  case TY_ARRAY:
    return type_problem(t->base, depth + 1);
  case TY_STRUCT: case TY_UNION:
    // (_Complex long double is a structure here, but has rules of its own.)
    for (Member *m = members_in_ir() && !t->is_complex ? NULL : t->members; m; m = m->next) {
      const char *p = type_problem(m->ty, depth + 1);
      if (p)
        return p;
    }
    return NULL;
  default:
    return NULL;
  }
}

// IR type of a non-void C value. Aggregates and functions are addresses.
static IrType ir_type(Ctx *c, Type *t) {
  switch (fpk(t)) {
  case TY_FLOAT:
    return IRT_F32;
  case TY_DOUBLE:
    return IRT_F64;
  case TY_VECTOR:
    return t->size == 32 ? IRT_V256 : t->size == 16 ? IRT_V128 : IRT_F64;
  case TY_BOOL: case TY_CHAR: case TY_SHORT: case TY_INT: case TY_ENUM:
    return t->size > 4 ? IRT_I64 : IRT_I32;
  case TY_LONG: case TY_LLONG:
    return t->size > 4 ? IRT_I64 : IRT_I32;   // long is 4 bytes on Windows
  case TY_PTR: case TY_FUNC: case TY_ARRAY: case TY_STRUCT: case TY_UNION:
    return IRT_I64;
  default:
    bail(c, "unsupported value type");
  }
}

// The value of an integer constant of type t, as the IR stores it.
static int64_t imm_of(IrType t, int64_t v) {
  return t == IRT_I32 ? (int64_t)(int32_t)v : v;
}

// Volatile lvalue: the object or a containing object is volatile-qualified.
static bool vol_node(Node *n) {
  if (n->ty && n->ty->is_volatile)
    return true;
  if (n->kind == ND_VAR && n->var->ty->is_volatile)
    return true;
  if (n->kind == ND_MEMBER)
    return vol_node(n->lhs);
  return false;
}

// --- Pre-scan --------------------------------------------------------------

static void note_local(Ctx *c, Obj *v) {
  if (ptr_get(&c->seen, v))
    return;
  ptr_put(&c->seen, v, (void *)1);
  if (c->nseen == c->cap_seen) {
    c->cap_seen = c->cap_seen ? 2 * c->cap_seen : 16;
    c->seen_list = realloc(c->seen_list, sizeof(Obj *) * c->cap_seen);
  }
  c->seen_list[c->nseen++] = v;
}

// The object an lvalue expression designates, for address-taking: an
// ND_ADDR (or a member access, which needs the base's address) of a local
// makes it memory-resident.
static void mark_root(Ctx *c, Node *n) {
  while (n) {
    switch (n->kind) {
    case ND_COMMA:
      n = n->rhs;
      break;
    case ND_MEMBER:
      n = n->lhs;
      break;
    case ND_COND:
      mark_root(c, nx(n)->then);
      n = nx(n)->els;
      break;
    case ND_VAR:
      if (n->var->is_local) {
        note_local(c, n->var);
        ptr_put(&c->addr_taken, n->var, (void *)1);
      }
      return;
    default:
      return;
    }
  }
}

static void scan_call(Ctx *c, Node *n) {
  bool agg_ok = aggr_enabled();
  // ret_buffer is the old backend's frame temp for a struct result; the IR
  // allocates its own.
  if (n->ret_buffer && !agg_ok)
    bail(c, "function returns a struct or union by value");
  if (!n->func_ty)
    bail(c, "call without a function type");
  Type *rt = n->func_ty->return_ty;
  if (is_agg_ty(rt)) {
    if (!agg_ok)
      bail(c, "function returns a struct or union by value");
    const char *p = agg_value_problem(rt);
    if (p)
      bail(c, p);
  }
  if (n->lhs->kind == ND_VAR && n->lhs->var->ty->kind == TY_FUNC) {
    char *name = n->lhs->var->name;
    if (strstr(name, "setjmp") || !strcmp(name, "vfork"))
      bail(c, "call to setjmp-like function");
  }
  for (Node *a = n->args; a; a = a->next)
    if (is_agg_ty(a->ty)) {
      if (!agg_ok)
        bail(c, "struct or union passed by value");
      const char *p = agg_value_problem(a->ty);
      if (p)
        bail(c, p);
    }
}

// Builtins the IR lowers (gen_builtin). The rest fall back to the direct
// backend.
static bool builtin_in_ir(BuiltinKind k) {
  switch (k) {
  case BI_PREFETCH: case BI_TRAP: case BI_UNREACHABLE:
  case BI_CLZ: case BI_CTZ: case BI_POPCOUNT: case BI_PARITY: case BI_FFS:
  case BI_BSWAP16: case BI_BSWAP32: case BI_BSWAP64: case BI_CLRSB: case BI_UMULH:
    return true;
  case BI_ADD_OVERFLOW: case BI_SUB_OVERFLOW: case BI_MUL_OVERFLOW:
    return lower_overflow;
  default:
    return false;
  }
}

static void scan(Ctx *c, Node *n);

static void scan_asm(Ctx *c, Node *n) {
  AsmStmt *s = nx(n)->asm_stmt;
  for (int i = 0; i < s->nops; i++) {
    AsmOperand *op = &s->ops[i];
    if (op->kind == AO_REG && (op->cls > AC_FP || op->pair))
      bail(c, "asm operand on the x87 stack, in an mmx register or a register pair");
  }
  if (target.arch == ARCH_ARM64 && s->clobber[AC_INT] >> 29 & 1)
    bail(c, "asm statement that changes the frame pointer");
  // A variable that is a memory operand stays in memory (its address is
  // taken). Code that switches stacks relies on that.
  scan(c, nx(n)->asm_inputs);
  scan(c, nx(n)->asm_outputs);
}

// The local variable whose address ND_CAS takes for the expected value, if that is
// all it needs the address for; or NULL. The IR reads and writes the variable.
static Obj *cas_local(Node *n) {
  Node *o = nx(n)->cas_old;
  if (o->kind != ND_ADDR || o->lhs->kind != ND_VAR || !o->lhs->var->is_local)
    return NULL;
  Type *t = o->lhs->var->ty;
  return is_scalar_ty(t) && t->kind != TY_VECTOR && t->size == nx(n)->cas_new->ty->size ? o->lhs->var : NULL;
}

// The object of an atomic operation is accessed as type t. The pointer to it has
// another type for the guard of a static variable, of which only one byte is read.
static void check_atomic(Ctx *c, Type *t, Node *addr) {
  if (!is_scalar_ty(t) || t->kind == TY_VECTOR || t->size > 8 || (t->size & (t->size - 1)) ||
      (addr && addr->ty->base && addr->ty->base->size != t->size))
    bail(c, "atomic operation on an object of an unusual type");
}

static void scan(Ctx *c, Node *n) {
  for (; n; n = n->next) {
    const char *p = type_problem(n->ty, 0);
    if (p)
      bail(c, p);
    switch (n->kind) {
    case ND_ASM:
      scan_asm(c, n);
      break;
    case ND_CAS:
      check_atomic(c, nx(n)->cas_new->ty, nx(n)->cas_addr);
      scan(c, nx(n)->cas_addr);
      scan(c, cas_local(n) ? nx(n)->cas_old->lhs : nx(n)->cas_old);
      scan(c, nx(n)->cas_new);
      break;
    case ND_ATOMIC_LOAD:
      check_atomic(c, n->ty, NULL);
      break;
    case ND_EXCH: case ND_ATOMIC_RMW: case ND_ATOMIC_STORE:
      check_atomic(c, n->rhs->ty, n->lhs);
      break;
    case ND_GOTO_EXPR:
      bail(c, "computed goto");
    case ND_LABEL_VAL:
      bail(c, "address of a label");
    case ND_VA_START: case ND_VA_ARG: case ND_VA_COPY:
      bail(c, "variadic argument access");
    case ND_ALLOCA: case ND_VLA_PTR:
      bail(c, "variable-length array or alloca");
    case ND_BUILTIN:
      if (!builtin_in_ir(n->builtin))
        bail(c, "builtin not implemented in the IR");
      break;
    case ND_VAR:
      if (n->var->is_local)
        note_local(c, n->var);
      break;
    case ND_MEMZERO:
      if (n->var && n->var->is_local)
        note_local(c, n->var);
      break;
    case ND_MEMBER:
      if (n->member->is_bitfield && !n->member->bf_unit)
        bail(c, "packed bit-field accessed byte by byte");
      if (!is_pair_ty(n->lhs->ty))   // a part of a pair needs no address
        mark_root(c, n->lhs);
      break;
    case ND_ADDR:
      mark_root(c, n->lhs);
      break;
    case ND_FUNCALL:
      scan_call(c, n);
      break;
    case ND_TRY:
      note_local(c, nx(n)->eh_ptr);
      note_local(c, nx(n)->eh_sel);
      break;
    default:
      break;
    }
    scan(c, n->lhs);
    scan(c, n->rhs);
    scan(c, nx(n)->cond);
    scan(c, nx(n)->then);
    scan(c, nx(n)->els);
    scan(c, nx(n)->init);
    scan(c, nx(n)->inc);
    scan(c, n->body);
    scan(c, n->args);
  }
}

// --- Blocks and instructions -----------------------------------------------

static IrBlock *alloc_block(Ctx *c) {
  (void)c;
  return calloc(1, sizeof(IrBlock));
}

static void jump(Ctx *c, IrBlock *t) {
  if (!c->cur)
    return;
  IrInst *in = ir_append(c->cur, IR_JMP);
  in->target[0] = t;
  c->cur = NULL;
}

// Append b to the function's layout and make it the current block. If the
// current block falls through, it jumps to b.
static void place(Ctx *c, IrBlock *b) {
  jump(c, b);
  IrFunc *f = c->f;
  if (f->nblocks == f->cap_blocks) {
    f->cap_blocks = f->cap_blocks ? 2 * f->cap_blocks : 16;
    f->blocks = realloc(f->blocks, sizeof(IrBlock *) * f->cap_blocks);
  }
  b->id = f->nblocks;
  f->blocks[f->nblocks++] = b;
  c->cur = b;
}

// Code after a terminator is unreachable; it goes in a fresh block that
// ir_remove_unreachable drops.
static IrInst *emit(Ctx *c, IrOp op, IrType t) {
  if (!c->cur)
    place(c, alloc_block(c));
  IrInst *in = ir_append(c->cur, op);
  in->type = t;
  return in;
}

static int new_vreg(Ctx *c, IrType t) {
  return ir_new_vreg(c->f, t, NULL);
}

static IrType vtype(Ctx *c, int v) {
  return c->f->vregs[v].type;
}

static IrOperand vop(Ctx *c, int v) {
  return ir_vreg_op(c->f, v);
}

// dst = op(a, b) with dst of type t; b may be an immediate.
static int emit_bin(Ctx *c, IrOp op, IrType t, int a, IrOperand b) {
  int d = new_vreg(c, t);
  IrInst *in = emit(c, op, t);
  in->has_dst = true;
  in->dst = d;
  in->a = vop(c, a);
  in->b = b;
  return d;
}

// dst = op(a) with dst of type t.
static int emit_un(Ctx *c, IrOp op, IrType t, int a) {
  int d = new_vreg(c, t);
  IrInst *in = emit(c, op, t);
  in->has_dst = true;
  in->dst = d;
  in->a = vop(c, a);
  return d;
}

// Conversions. SEXT/ZEXT extend the low `bits` of a; the others ignore bits.
static int emit_cvt(Ctx *c, IrOp op, IrType dst, int a, int bits) {
  int d = new_vreg(c, dst);
  IrInst *in = emit(c, op, dst);
  in->has_dst = true;
  in->dst = d;
  in->a = vop(c, a);
  in->from_type = vtype(c, a);
  in->bits = bits;
  return d;
}

static void const_into(Ctx *c, int d, int64_t v) {
  IrType t = vtype(c, d);
  IrInst *in = emit(c, IR_CONST, t);
  in->has_dst = true;
  in->dst = d;
  in->imm = imm_of(t, v);
}

static void fconst_into(Ctx *c, int d, double v) {
  IrType t = vtype(c, d);
  IrInst *in = emit(c, IR_CONST, t);
  in->has_dst = true;
  in->dst = d;
  in->fimm = t == IRT_F32 ? (double)(float)v : v;
}

static void zero_into(Ctx *c, int d) {
  IrType t = vtype(c, d);
  if (irt_is_vec(t)) {
    IrInst *in = emit(c, IR_INSN, t);
    ir_vec_zero(in);
    in->has_dst = true;
    in->dst = d;
  } else if (irt_is_fp(t)) {
    fconst_into(c, d, 0);
  } else {
    const_into(c, d, 0);
  }
}

// A new vreg of type t holding zero.
static int zero_vreg(Ctx *c, IrType t) {
  int d = new_vreg(c, t);
  zero_into(c, d);
  return d;
}

static void emit_mov(Ctx *c, int dst, int src);

static Pair new_pair(Ctx *c, IrType t) {
  int re = new_vreg(c, t);
  return (Pair){re, new_vreg(c, t)};
}

static Pair zero_pair(Ctx *c, IrType t) {
  int re = zero_vreg(c, t);
  return (Pair){re, zero_vreg(c, t)};
}

static void mov_pair(Ctx *c, Pair dst, Pair src) {
  emit_mov(c, dst.re, src.re);
  emit_mov(c, dst.im, src.im);
}

static void emit_mov(Ctx *c, int dst, int src) {
  if (vtype(c, dst) != vtype(c, src))
    bail(c, "internal: move between different types");
  IrInst *in = emit(c, IR_MOV, vtype(c, dst));
  in->has_dst = true;
  in->dst = dst;
  in->a = vop(c, src);
}

// dst (I32) = a <cond> b; the type of the comparison is a's type.
static int emit_cmp(Ctx *c, IrCond cond, int a, IrOperand b) {
  int d = new_vreg(c, IRT_I32);
  IrInst *in = emit(c, IR_CMP, vtype(c, a));
  in->has_dst = true;
  in->dst = d;
  in->cond = cond;
  in->a = vop(c, a);
  in->b = b;
  return d;
}

static void emit_cbr(Ctx *c, IrCond cond, int a, IrOperand b, IrBlock *yes, IrBlock *no) {
  IrInst *in = emit(c, IR_CBR, vtype(c, a));
  c->last_cbr = in;
  in->cond = cond;
  in->a = vop(c, a);
  in->b = b;
  in->target[0] = yes;
  in->target[1] = no;
  c->cur = NULL;
}

// Returns v (-1 for none). In a function returning an aggregate, v is the
// I64 address of the result.
static void emit_ret(Ctx *c, int v) {
  IrInst *in = emit(c, IR_RET, c->f->ret_type);
  in->aggr = c->f->ret_aggr;
  if (v >= 0) {
    in->has_a = true;
    in->a = vop(c, v);
  }
  c->cur = NULL;
}

static void emit_ret_pair(Ctx *c, Pair p) {
  emit_ret(c, p.re);
  IrBlock *b = c->f->blocks[c->f->nblocks - 1];
  b->insts[b->ninsts - 1].b = vop(c, p.im);
}

// Extends or truncates an I32 value to the canonical form of integer type t
// (char and short are held sign- or zero-extended in I32).
static int narrow(Ctx *c, int v, Type *t) {
  if (!is_intlike(t) || t->size >= 4)
    return v;
  v = emit_cvt(c, is_uns(t) ? IR_ZEXT : IR_SEXT, IRT_I32, v, t->size * 8);
  c->cur->insts[c->cur->ninsts - 1].is_bool = t->kind == TY_BOOL;
  return v;
}

// Converts value v of C type `from` to C type `to`, as convert() does.
// Returns -1 for void.
static int conv(Ctx *c, int v, Type *from, Type *to) {
  if (to->kind == TY_VOID)
    return -1;
  if (is_agg_ty(to))
    return v;
  if (to->kind == TY_BOOL) {
    if (from->kind == TY_BOOL)
      return v;
    if (is_fp_ty(from))
      return emit_cmp(c, IRC_FNE, v, vop(c, zero_vreg(c, vtype(c, v))));
    return emit_cmp(c, IRC_NE, v, ir_imm_op(0, vtype(c, v)));
  }
  if (from->kind == TY_VECTOR || to->kind == TY_VECTOR) {   // of one size: the same bits
    IrType t = ir_type(c, to);
    if (from->size != to->size)
      bail(c, "internal: conversion of a vector to another size");
    return vtype(c, v) == t ? v : emit_cvt(c, IR_BITCAST, t, v, 0);
  }
  bool ff = is_fp_ty(from), tf = is_fp_ty(to);
  if (ff && tf) {
    if (fpk(from) == fpk(to))
      return v;
    return emit_cvt(c, from->kind == TY_FLOAT ? IR_FEXT : IR_FTRUNC,
                    to->kind == TY_FLOAT ? IRT_F32 : IRT_F64, v, 0);
  }
  if (ff) {
    // Narrow targets go through the 32-bit form and are then extended, as
    // convert_fp_to_int does.
    IrType dst = to->size > 4 ? IRT_I64 : IRT_I32;
    IrOp op = (is_uns(to) && to->size >= 4) ? IR_FTOUI : IR_FTOSI;
    int r = emit_cvt(c, op, dst, v, 0);
    return narrow(c, r, to);
  }
  if (tf) {
    IrOp op = is_uns(from) ? IR_UITOF : IR_SITOF;
    return emit_cvt(c, op, to->kind == TY_FLOAT ? IRT_F32 : IRT_F64, v, 0);
  }
  if (from->kind == to->kind && from->size == to->size && is_uns(from) == is_uns(to))
    return v;
  IrType dt = ir_type(c, to);
  IrType st = vtype(c, v);
  if (dt == st)
    return dt == IRT_I32 ? narrow(c, v, to) : v;
  if (dt == IRT_I64)
    return emit_cvt(c, is_uns(from) ? IR_ZEXT : IR_SEXT, IRT_I64, v, 32);
  return narrow(c, emit_cvt(c, IR_TRUNC, IRT_I32, v, 0), to);
}

// --- Variables and addresses -----------------------------------------------

static VarInfo *var_info(Ctx *c, Obj *v) {
  VarInfo *vi = ptr_get(&c->vars, v);
  if (!vi)
    bail(c, "internal: unknown local variable");
  return vi;
}

// Sets promoted variable v to zero.
static void zero_var(Ctx *c, Obj *v, VarInfo *vi) {
  zero_into(c, vi->vreg);
  if (is_pair_ty(v->ty))
    zero_into(c, vi->im);
}

static bool promotable(Ctx *c, Obj *v) {
  return (is_scalar_ty(v->ty) || is_pair_ty(v->ty)) && !v->ty->is_volatile && !v->ty->is_atomic &&
         !ptr_get(&c->addr_taken, v);
}

// Address of a variable's memory: a frame slot or a global symbol.
static IrAddr var_addr(Ctx *c, Obj *v) {
  if (v->is_tls) {
    if (c->tls != v || !c->cur || c->tls_blk != c->cur) {
      IrInst *in = emit(c, IR_TLSADDR, IRT_I64);
      in->addr = (IrAddr){.kind = IRA_SYM, .sym = v};
      in->has_dst = true;
      in->dst = c->tls_vreg = new_vreg(c, IRT_I64);
      c->tls = v;
      c->tls_blk = c->cur;
    }
    return (IrAddr){.kind = IRA_VREG, .vreg = c->tls_vreg};
  }
  if (!v->is_local)
    return (IrAddr){.kind = IRA_SYM, .sym = v};
  VarInfo *vi = var_info(c, v);
  if (vi->promoted)
    bail(c, "internal: address of a register variable");
  return (IrAddr){.kind = IRA_SLOT, .slot = vi->slot};
}

// The address as an I64 vreg (the address itself when it has no offset).
static int addr_vreg(Ctx *c, IrAddr a) {
  if (a.kind == IRA_VREG && a.offset == 0)
    return a.vreg;
  int d = new_vreg(c, IRT_I64);
  IrInst *in = emit(c, IR_ADDR, IRT_I64);
  in->has_dst = true;
  in->dst = d;
  in->addr = a;
  return d;
}

static int emit_load(Ctx *c, IrAddr a, IrType t, int mem_size, bool sign, bool vol) {
  int d = new_vreg(c, t);
  IrInst *in = emit(c, IR_LOAD, t);
  in->has_dst = true;
  in->dst = d;
  in->addr = a;
  in->mem_size = mem_size;
  in->mem_signed = sign;
  in->is_volatile = vol;
  return d;
}

static void emit_store(Ctx *c, IrAddr a, int v, int mem_size, bool vol) {
  IrInst *in = emit(c, IR_STORE, vtype(c, v));
  in->a = vop(c, v);
  in->addr = a;
  in->mem_size = mem_size;
  in->is_volatile = vol;
}

// Address of the target of a `static T *const p = &target;` global, or -1 if
// the load of p at address a cannot be folded. p is const-qualified at the top
// level (the pointer itself), so its value never changes after its
// initializer; a single pointer-sized relocation at offset 0 gives that
// value, so the load is replaced by the target's address (plus the addend).
// Pointee const, a non-static or volatile p, and no-initializer (zero) p are
// left as loads.
static int fold_const_ptr_load(Ctx *c, IrAddr a, Type *t, bool vol) {
  if (vol || t->kind != TY_PTR || a.kind != IRA_SYM || a.has_index || a.offset != 0)
    return -1;
  Obj *g = a.sym;
  if (!g || g->is_function || g->is_local || !g->is_definition || !g->is_static ||
      g->is_weak || g->is_tls || g->is_tentative || !g->ty || g->ty->kind != TY_PTR ||
      !g->ty->is_const || g->ty->is_volatile || g->ty->size != 8 || !g->rel)
    return -1;
  if (g->rel->next || g->rel->offset != 0)
    return -1;
  Obj *tg = find_global(*g->rel->label);
  if (!tg || tg->is_tls)
    return -1;
  IrAddr na = {.kind = IRA_SYM, .sym = tg, .offset = g->rel->addend};
  return addr_vreg(c, na);
}

// Value of an object of type t at address a. Aggregates and functions are
// their address; arrays decay to it.
static int load_value(Ctx *c, IrAddr a, Type *t, bool vol) {
  switch (fpk(t)) {
  case TY_ARRAY: case TY_FUNC: case TY_STRUCT: case TY_UNION:
    return addr_vreg(c, a);
  case TY_FLOAT:
    return emit_load(c, a, IRT_F32, 4, false, vol);
  case TY_DOUBLE:
    return emit_load(c, a, IRT_F64, 8, false, vol);
  case TY_VECTOR: {
    int v = emit_load(c, a, ir_type(c, t), t->size, false, vol);
    c->cur->insts[c->cur->ninsts - 1].exact = t->align >= 16;
    return v;
  }
  case TY_PTR: {
    int v = fold_const_ptr_load(c, a, t, vol);
    if (v >= 0)
      return v;
    break;
  }
  default:
    break;
  }
  IrType t2 = ir_type(c, t);
  if (t2 == IRT_I64)
    return emit_load(c, a, IRT_I64, 8, false, vol);
  int v = emit_load(c, a, IRT_I32, t->size, !is_uns(t), vol);
  c->cur->insts[c->cur->ninsts - 1].is_bool = t->kind == TY_BOOL;
  return v;
}

static void store_value(Ctx *c, IrAddr a, Type *t, int v, bool vol) {
  int size = t->kind == TY_FLOAT ? 4 : fpk(t) == TY_DOUBLE ? 8 : t->size;
  emit_store(c, a, v, size, vol);
  c->cur->insts[c->cur->ninsts - 1].exact = size == 16 && t->align >= 16;
}

// The I64 address of a new frame temporary holding an aggregate of type t.
static int agg_temp_addr(Ctx *c, Type *t) {
  int slot = ir_new_slot(c->f, t->size, t->align, NULL);
  return addr_vreg(c, (IrAddr){.kind = IRA_SLOT, .slot = slot});
}

// The address of a new zeroed temporary of aggregate type t (the value of a
// `return;` or of falling off the end of an aggregate-returning function).
static int agg_zero_temp(Ctx *c, Type *t) {
  int a = agg_temp_addr(c, t);
  IrInst *in = emit(c, IR_ZERO, IRT_I64);
  in->a = vop(c, a);
  in->imm = t->size;
  return a;
}

static IrAddr gen_addr(Ctx *c, Node *n);
static Pair gen_pair(Ctx *c, Node *n);
static int gen_cas(Ctx *c, Node *n, IrBlock *yes, IrBlock *no, int hint);
static void gen_effects(Ctx *c, Node *n);
static int gen_expr(Ctx *c, Node *n);
static void gen_stmt(Ctx *c, Node *n);
static IrBlock *landing_pad(Ctx *c, Try *t);

// Address of an lvalue (or of an aggregate-valued expression).
static IrAddr gen_addr(Ctx *c, Node *n) {
  switch (n->kind) {
  case ND_VAR:
    return var_addr(c, n->var);
  case ND_DEREF:
    return (IrAddr){.kind = IRA_VREG, .vreg = gen_expr(c, n->lhs)};
  case ND_MEMBER: {
    IrAddr a = gen_addr(c, n->lhs);
    a.offset += n->member->offset;
    return a;
  }
  case ND_COMMA:
    gen_effects(c, n->lhs);
    return gen_addr(c, n->rhs);
  default:
    if (is_agg_ty(n->ty) || n->ty->kind == TY_FUNC || n->ty->kind == TY_ARRAY)
      return (IrAddr){.kind = IRA_VREG, .vreg = gen_expr(c, n)};
    bail(c, "not an lvalue");
  }
}

// --- Bit-fields ------------------------------------------------------------

// Mirrors gen_bitfield_load (non-overhanging fields only).
static int gen_bitfield_load(Ctx *c, Node *n) {
  Member *m = n->member;
  if (m->ty->is_atomic)
    bail(c, "plain access to an _Atomic object");
  IrAddr a = gen_addr(c, n);
  IrType t = m->ty->size == 8 ? IRT_I64 : IRT_I32;
  int bits = irt_size(t) * 8;
  int w = m->bit_width;
  int v = emit_load(c, a, t, m->bf_unit, false, vol_node(n));
  if (m->bit_offset)
    v = emit_bin(c, IR_SHR, t, v, ir_imm_op(m->bit_offset, t));
  if (w < bits) {
    int sh = bits - w;
    v = emit_bin(c, IR_SHL, t, v, ir_imm_op(sh, t));
    v = emit_bin(c, is_uns(m->ty) ? IR_SHR : IR_SAR, t, v, ir_imm_op(sh, t));
  }
  return v;
}

// Mirrors gen_bitfield_assign (non-overhanging fields only). The result is
// the assigned value's low w bits, extended as the field's type.
static int gen_bitfield_assign(Ctx *c, Node *n) {
  Member *m = n->lhs->member;
  IrType t = m->ty->size == 8 ? IRT_I64 : IRT_I32;
  int bits = irt_size(t) * 8;
  int w = m->bit_width, bo = m->bit_offset, sz = m->bf_unit;
  bool vol = vol_node(n->lhs);
  IrAddr a = gen_addr(c, n->lhs);
  int v = gen_expr(c, n->rhs);
  v = conv(c, v, n->rhs->ty, m->ty);
  // The unit is read after the value, as in the original backend.
  int u = emit_load(c, a, t, sz, false, vol);
  uint64_t mask = (w >= 64 ? ~0ULL : ((1ULL << w) - 1)) << bo;
  int cleared = emit_bin(c, IR_AND, t, u, ir_imm_op(imm_of(t, (int64_t)~mask), t));
  int shifted = bo ? emit_bin(c, IR_SHL, t, v, ir_imm_op(bo, t)) : v;
  int masked = emit_bin(c, IR_AND, t, shifted, ir_imm_op(imm_of(t, (int64_t)mask), t));
  int nu = emit_bin(c, IR_OR, t, cleared, vop(c, masked));
  emit_store(c, a, nu, sz, vol);
  int r = v;
  if (w < bits) {
    int sh = bits - w;
    r = emit_bin(c, IR_SHL, t, r, ir_imm_op(sh, t));
    r = emit_bin(c, is_uns(m->ty) ? IR_SHR : IR_SAR, t, r, ir_imm_op(sh, t));
  }
  return r;
}

// --- Expressions -----------------------------------------------------------

static int gen_num(Ctx *c, Node *n) {
  if (is_fp_ty(n->ty)) {
    int d = new_vreg(c, ir_type(c, n->ty));
    fconst_into(c, d, (double)nx(n)->fval);
    return d;
  }
  int d = new_vreg(c, ir_type(c, n->ty));
  const_into(c, d, n->val);
  return d;
}

static Type *fp_common(Type *a, Type *b) {
  if (fpk(a) == TY_DOUBLE)
    return a;
  if (fpk(b) == TY_DOUBLE)
    return b;
  return a;
}

// Evaluates both operands of a comparison, converted to their common type.
// Mirrors gen_compare / gen_fp_compare: rhs first.
static void compare_operands(Ctx *c, Node *n, int *pa, int *pb, bool *fp, bool *uns) {
  Node *l = n->lhs, *r = n->rhs;
  int b = gen_expr(c, r);
  int a = gen_expr(c, l);
  if (is_fp_ty(l->ty) || is_fp_ty(r->ty)) {
    Type *ct = is_fp_ty(l->ty) && is_fp_ty(r->ty) ? fp_common(l->ty, r->ty)
               : is_fp_ty(l->ty) ? l->ty : r->ty;
    *pa = conv(c, a, l->ty, ct);
    *pb = conv(c, b, r->ty, ct);
    *fp = true;
    *uns = false;
    return;
  }
  bool wide = vtype(c, a) == IRT_I64 || vtype(c, b) == IRT_I64;
  Type *ct = wide ? (ty_long->size == 8 ? ty_long : ty_llong) : ty_int;
  *pa = conv(c, a, l->ty, ct);
  *pb = conv(c, b, r->ty, ct);
  *fp = false;
  *uns = common_unsigned(l->ty, r->ty);
}

static IrCond cmp_cond(NodeKind k, bool fp, bool uns) {
  if (fp) {
    switch (k) {
    case ND_EQ: return IRC_FEQ;
    case ND_NE: return IRC_FNE;
    case ND_LT: return IRC_FLT;
    default: return IRC_FLE;
    }
  }
  switch (k) {
  case ND_EQ: return IRC_EQ;
  case ND_NE: return IRC_NE;
  case ND_LT: return uns ? IRC_ULT : IRC_SLT;
  default: return uns ? IRC_ULE : IRC_SLE;
  }
}

static int gen_compare(Ctx *c, Node *n) {
  int a, b;
  bool fp, uns;
  compare_operands(c, n, &a, &b, &fp, &uns);
  return emit_cmp(c, cmp_cond(n->kind, fp, uns), a, vop(c, b));
}

// Branches to yes or no according to the truth of n (short-circuiting &&,
// ||, ! and the comma operator). hint: +1 yes is the likely outcome, -1 no
// is, 0 unknown; __builtin_expect on n (or under a cast of it) sets it, and
// it is passed down through && (a likely true whole makes each part likely
// true), || (likewise for false) and !.
static void gen_cond_br_h(Ctx *c, Node *n, IrBlock *yes, IrBlock *no, int hint) {
  if (n->expect)
    hint = n->expect == 2 ? 1 : -1;
  else if (n->kind == ND_CAST && n->lhs->expect && is_intlike(n->ty) && is_intlike(n->lhs->ty))
    hint = n->lhs->expect == 2 ? 1 : -1;
  switch (n->kind) {
  case ND_LOGAND: {
    IrBlock *mid = alloc_block(c);
    gen_cond_br_h(c, n->lhs, mid, no, hint > 0 ? 1 : 0);
    place(c, mid);
    gen_cond_br_h(c, n->rhs, yes, no, hint);
    return;
  }
  case ND_LOGOR: {
    IrBlock *mid = alloc_block(c);
    gen_cond_br_h(c, n->lhs, yes, mid, hint < 0 ? -1 : 0);
    place(c, mid);
    gen_cond_br_h(c, n->rhs, yes, no, hint);
    return;
  }
  case ND_NOT:
    gen_cond_br_h(c, n->lhs, no, yes, -hint);
    return;
  case ND_CAS:
    gen_cas(c, n, yes, no, hint);
    return;
  case ND_COMMA:
    gen_effects(c, n->lhs);
    gen_cond_br_h(c, n->rhs, yes, no, hint);
    return;
  case ND_EQ: case ND_NE: case ND_LT: case ND_LE: {
    int a, b;
    bool fp, uns;
    compare_operands(c, n, &a, &b, &fp, &uns);
    emit_cbr(c, cmp_cond(n->kind, fp, uns), a, vop(c, b), yes, no);
    break;
  }
  default: {
    int v = gen_expr(c, n);
    if (is_fp_ty(n->ty))
      emit_cbr(c, IRC_FNE, v, vop(c, zero_vreg(c, vtype(c, v))), yes, no);
    else
      emit_cbr(c, IRC_NE, v, ir_imm_op(0, vtype(c, v)), yes, no);
    break;
  }
  }
  c->last_cbr->hint = (int8_t)hint;
}

static void gen_cond_br(Ctx *c, Node *n, IrBlock *yes, IrBlock *no) {
  gen_cond_br_h(c, n, yes, no, 0);
}

// a && b and a || b as a value: 0 or 1 in an I32 vreg.
static int gen_logical(Ctx *c, Node *n) {
  int res = new_vreg(c, IRT_I32);
  IrBlock *yes = alloc_block(c), *no = alloc_block(c), *end = alloc_block(c);
  gen_cond_br(c, n, yes, no);
  place(c, yes);
  const_into(c, res, 1);
  jump(c, end);
  place(c, no);
  const_into(c, res, 0);
  jump(c, end);
  place(c, end);
  return res;
}

static int gen_cond_expr(Ctx *c, Node *n) {
  bool is_void = n->ty->kind == TY_VOID;
  int res = is_void ? -1 : new_vreg(c, ir_type(c, n->ty));
  IrBlock *tb = alloc_block(c), *eb = alloc_block(c), *end = alloc_block(c);
  gen_cond_br(c, nx(n)->cond, tb, eb);
  place(c, tb);
  int v = gen_expr(c, nx(n)->then);
  if (!is_void)
    emit_mov(c, res, conv(c, v, nx(n)->then->ty, n->ty));
  jump(c, end);
  place(c, eb);
  v = gen_expr(c, nx(n)->els);
  if (!is_void)
    emit_mov(c, res, conv(c, v, nx(n)->els->ty, n->ty));
  jump(c, end);
  place(c, end);
  return res;
}

// Mirrors gen_int_binop / gen_fp_binop: rhs first, then lhs.
static int load_lvalue(Ctx *c, IrAddr a, Node *n);
static int alias_class(Node *n);

static int gen_binop(Ctx *c, Node *n) {
  Type *t = n->ty;
  int b = gen_expr(c, n->rhs);
  int a = gen_expr(c, n->lhs);
  if (is_fp_ty(t)) {
    a = conv(c, a, n->lhs->ty, t);
    b = conv(c, b, n->rhs->ty, t);
    IrType ft = ir_type(c, t);
    IrOp op;
    switch (n->kind) {
    case ND_ADD: op = IR_FADD; break;
    case ND_SUB: op = IR_FSUB; break;
    case ND_MUL: op = IR_FMUL; break;
    case ND_DIV: op = IR_FDIV; break;
    default: bail(c, "invalid floating-point operator");
    }
    int d = emit_bin(c, op, ft, a, vop(c, b));
    c->cur->insts[c->cur->ninsts - 1].tok = n->tok;    // for ir_fma.c: the order in the source
    return d;
  }
  IrType it = ir_type(c, t);
  a = conv(c, a, n->lhs->ty, t);
  // Shift counts are converted to the shifted type (count is taken mod width).
  b = conv(c, b, n->rhs->ty, t);
  bool uns = is_uns(t);
  IrOp op;
  switch (n->kind) {
  case ND_ADD: op = IR_ADD; break;
  case ND_SUB: op = IR_SUB; break;
  case ND_MUL: op = IR_MUL; break;
  case ND_DIV: op = uns ? IR_UDIV : IR_SDIV; break;
  case ND_MOD: op = uns ? IR_UREM : IR_SREM; break;
  case ND_BITAND: op = IR_AND; break;
  case ND_BITOR: op = IR_OR; break;
  case ND_BITXOR: op = IR_XOR; break;
  case ND_SHL: op = IR_SHL; break;
  case ND_SHR: op = uns ? IR_SHR : IR_SAR; break;
  default: bail(c, "invalid integer operator");
  }
  int d = emit_bin(c, op, it, a, vop(c, b));
  c->cur->insts[c->cur->ninsts - 1].exact = n->exact;
  return d;
}

// The variable of n when n is a complex variable held in two vregs.
static VarInfo *pair_var(Ctx *c, Node *n) {
  if (n->kind != ND_VAR || !n->var->is_local || !is_pair_ty(n->ty))
    return NULL;
  VarInfo *vi = var_info(c, n->var);
  return vi->promoted ? vi : NULL;
}

// Whether the complex expression n designates an object in memory.
static bool pair_in_memory(Ctx *c, Node *n) {
  return n->kind == ND_DEREF || n->kind == ND_MEMBER || (n->kind == ND_VAR && !pair_var(c, n));
}

// The vreg of member access n when it is a part of a variable in vregs, or -1.
static int part_vreg(Ctx *c, Node *n) {
  VarInfo *vi = pair_var(c, n->lhs);
  return !vi ? -1 : n->member->offset ? vi->im : vi->vreg;
}

static void store_pair(Ctx *c, IrAddr a, Type *t, Pair v, bool vol) {
  store_value(c, a, t->base, v.re, vol);
  a.offset += t->base->size;
  store_value(c, a, t->base, v.im, vol);
}

static Pair assign_pair(Ctx *c, Node *n) {
  Node *l = n->lhs;
  VarInfo *vi = pair_var(c, l);
  if (vi) {
    Pair d = {vi->vreg, vi->im};
    mov_pair(c, d, gen_pair(c, n->rhs));
    return d;
  }
  IrAddr a = gen_addr(c, l);
  Pair v = gen_pair(c, n->rhs);
  store_pair(c, a, l->ty, v, vol_node(l));
  return v;
}

// Mirrors gen_assign and gen_bitfield_assign.
static int gen_assign(Ctx *c, Node *n) {
  Node *l = n->lhs;
  if (l->ty->is_atomic)
    bail(c, "plain access to an _Atomic object");
  if (l->kind == ND_MEMBER && l->member->is_bitfield)
    return gen_bitfield_assign(c, n);
  int part = l->kind == ND_MEMBER ? part_vreg(c, l) : -1;
  if (part >= 0) {
    int v = gen_expr(c, n->rhs);
    emit_mov(c, part, conv(c, v, n->rhs->ty, l->ty));
    return part;
  }
  if (is_agg_ty(l->ty)) {
    if (vol_node(l))
      bail(c, "volatile aggregate assignment");
    int dst = addr_vreg(c, gen_addr(c, l));
    if (l->kind == ND_VAR && n->rhs->kind == ND_VAR && n->rhs->var == l->var)
      return dst;   // self-assignment: nothing to copy (and copies must not overlap)
    int src = gen_expr(c, n->rhs);
    if (l->ty->size > 0) {
      IrInst *in = emit(c, IR_COPY, IRT_I64);
      in->a = vop(c, dst);
      in->b = vop(c, src);
      in->imm = l->ty->size;
    }
    return dst;
  }
  if (l->kind == ND_VAR && l->var->is_local && var_info(c, l->var)->promoted) {
    int vreg = var_info(c, l->var)->vreg;
    int v = gen_expr(c, n->rhs);
    v = conv(c, v, n->rhs->ty, l->ty);
    emit_mov(c, vreg, v);
    return vreg;
  }
  IrAddr a = gen_addr(c, l);
  int v = gen_expr(c, n->rhs);
  v = conv(c, v, n->rhs->ty, l->ty);
  store_value(c, a, l->ty, v, vol_node(l));
  c->cur->insts[c->cur->ninsts - 1].alias = alias_class(l);
  return v;
}

// The runtime functions that a complex multiplication calls when its result
// is NaN: IR_CXMUL, so that the loop around it can keep its values in
// registers.
static bool is_cxmul(Obj *fn, IrOperand *args, int nargs) {
  if (nargs != 4 || fn->is_definition)
    return false;
  IrType t = !strcmp(fn->name, "__mulsc3") ? IRT_F32 : !strcmp(fn->name, "__muldc3") ? IRT_F64 : IRT_I32;
  for (int i = 0; i < 4; i++)
    if (args[i].type != t || args[i].cx)
      return false;
  return true;
}

// Mirrors gen_funcall for scalar arguments and results. With pair, the result
// is complex and goes there; the function then returns -1. The callee is
// evaluated first, then the arguments left to right.
static int gen_call(Ctx *c, Node *n, Pair *pair) {
  Type *rty = n->ty;
  Type *ft = n->func_ty;
  bool direct = n->lhs->kind == ND_VAR && n->lhs->var->ty->kind == TY_FUNC;
  Obj *callee = direct ? n->lhs->var : NULL;
  int fp = direct ? -1 : gen_expr(c, n->lhs);
  int nargs = 0;
  for (Node *a = n->args; a; a = a->next)
    nargs += is_pair_ty(a->ty) ? 2 : 1;
  IrOperand *args = calloc(nargs ? nargs : 1, sizeof(IrOperand));
  int i = 0;
  // An aggregate argument is the address of its value: the emitter copies
  // the memory at the call, after every argument has been evaluated.
  for (Node *a = n->args; a; a = a->next, i++) {
    if (is_pair_ty(a->ty)) {
      Pair p = gen_pair(c, a);
      ir_complex_seen(vtype(c, p.re), a->ty);
      args[i] = vop(c, p.re);
      args[i + 1] = vop(c, p.im);
      args[i].cx = args[i + 1].cx = true;
      i++;
      continue;
    }
    int v = gen_expr(c, a);
    if (v < 0)
      bail(c, "void argument");
    if (vector_by_ref(a->ty)) {
      int t = agg_temp_addr(c, a->ty);
      store_value(c, (IrAddr){.kind = IRA_VREG, .vreg = t}, a->ty, v, false);
      v = t;
    } else if (vector_as_int(a->ty)) {
      v = emit_cvt(c, IR_BITCAST, IRT_I64, v, 0);
    }
    Type *as = is_agg_ty(a->ty) ? agg_as_int(a->ty) : NULL;
    if (as)
      v = load_value(c, (IrAddr){.kind = IRA_VREG, .vreg = v}, as, false);
    args[i] = vop(c, v);
    if (as)
      continue;
    if (is_agg_ty(a->ty) || vector_by_ref(a->ty))
      args[i].aggr = a->ty;
  }
  bool variadic = ft->is_variadic;
  int nfixed = 0;
  for (Type *p = ft->params; p; p = p->next)
    nfixed += is_pair_ty(p) ? 2 : 1;
  if (!variadic)
    nfixed = nargs;
  if (pair && callee && is_cxmul(callee, args, nargs)) {
    int part[2];
    for (int k = 0; k < 2; k++) {
      part[k] = new_vreg(c, args[0].type);
      IrInst *in = emit(c, IR_CXMUL, args[0].type);
      in->has_dst = true;
      in->dst = part[k];
      in->imm = k;
      in->callee = callee;
      in->nargs = nargs;
      in->args = calloc(nargs, sizeof(IrOperand));
      memcpy(in->args, args, sizeof(IrOperand) * nargs);
    }
    *pair = (Pair){part[0], part[1]};
    return -1;
  }

  bool ret_void = rty->kind == TY_VOID;
  bool ret_agg = is_agg_ty(rty) && !pair;
  Type *ret_as = ret_agg ? agg_as_int(rty) : NULL;
  if (ret_as) {      // stored in a temporary after the call
    ret_agg = false;
    rty = ret_as;
  }
  IrType rt = ret_void ? IRT_I32 : vector_as_int(rty) ? IRT_I64 : ir_type(c, pair ? rty->base : rty);
  // An aggregate result is written to a new temporary, whose address is
  // passed in b (the temporary must be set up before the call).
  int agg_addr = ret_agg ? agg_temp_addr(c, rty) : -1;
  int dst = (ret_void || ret_agg) ? -1 : new_vreg(c, rt);
  bool noret = callee && callee->is_noreturn;
  IrInst *in = emit(c, IR_CALL, rt);
  in->callee = callee;
  in->args = args;
  in->nargs = nargs;
  in->nfixed = nfixed;
  in->variadic = variadic;
  in->unproto = ft->is_oldstyle;
  in->is_sret = ft->is_sret;
  in->is_noreturn = noret;
  in->nothrow = n->nothrow;
  bool has_pad = c->cur_try && !n->nothrow && !c->cur_try->ends;
  if (has_pad)
    in->target[1] = landing_pad(c, c->cur_try);
  else if (c->cur_try && !n->nothrow)
    in->nothrow = in->terminates = true;
  if (!direct)
    in->a = vop(c, fp);
  if (ret_agg) {
    in->aggr = rty;
    in->b = vop(c, agg_addr);
  }
  if (dst >= 0) {
    in->has_dst = true;
    in->dst = dst;
  }
  if (pair) {
    *pair = (Pair){dst, new_vreg(c, rt)};
    in = emit(c, IR_RES2, rt);
    in->has_dst = true;
    in->dst = pair->im;
    ir_complex_seen(rt, rty);
  }
  if (noret) {
    emit(c, IR_UNREACHABLE, IRT_I32);
    c->cur = NULL;
  } else if (has_pad) {
    place(c, alloc_block(c));
  }
  if (ret_agg)
    return agg_addr;
  if (pair)
    return -1;
  // The callee may leave the upper bits of a narrow result undefined.
  if (vector_as_int(rty))
    dst = emit_cvt(c, IR_BITCAST, IRT_F64, dst, 0);
  if (dst >= 0)
    dst = narrow(c, dst, rty);
  if (ret_as) {
    int addr = agg_temp_addr(c, n->ty);
    store_value(c, (IrAddr){.kind = IRA_VREG, .vreg = addr}, ret_as, dst, false);
    return addr;
  }
  return dst;
}

// An instruction (insn.h). A structure of vectors is an address before and after.
static int gen_insn(Ctx *c, Node *n) {
  Insn *s = nx(n)->insn;
  IrOperand *args = calloc(INSN_MAXOPS * 4, sizeof(IrOperand));
  int nargs = 0, k = 0, mem = -1;
  for (Node *a = n->args; a; a = a->next, k++) {
    AsmOperand *op = &s->s.ops[s->arg[k]];
    int v = gen_expr(c, a);
    if (op->kind == AO_MEM) {
      mem = v;
    } else if (is_agg_ty(a->ty)) {
      IrType t = op->size == 16 ? IRT_V128 : IRT_F64;
      for (int j = 0; j < s->nregs[s->arg[k]]; j++)
        args[nargs++] = vop(c, emit_load(c, (IrAddr){.kind = IRA_VREG, .vreg = v, .offset = j * op->size}, t, op->size, false, false));
    } else {
      args[nargs++] = vop(c, v);
    }
  }
  bool agg = is_agg_ty(n->ty), many = s->kind != INSN_STORE && s->nregs[0] > 1;
  int size = s->kind == INSN_STORE ? 0 : s->s.ops[0].size;
  IrType t = s->kind == INSN_STORE ? IRT_I32 : agg ? (size == 16 ? IRT_V128 : IRT_F64) : ir_type(c, n->ty);
  int buf = agg ? agg_temp_addr(c, n->ty) : -1;
  int d = s->kind == INSN_STORE || many ? -1 : new_vreg(c, t);
  IrInst *in = emit(c, IR_INSN, many ? IRT_I32 : t);
  in->insn = s;
  in->args = args;
  in->nargs = nargs;
  in->tok = n->tok;
  if (d >= 0) {
    in->has_dst = true;
    in->dst = d;
  }
  if (mem >= 0) {
    in->insn_mem = true;
    in->addr = (IrAddr){.kind = IRA_VREG, .vreg = mem};
    int bytes = s->s.ops[insn_mem_op(s)].size;
    in->mem_size = bytes > 0 && bytes < 256 ? bytes : 0;
  }
  if (!agg)
    return d;
  int part[4] = {d};
  for (int j = 0; many && j < s->nregs[0]; j++) {
    part[j] = new_vreg(c, t);
    in = emit(c, IR_ASMOUT, t);
    in->has_dst = true;
    in->dst = part[j];
    in->imm = j;
  }
  for (int j = 0; j < s->nregs[0]; j++)
    emit_store(c, (IrAddr){.kind = IRA_VREG, .vreg = buf, .offset = j * size}, part[j], size, false);
  return buf;
}

static int gen_stmt_expr(Ctx *c, Node *n, Pair *pair) {
  Node *b = n->body;
  Node *list = (b && b->kind == ND_BLOCK) ? b->body : b;
  int res = -1;
  Type *last = NULL;
  for (Node *s = list; s; s = s->next) {
    if (pair && !s->next && s->kind == ND_EXPR_STMT && s->lhs && is_pair_ty(s->lhs->ty)) {
      *pair = gen_pair(c, s->lhs);
      return -1;
    }
    if (!s->next && s->kind == ND_EXPR_STMT && s->lhs) {
      res = gen_expr(c, s->lhs);
      last = s->lhs->ty;
    } else {
      gen_stmt(c, s);
    }
  }
  if (pair)
    bail(c, "complex statement expression without a value");
  if (n->ty->kind == TY_VOID)
    return -1;
  if (res < 0 || !last)
    return zero_vreg(c, ir_type(c, n->ty));
  return conv(c, res, last, n->ty);
}

// Whether the lvalue n is, or lies in, a member of a union. Such an access may
// read what another member has written.
static bool in_union(Node *n) {
  while (n) {
    switch (n->kind) {
    case ND_MEMBER:
      if (n->lhs->ty->kind == TY_UNION)
        return true;
      n = n->lhs;
      break;
    case ND_ADD: case ND_SUB:
      if (in_union(n->rhs))
        return true;
      n = n->lhs;
      break;
    case ND_COMMA:
      n = n->rhs;
      break;
    case ND_COND:
      if (in_union(nx(n)->then))
        return true;
      n = nx(n)->els;
      break;
    case ND_DEREF: case ND_ADDR: case ND_CAST:
      n = n->lhs;
      break;
    default:
      return false;
    }
  }
  return false;
}

// The class of an access to the lvalue n (IrInst.alias). By the rules of C and
// C++ an object is accessed as its own type or as characters, so a store to an
// int does not change a pointer. The classes are coarser than the types:
// integers of one size are one class, and so are all pointers.
static int alias_class(Node *n) {
  Type *t = n->ty;
  if (!opt_strict_aliasing || tx(t)->may_alias || in_union(n))
    return 0;
  switch (fpk(t)) {
  case TY_SHORT: case TY_INT: case TY_LONG: case TY_LLONG:
    return t->size == 2 ? 1 : t->size == 4 ? 2 : t->size == 8 ? 3 : 0;
  case TY_FLOAT:
    return 4;
  case TY_DOUBLE:
    return 5;
  case TY_PTR:
    return 6;
  default:
    return 0;
  }
}

// The value of the lvalue n, which is at address a.
static int load_lvalue(Ctx *c, IrAddr a, Node *n) {
  if (n->ty->is_atomic)
    bail(c, "plain access to an _Atomic object");
  int v = load_value(c, a, n->ty, vol_node(n));
  IrInst *in = c->cur->ninsts ? &c->cur->insts[c->cur->ninsts - 1] : NULL;
  if (in && in->op == IR_LOAD && in->dst == v)
    in->alias = alias_class(n);
  return v;
}

// The parts of the complex expression n, which has float or double parts.
static Pair gen_pair(Ctx *c, Node *n) {
  VarInfo *vi = pair_var(c, n);
  if (vi)
    return (Pair){vi->vreg, vi->im};
  Type *t = n->ty->base;
  if (pair_in_memory(c, n)) {
    IrAddr a = gen_addr(c, n);
    bool vol = vol_node(n);
    Pair p;
    p.re = load_value(c, a, t, vol);
    a.offset += t->size;
    p.im = load_value(c, a, t, vol);
    return p;
  }
  Pair p = {-1, -1};
  switch (n->kind) {
  case ND_ASSIGN:
    return assign_pair(c, n);
  case ND_FUNCALL:
    gen_call(c, n, &p);
    return p;
  case ND_CAST:   // of the qualifiers only
    if (!is_pair_ty(n->lhs->ty) || fpk(n->lhs->ty->base) != fpk(t))
      break;
    return gen_pair(c, n->lhs);
  case ND_COMMA:
    gen_effects(c, n->lhs);
    return gen_pair(c, n->rhs);
  case ND_COND: {
    Pair res = new_pair(c, ir_type(c, t));
    IrBlock *tb = alloc_block(c), *eb = alloc_block(c), *end = alloc_block(c);
    gen_cond_br(c, nx(n)->cond, tb, eb);
    place(c, tb);
    mov_pair(c, res, gen_pair(c, nx(n)->then));
    jump(c, end);
    place(c, eb);
    mov_pair(c, res, gen_pair(c, nx(n)->els));
    jump(c, end);
    place(c, end);
    return res;
  }
  case ND_STMT_EXPR:
    gen_stmt_expr(c, n, &p);
    return p;
  default:
    break;
  }
  bail(c, "unsupported complex expression");
}

// --- Atomic operations -------------------------------------------------------

// The value v of type t as the integer that the atomic operations take, or back.
static int atomic_bits(Ctx *c, int v, Type *t, bool back) {
  IrType it = t->size == 8 ? IRT_I64 : IRT_I32, to = back ? ir_type(c, t) : it;
  return vtype(c, v) == to ? v : emit_cvt(c, IR_BITCAST, to, v, 0);
}

static IrInst *emit_atomic(Ctx *c, IrOp op, IrAddr a, Type *t) {
  IrInst *in = emit(c, op, t->size == 8 ? IRT_I64 : IRT_I32);
  in->addr = a;
  in->mem_size = t->size;
  in->mem_signed = !is_uns(t) && t->size < 4;
  return in;
}

// The operand and the address, in this order.
static int gen_atomic(Ctx *c, Node *n) {
  bool load = n->kind == ND_ATOMIC_LOAD;
  Type *t = load ? n->ty : n->rhs->ty;
  int v = load ? -1 : atomic_bits(c, gen_expr(c, n->rhs), t, false);
  IrAddr a = {.kind = IRA_VREG, .vreg = gen_expr(c, n->lhs)};
  static const IrOp ops[] = {[ND_ATOMIC_LOAD - ND_CAS] = IR_ALOAD, [ND_ATOMIC_STORE - ND_CAS] = IR_ASTORE,
                             [ND_EXCH - ND_CAS] = IR_XCHG, [ND_ATOMIC_RMW - ND_CAS] = IR_RMW};
  IrInst *in = emit_atomic(c, ops[n->kind - ND_CAS], a, t);
  if (!load)
    in->a = vop(c, v);
  if (n->kind == ND_ATOMIC_STORE)
    return -1;
  if (load)
    in->type = ir_type(c, t);
  int d = new_vreg(c, in->type);
  in->has_dst = true;
  in->dst = d;
  if (n->kind != ND_ATOMIC_RMW)
    return load ? d : atomic_bits(c, d, t, true);
  static const IrOp rmw[] = {[AT_ADD] = IR_ADD, [AT_SUB] = IR_SUB, [AT_AND] = IR_AND,
                             [AT_OR] = IR_OR, [AT_XOR] = IR_XOR, [AT_NAND] = IR_NOT};
  in->vop = rmw[nx(n)->atomic_op];
  if (n->atomic_fetch_first)
    return d;
  bool nand = in->vop == IR_NOT;
  int r = emit_bin(c, nand ? IR_AND : in->vop, vtype(c, d), d, vop(c, v));
  if (nand)
    r = emit_un(c, IR_NOT, vtype(c, d), r);
  return is_intlike(t) ? narrow(c, r, t) : r;
}

// A compare-exchange, which goes on at yes or, with the value found stored where
// the expected one was, at no.
// If yes is NULL and the latter is a variable in a register, no branch is needed:
// returns whether it stored.
static int gen_cas(Ctx *c, Node *n, IrBlock *yes, IrBlock *no, int hint) {
  Type *t = nx(n)->cas_new->ty;
  Obj *var = cas_local(n);
  VarInfo *vi = var ? var_info(c, var) : NULL;
  bool reg = vi && vi->promoted;
  int want = atomic_bits(c, gen_expr(c, nx(n)->cas_new), t, false), old;
  IrAddr oa = {0};
  bool vol = !reg && (var ? var->ty->is_volatile : nx(n)->cas_old->ty->base && nx(n)->cas_old->ty->base->is_volatile);
  if (!reg)
    oa = (IrAddr){.kind = IRA_VREG, .vreg = gen_expr(c, nx(n)->cas_old)};
  int addr = gen_expr(c, nx(n)->cas_addr);
  IrType it = vtype(c, want);
  if (reg) {
    old = atomic_bits(c, vi->vreg, var->ty, false);
    if (t->size < 4)
      old = emit_cvt(c, IR_ZEXT, IRT_I32, old, t->size * 8);
  } else {
    old = emit_load(c, oa, it, t->size, false, vol);
  }
  IrInst *in = emit_atomic(c, IR_CAS, (IrAddr){.kind = IRA_VREG, .vreg = addr}, t);
  in->mem_signed = false;
  in->a = vop(c, old);
  in->b = vop(c, want);
  int d = new_vreg(c, it);
  in->has_dst = true;
  in->dst = d;
  if (!yes && reg) {
    int r = emit_cmp(c, IRC_EQ, d, vop(c, old));
    emit_mov(c, vi->vreg, atomic_bits(c, is_intlike(var->ty) ? narrow(c, d, var->ty) : d, var->ty, true));
    return r;
  }
  // As constants, so that a branch on the result can be threaded.
  IrBlock *fail = alloc_block(c), *end = NULL;
  int r = -1;
  if (!yes) {
    r = new_vreg(c, IRT_I32);
    yes = alloc_block(c);
    end = alloc_block(c);
  }
  emit_cbr(c, IRC_EQ, d, vop(c, old), yes, fail);
  c->last_cbr->hint = hint;
  place(c, fail);
  if (reg)
    emit_mov(c, vi->vreg, atomic_bits(c, is_intlike(var->ty) ? narrow(c, d, var->ty) : d, var->ty, true));
  else
    emit_store(c, oa, d, t->size, vol);
  if (end) {
    const_into(c, r, 0);
    jump(c, end);
    place(c, yes);
    const_into(c, r, 1);
    place(c, end);
  } else {
    jump(c, no);
  }
  return r;
}

// Evaluates n for its side effects.
static void gen_effects(Ctx *c, Node *n) {
  if (is_pair_ty(n->ty))
    gen_pair(c, n);
  else
    gen_expr(c, n);
}

static void gen_memzero(Ctx *c, Node *n) {
  Obj *v = n->var;
  if (!v || !v->is_local)
    bail(c, "internal: zeroing a non-local");
  VarInfo *vi = var_info(c, v);
  if (vi->promoted) {
    zero_var(c, v, vi);
    return;
  }
  if (v->ty->size > 0) {
    // The address is computed first: emit() must not come before the
    // instruction that defines its operand.
    int a = addr_vreg(c, var_addr(c, v));
    IrInst *in = emit(c, IR_ZERO, IRT_I64);
    in->a = vop(c, a);
    in->imm = v->ty->size;
  }
}

// I64 -> I32: the builtins return int.
static int int_result(Ctx *c, int v) {
  if (vtype(c, v) == IRT_I32)
    return v;
  return emit_cvt(c, IR_TRUNC, IRT_I32, v, 0);
}

// ffs(x) = x != 0 ? ctz(x) + 1 : 0. A diamond: the CTZ runs only when x != 0,
// since CTZ of zero is undefined.
static int gen_ffs(Ctx *c, int v) {
  IrType t = vtype(c, v);
  int r = new_vreg(c, IRT_I32);
  const_into(c, r, 0);
  IrBlock *nz = alloc_block(c), *join = alloc_block(c);
  emit_cbr(c, IRC_NE, v, ir_imm_op(0, t), nz, join);
  place(c, nz);
  int ct = int_result(c, emit_un(c, IR_CTZ, t, v));
  int one = emit_bin(c, IR_ADD, IRT_I32, ct, ir_imm_op(1, IRT_I32));
  emit_mov(c, r, one);
  jump(c, join);
  place(c, join);
  return r;
}

// Whether every value of the operand type a is exactly representable in the
// result type t (so converting it to t does not change it).
static bool ovf_operand_ok(Type *a, Type *t) {
  switch (a->kind) {
  case TY_BOOL: case TY_CHAR: case TY_SHORT: case TY_INT: case TY_LONG: case TY_LLONG:
    break;
  default:
    return false;
  }
  if (a->size > t->size)
    return false;
  if (is_uns(a) == is_uns(t))
    return true;
  // An unsigned operand narrower than a signed result fits in it.
  return is_uns(a) && !is_uns(t) && a->size < t->size;
}

// __builtin_{add,sub,mul}_overflow(a, b, result). Supported when the result
// type is a 32- or 64-bit integer and both operands are exact in it (see
// ovf_operand_ok); other combinations are left to the direct backends.
// The flag comes from IR_ADDO/SUBO/MULO and the wrapped sum from IR_ADD/SUB/MUL.
static int gen_overflow(Ctx *c, Node *n) {
  Type *t = nx(n)->cond->ty->base;
  if ((t->kind != TY_INT && t->kind != TY_LONG && t->kind != TY_LLONG) ||
      !ovf_operand_ok(n->lhs->ty, t) || !ovf_operand_ok(n->rhs->ty, t))
    bail(c, "overflow builtin with operand or result types the IR does not lower");
  IrType tt = ir_type(c, t);
  int a = gen_expr(c, n->lhs);
  int b = gen_expr(c, n->rhs);
  int p = gen_expr(c, nx(n)->cond);
  int ca = conv(c, a, n->lhs->ty, t);
  int cb = conv(c, b, n->rhs->ty, t);

  IrOp flag_op, wrap_op;
  switch (n->builtin) {
  case BI_ADD_OVERFLOW: flag_op = IR_ADDO; wrap_op = IR_ADD; break;
  case BI_SUB_OVERFLOW: flag_op = IR_SUBO; wrap_op = IR_SUB; break;
  default:              flag_op = IR_MULO; wrap_op = IR_MUL; break;
  }
  int flag = new_vreg(c, IRT_I32);
  IrInst *in = emit(c, flag_op, tt);
  in->has_dst = true;
  in->dst = flag;
  in->a = vop(c, ca);
  in->b = vop(c, cb);
  in->is_signed = !is_uns(t);

  int res = emit_bin(c, wrap_op, tt, ca, vop(c, cb));
  store_value(c, (IrAddr){.kind = IRA_VREG, .vreg = p}, t, res, t->is_volatile);
  return flag;
}

// The integer builtins of codegen_*.c. The operand is lhs (already converted
// to the builtin's C argument type, so its IR type gives the width).
static int gen_builtin(Ctx *c, Node *n) {
  if (n->builtin == BI_PREFETCH) {
    gen_expr(c, n->lhs);
    return -1;
  }
  if (n->builtin == BI_UNREACHABLE) {
    // Code after it goes in a fresh block that ir_remove_unreachable drops.
    emit(c, IR_UNREACHABLE, IRT_I32);
    c->cur = NULL;
    return -1;
  }
  if (n->builtin == BI_ADD_OVERFLOW || n->builtin == BI_SUB_OVERFLOW ||
      n->builtin == BI_MUL_OVERFLOW)
    return gen_overflow(c, n);
  if (n->builtin == BI_TRAP) {
    // __builtin_trap and __builtin_unreachable share BI_TRAP (parse.c), so
    // both become a trap; the code after it is unreachable and gets a new block.
    emit(c, IR_TRAP, IRT_I32);
    c->cur = NULL;
    return -1;
  }
  int v = gen_expr(c, n->lhs);
  IrType t = vtype(c, v);
  if (n->builtin == BI_UMULH)
    return emit_bin(c, IR_UMULH, t, v, vop(c, gen_expr(c, n->rhs)));
  switch (n->builtin) {
  case BI_CLZ:
    return int_result(c, emit_un(c, IR_CLZ, t, v));
  case BI_CTZ:
    return int_result(c, emit_un(c, IR_CTZ, t, v));
  case BI_POPCOUNT:
    return int_result(c, emit_un(c, IR_POPCNT, t, v));
  case BI_PARITY: {
    int p = int_result(c, emit_un(c, IR_POPCNT, t, v));
    return emit_bin(c, IR_AND, IRT_I32, p, ir_imm_op(1, IRT_I32));
  }
  case BI_FFS:
    return gen_ffs(c, v);
  case BI_BSWAP16: {
    // The low 16 bits are byte-swapped into the top half of the 32-bit swap;
    // shifting right by 16 brings them down (the bits above are dropped).
    int s = emit_un(c, IR_BSWAP, IRT_I32, v);
    return emit_bin(c, IR_SHR, IRT_I32, s, ir_imm_op(16, IRT_I32));
  }
  case BI_BSWAP32:
    return emit_un(c, IR_BSWAP, IRT_I32, v);
  case BI_BSWAP64:
    return emit_un(c, IR_BSWAP, IRT_I64, v);
  case BI_CLRSB: {
    // clrsb(x) = clz(x ^ (x >> (W-1))) - 1. Shifting left by one and or-ing in
    // a 1 keeps the value nonzero (the top bit of the xor is always 0) and
    // gives clz - 1 for nonzero values and W - 1 for 0 and -1.
    int w = t == IRT_I32 ? 32 : 64;
    int sh = emit_bin(c, IR_SAR, t, v, ir_imm_op(w - 1, t));
    int x = emit_bin(c, IR_XOR, t, v, vop(c, sh));
    int x2 = emit_bin(c, IR_SHL, t, x, ir_imm_op(1, t));
    int x3 = emit_bin(c, IR_OR, t, x2, ir_imm_op(1, t));
    return int_result(c, emit_un(c, IR_CLZ, t, x3));
  }
  default:
    bail(c, "builtin not implemented in the IR");
  }
}

static int gen_expr(Ctx *c, Node *n) {
  if (n->ty && is_pair_ty(n->ty) && !pair_in_memory(c, n)) {
    // Like any structure, the value is its address where one is needed.
    Pair p = gen_pair(c, n);
    int a = agg_temp_addr(c, n->ty);
    store_pair(c, (IrAddr){.kind = IRA_VREG, .vreg = a}, n->ty, p, false);
    return a;
  }
  switch (n->kind) {
  case ND_NULL_EXPR:
    return -1;
  case ND_NUM:
    return gen_num(c, n);
  case ND_EH_SEL: {
    int d = new_vreg(c, IRT_I32);
    const_into(c, d, eh_type_id(n->var));
    return d;
  }
  case ND_VAR:
    if (n->var->is_local) {
      VarInfo *vi = var_info(c, n->var);
      if (vi->promoted)
        return vi->vreg;
    }
    return load_lvalue(c, var_addr(c, n->var), n);
  case ND_MEMBER:
    if (n->member->is_bitfield)
      return gen_bitfield_load(c, n);
    if (is_pair_ty(n->lhs->ty) && !pair_in_memory(c, n->lhs)) {
      Pair p = gen_pair(c, n->lhs);
      return n->member->offset ? p.im : p.re;
    }
    return load_lvalue(c, gen_addr(c, n), n);
  case ND_DEREF:
    return load_lvalue(c, gen_addr(c, n), n);
  case ND_ADDR:
    return addr_vreg(c, gen_addr(c, n->lhs));
  case ND_CAST: {
    int v = gen_expr(c, n->lhs);
    if (n->lhs->kind == ND_CAS && n->ty->kind == TY_BOOL)
      return v;
    return conv(c, v, n->lhs->ty, n->ty);
  }
  case ND_ASSIGN:
    return gen_assign(c, n);
  case ND_COMMA:
    gen_effects(c, n->lhs);
    return gen_expr(c, n->rhs);
  case ND_COND:
    return gen_cond_expr(c, n);
  case ND_LOGAND:
  case ND_LOGOR:
    return gen_logical(c, n);
  case ND_NOT: {
    int v = gen_expr(c, n->lhs);
    if (is_fp_ty(n->lhs->ty))
      return emit_cmp(c, IRC_FEQ, v, vop(c, zero_vreg(c, vtype(c, v))));
    return emit_cmp(c, IRC_EQ, v, ir_imm_op(0, vtype(c, v)));
  }
  case ND_BITNOT: {
    int v = conv(c, gen_expr(c, n->lhs), n->lhs->ty, n->ty);
    return emit_un(c, IR_NOT, ir_type(c, n->ty), v);
  }
  case ND_NEG: {
    int v = conv(c, gen_expr(c, n->lhs), n->lhs->ty, n->ty);
    return emit_un(c, is_fp_ty(n->ty) ? IR_FNEG : IR_NEG, ir_type(c, n->ty), v);
  }
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD:
  case ND_BITAND: case ND_BITOR: case ND_BITXOR: case ND_SHL: case ND_SHR:
    return gen_binop(c, n);
  case ND_EQ: case ND_NE: case ND_LT: case ND_LE:
    return gen_compare(c, n);
  case ND_FUNCALL:
    return gen_call(c, n, NULL);
  case ND_ATOMIC_LOAD: case ND_ATOMIC_STORE: case ND_EXCH: case ND_ATOMIC_RMW:
    return gen_atomic(c, n);
  case ND_CAS:
    return gen_cas(c, n, NULL, NULL, 0);
  case ND_FENCE:
    emit(c, IR_FENCE, IRT_I32);
    return -1;
  case ND_STMT_EXPR:
    return gen_stmt_expr(c, n, NULL);
  case ND_EXPR_STMT:
    if (n->lhs)
      gen_effects(c, n->lhs);
    return -1;
  case ND_MEMZERO:
    gen_memzero(c, n);
    return -1;
  case ND_BUILTIN:
    return gen_builtin(c, n);
  case ND_INSN:
    return gen_insn(c, n);
  default:
    bail(c, "unsupported expression");
  }
}

// --- Statements ------------------------------------------------------------

// Block for a goto/break/continue/label name, created on first reference.
static IrBlock *named_block(Ctx *c, char *name) {
  if (!name)
    return alloc_block(c);
  IrBlock *b = hashmap_get(&c->labels, name);
  if (!b) {
    b = alloc_block(c);
    hashmap_put(&c->labels, name, b);
  }
  return b;
}

static IrBlock *case_block(Ctx *c, Node *cs) {
  IrBlock *b = ptr_get(&c->cases, cs);
  if (!b) {
    b = alloc_block(c);
    ptr_put(&c->cases, cs, b);
  }
  return b;
}

static void gen_return(Ctx *c, Node *n) {
  Type *rt = c->fn->ty->return_ty;
  if (c->f->ret_cx) {
    emit_ret_pair(c, n->lhs ? gen_pair(c, n->lhs) : zero_pair(c, c->f->ret_type));
    return;
  }
  if (c->f->ret_aggr) {
    // The value of an aggregate expression is its address.
    int a = n->lhs ? gen_expr(c, n->lhs) : -1;
    if (a < 0)
      a = agg_zero_temp(c, rt);
    emit_ret(c, a);
    return;
  }
  int v = -1;
  Type *as = is_agg_ty(rt) ? agg_as_int(rt) : NULL;
  if (as && n->lhs)
    v = load_value(c, (IrAddr){.kind = IRA_VREG, .vreg = gen_expr(c, n->lhs)}, as, false);
  else if (n->lhs) {
    int x = gen_expr(c, n->lhs);
    if (rt->kind != TY_VOID)
      v = conv(c, x, n->lhs->ty, rt);
    if (vector_as_int(rt))
      v = emit_cvt(c, IR_BITCAST, IRT_I64, v, 0);
  }
  if (c->f->has_ret && v < 0)
    v = zero_vreg(c, c->f->ret_type);
  if (!c->f->has_ret)
    v = -1;
  emit_ret(c, v);
}

// Mirrors gen_switch: a compare chain over the case labels, then default.
static void gen_switch(Ctx *c, Node *n) {
  int v = gen_expr(c, nx(n)->cond);
  IrType t = vtype(c, v);
  IrBlock *brk = named_block(c, nx(n)->brk_label);
  for (Node *cs = nx(n)->case_next; cs; cs = nx(cs)->case_next) {
    IrBlock *target = case_block(c, cs);
    IrBlock *next = alloc_block(c);
    if (nx(cs)->begin == nx(cs)->end) {
      emit_cbr(c, IRC_EQ, v, ir_imm_op(imm_of(t, nx(cs)->begin), t), target, next);
    } else {
      // begin <= x <= end as one unsigned compare of x - begin.
      int d = emit_bin(c, IR_SUB, t, v, ir_imm_op(imm_of(t, nx(cs)->begin), t));
      emit_cbr(c, IRC_ULE, d, ir_imm_op(imm_of(t, nx(cs)->end - nx(cs)->begin), t), target, next);
    }
    place(c, next);
  }
  jump(c, nx(n)->default_case ? case_block(c, nx(n)->default_case) : brk);
  gen_stmt(c, nx(n)->then);
  place(c, brk);
}

// The value v in a vreg of a class that suits operand op, or back again
// (to type t).
static int asm_class(Ctx *c, int v, IrType t) {
  return vtype(c, v) == t ? v : emit_cvt(c, IR_BITCAST, t, v, 0);
}

static IrType asm_type(Ctx *c, AsmOperand *op, IrType t) {
  bool fp = op->kind == AO_REG && op->cls == AC_FP;
  if (fp == irt_is_fp(t))
    return t;
  if (irt_is_vec(t))
    bail(c, "vector in an integer register");
  return t == IRT_I32 ? IRT_F32 : t == IRT_I64 ? IRT_F64 : t == IRT_F32 ? IRT_I32 : IRT_I64;
}

static void gen_asm(Ctx *c, Node *n) {
  AsmStmt *s = nx(n)->asm_stmt;
  IrAsm *as = calloc(1, sizeof(IrAsm));
  as->s = s;
  as->arg = malloc(sizeof(int) * (s->nops + 1));
  IrOperand *args = calloc(4 * s->nops + 1, sizeof(IrOperand));
  int nargs = 0;
  for (int i = 0; i < s->nops; i++) {
    AsmOperand *op = &s->ops[i];
    as->arg[i] = -1;
    if (op->input < 0)
      continue;
    Node *e = nx(n)->asm_inputs;
    for (int j = 0; j < op->input; j++)
      e = e->next;
    int val = gen_expr(c, e);
    if (op->kind == AO_REG && op->list) {
      as->arg[i] = nargs;
      int size = op->size / op->list;
      for (int j = 0; j < op->list; j++) {
        IrAddr at = {.kind = IRA_VREG, .vreg = val, .offset = j * size};
        args[nargs++] = vop(c, emit_load(c, at, size == 16 ? IRT_V128 : IRT_F64, size, false, false));
      }
      continue;
    }
    if (op->kind == AO_REG)
      val = asm_class(c, val, asm_type(c, op, vtype(c, val)));
    as->arg[i] = nargs;
    args[nargs++] = vop(c, val);
  }
  IrInst *in = emit(c, IR_ASM, IRT_I32);
  in->as = as;
  in->args = args;
  in->nargs = nargs;
  in->tok = s->tok;

  int *out = malloc(sizeof(int) * (s->nops + s->nlabels + 1));
  int (*lists)[4] = calloc(s->nout + 1, sizeof *lists);
  Node *o = nx(n)->asm_outputs;
  for (int i = 0; i < s->nops + s->nlabels; i++) {
    out[i] = -1;
    IrType t = IRT_I32;
    if (i < s->nops) {
      if (i >= s->nout || s->ops[i].kind == AO_MEM || !s->ops[i].var)
        continue;
      if (s->ops[i].list) {
        t = s->ops[i].size / s->ops[i].list == 16 ? IRT_V128 : IRT_F64;
        for (int j = 0; j < s->ops[i].list; j++) {
          IrInst *r = emit(c, IR_ASMOUT, t);
          r->has_dst = true;
          r->dst = lists[i][j] = new_vreg(c, t);
          r->imm = i;
          r->nfixed = j;
        }
        out[i] = lists[i][0];
        o = o->next;
        continue;
      }
      if (s->ops[i].kind == AO_REG)
        t = asm_type(c, &s->ops[i], ir_type(c, o->var->ty));
      VarInfo *vi = var_info(c, o->var);
      if (vi->promoted && vtype(c, vi->vreg) == t && (irt_is_fp(t) || o->var->ty->size >= 4))
        out[i] = vi->vreg;
      o = o->next;
    }
    if (out[i] < 0)
      out[i] = new_vreg(c, t);
    IrInst *r = emit(c, IR_ASMOUT, t);
    r->has_dst = true;
    r->dst = out[i];
    r->imm = i;
    r->bits = i >= s->nops || s->ops[i].kind == AO_FLAG;
  }
  o = nx(n)->asm_outputs;
  for (int i = 0; i < s->nout; i++) {
    if (out[i] < 0)
      continue;
    Obj *v = o->var;
    o = o->next;
    VarInfo *vi = var_info(c, v);
    if (s->ops[i].list) {
      int size = s->ops[i].size / s->ops[i].list;
      for (int j = 0; j < s->ops[i].list; j++)
        emit_store(c, (IrAddr){.kind = IRA_SLOT, .slot = vi->slot, .offset = j * size}, lists[i][j], size, false);
      continue;
    }
    if (vi->promoted && vi->vreg == out[i])
      continue;
    int r = asm_class(c, out[i], ir_type(c, v->ty));
    if (!vi->promoted) {
      store_value(c, (IrAddr){.kind = IRA_SLOT, .slot = vi->slot}, v->ty, r, v->ty->is_volatile);
      continue;
    }
    bool narrow = is_intlike(v->ty) && v->ty->size < 4;
    IrInst *m = emit(c, !narrow ? IR_MOV : is_uns(v->ty) ? IR_ZEXT : IR_SEXT, vtype(c, vi->vreg));
    m->has_dst = true;
    m->dst = vi->vreg;
    m->a = vop(c, r);
    if (narrow) {
      m->from_type = IRT_I32;
      m->bits = v->ty->size * 8;
    }
  }
  int k = s->nops;
  for (Node *g = nx(n)->asm_labels; g; g = g->next) {
    IrBlock *next = alloc_block(c);
    IrInst *br = emit(c, IR_BR, IRT_I32);
    br->a = vop(c, out[k++]);
    br->target[0] = named_block(c, nx(g)->unique_label);
    br->target[1] = next;
    c->cur = NULL;
    place(c, next);
  }
  free(out);
  free(lists);
}

// --- Exceptions ------------------------------------------------------------

static IrBlock *landing_pad(Ctx *c, Try *t) {
  if (!t->lpad) {
    t->lpad = alloc_block(c);
    t->lpad->pad = ir_copy_pad(&t->pad);
  }
  return t->lpad;
}

static void set_local(Ctx *c, Obj *v, int val) {
  VarInfo *vi = var_info(c, v);
  if (vi->promoted)
    emit_mov(c, vi->vreg, val);
  else
    store_value(c, (IrAddr){.kind = IRA_SLOT, .slot = vi->slot}, v->ty, val, false);
}

static int get_local(Ctx *c, Obj *v) {
  VarInfo *vi = var_info(c, v);
  return vi->promoted ? vi->vreg : load_value(c, (IrAddr){.kind = IRA_SLOT, .slot = vi->slot}, v->ty, false);
}

// Goes on with the exception of t outside of it.
static void gen_resume(Ctx *c, Try *t) {
  int ptr = get_local(c, nx(t->node)->eh_ptr), sel = get_local(c, nx(t->node)->eh_sel);
  if (t->outer && !t->outer->ends) {
    set_local(c, nx(t->outer->node)->eh_ptr, ptr);
    set_local(c, nx(t->outer->node)->eh_sel, sel);
    jump(c, t->outer->enter);
    return;
  }
  IrInst *in = emit(c, IR_RESUME, IRT_I64);
  in->a = vop(c, ptr);
  in->b = vop(c, sel);
  in->terminates = t->outer != NULL;
  c->cur = NULL;
}

// The landing pad stores the pointer and the selector in the variables of the
// ND_TRY. The handler is then entered only if the exception is meant for it:
// the selector may be that of an ND_TRY further out.
static void gen_try(Ctx *c, Node *n) {
  Try *t = xcalloc(1, sizeof(Try)), *handler = c->cur_handler;
  t->outer = c->cur_try;
  t->node = n;
  // Nothing has to be cleaned up on the way to std::terminate.
  t->ends = n->eh_terminate || (!nx(n)->eh_ntypes && t->outer && t->outer->ends);
  if (t->ends) {
    c->cur_try = t;
    gen_stmt(c, nx(n)->then);
    c->cur_try = t->outer;
    return;
  }
  // A handler for some types does take the others, to pass them on.
  t->pad.cleanup = n->eh_cleanup || (t->outer && t->outer->ends);
  eh_pad_types(&t->pad, nx(n)->eh_types, nx(n)->eh_ntypes);
  if (t->outer)
    eh_pad_add(&t->pad, &t->outer->pad);
  t->enter = alloc_block(c);

  IrBlock *end = alloc_block(c);
  c->cur_try = t;
  gen_stmt(c, nx(n)->then);
  c->cur_try = t->outer;
  jump(c, end);
  if (t->lpad) {
    place(c, t->lpad);
    int val[2];
    for (int i = 0; i < 2; i++) {
      IrInst *in = emit(c, IR_LPAD, i ? IRT_I32 : IRT_I64);
      in->has_dst = true;
      in->dst = val[i] = new_vreg(c, in->type);
      in->imm = i;
    }
    set_local(c, nx(n)->eh_ptr, val[0]);
    set_local(c, nx(n)->eh_sel, val[1]);
  }
  place(c, t->enter);
  c->cur_handler = t;
  if (!n->eh_cleanup) {
    IrBlock *body = alloc_block(c);
    int sel = get_local(c, nx(n)->eh_sel);
    for (int i = 0; i < nx(n)->eh_ntypes; i++) {
      IrBlock *next = alloc_block(c);
      emit_cbr(c, IRC_EQ, sel, ir_imm_op(eh_type_id(nx(n)->eh_types[i]), IRT_I32), body, next);
      place(c, next);
    }
    gen_resume(c, t);
    place(c, body);
  }
  gen_stmt(c, nx(n)->els);
  c->cur_handler = handler;
  place(c, end);
}

static void gen_stmt(Ctx *c, Node *n) {
  if (!n)
    return;
  switch (n->kind) {
  case ND_NULL_EXPR:
    return;
  case ND_BLOCK:
    for (Node *s = n->body; s; s = s->next)
      gen_stmt(c, s);
    return;
  case ND_IF: {
    IrBlock *then_b = alloc_block(c), *end_b = alloc_block(c);
    IrBlock *else_b = nx(n)->els ? alloc_block(c) : end_b;
    gen_cond_br(c, nx(n)->cond, then_b, else_b);
    place(c, then_b);
    gen_stmt(c, nx(n)->then);
    jump(c, end_b);
    if (nx(n)->els) {
      place(c, else_b);
      gen_stmt(c, nx(n)->els);
      jump(c, end_b);
    }
    place(c, end_b);
    return;
  }
  case ND_FOR: {
    gen_stmt(c, nx(n)->init);
    IrBlock *cond_b = alloc_block(c), *body_b = alloc_block(c);
    IrBlock *cont_b = named_block(c, nx(n)->cont_label);
    IrBlock *brk_b = named_block(c, nx(n)->brk_label);
    place(c, cond_b);
    if (nx(n)->cond)
      gen_cond_br(c, nx(n)->cond, body_b, brk_b);
    else
      jump(c, body_b);
    place(c, body_b);
    gen_stmt(c, nx(n)->then);
    place(c, cont_b);
    gen_stmt(c, nx(n)->inc);
    jump(c, cond_b);
    place(c, brk_b);
    return;
  }
  case ND_DO: {
    IrBlock *body_b = alloc_block(c);
    IrBlock *cont_b = named_block(c, nx(n)->cont_label);
    IrBlock *brk_b = named_block(c, nx(n)->brk_label);
    place(c, body_b);
    gen_stmt(c, nx(n)->then);
    place(c, cont_b);
    gen_cond_br(c, nx(n)->cond, body_b, brk_b);
    place(c, brk_b);
    return;
  }
  case ND_SWITCH:
    gen_switch(c, n);
    return;
  case ND_CASE:
    place(c, case_block(c, n));
    gen_stmt(c, n->lhs);
    return;
  case ND_RETURN:
    gen_return(c, n);
    return;
  case ND_ASM:
    gen_asm(c, n);
    return;
  case ND_GOTO:
    jump(c, named_block(c, nx(n)->unique_label));
    return;
  case ND_LABEL:
    place(c, named_block(c, nx(n)->unique_label));
    gen_stmt(c, n->lhs);
    return;
  case ND_EXPR_STMT:
    if (n->lhs)
      gen_effects(c, n->lhs);
    return;
  case ND_TRY:
    gen_try(c, n);
    return;
  case ND_EH_RESUME:
    gen_resume(c, c->cur_handler);
    return;
  default:
    if (n->ty)
      gen_effects(c, n);
    else
      gen_expr(c, n);
    return;
  }
}

// --- Function --------------------------------------------------------------

// Every jump target must be a block of the function, and every block must
// end in a terminator; otherwise ir_verify would abort the compiler.
static void validate(Ctx *c) {
  IrFunc *f = c->f;
  HashMap *placed = calloc(1, sizeof(HashMap));
  for (int i = 0; i < f->nblocks; i++)
    ptr_put(placed, f->blocks[i], (void *)1);
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    if (b->ninsts == 0 || !ir_is_terminator(b->insts[b->ninsts - 1].op))
      bail(c, "internal: block without a terminator");
    for (int k = 0; k < b->ninsts; k++)
      for (int t = 0; t < 2; t++) {
        IrBlock *tg = b->insts[k].target[t];
        if (tg && !ptr_get(placed, tg))
          bail(c, "internal: jump to a label that was never placed");
      }
  }
}

// Gives a local variable its storage: a vreg (zeroed at entry) when it is a
// promotable scalar, otherwise a frame slot.
static void check_align(Ctx *c, Obj *v) {
  if (MAX(v->ty->align, v->align) > max_align())
    bail(c, "over-aligned local");
}

static void define_local(Ctx *c, Obj *v) {
  if (ptr_get(&c->vars, v))
    return;
  VarInfo *vi = calloc(1, sizeof(VarInfo));
  ptr_put(&c->vars, v, vi);
  if (promotable(c, v)) {
    vi->promoted = true;
    bool pair = is_pair_ty(v->ty);
    IrType t = ir_type(c, pair ? v->ty->base : v->ty);
    vi->vreg = ir_new_vreg(c->f, t, v->name);
    if (pair)
      vi->im = ir_new_vreg(c->f, t, v->name);
    zero_var(c, v, vi);
  } else {
    check_align(c, v);
    vi->slot = ir_new_slot(c->f, v->ty->size, MAX(v->ty->align, v->align), v);
  }
}

static void check_local(Ctx *c, Obj *v) {
  const char *p = type_problem(v->ty, 0);
  if (p)
    bail(c, p);
  // A vector may get a register: then its alignment is not needed.
  if (v->ty->kind != TY_VECTOR || !(opt_isa & ISA_AVX))
    check_align(c, v);
}

static void build(Ctx *c) {
  Obj *fn = c->fn;
  if (fn->is_variadic_def)
    bail(c, "variadic function");
  if (fn->fenv_access)
    bail(c, "FENV_ACCESS is on");
  if (fn->alloca_bottom)
    bail(c, "alloca or variable-length array");
  bool agg_ok = aggr_enabled();
  Type *rt = fn->ty->return_ty;
  if (is_agg_ty(rt)) {
    if (!agg_ok)
      bail(c, "function returns a struct or union by value");
    const char *ap = agg_value_problem(rt);
    if (ap)
      bail(c, ap);
  }
  const char *p = type_problem(rt, 0);
  if (p)
    bail(c, p);
  if (rt->kind != TY_VOID && !is_scalar_ty(rt) && !is_agg_ty(rt))
    bail(c, "unsupported return type");
  int np = 0;
  bool any_agg_param = false, any_pair_param = false;
  for (Obj *v = fn->params; v; v = v->next) {
    const char *tp = type_problem(v->ty, 0);
    if (tp)
      bail(c, tp);
    if (is_pair_ty(v->ty)) {
      ir_complex_seen(ir_type(c, v->ty->base), v->ty);
      any_pair_param = true;
      np++;
    } else if (is_agg_ty(v->ty)) {
      if (!agg_ok)
        bail(c, "struct or union parameter");
      const char *ap = agg_value_problem(v->ty);
      if (ap)
        bail(c, ap);
      if (v->ty->is_volatile)
        bail(c, "volatile struct or union parameter");
      any_agg_param = true;
    } else if (vector_by_ref(v->ty)) {
      any_agg_param = true;
    } else if (!is_scalar_ty(v->ty)) {
      bail(c, "struct, union or array parameter");
    }
    np++;
  }
  for (Obj *v = fn->locals; v; v = v->next)
    check_local(c, v);
  scan(c, fn->body);

  IrFunc *f = ir_new_func(fn);
  c->f = f;
  if (is_pair_ty(rt)) {
    f->has_ret = f->ret_cx = true;
    f->ret_type = ir_type(c, rt->base);
    ir_complex_seen(f->ret_type, rt);
  } else if (is_agg_ty(rt) && agg_as_int(rt)) {
    f->has_ret = true;
    f->ret_type = ir_type(c, agg_as_int(rt));
  } else if (is_agg_ty(rt)) {
    // The result is returned through an address (IR_RET with aggr).
    f->has_ret = false;
    f->ret_type = IRT_I64;
    f->ret_aggr = rt;
  } else {
    f->has_ret = rt->kind != TY_VOID;
    f->ret_type = !f->has_ret ? IRT_I32 : vector_as_int(rt) ? IRT_I64 : ir_type(c, rt);
  }
  f->nparams = np;
  f->param_types = calloc(np ? np : 1, sizeof(IrType));
  if (any_agg_param)
    f->param_aggr = calloc(np, sizeof(Type *));
  if (any_pair_param)
    f->param_cx = calloc(np, sizeof(bool));

  IrBlock *entry = alloc_block(c);
  place(c, entry);

  // Parameters: IR_PARAM first, as the entry block requires. A promoted
  // parameter is defined directly in its vreg; the others are copied to
  // their frame slots below.
  // An aggregate parameter is stored by its IR_PARAM straight into its slot.
  // IR_PARAM indices count every C parameter.
  int *ptmp = calloc(np ? np : 1, sizeof(int));
  int i = 0;
  for (Obj *v = fn->params; v; v = v->next, i++) {
    if (is_pair_ty(v->ty)) {
      IrType t = ir_type(c, v->ty->base);
      VarInfo *vi = calloc(1, sizeof(VarInfo));
      ptr_put(&c->vars, v, vi);
      vi->promoted = promotable(c, v);
      for (int k = 0; k < 2; k++) {
        ptmp[i + k] = ir_new_vreg(f, t, vi->promoted ? v->name : NULL);
        f->param_types[i + k] = t;
        f->param_cx[i + k] = true;
        IrInst *in = emit(c, IR_PARAM, t);
        in->has_dst = true;
        in->dst = ptmp[i + k];
        in->imm = i + k;
      }
      if (vi->promoted) {
        vi->vreg = ptmp[i];
        vi->im = ptmp[i + 1];
      }
      i++;
      continue;
    }
    Type *as = is_agg_ty(v->ty) ? agg_as_int(v->ty) : NULL;
    IrType t = ir_type(c, as ? as : v->ty);
    f->param_types[i] = t;
    VarInfo *vi = calloc(1, sizeof(VarInfo));
    ptr_put(&c->vars, v, vi);
    if (vector_by_ref(v->ty)) {   // copied to a variable in a register below
      f->param_types[i] = IRT_I64;
      f->param_aggr[i] = v->ty;
      ptmp[i] = ir_new_slot(f, v->ty->size, 16, NULL);
      IrInst *in = emit(c, IR_PARAM, IRT_I64);
      in->aggr = v->ty;
      in->addr = (IrAddr){.kind = IRA_SLOT, .slot = ptmp[i]};
      in->imm = i;
      continue;
    }
    if (vector_as_int(v->ty))
      f->param_types[i] = t = IRT_I64;
    if (is_agg_ty(v->ty) && !as) {
      f->param_aggr[i] = v->ty;
      vi->slot = ir_new_slot(f, v->ty->size, MAX(v->ty->align, v->align), v);
      ptmp[i] = -1;
      IrInst *in = emit(c, IR_PARAM, IRT_I64);
      in->aggr = v->ty;
      in->addr = (IrAddr){.kind = IRA_SLOT, .slot = vi->slot};
      in->imm = i;
      continue;
    }
    int d;
    if (promotable(c, v) && !vector_as_int(v->ty)) {
      vi->promoted = true;
      d = ir_new_vreg(f, t, v->name);
      vi->vreg = d;
    } else {
      d = new_vreg(c, t);
    }
    ptmp[i] = d;
    IrInst *in = emit(c, IR_PARAM, t);
    in->has_dst = true;
    in->dst = d;
    in->imm = i;
    in->is_bool = v->ty->kind == TY_BOOL && target.arch == ARCH_X86_64 && target.os != OS_WINDOWS;   // see extend_params
  }
  // AAPCS64 and the Windows x64 convention leave the bits above a char or
  // short argument unspecified, so the callee extends it. x86-64 callers do
  // it on the other systems (GCC and Clang agree, and Clang relies on it).
  bool extend_params = target.arch == ARCH_ARM64 || target.os == OS_WINDOWS;
  i = 0;
  for (Obj *v = fn->params; v; v = v->next, i++) {
    VarInfo *vi = var_info(c, v);
    if (is_pair_ty(v->ty)) {
      if (!vi->promoted) {
        vi->slot = ir_new_slot(f, v->ty->size, MAX(v->ty->align, v->align), v);
        store_pair(c, (IrAddr){.kind = IRA_SLOT, .slot = vi->slot}, v->ty,
                   (Pair){ptmp[i], ptmp[i + 1]}, v->ty->is_volatile);
      }
      i++;
      continue;
    }
    if (extend_params && vi->promoted && is_intlike(v->ty) && v->ty->size < 4) {
      IrInst *in = emit(c, is_uns(v->ty) ? IR_ZEXT : IR_SEXT, IRT_I32);
      in->has_dst = true;
      in->dst = ptmp[i];
      in->a = vop(c, ptmp[i]);
      in->from_type = IRT_I32;
      in->bits = v->ty->size * 8;
      in->is_bool = v->ty->kind == TY_BOOL;
    }
    if (vector_by_ref(v->ty) || vector_as_int(v->ty)) {
      IrType t = ir_type(c, v->ty);
      ptmp[i] = vector_by_ref(v->ty)
                    ? emit_load(c, (IrAddr){.kind = IRA_SLOT, .slot = ptmp[i]}, t, v->ty->size, false, false)
                    : emit_cvt(c, IR_BITCAST, IRT_F64, ptmp[i], 0);
      vi->promoted = promotable(c, v);
      vi->vreg = ptmp[i];
    }
    Type *as = is_agg_ty(v->ty) ? agg_as_int(v->ty) : NULL;
    if (vi->promoted || (is_agg_ty(v->ty) && !as))
      continue;
    check_align(c, v);
    vi->slot = ir_new_slot(f, v->ty->size, MAX(v->ty->align, v->align), v);
    store_value(c, (IrAddr){.kind = IRA_SLOT, .slot = vi->slot}, as ? as : v->ty, ptmp[i],
                v->ty->is_volatile);
  }

  // Other locals: promoted scalars start at zero; the rest get frame slots.
  // The scan also saw locals that are not in fn->locals (if any); they get
  // the same treatment.
  for (Obj *v = fn->locals; v; v = v->next)
    define_local(c, v);
  for (int k = 0; k < c->nseen; k++)
    define_local(c, c->seen_list[k]);

  gen_stmt(c, fn->body);

  // Falling off the end: main returns 0 (C99 5.1.2.2.3); other functions
  // return an unspecified value, which is zero here.
  if (c->cur) {
    int v = -1;
    if (f->ret_cx)
      emit_ret_pair(c, zero_pair(c, f->ret_type));
    else if (f->ret_aggr)
      v = agg_zero_temp(c, rt);
    else if (f->has_ret)
      v = (!strcmp(fn->name, "main") && rt->kind == TY_INT) ? zero_vreg(c, IRT_I32)
                                                            : zero_vreg(c, f->ret_type);
    if (!f->ret_cx)
      emit_ret(c, v);
  }

  validate(c);
  ir_remove_unreachable(f);
}

IrFunc *ir_build(Obj *fn, const char **why) {
  opt_isa = fn->isa;
  Ctx *c = calloc(1, sizeof(Ctx));
  c->fn = fn;
  if (setjmp(c->jb)) {
    if (why)
      *why = c->why ? c->why : "unsupported construct";
    return NULL;
  }
  build(c);
  return c->f;
}
