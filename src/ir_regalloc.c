// ir_regalloc.c - liveness and linear-scan register allocation (see ir.h).
//
// Positions. Instruction k of the function, counted in block layout order,
// has position 2*k: its uses are read at 2*k and its result is written at
// 2*k+1. A block whose first instruction is k0 and that has n instructions
// spans [2*k0, 2*(k0+n)-1]. Live-in at a block means the interval reaches
// the block start; live-out means it reaches the block end.
//
// Live ranges. Each vreg has a sorted list of disjoint, inclusive ranges of
// positions, computed from the exact per-block liveness (a backward walk per
// block). A point is in a vreg's ranges iff the vreg is live there, or the
// vreg is defined there (a dead definition is a one-position range). Holes
// are the gaps between ranges. Two vregs may share a register iff their
// range lists are disjoint, so a vreg whose hull covers another's value but
// which is not itself live there does not block it. Loops need no special
// case: a value live around a back edge is live in every block the liveness
// fixpoint puts it in.
//
// An operand whose range ends at 2*k does not overlap a result whose range
// starts at 2*k+1, so the result may take the operand's register (emitters
// handle that case).
//
// Calls. A vreg crosses the call at position c when one of its ranges [s,e]
// has s <= c and e > c+1: it is live both into the call and after its result.
// It is neither only an argument (e == c) nor only the result (s == c+1).
// Such a vreg may only get a callee-saved register (or a spill slot). A
// vreg that is live only around a call in a hole does not cross it.
// An aggregate-returning call writes its result through operand b after it
// returns, so b's range is extended past the call (see ir.h, IR_CALL).
// A V128 vreg never gets a callee-saved register (SysV has none for xmm, and
// AAPCS64 keeps only the low 64 bits of v8-v15), so a V128 that crosses a
// call is spilled up front and takes no register at all.
//
// Hints. For dst = mov src, and for two-address-like ops (dst = op(src, x),
// and dst = op(x, src) for commutative ops; IR_VBIN takes only its a
// operand), dst prefers src's register. The
// hint is used when src already has a register and dst's ranges are free in
// it (which is the usual case when src dies at the instruction).
//
// Allocation. Linear scan over the vregs sorted by their first position,
// with separate integer and fp pools. Each register keeps the sorted list of
// occupied ranges of the vregs assigned to it. For a vreg, in order: its
// hint's register; the first register whose occupancy is free (a vreg that
// does not cross a call takes a caller-saved one before any callee-saved
// one; the target's pool order does not matter otherwise); otherwise, among
// the registers it may use, the one whose conflicting vregs are lightest.
// If every conflicting vreg there is lighter than the current one, they are
// spilled and the current one takes the register; else the current one is
// spilled.
//
// Spill weight. A vreg's weight is num / len, where num is the sum of
// 10^min(loop_depth,4) over its references and len is the number of positions
// it is live (the sum of its range lengths). Values that are used only
// outside loops, or are live across a loop without being used in it, are
// light and get spilled first. Weights are compared exactly with cross
// products. Spill slots are shared by spilled vregs whose ranges are
// disjoint.
//
// Cost: liveness is a bitset fixpoint, O(passes * blocks * vregs / 64). The
// ranges are O(total live-in and live-out bits); occupancy checks are
// O(ranges * log(occupied ranges)) per register tried.

#include "ir.h"

typedef struct {
  int64_t s, e;     // inclusive positions
} Rng;

typedef struct {
  bool ref;          // some instruction defines or uses it
  bool fp;
  bool crosses;      // live across an IR_CALL (see the file comment)
  bool vec;          // IRT_V128: 16-byte value, never in a callee-saved register
  bool spilled;
  int reg;           // allocated register, or -1
  int slot;          // spilled: index into IrFunc.slots
  int hint;          // vreg whose register this one prefers, or -1
  Rng *r;            // live ranges: sorted by s, disjoint, merged
  int nr, capr;
  int64_t start, end;  // first and last position (ordering only)
  int64_t len;         // positions covered by r
  int64_t num;         // spill weight numerator
} Iv;

// One occupied range of a register (or spill slot): the vreg that holds it.
typedef struct {
  int64_t s, e;
  int v;
} Occ;

typedef struct {
  Occ *a;
  int n, cap;        // sorted by s; disjoint, so also sorted by e
} Occs;

static const int64_t pow10_tab[5] = {1, 10, 100, 1000, 10000};

static inline bool bit_get(const uint64_t *s, int v) { return (s[v >> 6] >> (v & 63)) & 1; }
static inline void bit_set(uint64_t *s, int v) { s[v >> 6] |= (uint64_t)1 << (v & 63); }

static void add_range(Iv *x, int64_t s, int64_t e) {
  if (x->nr == x->capr) {
    x->capr = x->capr ? 2 * x->capr : 4;
    x->r = realloc(x->r, sizeof(Rng) * x->capr);
  }
  x->r[x->nr].s = s;
  x->r[x->nr].e = e;
  x->nr++;
}

static int cmp_rng(const void *a, const void *b) {
  const Rng *x = a, *y = b;
  if (x->s != y->s)
    return x->s < y->s ? -1 : 1;
  return 0;
}

// Sorts and merges overlapping ranges, and sets start, end and len.
static void finish_ranges(Iv *x) {
  qsort(x->r, x->nr, sizeof(Rng), cmp_rng);
  int k = 0;
  for (int i = 0; i < x->nr; i++) {
    if (k > 0 && x->r[i].s <= x->r[k - 1].e) {
      if (x->r[i].e > x->r[k - 1].e)
        x->r[k - 1].e = x->r[i].e;
    } else {
      x->r[k++] = x->r[i];
    }
  }
  x->nr = k;
  x->len = 0;
  for (int i = 0; i < k; i++)
    x->len += x->r[i].e - x->r[i].s + 1;
  x->start = x->r[0].s;
  x->end = x->r[k - 1].e;
}

// Vreg operands of an instruction, as pointers into it. The count includes
// every operand (call arguments can exceed IR_MAX_USES); the buffer is
// shared, so the caller must finish with it before the next call.
static int **use_ptrs;
static int use_cap;

static int inst_uses(IrInst *in, int ***ptrs) {
  int n = ir_inst_uses(in, NULL, 0);
  if (n > use_cap) {
    use_cap = n * 2;
    use_ptrs = realloc(use_ptrs, sizeof(int *) * use_cap);
  }
  ir_inst_uses(in, use_ptrs, n);
  *ptrs = use_ptrs;
  return n;
}

// x has a lower spill weight than y: num_x / len_x < num_y / len_y.
static bool weight_less(const Iv *x, const Iv *y) {
  return x->num * y->len < y->num * x->len;
}

static bool is_callee_saved(const IrTarget *t, int reg, bool fp) {
  return t->callee_saved && t->callee_saved(reg, fp);
}

// May c be given reg? A value that crosses a call needs a callee-saved
// register; a V128 never gets one (its upper 64 bits are not preserved).
static bool may_hold(const IrTarget *t, int reg, const Iv *c) {
  bool cs = is_callee_saved(t, reg, c->fp);
  if (cs && c->vec)
    return false;
  return c->crosses ? cs : true;
}

// --- Occupancy of registers and spill slots -----------------------------

// Index of the first occupied range that ends at or after s.
static int occ_lower(const Occs *o, int64_t s) {
  int lo = 0, hi = o->n;
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if (o->a[mid].e < s)
      lo = mid + 1;
    else
      hi = mid;
  }
  return lo;
}

static bool occ_free(const Occs *o, const Iv *c) {
  for (int i = 0; i < c->nr; i++) {
    int k = occ_lower(o, c->r[i].s);
    if (k < o->n && o->a[k].s <= c->r[i].e)
      return false;
  }
  return true;
}

// Distinct vregs whose occupied ranges overlap c's. Returns how many; they
// are written to out. mark[] must hold no value equal to stamp.
static int occ_victims(const Occs *o, const Iv *c, int *mark, int stamp, int *out) {
  int n = 0;
  for (int i = 0; i < c->nr; i++) {
    for (int k = occ_lower(o, c->r[i].s); k < o->n && o->a[k].s <= c->r[i].e; k++) {
      int v = o->a[k].v;
      if (mark[v] != stamp) {
        mark[v] = stamp;
        out[n++] = v;
      }
    }
  }
  return n;
}

static void occ_add(Occs *o, const Iv *c, int v) {
  for (int i = 0; i < c->nr; i++) {
    if (o->n == o->cap) {
      o->cap = o->cap ? 2 * o->cap : 8;
      o->a = realloc(o->a, sizeof(Occ) * o->cap);
    }
    int k = occ_lower(o, c->r[i].s);
    memmove(&o->a[k + 1], &o->a[k], sizeof(Occ) * (o->n - k));
    o->a[k].s = c->r[i].s;
    o->a[k].e = c->r[i].e;
    o->a[k].v = v;
    o->n++;
  }
}

static void occ_remove(Occs *o, int v) {
  int k = 0;
  for (int i = 0; i < o->n; i++)
    if (o->a[i].v != v)
      o->a[k++] = o->a[i];
  o->n = k;
}

static int pool_index(const int *pool, int n, int reg) {
  for (int i = 0; i < n; i++)
    if (pool[i] == reg)
      return i;
  return -1;
}

// The first pool index whose register is free for c and allowed for it. An
// interval that does not cross a call takes a caller-saved register when one
// is free, whatever the order of the pool; a callee-saved one (which costs a
// save and restore) only when none is. Returns -1 when none is free.
static int first_free(const IrTarget *t, const int *pool, int npool, const Occs *occ,
                      const Iv *c) {
  for (int pass = c->crosses ? 1 : 0; pass < 2; pass++)
    for (int p = 0; p < npool; p++) {
      int reg = pool[p];
      if (!may_hold(t, reg, c))
        continue;
      if (pass == 0 && is_callee_saved(t, reg, c->fp))
        continue;
      if (occ_free(&occ[p], c))
        return p;
    }
  return -1;
}

// --- Move and two-address hints ------------------------------------------

static void set_hint(Iv *iv, int d, int a) {
  if (a != d && iv[d].hint < 0)
    iv[d].hint = a;
}

static void hint_inst(Iv *iv, IrInst *in) {
  int d = ir_inst_def(in);
  if (d < 0)
    return;
  bool a_vreg = in->a.kind == IRO_VREG, b_vreg = in->b.kind == IRO_VREG;
  switch (in->op) {
  case IR_MOV:
  case IR_NEG:
  case IR_NOT:
  case IR_FNEG:
  case IR_SUB:
  case IR_SHL:
  case IR_SAR:
  case IR_SHR:
  case IR_FSUB:
  case IR_FDIV:
  case IR_SDIV:
  case IR_UDIV:
  case IR_SREM:
  case IR_UREM:
    if (a_vreg)
      set_hint(iv, d, in->a.vreg);
    break;
  case IR_ADD:
  case IR_MUL:
  case IR_AND:
  case IR_OR:
  case IR_XOR:
  case IR_FADD:
  case IR_FMUL:
    if (a_vreg)
      set_hint(iv, d, in->a.vreg);
    if (b_vreg)
      set_hint(iv, d, in->b.vreg);
    break;
  case IR_VBIN:  // two-address: dst = a <vop> b (b may be a V128 or a count)
    if (a_vreg)
      set_hint(iv, d, in->a.vreg);
    break;
  default:
    break;
  }
}

// Linear-scan order: by first position, then by vreg number.
static Iv *sort_iv;

static int cmp_order(const void *x, const void *y) {
  int a = *(const int *)x, b = *(const int *)y;
  if (sort_iv[a].start != sort_iv[b].start)
    return sort_iv[a].start < sort_iv[b].start ? -1 : 1;
  return a < b ? -1 : a > b;
}

void ir_regalloc(IrFunc *f, const IrTarget *t) {
  ir_compute_cfg(f);
  int nv = f->nvregs, nb = f->nblocks;
  for (int v = 0; v < nv; v++)
    f->vregs[v].loc = (IrLoc){.kind = IRL_NONE};
  if (nv == 0)
    return;

  // Global index of each block's first instruction.
  int *first = calloc(nb + 1, sizeof(int));
  for (int b = 0; b < nb; b++)
    first[b + 1] = first[b] + f->blocks[b]->ninsts;

  // --- Liveness (bitsets, one row of W words per block) ---
  size_t W = (size_t)(nv + 63) / 64;
  uint64_t *use = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  uint64_t *def = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  uint64_t *live_in = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  uint64_t *live_out = calloc((size_t)nb * W + 1, sizeof(uint64_t));
#define ROW(p, b) ((p) + (size_t)(b) * W)

  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    uint64_t *u = ROW(use, b), *d = ROW(def, b);
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *in = &bl->insts[k];
      int **ps;
      int n = inst_uses(in, &ps);
      for (int i = 0; i < n; i++) {
        int v = *ps[i];
        if (!bit_get(d, v))
          bit_set(u, v);
      }
      int dv = ir_inst_def(in);
      if (dv >= 0)
        bit_set(d, dv);
    }
  }

  // Reverse layout order converges quickly for the usual forward-flowing code.
  bool changed = true;
  while (changed) {
    changed = false;
    for (int b = nb - 1; b >= 0; b--) {
      IrBlock *bl = f->blocks[b];
      uint64_t *in_row = ROW(live_in, b), *out_row = ROW(live_out, b);
      const uint64_t *u = ROW(use, b), *d = ROW(def, b);
      for (size_t w = 0; w < W; w++) {
        uint64_t o = 0;
        for (int s = 0; s < bl->nsuccs; s++)
          o |= ROW(live_in, bl->succs[s]->id)[w];
        uint64_t inb = u[w] | (o & ~d[w]);
        if (o != out_row[w] || inb != in_row[w])
          changed = true;
        out_row[w] = o;
        in_row[w] = inb;
      }
    }
  }

  // --- Live ranges, call sites, weights, hints ---
  Iv *iv = calloc(nv, sizeof(Iv));
  for (int v = 0; v < nv; v++) {
    iv[v].fp = irt_is_fp(f->vregs[v].type);
    iv[v].vec = irt_is_vec(f->vregs[v].type);
    iv[v].reg = -1;
    iv[v].hint = -1;
    iv[v].slot = -1;
  }
  // Call positions, in increasing order (layout order is position order).
  int64_t *calls = NULL;
  int ncalls = 0;
  for (int b = 0; b < nb; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++)
      ncalls += f->blocks[b]->insts[k].op == IR_CALL;
  calls = malloc(sizeof(int64_t) * (ncalls + 1));
  ncalls = 0;
  for (int b = 0; b < nb; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++)
      if (f->blocks[b]->insts[k].op == IR_CALL)
        calls[ncalls++] = 2 * (int64_t)(first[b] + k);
  // Per vreg: the end of its open range while walking a block backwards
  // (-1 when not live there). Every open vreg at a block's start is live-in,
  // so closing the live-in set closes them all.
  int64_t *open_end = malloc(sizeof(int64_t) * (nv + 1));
  for (int v = 0; v < nv + 1; v++)
    open_end[v] = -1;

  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    int64_t bs = 2 * (int64_t)first[b];
    int64_t be = bl->ninsts ? 2 * (int64_t)(first[b] + bl->ninsts) - 1 : bs;
    int64_t pw = pow10_tab[bl->loop_depth < 4 ? bl->loop_depth : 4];
    for (size_t w = 0; w < W; w++)
      for (uint64_t x = ROW(live_out, b)[w]; x; x &= x - 1)
        open_end[w * 64 + __builtin_ctzll(x)] = be;

    for (int k = bl->ninsts - 1; k >= 0; k--) {
      IrInst *in = &bl->insts[k];
      int64_t pos = 2 * (int64_t)(first[b] + k);
      int dv = ir_inst_def(in);
      if (dv >= 0) {
        Iv *x = &iv[dv];
        x->ref = true;
        x->num += pw;
        if (open_end[dv] >= 0) {
          add_range(x, pos + 1, open_end[dv]);
          open_end[dv] = -1;
        } else {
          add_range(x, pos + 1, pos + 1);  // dead definition
        }
      }
      // An aggregate-returning call writes its result through operand b
      // after the call returns (ir.h, IR_CALL): b is live across the call,
      // so its range must reach past the call's result slot (pos+1).
      if (in->op == IR_CALL && in->aggr && in->b.kind == IRO_VREG &&
          open_end[in->b.vreg] < 0)
        open_end[in->b.vreg] = pos + 2;
      int **ps;
      int n = inst_uses(in, &ps);
      for (int i = 0; i < n; i++) {
        int u = *ps[i];
        iv[u].ref = true;
        iv[u].num += pw;
        if (open_end[u] < 0)
          open_end[u] = pos;
      }
    }
    // Live-in vregs reach the block start.
    for (size_t w = 0; w < W; w++)
      for (uint64_t x = ROW(live_in, b)[w]; x; x &= x - 1) {
        int v = (int)(w * 64 + __builtin_ctzll(x));
        int64_t e = open_end[v] >= 0 ? open_end[v] : bs;
        add_range(&iv[v], bs, e);
        open_end[v] = -1;
      }
  }
  free(open_end);

  int nref = 0;
  int *order = calloc(nv, sizeof(int));
  for (int v = 0; v < nv; v++) {
    if (!iv[v].ref)
      continue;
    finish_ranges(&iv[v]);
    order[nref++] = v;
    // A range crosses the first call at or after its start, if that call
    // is before its end - 1 (live into the call and past its result).
    for (int i = 0; i < iv[v].nr && !iv[v].crosses; i++) {
      Rng r = iv[v].r[i];
      int lo = 0, hi = ncalls;
      while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (calls[mid] >= r.s)
          hi = mid;
        else
          lo = mid + 1;
      }
      if (lo < ncalls && calls[lo] + 1 < r.e)
        iv[v].crosses = true;
    }
    // A V128 that crosses a call has no register it may use: spill it now.
    if (iv[v].crosses && iv[v].vec)
      iv[v].spilled = true;
  }
  free(calls);

  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    for (int k = 0; k < bl->ninsts; k++)
      hint_inst(iv, &bl->insts[k]);
  }

  sort_iv = iv;
  qsort(order, nref, sizeof(int), cmp_order);

  // --- Linear scan with holes ---
  const int *pool[2] = {t->int_regs, t->fp_regs};
  int npool[2] = {t->n_int_regs, t->n_fp_regs};
  Occs *occ[2] = {calloc(npool[0] + 1, sizeof(Occs)), calloc(npool[1] + 1, sizeof(Occs))};
  int *mark = calloc(nv + 1, sizeof(int));
  int *victims = calloc(nv + 1, sizeof(int));
  int stamp = 0;

  for (int i = 0; i < nref; i++) {
    int v = order[i];
    Iv *c = &iv[v];
    if (c->spilled)  // already decided (a V128 across a call)
      continue;
    int cl = c->fp ? 1 : 0;
    const int *pl = pool[cl];
    int np = npool[cl];
    Occs *o = occ[cl];
    int p = -1;

    // The register of the hinted vreg, when it is allowed and free for c.
    if (c->hint >= 0) {
      const Iv *h = &iv[c->hint];
      if (h->ref && h->fp == c->fp && h->reg >= 0 && may_hold(t, h->reg, c) &&
          (c->crosses || !is_callee_saved(t, h->reg, c->fp))) {
        int hp = pool_index(pl, np, h->reg);
        if (hp >= 0 && occ_free(&o[hp], c))
          p = hp;
      }
    }
    if (p < 0)
      p = first_free(t, pl, np, o, c);
    if (p >= 0) {
      c->reg = pl[p];
      occ_add(&o[p], c, v);
      continue;
    }

    // No free register. For each register c may use, find its conflicting
    // vregs and the heaviest of them; take the register with the lightest
    // heaviest conflict.
    int best = -1;
    const Iv *best_worst = NULL;
    for (int q = 0; q < np; q++) {
      if (!may_hold(t, pl[q], c))
        continue;
      int n = occ_victims(&o[q], c, mark, ++stamp, victims);
      const Iv *worst = NULL;
      for (int j = 0; j < n; j++) {
        const Iv *x = &iv[victims[j]];
        if (!worst || weight_less(worst, x))
          worst = x;
      }
      if (!worst)
        continue;
      if (best < 0 || weight_less(worst, best_worst)) {
        best = q;
        best_worst = worst;
      }
    }
    if (best >= 0 && weight_less(best_worst, c)) {
      // Every conflicting vreg there is lighter: it is spilled and c takes
      // the register.
      int n = occ_victims(&o[best], c, mark, ++stamp, victims);
      for (int j = 0; j < n; j++) {
        Iv *x = &iv[victims[j]];
        x->reg = -1;
        x->spilled = true;
        occ_remove(&o[best], victims[j]);
      }
      c->reg = pl[best];
      occ_add(&o[best], c, v);
    } else {
      c->spilled = true;
    }
  }

  // --- Spill slots: first fit in start order, so vregs with disjoint ranges share ---
  // A slot is 8 or 16 bytes (16-byte slots are 16-aligned). A V128 needs a
  // 16-byte slot. A scalar prefers an 8-byte slot and may use a 16-byte one
  // only when no 8-byte slot is free.
  Occs *so = NULL;
  int *slot_of = NULL, *slot_sz = NULL;
  int nso = 0, cap_so = 0;
  for (int i = 0; i < nref; i++) {
    int v = order[i];
    Iv *c = &iv[v];
    if (!c->spilled)
      continue;
    int k = -1;
    for (int pass = 0; pass < 2 && k < 0; pass++)
      for (int j = 0; j < nso && k < 0; j++) {
        bool s16 = slot_sz[j] == 16;
        bool usable = pass == 0 ? (!s16 && !c->vec) : s16;
        if (usable && occ_free(&so[j], c))
          k = j;
      }
    if (k < 0) {
      if (nso == cap_so) {
        cap_so = cap_so ? 2 * cap_so : 8;
        so = realloc(so, sizeof(Occs) * cap_so);
        slot_of = realloc(slot_of, sizeof(int) * cap_so);
        slot_sz = realloc(slot_sz, sizeof(int) * cap_so);
        memset(so + nso, 0, sizeof(Occs) * (cap_so - nso));
      }
      int size = c->vec ? 16 : 8;
      slot_of[nso] = ir_new_slot(f, size, size, NULL);
      slot_sz[nso] = size;
      k = nso;
      nso++;
    }
    occ_add(&so[k], c, v);
    c->slot = slot_of[k];
  }

  // --- Results ---
  for (int v = 0; v < nv; v++) {
    IrVreg *r = &f->vregs[v];
    if (!iv[v].ref)
      continue;
    if (iv[v].spilled) {
      r->loc = (IrLoc){.kind = IRL_SPILL, .slot = iv[v].slot};
    } else {
      if (iv[v].reg < 0)
        error("internal error: no register or slot for a vreg in %s", f->fn ? f->fn->name : "?");
      r->loc = (IrLoc){.kind = IRL_REG, .reg = iv[v].reg};
    }
  }

  for (int v = 0; v < nv; v++)
    free(iv[v].r);
  free(iv);
  free(order);
  free(first);
  free(use);
  free(def);
  free(live_in);
  free(live_out);
  free(mark);
  free(victims);
  for (int cl = 0; cl < 2; cl++) {
    for (int p = 0; p < npool[cl]; p++)
      free(occ[cl][p].a);
    free(occ[cl]);
  }
  for (int k = 0; k < nso; k++)
    free(so[k].a);
  free(so);
  free(slot_of);
  free(slot_sz);
#undef ROW
}
