// ir_vec.c - loop vectorizer for the optimizing backend (see ir.h).
//
// Part 1: innermost loops that are one block after loop rotation:
//
//   H:   ... cbr COND(ctr, n) -> B, E          (the loop test before the loop,
//                                                maybe simplified or left out)
//   B:   body; ctr = ctr + 1; cbr COND(ctr, n) -> B, E
//
// The vectorizer adds blocks between H and B. Nothing of B's own meaning
// changes, so B stays the scalar loop and runs the remainder:
//
//   C1:  T = trip count (body executions from the current ctr), nv = T >> s
//        cbr nv != 0 -> C2, B
//   C2:  cbr T <u 2^40 -> (overlap tests or PRE), B; then, per pair of
//        accesses that may overlap, two compares of their regions in a
//        chain of blocks (disjoint -> the next test or PRE; otherwise B)
//   PRE: splats of invariants, reduction identities, cnt = nv; jmp VEC
//   VEC: the body on 16-byte vectors (IR_VLOAD / IR_VBIN / IR_VSTORE), every
//        induction variable advanced by L times its step, cnt -= 1;
//        cbr cnt != 0 -> VEC, EX
//   EX:  reductions combined into their scalar vregs (VEXTRACT + scalar op);
//        cbr COND(ctr, n) -> B, E                  (the header test again)
//
// H's edge to B goes to C1 instead, or first to a block with the loop's test if
// H has another one. Scalar vregs keep their names: the
// vector loop writes the induction variables and the reduction results, so
// B and EX continue with the right values (no phis, the IR is not SSA).
//
// Accepted: 4- or 8-byte elements of one size (I32/F32 with 4 lanes,
// I64/F64 with 2), loads and stores at base + index*scale + offset whose
// per-iteration advance is exactly the element size (base invariant or a
// pointer IV, index invariant or an IV with stride scale*step), integer
// add/sub/and/or/xor/mul(I32)/shifts-by-constant and fp add/sub/mul/div,
// moves, bit casts, int-to-float conversion (I32 -> F32; I64 -> F64 on arm64
// only) and constants in the body. A counter or IV used as data before its
// update (iota: a[i] = i, s += i) becomes a vector of its lane values. A carried scalar is a
// reduction s = s op x (op add/and/or/xor for integers; fadd/fmul for fp
// only with opt_fast_math). Trip conditions: < <= (signed or unsigned) and
// !=, counter with step 1, bound invariant or constant; or != and < (unsigned) of a
// pointer that walks over the elements.
//
// Runtime overlap checks (C2) decide between the vector loop and the scalar
// loop when two accesses may alias (one of their bases is a pointer value).
// Two accesses to the same base with the same address are safe (distance 0);
// the same base with another offset or index is refused outright.
//
// Refused (the loop is left alone): calls, division, narrow or mixed sizes,
// non-contiguous accesses, IV values used as data after their update, temps
// live after the loop,
// carried non-reduction values, a trip count that is not a single entry edge.
//
// Outer-loop vectorization (ir_vectorize_outer, the j loop of a nest such as
// matmul's, before IV strength reduction): see the comment above that function.
//
// On at -O2 and above; ANDOC_IR_VEC=0 turns it off (for bisecting).
#include "ir.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

enum { CL_NONE, CL_IV, CL_CTR, CL_RED };

#define SHORT_TRIP 12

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
  int *viota;              // V128 lane values of an IV used as data (-1)
  int *iotas, niota;       // the IVs with a viota, in creation order
  IrOp *rop;               // reduction operation per vreg
  // Widened reductions (I32 data, I64 sum: s = s + sext/zext(x)): per
  // position, wext[k] is the update's position for the extension at k, and
  // wupd[k] the extension's position for the update at k (-1 otherwise).
  // vmap2 holds the second accumulator (the high I32 half's lanes).
  int *wext, *wupd, *vmap2;
  bool *wred;              // per vreg: a widened reduction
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
  c->niota = 0;
  for (int v = 0; v < nv; v++) {
    c->ndef[v] = c->nuse[v] = 0;
    c->fdef[v] = c->fuse[v] = -1;
    c->outuse[v] = false;
    c->cls[v] = CL_NONE;
    c->vmap[v] = c->vsp[v] = c->viota[v] = c->vmap2[v] = -1;
    c->wred[v] = false;
  }
  for (int k = 0; k < B->ninsts; k++)
    c->wext[k] = c->wupd[k] = -1;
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

  // The counter: one update, ctr = ctr + 1, before the test. Or a pointer to the
  // element: its step is checked below to be that of an access.
  int ctr = c->ctr;
  if (c->ndef[ctr] != 1)
    return false;
  int p = c->fdef[ctr];
  IrInst *u = &B->insts[p];
  if (p >= c->term || u->op != IR_ADD || u->type != ct || !u->has_dst || u->dst != ctr ||
      u->a.kind != IRO_VREG || u->a.vreg != ctr || u->b.kind != IRO_IMM)
    return false;
  if (u->b.imm != 1 && (ct != IRT_I64 || (u->b.imm != 4 && u->b.imm != 8) ||
                        (term->cond != IRC_NE && term->cond != IRC_ULT)))
    return false;
  c->cls[ctr] = CL_CTR;
  c->step[ctr] = u->b.imm;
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
    if (in->op == IR_LOAD && t == IRT_I64 && in->mem_size == 4) {
      t = IRT_I32;   // a widening load: must feed a widened reduction (below)
      sz = 4;
    }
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

  if (c->step[ctr] != 1) {
    bool walks = false;
    for (int a = 0; a < c->nacc; a++)
      walks |= c->acc[a].addr.kind == IRA_VREG && c->acc[a].addr.vreg == ctr && !c->acc[a].addr.has_index;
    if (!walks || c->step[ctr] != c->sz)
      return false;
  }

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

  // Widened reductions: on I32 data, w = sext/zext32(x) used only by
  // s = s + w (I64), s used only there. The vector body extends each half of
  // x's lanes and keeps two I64 accumulators.
  if (c->sz == 4) {
    for (int k = 0; k < c->term; k++) {
      IrInst *in = &B->insts[k];
      bool ext = (in->op == IR_SEXT || in->op == IR_ZEXT) && in->bits == 32 &&
                 in->a.kind == IRO_VREG && vt(c, in->a.vreg) == IRT_I32;
      bool wload = in->op == IR_LOAD && in->mem_size == 4;
      if (c->skip[k] || !(ext || wload) || in->type != IRT_I64 || !in->has_dst)
        continue;
      int w = in->dst;
      if (c->ndef[w] != 1 || c->nuse[w] != 1 || c->outuse[w] || c->fuse[w] <= k)
        continue;
      int u = c->fuse[w];
      IrInst *r = &B->insts[u];
      if (c->skip[u] || r->op != IR_ADD || r->type != IRT_I64 || !r->has_dst ||
          r->a.kind != IRO_VREG || r->b.kind != IRO_VREG)
        continue;
      int sv = r->dst;
      bool ok = (r->a.vreg == sv && r->b.vreg == w) || (r->b.vreg == sv && r->a.vreg == w);
      if (!ok || sv == w || c->ndef[sv] != 1 || c->nuse[sv] != 1 || c->fuse[sv] != u)
        continue;
      c->wext[k] = u;
      c->wupd[u] = k;
      c->wred[sv] = true;
    }
  }
  for (int k = 0; k < c->term; k++) {
    IrInst *in = &B->insts[k];
    if (in->op == IR_LOAD && in->type == IRT_I64 && in->mem_size == 4 && c->wext[k] < 0)
      return false;   // a widening load other than a widened reduction's
  }

  // Other body instructions: arithmetic and moves on the data type only.
  for (int k = 0; k < c->term; k++) {
    if (c->skip[k] || c->wext[k] >= 0 || c->wupd[k] >= 0)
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
    case IR_SITOF:
      // I32 -> F32 lanes; I64 -> F64 lanes only on arm64 (SSE2 has none).
      if (!((in->type == IRT_F32 && in->from_type == IRT_I32) ||
            (in->type == IRT_F64 && in->from_type == IRT_I64 && target.arch != ARCH_X86_64)))
        return false;
      if (size_of_type(in->type) != c->sz)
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
      if (size_of_type(t) != c->sz && !c->wred[v])
        return false;
      IrOperand *x = a_is ? &r->b : &r->a;
      if (x->kind == IRO_VREG && c->cls[x->vreg] == CL_RED)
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

// Iota: an IV v used as data at position k of B. Its lanes in a vector
// iteration are v, v + s, ..., v + (L-1)s (s its step), built in PRE through a
// 16-byte frame slot (L scalar stores, one vector load), and advanced by L*s
// at the end of each vector iteration (translate). The use must come before
// v's own update in B (it then sees the iteration's start value), and v must
// be an integer of the element size.
static int iota_of(Ctx *c, int v, IrType lane, int k) {
  IrType t = vt(c, v);
  if (irt_is_fp(lane) || size_of_type(t) != c->sz || size_of_type(lane) != c->sz)
    return -1;
  if (c->fdef[v] <= k)
    return -1;
  if (c->viota[v] >= 0)
    return c->viota[v];
  IrFunc *f = c->f;
  int slot = ir_new_slot(f, 16, 16, NULL);
  for (int j = 0; j < c->lanes; j++) {
    int x = v;
    if (j) {
      x = newv(c, t);
      sbin(c->pre, IR_ADD, t, x, reg(c, v), ir_imm_op(c->step[v] * j, t));
    }
    IrInst *st = put(c->pre, IR_STORE, t, -1);
    st->a = reg(c, x);
    st->mem_size = c->sz;
    st->addr.kind = IRA_SLOT;
    st->addr.slot = slot;
    st->addr.offset = j * c->sz;
  }
  int d = newv(c, IRT_V128);
  IrInst *ld = put(c->pre, IR_VLOAD, IRT_V128, d);
  ld->lane = t;
  ld->addr.kind = IRA_SLOT;
  ld->addr.slot = slot;
  ld->addr.offset = 0;
  c->viota[v] = d;
  c->iotas[c->niota++] = v;
  return d;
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
    return iota_of(c, v, lane, k);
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

// Live V128 values across a block sequence (in order). A value defined
// before it is used in that sequence is live from its first definition to its
// last use; a value read before any definition there (splats, reduction
// accumulators, values live into the loop) is live through the whole loop.
static bool vec_pressure_blocks(IrFunc *f, IrBlock **bl, int nbl) {
  int nv = f->nvregs;
  int total = 0;
  for (int b = 0; b < nbl; b++)
    total += bl[b]->ninsts;
  int *first = malloc(sizeof(int) * (nv + 1)), *last = malloc(sizeof(int) * (nv + 1));
  bool *whole = calloc(nv + 1, sizeof(bool));
  int *diff = calloc(total + 2, sizeof(int));
  for (int v = 0; v < nv; v++)
    first[v] = last[v] = -1;
  int k = 0;
  for (int b = 0; b < nbl; b++)
    for (int q = 0; q < bl[b]->ninsts; q++, k++) {
      IrInst *in = &bl[b]->insts[q];
      int **ptrs;
      int n = uses_of(in, &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (v < 0 || v >= nv || f->vregs[v].type != IRT_V128)
          continue;
        if (first[v] < 0)
          whole[v] = true;
        last[v] = k;
      }
      if (in->has_dst && in->dst < nv && f->vregs[in->dst].type == IRT_V128 && first[in->dst] < 0)
        first[in->dst] = k;
    }
  int nwhole = 0, peak = 0;
  for (int v = 0; v < nv; v++) {
    if (f->vregs[v].type != IRT_V128)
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
  for (int q = 0; q < total; q++) {
    run += diff[q];
    if (run > peak)
      peak = run;
  }
  free(first);
  free(last);
  free(whole);
  free(diff);
  return nwhole + peak <= VEC_MAX_LIVE;
}

// SSE2 has no 64-bit arithmetic shift right (about 6 instructions emulated),
// so on x86_64 an I64 SAR in a vector body is refused.
static bool vec_cost_blocks(IrFunc *f, IrBlock **bl, int nbl) {
  if (!vec_pressure_blocks(f, bl, nbl))
    return false;
  if (target.arch != ARCH_X86_64)
    return true;
  for (int b = 0; b < nbl; b++)
    for (int k = 0; k < bl[b]->ninsts; k++) {
      IrInst *in = &bl[b]->insts[k];
      if (in->op == IR_VBIN && in->vop == IR_SAR && in->lane == IRT_I64)
        return false;
      if (in->op == IR_VBIN && in->vop == IR_SITOF && in->lane == IRT_F64)
        return false;
    }
  return true;
}

static bool vec_cost_ok(Ctx *c) {
  return vec_cost_blocks(c->f, &c->vec, 1);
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
    if (c->wred[v]) {
      c->vmap2[v] = newv(c, IRT_V128);
      vsplat(c->pre, c->vmap2[v], IRT_I64, ir_imm_op(0, IRT_I64));
    }
  }

  for (int k = 0; k < c->term; k++) {
    if (c->skip[k] || c->wext[k] >= 0)
      continue;
    IrInst *in = &B->insts[k];
    if (c->wupd[k] >= 0) {
      // s = s + ext(x): both halves of x's lanes, extended, into the two
      // accumulators.
      int ke = c->wupd[k];
      IrInst *e = &B->insts[ke];
      int a;
      IrOp xop = e->op;
      if (e->op == IR_LOAD) {
        a = newv(c, IRT_V128);
        IrInst *d = put(c->vec, IR_VLOAD, IRT_V128, a);
        d->lane = IRT_I32;
        d->addr = e->addr;
        xop = e->mem_signed ? IR_SEXT : IR_ZEXT;
      } else {
        a = vop_of(c, &e->a, IRT_I32, ke);
      }
      if (a < 0)
        return false;
      int sv = in->dst;
      for (int h = 0; h < 2; h++) {
        int t = newv(c, IRT_V128);
        IrInst *d = put(c->vec, IR_VBIN, IRT_V128, t);
        d->lane = IRT_I64;
        d->vop = xop;
        d->a = reg(c, a);
        memset(&d->b, 0, sizeof d->b);
        d->imm = h;
        int acc = h ? c->vmap2[sv] : c->vmap[sv];
        vbin(c->vec, acc, IRT_I64, IR_ADD, acc, reg(c, t), f);
      }
      continue;
    }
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
    case IR_SITOF: {
      int a = vop_of(c, &in->a, in->from_type, k);
      if (a < 0)
        return false;
      IrOperand none;
      memset(&none, 0, sizeof none);
      vbin(c->vec, vdst(c, in->dst), in->type, IR_SITOF, a, none, f);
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

  // Iotas advance by L times their step (after every use in the body).
  for (int q = 0; q < c->niota; q++) {
    int v = c->iotas[q];
    IrType t = vt(c, v);
    int s = newv(c, IRT_V128);
    vsplat(c->pre, s, t, ir_imm_op(c->step[v] * c->lanes, t));
    vbin(c->vec, c->viota[v], t, IR_ADD, c->viota[v], reg(c, s), f);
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
    if (c->wred[v])
      vbin(c->ex, c->vmap[v], IRT_I64, IR_ADD, c->vmap[v], reg(c, c->vmap2[v]), c->f);
    for (int j = 0; j < 16 / size_of_type(t); j++) {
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
  if (c->step[c->ctr] != 1) {
    // Bytes to elements. A != loop that would miss its end reads all of memory.
    int T2 = newv(c, IRT_I64), T3 = newv(c, IRT_I64);
    sbin(c->c1, IR_ADD, IRT_I64, T2, reg(c, T), ir_imm_op(ne ? 0 : c->sz - 1, IRT_I64));
    sbin(c->c1, IR_SHR, IRT_I64, T3, reg(c, T2), ir_imm_op(c->log2sz, IRT_I64));
    T = T3;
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
  // [start, start + T*size) of every pair that may overlap, as a chain of
  // branches (any failed test goes to the scalar loop B):
  //   C2:  T <u 2^40 ? -> Q0 : B
  //   Qk:  hi0 <=u lo1 ? -> next : Qk'      Qk': hi1 <=u lo0 ? -> next : B
  // with next = Q(k+1), and PRE after the last pair. Each start is one ADDR
  // (base + index*scale + offset) and each end one ADDR (start + T*size).
  IrBlock *cur = c->c2;
  {
    IrInst *br = put(cur, IR_CBR, IRT_I64, -1);
    br->cond = IRC_ULT;
    br->a = reg(c, T);
    br->b = ir_imm_op(1LL << 40, IRT_I64);
    br->target[1] = B;
    if (npairs == 0) {
      br->target[0] = c->pre;
    } else {
      cur = ir_new_block(f);
      br->target[0] = cur;
    }
  }
  for (int q = 0; q < npairs; q++) {
    int lo[2], hi[2];
    Acc *xs[2] = {&c->acc[pa[q]], &c->acc[pb[q]]};
    for (int s = 0; s < 2; s++) {
      Acc *x = xs[s];
      if (x->lo < 0) {
        int st = newv(c, IRT_I64);
        IrInst *ad = put(cur, IR_ADDR, IRT_I64, st);
        ad->addr = x->addr;
        int end = newv(c, IRT_I64);
        IrInst *ae = put(cur, IR_ADDR, IRT_I64, end);
        memset(&ae->addr, 0, sizeof(ae->addr));
        ae->addr.kind = IRA_VREG;
        ae->addr.vreg = st;
        ae->addr.has_index = true;
        ae->addr.index = T;
        ae->addr.scale = 1 << c->log2sz;
        x->lo = st;
        x->hi = end;
      }
      lo[s] = x->lo;
      hi[s] = x->hi;
    }
    // disjoint: hi0 <= lo1 or hi1 <= lo0 (unsigned)
    IrBlock *alt = ir_new_block(f);
    IrBlock *next = q + 1 < npairs ? ir_new_block(f) : c->pre;
    IrInst *b1 = put(cur, IR_CBR, IRT_I64, -1);
    b1->cond = IRC_ULE;
    b1->a = reg(c, hi[0]);
    b1->b = reg(c, lo[1]);
    b1->target[0] = next;
    b1->target[1] = alt;
    IrInst *b2 = put(alt, IR_CBR, IRT_I64, -1);
    b2->cond = IRC_ULE;
    b2->a = reg(c, hi[1]);
    b2->b = reg(c, lo[0]);
    b2->target[0] = next;
    b2->target[1] = B;
    cur = next;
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

// Whether the loop with the test term is known to run only a few times: from the
// constant that its counter has at the end of H to a constant.
static bool short_trip(IrBlock *H, IrInst *term) {
  if (term->a.kind != IRO_VREG || term->b.kind != IRO_IMM)
    return false;
  for (int k = H->ninsts - 1; k >= 0; k--) {
    IrInst *in = &H->insts[k];
    if (in->has_dst && in->dst == term->a.vreg)
      return in->op == IR_CONST && term->b.imm - in->imm < SHORT_TRIP;     // (step 1)
  }
  return false;
}

// `*p++ = x` moves p first. Where p, until the end of the loop, is only the base of
// addresses, its step goes to the end, and the addresses add it.
static void late_steps(IrFunc *f, IrBlock *B) {
  int last = B->ninsts - 1;
  for (int k = 0, n = last; k < n; k++) {
    IrInst u = B->insts[k];
    if (u.op != IR_ADD || u.type != IRT_I64 || !u.has_dst || u.a.kind != IRO_VREG || u.a.vreg != u.dst ||
        u.b.kind != IRO_IMM)
      continue;
    bool ok = true;
    for (int i = 0; i < B->ninsts && ok; i++) {
      IrInst *in = &B->insts[i];
      if (i == k)
        continue;
      ok = !(in->has_dst && in->dst == u.dst);
      int **ptrs, nu = uses_of(in, &ptrs);
      for (int q = 0; q < nu && i > k && i < last; q++)
        if (*ptrs[q] == u.dst)
          ok &= (in->op == IR_LOAD || in->op == IR_STORE) && ptrs[q] == &in->addr.vreg &&
                in->addr.kind == IRA_VREG;
    }
    if (!ok || k == last - 1)
      continue;
    for (int i = k + 1; i < last; i++) {
      IrInst *in = &B->insts[i];
      if ((in->op == IR_LOAD || in->op == IR_STORE) && in->addr.kind == IRA_VREG && in->addr.vreg == u.dst)
        in->addr.offset += u.b.imm;
      B->insts[i - 1] = *in;
    }
    B->insts[last - 1] = u;
    k--;                       // another one is here now
    n--;
  }
  // Now a copy of p from before its step is p itself.
  for (int k = 0; k < last; k++) {
    IrInst m = B->insts[k];
    if (m.op != IR_MOV || m.type != IRT_I64 || m.a.kind != IRO_VREG || m.a.vreg == m.dst)
      continue;
    bool ok = true;
    for (int b = 0; b < f->nblocks && ok; b++)
      for (int i = 0; i < f->blocks[b]->ninsts && ok; i++) {
        IrInst *in = &f->blocks[b]->insts[i];
        bool here = f->blocks[b] == B;
        if (here && i == k)
          continue;
        ok = !(here && in->has_dst && in->dst == m.dst);
        int **ptrs, nu = uses_of(in, &ptrs);
        for (int q = 0; q < nu; q++)
          ok &= *ptrs[q] != m.dst || (here && i > k);
        // Its step comes after all uses of the copy.
        if (here && in->has_dst && in->dst == m.a.vreg)
          for (int j = i; j < B->ninsts && ok; j++) {
            nu = uses_of(&B->insts[j], &ptrs);
            for (int q = 0; q < nu; q++)
              ok &= *ptrs[q] != m.dst;
          }
        if (here && i < k && in->has_dst && in->dst == m.a.vreg)
          ok = false;
      }
    if (!ok)
      continue;
    for (int i = k + 1; i < B->ninsts; i++) {
      int **ptrs, nu = uses_of(&B->insts[i], &ptrs);
      for (int q = 0; q < nu; q++)
        if (*ptrs[q] == m.dst)
          *ptrs[q] = m.a.vreg;
      B->insts[i - 1] = B->insts[i];
    }
    B->ninsts--;
    last--;
    k--;
  }
}

static bool try_loop(IrFunc *f, int bi) {
  IrBlock *B = f->blocks[bi];
  if (B->ninsts < 2)
    return false;
  IrInst *term = &B->insts[B->ninsts - 1];
  if (term->op != IR_CBR || term->target[0] != B || term->target[1] == B)
    return false;
  // The only entry is an edge from H.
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
  if (ir_unwind(H) || (ht->op != IR_JMP && ht->op != IR_BR && ht->op != IR_CBR) ||
      (ht->op != IR_JMP && ht->target[0] == ht->target[1]))
    return false;
  // The trip count below holds if the loop's condition is true at the start. H
  // often tests it in another form, simplified for a counter that starts at a
  // constant, or does not test it because it is known.
  bool same = ht->op == IR_CBR && ht->target[0] == B && ht->cond == term->cond && same_op(&ht->a, &term->a) &&
              same_op(&ht->b, &term->b);
  if (!same && short_trip(H, term))
    return false;

  late_steps(f, B);
  term = &B->insts[B->ninsts - 1];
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
  c.viota = calloc(nv + 1, sizeof(int));
  c.iotas = calloc(nv + 1, sizeof(int));
  c.rop = calloc(nv + 1, sizeof(IrOp));
  c.wext = calloc(B->ninsts + 1, sizeof(int));
  c.wupd = calloc(B->ninsts + 1, sizeof(int));
  c.vmap2 = calloc(nv + 1, sizeof(int));
  c.wred = calloc(nv + 1, sizeof(bool));
  c.canon = calloc(nv + 1, sizeof(int));
  c.acc = calloc(B->ninsts + 1, sizeof(Acc));

  bool ok = analyze(&c);
  if (ok) {
    int nb_old = f->nblocks, ns_old = f->nslots;
    ok = build(&c);
    if (ok) {
      IrBlock *start = c.c1;
      if (!same) {
        start = ir_new_block(f);
        IrInst *t = ir_append(start, IR_CBR);
        t->type = term->type;
        t->cond = term->cond;
        t->a = term->a;
        t->b = term->b;
        t->target[0] = c.c1;
        t->target[1] = B;
      }
      ht->target[ht->target[0] != B] = start;
    } else {
      rollback(f, nb_old);
      f->nslots = ns_old;   // iota slots of the failed build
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
  free(c.viota);
  free(c.iotas);
  free(c.rop);
  free(c.wext);
  free(c.wupd);
  free(c.vmap2);
  free(c.wred);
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

// ---------------------------------------------------------------------------
// Outer-loop vectorization (ir_vectorize_outer).
//
// Input: the source-form IR (before IV strength reduction and loop rotation),
// with the outer loop in top-test form:
//   H:  cbr SLT(J, bound) -> E, X
//   R:  the body: blocks from E up to the latch L; one inner loop (K) inside
//   L:  J = J + 1; jmp H
// Every address is an affine form in J, K and values outside R. An access is
// contiguous in J when J's byte coefficient is the element size (VLOAD and
// VSTORE); invariant when it is 0 (scalar load and splat). Scalars that do
// not feed data stay scalar and are cloned as they are; data values become
// V128 lanes over J, each lane running the source operations in source order,
// so the result is exact without fast-math.
//
// Output (H's true edge goes to C1):
//   C1:  nv = (bound - J) >> log2(lanes); cbr nv != 0 -> C2, E
//   C2:  hulls of the accesses over the vector part of the nest (J range,
//        K range, outside values; all known here); br (every store disjoint
//        from every other access) -> PRE, E
//   PRE: splats of invariant data; cnt = nv; jmp VE
//   VE..VL: clones of R; L advances J by the lane count, cnt -= 1;
//        cbr cnt != 0 -> VE, EX
//   EX:  jmp H (the header test then runs the scalar remainder)
// ---------------------------------------------------------------------------

// Affine form: c0 + aJ*J + aK*(kv value or 1)*K + sum um*uv (exact integers;
// signed overflow is undefined in C).
typedef struct {
  bool ok;
  int64_t c0, aJ, aK;
  int kv;                 // outside vreg multiplying the K coefficient, -1 none
  int nu;
  int uv[4];
  int64_t um[4];
} Form;

static Form fconst(int64_t c) {
  Form r;
  memset(&r, 0, sizeof r);
  r.ok = true;
  r.c0 = c;
  r.kv = -1;
  return r;
}

static Form fbad(void) {
  Form r = fconst(0);
  r.ok = false;
  return r;
}

static Form fvar(int v) {
  Form r = fconst(0);
  r.nu = 1;
  r.uv[0] = v;
  r.um[0] = 1;
  return r;
}

// x += m * y. Fails when two different K multipliers would have to be mixed.
static void fadd_into(Form *x, const Form *y, int64_t m) {
  if (!x->ok || !y->ok) {
    x->ok = false;
    return;
  }
  x->c0 += m * y->c0;
  x->aJ += m * y->aJ;
  if (y->aK != 0) {
    if (x->aK == 0) {
      x->kv = y->kv;
      x->aK = m * y->aK;
    } else if (x->kv == y->kv) {
      x->aK += m * y->aK;
    } else {
      x->ok = false;
      return;
    }
  }
  for (int t = 0; t < y->nu; t++) {
    int q;
    for (q = 0; q < x->nu; q++)
      if (x->uv[q] == y->uv[t])
        break;
    if (q < x->nu) {
      x->um[q] += m * y->um[t];
    } else if (x->nu < 4) {
      x->uv[x->nu] = y->uv[t];
      x->um[x->nu] = m * y->um[t];
      x->nu++;
    } else {
      x->ok = false;
      return;
    }
  }
}

static Form fscale(const Form *x, int64_t s) {
  Form r = *x;
  r.c0 *= s;
  r.aJ *= s;
  r.aK *= s;
  for (int t = 0; t < r.nu; t++)
    r.um[t] *= s;
  return r;
}

static bool fconst_p(const Form *x) { return x->ok && x->nu == 0 && x->aJ == 0 && x->aK == 0; }

static bool single_u(const Form *x) {
  return x->ok && x->nu == 1 && x->um[0] == 1 && x->c0 == 0 && x->aJ == 0 && x->aK == 0;
}

// u * y for a single outside value u: y must have no J and no outside term
// (a product of two outside values is refused), and at most one K multiplier.
static Form fmul_u(const Form *u, const Form *y) {
  if (y->aJ != 0 || y->nu != 0 || (y->aK != 0 && y->kv != -1))
    return fbad();
  Form r = fconst(0);
  r.aK = y->aK;
  r.kv = y->aK != 0 ? u->uv[0] : -1;
  if (y->c0 != 0) {
    r.nu = 1;
    r.uv[0] = u->uv[0];
    r.um[0] = y->c0;
  }
  return r;
}

static Form fmul(const Form *x, const Form *y) {
  if (!x->ok || !y->ok)
    return fbad();
  if (fconst_p(x))
    return fscale(y, x->c0);
  if (fconst_p(y))
    return fscale(x, y->c0);
  if (single_u(x))
    return fmul_u(x, y);
  if (single_u(y))
    return fmul_u(y, x);
  return fbad();
}

typedef struct {
  bool store;
  int blk, pos;         // original block and instruction index
  IrAddr addr;
  IrType type;          // value type
  int64_t sz;           // element size
  bool contig;          // J coefficient equals sz
  Form f;               // byte-offset form (scale and offset folded in)
} OAcc;

typedef struct {
  IrFunc *f;
  int nb0, nv;
  int H, E, L, X;       // block ids
  int J, K;             // counter vregs (K: inner counter, -1 when none)
  IrOperand Jb, Kb;     // outer and inner bounds
  bool *inR;            // per original block
  int *ndef, *ndefo;    // defs inside R / outside R, per vreg
  bool *scal;           // integer value that feeds an address, condition or J/K
  bool *vec;            // value held in V128 lanes
  Form *form;
  bool *fset;
  int *vmap, *vsp;      // V128 vreg per value (-1), splat cache for outside values
  int *fpos, *upos;     // first def / first use, positions in R's instruction order
  int *bbase;           // first position of each R block
  int nacc;
  OAcc *acc;
  int64_t sz;
  int lanes, shift;
  IrBlock **clone;      // clone of each R block (by original index)
  IrBlock *c1, *c2, *pre, *ex;
  int nvc, cnt;
  IrBlock *VE;
} OCtx;

static bool in_r(OCtx *o, int b) { return b >= 0 && b < o->nb0 && o->inR[b]; }

static bool is_int(IrType t) { return t == IRT_I32 || t == IRT_I64; }

// Form of an operand at its use.
static Form fopnd(OCtx *o, IrOperand *x) {
  if (x->kind == IRO_IMM)
    return fconst(x->imm);
  if (x->kind != IRO_VREG)
    return fbad();
  int v = x->vreg;
  if (v == o->J) {
    Form r = fconst(0);
    r.aJ = 1;
    return r;
  }
  if (v == o->K) {
    Form r = fconst(0);
    r.aK = 1;
    return r;
  }
  if (o->ndef[v] == 0)
    return fvar(v);
  if (!o->fset[v])
    return fbad();
  return o->form[v];
}

// Form of an integer definition (ops with an affine meaning).
static Form fof_inst(OCtx *o, IrInst *in) {
  switch (in->op) {
  case IR_CONST:
    return fconst(in->imm);
  case IR_MOV: case IR_SEXT: case IR_ZEXT: {
    Form a = fopnd(o, &in->a);
    return a;
  }
  case IR_ADD: case IR_SUB: {
    Form a = fopnd(o, &in->a), b = fopnd(o, &in->b);
    Form r = fconst(0);
    fadd_into(&r, &a, 1);
    fadd_into(&r, &b, in->op == IR_SUB ? -1 : 1);
    return r;
  }
  case IR_MUL: {
    Form a = fopnd(o, &in->a), b = fopnd(o, &in->b);
    return fmul(&a, &b);
  }
  case IR_SHL: {
    Form a = fopnd(o, &in->a);
    if (in->b.kind != IRO_IMM || in->b.imm < 0 || in->b.imm > 30)
      return fbad();
    return fscale(&a, (int64_t)1 << in->b.imm);
  }
  default:
    return fbad();
  }
}

// Ops allowed in the body (anything else refuses the nest).
static bool scalar_ok(IrOp op) {
  switch (op) {
  case IR_CONST: case IR_MOV: case IR_ADD: case IR_SUB: case IR_MUL: case IR_SHL:
  case IR_SHR: case IR_SAR: case IR_AND: case IR_OR: case IR_XOR: case IR_NEG:
  case IR_SEXT: case IR_ZEXT:
    return true;
  default:
    return false;
  }
}

static bool vector_ok(IrOp op) {
  switch (op) {
  case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR: case IR_MUL:
  case IR_SHL: case IR_SAR: case IR_SHR:
  case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV:
  case IR_MOV: case IR_CONST:
    return true;
  default:
    return false;
  }
}

static bool is_fp_t(IrType t) { return t == IRT_F32 || t == IRT_F64; }

// Does an instruction produce a V128 value (its dst is a vector)?
static bool inst_vec(OCtx *o, IrInst *in) {
  if (!in->has_dst)
    return false;
  return is_fp_t(o->f->vregs[in->dst].type) || o->vec[in->dst];
}

// Loop shape: R is the blocks from E to the latch L (no entry but H, no exit
// but H); H's true edge goes to E; one inner loop (a single back edge in R).
static bool find_region(OCtx *o, int H) {
  IrFunc *f = o->f;
  IrBlock *Hb = f->blocks[H];
  if (Hb->ninsts == 0)
    return false;
  IrInst *t = &Hb->insts[Hb->ninsts - 1];
  if (t->op != IR_CBR || t->cond != IRC_SLT || t->a.kind != IRO_VREG)
    return false;
  int E = t->target[0]->id, X = t->target[1]->id;
  if (E == H || X == H || E == 0 || E >= o->nb0)
    return false;
  // R: blocks reachable from E without H, all of which reach L (stop at H).
  bool *in = calloc(o->nb0 + 1, sizeof(bool));
  int *stk = malloc(sizeof(int) * (o->nb0 + 1));
  int sp = 0;
  in[E] = true;
  stk[sp++] = E;
  while (sp > 0) {
    int b = stk[--sp];
    IrBlock *bb = f->blocks[b];
    if (bb->ninsts == 0) {
      free(in);
      free(stk);
      return false;
    }
    IrInst *bt = &bb->insts[bb->ninsts - 1];
    int ns = bt->op == IR_CBR ? 2 : bt->op == IR_JMP ? 1 : 0;
    if (ns == 0) {          // return or a fallthrough we do not model
      free(in);
      free(stk);
      return false;
    }
    for (int q = 0; q < ns; q++) {
      int s2 = bt->target[q]->id;
      if (s2 == H)
        continue;
      if (s2 == X || s2 == 0) {
        free(in);
        free(stk);
        return false;
      }
      if (!in[s2]) {
        in[s2] = true;
        stk[sp++] = s2;
      }
    }
  }
  free(stk);
  // The latch: the one predecessor of H inside R (the other one is outside).
  int L = -1;
  for (int q = 0; q < Hb->npreds; q++) {
    IrBlock *p = Hb->preds[q];
    if (!in[p->id])
      continue;
    IrInst *pt = &p->insts[p->ninsts - 1];
    if (L >= 0 || pt->op != IR_JMP || pt->target[0] != Hb) {
      free(in);
      return false;
    }
    L = p->id;
  }
  if (L < 0) {
    free(in);
    return false;
  }
  // Single entry (E's only predecessor is H) and single exit (L to H).
  IrBlock *Eb = f->blocks[E];
  if (Eb->npreds != 1 || Eb->preds[0] != Hb) {
    free(in);
    return false;
  }
  int nb = 0, nback = 0;
  for (int b = 0; b < o->nb0; b++) {
    if (!in[b])
      continue;
    nb++;
    IrBlock *bb = f->blocks[b];
    for (int q = 0; q < bb->npreds; q++) {
      int p = bb->preds[q]->id;
      if (!in[p] && b != E) {
        free(in);
        return false;
      }
      if (b == E && p != H && in[p]) {
        // a back edge into E is the latch edge (L -> H), not a jump to E
        free(in);
        return false;
      }
      if (in[p] && p >= b)
        nback++;      // a back edge in R (the inner loop's latch)
    }
    IrInst *bt = &bb->insts[bb->ninsts - 1];
    int ns = bt->op == IR_CBR ? 2 : 1;
    for (int q = 0; q < ns; q++) {
      int s2 = bt->target[q]->id;
      if (s2 == H && b != L) {
        free(in);
        return false;
      }
    }
  }
  if (nback != 1 || nb < 2) {
    free(in);
    return false;
  }
  o->f = f;
  o->H = H;
  o->E = E;
  o->L = L;
  o->X = X;
  o->inR = in;
  return true;
}

// Counts, classes, forms and accesses of R (see the file comment). false when
// the nest is not a case this pass handles; the IR is then left alone.
static bool analyze_outer(OCtx *o) {
  IrFunc *f = o->f;
  int nv = o->nv;
  int H = o->H, L = o->L;
  for (int v = 0; v < nv; v++) {
    o->ndef[v] = o->ndefo[v] = 0;
    o->scal[v] = o->vec[v] = false;
    o->fset[v] = false;
    o->vmap[v] = o->vsp[v] = -1;
    o->fpos[v] = o->upos[v] = -1;
  }
  // Definitions inside and outside R.
  for (int b = 0; b < o->nb0; b++) {
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++) {
      IrInst *in = &bb->insts[k];
      if (o->inR[b] && (in->op == IR_INSN || irt_is_vec(in->type) || ir_is_atomic(in) || in->op == IR_TLSADDR))
        return false;      // the program's own vectors, or what has an order
      if (in->has_dst && in->dst < nv) {
        if (o->inR[b])
          o->ndef[in->dst]++;
        else
          o->ndefo[in->dst]++;
      }
    }
  }
  // A value of R used outside R is live-out: only H may read J.
  for (int b = 0; b < o->nb0; b++) {
    if (o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++) {
      int **ptrs;
      int n = uses_of(&bb->insts[k], &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (v >= nv || o->ndef[v] == 0)
          continue;
        IrBlock *Hb0 = f->blocks[H];
        if (b == H && v == Hb0->insts[Hb0->ninsts - 1].a.vreg)
          continue;
        return false;
      }
    }
  }
  // The outer counter: one update in L, `J = J + 1`, the last instruction
  // before L's jump to H; H tests J against an outside bound.
  IrBlock *Hb = f->blocks[H], *Lb = f->blocks[L];
  IrInst *ht = &Hb->insts[Hb->ninsts - 1];
  o->J = ht->a.vreg;
  o->Jb = ht->b;
  if (!is_int(f->vregs[o->J].type))
    return false;
  if (o->Jb.kind == IRO_VREG && (o->Jb.vreg >= nv || o->ndef[o->Jb.vreg] != 0))
    return false;
  if (o->Jb.kind != IRO_VREG && o->Jb.kind != IRO_IMM)
    return false;
  if (o->ndef[o->J] != 1 || Lb->ninsts < 2)
    return false;
  IrInst *lt = &Lb->insts[Lb->ninsts - 1];
  IrInst *lu = &Lb->insts[Lb->ninsts - 2];
  if (lt->op != IR_JMP || lt->target[0] != Hb)
    return false;
  if (lu->op != IR_ADD || !lu->has_dst || lu->dst != o->J || lu->a.kind != IRO_VREG ||
      lu->a.vreg != o->J || lu->b.kind != IRO_IMM || lu->b.imm != 1 || lu->type != f->vregs[o->J].type)
    return false;
  // The inner loop: one back edge in R, its header tests K < bound, K is
  // set to 0 before the loop and incremented in the back-edge block.
  int hb = -1, bsrc = -1;
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    IrInst *bt = &bb->insts[bb->ninsts - 1];
    int ns = bt->op == IR_CBR ? 2 : 1;
    for (int q = 0; q < ns; q++) {
      int t = bt->target[q]->id;
      if (in_r(o, t) && t <= b) {
        if (hb >= 0)
          return false;
        hb = t;
        bsrc = b;
      }
    }
  }
  if (hb < 0 || hb == L)
    return false;
  IrBlock *hbb = f->blocks[hb];
  IrInst *kt = &hbb->insts[hbb->ninsts - 1];
  if (kt->op != IR_CBR || kt->cond != IRC_SLT || kt->a.kind != IRO_VREG || !is_int(f->vregs[kt->a.vreg].type))
    return false;
  o->K = kt->a.vreg;
  o->Kb = kt->b;
  if (o->Kb.kind == IRO_VREG && (o->Kb.vreg >= nv || o->ndef[o->Kb.vreg] != 0))
    return false;
  if (o->Kb.kind != IRO_VREG && o->Kb.kind != IRO_IMM)
    return false;
  if (o->ndef[o->K] != 2 || o->ndefo[o->K] != 0)
    return false;
  // K's definitions: const 0 before the header, add 1 in the back-edge block.
  int nconst = 0, nadd = 0;
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++) {
      IrInst *in = &bb->insts[k];
      if (!in->has_dst || in->dst != o->K)
        continue;
      if (in->op == IR_CONST && in->imm == 0 && b < hb)
        nconst++;
      else if (in->op == IR_ADD && b == bsrc && in->a.kind == IRO_VREG && in->a.vreg == o->K &&
               in->b.kind == IRO_IMM && in->b.imm == 1)
        nadd++;
      else
        return false;
    }
  }
  if (nconst != 1 || nadd != 1)
    return false;
  // Classes. Integer values that feed an address, a condition or J/K stay
  // scalar; other integer values used as data (store values, operands of
  // vector ops) are V128 values. fp values are always V128.
  o->scal[o->J] = o->scal[o->K] = true;
  bool chg = true;
  // Backward: operands of scalar definitions and address/index uses.
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++) {
      IrInst *in = &bb->insts[k];
      if (in->op == IR_LOAD || in->op == IR_STORE) {
        if (in->addr.kind == IRA_VREG) {
          if (in->addr.vreg >= nv || o->ndef[in->addr.vreg] != 0)
            return false;          // the base is an outside pointer
        }
        if (in->addr.has_index && in->addr.index < nv)
          o->scal[in->addr.index] = true;
      }
    }
  }
  int guard = 0;
  while (chg && guard++ < 64) {
    chg = false;
    for (int b = 0; b < o->nb0; b++) {
      if (!o->inR[b])
        continue;
      IrBlock *bb = f->blocks[b];
      for (int k = 0; k < bb->ninsts; k++) {
        IrInst *in = &bb->insts[k];
        if (!in->has_dst || !is_int(f->vregs[in->dst].type) || !o->scal[in->dst])
          continue;
        int **ptrs;
        int n = uses_of(in, &ptrs);
        for (int u = 0; u < n; u++) {
          int v = *ptrs[u];
          if (v < nv && is_int(f->vregs[v].type) && !o->scal[v]) {
            o->scal[v] = true;
            chg = true;
          }
        }
      }
    }
  }
  // Data uses: stores of a value and operands of vector definitions.
  bool *datau = calloc(nv + 1, sizeof(bool));
  chg = true;
  guard = 0;
  while (chg && guard++ < 64) {
    chg = false;
    for (int b = 0; b < o->nb0; b++) {
      if (!o->inR[b])
        continue;
      IrBlock *bb = f->blocks[b];
      for (int k = 0; k < bb->ninsts; k++) {
        IrInst *in = &bb->insts[k];
        bool isdata = false;
        if (in->op == IR_STORE && in->a.kind == IRO_VREG)
          isdata = true;
        else if (in->has_dst && in->op != IR_LOAD && in->op != IR_STORE && in->dst < nv)
          isdata = is_fp_t(f->vregs[in->dst].type) || (is_int(f->vregs[in->dst].type) && !o->scal[in->dst] && datau[in->dst]);
        if (in->op == IR_STORE && in->a.kind == IRO_VREG && in->a.vreg < nv && !datau[in->a.vreg]) {
          datau[in->a.vreg] = true;
          chg = true;
        }
        if (!isdata || in->op == IR_STORE || in->op == IR_LOAD)
          continue;
        int **ptrs;
        int n = uses_of(in, &ptrs);
        for (int u = 0; u < n; u++) {
          int v = *ptrs[u];
          if (v < nv && is_int(f->vregs[v].type) && !datau[v]) {
            datau[v] = true;
            chg = true;
          }
        }
      }
    }
  }
  for (int v = 0; v < nv; v++) {
    IrType t = f->vregs[v].type;
    if (is_fp_t(t))
      o->vec[v] = true;
    else if (is_int(t) && !o->scal[v] && datau[v])
      o->vec[v] = true;
  }
  free(datau);
  // Shape of every R instruction.
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++) {
      IrInst *in = &bb->insts[k];
      if (in->op == IR_CBR || in->op == IR_JMP)
        continue;
      if (in->op == IR_LOAD || in->op == IR_STORE) {
        if (in->is_volatile)
          return false;
        if (in->op == IR_LOAD && in->has_dst && !is_fp_t(f->vregs[in->dst].type) && !o->vec[in->dst])
          return false;
        continue;
      }
      if (!in->has_dst)
        return false;
      if (inst_vec(o, in)) {
        if (!vector_ok(in->op))
          return false;
      } else if (!scalar_ok(in->op) || !is_int(f->vregs[in->dst].type)) {
        return false;
      }
    }
  }
  // Positions: first definition and first use of every vreg in R.
  int pos = 0;
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    o->bbase[b] = pos;
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++, pos++) {
      IrInst *in = &bb->insts[k];
      int **ptrs;
      int n = uses_of(in, &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (v < nv && o->upos[v] < 0)
          o->upos[v] = pos;
      }
      if (in->has_dst && in->dst < nv && o->fpos[in->dst] < 0)
        o->fpos[in->dst] = pos;
    }
  }
  for (int v = 0; v < nv; v++) {
    if (o->ndef[v] == 0)
      continue;
    if (v == o->J || v == o->K)
      continue;
    if (o->ndefo[v] != 0)
      return false;
    if (o->vec[v]) {
      // lanes: a read before the first definition would take the last
      // iteration's value
      if (o->upos[v] >= 0 && o->upos[v] < o->fpos[v])
        return false;
    } else if (o->ndef[v] != 1) {
      return false;
    }
  }
  // Forms of the scalars, in order of R.
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++) {
      IrInst *in = &bb->insts[k];
      if (!in->has_dst || in->dst == o->J || in->dst == o->K)
        continue;
      if (o->vec[in->dst] || is_fp_t(f->vregs[in->dst].type))
        continue;
      if (!is_int(f->vregs[in->dst].type) || in->op == IR_LOAD || in->op == IR_STORE)
        continue;
      o->form[in->dst] = fof_inst(o, in);
      o->fset[in->dst] = true;
    }
  }
  return true;
}

// Accesses (forms and contiguity), splat rules, and checks on vector operands.
static bool splat_ok(OCtx *o, int v) {
  if (o->ndef[v] == 0 || o->vec[v])
    return true;
  IrOperand x = ir_vreg_op(o->f, v);
  Form fv = fopnd(o, &x);
  return fv.ok && fv.aJ == 0;
}

static bool collect_accesses(OCtx *o) {
  IrFunc *f = o->f;
  int nv = o->nv;
  o->nacc = 0;
  o->sz = 0;
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++) {
      IrInst *in = &bb->insts[k];
      if (in->op != IR_LOAD && in->op != IR_STORE)
        continue;
      int64_t sz = size_of_type(in->type);
      if ((sz != 4 && sz != 8) || in->mem_size != sz || in->is_volatile)
        return false;
      if (o->sz == 0)
        o->sz = sz;
      else if (o->sz != sz)
        return false;
      OAcc *a = &o->acc[o->nacc++];
      a->store = in->op == IR_STORE;
      a->blk = b;
      a->pos = k;
      a->addr = in->addr;
      a->type = in->type;
      a->sz = sz;
      Form fx = fconst(0);
      if (in->addr.has_index) {
        IrOperand io = ir_vreg_op(f, in->addr.index);
        Form fi = fopnd(o, &io);
        fx = fscale(&fi, in->addr.scale);
      }
      if (in->addr.kind == IRA_VREG) {
        if (in->addr.vreg >= nv || o->ndef[in->addr.vreg] != 0)
          return false;
        IrOperand bo = ir_vreg_op(f, in->addr.vreg);
        Form fb = fopnd(o, &bo);
        fadd_into(&fx, &fb, 1);
      }
      fx.c0 += in->addr.offset;
      if (!fx.ok)
        return false;
      if (fx.aJ == sz)
        a->contig = true;
      else if (fx.aJ == 0)
        a->contig = false;
      else
        return false;
      if (a->store && !a->contig)
        return false;
      a->f = fx;
      if (a->store) {
        if (in->a.kind != IRO_VREG || !splat_ok(o, in->a.vreg))
          return false;
      } else {
        if (!in->has_dst || !(o->vec[in->dst] || is_fp_t(f->vregs[in->dst].type)))
          return false;
      }
    }
  }
  if (o->nacc == 0 || (o->sz != 4 && o->sz != 8))
    return false;
  o->lanes = (int)(16 / o->sz);
  o->shift = o->sz == 4 ? 2 : 1;
  // Operands of vector operations: same size, and scalars splat-able.
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    for (int k = 0; k < bb->ninsts; k++) {
      IrInst *in = &bb->insts[k];
      if (in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_CBR || in->op == IR_JMP)
        continue;
      if (!in->has_dst || !inst_vec(o, in))
        continue;
      if (size_of_type(in->type) != o->sz)
        return false;
      int **ptrs;
      int n = uses_of(in, &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (v >= nv)
          return false;
        if (size_of_type(f->vregs[v].type) != o->sz)
          return false;
        if (!splat_ok(o, v))
          return false;
      }
    }
  }
  return true;
}

// dst = imm (64-bit constant).
static void iconst(IrBlock *b, int dst, int64_t imm) {
  IrInst *in = put(b, IR_CONST, IRT_I64, dst);
  in->imm = imm;
}

// Materializes a 64-bit value of vreg v (sign-extended when I32).
static int val64(IrFunc *f, IrBlock *b, int v) {
  if (f->vregs[v].type == IRT_I64)
    return v;
  int d = ir_new_vreg(f, IRT_I64, NULL);
  IrInst *in = put(b, IR_SEXT, IRT_I64, d);
  in->a = ir_vreg_op(f, v);
  in->from_type = IRT_I32;
  in->bits = 32;
  return d;
}

// Hull of the byte addresses of access a over the vector part of the nest:
// J in [j0, j0 + nv*lanes - 1], K in [0, bound], outside values at their
// current values. Writes lo and hi (exclusive) vregs.
static void hull(OCtx *o, IrBlock *c, OAcc *a, int e0, int jhi, int *lo_out, int *hi_out) {
  IrFunc *f = o->f;
  int base;
  if (a->addr.kind == IRA_VREG) {
    base = a->addr.vreg;
  } else {
    base = ir_new_vreg(f, IRT_I64, NULL);
    IrInst *ad = put(c, IR_ADDR, IRT_I64, base);
    ad->addr.kind = a->addr.kind;
    ad->addr.slot = a->addr.slot;
    ad->addr.sym = a->addr.sym;
  }
  Form *x = &a->f;
  // Sum of the constant and the outside terms.
  int s = base;
  if (x->c0 != 0) {
    int t = ir_new_vreg(f, IRT_I64, NULL);
    sbin(c, IR_ADD, IRT_I64, t, ir_vreg_op(f, s), ir_imm_op(x->c0, IRT_I64));
    s = t;
  }
  for (int q = 0; q < x->nu; q++) {
    int u = val64(f, c, x->uv[q]);
    if (x->um[q] != 1) {
      int t = ir_new_vreg(f, IRT_I64, NULL);
      sbin(c, IR_MUL, IRT_I64, t, ir_vreg_op(f, u), ir_imm_op(x->um[q], IRT_I64));
      u = t;
    }
    int t = ir_new_vreg(f, IRT_I64, NULL);
    sbin(c, IR_ADD, IRT_I64, t, ir_vreg_op(f, s), ir_vreg_op(f, u));
    s = t;
  }
  int lo = s, hi = s;
  if (x->aJ != 0) {
    int pl = ir_new_vreg(f, IRT_I64, NULL), ph = ir_new_vreg(f, IRT_I64, NULL);
    sbin(c, IR_MUL, IRT_I64, pl, ir_vreg_op(f, e0), ir_imm_op(x->aJ, IRT_I64));
    sbin(c, IR_MUL, IRT_I64, ph, ir_vreg_op(f, jhi), ir_imm_op(x->aJ, IRT_I64));
    int l2 = ir_new_vreg(f, IRT_I64, NULL), h2 = ir_new_vreg(f, IRT_I64, NULL);
    sbin(c, IR_ADD, IRT_I64, l2, ir_vreg_op(f, lo), ir_vreg_op(f, pl));
    sbin(c, IR_ADD, IRT_I64, h2, ir_vreg_op(f, hi), ir_vreg_op(f, ph));
    lo = l2;
    hi = h2;
  }
  if (x->aK != 0) {
    // K in [0, bound]: p = coefficient * bound; min(0, p) and max(0, p).
    int cv = ir_new_vreg(f, IRT_I64, NULL);
    if (x->kv >= 0) {
      int kvv = val64(f, c, x->kv);
      sbin(c, IR_MUL, IRT_I64, cv, ir_vreg_op(f, kvv), ir_imm_op(x->aK, IRT_I64));
    } else {
      iconst(c, cv, x->aK);
    }
    int bnd;
    if (o->Kb.kind == IRO_IMM) {
      bnd = ir_new_vreg(f, IRT_I64, NULL);
      iconst(c, bnd, o->Kb.imm);
    } else {
      bnd = val64(f, c, o->Kb.vreg);
    }
    int p = ir_new_vreg(f, IRT_I64, NULL);
    sbin(c, IR_MUL, IRT_I64, p, ir_vreg_op(f, cv), ir_vreg_op(f, bnd));
    int sg = ir_new_vreg(f, IRT_I64, NULL), mn = ir_new_vreg(f, IRT_I64, NULL), mx = ir_new_vreg(f, IRT_I64, NULL);
    sbin(c, IR_SAR, IRT_I64, sg, ir_vreg_op(f, p), ir_imm_op(63, IRT_I64));
    sbin(c, IR_AND, IRT_I64, mn, ir_vreg_op(f, p), ir_vreg_op(f, sg));
    sbin(c, IR_SUB, IRT_I64, mx, ir_vreg_op(f, p), ir_vreg_op(f, mn));
    int l2 = ir_new_vreg(f, IRT_I64, NULL), h2 = ir_new_vreg(f, IRT_I64, NULL);
    sbin(c, IR_ADD, IRT_I64, l2, ir_vreg_op(f, lo), ir_vreg_op(f, mn));
    sbin(c, IR_ADD, IRT_I64, h2, ir_vreg_op(f, hi), ir_vreg_op(f, mx));
    lo = l2;
    hi = h2;
  }
  int h3 = ir_new_vreg(f, IRT_I64, NULL);
  sbin(c, IR_ADD, IRT_I64, h3, ir_vreg_op(f, hi), ir_imm_op(a->sz, IRT_I64));
  *lo_out = lo;
  *hi_out = h3;
}

// Vector operand of lane type `lane` for value x, for the clone at `out`.
static int oV(OCtx *o, IrBlock *out, IrOperand *x, IrType lane) {
  IrFunc *f = o->f;
  if (x->kind == IRO_IMM) {
    if (is_fp_t(lane))
      return -1;
    int d = ir_new_vreg(f, IRT_V128, NULL);
    vsplat(o->pre, d, lane, ir_imm_op(x->imm, lane));
    return d;
  }
  if (x->kind != IRO_VREG)
    return -1;
  int v = x->vreg;
  if (o->ndef[v] == 0) {
    // value fixed over R: one splat in PRE
    if (o->vsp[v] < 0) {
      int d = ir_new_vreg(f, IRT_V128, NULL);
      vsplat(o->pre, d, lane, ir_vreg_op(f, v));
      o->vsp[v] = d;
    }
    return o->vsp[v];
  }
  if (o->vec[v]) {
    if (o->vmap[v] < 0)
      return -1;
    return o->vmap[v];
  }
  int d = ir_new_vreg(f, IRT_V128, NULL);
  vsplat(out, d, lane, ir_vreg_op(f, v));
  return d;
}

static int ovdst(OCtx *o, int v) {
  if (o->vmap[v] < 0)
    o->vmap[v] = ir_new_vreg(o->f, IRT_V128, NULL);
  return o->vmap[v];
}

static OAcc *acc_at(OCtx *o, int b, int k) {
  for (int q = 0; q < o->nacc; q++)
    if (o->acc[q].blk == b && o->acc[q].pos == k)
      return &o->acc[q];
  return NULL;
}

static bool vbin_op(IrOp op) {
  switch (op) {
  case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR: case IR_MUL:
  case IR_SHL: case IR_SAR: case IR_SHR: case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV:
    return true;
  default:
    return false;
  }
}

// Translates one instruction of R (block b) into the clone `out`.
static bool xl_inst(OCtx *o, IrBlock *out, IrInst *in, int b, int k) {
  IrFunc *f = o->f;
  if (in->op == IR_LOAD) {
    OAcc *a = acc_at(o, b, k);
    if (!a || !in->has_dst)
      return false;
    if (a->contig) {
      IrInst *d = put(out, IR_VLOAD, IRT_V128, ovdst(o, in->dst));
      d->lane = in->type;
      d->addr = in->addr;
    } else {
      int t = ir_new_vreg(f, in->type, NULL);
      IrInst *ld = ir_append(out, IR_LOAD);
      *ld = *in;
      ld->has_dst = true;
      ld->dst = t;
      IrInst *sp = put(out, IR_VSPLAT, IRT_V128, ovdst(o, in->dst));
      sp->lane = in->type;
      sp->a = ir_vreg_op(f, t);
    }
    return true;
  }
  if (in->op == IR_STORE) {
    OAcc *a = acc_at(o, b, k);
    if (!a || !a->contig)
      return false;
    int val = oV(o, out, &in->a, in->type);
    if (val < 0)
      return false;
    IrInst *d = put(out, IR_VSTORE, IRT_V128, -1);
    d->lane = in->type;
    d->a = ir_vreg_op(f, val);
    d->addr = in->addr;
    return true;
  }
  if (!in->has_dst || !inst_vec(o, in)) {
    IrInst *d = ir_append(out, in->op);
    *d = *in;
    ir_own_args(d);
    return true;
  }
  int dv = in->dst;
  switch (in->op) {
  case IR_CONST:
    if (is_fp_t(in->type)) {
      int t = ir_new_vreg(f, in->type, NULL);
      IrInst *c = put(out, IR_CONST, in->type, t);
      c->fimm = in->fimm;
      IrInst *sp = put(out, IR_VSPLAT, IRT_V128, ovdst(o, dv));
      sp->lane = in->type;
      sp->a = ir_vreg_op(f, t);
    } else {
      IrInst *sp = put(out, IR_VSPLAT, IRT_V128, ovdst(o, dv));
      sp->lane = in->type;
      sp->a = ir_imm_op(in->imm, in->type);
    }
    return true;
  case IR_MOV: {
    int a = oV(o, out, &in->a, in->type);
    if (a < 0)
      return false;
    IrInst *d = put(out, IR_MOV, IRT_V128, ovdst(o, dv));
    d->a = ir_vreg_op(f, a);
    return true;
  }
  default:
    break;
  }
  if (!vbin_op(in->op) || (in->op == IR_MUL && in->type == IRT_I64))
    return false;
  int a = oV(o, out, &in->a, in->type);
  if (a < 0)
    return false;
  IrOperand bo;
  if (in->op == IR_SHL || in->op == IR_SAR || in->op == IR_SHR) {
    if (in->b.kind != IRO_IMM)
      return false;
    bo = in->b;
  } else {
    int bb = oV(o, out, &in->b, in->type);
    if (bb < 0)
      return false;
    bo = ir_vreg_op(f, bb);
  }
  vbin(out, ovdst(o, dv), in->type, in->op, a, bo, f);
  return true;
}

// Builds C1, C2, PRE, the clone of R and EX (see the file comment). false
// when the vector form cannot be built; the caller then rolls back.
// The frame slot that an address is in, or -1 if it is not known to be in one.
static int slot_of_vreg(IrFunc *f, int v, int depth) {
  IrInst *def = NULL;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if (!in->has_dst || in->dst != v)
        continue;
      if (def)
        return -1;
      def = in;
    }
  if (!def)
    return -1;
  if (def->op == IR_ADDR)
    return def->addr.kind == IRA_SLOT ? def->addr.slot
           : def->addr.kind == IRA_VREG && depth ? slot_of_vreg(f, def->addr.vreg, depth - 1) : -1;
  if (!depth || (def->op != IR_ADD && def->op != IR_MOV))
    return -1;
  int s = def->a.kind == IRO_VREG ? slot_of_vreg(f, def->a.vreg, depth - 1) : -1;
  if (s < 0 && def->op == IR_ADD && def->b.kind == IRO_VREG)
    s = slot_of_vreg(f, def->b.vreg, depth - 1);
  return s;
}

static bool other_slots(OCtx *o, OAcc *x, OAcc *y) {
  int a = x->addr.kind == IRA_SLOT ? x->addr.slot : x->addr.kind == IRA_VREG ? slot_of_vreg(o->f, x->addr.vreg, 3) : -1;
  int b = y->addr.kind == IRA_SLOT ? y->addr.slot : y->addr.kind == IRA_VREG ? slot_of_vreg(o->f, y->addr.vreg, 3) : -1;
  return a >= 0 && b >= 0 && a != b;
}

// The number of iterations if J starts and ends at constants, else -1.
static int64_t const_trips(OCtx *o) {
  IrFunc *f = o->f;
  int64_t start = 0;
  bool any = false;
  if (o->Jb.kind != IRO_IMM)
    return -1;
  for (int b = 0; b < o->nb0; b++)
    for (int k = 0; !o->inR[b] && k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if (!in->has_dst || in->dst != o->J)
        continue;
      if (in->op != IR_CONST || (any && in->imm != start))
        return -1;
      start = in->imm;
      any = true;
    }
  int64_t end = f->vregs[o->J].type == IRT_I32 ? (int32_t)o->Jb.imm : o->Jb.imm;
  return any && start >= 0 && end > start ? end - start : -1;
}

static bool build_outer(OCtx *o) {
  IrFunc *f = o->f;
  IrBlock *Hb = f->blocks[o->H];
  IrType ct = f->vregs[o->J].type;
  int nb0 = o->nb0;

  o->c1 = ir_new_block(f);
  o->c2 = ir_new_block(f);
  o->pre = ir_new_block(f);
  o->ex = ir_new_block(f);
  o->clone = calloc(nb0 + 1, sizeof(IrBlock *));
  for (int b = 0; b < nb0; b++)
    if (o->inR[b])
      o->clone[b] = ir_new_block(f);

  // C1: T = bound - J (64-bit); nv = T >> shift; cbr nv != 0 -> C2, E.
  int e0 = val64(f, o->c1, o->J);
  int T = ir_new_vreg(f, IRT_I64, NULL);
  if (o->Jb.kind == IRO_VREG) {
    int en = val64(f, o->c1, o->Jb.vreg);
    sbin(o->c1, IR_SUB, IRT_I64, T, ir_vreg_op(f, en), ir_vreg_op(f, e0));
  } else {
    int64_t nimm = ct == IRT_I32 ? (int64_t)(int32_t)o->Jb.imm : o->Jb.imm;
    int nb = ir_new_vreg(f, IRT_I64, NULL);
    iconst(o->c1, nb, nimm);
    sbin(o->c1, IR_SUB, IRT_I64, T, ir_vreg_op(f, nb), ir_vreg_op(f, e0));
  }
  o->nvc = ir_new_vreg(f, IRT_I64, NULL);
  sbin(o->c1, IR_SHR, IRT_I64, o->nvc, ir_vreg_op(f, T), ir_imm_op(o->shift, IRT_I64));
  {
    IrInst *br = put(o->c1, IR_CBR, IRT_I64, -1);
    br->cond = IRC_NE;
    br->a = ir_vreg_op(f, o->nvc);
    br->b = ir_imm_op(0, IRT_I64);
    br->target[0] = o->c2;
    br->target[1] = f->blocks[o->E];
  }

  // C2: hulls over the vector part of the nest; every store must be disjoint
  // from every other access.
  int jhi = ir_new_vreg(f, IRT_I64, NULL);
  {
    int sh = ir_new_vreg(f, IRT_I64, NULL);
    sbin(o->c2, IR_SHL, IRT_I64, sh, ir_vreg_op(f, o->nvc), ir_imm_op(o->shift, IRT_I64));
    int t = ir_new_vreg(f, IRT_I64, NULL);
    sbin(o->c2, IR_ADD, IRT_I64, t, ir_vreg_op(f, e0), ir_vreg_op(f, sh));
    sbin(o->c2, IR_SUB, IRT_I64, jhi, ir_vreg_op(f, t), ir_imm_op(1, IRT_I64));
  }
  int ok = -1;
  int *lo = malloc(sizeof(int) * (o->nacc + 1)), *hi = malloc(sizeof(int) * (o->nacc + 1));
  for (int q = 0; q < o->nacc; q++)
    hull(o, o->c2, &o->acc[q], e0, jhi, &lo[q], &hi[q]);
  for (int s = 0; s < o->nacc; s++) {
    if (!o->acc[s].store)
      continue;
    for (int m = 0; m < o->nacc; m++) {
      if (m == s || other_slots(o, &o->acc[s], &o->acc[m]))
        continue;
      int c1v = ir_new_vreg(f, IRT_I32, NULL), c2v = ir_new_vreg(f, IRT_I32, NULL);
      int dis = ir_new_vreg(f, IRT_I32, NULL);
      cmp_into(o->c2, IRC_ULE, IRT_I64, c1v, ir_vreg_op(f, hi[s]), ir_vreg_op(f, lo[m]));
      cmp_into(o->c2, IRC_ULE, IRT_I64, c2v, ir_vreg_op(f, hi[m]), ir_vreg_op(f, lo[s]));
      sbin(o->c2, IR_OR, IRT_I32, dis, ir_vreg_op(f, c1v), ir_vreg_op(f, c2v));
      if (ok < 0) {
        ok = dis;
      } else {
        int n2 = ir_new_vreg(f, IRT_I32, NULL);
        sbin(o->c2, IR_AND, IRT_I32, n2, ir_vreg_op(f, ok), ir_vreg_op(f, dis));
        ok = n2;
      }
    }
  }
  free(lo);
  free(hi);
  if (ok < 0) {
    IrInst *j = put(o->c2, IR_JMP, IRT_I64, -1);
    j->target[0] = o->pre;
    // Nothing to test, and no remainder: J has its first value in C1.
    int64_t trips = const_trips(o);
    if (trips > 0 && !(trips & (((int64_t)1 << o->shift) - 1))) {
      o->c1->ninsts = 0;
      iconst(o->c1, o->nvc, trips >> o->shift);
      put(o->c1, IR_JMP, IRT_I64, -1)->target[0] = o->pre;
    }
  } else {
    IrInst *br = put(o->c2, IR_BR, IRT_I32, -1);
    br->a = ir_vreg_op(f, ok);
    br->target[0] = o->pre;
    br->target[1] = f->blocks[o->E];
  }

  // Clones of R, in block order; J advances by the lanes, cnt counts groups.
  o->cnt = ir_new_vreg(f, IRT_I64, NULL);
  int nseq = 0;
  IrBlock **seq = malloc(sizeof(IrBlock *) * (nb0 + 1));
  for (int b = 0; b < nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *src = f->blocks[b];
    IrBlock *dst = o->clone[b];
    seq[nseq++] = dst;
    for (int k = 0; k < src->ninsts; k++) {
      IrInst *in = &src->insts[k];
      if (in->op == IR_JMP || in->op == IR_CBR) {
        if (b == o->L && k == src->ninsts - 1)
          continue;      // the latch jump: replaced below
        IrInst *d = ir_append(dst, in->op);
        *d = *in;
        ir_own_args(d);
        int nt = in->op == IR_CBR ? 2 : 1;
        for (int q = 0; q < nt; q++) {
          int t = in->target[q]->id;
          if (!o->inR[t]) {
            free(seq);
            return false;
          }
          d->target[q] = o->clone[t];
        }
        continue;
      }
      if (b == o->L && k == src->ninsts - 2) {
        // J advances by the lane count
        IrInst *d = put(dst, IR_ADD, ct, o->J);
        d->a = ir_vreg_op(f, o->J);
        d->b = ir_imm_op(o->lanes, ct);
        continue;
      }
      if (!xl_inst(o, dst, in, b, k)) {
        free(seq);
        return false;
      }
    }
    if (b == o->L) {
      IrInst *d = put(dst, IR_SUB, IRT_I64, o->cnt);
      d->a = ir_vreg_op(f, o->cnt);
      d->b = ir_imm_op(1, IRT_I64);
      IrInst *br = put(dst, IR_CBR, IRT_I64, -1);
      br->cond = IRC_NE;
      br->a = ir_vreg_op(f, o->cnt);
      br->b = ir_imm_op(0, IRT_I64);
      br->target[0] = o->clone[o->E];
      br->target[1] = o->ex;
    }
  }
  // The latch must be the last block of R in order (the EX exit comes from it).
  if (seq[nseq - 1] != o->clone[o->L]) {
    free(seq);
    return false;
  }
  // PRE: cnt = nv; jump into the clone.
  {
    IrInst *m = put(o->pre, IR_MOV, IRT_I64, o->cnt);
    m->a = ir_vreg_op(f, o->nvc);
    IrInst *j = put(o->pre, IR_JMP, IRT_I64, -1);
    j->target[0] = o->clone[o->E];
  }
  // EX: back to H (the header test runs the scalar remainder).
  {
    IrInst *j = put(o->ex, IR_JMP, IRT_I64, -1);
    j->target[0] = Hb;
  }
  // Cost model over the clone (pressure and the x86 rules).
  bool cost = vec_cost_blocks(f, seq, nseq);
  free(seq);
  return cost;
}

// Fresh scalar vregs for the clone of R. The clone first shares R's vreg
// numbers, so a counter such as the inner loop's k would have two in-loop
// definitions (one per copy) and the IV pass would leave both loops alone.
// Every scalar vreg defined in the clone gets a new number there; where the
// old one is live into the clone (at PRE) or live out of it (at EX), a copy
// joins the two. The clone is entered only through PRE and left only through
// EX, so these copies keep every value as it was.
static void rename_clone(OCtx *o) {
  IrFunc *f = o->f;
  int nb = f->nblocks, nv = f->nvregs, w = (nv + 64) / 64;
  uint64_t *in = calloc((size_t)nb * w, sizeof(uint64_t));
  uint64_t *gen = calloc((size_t)nb * w, sizeof(uint64_t));
  uint64_t *kill = calloc((size_t)nb * w, sizeof(uint64_t));
  for (int b = 0; b < nb; b++) {
    IrBlock *blk = f->blocks[b];
    uint64_t *g = gen + (size_t)b * w, *k = kill + (size_t)b * w;
    for (int i = 0; i < blk->ninsts; i++) {
      int **ptrs;
      int n = uses_of(&blk->insts[i], &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (!((k[v >> 6] >> (v & 63)) & 1))
          g[v >> 6] |= (uint64_t)1 << (v & 63);
      }
      int d = ir_inst_def(&blk->insts[i]);
      if (d >= 0)
        k[d >> 6] |= (uint64_t)1 << (d & 63);
    }
  }
  for (bool ch = true; ch;) {
    ch = false;
    for (int b = nb - 1; b >= 0; b--) {
      IrBlock *blk = f->blocks[b];
      uint64_t *li = in + (size_t)b * w;
      for (int j = 0; j < w; j++) {
        uint64_t out = 0;
        for (int s = 0; s < blk->nsuccs; s++)
          out |= in[(size_t)blk->succs[s]->id * w + j];
        uint64_t nw = gen[(size_t)b * w + j] | (out & ~kill[(size_t)b * w + j]);
        if (nw != li[j]) {
          li[j] = nw;
          ch = true;
        }
      }
    }
  }
  int *map = calloc(nv + 1, sizeof(int));
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *blk = o->clone[b];
    for (int i = 0; i < blk->ninsts; i++) {
      int d = ir_inst_def(&blk->insts[i]);
      if (d > 0 && d < o->nv && !map[d] && !irt_is_vec(f->vregs[d].type))
        map[d] = ir_new_vreg(f, f->vregs[d].type, NULL);
    }
  }
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *blk = o->clone[b];
    for (int i = 0; i < blk->ninsts; i++) {
      IrInst *x = &blk->insts[i];
      int **ptrs;
      int n = uses_of(x, &ptrs);
      for (int u = 0; u < n; u++)
        if (*ptrs[u] < o->nv && map[*ptrs[u]])
          *ptrs[u] = map[*ptrs[u]];
      if (x->has_dst && x->dst < o->nv && map[x->dst])
        x->dst = map[x->dst];
    }
  }
  // Copies: into the clone before PRE's jump, out of it before EX's jump.
  uint64_t *lpre = in + (size_t)o->clone[o->E]->id * w;
  uint64_t *lex = in + (size_t)o->ex->id * w;
  IrBlock *ends[2] = {o->pre, o->ex};
  for (int e = 0; e < 2; e++) {
    IrBlock *blk = ends[e];
    IrInst term = blk->insts[blk->ninsts - 1];
    blk->ninsts--;
    for (int v = 1; v < o->nv; v++) {
      if (!map[v])
        continue;
      uint64_t *l = e == 0 ? lpre : lex;
      if (!((l[v >> 6] >> (v & 63)) & 1))
        continue;
      IrType t = f->vregs[v].type;
      IrInst *m = put(blk, IR_MOV, t, e == 0 ? map[v] : v);
      m->a = ir_vreg_op(f, e == 0 ? v : map[v]);
    }
    IrInst *d = ir_append(blk, term.op);
    *d = term;
  }
  free(map);
  free(in);
  free(gen);
  free(kill);
}

// The outer-loop vectorizer. Runs on the first optimization's output (see
// ir_optimize); the optimizer then runs again over the result.
// The base of an address must come from outside the loops, but that of a row of
// `a[k][j]` is a + k * 32. [b + x * s] with b = p + q computed in R becomes
// [p + t] with t = q + x * s. False if there is nothing to do; else the old
// instructions of R are in *old, by block.
static bool move_bases_out(OCtx *o, IrInst ***old, int **oldn) {
  IrFunc *f = o->f;
  int nv = f->nvregs;
  int *ndef = calloc(nv + 1, sizeof(int));
  IrInst **def = calloc(nv + 1, sizeof(IrInst *));
  *old = NULL;
  for (int b = 0; b < o->nb0; b++)
    for (int k = 0; o->inR[b] && k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if (in->has_dst) {
        ndef[in->dst]++;
        def[in->dst] = in;
      }
    }
  for (int b = 0; b < o->nb0; b++) {
    if (!o->inR[b])
      continue;
    IrBlock *bb = f->blocks[b];
    bool any = false;
    IrBlock nw = {0};
    for (int k = 0; k < bb->ninsts; k++) {
      IrInst in = bb->insts[k];
      IrAddr *ad = &in.addr;
      while ((in.op == IR_LOAD || in.op == IR_STORE) && ad->kind == IRA_VREG && ndef[ad->vreg] == 1) {
        IrInst *d = def[ad->vreg];
        if (d->op != IR_ADD || d->type != IRT_I64 || d->a.kind != IRO_VREG || d->b.kind != IRO_VREG)
          break;
        IrOperand p = d->a, q = d->b;
        if (ndef[p.vreg] && !ndef[q.vreg])
          p = d->b, q = d->a;
        if (ndef[p.vreg] || ndef[q.vreg] != 1)
          break;
        int t = q.vreg;
        if (ad->has_index) {
          int x = ad->index;
          if (ad->scale != 1) {
            x = ir_new_vreg(f, IRT_I64, NULL);
            sbin(&nw, IR_SHL, IRT_I64, x, ir_vreg_op(f, ad->index), ir_imm_op(ad->scale == 8 ? 3 : ad->scale / 2, IRT_I64));
          }
          t = ir_new_vreg(f, IRT_I64, NULL);
          sbin(&nw, IR_ADD, IRT_I64, t, q, ir_vreg_op(f, x));
        }
        ad->vreg = p.vreg;
        ad->has_index = true;
        ad->index = t;
        ad->scale = 1;
        any = true;
      }
      *ir_append(&nw, in.op) = in;
    }
    if (!any) {
      free(nw.insts);
      continue;
    }
    if (!*old) {
      *old = calloc(o->nb0, sizeof(IrInst *));
      *oldn = calloc(o->nb0, sizeof(int));
    }
    (*old)[b] = bb->insts;
    (*oldn)[b] = bb->ninsts;
    bb->insts = nw.insts;
    bb->ninsts = nw.ninsts;
    bb->cap = nw.cap;
  }
  free(ndef);
  free(def);
  return *old != NULL;
}

bool ir_vectorize_outer(IrFunc *f, int level) {
  if (opt_dump_ir) {
    fprintf(stderr, "; before outer vectorization\n");
    ir_print(f, stderr);
  }
  if (level < 2 || f->nblocks < 4 || !vec_gate())
    return false;
  ir_compute_cfg(f);
  int nb0 = f->nblocks;
  bool changed = false;
  for (int H = 0; H < nb0; H++) {
    OCtx o;
    memset(&o, 0, sizeof o);
    o.f = f;
    o.nb0 = nb0;
    o.nv = f->nvregs;
    if (!find_region(&o, H))
      continue;
    IrInst **old;
    int *oldn = NULL;
    bool moved = move_bases_out(&o, &old, &oldn);
    int nv = o.nv = f->nvregs;
    o.ndef = calloc(nv + 1, sizeof(int));
    o.ndefo = calloc(nv + 1, sizeof(int));
    o.scal = calloc(nv + 1, sizeof(bool));
    o.vec = calloc(nv + 1, sizeof(bool));
    o.form = calloc(nv + 1, sizeof(Form));
    o.fset = calloc(nv + 1, sizeof(bool));
    o.vmap = calloc(nv + 1, sizeof(int));
    o.vsp = calloc(nv + 1, sizeof(int));
    o.fpos = calloc(nv + 1, sizeof(int));
    o.upos = calloc(nv + 1, sizeof(int));
    o.bbase = calloc(nb0 + 1, sizeof(int));
    o.acc = calloc(4096, sizeof(OAcc));
    int nb_old = f->nblocks;
    bool ok = analyze_outer(&o) && collect_accesses(&o);
    if (ok) {
      ok = build_outer(&o);
      if (ok) {
        f->blocks[H]->insts[f->blocks[H]->ninsts - 1].target[0] = o.c1;
        ir_compute_cfg(f);
        rename_clone(&o);
      } else {
        rollback(f, nb_old);
      }
    }
    if (moved) {
      for (int b = 0; b < nb0; b++)
        if (old[b] && ok) {
          free(old[b]);
        } else if (old[b]) {
          IrBlock *bb = f->blocks[b];
          free(bb->insts);
          bb->insts = old[b];
          bb->ninsts = bb->cap = oldn[b];
        }
      free(old);
      free(oldn);
    }
    if (ok) {
      changed = true;
      ir_compute_cfg(f);
      if (opt_dump_ir) {
        fprintf(stderr, "; after outer vectorization\n");
        ir_print(f, stderr);
      }
    }
    free(o.ndef);
    free(o.ndefo);
    free(o.scal);
    free(o.vec);
    free(o.form);
    free(o.fset);
    free(o.vmap);
    free(o.vsp);
    free(o.fpos);
    free(o.upos);
    free(o.bbase);
    free(o.acc);
    free(o.clone);
    free(o.inR);
    if (ok)
      break;       // one nest per call; the blocks just added are not candidates
  }
  return changed;
}
