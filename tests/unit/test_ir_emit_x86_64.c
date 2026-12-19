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
    int sz = irt_is_vec(r->type) ? 16 : 8; // a V128 spill is a 16-byte slot
    r->loc = (IrLoc){IRL_SPILL, 0, ir_new_slot(f, sz, sz, NULL)};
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

// --- Aggregates by value (struct/union in calls, params and returns) -------
// Each shape S gets four IR functions, checked by the driver against gcc:
//   ird_ag_pass_S(long, S, double, S, long, long, long, long, long, S, double)
//       stores its parameters, calls drv_ag_check_S with them (aggregate
//       arguments from their slots), and returns the first aggregate.
//   ird_ag_make_S(long): returns the S that drv_ag_make_S(seed) returns (an
//       aggregate call result, written through b).
//   int ird_ag_vpass_S(S): variadic call drv_ag_vcheck_S(2, S, 1.5).
//   ird_ag_leaf_S(long, S, double): returns its S; no call, so a leaf.
// Shapes mirror tests/unit/ir_emit_x86_64_driver.c.

typedef struct { const char *name; int size, align; int nm; struct { int off; char kind; } mem[16]; } AShape;
// kind: c char, s short, i int, l long, f float, d double
#define AM(...) { __VA_ARGS__ }
static const AShape ASHAPES[] = {
  {"s1", 1, 1, 1, AM({0, 'c'})},
  {"s3", 3, 1, 3, AM({0, 'c'}, {1, 'c'}, {2, 'c'})},
  {"s5", 5, 1, 5, AM({0, 'c'}, {1, 'c'}, {2, 'c'}, {3, 'c'}, {4, 'c'})},
  {"s6", 6, 2, 3, AM({0, 's'}, {2, 's'}, {4, 's'})},
  {"s7", 7, 1, 7, AM({0, 'c'}, {1, 'c'}, {2, 'c'}, {3, 'c'}, {4, 'c'}, {5, 'c'}, {6, 'c'})},
  {"s8l", 8, 8, 1, AM({0, 'l'})},
  {"s8d", 8, 8, 1, AM({0, 'd'})},
  {"s12f", 12, 4, 3, AM({0, 'f'}, {4, 'f'}, {8, 'f'})},
  {"s16ll", 16, 8, 2, AM({0, 'l'}, {8, 'l'})},
  {"s16ld", 16, 8, 2, AM({0, 'l'}, {8, 'd'})},
  {"s16dl", 16, 8, 2, AM({0, 'd'}, {8, 'l'})},
  {"s16fid", 16, 8, 3, AM({0, 'f'}, {4, 'i'}, {8, 'd'})},
  {"s16ff", 16, 4, 4, AM({0, 'f'}, {4, 'f'}, {8, 'f'}, {12, 'f'})},
  {"s20", 20, 4, 5, AM({0, 'i'}, {4, 'i'}, {8, 'i'}, {12, 'i'}, {16, 'i'})},
  {"s24d", 24, 8, 3, AM({0, 'd'}, {8, 'd'}, {16, 'd'})},
};
#define NASHAPE ((int)(sizeof(ASHAPES) / sizeof(ASHAPES[0])))

static Type *agg_scalar(char k) {
  Type *t = calloc(1, sizeof(Type));
  switch (k) {
  case 'c': t->kind = TY_CHAR; t->size = t->align = 1; break;
  case 's': t->kind = TY_SHORT; t->size = t->align = 2; break;
  case 'i': t->kind = TY_INT; t->size = t->align = 4; break;
  case 'l': t->kind = TY_LONG; t->size = t->align = 8; break;
  case 'f': t->kind = TY_FLOAT; t->size = t->align = 4; break;
  default: t->kind = TY_DOUBLE; t->size = t->align = 8; break;
  }
  return t;
}

static Type *agg_type(const AShape *s) {
  Type *t = calloc(1, sizeof(Type));
  t->kind = TY_STRUCT;
  t->size = s->size;
  t->align = s->align;
  Member **tail = &t->members;
  for (int i = 0; i < s->nm; i++) {
    Member *m = calloc(1, sizeof(Member));
    m->ty = agg_scalar(s->mem[i].kind);
    m->offset = s->mem[i].off;
    m->align = m->ty->align;
    *tail = m;
    tail = &m->next;
  }
  return t;
}

// Function with aggregate parameters (pa[i] != NULL) and an optional
// aggregate result (ret_aggr).
static IrFunc *agg_fn(const char *name, Type *ret_aggr, IrType ret_t, bool has_ret, int np,
                      const IrType *pt, Type **pa) {
  IrFunc *f = ir_new_func(mkobj(name, true));
  f->has_ret = has_ret;
  f->ret_type = ret_t;
  f->ret_aggr = ret_aggr;
  f->nparams = np;
  f->param_types = calloc(np ? np : 1, sizeof(IrType));
  f->param_aggr = calloc(np ? np : 1, sizeof(Type *));
  for (int i = 0; i < np; i++) {
    f->param_types[i] = pt[i];
    f->param_aggr[i] = pa[i];
  }
  return f;
}

// An I64 vreg holding the address of frame slot s.
static int agg_addr(IrFunc *f, IrBlock *b, int s) {
  int v = nv(f, IRT_I64);
  IrInst *in = ins(b, IR_ADDR, IRT_I64);
  in->has_dst = true;
  in->dst = v;
  in->addr.kind = IRA_SLOT;
  in->addr.slot = s;
  return v;
}

static IrOperand agg_arg(IrFunc *f, IrBlock *b, int s, Type *t) {
  IrOperand o = ir_vreg_op(f, agg_addr(f, b, s));
  o.type = IRT_I64;
  o.aggr = t;
  return o;
}

static void agg_param_store(IrBlock *b, int slot, int idx, Type *t) {
  IrInst *in = ins(b, IR_PARAM, IRT_I64);
  in->aggr = t;
  in->imm = idx;
  in->addr.kind = IRA_SLOT;
  in->addr.slot = slot;
}

static void agg_build(ObjFile *o, const AShape *sh, bool manual) {
  char nm[128], cal[128];
  Type *T = agg_type(sh);
  // ird_ag_pass_S
  {
    static const int kind[11] = {0, 1, 2, 1, 0, 0, 0, 0, 0, 1, 2};  // 0 i64, 1 aggr, 2 f64
    IrType pt[11];
    Type *pa[11];
    for (int i = 0; i < 11; i++) {
      pa[i] = kind[i] == 1 ? T : NULL;
      pt[i] = kind[i] == 2 ? IRT_F64 : IRT_I64;
    }
    IrFunc *f = agg_fn(NAMEF(nm, "ird_ag_pass_%s", sh->name), T, IRT_I64, false, 11, pt, pa);
    IrBlock *b = ir_new_block(f);
    int pv[11], sl[11];
    for (int i = 0; i < 11; i++) {
      sl[i] = -1;
      if (pa[i]) {
        sl[i] = ir_new_slot(f, T->size, T->align, NULL);
        agg_param_store(b, sl[i], i, T);
      } else {
        pv[i] = nv(f, pt[i]);
        IrInst *in = ins(b, IR_PARAM, pt[i]);
        in->has_dst = true;
        in->dst = pv[i];
        in->imm = i;
      }
    }
    // Address vregs first: each agg_addr appends an instruction to the block.
    IrOperand args[11];
    for (int i = 0; i < 11; i++)
      args[i] = pa[i] ? agg_arg(f, b, sl[i], T) : V(f, pv[i]);
    int rx = agg_addr(f, b, sl[1]);
    IrInst *c = ins(b, IR_CALL, IRT_I32);
    c->callee = mkobj(NAMEF(cal, "drv_ag_check_%s", sh->name), false);
    c->nargs = c->nfixed = 11;
    c->args = calloc(11, sizeof(IrOperand));
    memcpy(c->args, args, sizeof args);
    IrInst *r = ins(b, IR_RET, IRT_I64);
    r->aggr = T;
    r->has_a = true;
    r->a = V(f, rx);
    emit_fn(o, f, manual);
  }
  // ird_ag_make_S
  {
    IrType pt[1] = {IRT_I64};
    Type *pa[1] = {NULL};
    IrFunc *f = agg_fn(NAMEF(nm, "ird_ag_make_%s", sh->name), T, IRT_I64, false, 1, pt, pa);
    IrBlock *b = ir_new_block(f);
    int seed = nv(f, IRT_I64);
    IrInst *p = ins(b, IR_PARAM, IRT_I64);
    p->has_dst = true;
    p->dst = seed;
    p->imm = 0;
    int sr = ir_new_slot(f, T->size, T->align, NULL);
    int ab = agg_addr(f, b, sr);
    IrInst *c = ins(b, IR_CALL, IRT_I64);
    c->callee = mkobj(NAMEF(cal, "drv_ag_make_%s", sh->name), false);
    c->nargs = c->nfixed = 1;
    c->args = calloc(1, sizeof(IrOperand));
    c->args[0] = V(f, seed);
    c->aggr = T;
    c->b = V(f, ab);
    int ar = agg_addr(f, b, sr);
    IrInst *r = ins(b, IR_RET, IRT_I64);
    r->aggr = T;
    r->has_a = true;
    r->a = V(f, ar);
    emit_fn(o, f, manual);
  }
  // int ird_ag_vpass_S(S)
  {
    IrType pt[1] = {IRT_I64};
    Type *pa[1] = {T};
    IrFunc *f = agg_fn(NAMEF(nm, "ird_ag_vpass_%s", sh->name), NULL, IRT_I32, true, 1, pt, pa);
    IrBlock *b = ir_new_block(f);
    int sx = ir_new_slot(f, T->size, T->align, NULL);
    agg_param_store(b, sx, 0, T);
    int d = nv(f, IRT_F64);
    fkonst(b, IRT_F64, d, 1.5);
    int res = nv(f, IRT_I32);
    IrOperand ax = agg_arg(f, b, sx, T);
    IrInst *c = ins(b, IR_CALL, IRT_I32);
    c->callee = mkobj(NAMEF(cal, "drv_ag_vcheck_%s", sh->name), false);
    c->nargs = 3;
    c->nfixed = 1;
    c->variadic = true;
    c->args = calloc(3, sizeof(IrOperand));
    c->args[0] = ir_imm_op(2, IRT_I32);
    c->args[1] = ax;
    c->args[2] = V(f, d);
    c->has_dst = true;
    c->dst = res;
    c->type = IRT_I32;
    ret_v(b, f, res);
    emit_fn(o, f, manual);
  }
  // ird_ag_leaf_S(long, S, double): no call
  {
    IrType pt[3] = {IRT_I64, IRT_I64, IRT_F64};
    Type *pa[3] = {NULL, T, NULL};
    IrFunc *f = agg_fn(NAMEF(nm, "ird_ag_leaf_%s", sh->name), T, IRT_I64, false, 3, pt, pa);
    IrBlock *b = ir_new_block(f);
    int sx = ir_new_slot(f, T->size, T->align, NULL);
    agg_param_store(b, sx, 1, T);
    for (int i = 0; i < 3; i += 2) {
      IrInst *p = ins(b, IR_PARAM, pt[i]);
      p->has_dst = true;
      p->dst = nv(f, pt[i]);
      p->imm = i;
    }
    int rx = agg_addr(f, b, sx);
    IrInst *r = ins(b, IR_RET, IRT_I64);
    r->aggr = T;
    r->has_a = true;
    r->a = V(f, rx);
    emit_fn(o, f, manual);
  }
}

static void build_aggr(ObjFile *o, bool manual) {
  for (int i = 0; i < NASHAPE; i++)
    agg_build(o, &ASHAPES[i], manual);
}

// --- Vectors (IRT_V128, SSE2) ----------------------------------------------
// Each function exists in NVAR variants, _v<k>. Variant k creates VPF[k] dummy
// F64 vregs and VPI[k] dummy I64 vregs after the parameters. In manual mode
// the fp pool (xmm8..14) and the integer pool run out after those, so the
// vector values created next are in registers or spill slots as the variant
// says (_v0: all in registers; _v1: two in registers, the rest spilled; _v2:
// all spilled; _v3: all spilled and the pointers copied into spilled integers).
// In spill mode the allocator decides and the variants only differ in shape.
#define NVAR 4
static const int VPF[NVAR] = {0, 5, 7, 7};
static const int VPI[NVAR] = {0, 0, 0, 3};

static void vpads(IrFunc *f, int v) {
  for (int i = 0; i < VPF[v]; i++)
    nv(f, IRT_F64);
  for (int i = 0; i < VPI[v]; i++)
    nv(f, IRT_I64);
}

static void vname(char *buf, size_t n, const char *base, int v) { snprintf(buf, n, "%s_v%d", base, v); }

static void vld(IrBlock *b, int dst, IrAddr ad) {
  IrInst *in = ins(b, IR_VLOAD, IRT_V128);
  in->has_dst = true;
  in->dst = dst;
  in->lane = IRT_I32;
  in->addr = ad;
}

static void vst(IrBlock *b, IrFunc *f, int src, IrAddr ad) {
  IrInst *in = ins(b, IR_VSTORE, IRT_V128);
  in->a = V(f, src);
  in->lane = IRT_I32;
  in->addr = ad;
}

static void mov_i(IrBlock *b, IrFunc *f, int dst, int src) {
  IrInst *in = ins(b, IR_MOV, IRT_I64);
  in->has_dst = true;
  in->dst = dst;
  in->a = V(f, src);
}

static IrAddr a_vreg(int vreg, int64_t off) {
  IrAddr ad = {0};
  ad.kind = IRA_VREG;
  ad.vreg = vreg;
  ad.offset = off;
  return ad;
}

static IrAddr a_vidx(int vreg, int idx, int scale, int64_t off) {
  IrAddr ad = a_vreg(vreg, off);
  ad.has_index = true;
  ad.index = idx;
  ad.scale = scale;
  return ad;
}

// idx < 0: no index.
static IrAddr a_slot(int slot, int idx, int scale, int64_t off) {
  IrAddr ad = {0};
  ad.kind = IRA_SLOT;
  ad.slot = slot;
  ad.offset = off;
  if (idx >= 0) {
    ad.has_index = true;
    ad.index = idx;
    ad.scale = scale;
  }
  return ad;
}

static IrAddr a_sym(Obj *sym, int idx, int scale, int64_t off) {
  IrAddr ad = {0};
  ad.kind = IRA_SYM;
  ad.sym = sym;
  ad.offset = off;
  if (idx >= 0) {
    ad.has_index = true;
    ad.index = idx;
    ad.scale = scale;
  }
  return ad;
}

// dst = a <vop> b (lanes of lane), or a <shift> cnt when shift is set.
static void g_vbin(ObjFile *o, const char *base, IrOp vop, IrType lane, int64_t cnt, bool shift, bool manual) {
  for (int v = 0; v < NVAR; v++) {
    char nm[96];
    vname(nm, sizeof nm, base, v);
    IrType pt[3] = {IRT_I64, IRT_I64, IRT_I64};
    IrFunc *f = new_fn(nm, false, IRT_I32, 3, pt);
    int pv[3];
    IrBlock *b = entry_block(f, pv);
    vpads(f, v);
    int va = nv(f, IRT_V128), vb = nv(f, IRT_V128), vr = nv(f, IRT_V128);
    vld(b, va, a_vreg(pv[0], 0));
    vld(b, vb, a_vreg(pv[1], 0));
    IrInst *in = ins(b, IR_VBIN, IRT_V128);
    in->has_dst = true;
    in->dst = vr;
    in->lane = lane;
    in->vop = vop;
    in->a = V(f, va);
    if (shift)
      in->b = K(cnt, IRT_I32);
    else
      in->b = V(f, vb);
    vst(b, f, vr, a_vreg(pv[2], 0));
    ret_void(b, f);
    emit_fn(o, f, manual);
  }
}

// dst = splat(x) for a scalar parameter x (imm == false), or dst = splat(iv)
// for an integer immediate iv (imm == true). dst pointer is the last parameter.
static void g_vsplat(ObjFile *o, const char *base, IrType lane, bool imm, int64_t iv, bool manual) {
  for (int v = 0; v < NVAR; v++) {
    char nm[96];
    vname(nm, sizeof nm, base, v);
    IrType pt[2] = {imm ? IRT_I64 : lane, IRT_I64};
    IrFunc *f = new_fn(nm, false, IRT_I32, imm ? 1 : 2, pt);
    int pv[2];
    IrBlock *b = entry_block(f, pv);
    int out = imm ? pv[0] : pv[1];
    vpads(f, v);
    int vr = nv(f, IRT_V128);
    IrInst *in = ins(b, IR_VSPLAT, IRT_V128);
    in->has_dst = true;
    in->dst = vr;
    in->lane = lane;
    in->a = imm ? K(iv, lane) : V(f, pv[0]);
    vst(b, f, vr, a_vreg(out, 0));
    ret_void(b, f);
    emit_fn(o, f, manual);
  }
}

// Returns lane k of a V128 loaded from the pointer parameter.
static void g_vext(ObjFile *o, const char *base, IrType lane, int k, bool manual) {
  for (int v = 0; v < NVAR; v++) {
    char nm[96];
    vname(nm, sizeof nm, base, v);
    IrType pt[1] = {IRT_I64};
    IrFunc *f = new_fn(nm, true, lane, 1, pt);
    int pv[1];
    IrBlock *b = entry_block(f, pv);
    vpads(f, v);
    int va = nv(f, IRT_V128);
    vld(b, va, a_vreg(pv[0], 0));
    int d = nv(f, lane);
    IrInst *in = ins(b, IR_VEXTRACT, lane);
    in->has_dst = true;
    in->dst = d;
    in->lane = lane;
    in->imm = k;
    in->a = V(f, va);
    ret_v(b, f, d);
    emit_fn(o, f, manual);
  }
}

static Obj *g_vsarr;  // local 64-byte array for CP_SYM (ird_sarr is read by ird_idxsym)

// Copy forms: each copies 16 bytes through the address form in its comment.
enum {
  CP_PLAIN,    // [src+0] -> [dst+0]
  CP_OFF,      // [src+3] -> [dst+5]: both unaligned
  CP_IDX,      // [src+i+1] -> [dst+8*i]: indexed, scales 1 and 8
  CP_SLOT,     // frame slot: store src, load it back, copy to [dst]
  CP_SLOTIDX,  // frame slot with index: [slot+8*i]
  CP_SYM,      // local symbol ird_vsarr at offset 32 (RIP-relative)
  CP_SYMIDX,   // local symbol with index: [ird_sarr+i+8] -> [dst]
  CP_GSYMIDX,  // global ird_garr (GOT) with index: [ird_garr+i+8] -> [dst]
  CP_GSTORE,   // global ird_vgarr (GOT): store src at +16, and copy to [dst]
  CP_SPBASE,   // src and dst copied into spilled integers first
  NCP
};

static const char *CP_NAME[NCP] = {
  "ird_vcp_plain", "ird_vcp_off", "ird_vcp_idx", "ird_vcp_slot", "ird_vcp_slotidx",
  "ird_vcp_sym", "ird_vcp_symidx", "ird_vcp_gsymidx", "ird_vcp_gstore", "ird_vcp_spbase",
};

static void g_vcopy(ObjFile *o, int form, Obj *gvg, bool manual) {
  bool three = form == CP_IDX || form == CP_SLOTIDX || form == CP_SYMIDX || form == CP_GSYMIDX;
  for (int v = 0; v < NVAR; v++) {
    char nm[96];
    vname(nm, sizeof nm, CP_NAME[form], v);
    IrType pt[3] = {IRT_I64, IRT_I64, IRT_I64};
    IrFunc *f = new_fn(nm, false, IRT_I32, three ? 3 : 2, pt);
    int pv[3];
    IrBlock *b = entry_block(f, pv);
    vpads(f, v);
    int src = pv[0];
    int idx = three ? pv[1] : -1;
    int dst = three ? pv[2] : pv[1];
    if (form == CP_SPBASE) {
      src = nv(f, IRT_I64);
      mov_i(b, f, src, pv[0]);
      dst = nv(f, IRT_I64);
      mov_i(b, f, dst, pv[1]);
    }
    int va = nv(f, IRT_V128), vb = nv(f, IRT_V128);
    switch (form) {
    case CP_PLAIN:
    case CP_SPBASE:
      vld(b, va, a_vreg(src, 0));
      vst(b, f, va, a_vreg(dst, 0));
      break;
    case CP_OFF:
      vld(b, va, a_vreg(src, 3));
      vst(b, f, va, a_vreg(dst, 5));
      break;
    case CP_IDX:
      vld(b, va, a_vidx(src, idx, 1, 1));
      vst(b, f, va, a_vidx(dst, idx, 8, 0));
      break;
    case CP_SLOT: {
      int s = ir_new_slot(f, 16, 16, NULL);
      vld(b, va, a_vreg(src, 0));
      vst(b, f, va, a_slot(s, -1, 1, 0));
      vld(b, vb, a_slot(s, -1, 1, 0));
      vst(b, f, vb, a_vreg(dst, 0));
      break;
    }
    case CP_SLOTIDX: {
      int s = ir_new_slot(f, 32, 16, NULL);
      vld(b, va, a_vreg(src, 0));
      vst(b, f, va, a_slot(s, idx, 8, 0));
      vld(b, vb, a_slot(s, idx, 8, 0));
      vst(b, f, vb, a_vreg(dst, 0));
      break;
    }
    case CP_SYM:
      vld(b, va, a_vreg(src, 0));
      vst(b, f, va, a_sym(g_vsarr, -1, 1, 32));
      vld(b, vb, a_sym(g_vsarr, -1, 1, 32));
      vst(b, f, vb, a_vreg(dst, 0));
      break;
    case CP_SYMIDX:
      vld(b, va, a_sym(g_sarr, idx, 1, 8));
      vst(b, f, va, a_vreg(dst, 0));
      break;
    case CP_GSYMIDX:
      vld(b, va, a_sym(g_garr, idx, 1, 8));
      vst(b, f, va, a_vreg(dst, 0));
      break;
    case CP_GSTORE:
      vld(b, va, a_vreg(src, 0));
      vst(b, f, va, a_sym(gvg, -1, 1, 16));
      vst(b, f, va, a_vreg(dst, 0));
      break;
    }
    ret_void(b, f);
    emit_fn(o, f, manual);
  }
}

static void build_vec(ObjFile *o, bool manual) {
  // The driver defines ird_vgarr; the GOT copy form stores into it.
  Obj *vg = mkobj("ird_vgarr", false);
  vg->is_function = false;
  vg->is_extern = true;

  ObjSection *ds = obj_section(o, ".data", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE, 8);
  size_t off = ds->data.len;
  for (int i = 0; i < 64; i++)
    buf_u8(&ds->data, 0);
  ObjSymbol *sy = obj_symbol(o, "ird_vsarr");
  obj_define(sy, ds, off, 64, ST_OBJECT);
  sy->bind = SB_LOCAL;
  g_vsarr = mkobj("ird_vsarr", true);
  g_vsarr->is_static = true;

  static const struct { const char *name; IrOp op; } VB[] = {
    {"add", IR_ADD}, {"sub", IR_SUB}, {"and", IR_AND}, {"or", IR_OR}, {"xor", IR_XOR}, {"mul", IR_MUL},
  };
  char nm[96];
  for (int k = 0; k < 6; k++) {
    snprintf(nm, sizeof nm, "ird_vb_%s_i32", VB[k].name);
    g_vbin(o, nm, VB[k].op, IRT_I32, 0, false, manual);
  }
  for (int k = 0; k < 5; k++) {
    snprintf(nm, sizeof nm, "ird_vb_%s_i64", VB[k].name);
    g_vbin(o, nm, VB[k].op, IRT_I64, 0, false, manual);
  }
  // Shifts by immediate counts, including 0 and width-1.
  static const struct { const char *name; IrOp op; } SH[] = {{"shl", IR_SHL}, {"shr", IR_SHR}, {"sar", IR_SAR}};
  static const int64_t C32[] = {0, 1, 5, 31}, C64[] = {0, 1, 5, 32, 63};
  for (int k = 0; k < 3; k++) {
    for (int c = 0; c < 4; c++) {
      snprintf(nm, sizeof nm, "ird_vb_%s_i32_c%d", SH[k].name, (int)C32[c]);
      g_vbin(o, nm, SH[k].op, IRT_I32, C32[c], true, manual);
    }
    for (int c = 0; c < 5; c++) {
      snprintf(nm, sizeof nm, "ird_vb_%s_i64_c%d", SH[k].name, (int)C64[c]);
      g_vbin(o, nm, SH[k].op, IRT_I64, C64[c], true, manual);
    }
  }
  static const struct { const char *name; IrOp op; } FB[] = {
    {"fadd", IR_FADD}, {"fsub", IR_FSUB}, {"fmul", IR_FMUL}, {"fdiv", IR_FDIV},
  };
  for (int k = 0; k < 4; k++) {
    snprintf(nm, sizeof nm, "ird_vb_%s_f32", FB[k].name);
    g_vbin(o, nm, FB[k].op, IRT_F32, 0, false, manual);
    snprintf(nm, sizeof nm, "ird_vb_%s_f64", FB[k].name);
    g_vbin(o, nm, FB[k].op, IRT_F64, 0, false, manual);
  }

  g_vsplat(o, "ird_vs_i32", IRT_I32, false, 0, manual);
  g_vsplat(o, "ird_vs_i64", IRT_I64, false, 0, manual);
  g_vsplat(o, "ird_vs_f32", IRT_F32, false, 0, manual);
  g_vsplat(o, "ird_vs_f64", IRT_F64, false, 0, manual);
  g_vsplat(o, "ird_vsi_i32", IRT_I32, true, -2, manual);
  g_vsplat(o, "ird_vsi_i64", IRT_I64, true, -3000000000LL, manual);

  for (int k = 0; k < 4; k++) {
    snprintf(nm, sizeof nm, "ird_ve_i32_k%d", k);
    g_vext(o, nm, IRT_I32, k, manual);
    snprintf(nm, sizeof nm, "ird_ve_f32_k%d", k);
    g_vext(o, nm, IRT_F32, k, manual);
  }
  for (int k = 0; k < 2; k++) {
    snprintf(nm, sizeof nm, "ird_ve_i64_k%d", k);
    g_vext(o, nm, IRT_I64, k, manual);
    snprintf(nm, sizeof nm, "ird_ve_f64_k%d", k);
    g_vext(o, nm, IRT_F64, k, manual);
  }

  for (int form = 0; form < NCP; form++)
    g_vcopy(o, form, vg, manual);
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
  build_aggr(o, manual);
  build_vec(o, manual);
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
