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
static Obj *X_snprintf, *X_id, *X_dbl, *X_many, *X_gvar, *X_tab, *X_vtab;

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

// --- Indexed addresses, overflow checks, high multiply, zero operands -------

static void emit(ObjFile *out, IrFunc *f, bool manual);

static IrAddr AIX(IrAddr ad, int index, int scale) {
  ad.has_index = true;
  ad.index = index;
  ad.scale = scale;
  return ad;
}

// long f(char *p, long i): load of `size` bytes from p + off + i*scale.
static IrFunc *b_ldx(Obj *fn, int size, bool sgn, int scale, int64_t off) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(fn, true, IRT_I64, 2, pt);
  IrBlock *e = nb();
  int p = nv(IRT_I64), i = nv(IRT_I64), r = nv(IRT_I64);
  P(e, p, 0);
  P(e, i, 1);
  LOAD(e, r, AIX(AV(p, off), i, scale), size, sgn);
  RET(e, r);
  return done();
}

// void f(char *p, long i, long v): store of the low `size` bytes of v.
static IrFunc *b_stx(Obj *fn, int size, int scale) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  begin(fn, false, IRT_I64, 3, pt);
  IrBlock *e = nb();
  int p = nv(IRT_I64), i = nv(IRT_I64), v = nv(IRT_I64);
  P(e, p, 0);
  P(e, i, 1);
  P(e, v, 2);
  STORE(e, v, AIX(AV(p, 0), i, scale), size);
  RET(e, -1);
  return done();
}

// long f(long i, long v): store v into a frame slot at index i (scale 8),
// then load it back through the same index.
static IrFunc *b_slot_idx(Obj *fn) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(fn, true, IRT_I64, 2, pt);
  int slot = ir_new_slot(NF, 64, 8, NULL);
  IrBlock *e = nb();
  int i = nv(IRT_I64), v = nv(IRT_I64), r = nv(IRT_I64);
  P(e, i, 0);
  P(e, v, 1);
  STORE(e, v, AIX(AS(slot, 0), i, 8), 8);
  LOAD(e, r, AIX(AS(slot, 0), i, 8), 8, false);
  RET(e, r);
  return done();
}

// long f(long i, long v): the same through a global (IRA_SYM base).
static IrFunc *b_sym_idx(Obj *fn) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(fn, true, IRT_I64, 2, pt);
  IrBlock *e = nb();
  int i = nv(IRT_I64), v = nv(IRT_I64), r = nv(IRT_I64);
  P(e, i, 0);
  P(e, v, 1);
  STORE(e, v, AIX(AG(X_tab, 0), i, 8), 8);
  LOAD(e, r, AIX(AG(X_tab, 0), i, 8), 8, false);
  RET(e, r);
  return done();
}

// long f(long i, long v): IR_ADDR with an index (slot base, scale 4), then a
// store through that address and a reload through the index: the value must
// come back unchanged, which proves the address is slot + 4*i.
static IrFunc *b_addr_idx(Obj *fn) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(fn, true, IRT_I64, 2, pt);
  int slot = ir_new_slot(NF, 64, 8, NULL);
  IrBlock *e = nb();
  int i = nv(IRT_I64), v = nv(IRT_I64), a = nv(IRT_I64), r = nv(IRT_I64);
  P(e, i, 0);
  P(e, v, 1);
  ADDR(e, a, AIX(AS(slot, 0), i, 4));
  STORE(e, v, AV(a, 0), 4);
  LOAD(e, r, AIX(AS(slot, 0), i, 4), 4, true);
  RET(e, r);
  return done();
}

// long f(char *p, long i) with p and i spilled and the registers assigned by
// hand: a leaf with two spill slots. Scale 8 with an 8-byte load uses the
// register-offset form; scale 4 with an 8-byte load takes the add path.
static IrFunc *b_spill_idx(Obj *fn, int scale) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(fn, true, IRT_I64, 2, pt);
  int s0 = ir_new_slot(NF, 8, 8, NULL), s1 = ir_new_slot(NF, 8, 8, NULL);
  IrBlock *e = nb();
  int p = nv(IRT_I64), i = nv(IRT_I64), r = nv(IRT_I64);
  setloc(p, IRL_SPILL, s0);
  setloc(i, IRL_SPILL, s1);
  setloc(r, IRL_REG, 9);
  P(e, p, 0);
  P(e, i, 1);
  LOAD(e, r, AIX(AV(p, 0), i, scale), 8, false);
  RET(e, r);
  return done();
}

// long f(long a, long b): ADDO / SUBO / MULO with both operands in registers.
static IrFunc *b_ovf(Obj *fn, IrOp op, IrType t, bool sgn) {
  IrType pt[] = {t, t};
  begin(fn, true, IRT_I32, 2, pt);
  IrBlock *e = nb();
  int a = nv(t), b = nv(t), d = nv(IRT_I32);
  P(e, a, 0);
  P(e, b, 1);
  IrInst *in = ins(e, op, t, d);
  in->a = R(a);
  in->b = R(b);
  in->is_signed = sgn;
  RET(e, d);
  return done();
}

// int f(long a): the overflow check with an immediate second operand.
static IrFunc *b_ovf_imm(Obj *fn, IrOp op, IrType t, bool sgn, int64_t imm) {
  IrType pt[] = {t};
  begin(fn, true, IRT_I32, 1, pt);
  IrBlock *e = nb();
  int a = nv(t), d = nv(IRT_I32);
  P(e, a, 0);
  IrInst *in = ins(e, op, t, d);
  in->a = R(a);
  in->b = Im(imm, t);
  in->is_signed = sgn;
  RET(e, d);
  return done();
}

// long f(long a, long b): high half of the double-width product.
static IrFunc *b_mulh(Obj *fn, IrOp op, IrType t, int64_t imm, bool use_imm) {
  IrType pt[] = {t, t};
  begin(fn, true, t, use_imm ? 1 : 2, pt);
  IrBlock *e = nb();
  int a = nv(t), b = nv(t), d = nv(t);
  P(e, a, 0);
  if (!use_imm)
    P(e, b, 1);
  IrInst *in = ins(e, op, t, d);
  in->a = R(a);
  in->b = use_imm ? Im(imm, t) : R(b);
  RET(e, d);
  return done();
}

// long f(long a): a logical operation with an immediate operand.
static IrFunc *b_logic_imm(Obj *fn, IrOp op, IrType t, int64_t imm) {
  IrType pt[] = {t};
  begin(fn, true, t, 1, pt);
  IrBlock *e = nb();
  int a = nv(t), d = nv(t);
  P(e, a, 0);
  B(e, op, d, a, Im(imm, t));
  RET(e, d);
  return done();
}

// int f(long a): branch on a compared with zero, the zero given as an
// immediate or as a vreg defined by IR_CONST 0 in the same block (cbz/cbnz).
static IrFunc *b_cbz(Obj *fn, IrCond c, IrType t, bool imm_form) {
  IrType pt[] = {t};
  begin(fn, true, IRT_I32, 1, pt);
  IrBlock *e = nb(), *tb = nb(), *fb = nb();
  int a = nv(t), z = nv(t), one = nv(IRT_I32), zero = nv(IRT_I32);
  P(e, a, 0);
  K(e, z, 0);
  if (imm_form)
    CBR(e, c, a, Im(0, t), tb, fb);
  else
    CBR(e, c, a, R(z), tb, fb);
  K(tb, one, 1);
  RET(tb, one);
  K(fb, zero, 0);
  RET(fb, zero);
  return done();
}

// void f(long *p): stores a zero constant (8 and 4 bytes) through p.
static IrFunc *b_zstore(Obj *fn) {
  IrType pt[] = {IRT_I64};
  begin(fn, false, IRT_I64, 1, pt);
  IrBlock *e = nb();
  int p = nv(IRT_I64), z = nv(IRT_I64);
  P(e, p, 0);
  K(e, z, 0);
  STORE(e, z, AV(p, 0), 8);
  STORE(e, z, AV(p, 8), 4);
  RET(e, -1);
  return done();
}

// Registers every function of this section. Returns nothing; each is emitted
// through emit() (the spill functions with manual registers).
static void emit_index_overflow_tests(ObjFile *out) {
  char nm[64];
  for (int sz = 1; sz <= 8; sz *= 2)
    for (int sg = 0; sg < (sz == 8 ? 1 : 2); sg++)
      for (int sc = 1; sc <= 8; sc *= 2) {
        snprintf(nm, sizeof nm, "t_ldx_%d%c_%d", sz, sg ? 's' : 'u', sc);
        emit(out, b_ldx(mkfn(strdup(nm), true, false), sz, sg, sc, 0), false);
      }
  emit(out, b_ldx(mkfn("t_ldo_2s_4", true, false), 2, true, 4, 6), false);
  emit(out, b_ldx(mkfn("t_ldo_8_8", true, false), 8, false, 8, -16), false);
  for (int sz = 1; sz <= 8; sz *= 2)
    for (int sc = 1; sc <= 8; sc *= 2) {
      snprintf(nm, sizeof nm, "t_stx_%d_%d", sz, sc);
      emit(out, b_stx(mkfn(strdup(nm), true, false), sz, sc), false);
    }
  emit(out, b_slot_idx(mkfn("t_slot_idx", true, false)), false);
  emit(out, b_sym_idx(mkfn("t_sym_idx", true, false)), false);
  emit(out, b_addr_idx(mkfn("t_addr_idx", true, false)), false);
  emit(out, b_spill_idx(mkfn("t_spill_s8", true, false), 8), true);
  emit(out, b_spill_idx(mkfn("t_spill_s4", true, false), 4), true);

  static const IrOp ovf_ops[] = {IR_ADDO, IR_SUBO, IR_MULO};
  static const char *ovf_names[] = {"add", "sub", "mul"};
  for (int o = 0; o < 3; o++)
    for (int w = 0; w < 2; w++)
      for (int s = 0; s < 2; s++) {
        IrType t = w ? IRT_I64 : IRT_I32;
        snprintf(nm, sizeof nm, "t_ovf_%s_%s%s", ovf_names[o], w ? "i64" : "i32", s ? "s" : "u");
        emit(out, b_ovf(mkfn(strdup(nm), true, false), ovf_ops[o], t, s), false);
      }
  struct { const char *name; IrOp op; IrType t; bool sgn; int64_t imm; } imms[] = {
    {"t_ovfi_add_i64s_7", IR_ADDO, IRT_I64, true, 7},
    {"t_ovfi_add_i32u_4096", IR_ADDO, IRT_I32, false, 4096},
    {"t_ovfi_add_i64s_big", IR_ADDO, IRT_I64, true, 5000000000LL},
    {"t_ovfi_sub_i64u_5000", IR_SUBO, IRT_I64, false, 5000},
    {"t_ovfi_sub_i32s_neg", IR_SUBO, IRT_I32, true, -3},
    {"t_ovfi_mul_i64s_m3", IR_MULO, IRT_I64, true, -3},
    {"t_ovfi_mul_i32u_1000", IR_MULO, IRT_I32, false, 1000},
  };
  for (unsigned k = 0; k < sizeof imms / sizeof imms[0]; k++)
    emit(out, b_ovf_imm(mkfn((char *)imms[k].name, true, false), imms[k].op, imms[k].t, imms[k].sgn,
                        imms[k].imm), false);

  for (int w = 0; w < 2; w++)
    for (int s = 0; s < 2; s++) {
      IrType t = w ? IRT_I64 : IRT_I32;
      snprintf(nm, sizeof nm, "t_mulh_%s%s", w ? "i64" : "i32", s ? "s" : "u");
      emit(out, b_mulh(mkfn(strdup(nm), true, false), s ? IR_SMULH : IR_UMULH, t, 0, false), false);
      snprintf(nm, sizeof nm, "t_mulhi_%s%s", w ? "i64" : "i32", s ? "s" : "u");
      int64_t imm = w ? (s ? 0x5555555555555556LL : (int64_t)0x8000000000000001ULL)
                      : (s ? 0x55555556LL : 0x9249249LL);
      emit(out, b_mulh(mkfn(strdup(nm), true, false), s ? IR_SMULH : IR_UMULH, t, imm, true), false);
    }

  emit(out, b_logic_imm(mkfn("t_andimm64", true, false), IR_AND, IRT_I64, 0x00FFFFFFFFFF0000LL), false);
  emit(out, b_logic_imm(mkfn("t_xorimm64", true, false), IR_XOR, IRT_I64, (int64_t)0x8000000000000001ULL), false);
  emit(out, b_logic_imm(mkfn("t_orimm32", true, false), IR_OR, IRT_I32, 0xFFFF0000LL), false);
  emit(out, b_cbz(mkfn("t_cbz_eq_imm", true, false), IRC_EQ, IRT_I64, true), false);
  emit(out, b_cbz(mkfn("t_cbz_ne_imm", true, false), IRC_NE, IRT_I64, true), false);
  emit(out, b_cbz(mkfn("t_cbz_eq_reg", true, false), IRC_EQ, IRT_I64, false), false);
  emit(out, b_cbz(mkfn("t_cbz_ne_reg", true, false), IRC_NE, IRT_I64, false), false);
  emit(out, b_cbz(mkfn("t_cbz_ne_w_reg", true, false), IRC_NE, IRT_I32, false), false);
  emit(out, b_cbz(mkfn("t_cbz_eq_w_imm", true, false), IRC_EQ, IRT_I32, true), false);
  emit(out, b_zstore(mkfn("t_zstore", true, false)), false);
}

// --- Harness ----------------------------------------------------------------

// --- Aggregates by value (struct/union in calls, params and returns) --------
//
// Layouts match the C structs in ir_arm64_driver.c (S12, S16, S24, H2F, H3D,
// MIX). Callees built here are called from the driver with gcc's ABI; callers
// built here call ext_* functions that the driver defines.

static Type *TS12, *TS16, *TS24, *TH2F, *TH3D, *TMIX;

static Type *mk_struct(int size, int align, int n, Type **mt, int *offs) {
  Type *ty = struct_type();
  ty->size = size;
  ty->align = align;
  Member *head = NULL, **tail = &head;
  for (int i = 0; i < n; i++) {
    Member *m = xcalloc(1, sizeof(Member));
    m->ty = mt[i];
    m->align = mt[i]->align;
    m->offset = offs[i];
    m->idx = i;
    *tail = m;
    tail = &m->next;
  }
  ty->members = head;
  return ty;
}

static void make_agg_types(void) {
  Type *i3[] = {ty_int, ty_int, ty_int}, *l2[] = {ty_long, ty_long}, *l3[] = {ty_long, ty_long, ty_long};
  Type *f2[] = {ty_float, ty_float}, *d3[] = {ty_double, ty_double, ty_double}, *dl[] = {ty_double, ty_long};
  int o3[] = {0, 4, 8}, o2[] = {0, 8}, o3l[] = {0, 8, 16}, of[] = {0, 4}, od[] = {0, 8};
  TS12 = mk_struct(12, 4, 3, i3, o3);
  TS16 = mk_struct(16, 8, 2, l2, o2);
  TS24 = mk_struct(24, 8, 3, l3, o3l);
  TH2F = mk_struct(8, 4, 2, f2, of);
  TH3D = mk_struct(24, 8, 3, d3, o3l);
  TMIX = mk_struct(16, 8, 2, dl, od);
}

// Function with aggregate parameters: pa[i] is the composite type or NULL.
// Aggregate parameters are I64 (the address) in pt.
static void begin_agg(Obj *fn, bool has_ret, IrType ret, Type *ret_aggr, int np, const IrType *pt,
                      Type **pa) {
  begin(fn, has_ret, ret, np, pt);
  NF->ret_aggr = ret_aggr;
  if (!pa)
    return;   // no aggregate parameters
  NF->param_aggr = xcalloc(np ? np : 1, sizeof(Type *));
  for (int i = 0; i < np; i++)
    NF->param_aggr[i] = pa[i];
}

// IR_PARAM idx of aggregate type ty, stored into slot `slot`.
static void PA(IrBlock *b, int idx, Type *ty, int slot) {
  IrInst *in = ins(b, IR_PARAM, IRT_I64, -1);
  in->imm = idx;
  in->aggr = ty;
  in->addr = AS(slot, 0);
}

// return of the aggregate at address vreg `addr`.
static void RETA(IrBlock *b, int addr, Type *ty) {
  IrInst *in = ins(b, IR_RET, IRT_I64, -1);
  in->has_a = true;
  in->a = R(addr);
  in->aggr = ty;
}

// Call argument: the aggregate of type ty at the address in vreg v.
static IrOperand AGG(int v, Type *ty) {
  IrOperand o = R(v);
  o.aggr = ty;
  return o;
}

// Call returning the aggregate ty, written to the address in vreg resaddr.
static void ACALL(IrBlock *b, Obj *callee, int resaddr, Type *ty, IrOperand *args, int nargs) {
  IrInst *in = ins(b, IR_CALL, IRT_I64, -1);
  in->callee = callee;
  in->nargs = nargs;
  in->nfixed = nargs;
  in->args = xcalloc(nargs ? nargs : 1, sizeof(IrOperand));
  memcpy(in->args, args, sizeof(IrOperand) * nargs);
  in->aggr = ty;
  in->b = R(resaddr);
}

// Callee: int t_agg_s12(S12 s, int k) = s.a + 10*s.b + 100*s.c + 1000*k
static IrFunc *b_agg_s12(Obj *fn) {
  IrType pt[] = {IRT_I64, IRT_I32};
  Type *pa[] = {TS12, NULL};
  begin_agg(fn, true, IRT_I32, NULL, 2, pt, pa);
  int slot = ir_new_slot(NF, 12, 4, NULL);
  IrBlock *e = nb();
  PA(e, 0, TS12, slot);
  int k = nv(IRT_I32), a = nv(IRT_I32), b = nv(IRT_I32), c = nv(IRT_I32);
  int t1 = nv(IRT_I32), t2 = nv(IRT_I32), s1 = nv(IRT_I32), s2 = nv(IRT_I32), t3 = nv(IRT_I32), res = nv(IRT_I32);
  P(e, k, 1);
  LOAD(e, a, AS(slot, 0), 4, true);
  LOAD(e, b, AS(slot, 4), 4, true);
  LOAD(e, c, AS(slot, 8), 4, true);
  B(e, IR_MUL, t1, b, Im(10, IRT_I32));
  B(e, IR_MUL, t2, c, Im(100, IRT_I32));
  B(e, IR_ADD, s1, a, R(t1));
  B(e, IR_ADD, s2, s1, R(t2));
  B(e, IR_MUL, t3, k, Im(1000, IRT_I32));
  B(e, IR_ADD, res, s2, R(t3));
  RET(e, res);
  return done();
}

// Callee: long t_agg_s24(long pad, S24 s) = pad + s.a + 2*s.b + 3*s.c
static IrFunc *b_agg_s24(Obj *fn) {
  IrType pt[] = {IRT_I64, IRT_I64};
  Type *pa[] = {NULL, TS24};
  begin_agg(fn, true, IRT_I64, NULL, 2, pt, pa);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int pad = nv(IRT_I64), a = nv(IRT_I64), b = nv(IRT_I64), c = nv(IRT_I64);
  int t1 = nv(IRT_I64), t2 = nv(IRT_I64), s1 = nv(IRT_I64), s2 = nv(IRT_I64), s3 = nv(IRT_I64);
  P(e, pad, 0);
  PA(e, 1, TS24, slot);
  LOAD(e, a, AS(slot, 0), 8, true);
  LOAD(e, b, AS(slot, 8), 8, true);
  LOAD(e, c, AS(slot, 16), 8, true);
  B(e, IR_MUL, t1, b, Im(2, IRT_I64));
  B(e, IR_MUL, t2, c, Im(3, IRT_I64));
  B(e, IR_ADD, s1, a, R(t1));
  B(e, IR_ADD, s2, s1, R(t2));
  B(e, IR_ADD, s3, s2, R(pad));
  RET(e, s3);
  return done();
}

// Callee: long t_agg_many(S16 a, b, c, d, e) with weights 1..10 over the words
// in order. Five composites: the fifth needs the stack (NGRN is 8 by then).
static IrFunc *b_agg_many(Obj *fn) {
  IrType pt[5];
  Type *pa[5];
  for (int i = 0; i < 5; i++) {
    pt[i] = IRT_I64;
    pa[i] = TS16;
  }
  begin_agg(fn, true, IRT_I64, NULL, 5, pt, pa);
  int slot[5];
  IrBlock *e = nb();
  for (int i = 0; i < 5; i++) {
    slot[i] = ir_new_slot(NF, 16, 8, NULL);
    PA(e, i, TS16, slot[i]);
  }
  int acc = nv(IRT_I64);
  K(e, acc, 0);
  int w = 1;
  for (int i = 0; i < 5; i++)
    for (int j = 0; j < 2; j++, w++) {
      int v = nv(IRT_I64), m = nv(IRT_I64), n = nv(IRT_I64);
      LOAD(e, v, AS(slot[i], 8 * j), 8, true);
      B(e, IR_MUL, m, v, Im(w, IRT_I64));
      B(e, IR_ADD, n, acc, R(m));
      acc = n;
    }
  RET(e, acc);
  return done();
}

// Callee: double t_agg_h3d(H3D h, double k) = h.x + 2*h.y + 3*h.z + k
static IrFunc *b_agg_h3d(Obj *fn) {
  IrType pt[] = {IRT_I64, IRT_F64};
  Type *pa[] = {TH3D, NULL};
  begin_agg(fn, true, IRT_F64, NULL, 2, pt, pa);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int k = nv(IRT_F64), x = nv(IRT_F64), y = nv(IRT_F64), z = nv(IRT_F64);
  int c2 = nv(IRT_F64), c3 = nv(IRT_F64), t1 = nv(IRT_F64), t2 = nv(IRT_F64), s1 = nv(IRT_F64),
      s2 = nv(IRT_F64), res = nv(IRT_F64);
  PA(e, 0, TH3D, slot);
  P(e, k, 1);
  LOAD(e, x, AS(slot, 0), 8, false);
  LOAD(e, y, AS(slot, 8), 8, false);
  LOAD(e, z, AS(slot, 16), 8, false);
  KF(e, c2, 2.0);
  KF(e, c3, 3.0);
  B(e, IR_FMUL, t1, y, R(c2));
  B(e, IR_FMUL, t2, z, R(c3));
  B(e, IR_FADD, s1, x, R(t1));
  B(e, IR_FADD, s2, s1, R(t2));
  B(e, IR_FADD, res, s2, R(k));
  RET(e, res);
  return done();
}

// Callee: double t_agg_hfa_many(H3D a, H3D b, H3D c) = a.x + 2*b.y + 3*c.z.
// c does not fit in v0..v7 (6 + 3 members): it goes on the stack.
static IrFunc *b_agg_hfa_many(Obj *fn) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  Type *pa[] = {TH3D, TH3D, TH3D};
  begin_agg(fn, true, IRT_F64, NULL, 3, pt, pa);
  int s[3];
  IrBlock *e = nb();
  for (int i = 0; i < 3; i++) {
    s[i] = ir_new_slot(NF, 24, 8, NULL);
    PA(e, i, TH3D, s[i]);
  }
  int x = nv(IRT_F64), y = nv(IRT_F64), z = nv(IRT_F64), c2 = nv(IRT_F64), c3 = nv(IRT_F64),
      t1 = nv(IRT_F64), t2 = nv(IRT_F64), s1 = nv(IRT_F64), res = nv(IRT_F64);
  LOAD(e, x, AS(s[0], 0), 8, false);
  LOAD(e, y, AS(s[1], 8), 8, false);
  LOAD(e, z, AS(s[2], 16), 8, false);
  KF(e, c2, 2.0);
  KF(e, c3, 3.0);
  B(e, IR_FMUL, t1, y, R(c2));
  B(e, IR_FMUL, t2, z, R(c3));
  B(e, IR_FADD, s1, x, R(t1));
  B(e, IR_FADD, res, s1, R(t2));
  RET(e, res);
  return done();
}

// Returns: H2F t_ret_h2f(float a, float b) = {a, b}; H3D t_ret_h3d(a, b, c) =
// {a, b, c}; MIX t_ret_mix(double d, long l) = {d, l}; S24 t_ret_s24(long a) =
// {a, a+1, a+2}. Each stores into a local slot and returns its address.
static IrFunc *b_ret_h2f(Obj *fn) {
  IrType pt[] = {IRT_F32, IRT_F32};
  begin_agg(fn, false, IRT_I64, TH2F, 2, pt, NULL);
  int slot = ir_new_slot(NF, 8, 4, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_F32), b = nv(IRT_F32), addr = nv(IRT_I64);
  P(e, a, 0);
  P(e, b, 1);
  STORE(e, a, AS(slot, 0), 4);
  STORE(e, b, AS(slot, 4), 4);
  ADDR(e, addr, AS(slot, 0));
  RETA(e, addr, TH2F);
  return done();
}

static IrFunc *b_ret_h3d(Obj *fn) {
  IrType pt[] = {IRT_F64, IRT_F64, IRT_F64};
  begin_agg(fn, false, IRT_I64, TH3D, 3, pt, NULL);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_F64), b = nv(IRT_F64), c = nv(IRT_F64), addr = nv(IRT_I64);
  P(e, a, 0);
  P(e, b, 1);
  P(e, c, 2);
  STORE(e, a, AS(slot, 0), 8);
  STORE(e, b, AS(slot, 8), 8);
  STORE(e, c, AS(slot, 16), 8);
  ADDR(e, addr, AS(slot, 0));
  RETA(e, addr, TH3D);
  return done();
}

static IrFunc *b_ret_mix(Obj *fn) {
  IrType pt[] = {IRT_F64, IRT_I64};
  begin_agg(fn, false, IRT_I64, TMIX, 2, pt, NULL);
  int slot = ir_new_slot(NF, 16, 8, NULL);
  IrBlock *e = nb();
  int d = nv(IRT_F64), l = nv(IRT_I64), addr = nv(IRT_I64);
  P(e, d, 0);
  P(e, l, 1);
  STORE(e, d, AS(slot, 0), 8);
  STORE(e, l, AS(slot, 8), 8);
  ADDR(e, addr, AS(slot, 0));
  RETA(e, addr, TMIX);
  return done();
}

static IrFunc *b_ret_s24(Obj *fn) {
  IrType pt[] = {IRT_I64};
  begin_agg(fn, false, IRT_I64, TS24, 1, pt, NULL);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_I64), b = nv(IRT_I64), c = nv(IRT_I64), addr = nv(IRT_I64);
  P(e, a, 0);
  B(e, IR_ADD, b, a, Im(1, IRT_I64));
  B(e, IR_ADD, c, a, Im(2, IRT_I64));
  STORE(e, a, AS(slot, 0), 8);
  STORE(e, b, AS(slot, 8), 8);
  STORE(e, c, AS(slot, 16), 8);
  ADDR(e, addr, AS(slot, 0));
  RETA(e, addr, TS24);
  return done();
}

// Callers. Each builds its aggregate arguments in local slots (or receives the
// result in one) and calls an ext_* function the driver defines.
static IrFunc *b_call_s12(Obj *fn, Obj *ext) {
  IrType pt[] = {IRT_I32, IRT_I32, IRT_I32, IRT_I32};
  begin(fn, true, IRT_I32, 4, pt);
  int slot = ir_new_slot(NF, 12, 4, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_I32), b = nv(IRT_I32), c = nv(IRT_I32), k = nv(IRT_I32), addr = nv(IRT_I64), res = nv(IRT_I32);
  P(e, a, 0);
  P(e, b, 1);
  P(e, c, 2);
  P(e, k, 3);
  STORE(e, a, AS(slot, 0), 4);
  STORE(e, b, AS(slot, 4), 4);
  STORE(e, c, AS(slot, 8), 4);
  ADDR(e, addr, AS(slot, 0));
  IrOperand args[] = {AGG(addr, TS12), R(k)};
  CALL(e, ext, -1, res, args, 2, 2, false);
  RET(e, res);
  return done();
}

// long t_call_s24(long a) = ext_agg_s24(a, {a, a+1, a+2})
static IrFunc *b_call_s24(Obj *fn, Obj *ext) {
  IrType pt[] = {IRT_I64};
  begin(fn, true, IRT_I64, 1, pt);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_I64), b = nv(IRT_I64), c = nv(IRT_I64), addr = nv(IRT_I64), res = nv(IRT_I64);
  P(e, a, 0);
  B(e, IR_ADD, b, a, Im(1, IRT_I64));
  B(e, IR_ADD, c, a, Im(2, IRT_I64));
  STORE(e, a, AS(slot, 0), 8);
  STORE(e, b, AS(slot, 8), 8);
  STORE(e, c, AS(slot, 16), 8);
  ADDR(e, addr, AS(slot, 0));
  IrOperand args[] = {R(a), AGG(addr, TS24)};
  CALL(e, ext, -1, res, args, 2, 2, false);
  RET(e, res);
  return done();
}

// long t_call_many(long a0..a9): five S16 arguments {a0,a1}..{a8,a9}.
static IrFunc *b_call_many(Obj *fn, Obj *ext) {
  IrType pt[10];
  for (int i = 0; i < 10; i++)
    pt[i] = IRT_I64;
  begin(fn, true, IRT_I64, 10, pt);
  IrBlock *e = nb();
  int a[10];
  for (int i = 0; i < 10; i++) {
    a[i] = nv(IRT_I64);
    P(e, a[i], i);
  }
  IrOperand args[5];
  for (int i = 0; i < 5; i++) {
    int slot = ir_new_slot(NF, 16, 8, NULL);
    int addr = nv(IRT_I64);
    STORE(e, a[2 * i], AS(slot, 0), 8);
    STORE(e, a[2 * i + 1], AS(slot, 8), 8);
    ADDR(e, addr, AS(slot, 0));
    args[i] = AGG(addr, TS16);
  }
  int res = nv(IRT_I64);
  CALL(e, ext, -1, res, args, 5, 5, false);
  RET(e, res);
  return done();
}

// double t_call_hfa(double a0..a8): three H3D arguments.
static IrFunc *b_call_hfa(Obj *fn, Obj *ext) {
  IrType pt[9];
  for (int i = 0; i < 9; i++)
    pt[i] = IRT_F64;
  begin(fn, true, IRT_F64, 9, pt);
  IrBlock *e = nb();
  int a[9];
  for (int i = 0; i < 9; i++) {
    a[i] = nv(IRT_F64);
    P(e, a[i], i);
  }
  IrOperand args[3];
  for (int i = 0; i < 3; i++) {
    int slot = ir_new_slot(NF, 24, 8, NULL);
    int addr = nv(IRT_I64);
    for (int j = 0; j < 3; j++)
      STORE(e, a[3 * i + j], AS(slot, 8 * j), 8);
    ADDR(e, addr, AS(slot, 0));
    args[i] = AGG(addr, TH3D);
  }
  int res = nv(IRT_F64);
  CALL(e, ext, -1, res, args, 3, 3, false);
  RET(e, res);
  return done();
}

// float t_call_ret_h2f(float a, float b) = x + y of ext_mk_h2f(a, b).
static IrFunc *b_call_ret_h2f(Obj *fn, Obj *ext) {
  IrType pt[] = {IRT_F32, IRT_F32};
  begin(fn, true, IRT_F32, 2, pt);
  int slot = ir_new_slot(NF, 8, 4, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_F32), b = nv(IRT_F32), addr = nv(IRT_I64), x = nv(IRT_F32), y = nv(IRT_F32), s = nv(IRT_F32);
  P(e, a, 0);
  P(e, b, 1);
  ADDR(e, addr, AS(slot, 0));
  IrOperand args[] = {R(a), R(b)};
  ACALL(e, ext, addr, TH2F, args, 2);
  LOAD(e, x, AS(slot, 0), 4, false);
  LOAD(e, y, AS(slot, 4), 4, false);
  B(e, IR_FADD, s, x, R(y));
  RET(e, s);
  return done();
}

// long t_call_ret_s16(long a, long b) = x + y of ext_mk_s16(a, b).
static IrFunc *b_call_ret_s16(Obj *fn, Obj *ext) {
  IrType pt[] = {IRT_I64, IRT_I64};
  begin(fn, true, IRT_I64, 2, pt);
  int slot = ir_new_slot(NF, 16, 8, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_I64), b = nv(IRT_I64), addr = nv(IRT_I64), x = nv(IRT_I64), y = nv(IRT_I64), s = nv(IRT_I64);
  P(e, a, 0);
  P(e, b, 1);
  ADDR(e, addr, AS(slot, 0));
  IrOperand args[] = {R(a), R(b)};
  ACALL(e, ext, addr, TS16, args, 2);
  LOAD(e, x, AS(slot, 0), 8, true);
  LOAD(e, y, AS(slot, 8), 8, true);
  B(e, IR_ADD, s, x, R(y));
  RET(e, s);
  return done();
}

// long t_call_ret_s24(long a): x + y + z of ext_mk_s24(a) (returned in memory).
static IrFunc *b_call_ret_s24(Obj *fn, Obj *ext) {
  IrType pt[] = {IRT_I64};
  begin(fn, true, IRT_I64, 1, pt);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_I64), addr = nv(IRT_I64), x = nv(IRT_I64), y = nv(IRT_I64), z = nv(IRT_I64),
      s1 = nv(IRT_I64), s = nv(IRT_I64);
  P(e, a, 0);
  ADDR(e, addr, AS(slot, 0));
  IrOperand args[] = {R(a)};
  ACALL(e, ext, addr, TS24, args, 1);
  LOAD(e, x, AS(slot, 0), 8, true);
  LOAD(e, y, AS(slot, 8), 8, true);
  LOAD(e, z, AS(slot, 16), 8, true);
  B(e, IR_ADD, s1, x, R(y));
  B(e, IR_ADD, s, s1, R(z));
  RET(e, s);
  return done();
}

// double t_call_ret_h3d(double a) = x + y + z of ext_mk_h3d(a).
static IrFunc *b_call_ret_h3d(Obj *fn, Obj *ext) {
  IrType pt[] = {IRT_F64};
  begin(fn, true, IRT_F64, 1, pt);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_F64), addr = nv(IRT_I64), x = nv(IRT_F64), y = nv(IRT_F64), z = nv(IRT_F64),
      s1 = nv(IRT_F64), s = nv(IRT_F64);
  P(e, a, 0);
  ADDR(e, addr, AS(slot, 0));
  IrOperand args[] = {R(a)};
  ACALL(e, ext, addr, TH3D, args, 1);
  LOAD(e, x, AS(slot, 0), 8, false);
  LOAD(e, y, AS(slot, 8), 8, false);
  LOAD(e, z, AS(slot, 16), 8, false);
  B(e, IR_FADD, s1, x, R(y));
  B(e, IR_FADD, s, s1, R(z));
  RET(e, s);
  return done();
}

// long t_call_ret_mix(double d, long l): the long member of ext_mk_mix(d, l).
static IrFunc *b_call_ret_mix(Obj *fn, Obj *ext) {
  IrType pt[] = {IRT_F64, IRT_I64};
  begin(fn, true, IRT_I64, 2, pt);
  int slot = ir_new_slot(NF, 16, 8, NULL);
  IrBlock *e = nb();
  int d = nv(IRT_F64), l = nv(IRT_I64), addr = nv(IRT_I64), r = nv(IRT_I64);
  P(e, d, 0);
  P(e, l, 1);
  ADDR(e, addr, AS(slot, 0));
  IrOperand args[] = {R(d), R(l)};
  ACALL(e, ext, addr, TMIX, args, 2);
  LOAD(e, r, AS(slot, 8), 8, true);
  RET(e, r);
  return done();
}

// long t_agg_stack_s24(long a0..a7, S24 s) = a7 + s.a + 2*s.b + 3*s.c: the
// S24 is by reference and the pointer goes on the stack (x0..x7 are full).
static IrFunc *b_agg_stack_s24(Obj *fn) {
  IrType pt[9];
  Type *pa[9] = {0};
  for (int i = 0; i < 8; i++)
    pt[i] = IRT_I64;
  pt[8] = IRT_I64;
  pa[8] = TS24;
  begin_agg(fn, true, IRT_I64, NULL, 9, pt, pa);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int a[8];
  for (int i = 0; i < 8; i++) {
    a[i] = nv(IRT_I64);
    P(e, a[i], i);
  }
  PA(e, 8, TS24, slot);
  int x = nv(IRT_I64), y = nv(IRT_I64), z = nv(IRT_I64), t1 = nv(IRT_I64), t2 = nv(IRT_I64),
      s1 = nv(IRT_I64), s2 = nv(IRT_I64), s3 = nv(IRT_I64);
  LOAD(e, x, AS(slot, 0), 8, true);
  LOAD(e, y, AS(slot, 8), 8, true);
  LOAD(e, z, AS(slot, 16), 8, true);
  B(e, IR_MUL, t1, y, Im(2, IRT_I64));
  B(e, IR_MUL, t2, z, Im(3, IRT_I64));
  B(e, IR_ADD, s1, a[7], R(x));
  B(e, IR_ADD, s2, s1, R(t1));
  B(e, IR_ADD, s3, s2, R(t2));
  RET(e, s3);
  return done();
}

// long t_agg_call_stack_s24(long a) = ext_agg_stack_s24(1..8, {a, a+1, a+2})
static IrFunc *b_agg_call_stack_s24(Obj *fn, Obj *ext) {
  IrType pt[] = {IRT_I64};
  begin(fn, true, IRT_I64, 1, pt);
  int slot = ir_new_slot(NF, 24, 8, NULL);
  IrBlock *e = nb();
  int a = nv(IRT_I64), b = nv(IRT_I64), c = nv(IRT_I64), addr = nv(IRT_I64), res = nv(IRT_I64);
  P(e, a, 0);
  B(e, IR_ADD, b, a, Im(1, IRT_I64));
  B(e, IR_ADD, c, a, Im(2, IRT_I64));
  STORE(e, a, AS(slot, 0), 8);
  STORE(e, b, AS(slot, 8), 8);
  STORE(e, c, AS(slot, 16), 8);
  ADDR(e, addr, AS(slot, 0));
  IrOperand args[9];
  for (int i = 0; i < 8; i++) {
    int v = nv(IRT_I64);
    K(e, v, i + 1);
    args[i] = R(v);
  }
  args[8] = AGG(addr, TS24);
  CALL(e, ext, -1, res, args, 9, 9, false);
  RET(e, res);
  return done();
}

// Creates the aggregate test functions and emits them into out.
static void emit_aggregate_tests(ObjFile *out) {
  make_agg_types();
  Obj *x_s12 = mkfn("ext_agg_s12", false, false), *x_s24 = mkfn("ext_agg_s24", false, false),
      *x_many = mkfn("ext_agg_many", false, false), *x_hfa = mkfn("ext_agg_hfa_many", false, false),
      *x_h2f = mkfn("ext_mk_h2f", false, false), *x_s16 = mkfn("ext_mk_s16", false, false),
      *x_mk24 = mkfn("ext_mk_s24", false, false), *x_h3d = mkfn("ext_mk_h3d", false, false),
      *x_mix = mkfn("ext_mk_mix", false, false);
  emit(out, b_agg_s12(mkfn("t_agg_s12", true, false)), false);
  emit(out, b_agg_s24(mkfn("t_agg_s24", true, false)), false);
  emit(out, b_agg_many(mkfn("t_agg_many", true, false)), false);
  emit(out, b_agg_h3d(mkfn("t_agg_h3d", true, false)), false);
  emit(out, b_agg_hfa_many(mkfn("t_agg_hfa_many", true, false)), false);
  emit(out, b_ret_h2f(mkfn("t_ret_h2f", true, false)), false);
  emit(out, b_ret_h3d(mkfn("t_ret_h3d", true, false)), false);
  emit(out, b_ret_mix(mkfn("t_ret_mix", true, false)), false);
  emit(out, b_ret_s24(mkfn("t_ret_s24", true, false)), false);
  emit(out, b_call_s12(mkfn("t_agg_call_s12", true, false), x_s12), false);
  emit(out, b_call_s24(mkfn("t_agg_call_s24", true, false), x_s24), false);
  emit(out, b_call_many(mkfn("t_agg_call_many", true, false), x_many), false);
  emit(out, b_call_hfa(mkfn("t_agg_call_hfa", true, false), x_hfa), false);
  emit(out, b_call_ret_h2f(mkfn("t_agg_call_ret_h2f", true, false), x_h2f), false);
  emit(out, b_call_ret_s16(mkfn("t_agg_call_ret_s16", true, false), x_s16), false);
  emit(out, b_call_ret_s24(mkfn("t_agg_call_ret_s24", true, false), x_mk24), false);
  emit(out, b_call_ret_h3d(mkfn("t_agg_call_ret_h3d", true, false), x_h3d), false);
  emit(out, b_call_ret_mix(mkfn("t_agg_call_ret_mix", true, false), x_mix), false);
  emit(out, b_agg_stack_s24(mkfn("t_agg_stack_s24", true, false)), false);
  emit(out, b_agg_call_stack_s24(mkfn("t_agg_call_stack_s24", true, false), mkfn("ext_agg_stack_s24", false, false)), false);
}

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

// --- Vectors (IRT_V128, IR_V*) ----------------------------------------------
//
// Every function takes (char *a, char *b, char *out) as I64 pointers (or, for
// the indexed memory form, b is the index). "_r" versions let the register
// allocator choose; "_s" versions put every vreg (pointers and V128 values
// too) in its own spill slot, with the manual location mode (NO_RA), so the
// spilled paths of every vector instruction and of its address forms run.

// A vreg of type t. With spill set it lives in a spill slot of its own: 16
// bytes (aligned to 16) for a V128, 8 bytes for a scalar.
static int sv(IrType t, bool spill) {
  int v = nv(t);
  if (spill) {
    int sz = irt_is_vec(t) ? 16 : 8;
    setloc(v, IRL_SPILL, ir_new_slot(NF, sz, sz, NULL));
  }
  return v;
}

static void VLD(IrBlock *b, int dst, IrAddr ad, IrType lane) {
  IrInst *in = ins(b, IR_VLOAD, IRT_V128, dst);
  in->addr = ad;
  in->lane = lane;
  in->mem_size = 16;
}

static void VST(IrBlock *b, int a, IrAddr ad, IrType lane) {
  IrInst *in = ins(b, IR_VSTORE, IRT_V128, -1);
  in->a = R(a);
  in->addr = ad;
  in->lane = lane;
  in->mem_size = 16;
}

static void VSPL(IrBlock *b, int dst, IrOperand src, IrType lane) {
  IrInst *in = ins(b, IR_VSPLAT, IRT_V128, dst);
  in->a = src;
  in->lane = lane;
}

// dst = a <vop> bo (bo: a V128 vreg, or an immediate count for shifts).
static void VOP(IrBlock *b, IrOp vop, IrType lane, int dst, int a, IrOperand bo) {
  IrInst *in = ins(b, IR_VBIN, IRT_V128, dst);
  in->vop = vop;
  in->lane = lane;
  in->a = R(a);
  in->b = bo;
}

static void VEX(IrBlock *b, int dst, int a, IrType lane, int k) {
  IrInst *in = ins(b, IR_VEXTRACT, lane, dst);
  in->a = R(a);
  in->lane = lane;
  in->imm = k;
}

static const char *lane_name(IrType t) {
  return t == IRT_I32 ? "i32" : t == IRT_I64 ? "i64" : t == IRT_F32 ? "f32" : "f64";
}

// Name part for an offset: "16", "n16" (negative).
static void off_tag(char *buf, size_t n, int64_t off) {
  if (off < 0)
    snprintf(buf, n, "n%lld", (long long)-off);
  else
    snprintf(buf, n, "%lld", (long long)off);
}

static IrFunc *b_vbin(Obj *fn, IrType lane, IrOp vop, bool shift, int64_t cnt, bool spill) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  begin(fn, false, IRT_I64, 3, pt);
  IrBlock *e = nb();
  int pa = sv(IRT_I64, spill), pb = sv(IRT_I64, spill), po = sv(IRT_I64, spill);
  int va = sv(IRT_V128, spill), vb = sv(IRT_V128, spill), vd = sv(IRT_V128, spill);
  P(e, pa, 0);
  P(e, pb, 1);
  P(e, po, 2);
  VLD(e, va, AV(pa, 0), lane);
  if (shift) {
    VOP(e, vop, lane, vd, va, Im(cnt, IRT_I64));
  } else {
    VLD(e, vb, AV(pb, 0), lane);
    VOP(e, vop, lane, vd, va, R(vb));
  }
  VST(e, vd, AV(po, 0), lane);
  RET(e, -1);
  return done();
}

// Splat of a loaded scalar (imm == false) or of an integer immediate.
static IrFunc *b_vsplat(Obj *fn, IrType lane, bool imm, int64_t v, bool spill) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  begin(fn, false, IRT_I64, 3, pt);
  IrBlock *e = nb();
  int pa = sv(IRT_I64, spill), pb = sv(IRT_I64, spill), po = sv(IRT_I64, spill);
  int vd = sv(IRT_V128, spill);
  P(e, pa, 0);
  P(e, pb, 1);
  P(e, po, 2);
  if (imm) {
    VSPL(e, vd, Im(v, lane), lane);
  } else {
    int x = sv(lane, spill);
    LOAD(e, x, AV(pa, 0), irt_size(lane), false);
    VSPL(e, vd, R(x), lane);
  }
  VST(e, vd, AV(po, 0), lane);
  RET(e, -1);
  return done();
}

// Lane k of a loaded vector, stored as a scalar of the lane type.
static IrFunc *b_vextract(Obj *fn, IrType lane, int k, bool spill) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  begin(fn, false, IRT_I64, 3, pt);
  IrBlock *e = nb();
  int pa = sv(IRT_I64, spill), pb = sv(IRT_I64, spill), po = sv(IRT_I64, spill);
  int va = sv(IRT_V128, spill), x = sv(lane, spill);
  P(e, pa, 0);
  P(e, pb, 1);
  P(e, po, 2);
  VLD(e, va, AV(pa, 0), lane);
  VEX(e, x, va, lane, k);
  STORE(e, x, AV(po, 0), irt_size(lane));
  RET(e, -1);
  return done();
}

// Memory forms. kind 'v': vreg base + off; 's': a slot at off (written and
// read back); 'g': a global (GOT); 'x': base + off + index * scale, the index
// in b. The loaded vector is stored to out.
static IrFunc *b_vmem(Obj *fn, char kind, int64_t off, int scale, bool spill) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  begin(fn, false, IRT_I64, 3, pt);
  IrBlock *e = nb();
  int pa = sv(IRT_I64, spill), pb = sv(IRT_I64, spill), po = sv(IRT_I64, spill);
  int va = sv(IRT_V128, spill), vb = sv(IRT_V128, spill);
  P(e, pa, 0);
  P(e, pb, 1);
  P(e, po, 2);
  switch (kind) {
  case 'v':
    VLD(e, va, AV(pa, off), IRT_I32);
    break;
  case 's': {
    int slot = ir_new_slot(NF, 64, 16, NULL);
    VLD(e, va, AV(pa, 0), IRT_I32);
    VST(e, va, AS(slot, off), IRT_I32);
    VLD(e, vb, AS(slot, off), IRT_I32);
    va = vb;
    break;
  }
  case 'g':
    VLD(e, va, AG(X_vtab, off), IRT_I32);
    break;
  default:  // 'x': the index is the b parameter
    VLD(e, va, AIX(AV(pa, off), pb, scale), IRT_I32);
    break;
  }
  VST(e, va, AV(po, 0), IRT_I32);
  RET(e, -1);
  return done();
}

// A V128 live across a call (spilled by the register allocator when _r, by
// hand when _s); the call result is stored at out + 16.
static IrFunc *b_vcall(Obj *fn, bool spill) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  begin(fn, false, IRT_I64, 3, pt);
  IrBlock *e = nb();
  int pa = sv(IRT_I64, spill), pb = sv(IRT_I64, spill), po = sv(IRT_I64, spill);
  int va = sv(IRT_V128, spill), r = sv(IRT_I64, spill);
  P(e, pa, 0);
  P(e, pb, 1);
  P(e, po, 2);
  VLD(e, va, AV(pa, 0), IRT_I32);
  IrOperand args[] = {Im(7, IRT_I64)};
  CALL(e, X_id, -1, r, args, 1, 1, false);
  VST(e, va, AV(po, 0), IRT_I32);
  STORE(e, r, AV(po, 16), 8);
  RET(e, -1);
  return done();
}

// V128 move: out = a, through a copy vreg.
static IrFunc *b_vmov(Obj *fn, bool spill) {
  IrType pt[] = {IRT_I64, IRT_I64, IRT_I64};
  begin(fn, false, IRT_I64, 3, pt);
  IrBlock *e = nb();
  int pa = sv(IRT_I64, spill), pb = sv(IRT_I64, spill), po = sv(IRT_I64, spill);
  int va = sv(IRT_V128, spill), vb = sv(IRT_V128, spill);
  P(e, pa, 0);
  P(e, pb, 1);
  P(e, po, 2);
  VLD(e, va, AV(pa, 0), IRT_I64);
  U(e, IR_MOV, vb, va);
  VST(e, vb, AV(po, 0), IRT_I64);
  RET(e, -1);
  return done();
}

// Spec of the vector functions (names and parameters are shared with the
// driver's table, tests/unit/ir_arm64_driver.c). One row per function kind.
static const struct {
  IrType lane;
  IrOp op;
  const char *tag;
} VBIN_SPEC[] = {
    {IRT_I32, IR_ADD, "add"},   {IRT_I32, IR_SUB, "sub"},   {IRT_I32, IR_MUL, "mul"},
    {IRT_I32, IR_AND, "and"},   {IRT_I32, IR_OR, "or"},     {IRT_I32, IR_XOR, "xor"},
    {IRT_I64, IR_ADD, "add"},   {IRT_I64, IR_SUB, "sub"},   {IRT_I64, IR_AND, "and"},
    {IRT_I64, IR_OR, "or"},     {IRT_I64, IR_XOR, "xor"},   {IRT_F32, IR_FADD, "fadd"},
    {IRT_F32, IR_FSUB, "fsub"}, {IRT_F32, IR_FMUL, "fmul"}, {IRT_F32, IR_FDIV, "fdiv"},
    {IRT_F64, IR_FADD, "fadd"}, {IRT_F64, IR_FSUB, "fsub"}, {IRT_F64, IR_FMUL, "fmul"},
    {IRT_F64, IR_FDIV, "fdiv"},
};
static const int SHIFT_CNT_I32[] = {0, 1, 5, 16, 31};
static const int SHIFT_CNT_I64[] = {0, 1, 32, 63};
static const struct {
  IrOp op;
  const char *tag;
} SHIFT_SPEC[] = {{IR_SHL, "shl"}, {IR_SAR, "sar"}, {IR_SHR, "shr"}};
static const int64_t SPLAT_IMM_I32[] = {-2147483647 - 1, 0x7fffffff, -1};
static const int64_t SPLAT_IMM_I64[] = {-9223372036854775807LL - 1, -1, 0x123456789abcdefLL};
static const int MEM_V_OFF[] = {0, 3, 16, -16, 4104};
static const int MEM_S_OFF[] = {0, 1, 8, 16};
static const int MEM_G_OFF[] = {0, 3, 32};
static const struct {
  int off, scale;
} MEM_X_SPEC[] = {{0, 1}, {0, 2}, {0, 4}, {0, 8}, {8, 1}, {8, 8}};

static void emit_vector_tests(ObjFile *out) {
  char nm[96], ot[24];
  for (int sp = 0; sp < 2; sp++) {
    bool spill = sp == 1;
    char sfx = spill ? 's' : 'r';
    for (unsigned i = 0; i < sizeof VBIN_SPEC / sizeof VBIN_SPEC[0]; i++) {
      snprintf(nm, sizeof nm, "vb_%s_%s_%c", lane_name(VBIN_SPEC[i].lane), VBIN_SPEC[i].tag, sfx);
      emit(out, b_vbin(mkfn(strdup(nm), true, false), VBIN_SPEC[i].lane, VBIN_SPEC[i].op, false, 0,
                       spill),
           spill);
    }
    for (int l = 0; l < 2; l++) {
      IrType lane = l ? IRT_I64 : IRT_I32;
      const int *cnt = l ? SHIFT_CNT_I64 : SHIFT_CNT_I32;
      int ncnt = l ? (int)(sizeof SHIFT_CNT_I64 / sizeof SHIFT_CNT_I64[0])
                   : (int)(sizeof SHIFT_CNT_I32 / sizeof SHIFT_CNT_I32[0]);
      for (unsigned s = 0; s < sizeof SHIFT_SPEC / sizeof SHIFT_SPEC[0]; s++)
        for (int c = 0; c < ncnt; c++) {
          snprintf(nm, sizeof nm, "vs_%s_%s_%d_%c", lane_name(lane), SHIFT_SPEC[s].tag, cnt[c], sfx);
          emit(out, b_vbin(mkfn(strdup(nm), true, false), lane, SHIFT_SPEC[s].op, true, cnt[c], spill),
               spill);
        }
    }
    for (int r = 0; r < 4; r++) {
      IrType lane = r == 0 ? IRT_I32 : r == 1 ? IRT_I64 : r == 2 ? IRT_F32 : IRT_F64;
      snprintf(nm, sizeof nm, "vp_%s_reg_%c", lane_name(lane), sfx);
      emit(out, b_vsplat(mkfn(strdup(nm), true, false), lane, false, 0, spill), spill);
    }
    for (int i = 0; i < 3; i++) {
      snprintf(nm, sizeof nm, "vp_i32_imm%d_%c", i, sfx);
      emit(out, b_vsplat(mkfn(strdup(nm), true, false), IRT_I32, true, SPLAT_IMM_I32[i], spill), spill);
    }
    for (int i = 0; i < 3; i++) {
      snprintf(nm, sizeof nm, "vp_i64_imm%d_%c", i, sfx);
      emit(out, b_vsplat(mkfn(strdup(nm), true, false), IRT_I64, true, SPLAT_IMM_I64[i], spill), spill);
    }
    for (int k = 0; k < 4; k++) {
      snprintf(nm, sizeof nm, "ve_i32_%d_%c", k, sfx);
      emit(out, b_vextract(mkfn(strdup(nm), true, false), IRT_I32, k, spill), spill);
      snprintf(nm, sizeof nm, "ve_f32_%d_%c", k, sfx);
      emit(out, b_vextract(mkfn(strdup(nm), true, false), IRT_F32, k, spill), spill);
    }
    for (int k = 0; k < 2; k++) {
      snprintf(nm, sizeof nm, "ve_i64_%d_%c", k, sfx);
      emit(out, b_vextract(mkfn(strdup(nm), true, false), IRT_I64, k, spill), spill);
      snprintf(nm, sizeof nm, "ve_f64_%d_%c", k, sfx);
      emit(out, b_vextract(mkfn(strdup(nm), true, false), IRT_F64, k, spill), spill);
    }
    for (unsigned i = 0; i < sizeof MEM_V_OFF / sizeof MEM_V_OFF[0]; i++) {
      off_tag(ot, sizeof ot, MEM_V_OFF[i]);
      snprintf(nm, sizeof nm, "vm_v_%s_%c", ot, sfx);
      emit(out, b_vmem(mkfn(strdup(nm), true, false), 'v', MEM_V_OFF[i], 1, spill), spill);
    }
    for (unsigned i = 0; i < sizeof MEM_S_OFF / sizeof MEM_S_OFF[0]; i++) {
      off_tag(ot, sizeof ot, MEM_S_OFF[i]);
      snprintf(nm, sizeof nm, "vm_s_%s_%c", ot, sfx);
      emit(out, b_vmem(mkfn(strdup(nm), true, false), 's', MEM_S_OFF[i], 1, spill), spill);
    }
    for (unsigned i = 0; i < sizeof MEM_G_OFF / sizeof MEM_G_OFF[0]; i++) {
      off_tag(ot, sizeof ot, MEM_G_OFF[i]);
      snprintf(nm, sizeof nm, "vm_g_%s_%c", ot, sfx);
      emit(out, b_vmem(mkfn(strdup(nm), true, false), 'g', MEM_G_OFF[i], 1, spill), spill);
    }
    for (unsigned i = 0; i < sizeof MEM_X_SPEC / sizeof MEM_X_SPEC[0]; i++) {
      off_tag(ot, sizeof ot, MEM_X_SPEC[i].off);
      snprintf(nm, sizeof nm, "vm_x_%s_s%d_%c", ot, MEM_X_SPEC[i].scale, sfx);
      emit(out, b_vmem(mkfn(strdup(nm), true, false), 'x', MEM_X_SPEC[i].off, MEM_X_SPEC[i].scale,
                       spill),
           spill);
    }
    snprintf(nm, sizeof nm, "vc_%c", sfx);
    emit(out, b_vcall(mkfn(strdup(nm), true, false), spill), spill);
    snprintf(nm, sizeof nm, "vmv_%c", sfx);
    emit(out, b_vmov(mkfn(strdup(nm), true, false), spill), spill);
  }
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
  emit_aggregate_tests(out);
  X_tab = xcalloc(1, sizeof(Obj));
  X_tab->name = "ext_gtab";
  X_tab->ty = ty_long;
  emit_index_overflow_tests(out);
  X_vtab = xcalloc(1, sizeof(Obj));
  X_vtab->name = "ext_vtab";
  X_vtab->ty = ty_long;
  emit_vector_tests(out);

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
