// ir_vec.c - loop vectorizer for the optimizing backend (see ir.h).
//
// Part 1: innermost loops that are one block after loop rotation:
//
//   H:   ... cbr COND(ctr, n) -> B, E          (the loop test before the loop)
//   B:   body; ctr = ctr + 1; cbr COND(ctr, n) -> B, E
//
// The vectorizer adds blocks between H and B. Nothing of B's own meaning
// changes, so B stays the scalar loop and runs the remainder:
//
//   C1:  T = trip count (body executions from the current ctr), nv = T >> s
//        cbr nv != 0 -> C2, B
//   C2:  small = T < 2^40; runtime overlap tests between the regions of the
//        accesses (when needed); br (all ok) -> PRE, B
//   PRE: splats of invariants, reduction identities, cnt = nv; jmp VEC
//   VEC: the body on 16-byte vectors (IR_VLOAD / IR_VBIN / IR_VSTORE), every
//        induction variable advanced by L times its step, cnt -= 1;
//        cbr cnt != 0 -> VEC, EX
//   EX:  reductions combined into their scalar vregs (VEXTRACT + scalar op);
//        cbr COND(ctr, n) -> B, E                  (the header test again)
//
// H's true edge goes to C1 instead of B. Scalar vregs keep their names: the
// vector loop writes the induction variables and the reduction results, so
// B and EX continue with the right values (no phis, the IR is not SSA).
//
// Accepted: 4- or 8-byte elements of one size (I32/F32 with 4 lanes,
// I64/F64 with 2), loads and stores at base + index*scale + offset whose
// per-iteration advance is exactly the element size (base invariant or a
// pointer IV, index invariant or an IV with stride scale*step), integer
// add/sub/and/or/xor/mul(I32)/shifts-by-constant and fp add/sub/mul/div,
// moves, bit casts and constants in the body. A carried scalar is a
// reduction s = s op x (op add/and/or/xor for integers; fadd/fmul for fp
// only with opt_fast_math). Trip conditions: < <= (signed or unsigned) and
// !=, counter with step 1, bound invariant or constant.
//
// Runtime overlap checks (C2) decide between the vector loop and the scalar
// loop when two accesses may alias (one of their bases is a pointer value).
// Two accesses to the same base with the same address are safe (distance 0);
// the same base with another offset or index is refused outright.
//
// Refused (the loop is left alone): calls, division, narrow or mixed sizes,
// non-contiguous accesses, IV values used as data, temps live after the loop,
// carried non-reduction values, a trip count that is not a single entry edge.
//
// Not done yet: outer-loop vectorization (matmul's j loop).
//
// On at -O2 and above; ANDOC_IR_VEC=0 turns it off (for bisecting).
#include "ir.h"
#include <stdlib.h>
#include <string.h>

enum { CL_NONE, CL_IV, CL_CTR, CL_RED };

typedef struct {
  bool store;
  int pos;             // position in the loop block
  IrAddr addr;
  IrType type;         // value type
  int sz;              // element size
  int64_t adv;         // address advance per iteration (must be sz)
  int lo, hi;          // runtime region (C2 vregs), -1 when not computed
} Acc;

typedef struct {
  IrFunc *f;
  IrBlock *B, *H;
  int bi, term, nv;
  int ctr;                 // the counter vreg
  int *ndef, *fdef, *fuse, *nuse;  // per vreg, inside B (positions)
  bool *outuse;            // used in a block other than B
  int *cls;                // CL_*
  int64_t *step;           // IV step per iteration
  bool *skip;              // position of an IV update in B
  int *vmap;               // V128 vreg per scalar vreg (-1)
  int *vsp;                // V128 splat per invariant vreg (-1)
  IrOp *rop;               // reduction operation per vreg
  int *canon;              // IVs proved equal at every iteration: representative
  Acc *acc;
  int nacc;
  int sz;                  // element size of the data
  int lanes;               // 16 / sz
  int shift;               // log2(lanes)
  int log2sz;
  IrBlock *c1, *c2, *pre, *vec, *ex;
} Ctx;

static bool vec_gate(void) {
  static int state = -1;
  if (state < 0)
  {
    const char *e = getenv("ANDOC_IR_VEC");
    state = !(e && strcmp(e, "0") == 0);
  }
  return state == 1;
}

static IrType vt(Ctx *c, int v) { return c->f->vregs[v].type; }
static IrOperand reg(Ctx *c, int v) { return ir_vreg_op(c->f, v); }
static int newv(Ctx *c, IrType t) { return ir_new_vreg(c->f, t, NULL); }

static IrInst *put(IrBlock *b, IrOp op, IrType t, int dst) {
  IrInst *in = ir_append(b, op);
  in->type = t;
  if (dst >= 0) {
    in->has_dst = true;
    in->dst = dst;
  }
  return in;
}

// dst = a op bo (scalar, type t).
static void sbin(IrBlock *b, IrOp op, IrType t, int dst, IrOperand a, IrOperand bo) {
  IrInst *in = put(b, op, t, dst);
  in->a = a;
  in->b = bo;
}

// dst = sign/zero extension of the I32 vreg v to I64 (I64 vregs unchanged).
static int ext64(Ctx *c, IrBlock *b, int v, bool sgn) {
  if (vt(c, v) == IRT_I64)
    return v;
  int d = newv(c, IRT_I64);
  IrInst *in = put(b, sgn ? IR_SEXT : IR_ZEXT, IRT_I64, d);
  in->a = reg(c, v);
  in->from_type = IRT_I32;
  in->bits = 32;
  return d;
}

static void vsplat(IrBlock *b, int dst, IrType lane, IrOperand a) {
  IrInst *in = put(b, IR_VSPLAT, IRT_V128, dst);
  in->lane = lane;
  in->a = a;
}

static void vbin(IrBlock *b, int dst, IrType lane, IrOp vop, int a, IrOperand bo, IrFunc *f) {
  IrInst *in = put(b, IR_VBIN, IRT_V128, dst);
  in->lane = lane;
  in->vop = vop;
  in->a = ir_vreg_op(f, a);
  in->b = bo;
}

// Uses of an instruction; the buffer is reused between calls.
static int **ubuf;
static int ucap;
static int uses_of(IrInst *in, int ***out) {
  int n = ir_inst_uses(in, NULL, 0);
  if (n > ucap) {
    ucap = n + 8;
    ubuf = realloc(ubuf, sizeof(int *) * ucap);
  }
  ir_inst_uses(in, ubuf, n);
  *out = ubuf;
  return n;
}

// Operating width of the element: 4 or 8, else -1.
static int size_of_type(IrType t) {
  return (t == IRT_I32 || t == IRT_F32) ? 4 : (t == IRT_I64 || t == IRT_F64) ? 8 : -1;
}

static bool same_op(IrOperand *x, IrOperand *y) {
  if (x->kind != y->kind)
    return false;
  if (x->kind == IRO_VREG)
    return x->vreg == y->vreg;
  if (x->kind == IRO_IMM)
    return x->imm == y->imm;
  return true;
}

static int canon_of(Ctx *c, int v) { return c->canon[v]; }

static bool same_key(Ctx *c, IrAddr *x, IrAddr *y) {
  if (x->kind != y->kind || x->has_index != y->has_index || x->offset != y->offset)
    return false;
  if (x->kind == IRA_VREG && canon_of(c, x->vreg) != canon_of(c, y->vreg))
    return false;
  if (x->kind == IRA_SLOT && x->slot != y->slot)
    return false;
  if (x->kind == IRA_SYM && x->sym != y->sym)
    return false;
  if (x->has_index && (canon_of(c, x->index) != canon_of(c, y->index) || x->scale != y->scale))
    return false;
  return true;
}

// How two accesses relate: 0 never overlap, 1 the same address (distance 0),
// 2 may overlap (a runtime check), 3 same object at another address (refused).
static int alias_rel(Ctx *c, Acc *x, Acc *y) {
  IrAddr *a = &x->addr, *b = &y->addr;
  if (a->kind == IRA_VREG && b->kind == IRA_VREG && canon_of(c, a->vreg) == canon_of(c, b->vreg))
    return same_key(c, a, b) ? 1 : 3;
  if (a->kind == IRA_VREG || b->kind == IRA_VREG)
    return 2;
  if (a->kind == IRA_SLOT && b->kind == IRA_SLOT)
    return a->slot != b->slot ? 0 : same_key(c, a, b) ? 1 : 3;
  if (a->kind == IRA_SYM && b->kind == IRA_SYM) {
    if (a->sym != b->sym)
      return 0;
    return same_key(c, a, b) ? 1 : 3;
  }
  return 0;   // a slot and a symbol are different objects
}

// v has exactly one definition outside B, an I64 constant in the entry block;
// *val is that constant.
static bool entry_const(Ctx *c, int v, int64_t *val) {
  IrFunc *f = c->f;
  int n = 0;
  bool ok = false;
  for (int bb = 0; bb < f->nblocks; bb++) {
    if (bb == c->bi)
      continue;
    IrBlock *blk = f->blocks[bb];
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      if (!in->has_dst || in->dst != v)
        continue;
      n++;
      ok = bb == 0 && in->op == IR_CONST && in->type == IRT_I64;
      if (ok)
        *val = in->imm;
    }
  }
  return n == 1 && ok;
}

// Classifies the loop. Returns false when the loop is not vectorizable.
static bool analyze(Ctx *c) {
  IrFunc *f = c->f;
  IrBlock *B = c->B;
  int nv = c->nv, nb = f->nblocks;
  c->term = B->ninsts - 1;
  IrInst *term = &B->insts[c->term];

  // Per-vreg facts. Positions are indexes in B.
  for (int v = 0; v < nv; v++) {
    c->ndef[v] = c->nuse[v] = 0;
    c->fdef[v] = c->fuse[v] = -1;
    c->outuse[v] = false;
    c->cls[v] = CL_NONE;
    c->vmap[v] = c->vsp[v] = -1;
  }
  for (int bb = 0; bb < nb; bb++) {
    IrBlock *blk = f->blocks[bb];
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      int **ptrs;
      int n = uses_of(in, &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (bb != c->bi) {
          c->outuse[v] = true;
          continue;
        }
        c->nuse[v]++;
        if (c->fuse[v] < 0)
          c->fuse[v] = k;
      }
      if (bb == c->bi && in->has_dst) {
        c->ndef[in->dst]++;
        if (c->fdef[in->dst] < 0)
          c->fdef[in->dst] = k;
      }
    }
  }
  // The loop must be closed by its own terminator: the only use of B's
  // terminator operands is the test (counted in nuse above).
  if (term->a.kind != IRO_VREG)
    return false;
  c->ctr = term->a.vreg;
  IrType ct = vt(c, c->ctr);
  if (ct != IRT_I32 && ct != IRT_I64)
    return false;
  switch (term->cond) {
  case IRC_SLT: case IRC_SLE: case IRC_ULT: case IRC_ULE: case IRC_NE:
    break;
  default:
    return false;
  }
  if (term->b.kind == IRO_VREG) {
    if (c->ndef[term->b.vreg] != 0 || vt(c, term->b.vreg) != ct)
      return false;
  } else if (term->b.kind != IRO_IMM) {
    return false;
  }

  // The counter: one update, ctr = ctr + 1, before the test.
  int ctr = c->ctr;
  if (c->ndef[ctr] != 1)
    return false;
  int p = c->fdef[ctr];
  IrInst *u = &B->insts[p];
  if (p >= c->term || u->op != IR_ADD || u->type != ct || !u->has_dst || u->dst != ctr ||
      u->a.kind != IRO_VREG || u->a.vreg != ctr || u->b.kind != IRO_IMM || u->b.imm != 1)
    return false;
  c->cls[ctr] = CL_CTR;
  c->step[ctr] = 1;
  c->skip[p] = true;

  // Memory accesses and the data type.
  c->nacc = 0;
  c->sz = 0;
  int maxmem = -1;
  for (int k = 0; k < c->term; k++) {
    IrInst *in = &B->insts[k];
    if (in->op != IR_LOAD && in->op != IR_STORE)
      continue;
    if (in->is_volatile)
      return false;
    IrType t = in->type;
    int sz = size_of_type(t);
    if (sz < 0 || in->mem_size != sz)
      return false;
    if (c->sz == 0)
      c->sz = sz;
    if (sz != c->sz)
      return false;
    if (in->op == IR_STORE && in->a.kind != IRO_VREG)
      return false;
    Acc *x = &c->acc[c->nacc++];
    x->store = in->op == IR_STORE;
    x->pos = k;
    x->addr = in->addr;
    x->type = t;
    x->sz = sz;
    x->lo = x->hi = -1;
    if (k > maxmem)
      maxmem = k;
  }
  if (c->nacc == 0 || c->sz == 0)
    return false;
  c->lanes = 16 / c->sz;
  c->shift = c->sz == 4 ? 2 : 1;
  c->log2sz = c->sz == 4 ? 2 : 3;

  // Address bases and indexes: invariant, or an IV with a constant step
  // updated after every access.
  for (int a = 0; a < c->nacc; a++) {
    IrAddr *ad = &c->acc[a].addr;
    int vs[2];
    int nvs = 0;
    if (ad->kind == IRA_VREG)
      vs[nvs++] = ad->vreg;
    if (ad->has_index)
      vs[nvs++] = ad->index;
    for (int q = 0; q < nvs; q++) {
      int v = vs[q];
      if (c->ndef[v] == 0 || v == ctr)
        continue;
      if (c->cls[v] == CL_IV)
        continue;
      if (c->ndef[v] != 1)
        return false;
      int pu = c->fdef[v];
      IrInst *ui = &B->insts[pu];
      if (ui->op != IR_ADD || ui->type != IRT_I64 || !ui->has_dst || ui->dst != v ||
          ui->a.kind != IRO_VREG || ui->a.vreg != v || ui->b.kind != IRO_IMM)
        return false;
      c->cls[v] = CL_IV;
      c->step[v] = ui->b.imm;
      c->skip[pu] = true;
    }
  }
  // Every IV update after every memory access, so that all accesses see the
  // iteration's start value.
  for (int v = 0; v < nv; v++) {
    if (c->cls[v] != CL_IV && c->cls[v] != CL_CTR)
      continue;
    if (c->fdef[v] < 0)
      return false;
    bool addr_use = false;
    for (int a = 0; a < c->nacc; a++)
      if ((c->acc[a].addr.kind == IRA_VREG && c->acc[a].addr.vreg == v) ||
          (c->acc[a].addr.has_index && c->acc[a].addr.index == v))
        addr_use = true;
    if ((c->cls[v] == CL_IV || addr_use) && c->fdef[v] < maxmem)
      return false;
  }
  // The advance of each access must be exactly one element.
  for (int a = 0; a < c->nacc; a++) {
    IrAddr *ad = &c->acc[a].addr;
    int64_t adv = 0;
    if (ad->kind == IRA_VREG && (c->cls[ad->vreg] == CL_IV || c->cls[ad->vreg] == CL_CTR))
      adv += c->step[ad->vreg];
    if (ad->has_index && (c->cls[ad->index] == CL_IV || c->cls[ad->index] == CL_CTR))
      adv += (int64_t)ad->scale * c->step[ad->index];
    if (adv != c->sz)
      return false;
    c->acc[a].adv = adv;
  }

  // Two IVs with the same step and the same start (a constant in the entry
  // block, their only definitions outside B) hold equal values at every
  // iteration, so their accesses are the same address.
  for (int v = 0; v < nv; v++)
    c->canon[v] = v;
  for (int v = 0; v < nv; v++) {
    if (c->cls[v] != CL_IV)
      continue;
    int64_t sv;
    if (!entry_const(c, v, &sv))
      continue;
    for (int w = 0; w < v; w++) {
      if (c->cls[w] != CL_IV || c->canon[w] != w || c->step[w] != c->step[v])
        continue;
      int64_t sw;
      if (entry_const(c, w, &sw) && sw == sv) {
        c->canon[v] = w;
        break;
      }
    }
  }

  // Other body instructions: arithmetic and moves on the data type only.
  for (int k = 0; k < c->term; k++) {
    if (c->skip[k])
      continue;
    IrInst *in = &B->insts[k];
    switch (in->op) {
    case IR_LOAD: case IR_STORE:
      break;
    case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR:
    case IR_MUL: case IR_SHL: case IR_SAR: case IR_SHR:
      if (in->type != IRT_I32 && in->type != IRT_I64)
        return false;
      if (in->op == IR_MUL && in->type != IRT_I32)
        return false;
      if (in->op == IR_SHL || in->op == IR_SAR || in->op == IR_SHR) {
        if (in->b.kind != IRO_IMM || in->b.imm < 0 || in->b.imm >= size_of_type(in->type) * 8)
          return false;
      }
      if (size_of_type(in->type) != c->sz)
        return false;
      break;
    case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV:
      if (in->type != IRT_F32 && in->type != IRT_F64)
        return false;
      if (size_of_type(in->type) != c->sz)
        return false;
      break;
    case IR_MOV: case IR_CONST:
      if (size_of_type(in->type) != c->sz)
        return false;
      break;
    case IR_BITCAST:
      if (size_of_type(in->type) != c->sz || size_of_type(in->from_type) != c->sz)
        return false;
      break;
    default:
      return false;
    }
    if (in->op != IR_LOAD && in->op != IR_STORE && in->has_dst && c->cls[in->dst] != CL_NONE)
      return false;   // an IV assigned as data
  }

  // Carried scalars must be reductions; defined vregs used after the loop
  // must be IVs or reductions.
  for (int v = 0; v < nv; v++) {
    if (c->ndef[v] == 0 || c->cls[v] != CL_NONE)
      continue;
    if (c->fuse[v] >= 0 && c->fuse[v] <= c->fdef[v]) {
      // Reduction: exactly one use, at its own update, op v = v op x.
      if (c->ndef[v] != 1 || c->nuse[v] != 1)
        return false;
      IrInst *r = &B->insts[c->fdef[v]];
      IrType t = vt(c, v);
      if (!r->has_dst || r->dst != v || r->type != t)
        return false;
      bool a_is = r->a.kind == IRO_VREG && r->a.vreg == v;
      bool b_is = r->b.kind == IRO_VREG && r->b.vreg == v;
      if (a_is == b_is)
        return false;
      if (irt_is_fp(t)) {
        if (!opt_fast_math || (r->op != IR_FADD && r->op != IR_FMUL))
          return false;
      } else if (t == IRT_I32 || t == IRT_I64) {
        if (r->op != IR_ADD && r->op != IR_AND && r->op != IR_OR && r->op != IR_XOR)
          return false;
      } else {
        return false;
      }
      if (size_of_type(t) != c->sz)
        return false;
      IrOperand *x = a_is ? &r->b : &r->a;
      if (x->kind == IRO_VREG && c->cls[x->vreg] != CL_NONE)
        return false;
      c->cls[v] = CL_RED;
      c->rop[v] = r->op;
      continue;
    }
    if (c->outuse[v])
      return false;
  }
  return true;
}

// Reduction identity: 0 for add/or/xor, all ones for and, 0.0 for fadd and
// 1.0 for fmul.
static bool red_identity(IrOp op, int64_t *iv, double *fv) {
  *iv = 0;
  *fv = 0;
  switch (op) {
  case IR_ADD: case IR_OR: case IR_XOR: case IR_FADD:
    return true;
  case IR_AND:
    *iv = -1;
    return true;
  case IR_FMUL:
    *fv = 1.0;
    return true;
  default:
    return false;
  }
}

// The V128 vreg for operand o of an op on lanes of type `lane`, emitted into
// the vector loop (or a splat into PRE). -1 when it cannot be represented.
static int vop_of(Ctx *c, IrOperand *o, IrType lane, int k) {
  if (o->kind == IRO_IMM) {
    if (irt_is_fp(lane))
      return -1;
    int d = newv(c, IRT_V128);
    vsplat(c->pre, d, lane, ir_imm_op(o->imm, lane));
    return d;
  }
  if (o->kind != IRO_VREG)
    return -1;
  int v = o->vreg;
  if (c->cls[v] == CL_IV || c->cls[v] == CL_CTR)
    return -1;
  if (c->cls[v] == CL_RED)
    return c->vmap[v];
  if (c->ndef[v] == 0) {
    if (c->vsp[v] < 0) {
      int d = newv(c, IRT_V128);
      vsplat(c->pre, d, vt(c, v), reg(c, v));
      c->vsp[v] = d;
    }
    return c->vsp[v];
  }
  if (c->fdef[v] >= k || c->vmap[v] < 0)
    return -1;
  return c->vmap[v];
}

static int vdst(Ctx *c, int v) {
  if (c->vmap[v] < 0)
    c->vmap[v] = newv(c, IRT_V128);
  return c->vmap[v];
}

// Cost model (checked after translate): the vector body must fit in the
// registers, and SSE2 must not get the operations it emulates badly.
#define VEC_MAX_LIVE 10

// Live V128 values across the body. A value defined in PRE, or read in VEC
// before its first definition there (splats, reduction accumulators), is live
// through the whole loop. Any other value is live from its definition to its
// last use.
static bool vec_pressure_ok(Ctx *c) {
  IrBlock *vb = c->vec;
  int nv = c->f->nvregs;
  int *first = malloc(sizeof(int) * (nv + 1)), *last = malloc(sizeof(int) * (nv + 1));
  bool *whole = calloc(nv + 1, sizeof(bool));
  int *diff = calloc(vb->ninsts + 2, sizeof(int));
  for (int v = 0; v < nv; v++)
    first[v] = last[v] = -1;
  for (int k = 0; k < vb->ninsts; k++) {
    IrInst *in = &vb->insts[k];
    int **ptrs;
    int n = uses_of(in, &ptrs);
    for (int u = 0; u < n; u++) {
      int v = *ptrs[u];
      if (v < 0 || v >= nv || vt(c, v) != IRT_V128)
        continue;
      if (first[v] < 0)
        whole[v] = true;
      last[v] = k;
    }
    if (in->has_dst && in->dst < nv && vt(c, in->dst) == IRT_V128 && first[in->dst] < 0)
      first[in->dst] = k;
  }
  // Values used but never defined in VEC are live-in (PRE) and whole-loop too.
  int nwhole = 0, peak = 0;
  for (int v = 0; v < nv; v++) {
    if (vt(c, v) != IRT_V128)
      continue;
    if (whole[v] || (first[v] < 0 && last[v] >= 0)) {
      nwhole++;
      continue;
    }
    if (first[v] < 0)
      continue;
    int e = last[v] < first[v] ? first[v] : last[v];
    diff[first[v]]++;
    diff[e + 1]--;
  }
  int run = 0;
  for (int k = 0; k < vb->ninsts; k++) {
    run += diff[k];
    if (run > peak)
      peak = run;
  }
  free(first);
  free(last);
  free(whole);
  free(diff);
  return nwhole + peak <= VEC_MAX_LIVE;
}

// SSE2 has no 64-bit arithmetic shift right (emulated in about 6
// instructions), so such loops stay scalar on x86_64. The emulated I32
// multiply (about 9 instructions for 4 lanes) still beats scalar imul once
// the loads and stores are shared (measured: y[i] = x[i] * z[i] is 2x
// faster vectorized), so it is allowed.
static bool vec_cost_ok(Ctx *c) {
  if (!vec_pressure_ok(c))
    return false;
  if (target.arch != ARCH_X86_64)
    return true;
  for (int k = 0; k < c->vec->ninsts; k++) {
    IrInst *in = &c->vec->insts[k];
    if (in->op == IR_VBIN && in->vop == IR_SAR && in->lane == IRT_I64)
      return false;
  }
  return true;
}

// Emits the vector body into c->vec. false when some op cannot be translated.
static bool translate(Ctx *c) {
  IrFunc *f = c->f;
  IrBlock *B = c->B;
  for (int v = 0; v < f->nvregs && v < c->nv; v++) {
    if (c->cls[v] != CL_RED)
      continue;
    c->vmap[v] = newv(c, IRT_V128);
    int64_t iv;
    double fv;
    IrInst *r = NULL;
    for (int k = 0; k < c->term && !r; k++)
      if (!c->skip[k] && B->insts[k].has_dst && B->insts[k].dst == v)
        r = &B->insts[k];
    if (!r || !red_identity(r->op, &iv, &fv))
      return false;
    if (irt_is_fp(vt(c, v))) {
      int t = newv(c, vt(c, v));
      IrInst *cst = put(c->pre, IR_CONST, vt(c, v), t);
      cst->fimm = fv;
      vsplat(c->pre, c->vmap[v], vt(c, v), reg(c, t));
    } else {
      vsplat(c->pre, c->vmap[v], vt(c, v), ir_imm_op(iv, vt(c, v)));
    }
  }

  for (int k = 0; k < c->term; k++) {
    if (c->skip[k])
      continue;
    IrInst *in = &B->insts[k];
    switch (in->op) {
    case IR_LOAD: {
      IrInst *d = put(c->vec, IR_VLOAD, IRT_V128, vdst(c, in->dst));
      d->lane = in->type;
      d->addr = in->addr;
      break;
    }
    case IR_STORE: {
      int val = vop_of(c, &in->a, in->type, k);
      if (val < 0)
        return false;
      IrInst *d = put(c->vec, IR_VSTORE, IRT_V128, -1);
      d->lane = in->type;
      d->a = ir_vreg_op(f, val);
      d->addr = in->addr;
      break;
    }
    case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR:
    case IR_MUL: case IR_SHL: case IR_SAR: case IR_SHR:
    case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: {
      IrType lane = in->type;
      int a = vop_of(c, &in->a, lane, k);
      if (a < 0)
        return false;
      IrOperand bo;
      if (in->op == IR_SHL || in->op == IR_SAR || in->op == IR_SHR) {
        bo = in->b;
      } else {
        int b = vop_of(c, &in->b, lane, k);
        if (b < 0)
          return false;
        bo = ir_vreg_op(f, b);
      }
      vbin(c->vec, vdst(c, in->dst), lane, in->op, a, bo, f);
      break;
    }
    case IR_MOV: case IR_BITCAST: {
      int a = vop_of(c, &in->a, in->type, k);
      if (a < 0)
        return false;
      IrInst *d = put(c->vec, IR_MOV, IRT_V128, vdst(c, in->dst));
      d->a = ir_vreg_op(f, a);
      break;
    }
    case IR_CONST: {
      // A constant is the same every iteration: its splat goes to PRE.
      if (irt_is_fp(in->type)) {
        int t = newv(c, in->type);
        IrInst *cst = put(c->pre, IR_CONST, in->type, t);
        cst->fimm = in->fimm;
        vsplat(c->pre, vdst(c, in->dst), in->type, reg(c, t));
      } else {
        vsplat(c->pre, vdst(c, in->dst), in->type, ir_imm_op(in->imm, in->type));
      }
      break;
    }
    default:
      return false;
    }
  }

  // Induction variables advance by L times their step; cnt counts vector
  // iterations down.
  for (int v = 0; v < c->nv; v++) {
    if (c->cls[v] != CL_IV && c->cls[v] != CL_CTR)
      continue;
    IrInst *u = put(c->vec, IR_ADD, vt(c, v), v);
    u->a = reg(c, v);
    u->b = ir_imm_op(c->step[v] * c->lanes, vt(c, v));
  }
  return true;
}

static void cmp_into(IrBlock *b, IrCond cond, IrType t, int dst, IrOperand a, IrOperand bo) {
  IrInst *in = put(b, IR_CMP, t, dst);
  in->cond = cond;
  in->a = a;
  in->b = bo;
}

// Drops the blocks appended since nb_old (after a failed build).
static void rollback(IrFunc *f, int nb_old) {
  for (int i = nb_old; i < f->nblocks; i++) {
    free(f->blocks[i]->insts);
    free(f->blocks[i]);
    f->blocks[i] = NULL;
  }
  f->nblocks = nb_old;
}

// Emits the reduction combine into EX.
static void combine_reductions(Ctx *c) {
  for (int v = 0; v < c->nv; v++) {
    if (c->cls[v] != CL_RED)
      continue;
    IrType t = vt(c, v);
    for (int j = 0; j < c->lanes; j++) {
      int e = newv(c, t);
      IrInst *x = put(c->ex, IR_VEXTRACT, t, e);
      x->lane = t;
      x->imm = j;
      x->a = reg(c, c->vmap[v]);
      sbin(c->ex, c->rop[v], t, v, reg(c, v), reg(c, e));
    }
  }
}

// Builds C1, C2, PRE, VEC and EX (see the file comment). false when the
// vector form cannot be built; the caller then rolls the blocks back.
static bool build(Ctx *c) {
  IrFunc *f = c->f;
  IrBlock *B = c->B;
  IrInst *term = &B->insts[c->term];
  IrType ct = vt(c, c->ctr);
  bool inc = term->cond == IRC_SLE || term->cond == IRC_ULE;
  bool sgn = term->cond == IRC_SLT || term->cond == IRC_SLE;
  bool ne = term->cond == IRC_NE;

  // Runtime alias pairs (only when a store is involved).
  int maxp = c->nacc * c->nacc + 1;
  int *pa = malloc(sizeof(int) * maxp), *pb = malloc(sizeof(int) * maxp);
  int npairs = 0;
  bool refused = false;
  for (int x = 0; x < c->nacc && !refused; x++)
    for (int y = x + 1; y < c->nacc; y++) {
      if (!c->acc[x].store && !c->acc[y].store)
        continue;
      int r = alias_rel(c, &c->acc[x], &c->acc[y]);
      if (r == 3) {
        refused = true;
        break;
      }
      if (r == 2) {
        pa[npairs] = x;
        pb[npairs] = y;
        npairs++;
      }
    }
  if (refused) {
    free(pa);
    free(pb);
    return false;
  }

  c->c1 = ir_new_block(f);
  c->c2 = ir_new_block(f);
  c->pre = ir_new_block(f);
  c->vec = ir_new_block(f);
  c->ex = ir_new_block(f);

  // C1: T = body executions starting at ctr; nv = T >> shift.
  int e0 = ext64(c, c->c1, c->ctr, sgn);
  int T = newv(c, IRT_I64);
  if (term->b.kind == IRO_VREG) {
    int en = ext64(c, c->c1, term->b.vreg, sgn);
    sbin(c->c1, IR_SUB, IRT_I64, T, reg(c, en), reg(c, e0));
  } else {
    int64_t nimm = term->b.imm;
    if (ct == IRT_I32)
      nimm = sgn ? (int64_t)(int32_t)nimm : (int64_t)(uint32_t)nimm;
    int ng = newv(c, IRT_I64);
    IrInst *neg = put(c->c1, IR_NEG, IRT_I64, ng);
    neg->a = reg(c, e0);
    sbin(c->c1, IR_ADD, IRT_I64, T, reg(c, ng), ir_imm_op(nimm, IRT_I64));
  }
  if (ne && ct == IRT_I32) {
    // (n - ctr) mod 2^32: the count of a != loop on 32-bit values
    int T2 = newv(c, IRT_I64);
    sbin(c->c1, IR_AND, IRT_I64, T2, reg(c, T), ir_imm_op(0xffffffffLL, IRT_I64));
    T = T2;
  }
  if (inc) {
    int T2 = newv(c, IRT_I64);
    sbin(c->c1, IR_ADD, IRT_I64, T2, reg(c, T), ir_imm_op(1, IRT_I64));
    T = T2;
  }
  int nvc = newv(c, IRT_I64);
  sbin(c->c1, IR_SHR, IRT_I64, nvc, reg(c, T), ir_imm_op(c->shift, IRT_I64));
  {
    IrInst *br = put(c->c1, IR_CBR, IRT_I64, -1);
    br->cond = IRC_NE;
    br->a = reg(c, nvc);
    br->b = ir_imm_op(0, IRT_I64);
    br->target[0] = c->c2;
    br->target[1] = B;
  }

  // C2: T < 2^40 so that T * size cannot wrap; then the region tests
  // [start, start + T*size) of every pair that may overlap.
  int ok = newv(c, IRT_I32);
  cmp_into(c->c2, IRC_ULT, IRT_I64, ok, reg(c, T), ir_imm_op(1LL << 40, IRT_I64));
  for (int q = 0; q < npairs; q++) {
    int lo[2], hi[2];
    Acc *xs[2] = {&c->acc[pa[q]], &c->acc[pb[q]]};
    for (int s = 0; s < 2; s++) {
      Acc *x = xs[s];
      if (x->lo < 0) {
        int st;
        if (x->addr.kind == IRA_VREG) {
          st = x->addr.vreg;
        } else {
          st = newv(c, IRT_I64);
          IrInst *ad = put(c->c2, IR_ADDR, IRT_I64, st);
          ad->addr.kind = x->addr.kind;
          ad->addr.slot = x->addr.slot;
          ad->addr.sym = x->addr.sym;
        }
        if (x->addr.has_index) {
          int idx = x->addr.index;
          if (x->addr.scale != 1) {
            int lg = x->addr.scale == 2 ? 1 : x->addr.scale == 4 ? 2 : 3;
            int sh = newv(c, IRT_I64);
            sbin(c->c2, IR_SHL, IRT_I64, sh, reg(c, idx), ir_imm_op(lg, IRT_I64));
            idx = sh;
          }
          int s2 = newv(c, IRT_I64);
          sbin(c->c2, IR_ADD, IRT_I64, s2, reg(c, st), reg(c, idx));
          st = s2;
        }
        if (x->addr.offset != 0) {
          int s2 = newv(c, IRT_I64);
          sbin(c->c2, IR_ADD, IRT_I64, s2, reg(c, st), ir_imm_op(x->addr.offset, IRT_I64));
          st = s2;
        }
        int bytes = newv(c, IRT_I64);
        sbin(c->c2, IR_SHL, IRT_I64, bytes, reg(c, T), ir_imm_op(c->log2sz, IRT_I64));
        int end = newv(c, IRT_I64);
        sbin(c->c2, IR_ADD, IRT_I64, end, reg(c, st), reg(c, bytes));
        x->lo = st;
        x->hi = end;
      }
      lo[s] = x->lo;
      hi[s] = x->hi;
    }
    // disjoint: hi0 <= lo1 or hi1 <= lo0 (unsigned)
    int c1v = newv(c, IRT_I32), c2v = newv(c, IRT_I32), pv = newv(c, IRT_I32), nok = newv(c, IRT_I32);
    cmp_into(c->c2, IRC_ULE, IRT_I64, c1v, reg(c, hi[0]), reg(c, lo[1]));
    cmp_into(c->c2, IRC_ULE, IRT_I64, c2v, reg(c, hi[1]), reg(c, lo[0]));
    sbin(c->c2, IR_OR, IRT_I32, pv, reg(c, c1v), reg(c, c2v));
    sbin(c->c2, IR_AND, IRT_I32, nok, reg(c, ok), reg(c, pv));
    ok = nok;
  }
  {
    IrInst *br = put(c->c2, IR_BR, IRT_I32, -1);
    br->a = reg(c, ok);
    br->target[0] = c->pre;
    br->target[1] = B;
  }
  free(pa);
  free(pb);

  // PRE, VEC: the vector body. Its splats and reduction identities go to PRE.
  if (!translate(c) || !vec_cost_ok(c))
    return false;
  int cnt = newv(c, IRT_I64);
  {
    IrInst *m = put(c->pre, IR_MOV, IRT_I64, cnt);
    m->a = reg(c, nvc);
    IrInst *j = put(c->pre, IR_JMP, IRT_I64, -1);
    j->target[0] = c->vec;
  }
  {
    sbin(c->vec, IR_SUB, IRT_I64, cnt, reg(c, cnt), ir_imm_op(1, IRT_I64));
    IrInst *br = put(c->vec, IR_CBR, IRT_I64, -1);
    br->cond = IRC_NE;
    br->a = reg(c, cnt);
    br->b = ir_imm_op(0, IRT_I64);
    br->target[0] = c->vec;
    br->target[1] = c->ex;
  }

  // EX: reductions, then the header test (the same condition as H).
  combine_reductions(c);
  {
    IrInst *br = put(c->ex, IR_CBR, ct, -1);
    br->cond = term->cond;
    br->a = term->a;
    br->b = term->b;
    br->target[0] = B;
    br->target[1] = term->target[1];
  }
  return true;
}

static bool try_loop(IrFunc *f, int bi) {
  IrBlock *B = f->blocks[bi];
  if (B->ninsts < 2)
    return false;
  IrInst *term = &B->insts[B->ninsts - 1];
  if (term->op != IR_CBR || term->target[0] != B || term->target[1] == B)
    return false;
  // The only entry is H's true edge, and H tests the same condition.
  IrBlock *H = NULL;
  int nout = 0;
  bool self = false;
  for (int q = 0; q < B->npreds; q++) {
    if (B->preds[q] == B)
      self = true;
    else {
      H = B->preds[q];
      nout++;
    }
  }
  if (!self || nout != 1 || H->ninsts == 0)
    return false;
  IrInst *ht = &H->insts[H->ninsts - 1];
  if (ht->op != IR_CBR || ht->target[0] != B || ht->target[1] == B)
    return false;
  if (ht->cond != term->cond || !same_op(&ht->a, &term->a) || !same_op(&ht->b, &term->b))
    return false;

  int nv = f->nvregs;
  Ctx c;
  memset(&c, 0, sizeof(c));
  c.f = f;
  c.B = B;
  c.H = H;
  c.bi = bi;
  c.nv = nv;
  c.ndef = calloc(nv + 1, sizeof(int));
  c.nuse = calloc(nv + 1, sizeof(int));
  c.fdef = calloc(nv + 1, sizeof(int));
  c.fuse = calloc(nv + 1, sizeof(int));
  c.outuse = calloc(nv + 1, sizeof(bool));
  c.cls = calloc(nv + 1, sizeof(int));
  c.step = calloc(nv + 1, sizeof(int64_t));
  c.skip = calloc(B->ninsts + 1, sizeof(bool));
  c.vmap = calloc(nv + 1, sizeof(int));
  c.vsp = calloc(nv + 1, sizeof(int));
  c.rop = calloc(nv + 1, sizeof(IrOp));
  c.canon = calloc(nv + 1, sizeof(int));
  c.acc = calloc(B->ninsts + 1, sizeof(Acc));

  bool ok = analyze(&c);
  if (ok) {
    int nb_old = f->nblocks;
    ok = build(&c);
    if (ok) {
      ht->target[0] = c.c1;
    } else {
      rollback(f, nb_old);
    }
  }
  free(c.ndef);
  free(c.nuse);
  free(c.fdef);
  free(c.fuse);
  free(c.outuse);
  free(c.cls);
  free(c.step);
  free(c.skip);
  free(c.vmap);
  free(c.vsp);
  free(c.rop);
  free(c.canon);
  free(c.acc);
  return ok;
}

void ir_vectorize(IrFunc *f, int level) {
  if (level < 2 || f->nblocks < 2 || !vec_gate())
    return;
  ir_compute_cfg(f);
  int nb0 = f->nblocks;   // only the loops that exist now (not the new blocks)
  for (int b = 1; b < nb0; b++)
    if (try_loop(f, b))
      ir_compute_cfg(f);
  ir_compute_cfg(f);
}

bool ir_vectorize_outer(IrFunc *f, int level) {
  (void)f;
  (void)level;
  return false;
}
