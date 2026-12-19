// test_ir_emit_arm64.c - end-to-end test of ir_emit_arm64 on hand-built IR.
//
// Each IR function is built with the ir.c API and emitted with the real
// register allocator (ir_regalloc). One more function gets its registers and
// spill slot assigned by hand and is emitted with ANDOC_IR_TEST_NO_RA set, so
// ir_emit_arm64 uses those locations instead of calling ir_regalloc. All
// functions go into one ELF object, which is linked with
// tests/unit/ir_arm64_driver.c using aarch64-linux-gnu-gcc and run under
// qemu-aarch64. The driver computes the expected values in C and its exit
// status is the number of failures.
//
// The test is skipped (exit 0, "skip" message) when aarch64-linux-gnu-gcc or
// qemu-aarch64 is missing.
//
// Build and run (from the repository root):
//   cc -std=c11 -g -Wall -Wno-switch -Isrc -o tests/out/unit/test_ir_emit_arm64
//      tests/unit/test_ir_emit_arm64.c tests/unit/ir_arm64_stubs.c src/ir.c
//      src/ir_regalloc.c src/ir_emit_arm64.c src/type.c src/parse.c src/tokenize.c
//      src/preprocess.c src/util.c src/target.c src/obj.c src/elf_write.c
//      src/codegen_common.c -lm
//   tests/out/unit/test_ir_emit_arm64 [output-dir]

#include "ir.h"
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>

// --- Hand-built IR helpers --------------------------------------------------

static IrFunc *NF;   // function being built

static IrOperand R(int v) { return ir_vreg_op(NF, v); }
static IrOperand Im(int64_t v, IrType t) { return ir_imm_op(v, t); }
static IrBlock *nb(void) { return ir_new_block(NF); }
static int nv(IrType t) { return ir_new_vreg(NF, t, NULL); }

static IrInst *ins(IrBlock *b, IrOp op, IrType t, int dst) {
  IrInst *in = ir_append(b, op);
  in->type = t;
  if (dst >= 0) {
    in->has_dst = true;
    in->dst = dst;
  }
  return in;
}

static void begin(Obj *fn, bool has_ret, IrType ret, int np, const IrType *pt) {
  NF = ir_new_func(fn);
  NF->has_ret = has_ret;
  NF->ret_type = ret;
  NF->nparams = np;
  NF->param_types = xcalloc(np ? np : 1, sizeof(IrType));
  for (int i = 0; i < np; i++)
    NF->param_types[i] = pt[i];
}

static IrFunc *done(void) {
  IrFunc *f = NF;
  NF = NULL;
  return f;
}

static void P(IrBlock *b, int dst, int idx) { ins(b, IR_PARAM, NF->vregs[dst].type, dst)->imm = idx; }
static void K(IrBlock *b, int dst, int64_t v) { ins(b, IR_CONST, NF->vregs[dst].type, dst)->imm = v; }
static void KF(IrBlock *b, int dst, double v) { ins(b, IR_CONST, NF->vregs[dst].type, dst)->fimm = v; }

// dst = a <op> bo (binary; the instruction type is dst's type).
static void B(IrBlock *b, IrOp op, int dst, int a, IrOperand bo) {
  IrInst *in = ins(b, op, NF->vregs[dst].type, dst);
  in->a = R(a);
  in->b = bo;
}

// dst = op a (unary, or IR_MOV).
static void U(IrBlock *b, IrOp op, int dst, int a) {
  IrInst *in = ins(b, op, NF->vregs[dst].type, dst);
  in->a = R(a);
}

// dst (I32) = a <c> bo; the instruction type is a's type.
static void CMP(IrBlock *b, IrCond c, int dst, int a, IrOperand bo) {
  IrInst *in = ins(b, IR_CMP, NF->vregs[a].type, dst);
  in->cond = c;
  in->a = R(a);
  in->b = bo;
}

static void CONV(IrBlock *b, IrOp op, int dst, IrType from, int a, int bits) {
  IrInst *in = ins(b, op, NF->vregs[dst].type, dst);
  in->from_type = from;
  in->a = R(a);
  in->bits = bits;
}

static void CBR(IrBlock *b, IrCond c, int a, IrOperand bo, IrBlock *t0, IrBlock *t1) {
  IrInst *in = ins(b, IR_CBR, NF->vregs[a].type, -1);
  in->cond = c;
  in->a = R(a);
  in->b = bo;
  in->target[0] = t0;
  in->target[1] = t1;
}

static void BR(IrBlock *b, int a, IrBlock *t0, IrBlock *t1) {
  IrInst *in = ins(b, IR_BR, NF->vregs[a].type, -1);
  in->a = R(a);
  in->target[0] = t0;
  in->target[1] = t1;
}

static void JMP(IrBlock *b, IrBlock *t) { ins(b, IR_JMP, IRT_I32, -1)->target[0] = t; }

static void RET(IrBlock *b, int a) {
  IrInst *in = ins(b, IR_RET, IRT_I32, -1);
  if (a >= 0) {
    in->has_a = true;
    in->a = R(a);
  }
}

static void UNREACH(IrBlock *b) { ins(b, IR_UNREACHABLE, IRT_I32, -1); }

static IrAddr AV(int v, int64_t off) { return (IrAddr){.kind = IRA_VREG, .vreg = v, .offset = off}; }
static IrAddr AS(int slot, int64_t off) { return (IrAddr){.kind = IRA_SLOT, .slot = slot, .offset = off}; }
static IrAddr AG(Obj *sym, int64_t off) { return (IrAddr){.kind = IRA_SYM, .sym = sym, .offset = off}; }

static void LOAD(IrBlock *b, int dst, IrAddr ad, int size, bool sgn) {
  IrInst *in = ins(b, IR_LOAD, NF->vregs[dst].type, dst);
  in->addr = ad;
  in->mem_size = size;
  in->mem_signed = sgn;
}

static void STORE(IrBlock *b, int a, IrAddr ad, int size) {
  IrInst *in = ins(b, IR_STORE, NF->vregs[a].type, -1);
  in->a = R(a);
  in->addr = ad;
  in->mem_size = size;
}

static void ADDR(IrBlock *b, int dst, IrAddr ad) {
  IrInst *in = ins(b, IR_ADDR, IRT_I64, dst);
  in->addr = ad;
}

// COPY: memcpy(a, bv, n). ZERO: memset(a, 0, n) (bv unused).
static void MEMOP(IrBlock *b, IrOp op, int a, int bv, int64_t n) {
  IrInst *in = ins(b, op, IRT_I64, -1);
  in->a = R(a);
  if (bv >= 0)
    in->b = R(bv);
  in->imm = n;
}

// Call of `callee`, or of the address in vreg `indirect` when callee is NULL.
// dst < 0 for no result. Arguments are operands of their own types.
static void CALL(IrBlock *b, Obj *callee, int indirect, int dst, IrOperand *args, int nargs,
                 int nfixed, bool variadic) {
  IrInst *in = ins(b, IR_CALL, dst >= 0 ? NF->vregs[dst].type : IRT_I64, dst);
  in->callee = callee;
  if (!callee)
    in->a = R(indirect);
  in->nargs = nargs;
  in->args = xcalloc(nargs ? nargs : 1, sizeof(IrOperand));
  memcpy(in->args, args, sizeof(IrOperand) * nargs);
  in->nfixed = nfixed;
  in->variadic = variadic;
}

static void setloc(int v, IrLocKind kind, int reg_or_slot) {
  IrLoc *l = &NF->vregs[v].loc;
  l->kind = kind;
  if (kind == IRL_REG)
    l->reg = reg_or_slot;
  else
    l->slot = reg_or_slot;
}

// --- Objects ----------------------------------------------------------------

static Obj *mkfn(char *name, bool def, bool is_static) {
  Obj *o = xcalloc(1, sizeof(Obj));
  o->name = name;
  o->is_function = true;
  o->is_definition = def;
  o->is_static = is_static;
  o->is_live = true;
  o->is_root = !is_static;
  o->ty = func_type(ty_int);
  return o;
}

static Obj *O_add, *O_sum, *O_fparith, *O_fpmask, *O_fplt, *O_fpne, *O_u2d, *O_d2u, *O_i2f,
    *O_f2l, *O_convs, *O_bits, *O_calld, *O_callind, *O_fmt, *O_many, *O_callmany, *O_livemany,
    *O_livecall, *O_livefp, *O_big, *O_copy, *O_gvar, *O_via, *O_mulst, *O_narrow, *O_ar32,
    *O_ar64, *O_cmpint, *O_bra, *O_brb, *O_fconst, *O_unreach, *O_manual;
static Obj *X_snprintf, *X_id, *X_dbl, *X_many, *X_gvar;

// --- IR functions -----------------------------------------------------------

// int t_add_i32(int a, int b) { return a + b; }
static IrFunc *b_add(void) {
  IrType pt[] = {IRT_I32, IRT_I32};
  begin(O_add, true, IRT_I32, 2, pt);
  IrBlock *e = nb();
  int a = nv(IRT_I32), c = nv(IRT_I32), s = nv(IRT_I32);
  P(e, a, 0);
  P(e, c, 1);
  B(e, IR_ADD, s, a, R(c));
  RET(e, s);
  return done();
}

// long t_sum_arr(long *p, long n): a loop with a fallthrough exit test and
// a backward jump.
static IrFunc *b_sum(void) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(O_sum, true, IRT_I64, 2, pt);
  IrBlock *e = nb(), *hd = nb(), *body = nb(), *ex = nb();
  int p = nv(IRT_I64), n = nv(IRT_I64), i = nv(IRT_I64), s = nv(IRT_I64), t = nv(IRT_I64),
      t2 = nv(IRT_I64), x = nv(IRT_I64), one = nv(IRT_I64);
  P(e, p, 0);
  P(e, n, 1);
  K(e, i, 0);
  K(e, s, 0);
  JMP(e, hd);
  CBR(hd, IRC_SLT, i, R(n), body, ex);
  B(body, IR_SHL, t, i, Im(3, IRT_I64));
  B(body, IR_ADD, t2, p, R(t));
  LOAD(body, x, AV(t2, 0), 8, false);
  B(body, IR_ADD, s, s, R(x));
  K(body, one, 1);
  B(body, IR_ADD, i, i, R(one));
  JMP(body, hd);
  RET(ex, s);
  return done();
}

// double t_fp_arith(double a, double b): products, division, a float round
// trip (FTRUNC/FEXT), FNEG and FSUB/FADD.
static IrFunc *b_fparith(void) {
  IrType pt[] = {IRT_F64, IRT_F64};
  begin(O_fparith, true, IRT_F64, 2, pt);
  IrBlock *e = nb();
  int a = nv(IRT_F64), b = nv(IRT_F64), m = nv(IRT_F64), d = nv(IRT_F64), r = nv(IRT_F64),
      f = nv(IRT_F32), r2 = nv(IRT_F64), nb_ = nv(IRT_F64), res = nv(IRT_F64);
  P(e, a, 0);
  P(e, b, 1);
  B(e, IR_FMUL, m, a, R(b));
  B(e, IR_FDIV, d, a, R(b));
  B(e, IR_FSUB, r, m, R(d));
  CONV(e, IR_FTRUNC, f, IRT_F64, r, 0);
  CONV(e, IR_FEXT, r2, IRT_F32, f, 0);
  U(e, IR_FNEG, nb_, b);
  B(e, IR_FADD, res, r2, R(nb_));
  RET(e, res);
  return done();
}

// int t_fp_mask(double a, double b): bit k is the k-th fp condition.
static IrFunc *b_fpmask(void) {
  IrType pt[] = {IRT_F64, IRT_F64};
  begin(O_fpmask, true, IRT_I32, 2, pt);
  IrBlock *e = nb();
  int a = nv(IRT_F64), b = nv(IRT_F64), m = nv(IRT_I32);
  P(e, a, 0);
  P(e, b, 1);
  K(e, m, 0);
  static const IrCond conds[6] = {IRC_FEQ, IRC_FNE, IRC_FLT, IRC_FLE, IRC_FGT, IRC_FGE};
  for (int k = 0; k < 6; k++) {
    int c = nv(IRT_I32), s = nv(IRT_I32);
    CMP(e, conds[k], c, a, R(b));
    B(e, IR_SHL, s, c, Im(k, IRT_I32));
    B(e, IR_OR, m, m, R(s));
  }
  RET(e, m);
  return done();
}

// int t_fp_lt(double a, double b): the false block follows the test.
static IrFunc *b_fplt(void) {
  IrType pt[] = {IRT_F64, IRT_F64};
  begin(O_fplt, true, IRT_I32, 2, pt);
  IrBlock *e = nb(), *b1 = nb(), *b2 = nb();
  int a = nv(IRT_F64), b = nv(IRT_F64), z = nv(IRT_I32), o = nv(IRT_I32);
  P(e, a, 0);
  P(e, b, 1);
  CBR(e, IRC_FLT, a, R(b), b2, b1);
  K(b1, z, 0);
  RET(b1, z);
  K(b2, o, 1);
  RET(b2, o);
  return done();
}

// int t_fp_ne(double a, double b): the true block follows the test.
static IrFunc *b_fpne(void) {
  IrType pt[] = {IRT_F64, IRT_F64};
  begin(O_fpne, true, IRT_I32, 2, pt);
  IrBlock *e = nb(), *b1 = nb(), *b2 = nb();
  int a = nv(IRT_F64), b = nv(IRT_F64), o = nv(IRT_I32), z = nv(IRT_I32);
  P(e, a, 0);
  P(e, b, 1);
  CBR(e, IRC_FNE, a, R(b), b1, b2);
  K(b1, o, 1);
  RET(b1, o);
  K(b2, z, 0);
  RET(b2, z);
  return done();
}

// Single-argument conversions.
static IrFunc *b_conv1(Obj *fn, IrType rt, IrType pt0, IrOp op, IrType from, int bits) {
  IrType pt[] = {pt0};
  begin(fn, true, rt, 1, pt);
  IrBlock *e = nb();
  int x = nv(pt0), r = nv(rt);
  P(e, x, 0);
  CONV(e, op, r, from, x, bits);
  RET(e, r);
  return done();
}

static IrFunc *b_convs(void) {
  IrType pt[] = {IRT_I64};
  begin(O_convs, true, IRT_I64, 1, pt);
  IrBlock *e = nb();
  int x = nv(IRT_I64), t = nv(IRT_I32), s = nv(IRT_I64), z = nv(IRT_I64), s8 = nv(IRT_I32),
      z8 = nv(IRT_I32), acc = nv(IRT_I64), s8l = nv(IRT_I64), acc2 = nv(IRT_I64),
      zl = nv(IRT_I64), acc3 = nv(IRT_I64);
  P(e, x, 0);
  CONV(e, IR_TRUNC, t, IRT_I64, x, 0);
  CONV(e, IR_SEXT, s, IRT_I32, t, 32);
  CONV(e, IR_ZEXT, z, IRT_I64, x, 16);
  CONV(e, IR_SEXT, s8, IRT_I32, t, 8);
  CONV(e, IR_ZEXT, z8, IRT_I32, t, 8);
  B(e, IR_ADD, acc, s, R(z));
  CONV(e, IR_SEXT, s8l, IRT_I32, s8, 32);
  B(e, IR_ADD, acc2, acc, R(s8l));
  CONV(e, IR_ZEXT, zl, IRT_I32, z8, 32);
  B(e, IR_ADD, acc3, acc2, R(zl));
  RET(e, acc3);
  return done();
}

// int t_call_direct(int a, int b) { return t_add_i32(a, b) + 1; }
static IrFunc *b_calld(void) {
  IrType pt[] = {IRT_I32, IRT_I32};
  begin(O_calld, true, IRT_I32, 2, pt);
  IrBlock *e = nb();
  int a = nv(IRT_I32), b = nv(IRT_I32), r = nv(IRT_I32), res = nv(IRT_I32);
  P(e, a, 0);
  P(e, b, 1);
  IrOperand args[] = {R(a), R(b)};
  CALL(e, O_add, -1, r, args, 2, 2, false);
  B(e, IR_ADD, res, r, Im(1, IRT_I32));
  RET(e, res);
  return done();
}

// long t_call_ind(long (*f)(long, long), long a, long b) { return f(a, b) * 2; }
static IrFunc *b_callind(void) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  begin(O_callind, true, IRT_I64, 3, pt);
  IrBlock *e = nb();
  int f = nv(IRT_I64), a = nv(IRT_I64), b = nv(IRT_I64), r = nv(IRT_I64), res = nv(IRT_I64);
  P(e, f, 0);
  P(e, a, 1);
  P(e, b, 2);
  IrOperand args[] = {R(a), R(b)};
  CALL(e, NULL, f, r, args, 2, 2, false);
  B(e, IR_MUL, res, r, Im(2, IRT_I64));
  RET(e, res);
  return done();
}

// int t_fmt(char *buf, long cap, char *fmt, long v, double d)
//   { return snprintf(buf, cap, fmt, v, d); }   (variadic call, 3 named args)
static IrFunc *b_fmt(void) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64, IRT_I64, IRT_F64};
  begin(O_fmt, true, IRT_I32, 5, pt);
  IrBlock *e = nb();
  int buf = nv(IRT_I64), cap = nv(IRT_I64), fmt = nv(IRT_I64), v = nv(IRT_I64), d = nv(IRT_F64),
      r = nv(IRT_I32);
  P(e, buf, 0);
  P(e, cap, 1);
  P(e, fmt, 2);
  P(e, v, 3);
  P(e, d, 4);
  IrOperand args[] = {R(buf), R(cap), R(fmt), R(v), R(d)};
  CALL(e, X_snprintf, -1, r, args, 5, 3, true);
  RET(e, r);
  return done();
}

// long t_many(10 longs, 10 doubles): stack arguments on the callee side.
static IrFunc *b_many(void) {
  IrType pt[20];
  for (int i = 0; i < 10; i++)
    pt[i] = IRT_I64;
  for (int i = 10; i < 20; i++)
    pt[i] = IRT_F64;
  begin(O_many, true, IRT_I64, 20, pt);
  IrBlock *e = nb();
  int a[10], d[10];
  int acc = nv(IRT_I64), ds = nv(IRT_F64);
  for (int i = 0; i < 10; i++) {
    a[i] = nv(IRT_I64);
    P(e, a[i], i);
  }
  for (int i = 0; i < 10; i++) {
    d[i] = nv(IRT_F64);
    P(e, d[i], 10 + i);
  }
  for (int i = 0; i < 10; i++) {
    int t = nv(IRT_I64);
    B(e, IR_MUL, t, a[i], Im(i + 1, IRT_I64));
    if (i == 0)
      U(e, IR_MOV, acc, t);
    else
      B(e, IR_ADD, acc, acc, R(t));
  }
  U(e, IR_MOV, ds, d[0]);
  for (int i = 1; i < 10; i++)
    B(e, IR_FADD, ds, ds, R(d[i]));
  int r = nv(IRT_I64), res = nv(IRT_I64);
  CONV(e, IR_FTOSI, r, IRT_F64, ds, 0);
  B(e, IR_ADD, res, acc, R(r));
  RET(e, res);
  return done();
}

// long t_call_many(void): the caller side, with 20 arguments.
static IrFunc *b_callmany(void) {
  begin(O_callmany, true, IRT_I64, 0, NULL);
  IrBlock *e = nb();
  IrOperand args[20];
  for (int i = 0; i < 10; i++) {
    int v = nv(IRT_I64);
    K(e, v, i + 1);
    args[i] = R(v);
  }
  for (int i = 0; i < 10; i++) {
    int v = nv(IRT_F64);
    KF(e, v, 0.5 * (i + 1));
    args[10 + i] = R(v);
  }
  int r = nv(IRT_I64);
  CALL(e, X_many, -1, r, args, 20, 20, false);
  RET(e, r);
  return done();
}

// long t_live_many(long x): 20 values live at the same time.
static IrFunc *b_livemany(void) {
  IrType pt[] = {IRT_I64};
  begin(O_livemany, true, IRT_I64, 1, pt);
  IrBlock *e = nb();
  int x = nv(IRT_I64);
  P(e, x, 0);
  int t[20], s = nv(IRT_I64);
  for (int i = 0; i < 20; i++) {
    t[i] = nv(IRT_I64);
    B(e, IR_MUL, t[i], x, Im(i + 3, IRT_I64));
    B(e, IR_ADD, t[i], t[i], Im(i, IRT_I64));
  }
  U(e, IR_MOV, s, t[0]);
  for (int i = 1; i < 20; i++)
    B(e, IR_ADD, s, s, R(t[i]));
  RET(e, s);
  return done();
}

// long t_live_call(long x): 12 values live across a call to ext_id.
static IrFunc *b_livecall(void) {
  IrType pt[] = {IRT_I64};
  begin(O_livecall, true, IRT_I64, 1, pt);
  IrBlock *e = nb();
  int x = nv(IRT_I64);
  P(e, x, 0);
  int v[12], s = nv(IRT_I64), r = nv(IRT_I64);
  for (int i = 0; i < 12; i++) {
    v[i] = nv(IRT_I64);
    B(e, IR_ADD, v[i], x, Im(i, IRT_I64));
  }
  IrOperand args[] = {R(x)};
  CALL(e, X_id, -1, r, args, 1, 1, false);
  U(e, IR_MOV, s, v[0]);
  for (int i = 1; i < 12; i++)
    B(e, IR_ADD, s, s, R(v[i]));
  B(e, IR_ADD, s, s, R(r));
  RET(e, s);
  return done();
}

// double t_live_fp_call(double x): fp values live across a call to ext_dbl.
static IrFunc *b_livefp(void) {
  IrType pt[] = {IRT_F64};
  begin(O_livefp, true, IRT_F64, 1, pt);
  IrBlock *e = nb();
  int x = nv(IRT_F64);
  P(e, x, 0);
  int w[12], c[12], s = nv(IRT_F64), r = nv(IRT_F64);
  for (int i = 0; i < 12; i++) {
    c[i] = nv(IRT_F64);
    KF(e, c[i], i + 1);
    w[i] = nv(IRT_F64);
    B(e, IR_FMUL, w[i], x, R(c[i]));
  }
  IrOperand args[] = {R(x)};
  CALL(e, X_dbl, -1, r, args, 1, 1, false);
  U(e, IR_MOV, s, w[0]);
  for (int i = 1; i < 12; i++)
    B(e, IR_FADD, s, s, R(w[i]));
  B(e, IR_FADD, s, s, R(r));
  RET(e, s);
  return done();
}

// long t_big(long v): a 40000-byte slot (far offsets, large frame) and a
// second slot.
static IrFunc *b_big(void) {
  IrType pt[] = {IRT_I64};
  begin(O_big, true, IRT_I64, 1, pt);
  int s0 = ir_new_slot(NF, 40000, 8, NULL);
  int s1 = ir_new_slot(NF, 8, 8, NULL);
  IrBlock *e = nb();
  int v = nv(IRT_I64), v1 = nv(IRT_I64), r0 = nv(IRT_I64), r1 = nv(IRT_I64), s = nv(IRT_I64);
  P(e, v, 0);
  STORE(e, v, AS(s0, 39992), 8);
  B(e, IR_ADD, v1, v, Im(1, IRT_I64));
  STORE(e, v1, AS(s1, 0), 8);
  LOAD(e, r0, AS(s0, 39992), 8, false);
  LOAD(e, r1, AS(s1, 0), 8, false);
  B(e, IR_ADD, s, r0, R(r1));
  RET(e, s);
  return done();
}

// void t_copy(char *dst, char *src): inline and loop COPY/ZERO.
static IrFunc *b_copy(void) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(O_copy, false, IRT_I64, 2, pt);
  IrBlock *e = nb();
  int d = nv(IRT_I64), s = nv(IRT_I64), d200 = nv(IRT_I64), d300 = nv(IRT_I64),
      s300 = nv(IRT_I64), d100 = nv(IRT_I64), s100 = nv(IRT_I64), d113 = nv(IRT_I64);
  P(e, d, 0);
  P(e, s, 1);
  B(e, IR_ADD, d200, d, Im(200, IRT_I64));
  MEMOP(e, IR_ZERO, d200, -1, 70);
  B(e, IR_ADD, d300, d, Im(300, IRT_I64));
  B(e, IR_ADD, s300, s, Im(300, IRT_I64));
  MEMOP(e, IR_COPY, d300, s300, 70);
  MEMOP(e, IR_COPY, d, s, 100);
  B(e, IR_ADD, d100, d, Im(100, IRT_I64));
  B(e, IR_ADD, s100, s, Im(100, IRT_I64));
  MEMOP(e, IR_COPY, d100, s100, 13);
  B(e, IR_ADD, d113, d, Im(113, IRT_I64));
  MEMOP(e, IR_ZERO, d113, -1, 5);
  RET(e, -1);
  return done();
}

// long t_gvar(void): reads and writes an external global through the GOT.
static IrFunc *b_gvar(void) {
  begin(O_gvar, true, IRT_I64, 0, NULL);
  IrBlock *e = nb();
  int x = nv(IRT_I64), y = nv(IRT_I64);
  LOAD(e, x, AG(X_gvar, 16), 8, false);
  B(e, IR_ADD, y, x, Im(5, IRT_I64));
  STORE(e, y, AG(X_gvar, 16), 8);
  RET(e, x);
  return done();
}

// static long t_mul_static(long a, long b) { return a * b; }
static IrFunc *b_mulst(void) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(O_mulst, true, IRT_I64, 2, pt);
  IrBlock *e = nb();
  int a = nv(IRT_I64), b = nv(IRT_I64), r = nv(IRT_I64);
  P(e, a, 0);
  P(e, b, 1);
  B(e, IR_MUL, r, a, R(b));
  RET(e, r);
  return done();
}

// long t_via_static(long a, long b): the address of a static function (local
// binding), called indirectly.
static IrFunc *b_via(void) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(O_via, true, IRT_I64, 2, pt);
  IrBlock *e = nb();
  int a = nv(IRT_I64), b = nv(IRT_I64), f = nv(IRT_I64), r = nv(IRT_I64), res = nv(IRT_I64);
  P(e, a, 0);
  P(e, b, 1);
  ADDR(e, f, AG(O_mulst, 0));
  IrOperand args[] = {R(a), R(b)};
  CALL(e, NULL, f, r, args, 2, 2, false);
  B(e, IR_ADD, res, r, Im(1, IRT_I64));
  RET(e, res);
  return done();
}

// long t_narrow(char *p, long *q): narrow signed and unsigned loads, a 4-byte
// signed load into I64, and a 1-byte store.
static IrFunc *b_narrow(void) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(O_narrow, true, IRT_I64, 2, pt);
  IrBlock *e = nb();
  int p = nv(IRT_I64), q = nv(IRT_I64), x = nv(IRT_I32), y = nv(IRT_I32), z = nv(IRT_I64),
      s = nv(IRT_I32), sx = nv(IRT_I64), r = nv(IRT_I64);
  P(e, p, 0);
  P(e, q, 1);
  LOAD(e, x, AV(p, 0), 1, true);
  LOAD(e, y, AV(p, 2), 2, false);
  LOAD(e, z, AV(q, 0), 4, true);
  B(e, IR_ADD, s, x, R(y));
  STORE(e, s, AV(p, 4), 1);
  CONV(e, IR_SEXT, sx, IRT_I32, s, 32);
  B(e, IR_ADD, r, z, R(sx));
  RET(e, r);
  return done();
}

// Integer operations on I32 or I64. Every result is folded into one XOR chain,
// so each one is checked: division and remainder (signed and unsigned),
// shifts by immediate and by register, logical immediates that encode and
// that do not, NEG and NOT.
static IrFunc *b_arith(Obj *fn, IrType t) {
  IrType pt[] = {t, t};
  begin(fn, true, t, 2, pt);
  IrBlock *e = nb();
  int a = nv(t), b = nv(t);
  P(e, a, 0);
  P(e, b, 1);
  int q = nv(t), r = nv(t), uq = nv(t), ur = nv(t), sh = nv(t), sr = nv(t), lr = nv(t),
      x = nv(t), y = nv(t), z = nv(t), sh2 = nv(t), ng = nv(t), nt = nv(t), acc = nv(t);
  B(e, IR_SDIV, q, a, R(b));
  B(e, IR_SREM, r, a, R(b));
  B(e, IR_UDIV, uq, a, R(b));
  B(e, IR_UREM, ur, a, R(b));
  B(e, IR_SHL, sh, a, Im(3, t));
  B(e, IR_SAR, sr, a, Im(5, t));
  B(e, IR_SHR, lr, a, Im(7, t));
  B(e, IR_XOR, x, a, Im(0x55, t));
  B(e, IR_AND, y, a, Im(t == IRT_I64 ? 0x00ff00ff00ff00ffLL : 0x00ff00ff, t));
  B(e, IR_OR, z, a, Im(0xF0, t));
  B(e, IR_SHL, sh2, a, R(b));
  U(e, IR_NEG, ng, a);
  U(e, IR_NOT, nt, b);
  U(e, IR_MOV, acc, q);
  int parts[] = {r, uq, ur, sh, sr, lr, x, y, z, sh2, ng, nt};
  for (int i = 0; i < 12; i++)
    B(e, IR_XOR, acc, acc, R(parts[i]));
  RET(e, acc);
  return done();
}

// int t_cmpint(long a, long b): the ten integer conditions and one immediate.
static IrFunc *b_cmpint(void) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(O_cmpint, true, IRT_I32, 2, pt);
  IrBlock *e = nb();
  int a = nv(IRT_I64), b = nv(IRT_I64), m = nv(IRT_I32);
  P(e, a, 0);
  P(e, b, 1);
  K(e, m, 0);
  static const IrCond conds[10] = {IRC_EQ,  IRC_NE,  IRC_SLT, IRC_SLE, IRC_SGT,
                                   IRC_SGE, IRC_ULT, IRC_ULE, IRC_UGT, IRC_UGE};
  for (int k = 0; k <= 10; k++) {
    int c = nv(IRT_I32), s = nv(IRT_I32);
    if (k < 10)
      CMP(e, conds[k], c, a, R(b));
    else
      CMP(e, IRC_SGT, c, a, Im(5, IRT_I64));
    B(e, IR_SHL, s, c, Im(k, IRT_I32));
    B(e, IR_OR, m, m, R(s));
  }
  RET(e, m);
  return done();
}

// int f(int x) { return x ? 7 : 9; }. true_next: the true block is laid out
// right after the test (the emitter branches on zero to the false block);
// otherwise the false block follows (it branches on non-zero to the true block).
static IrFunc *b_brx(Obj *fn, bool true_next) {
  IrType pt[] = {IRT_I32};
  begin(fn, true, IRT_I32, 1, pt);
  IrBlock *e = nb();
  IrBlock *first = nb(), *second = nb();   // layout order after the entry
  IrBlock *tb = true_next ? first : second, *fb = true_next ? second : first;
  int x = nv(IRT_I32), n9 = nv(IRT_I32), n7 = nv(IRT_I32);
  P(e, x, 0);
  BR(e, x, tb, fb);
  K(tb, n7, 7);
  RET(tb, n7);
  K(fb, n9, 9);
  RET(fb, n9);
  return done();
}

// double t_fconst(void): zero, F32 and negative constants.
static IrFunc *b_fconst(void) {
  begin(O_fconst, true, IRT_F64, 0, NULL);
  IrBlock *e = nb();
  int c0 = nv(IRT_F64), ca = nv(IRT_F64), cf = nv(IRT_F32), cfe = nv(IRT_F64), cn = nv(IRT_F64),
      s = nv(IRT_F64), t = nv(IRT_F64);
  KF(e, c0, 0.0);
  KF(e, ca, 2.5);
  KF(e, cf, 1.5);
  CONV(e, IR_FEXT, cfe, IRT_F32, cf, 0);
  KF(e, cn, -1.25);
  B(e, IR_FADD, s, c0, R(ca));
  B(e, IR_FADD, t, s, R(cfe));
  B(e, IR_FADD, s, t, R(cn));
  RET(e, s);
  return done();
}

// t_<op>(a) = op(a) for IR_CLZ, IR_CTZ, IR_POPCNT, IR_BSWAP (same type).
static IrFunc *b_unop(Obj *fn, IrOp op, IrType t) {
  IrType pt[] = {t};
  begin(fn, true, t, 1, pt);
  IrBlock *e = nb();
  int a = nv(t), d = nv(t);
  P(e, a, 0);
  U(e, op, d, a);
  RET(e, d);
  return done();
}

// int t_trapguard(int a): IR_TRAP when a < 0, else a + 1. Only non-negative
// values are passed, so the trap block is emitted but not run.
static IrFunc *b_trapguard(Obj *fn) {
  IrType pt[] = {IRT_I32};
  begin(fn, true, IRT_I32, 1, pt);
  IrBlock *e = nb(), *tr = nb(), *ok = nb();
  int a = nv(IRT_I32), one = nv(IRT_I32), r = nv(IRT_I32);
  P(e, a, 0);
  CBR(e, IRC_SLT, a, Im(0, IRT_I32), tr, ok);
  ins(tr, IR_TRAP, IRT_I32, -1);
  K(ok, one, 1);
  B(ok, IR_ADD, r, a, R(one));
  RET(ok, r);
  return done();
}

// void t_unreachable(void): never called; checks the emitter accepts it.
static IrFunc *b_unreach(void) {
  begin(O_unreach, false, IRT_I32, 0, NULL);
  IrBlock *e = nb();
  UNREACH(e);
  return done();
}

// long t_manual(long a, long b): registers and a spill slot assigned by hand
// (ANDOC_IR_TEST_NO_RA). It calls ext_id, so the values live across the call
// are in callee-saved registers. Result: 3*a + 2*b.
static IrFunc *b_manual(void) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(O_manual, true, IRT_I64, 2, pt);
  int slot = ir_new_slot(NF, 8, 8, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_I64), b = nv(IRT_I64), c = nv(IRT_I64), r0 = nv(IRT_I64), f = nv(IRT_F64),
      g = nv(IRT_F64), t = nv(IRT_F64), ti = nv(IRT_I64), r = nv(IRT_I64);
  setloc(a, IRL_REG, 19);
  setloc(b, IRL_REG, 20);
  setloc(c, IRL_REG, 9);
  setloc(r0, IRL_SPILL, slot);
  setloc(f, IRL_REG, 8);
  setloc(g, IRL_REG, 9);
  setloc(t, IRL_REG, 16);
  setloc(ti, IRL_REG, 21);
  setloc(r, IRL_REG, 10);
  P(e, a, 0);
  P(e, b, 1);
  B(e, IR_ADD, c, a, R(b));
  IrOperand args[] = {R(c)};
  CALL(e, X_id, -1, r0, args, 1, 1, false);
  B(e, IR_ADD, r0, r0, R(a));
  CONV(e, IR_SITOF, f, IRT_I64, a, 0);
  CONV(e, IR_SITOF, g, IRT_I64, b, 0);
  B(e, IR_FADD, t, f, R(g));
  CONV(e, IR_FTOSI, ti, IRT_F64, t, 0);
  B(e, IR_ADD, r, r0, R(ti));
  RET(e, r);
  return done();
}

// --- Harness ----------------------------------------------------------------

static int failures;

// Emits one function. `manual` sets ANDOC_IR_TEST_NO_RA around the call.
static void emit(ObjFile *out, IrFunc *f, bool manual) {
  ir_compute_cfg(f);
  ir_verify(f, "in test_ir_emit_arm64");
  if (manual)
    setenv("ANDOC_IR_TEST_NO_RA", "1", 1);
  bool ok = ir_emit_arm64(f, out);
  if (manual)
    unsetenv("ANDOC_IR_TEST_NO_RA");
  if (!ok) {
    fprintf(stderr, "ir_emit_arm64 declined %s\n", f->fn->name);
    failures++;
  }
}

static bool have_tool(char *cmd) {
  char buf[256];
  snprintf(buf, sizeof buf, "command -v %s >/dev/null 2>&1", cmd);
  return system(buf) == 0;
}

// The driver is next to this file: tests/unit/ir_arm64_driver.c.
static void driver_path(char *buf, size_t n) {
  snprintf(buf, n, "%s", __FILE__);
  char *slash = strrchr(buf, '/');
  if (slash)
    slash[1] = 0;
  else
    strcpy(buf, "./");
  strncat(buf, "ir_arm64_driver.c", n - strlen(buf) - 1);
}

static int run_cmd(char *cmd) {
  int st = system(cmd);
  return st == -1 ? -1 : WEXITSTATUS(st);
}

int main(int argc, char **argv) {
  char *out_dir = argc > 1 ? argv[1] : "tests/out/unit";
  mkdir(out_dir, 0777);

  if (!have_tool("aarch64-linux-gnu-gcc") || !have_tool("qemu-aarch64")) {
    printf("skip: test_ir_emit_arm64 needs aarch64-linux-gnu-gcc and qemu-aarch64\n");
    return 0;
  }

  Target t;
  if (!target_parse("aarch64-linux-gnu", &t))
    error("internal error: cannot parse aarch64 target");
  target = t;
  init_types();

  O_add = mkfn("t_add_i32", true, false);
  O_sum = mkfn("t_sum_arr", true, false);
  O_fparith = mkfn("t_fp_arith", true, false);
  O_fpmask = mkfn("t_fp_mask", true, false);
  O_fplt = mkfn("t_fp_lt", true, false);
  O_fpne = mkfn("t_fp_ne", true, false);
  O_u2d = mkfn("t_u2d", true, false);
  O_d2u = mkfn("t_d2u", true, false);
  O_i2f = mkfn("t_i2f", true, false);
  O_f2l = mkfn("t_f2l", true, false);
  O_bits = mkfn("t_bits", true, false);
  O_convs = mkfn("t_convs", true, false);
  O_calld = mkfn("t_call_direct", true, false);
  O_callind = mkfn("t_call_ind", true, false);
  O_fmt = mkfn("t_fmt", true, false);
  O_many = mkfn("t_many", true, false);
  O_callmany = mkfn("t_call_many", true, false);
  O_livemany = mkfn("t_live_many", true, false);
  O_livecall = mkfn("t_live_call", true, false);
  O_livefp = mkfn("t_live_fp_call", true, false);
  O_big = mkfn("t_big", true, false);
  O_copy = mkfn("t_copy", true, false);
  O_gvar = mkfn("t_gvar", true, false);
  O_via = mkfn("t_via_static", true, false);
  O_mulst = mkfn("t_mul_static", true, true);
  O_narrow = mkfn("t_narrow", true, false);
  O_ar32 = mkfn("t_arith32", true, false);
  O_ar64 = mkfn("t_arith64", true, false);
  O_cmpint = mkfn("t_cmpint", true, false);
  O_bra = mkfn("t_br_a", true, false);
  O_brb = mkfn("t_br_b", true, false);
  O_fconst = mkfn("t_fconst", true, false);
  O_unreach = mkfn("t_unreachable", true, false);
  O_manual = mkfn("t_manual", true, false);
  X_snprintf = mkfn("snprintf", false, false);
  X_id = mkfn("ext_id", false, false);
  X_dbl = mkfn("ext_dbl", false, false);
  X_many = mkfn("ext_many", false, false);
  X_gvar = xcalloc(1, sizeof(Obj));
  X_gvar->name = "ext_gvar";
  X_gvar->ty = ty_long;

  ObjFile *out = obj_new(EM_AARCH64, "ir_emit_arm64_test.o");

  emit(out, b_add(), false);
  emit(out, b_sum(), false);
  emit(out, b_fparith(), false);
  emit(out, b_fpmask(), false);
  emit(out, b_fplt(), false);
  emit(out, b_fpne(), false);
  emit(out, b_conv1(O_u2d, IRT_F64, IRT_I64, IR_UITOF, IRT_I64, 0), false);
  emit(out, b_conv1(O_d2u, IRT_I64, IRT_F64, IR_FTOUI, IRT_F64, 0), false);
  emit(out, b_conv1(O_i2f, IRT_F32, IRT_I32, IR_SITOF, IRT_I32, 0), false);
  emit(out, b_conv1(O_f2l, IRT_I64, IRT_F32, IR_FTOSI, IRT_F32, 0), false);
  emit(out, b_convs(), false);
  emit(out, b_conv1(O_bits, IRT_I64, IRT_F64, IR_BITCAST, IRT_F64, 0), false);
  emit(out, b_calld(), false);
  emit(out, b_callind(), false);
  emit(out, b_fmt(), false);
  emit(out, b_many(), false);
  emit(out, b_callmany(), false);
  emit(out, b_livemany(), false);
  emit(out, b_livecall(), false);
  emit(out, b_livefp(), false);
  emit(out, b_big(), false);
  emit(out, b_copy(), false);
  emit(out, b_gvar(), false);
  emit(out, b_mulst(), false);
  emit(out, b_via(), false);
  emit(out, b_narrow(), false);
  emit(out, b_arith(O_ar32, IRT_I32), false);
  emit(out, b_arith(O_ar64, IRT_I64), false);
  emit(out, b_cmpint(), false);
  emit(out, b_brx(O_bra, false), false);
  emit(out, b_brx(O_brb, true), false);
  emit(out, b_fconst(), false);
  emit(out, b_unreach(), false);
  emit(out, b_unop(mkfn("t_clz_i32", true, false), IR_CLZ, IRT_I32), false);
  emit(out, b_unop(mkfn("t_clz_i64", true, false), IR_CLZ, IRT_I64), false);
  emit(out, b_unop(mkfn("t_ctz_i32", true, false), IR_CTZ, IRT_I32), false);
  emit(out, b_unop(mkfn("t_ctz_i64", true, false), IR_CTZ, IRT_I64), false);
  emit(out, b_unop(mkfn("t_popcnt_i32", true, false), IR_POPCNT, IRT_I32), false);
  emit(out, b_unop(mkfn("t_popcnt_i64", true, false), IR_POPCNT, IRT_I64), false);
  emit(out, b_unop(mkfn("t_bswap_i32", true, false), IR_BSWAP, IRT_I32), false);
  emit(out, b_unop(mkfn("t_bswap_i64", true, false), IR_BSWAP, IRT_I64), false);
  emit(out, b_trapguard(mkfn("t_trapguard", true, false)), false);
  emit(out, b_manual(), true);

  char obj_path[1024], drv[1024], prog[1024], cmd[4096];
  snprintf(obj_path, sizeof obj_path, "%s/ir_emit_arm64_test.o", out_dir);
  snprintf(prog, sizeof prog, "%s/ir_emit_arm64_prog", out_dir);
  driver_path(drv, sizeof drv);
  elf_write_object(out, obj_path);

  snprintf(cmd, sizeof cmd,
           "aarch64-linux-gnu-gcc -std=gnu11 -O1 -ffp-contract=off -o '%s' '%s' '%s'", prog, drv,
           obj_path);
  if (run_cmd(cmd) != 0) {
    fprintf(stderr, "link failed: %s\n", cmd);
    return 1;
  }
  snprintf(cmd, sizeof cmd, "qemu-aarch64 -L /usr/aarch64-linux-gnu '%s'", prog);
  int st = run_cmd(cmd);
  if (st != 0)
    failures++;
  if (failures) {
    printf("test_ir_emit_arm64: FAILED\n");
    return 1;
  }
  printf("test_ir_emit_arm64: all passed\n");
  return 0;
}
