// test_ir_emit_x86_64.c - builds IR by hand, emits it with ir_emit_x86_64,
// writes an ELF object, links it with tests/unit/ir_emit_x86_64_driver.c using
// the host cc, and runs the result. The driver holds the expected values.
//
// Every function runs twice:
//   spill:  ir_regalloc (the placeholder spills every vreg; the real allocator
//           when it is in the tree) decides the locations.
//   manual: ANDOC_IR_TEST_NO_RA is set, so ir_emit_x86_64 keeps the locations
//           assign_manual() wrote: callee-saved and caller-saved integer
//           registers and xmm8..14 where the function has no calls, spills
//           elsewhere. Each vreg gets its own register or slot, so no two
//           live values share one.
//
// Build (run.sh does this): cc -std=c11 -g -Wall -Wno-switch -Isrc -o t tests/unit/test_ir_emit_x86_64.c
//          src/ir.c src/ir_emit_x86_64.c src/ir_regalloc.c src/obj.c src/util.c
//          src/target.c src/elf_write.c src/codegen_common.c tests/unit/ir_stubs_x86_64.c
// Run from the repo root. Outputs go to $OUT (default tests/out/unit).

#include "ir.h"  // first: it sets _DEFAULT_SOURCE (strdup, setenv)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Register numbers used by assign_manual (hardware encodings).
enum { M_R10 = 10, M_R12 = 12, M_R13 = 13, M_R14 = 14, M_R15 = 15, M_RBX = 3 };

static char *src_dir;   // directory of this file, for the driver source

static Obj *mkobj(const char *name, bool is_def) {
  Obj *o = calloc(1, sizeof(Obj));
  o->name = strdup(name);  // NAMEF reuses its buffer
  o->ty = calloc(1, sizeof(Type));
  o->is_function = true;
  o->is_definition = is_def;
  return o;
}

static IrFunc *new_fn(const char *name, bool has_ret, IrType ret, int np, const IrType *pt) {
  IrFunc *f = ir_new_func(mkobj(name, true));
  f->has_ret = has_ret;
  f->ret_type = ret;
  f->nparams = np;
  f->param_types = calloc(np ? np : 1, sizeof(IrType));
  for (int i = 0; i < np; i++)
    f->param_types[i] = pt[i];
  return f;
}

// Entry block with one IR_PARAM per scalar parameter; pv[i] gets its vreg.
static IrBlock *entry_block(IrFunc *f, int *pv);

static IrInst *ins(IrBlock *b, IrOp op, IrType t) {
  IrInst *in = ir_append(b, op);
  in->type = t;
  return in;
}

static void bin(IrBlock *b, IrOp op, IrType t, int d, IrOperand x, IrOperand y) {
  IrInst *in = ins(b, op, t);
  in->has_dst = true;
  in->dst = d;
  in->a = x;
  in->b = y;
}

static void un(IrBlock *b, IrOp op, IrType t, int d, IrOperand x) {
  IrInst *in = ins(b, op, t);
  in->has_dst = true;
  in->dst = d;
  in->a = x;
}

static void konst(IrBlock *b, IrType t, int d, int64_t v) {
  IrInst *in = ins(b, IR_CONST, t);
  in->has_dst = true;
  in->dst = d;
  in->imm = v;
}

static void fkonst(IrBlock *b, IrType t, int d, double v) {
  IrInst *in = ins(b, IR_CONST, t);
  in->has_dst = true;
  in->dst = d;
  in->fimm = v;
}

static void ret_v(IrBlock *b, IrFunc *f, int v) {
  IrInst *in = ins(b, IR_RET, f->ret_type);
  in->has_a = true;
  in->a = ir_vreg_op(f, v);
}

static void ret_void(IrBlock *b, IrFunc *f) { ins(b, IR_RET, f->ret_type); }

static void jmp(IrBlock *b, IrBlock *t) {
  IrInst *in = ins(b, IR_JMP, IRT_I32);
  in->target[0] = t;
}

static void cbr(IrBlock *b, IrType t, IrCond c, IrOperand x, IrOperand y, IrBlock *T, IrBlock *F) {
  IrInst *in = ins(b, IR_CBR, t);
  in->cond = c;
  in->a = x;
  in->b = y;
  in->target[0] = T;
  in->target[1] = F;
}

static IrOperand V(IrFunc *f, int v) { return ir_vreg_op(f, v); }
static IrOperand K(int64_t v, IrType t) { return ir_imm_op(v, t); }
static int nv(IrFunc *f, IrType t) { return ir_new_vreg(f, t, NULL); }

static IrBlock *entry_block(IrFunc *f, int *pv) {
  IrBlock *b = ir_new_block(f);
  for (int i = 0; i < f->nparams; i++) {
    int v = nv(f, f->param_types[i]);
    IrInst *in = ins(b, IR_PARAM, f->param_types[i]);
    in->has_dst = true;
    in->dst = v;
    in->imm = i;
    pv[i] = v;
  }
  return b;
}

// --- Manual register assignment (ANDOC_IR_TEST_NO_RA) ----------------------

static void assign_manual(IrFunc *f) {
  bool has_call = false;
  for (int k = 0; k < f->nblocks; k++)
    for (int i = 0; i < f->blocks[k]->ninsts; i++)
      if (f->blocks[k]->insts[i].op == IR_CALL)
        has_call = true;
  static const int cs[5] = {M_RBX, M_R12, M_R13, M_R14, M_R15};
  int ni = 0, nf = 0;
  for (int v = 0; v < f->nvregs; v++) {
    IrVreg *r = &f->vregs[v];
    if (irt_is_fp(r->type)) {
      if (!has_call && nf < 7) {
        r->loc = (IrLoc){IRL_REG, 8 + nf, 0};
        nf++;
        continue;
      }
    } else {
      if (ni < 5) {
        r->loc = (IrLoc){IRL_REG, cs[ni], 0};
        ni++;
        continue;
      }
      if (ni == 5 && !has_call) {
        r->loc = (IrLoc){IRL_REG, M_R10, 0};
        ni++;
        continue;
      }
    }
    r->loc = (IrLoc){IRL_SPILL, 0, ir_new_slot(f, 8, 8, NULL)};
  }
}

static void emit_fn(ObjFile *o, IrFunc *f, bool manual) {
  if (manual)
    assign_manual(f);
  ir_verify(f, "test");
  if (!ir_emit_x86_64(f, o))
    error("ir_emit_x86_64 declined %s", f->fn->name);
}

// --- Function families -----------------------------------------------------

static const struct { const char *name; IrOp op; } INT_BIN[] = {
  {"add", IR_ADD}, {"sub", IR_SUB}, {"mul", IR_MUL}, {"sdiv", IR_SDIV}, {"udiv", IR_UDIV},
  {"srem", IR_SREM}, {"urem", IR_UREM}, {"band", IR_AND}, {"bor", IR_OR}, {"bxor", IR_XOR},
  {"shl", IR_SHL}, {"sar", IR_SAR}, {"shr", IR_SHR},
  {"smulh", IR_SMULH}, {"umulh", IR_UMULH},
};
#define NINT_BIN ((int)(sizeof(INT_BIN) / sizeof(INT_BIN[0])))

static const struct { const char *name; IrCond c; } INT_CMP[] = {
  {"eq", IRC_EQ}, {"ne", IRC_NE}, {"slt", IRC_SLT}, {"sle", IRC_SLE}, {"sgt", IRC_SGT},
  {"sge", IRC_SGE}, {"ult", IRC_ULT}, {"ule", IRC_ULE}, {"ugt", IRC_UGT}, {"uge", IRC_UGE},
};
static const struct { const char *name; IrCond c; } FP_CMP[] = {
  {"feq", IRC_FEQ}, {"fne", IRC_FNE}, {"flt", IRC_FLT}, {"fle", IRC_FLE}, {"fgt", IRC_FGT},
  {"fge", IRC_FGE},
};

static const char *tyname(IrType t) {
  return t == IRT_I32 ? "i32" : t == IRT_I64 ? "i64" : t == IRT_F32 ? "f32" : "f64";
}

#define NAMEF(buf, ...) (snprintf(buf, sizeof(buf), __VA_ARGS__), buf)

// name(a, b) -> a op b, integer or fp, both operands of type t.
static void g_binop(ObjFile *o, const char *nm, IrOp op, IrType t, bool manual) {
  IrType pt[2] = {t, t};
  IrFunc *f = new_fn(nm, true, t, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, t);
  bin(b, op, t, d, V(f, pv[0]), V(f, pv[1]));
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// name(a, b) -> a op b with the destination in b's register (manual mode), the
// two-address case that linear scan produces when b dies at the instruction.
static void g_share(ObjFile *o, const char *nm, IrOp op, IrType t, bool manual) {
  IrType pt[2] = {t, t};
  IrFunc *f = new_fn(nm, true, t, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, t);
  bin(b, op, t, d, V(f, pv[0]), V(f, pv[1]));
  ret_v(b, f, d);
  if (manual) {
    bool fp = irt_is_fp(t);
    f->vregs[pv[0]].loc = (IrLoc){IRL_REG, fp ? 8 : M_RBX, 0};
    f->vregs[pv[1]].loc = (IrLoc){IRL_REG, fp ? 9 : M_R12, 0};
    f->vregs[d].loc = f->vregs[pv[1]].loc;
    ir_verify(f, "test");
    if (!ir_emit_x86_64(f, o))
      error("ir_emit_x86_64 declined %s", nm);
  } else {
    emit_fn(o, f, false);
  }
}

// name(a) -> a op K, with an immediate second operand.
static void g_binop_imm(ObjFile *o, const char *nm, IrOp op, IrType t, int64_t k, bool manual) {
  IrFunc *f = new_fn(nm, true, t, 1, &t);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, t);
  bin(b, op, t, d, V(f, pv[0]), K(k, t));
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

static void g_unop(ObjFile *o, const char *nm, IrOp op, IrType t, bool manual) {
  IrFunc *f = new_fn(nm, true, t, 1, &t);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, t);
  un(b, op, t, d, V(f, pv[0]));
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// name(a, b) -> (a cond b) as an I32 0/1 value (IR_CMP).
static void g_cmp(ObjFile *o, const char *nm, IrCond c, IrType t, bool manual) {
  IrType pt[2] = {t, t};
  IrFunc *f = new_fn(nm, true, IRT_I32, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, IRT_I32);
  IrInst *in = ins(b, IR_CMP, t);
  in->has_dst = true;
  in->dst = d;
  in->cond = c;
  in->a = V(f, pv[0]);
  in->b = V(f, pv[1]);
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// name(a, b) -> 1 if (a cond b) else 0, branching. forward: the taken block
// is laid out next (inverted branch); reverse: the not-taken block is next.
static void g_cbr(ObjFile *o, const char *nm, IrCond c, IrType t, bool forward, bool manual) {
  IrType pt[2] = {t, t};
  IrFunc *f = new_fn(nm, true, IRT_I32, 2, pt);
  int pv[2];
  IrBlock *e = entry_block(f, pv);
  IrBlock *tb, *fb;
  if (forward) {
    tb = ir_new_block(f);
    fb = ir_new_block(f);
  } else {
    fb = ir_new_block(f);
    tb = ir_new_block(f);
  }
  cbr(e, t, c, V(f, pv[0]), V(f, pv[1]), tb, fb);
  int one = nv(f, IRT_I32), zero = nv(f, IRT_I32);
  konst(tb, IRT_I32, one, 1);
  ret_v(tb, f, one);
  konst(fb, IRT_I32, zero, 0);
  ret_v(fb, f, zero);
  emit_fn(o, f, manual);
}

// name(a) -> a != 0 ? 1 : 0 via IR_BR, both layouts.
static void g_br(ObjFile *o, const char *nm, IrType t, bool forward, bool manual) {
  IrFunc *f = new_fn(nm, true, IRT_I32, 1, &t);
  int pv[1];
  IrBlock *e = entry_block(f, pv);
  IrBlock *tb, *fb;
  if (forward) {
    tb = ir_new_block(f);
    fb = ir_new_block(f);
  } else {
    fb = ir_new_block(f);
    tb = ir_new_block(f);
  }
  IrInst *in = ins(e, IR_BR, t);
  in->a = V(f, pv[0]);
  in->target[0] = tb;
  in->target[1] = fb;
  int one = nv(f, IRT_I32), zero = nv(f, IRT_I32);
  konst(tb, IRT_I32, one, 1);
  ret_v(tb, f, one);
  konst(fb, IRT_I32, zero, 0);
  ret_v(fb, f, zero);
  emit_fn(o, f, manual);
}

// Conversions: name(p0: from) -> to.
static void g_conv(ObjFile *o, const char *nm, IrOp op, IrType from, IrType to, int bits,
                   bool manual) {
  IrFunc *f = new_fn(nm, true, to, 1, &from);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, to);
  IrInst *in = ins(b, op, to);
  in->has_dst = true;
  in->dst = d;
  in->a = V(f, pv[0]);
  in->from_type = from;
  in->bits = bits;
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// Loads: name(p: I64) -> type t, mem size/sign.
static void g_load(ObjFile *o, const char *nm, IrType t, int size, bool sgn, bool manual) {
  IrType pt[1] = {IRT_I64};
  IrFunc *f = new_fn(nm, true, t, 1, pt);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, t);
  IrInst *in = ins(b, IR_LOAD, t);
  in->has_dst = true;
  in->dst = d;
  in->addr.kind = IRA_VREG;
  in->addr.vreg = pv[0];
  in->mem_size = size;
  in->mem_signed = sgn;
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// Stores: name(p: I64, v: t) stores v truncated to size.
static void g_store(ObjFile *o, const char *nm, IrType t, int size, bool manual) {
  IrType pt[2] = {IRT_I64, t};
  IrFunc *f = new_fn(nm, false, IRT_I32, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  IrInst *in = ins(b, IR_STORE, t);
  in->a = V(f, pv[1]);
  in->addr.kind = IRA_VREG;
  in->addr.vreg = pv[0];
  in->mem_size = size;
  ret_void(b, f);
  emit_fn(o, f, manual);
}

// long sum(long *p, long n): a loop with a load per element.
static void g_sum(ObjFile *o, bool manual) {
  IrType pt[2] = {IRT_I64, IRT_I64};
  IrFunc *f = new_fn("ird_sum", true, IRT_I64, 2, pt);
  int pv[2];
  IrBlock *e = entry_block(f, pv);
  IrBlock *head = ir_new_block(f), *body = ir_new_block(f), *exit = ir_new_block(f);
  int i = nv(f, IRT_I64), s = nv(f, IRT_I64);
  konst(e, IRT_I64, i, 0);
  konst(e, IRT_I64, s, 0);
  jmp(e, head);
  cbr(head, IRT_I64, IRC_SLT, V(f, i), V(f, pv[1]), body, exit);
  int off = nv(f, IRT_I64), addr = nv(f, IRT_I64), v = nv(f, IRT_I64);
  bin(body, IR_SHL, IRT_I64, off, V(f, i), K(3, IRT_I64));
  bin(body, IR_ADD, IRT_I64, addr, V(f, pv[0]), V(f, off));
  IrInst *ld = ins(body, IR_LOAD, IRT_I64);
  ld->has_dst = true;
  ld->dst = v;
  ld->addr.kind = IRA_VREG;
  ld->addr.vreg = addr;
  ld->mem_size = 8;
  bin(body, IR_ADD, IRT_I64, s, V(f, s), V(f, v));
  bin(body, IR_ADD, IRT_I64, i, V(f, i), K(1, IRT_I64));
  jmp(body, head);
  ret_v(exit, f, s);
  emit_fn(o, f, manual);
}

// Static (file-local) int object: ird_sloc_inc() increments it and returns it.
static Obj *g_sloc;

static void g_sloc_inc(ObjFile *o, bool manual) {
  IrFunc *f = new_fn("ird_sloc_inc", true, IRT_I32, 0, NULL);
  IrBlock *b = entry_block(f, NULL);
  int v = nv(f, IRT_I32), t = nv(f, IRT_I32), r = nv(f, IRT_I32);
  IrInst *ld = ins(b, IR_LOAD, IRT_I32);
  ld->has_dst = true;
  ld->dst = v;
  ld->addr.kind = IRA_SYM;
  ld->addr.sym = g_sloc;
  ld->mem_size = 4;
  ld->mem_signed = true;
  bin(b, IR_ADD, IRT_I32, t, V(f, v), K(1, IRT_I32));
  IrInst *st = ins(b, IR_STORE, IRT_I32);
  st->a = V(f, t);
  st->addr.kind = IRA_SYM;
  st->addr.sym = g_sloc;
  st->mem_size = 4;
  IrInst *ld2 = ins(b, IR_LOAD, IRT_I32);
  ld2->has_dst = true;
  ld2->dst = r;
  ld2->addr.kind = IRA_SYM;
  ld2->addr.sym = g_sloc;
  ld2->mem_size = 4;
  ld2->mem_signed = true;
  ret_v(b, f, r);
  emit_fn(o, f, manual);
}

// int ird_getg(void) / void ird_setg(int): the extern global ird_gvar (GOT).
static Obj *g_gvar;

static void g_getset(ObjFile *o, bool manual) {
  IrFunc *f = new_fn("ird_getg", true, IRT_I32, 0, NULL);
  IrBlock *b = entry_block(f, NULL);
  int d = nv(f, IRT_I32);
  IrInst *ld = ins(b, IR_LOAD, IRT_I32);
  ld->has_dst = true;
  ld->dst = d;
  ld->addr.kind = IRA_SYM;
  ld->addr.sym = g_gvar;
  ld->mem_size = 4;
  ld->mem_signed = true;
  ret_v(b, f, d);
  emit_fn(o, f, manual);

  IrType pt[1] = {IRT_I32};
  f = new_fn("ird_setg", false, IRT_I32, 1, pt);
  int pv[1];
  b = entry_block(f, pv);
  IrInst *st = ins(b, IR_STORE, IRT_I32);
  st->a = V(f, pv[0]);
  st->addr.kind = IRA_SYM;
  st->addr.sym = g_gvar;
  st->mem_size = 4;
  ret_void(b, f);
  emit_fn(o, f, manual);
}

// long ird_slot(long x): stores through a slot address and reads it back.
static void g_slot(ObjFile *o, bool manual) {
  IrType pt[1] = {IRT_I64};
  IrFunc *f = new_fn("ird_slot", true, IRT_I64, 1, pt);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  int sl = ir_new_slot(f, 16, 16, NULL);
  int p = nv(f, IRT_I64), r = nv(f, IRT_I64);
  IrInst *ad = ins(b, IR_ADDR, IRT_I64);
  ad->has_dst = true;
  ad->dst = p;
  ad->addr.kind = IRA_SLOT;
  ad->addr.slot = sl;
  ad->addr.offset = 0;
  IrInst *st = ins(b, IR_STORE, IRT_I64);
  st->a = V(f, pv[0]);
  st->addr.kind = IRA_VREG;
  st->addr.vreg = p;
  st->mem_size = 8;
  IrInst *ld = ins(b, IR_LOAD, IRT_I64);
  ld->has_dst = true;
  ld->dst = r;
  ld->addr.kind = IRA_SLOT;
  ld->addr.slot = sl;
  ld->addr.offset = 0;
  ld->mem_size = 8;
  ret_v(b, f, r);
  emit_fn(o, f, manual);
}

// void ird_copy(char *d, const char *s): inline copy (n) or rep movsb (big).
static void g_copy(ObjFile *o, const char *nm, int64_t n, bool manual) {
  IrType pt[2] = {IRT_I64, IRT_I64};
  IrFunc *f = new_fn(nm, false, IRT_I32, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  IrInst *in = ins(b, IR_COPY, IRT_I32);
  in->a = V(f, pv[0]);
  in->b = V(f, pv[1]);
  in->imm = n;
  ret_void(b, f);
  emit_fn(o, f, manual);
}

static void g_zero(ObjFile *o, const char *nm, int64_t n, bool manual) {
  IrType pt[1] = {IRT_I64};
  IrFunc *f = new_fn(nm, false, IRT_I32, 1, pt);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  IrInst *in = ins(b, IR_ZERO, IRT_I32);
  in->a = V(f, pv[0]);
  in->imm = n;
  ret_void(b, f);
  emit_fn(o, f, manual);
}

// int ird_snprintf_wrap(char *buf, long n, const char *fmt, int x, double d):
// a variadic call with 2 variadic arguments (nfixed 3, nargs 5).
static void g_fmt(ObjFile *o, bool manual) {
  IrType pt[5] = {IRT_I64, IRT_I64, IRT_I64, IRT_I32, IRT_F64};
  IrFunc *f = new_fn("ird_fmt", true, IRT_I32, 5, pt);
  int pv[5];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, IRT_I32);
  IrInst *c = ins(b, IR_CALL, IRT_I32);
  c->has_dst = true;
  c->dst = d;
  c->callee = mkobj("snprintf", false);
  c->variadic = true;
  c->nfixed = 3;
  c->nargs = 5;
  c->args = calloc(5, sizeof(IrOperand));
  c->args[0] = V(f, pv[0]);
  c->args[1] = V(f, pv[1]);
  c->args[2] = V(f, pv[2]);
  c->args[3] = V(f, pv[3]);
  c->args[4] = V(f, pv[4]);
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// double ird_stackargs(int a0..a9, double x0..x9): converts and sums all of
// them, so every argument is read; the last four ints and last two doubles
// arrive on the stack.
static void g_stackargs(ObjFile *o, bool manual) {
  IrType pt[20];
  for (int i = 0; i < 10; i++)
    pt[i] = IRT_I32;
  for (int i = 10; i < 20; i++)
    pt[i] = IRT_F64;
  IrFunc *f = new_fn("ird_stackargs", true, IRT_F64, 20, pt);
  int pv[20];
  IrBlock *b = entry_block(f, pv);
  int acc = nv(f, IRT_F64);
  fkonst(b, IRT_F64, acc, 0.0);
  for (int i = 0; i < 10; i++) {
    int t = nv(f, IRT_F64);
    IrInst *in = ins(b, IR_SITOF, IRT_F64);
    in->has_dst = true;
    in->dst = t;
    in->a = V(f, pv[i]);
    in->from_type = IRT_I32;
    int n = nv(f, IRT_F64);
    bin(b, IR_FADD, IRT_F64, n, V(f, acc), V(f, t));
    acc = n;
  }
  for (int i = 10; i < 20; i++) {
    int n = nv(f, IRT_F64);
    bin(b, IR_FADD, IRT_F64, n, V(f, acc), V(f, pv[i]));
    acc = n;
  }
  ret_v(b, f, acc);
  emit_fn(o, f, manual);
}

// double ird_relay(double x): calls ird_stackargs(1..10, x x10).
static void g_relay(ObjFile *o, bool manual) {
  IrType pt[1] = {IRT_F64};
  IrFunc *f = new_fn("ird_relay", true, IRT_F64, 1, pt);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, IRT_F64);
  IrInst *c = ins(b, IR_CALL, IRT_F64);
  c->has_dst = true;
  c->dst = d;
  c->callee = mkobj("ird_stackargs", false);
  c->nargs = c->nfixed = 20;
  c->args = calloc(20, sizeof(IrOperand));
  for (int i = 0; i < 10; i++)
    c->args[i] = K(i + 1, IRT_I32);
  for (int i = 10; i < 20; i++)
    c->args[i] = V(f, pv[0]);
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// int ird_call_add(int a, int b): direct call to ird_add_i32 (defined in this object).
static void g_call_direct(ObjFile *o, bool manual) {
  IrType pt[2] = {IRT_I32, IRT_I32};
  IrFunc *f = new_fn("ird_call_add", true, IRT_I32, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, IRT_I32);
  IrInst *c = ins(b, IR_CALL, IRT_I32);
  c->has_dst = true;
  c->dst = d;
  c->callee = mkobj("ird_add_i32", false);
  c->nargs = c->nfixed = 2;
  c->args = calloc(2, sizeof(IrOperand));
  c->args[0] = V(f, pv[0]);
  c->args[1] = V(f, pv[1]);
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// int ird_call_ind(void *fn, int a, int b): indirect call through a pointer.
static void g_call_indirect(ObjFile *o, bool manual) {
  IrType pt[3] = {IRT_I64, IRT_I32, IRT_I32};
  IrFunc *f = new_fn("ird_call_ind", true, IRT_I32, 3, pt);
  int pv[3];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, IRT_I32);
  IrInst *c = ins(b, IR_CALL, IRT_I32);
  c->has_dst = true;
  c->dst = d;
  c->callee = NULL;
  c->a = V(f, pv[0]);
  c->nargs = c->nfixed = 2;
  c->args = calloc(2, sizeof(IrOperand));
  c->args[0] = V(f, pv[1]);
  c->args[1] = V(f, pv[2]);
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// int ird_live(int a): fourteen values live at once, then summed.
static void g_live(ObjFile *o, bool manual) {
  IrType pt[1] = {IRT_I32};
  IrFunc *f = new_fn("ird_live", true, IRT_I32, 1, pt);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  int vs[14];
  for (int i = 0; i < 14; i++) {
    vs[i] = nv(f, IRT_I32);
    bin(b, IR_ADD, IRT_I32, vs[i], V(f, pv[0]), K(i, IRT_I32));
  }
  int acc = vs[0];
  for (int i = 1; i < 14; i++) {
    int n = nv(f, IRT_I32);
    bin(b, IR_ADD, IRT_I32, n, V(f, acc), V(f, vs[i]));
    acc = n;
  }
  ret_v(b, f, acc);
  emit_fn(o, f, manual);
}

// double ird_fconst(void) and float ird_fconst32(void).
static void g_fconst(ObjFile *o, bool manual) {
  IrFunc *f = new_fn("ird_fconst", true, IRT_F64, 0, NULL);
  IrBlock *b = entry_block(f, NULL);
  int d = nv(f, IRT_F64);
  fkonst(b, IRT_F64, d, 2.5);
  ret_v(b, f, d);
  emit_fn(o, f, manual);

  f = new_fn("ird_fconst32", true, IRT_F32, 0, NULL);
  b = entry_block(f, NULL);
  d = nv(f, IRT_F32);
  fkonst(b, IRT_F32, d, 1.25);
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// Build and emit every function into o.
// name(a): traps (IR_TRAP) when a < 0, else returns a + 1. The driver only
// calls it with non-negative values, so the trap path is built but not run.
static void g_trapguard(ObjFile *o, const char *nm, bool manual) {
  IrType t = IRT_I32;
  IrFunc *f = new_fn(nm, true, t, 1, &t);
  int pv[1];
  IrBlock *e = entry_block(f, pv);
  IrBlock *tr = ir_new_block(f), *ok = ir_new_block(f);
  cbr(e, t, IRC_SLT, V(f, pv[0]), K(0, t), tr, ok);
  ins(tr, IR_TRAP, t);
  int one = nv(f, t), r = nv(f, t);
  konst(ok, t, one, 1);
  bin(ok, IR_ADD, t, r, V(f, pv[0]), V(f, one));
  ret_v(ok, f, r);
  emit_fn(o, f, manual);
}


// --- Overflow checks: name(a, b) -> flag (I32) of a <op> b ----------------
static void g_ovf(ObjFile *o, const char *nm, IrOp op, IrType t, bool sg, bool imm, bool manual) {
  IrType pt[2] = {t, t};
  IrFunc *f = new_fn(nm, true, IRT_I32, imm ? 1 : 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, IRT_I32);
  IrInst *in = ins(b, op, t);
  in->has_dst = true;
  in->dst = d;
  in->a = V(f, pv[0]);
  in->b = imm ? K(5, t) : V(f, pv[1]);
  in->is_signed = sg;
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// --- Indexed addresses: base + index * scale + offset (ir.h) ---------------
// Global objects for the symbol forms. ird_sarr is local to this object
// (RIP-relative), ird_garr is defined by the driver (GOT).
static Obj *g_garr, *g_sarr;

static void define_sarr(ObjFile *o) {
  ObjSection *ds = obj_section(o, ".data", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE, 8);
  size_t off = ds->data.len;
  for (int i = 0; i < 8; i++)
    buf_u64(&ds->data, (uint64_t)(i * 100 + 7));
  ObjSymbol *s = obj_symbol(o, "ird_sarr");
  obj_define(s, ds, off, 64, ST_OBJECT);
  s->bind = SB_LOCAL;
}

// (p: I64, i: I64) -> I64: load [p + i*s + 16].
static void g_idx_ld(ObjFile *o, const char *nm, int s, bool manual) {
  IrType pt[2] = {IRT_I64, IRT_I64};
  IrFunc *f = new_fn(nm, true, IRT_I64, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, IRT_I64);
  IrInst *in = ins(b, IR_LOAD, IRT_I64);
  in->has_dst = true;
  in->dst = d;
  in->addr = (IrAddr){.kind = IRA_VREG, .vreg = pv[0], .offset = 16, .has_index = true, .index = pv[1], .scale = s};
  in->mem_size = 8;
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// (p: I64, i: I64, v: I64): store v at [p + i*s + 16].
static void g_idx_st(ObjFile *o, const char *nm, int s, bool manual) {
  IrType pt[3] = {IRT_I64, IRT_I64, IRT_I64};
  IrFunc *f = new_fn(nm, false, IRT_I32, 3, pt);
  int pv[3];
  IrBlock *b = entry_block(f, pv);
  IrInst *in = ins(b, IR_STORE, IRT_I64);
  in->a = V(f, pv[2]);
  in->addr = (IrAddr){.kind = IRA_VREG, .vreg = pv[0], .offset = 16, .has_index = true, .index = pv[1], .scale = s};
  in->mem_size = 8;
  ret_void(b, f);
  emit_fn(o, f, manual);
}

// (p: I64, i: I64) -> I64: p + i*s + 8 (IR_ADDR).
static void g_idx_addr(ObjFile *o, const char *nm, int s, bool manual) {
  IrType pt[2] = {IRT_I64, IRT_I64};
  IrFunc *f = new_fn(nm, true, IRT_I64, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int d = nv(f, IRT_I64);
  IrInst *in = ins(b, IR_ADDR, IRT_I64);
  in->has_dst = true;
  in->dst = d;
  in->addr = (IrAddr){.kind = IRA_VREG, .vreg = pv[0], .offset = 8, .has_index = true, .index = pv[1], .scale = s};
  ret_v(b, f, d);
  emit_fn(o, f, manual);
}

// (p: I64, i: I64) -> I64: base and index both spilled. Vregs 2..5 hold
// live constants so that the moves of p and i into vregs 6 and 7 are the
// ones that spill in manual mode (the first six integer vregs get registers).
static void g_idx_spill(ObjFile *o, const char *nm, int s, bool manual) {
  IrType pt[2] = {IRT_I64, IRT_I64};
  IrFunc *f = new_fn(nm, true, IRT_I64, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int dk[4];
  for (int k = 0; k < 4; k++) {
    dk[k] = nv(f, IRT_I64);
    konst(b, IRT_I64, dk[k], k + 1);
  }
  int q = nv(f, IRT_I64), j = nv(f, IRT_I64);
  IrInst *m = ins(b, IR_MOV, IRT_I64);
  m->has_dst = true;
  m->dst = q;
  m->a = V(f, pv[0]);
  m = ins(b, IR_MOV, IRT_I64);
  m->has_dst = true;
  m->dst = j;
  m->a = V(f, pv[1]);
  int r = nv(f, IRT_I64);
  IrInst *in = ins(b, IR_LOAD, IRT_I64);
  in->has_dst = true;
  in->dst = r;
  in->addr = (IrAddr){.kind = IRA_VREG, .vreg = q, .offset = 8, .has_index = true, .index = j, .scale = s};
  in->mem_size = 8;
  int acc = r;
  for (int k = 0; k < 4; k++) {
    int n = nv(f, IRT_I64);
    bin(b, IR_ADD, IRT_I64, n, V(f, acc), V(f, dk[k]));
    acc = n;
  }
  ret_v(b, f, acc);
  emit_fn(o, f, manual);
}

// (i: I64, v: I64) -> I64: store v at slot + i*8 + 16 and load it back.
static void g_idx_slot(ObjFile *o, bool manual) {
  IrType pt[2] = {IRT_I64, IRT_I64};
  IrFunc *f = new_fn("ird_idxslot", true, IRT_I64, 2, pt);
  int pv[2];
  IrBlock *b = entry_block(f, pv);
  int sl = ir_new_slot(f, 128, 8, NULL);
  IrInst *st = ins(b, IR_STORE, IRT_I64);
  st->a = V(f, pv[1]);
  st->addr = (IrAddr){.kind = IRA_SLOT, .slot = sl, .offset = 16, .has_index = true, .index = pv[0], .scale = 8};
  st->mem_size = 8;
  int r = nv(f, IRT_I64);
  IrInst *ld = ins(b, IR_LOAD, IRT_I64);
  ld->has_dst = true;
  ld->dst = r;
  ld->addr = (IrAddr){.kind = IRA_SLOT, .slot = sl, .offset = 16, .has_index = true, .index = pv[0], .scale = 8};
  ld->mem_size = 8;
  ret_v(b, f, r);
  emit_fn(o, f, manual);
}

// (i: I64) -> I64: local symbol ird_sarr[i] (RIP-relative lea, then SIB) and
// GOT symbol ird_garr[i] (a GOT load, then SIB).
static void g_idx_sym(ObjFile *o, const char *nm, bool local, bool manual) {
  IrType pt[1] = {IRT_I64};
  IrFunc *f = new_fn(nm, true, IRT_I64, 1, pt);
  int pv[1];
  IrBlock *b = entry_block(f, pv);
  int r = nv(f, IRT_I64);
  IrInst *ld = ins(b, IR_LOAD, IRT_I64);
  ld->has_dst = true;
  ld->dst = r;
  ld->addr.kind = IRA_SYM;
  ld->addr.sym = local ? g_sarr : g_garr;
  ld->addr.offset = 0;
  ld->addr.has_index = true;
  ld->addr.index = pv[0];
  ld->addr.scale = 8;
  ld->mem_size = 8;
  ret_v(b, f, r);
  emit_fn(o, f, manual);
}

static void g_index_all(ObjFile *o, bool manual) {
  char nm[64];
  static const int SC[4] = {1, 2, 4, 8};
  for (int k = 0; k < 4; k++) {
    g_idx_ld(o, NAMEF(nm, "ird_idxld%d", SC[k]), SC[k], manual);
    g_idx_st(o, NAMEF(nm, "ird_idxst%d", SC[k]), SC[k], manual);
    g_idx_addr(o, NAMEF(nm, "ird_idxaddr%d", SC[k]), SC[k], manual);
    g_idx_spill(o, NAMEF(nm, "ird_idxspill%d", SC[k]), SC[k], manual);
  }
  g_idx_slot(o, manual);
  g_idx_sym(o, "ird_idxsym", true, manual);
  g_idx_sym(o, "ird_idxgot", false, manual);
}

static void g_ovf_all(ObjFile *o, bool manual) {
  char nm[64];
  static const struct { const char *name; IrOp op; } OV[] = {
    {"add", IR_ADDO}, {"sub", IR_SUBO}, {"mul", IR_MULO},
  };
  static const IrType IT[2] = {IRT_I32, IRT_I64};
  for (int k = 0; k < 3; k++)
    for (int sg = 0; sg < 2; sg++)
      for (int w = 0; w < 2; w++) {
        const char *sn = sg ? "s" : "u";
        g_ovf(o, NAMEF(nm, "ird_%so_%s_%s", OV[k].name, sn, tyname(IT[w])), OV[k].op, IT[w], sg, false, manual);
        g_ovf(o, NAMEF(nm, "ird_%soi_%s_%s", OV[k].name, sn, tyname(IT[w])), OV[k].op, IT[w], sg, true, manual);
      }
}

static void build_all(ObjFile *o, bool manual) {
  char nm[64];
  static const IrType FT[2] = {IRT_F32, IRT_F64};
  static const IrType IT[2] = {IRT_I32, IRT_I64};

  // Arithmetic.
  for (int w = 0; w < 2; w++)
    for (int k = 0; k < NINT_BIN; k++) {
      g_binop(o, NAMEF(nm, "ird_%s_%s", INT_BIN[k].name, tyname(IT[w])), INT_BIN[k].op, IT[w], manual);
      int64_t kv = (INT_BIN[k].op == IR_SHL || INT_BIN[k].op == IR_SAR || INT_BIN[k].op == IR_SHR) ? 3 : 5;
      g_binop_imm(o, NAMEF(nm, "ird_%si_%s", INT_BIN[k].name, tyname(IT[w])), INT_BIN[k].op, IT[w], kv, manual);
    }
  static const struct { const char *name; IrOp op; } FP_BIN[] = {
    {"fadd", IR_FADD}, {"fsub", IR_FSUB}, {"fmul", IR_FMUL}, {"fdiv", IR_FDIV},
  };
  for (int w = 0; w < 2; w++)
    for (int k = 0; k < 4; k++)
      g_binop(o, NAMEF(nm, "ird_%s_%s", FP_BIN[k].name, tyname(FT[w])), FP_BIN[k].op, FT[w], manual);
  for (int w = 0; w < 2; w++) {
    g_unop(o, NAMEF(nm, "ird_neg_%s", tyname(IT[w])), IR_NEG, IT[w], manual);
    g_unop(o, NAMEF(nm, "ird_not_%s", tyname(IT[w])), IR_NOT, IT[w], manual);
    g_unop(o, NAMEF(nm, "ird_fneg_%s", tyname(FT[w])), IR_FNEG, FT[w], manual);
    g_unop(o, NAMEF(nm, "ird_clz_%s", tyname(IT[w])), IR_CLZ, IT[w], manual);
    g_unop(o, NAMEF(nm, "ird_ctz_%s", tyname(IT[w])), IR_CTZ, IT[w], manual);
    g_unop(o, NAMEF(nm, "ird_popcnt_%s", tyname(IT[w])), IR_POPCNT, IT[w], manual);
    g_unop(o, NAMEF(nm, "ird_bswap_%s", tyname(IT[w])), IR_BSWAP, IT[w], manual);
  }
  g_trapguard(o, "ird_trapguard", manual);

  // Comparisons (IR_CMP) and branches (IR_CBR), both layouts.
  for (int w = 0; w < 2; w++)
    for (int k = 0; k < 10; k++) {
      g_cmp(o, NAMEF(nm, "ird_cmp_%s_%s", INT_CMP[k].name, tyname(IT[w])), INT_CMP[k].c, IT[w], manual);
      g_cbr(o, NAMEF(nm, "ird_br_%s_%s_f", INT_CMP[k].name, tyname(IT[w])), INT_CMP[k].c, IT[w], true, manual);
      g_cbr(o, NAMEF(nm, "ird_br_%s_%s_r", INT_CMP[k].name, tyname(IT[w])), INT_CMP[k].c, IT[w], false, manual);
    }
  for (int w = 0; w < 2; w++)
    for (int k = 0; k < 6; k++) {
      g_cmp(o, NAMEF(nm, "ird_cmp_%s_%s", FP_CMP[k].name, tyname(FT[w])), FP_CMP[k].c, FT[w], manual);
      g_cbr(o, NAMEF(nm, "ird_br_%s_%s_f", FP_CMP[k].name, tyname(FT[w])), FP_CMP[k].c, FT[w], true, manual);
      g_cbr(o, NAMEF(nm, "ird_br_%s_%s_r", FP_CMP[k].name, tyname(FT[w])), FP_CMP[k].c, FT[w], false, manual);
    }

  g_share(o, "ird_sub_share_i32", IR_SUB, IRT_I32, manual);
  g_share(o, "ird_sub_share_i64", IR_SUB, IRT_I64, manual);
  g_share(o, "ird_shl_share_i32", IR_SHL, IRT_I32, manual);
  g_share(o, "ird_shl_share_i64", IR_SHL, IRT_I64, manual);
  g_share(o, "ird_fsub_share_f64", IR_FSUB, IRT_F64, manual);
  g_share(o, "ird_fdiv_share_f32", IR_FDIV, IRT_F32, manual);

  g_br(o, "ird_brnz_i32_f", IRT_I32, true, manual);
  g_br(o, "ird_brnz_i32_r", IRT_I32, false, manual);
  g_br(o, "ird_brnz_i64_f", IRT_I64, true, manual);
  g_br(o, "ird_brnz_i64_r", IRT_I64, false, manual);

  // Conversions.
  g_conv(o, "ird_sext8_i32", IR_SEXT, IRT_I32, IRT_I32, 8, manual);
  g_conv(o, "ird_sext16_i32", IR_SEXT, IRT_I32, IRT_I32, 16, manual);
  g_conv(o, "ird_sext8_i64", IR_SEXT, IRT_I64, IRT_I64, 8, manual);
  g_conv(o, "ird_sext16_i64", IR_SEXT, IRT_I64, IRT_I64, 16, manual);
  g_conv(o, "ird_sext32_i64", IR_SEXT, IRT_I64, IRT_I64, 32, manual);
  g_conv(o, "ird_sext8_i32_i64", IR_SEXT, IRT_I32, IRT_I64, 8, manual);
  g_conv(o, "ird_zext8_i32", IR_ZEXT, IRT_I32, IRT_I32, 8, manual);
  g_conv(o, "ird_zext16_i32", IR_ZEXT, IRT_I32, IRT_I32, 16, manual);
  g_conv(o, "ird_zext8_i64", IR_ZEXT, IRT_I64, IRT_I64, 8, manual);
  g_conv(o, "ird_zext16_i64", IR_ZEXT, IRT_I64, IRT_I64, 16, manual);
  g_conv(o, "ird_zext32_i64", IR_ZEXT, IRT_I64, IRT_I64, 32, manual);
  g_conv(o, "ird_zext16_i32_i64", IR_ZEXT, IRT_I32, IRT_I64, 16, manual);
  g_conv(o, "ird_trunc_i64_i32", IR_TRUNC, IRT_I64, IRT_I32, 0, manual);
  g_conv(o, "ird_sitof_i32_f64", IR_SITOF, IRT_I32, IRT_F64, 0, manual);
  g_conv(o, "ird_sitof_i64_f32", IR_SITOF, IRT_I64, IRT_F32, 0, manual);
  g_conv(o, "ird_sitof_i64_f64", IR_SITOF, IRT_I64, IRT_F64, 0, manual);
  g_conv(o, "ird_uitof_i32_f64", IR_UITOF, IRT_I32, IRT_F64, 0, manual);
  g_conv(o, "ird_uitof_i64_f64", IR_UITOF, IRT_I64, IRT_F64, 0, manual);
  g_conv(o, "ird_uitof_i64_f32", IR_UITOF, IRT_I64, IRT_F32, 0, manual);
  g_conv(o, "ird_ftosi_f64_i32", IR_FTOSI, IRT_F64, IRT_I32, 0, manual);
  g_conv(o, "ird_ftosi_f32_i64", IR_FTOSI, IRT_F32, IRT_I64, 0, manual);
  g_conv(o, "ird_ftoui_f64_i32", IR_FTOUI, IRT_F64, IRT_I32, 0, manual);
  g_conv(o, "ird_ftoui_f64_i64", IR_FTOUI, IRT_F64, IRT_I64, 0, manual);
  g_conv(o, "ird_ftoui_f32_i64", IR_FTOUI, IRT_F32, IRT_I64, 0, manual);
  g_conv(o, "ird_fext_f32_f64", IR_FEXT, IRT_F32, IRT_F64, 0, manual);
  g_conv(o, "ird_ftrunc_f64_f32", IR_FTRUNC, IRT_F64, IRT_F32, 0, manual);
  g_conv(o, "ird_bitcast_f32_i32", IR_BITCAST, IRT_F32, IRT_I32, 0, manual);
  g_conv(o, "ird_bitcast_i32_f32", IR_BITCAST, IRT_I32, IRT_F32, 0, manual);
  g_conv(o, "ird_bitcast_f64_i64", IR_BITCAST, IRT_F64, IRT_I64, 0, manual);
  g_conv(o, "ird_bitcast_i64_f64", IR_BITCAST, IRT_I64, IRT_F64, 0, manual);

  // Memory.
  g_load(o, "ird_ld8s_i64", IRT_I64, 1, true, manual);
  g_load(o, "ird_ld8u_i64", IRT_I64, 1, false, manual);
  g_load(o, "ird_ld16s_i64", IRT_I64, 2, true, manual);
  g_load(o, "ird_ld16u_i64", IRT_I64, 2, false, manual);
  g_load(o, "ird_ld32s_i64", IRT_I64, 4, true, manual);
  g_load(o, "ird_ld32u_i64", IRT_I64, 4, false, manual);
  g_load(o, "ird_ld64_i64", IRT_I64, 8, false, manual);
  g_load(o, "ird_ld8s_i32", IRT_I32, 1, true, manual);
  g_load(o, "ird_ld16u_i32", IRT_I32, 2, false, manual);
  g_load(o, "ird_ld32_i32", IRT_I32, 4, false, manual);
  g_load(o, "ird_ldf32", IRT_F32, 4, false, manual);
  g_load(o, "ird_ldf64", IRT_F64, 8, false, manual);
  g_store(o, "ird_st8_i32", IRT_I32, 1, manual);
  g_store(o, "ird_st16_i32", IRT_I32, 2, manual);
  g_store(o, "ird_st32_i64", IRT_I64, 4, manual);
  g_store(o, "ird_st64_i64", IRT_I64, 8, manual);
  g_store(o, "ird_stf32", IRT_F32, 4, manual);
  g_store(o, "ird_stf64", IRT_F64, 8, manual);
  g_sum(o, manual);
  g_sloc_inc(o, manual);
  g_getset(o, manual);
  g_slot(o, manual);
  g_copy(o, "ird_copy15", 15, manual);
  g_copy(o, "ird_copy200", 200, manual);
  g_zero(o, "ird_zero20", 20, manual);
  g_zero(o, "ird_zero100", 100, manual);

  // Calls, parameters, register pressure, constants.
  g_call_direct(o, manual);
  g_call_indirect(o, manual);
  g_fmt(o, manual);
  g_stackargs(o, manual);
  g_relay(o, manual);
  g_live(o, manual);
  g_fconst(o, manual);
  g_index_all(o, manual);
  g_ovf_all(o, manual);
}

// Data object for the file-local int: defined in .data, bound locally.
static void define_sloc(ObjFile *o) {
  ObjSection *ds = obj_section(o, ".data", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE, 8);
  size_t off = ds->data.len;
  buf_zero(&ds->data, 8);
  ObjSymbol *s = obj_symbol(o, "ird_sloc");
  obj_define(s, ds, off, 8, ST_OBJECT);
  s->bind = SB_LOCAL;
}

static int run_mode(const char *outdir, bool manual) {
  char path[512], drv[512], cmd[2048];
  snprintf(path, sizeof path, "%s/ir_emit_x86_64_%s.o", outdir, manual ? "manual" : "spill");
  snprintf(drv, sizeof drv, "%s/ir_emit_x86_64_%s_drv", outdir, manual ? "manual" : "spill");

  if (manual)
    setenv("ANDOC_IR_TEST_NO_RA", "1", 1);
  else
    unsetenv("ANDOC_IR_TEST_NO_RA");

  ObjFile *o = obj_new(EM_X86_64, path);
  g_sloc = mkobj("ird_sloc", true);
  g_sloc->is_static = true;
  g_gvar = mkobj("ird_gvar", false);
  g_gvar->is_function = false;
  g_gvar->is_extern = true;
  define_sloc(o);
  g_sarr = mkobj("ird_sarr", true);
  g_sarr->is_static = true;
  define_sarr(o);
  g_garr = mkobj("ird_garr", false);
  g_garr->is_function = false;
  g_garr->is_extern = true;
  build_all(o, manual);
  elf_write_object(o, path);

  const char *cc = getenv("CC") ? getenv("CC") : "cc";
  snprintf(cmd, sizeof cmd, "%s -std=c11 -g -o %s %s/ir_emit_x86_64_driver.c %s", cc, drv, src_dir, path);
  if (system(cmd) != 0) {
    fprintf(stderr, "driver build failed: %s\n", cmd);
    return 1;
  }
  int rc = system(drv);
  printf("== %s mode: %s\n", manual ? "manual" : "spill", rc == 0 ? "driver passed" : "driver FAILED");
  return rc == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  (void)argc;
  (void)argv;
  // src_dir: the directory holding this file (its path with the file name removed).
  src_dir = "tests/unit";
  const char *outdir = getenv("OUT") ? getenv("OUT") : "tests/out/unit";
  char cmd[1024];
  snprintf(cmd, sizeof cmd, "mkdir -p %s", outdir);
  if (system(cmd) != 0)
    return 1;
  int fail = 0;
  fail |= run_mode(outdir, false);
  fail |= run_mode(outdir, true);
  printf(fail ? "ir_emit_x86_64: FAILED\n" : "ir_emit_x86_64: all passed\n");
  return fail;
}
