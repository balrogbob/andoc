// ir_regalloc.c - liveness and linear-scan register allocation (see ir.h).
//
// Positions. Instruction k of the function, counted in block layout order,
// has position 2*k: its uses are read at 2*k and its result is written at
// 2*k+1. A block whose first instruction is k0 and that has n instructions
// spans [2*k0, 2*(k0+n)-1]. Live-in at a block means the interval reaches
// the block start; live-out means it reaches the block end.
//
// Intervals. Each vreg gets one conservative interval: the hull of every
// position where it is defined, used, live-in or live-out. Two intervals
// that do not overlap are never live at the same time. An operand whose
// interval ends at 2*k does not overlap a result starting at 2*k+1, so the
// result may take the operand's register (emitters handle that case).
//
// Calls. A vreg crosses the call at position c when start < c and end > c+1,
// that is, it is neither only an argument of the call nor only its result.
// Such a vreg may only get a callee-saved register (or a spill slot).
//
// Allocation. Linear scan (Poletto and Sarkar) over the intervals sorted by
// start, with separate integer and fp pools. An interval that does not cross
// a call takes a free caller-saved register before any callee-saved one (the
// target's pool order does not matter); a callee-saved register is taken only
// when no caller-saved one is free. When no register is free, the
// lowest-weight interval among the active ones and the current one is
// spilled. The weight of an interval is sum(10^min(loop_depth,4)) over its
// references divided by its length, compared exactly with cross products.
// Spill slots are shared by spilled intervals that do not overlap.
//
// Cost: liveness is a bitset fixpoint, O(passes * blocks * vregs / 64). The
// intervals and the sweep are O(vregs log vregs + vregs * pool size).

#include "ir.h"

typedef struct {
  bool ref;          // some instruction defines or uses it
  bool fp;
  bool crosses;      // live across an IR_CALL
  bool spilled;
  int reg;           // allocated register, or -1
  int slot;          // spilled: index into IrFunc.slots
  int64_t start, end;
  int64_t num;       // spill weight numerator
} Iv;

static const int64_t pow10_tab[5] = {1, 10, 100, 1000, 10000};

static inline bool bit_get(const uint64_t *s, int v) { return (s[v >> 6] >> (v & 63)) & 1; }
static inline void bit_set(uint64_t *s, int v) { s[v >> 6] |= (uint64_t)1 << (v & 63); }

static void extend(Iv *iv, int v, int64_t p) {
  Iv *x = &iv[v];
  if (!x->ref) {
    x->ref = true;
    x->start = x->end = p;
    return;
  }
  if (p < x->start)
    x->start = p;
  if (p > x->end)
    x->end = p;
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

static int64_t iv_len(const Iv *x) { return x->end - x->start + 1; }

// x has a lower spill weight than y: num_x / len_x < num_y / len_y.
static bool weight_less(const Iv *x, const Iv *y) {
  return x->num * iv_len(y) < y->num * iv_len(x);
}

// x is the better spill candidate: lower weight; on a tie, the one that
// ends later; then the lower vreg number. Keeps the choice deterministic.
static bool better_victim(const Iv *x, int xv, const Iv *y, int yv) {
  if (weight_less(x, y))
    return true;
  if (weight_less(y, x))
    return false;
  if (x->end != y->end)
    return x->end > y->end;
  return xv < yv;
}

static bool may_hold(const IrTarget *t, int reg, bool fp, bool crosses) {
  if (!crosses)
    return true;
  return t->callee_saved && t->callee_saved(reg, fp);
}

// The first free register for c among the pool's allowed registers. An
// interval that does not cross a call takes a caller-saved register when one
// is free, whatever the order of the pool; a callee-saved one (which costs a
// save and restore) only when none is. Returns -1 when none is free.
static int first_free_reg(const IrTarget *t, const int *pool, int npool, const Iv *c, const Iv *iv,
                          const int *act, int nact) {
  // Pass 0: caller-saved registers only. Pass 1: any register may_hold allows
  // (for a crossing interval, just the callee-saved ones, in pool order).
  for (int pass = c->crosses ? 1 : 0; pass < 2; pass++) {
    for (int r = 0; r < npool; r++) {
      int cand = pool[r];
      if (!may_hold(t, cand, c->fp, c->crosses))
        continue;
      if (pass == 0 && t->callee_saved && t->callee_saved(cand, c->fp))
        continue;
      bool busy = false;
      for (int k = 0; k < nact && !busy; k++)
        busy = iv[act[k]].reg == cand;
      if (!busy)
        return cand;
    }
  }
  return -1;
}

static Iv *sort_iv;

static int cmp_start(const void *x, const void *y) {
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

  // --- Intervals and call sites ---
  Iv *iv = calloc(nv, sizeof(Iv));
  for (int v = 0; v < nv; v++) {
    iv[v].fp = irt_is_fp(f->vregs[v].type);
    iv[v].reg = -1;
  }
  int64_t *calls = NULL;
  int ncalls = 0, cap_calls = 0;

  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    int64_t bs = 2 * (int64_t)first[b];
    int64_t be = bl->ninsts ? 2 * (int64_t)(first[b] + bl->ninsts) - 1 : bs;
    int64_t pw = pow10_tab[bl->loop_depth < 4 ? bl->loop_depth : 4];
    for (size_t w = 0; w < W; w++) {
      for (uint64_t x = ROW(live_in, b)[w]; x; x &= x - 1)
        extend(iv, (int)(w * 64 + __builtin_ctzll(x)), bs);
      for (uint64_t x = ROW(live_out, b)[w]; x; x &= x - 1)
        extend(iv, (int)(w * 64 + __builtin_ctzll(x)), be);
    }
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *in = &bl->insts[k];
      int64_t pos = 2 * (int64_t)(first[b] + k);
      if (in->op == IR_CALL) {
        if (ncalls == cap_calls) {
          cap_calls = cap_calls ? cap_calls * 2 : 16;
          calls = realloc(calls, sizeof(int64_t) * cap_calls);
        }
        calls[ncalls++] = pos;
      }
      int **ps;
      int n = inst_uses(in, &ps);
      for (int i = 0; i < n; i++) {
        int v = *ps[i];
        extend(iv, v, pos);
        iv[v].num += pw;
      }
      int dv = ir_inst_def(in);
      if (dv >= 0) {
        extend(iv, dv, pos + 1);
        iv[dv].num += pw;
      }
    }
  }

  // A vreg crosses a call at c when start < c and end > c+1. The first call
  // after start is the only candidate: later calls only have larger c.
  int nref = 0;
  int *order = calloc(nv, sizeof(int));
  for (int v = 0; v < nv; v++) {
    if (!iv[v].ref)
      continue;
    order[nref++] = v;
    int lo = 0, hi = ncalls;
    while (lo < hi) {
      int mid = (lo + hi) / 2;
      if (calls[mid] > iv[v].start)
        hi = mid;
      else
        lo = mid + 1;
    }
    if (lo < ncalls && calls[lo] + 1 < iv[v].end)
      iv[v].crosses = true;
  }
  sort_iv = iv;
  qsort(order, nref, sizeof(int), cmp_start);

  // --- Linear scan ---
  const int *pool[2] = {t->int_regs, t->fp_regs};
  int npool[2] = {t->n_int_regs, t->n_fp_regs};
  int *active[2] = {calloc(npool[0] + 1, sizeof(int)), calloc(npool[1] + 1, sizeof(int))};
  int nactive[2] = {0, 0};

  for (int i = 0; i < nref; i++) {
    int v = order[i];
    Iv *c = &iv[v];
    int cl = c->fp ? 1 : 0;
    int *act = active[cl];

    // Expire intervals that end before this one starts.
    for (int k = 0; k < nactive[cl];) {
      if (iv[act[k]].end < c->start)
        act[k] = act[--nactive[cl]];
      else
        k++;
    }

    // The first free allowed register: caller-saved ones first for intervals
    // that do not cross a call, then the pool order.
    int reg = first_free_reg(t, pool[cl], npool[cl], c, iv, act, nactive[cl]);
    if (reg >= 0) {
      c->reg = reg;
      act[nactive[cl]++] = v;
      continue;
    }

    // No free register: the lowest-weight active interval whose register
    // this one may use is the victim.
    int victim = -1;
    for (int k = 0; k < nactive[cl]; k++) {
      int a = act[k];
      if (!may_hold(t, iv[a].reg, c->fp, c->crosses))
        continue;
      if (victim < 0 || better_victim(&iv[a], a, &iv[victim], victim))
        victim = a;
    }
    if (victim >= 0 && weight_less(&iv[victim], c)) {
      // The victim gives up its register to the current interval.
      c->reg = iv[victim].reg;
      iv[victim].reg = -1;
      iv[victim].spilled = true;
      for (int k = 0; k < nactive[cl]; k++)
        if (act[k] == victim) {
          act[k] = act[--nactive[cl]];
          break;
        }
      act[nactive[cl]++] = v;
    } else {
      c->spilled = true;
    }
  }

  // --- Spill slots: first fit in start order, so disjoint intervals share ---
  int *slot_of = calloc(nv + 1, sizeof(int));
  int64_t *slot_end = calloc(nv + 1, sizeof(int64_t));
  int nslots_used = 0;
  for (int i = 0; i < nref; i++) {
    int v = order[i];
    if (!iv[v].spilled)
      continue;
    int k = 0;
    while (k < nslots_used && slot_end[k] >= iv[v].start)
      k++;
    if (k == nslots_used) {
      slot_of[k] = ir_new_slot(f, 8, 8, NULL);
      nslots_used++;
    }
    slot_end[k] = iv[v].end;
    iv[v].slot = slot_of[k];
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
#undef ROW
}
