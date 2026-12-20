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
  bool remat;        // recomputed at its uses when it has no register (compute_remat)
  int reg;           // allocated register, or -1
  int slot;          // spilled: index into IrFunc.slots
  int hint;          // vreg whose register this one prefers, or -1
  int alias_of;      // d = trunc.i32 s: s, when d may share s's register, or -1
  bool aliased;      // d currently shares alias_of's register (not in occupancy)
  int alias_head;    // s: first vreg aliased to it, or -1
  int alias_next;    // d: next vreg aliased to the same s, or -1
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
  // A rematerializable vreg costs no store and no slot when it has no
  // register, so it is the first to lose one.
  if (x->remat != y->remat)
    return x->remat;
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

// --- Webs: one vreg per connected group of definitions and uses ----------
//
// The IR is not SSA, and C code (Cython's above all) reuses one variable for
// unrelated values: __pyx_t_1 holds a dozen different objects in a function.
// Such a vreg has one long, fragmented live range and a low spill weight, so
// it tends to be spilled even where each of its values is hot. Here every
// vreg with more than one definition is split into webs: definitions that
// reach a common use are merged (union-find over reaching definitions), and
// each web gets its own vreg. Uses that no definition reaches (undefined
// values) form a web of their own. The web of the first definition keeps the
// original vreg; the others are renamed. Values of different webs never meet
// at a use, so the meaning of the function is unchanged.
static int uf_find(int *p, int x) {
  while (p[x] != x) {
    p[x] = p[p[x]];
    x = p[x];
  }
  return x;
}

static void build_webs(IrFunc *f) {
  int nv = f->nvregs, nb = f->nblocks;
  int *ndef = calloc(nv, sizeof(int));
  for (int b = 0; b < nb; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      int d = ir_inst_def(&f->blocks[b]->insts[k]);
      if (d >= 0)
        ndef[d]++;
    }
  // Def sites of multi-def vregs: ids 0..m-1, then one "undefined" node per
  // such vreg (m + index).
  int m = 0;
  int *first_def = malloc(sizeof(int) * nv), *ndefs_v = calloc(nv, sizeof(int));
  int *undef_node = malloc(sizeof(int) * nv);
  for (int v = 0; v < nv; v++) {
    first_def[v] = -1;
    undef_node[v] = -1;
    if (ndef[v] > 1) {
      first_def[v] = m;
      m += ndef[v];
    }
  }
  if (m == 0 || m > 200000) {
    free(ndef);
    free(first_def);
    free(ndefs_v);
    free(undef_node);
    return;
  }
  int nnodes = m;
  for (int v = 0; v < nv; v++)
    if (ndef[v] > 1)
      undef_node[v] = nnodes++;
  int *site_v = malloc(sizeof(int) * m);
  // Assign ids in layout order.
  int **site_of = malloc(sizeof(int *) * nb);   // per block, per inst: def id or -1
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    site_of[b] = malloc(sizeof(int) * (bl->ninsts + 1));
    for (int k = 0; k < bl->ninsts; k++) {
      int d = ir_inst_def(&bl->insts[k]);
      if (d >= 0 && ndef[d] > 1) {
        int id = first_def[d] + ndefs_v[d]++;
        site_of[b][k] = id;
        site_v[id] = d;
      } else {
        site_of[b][k] = -1;
      }
    }
  }
  // Reaching definitions (bitsets over def ids).
  size_t W = (size_t)(m + 63) / 64;
  uint64_t *gen = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  uint64_t *kill = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  uint64_t *rin = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  uint64_t *rout = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  int *lastdef = malloc(sizeof(int) * nv);
  for (int v = 0; v < nv; v++)
    lastdef[v] = -1;
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    uint64_t *g = gen + (size_t)b * W, *kl = kill + (size_t)b * W;
    for (int k = 0; k < bl->ninsts; k++) {
      int id = site_of[b][k];
      if (id < 0)
        continue;
      int v = site_v[id];
      for (int j = 0; j < ndef[v]; j++)
        bit_set(kl, first_def[v] + j);
      lastdef[v] = id;
    }
    for (int k = 0; k < bl->ninsts; k++) {
      int id = site_of[b][k];
      if (id >= 0 && lastdef[site_v[id]] == id) {
        bit_set(g, id);
        lastdef[site_v[id]] = -1;
      }
    }
  }
  for (bool ch = true; ch;) {
    ch = false;
    for (int b = 0; b < nb; b++) {
      IrBlock *bl = f->blocks[b];
      uint64_t *in = rin + (size_t)b * W, *out = rout + (size_t)b * W;
      for (size_t w = 0; w < W; w++) {
        uint64_t x = 0;
        for (int p = 0; p < bl->npreds; p++)
          x |= rout[(size_t)bl->preds[p]->id * W + w];
        in[w] = x;
        uint64_t o = gen[(size_t)b * W + w] | (x & ~kill[(size_t)b * W + w]);
        if (o != out[w]) {
          out[w] = o;
          ch = true;
        }
      }
    }
  }
  // Union the definitions reaching each use.
  int *par = malloc(sizeof(int) * nnodes);
  for (int i = 0; i < nnodes; i++)
    par[i] = i;
  // In-block reaching definition per vreg: cur[v], valid when ep[v] == epoch.
  int *cur = malloc(sizeof(int) * nv), *ep = calloc(nv, sizeof(int));
  int epoch = 0;
#define CUR(v) (ep[v] == epoch ? cur[v] : -1)
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    epoch++;
    uint64_t *in = rin + (size_t)b * W;
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *ins = &bl->insts[k];
      int **ps;
      int n = inst_uses(ins, &ps);
      for (int i = 0; i < n; i++) {
        int v = *ps[i];
        if (ndef[v] < 2)
          continue;
        int root = -1;
        if (CUR(v) >= 0) {
          root = cur[v];
        } else {
          for (int j = 0; j < ndef[v]; j++) {
            int id = first_def[v] + j;
            if (!bit_get(in, id))
              continue;
            if (root < 0)
              root = id;
            else
              par[uf_find(par, id)] = uf_find(par, root);
          }
          if (root < 0)
            root = undef_node[v];
        }
        // Record the use's web: union with a per-use anchor is not needed;
        // the use is renamed through its root below (stored in a side table).
        (void)root;
      }
      int id = site_of[b][k];
      if (id >= 0) {
        cur[site_v[id]] = id;
        ep[site_v[id]] = epoch;
      }
    }
  }
  // Second walk: rename. A web's vreg is chosen per root; the root holding
  // the vreg's first definition (or its undefined node) keeps the original.
  int *newv_of = malloc(sizeof(int) * nnodes);
  for (int i = 0; i < nnodes; i++)
    newv_of[i] = -1;
  for (int v = 0; v < nv; v++)
    if (ndef[v] > 1)
      newv_of[uf_find(par, first_def[v])] = v;
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    epoch++;
    uint64_t *in = rin + (size_t)b * W;
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *ins = &bl->insts[k];
      int **ps;
      int n = inst_uses(ins, &ps);
      for (int i = 0; i < n; i++) {
        int v = *ps[i];
        if (v >= nv || ndef[v] < 2)
          continue;
        int root = -1;
        if (CUR(v) >= 0) {
          root = cur[v];
        } else {
          for (int j = 0; j < ndef[v] && root < 0; j++)
            if (bit_get(in, first_def[v] + j))
              root = first_def[v] + j;
          if (root < 0)
            root = undef_node[v];
        }
        root = uf_find(par, root);
        if (newv_of[root] < 0)
          newv_of[root] = ir_new_vreg(f, f->vregs[v].type, f->vregs[v].name);
        *ps[i] = newv_of[root];
      }
      int id = site_of[b][k];
      if (id >= 0) {
        int v = site_v[id];
        cur[v] = id;
        ep[v] = epoch;
        int root = uf_find(par, id);
        if (newv_of[root] < 0)
          newv_of[root] = ir_new_vreg(f, f->vregs[v].type, f->vregs[v].name);
        ins->dst = newv_of[root];
      }
    }
  }
  for (int b = 0; b < nb; b++)
    free(site_of[b]);
  free(site_of);
  free(site_v);
#undef CUR
  free(newv_of);
  free(cur);
  free(ep);
  free(par);
  free(lastdef);
  free(gen);
  free(kill);
  free(rin);
  free(rout);
  free(ndef);
  free(first_def);
  free(ndefs_v);
  free(undef_node);
}

// --- Live-range splitting at loop boundaries ------------------------------
//
// In an outermost loop that contains a call, every value that is referenced
// in the loop and also outside it gets a vreg of its own inside the loop:
//   entry:  a new preheader on the edges into the header: v' = mov v (when v
//           is live into the header)
//   inside: every definition and use of v becomes v'
//   exits:  a new block on each exit edge: v = mov v' (when v is live into
//           the exit's target)
// v' is then a short, dense range that competes for a callee-saved register
// on its own weight, while v keeps the long range outside the loop (an error
// cleanup path that reads every temp, say), which is light and spills
// cheaply. The copies keep every value: inside the loop only v' is used, and
// it holds v's value at entry and hands it back at every exit.
#define SPLIT_MAX 256      // values split per loop

static void retarget(IrInst *term, IrBlock *from, IrBlock *to) {
  int nt = term->op == IR_CBR || term->op == IR_BR ? 2 : term->op == IR_JMP ? 1 : 0;
  for (int q = 0; q < nt; q++)
    if (term->target[q] == from)
      term->target[q] = to;
}

static IrBlock *edge_block(IrFunc *f, IrBlock *to) {
  IrBlock *e = ir_new_block(f);
  IrInst *j = ir_append(e, IR_JMP);
  j->type = IRT_I32;
  j->target[0] = to;
  return e;
}

static void insert_before_term(IrBlock *b, IrInst in) {
  IrInst *slot = ir_append(b, in.op);
  (void)slot;
  b->insts[b->ninsts - 1] = b->insts[b->ninsts - 2];
  b->insts[b->ninsts - 2] = in;
}

// --- Rematerialization candidates ---------------------------------------
//
// A vreg with one definition, an IR_CONST or an IR_ADDR of a symbol or frame
// slot (no registers in the address), holds a value the emitter can recompute
// wherever it is read. Such a vreg needs no spill slot and no store: when it
// gets no register its location is IRL_REMAT. The target says which
// definitions it can recompute (remat_def) and at which operands a recomputed
// value may be read (remat_use); a vreg with any other use is spilled as
// usual. Returns a flag per vreg (NULL when the target has no rematerialization).
static bool *compute_remat(IrFunc *f, const IrTarget *t) {
  if (!t->remat_def || !t->remat_use)
    return NULL;
  int nv = f->nvregs;
  bool *ok = calloc(nv + 1, sizeof(bool));
  int *ndef = calloc(nv + 1, sizeof(int));
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      int d = ir_inst_def(in);
      if (d < 0)
        continue;
      ndef[d]++;
      ok[d] = (in->op == IR_CONST || in->op == IR_ADDR) && t->remat_def(in);
    }
  for (int v = 0; v < nv; v++)
    if (ndef[v] != 1)
      ok[v] = false;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      int **ps;
      int n = inst_uses(in, &ps);
      for (int i = 0; i < n; i++)
        if (ok[*ps[i]] && !t->remat_use(in, ps[i]))
          ok[*ps[i]] = false;
      // An aggregate call writes through b after returning: never remat.
      if (in->op == IR_CALL && in->aggr && in->b.kind == IRO_VREG)
        ok[in->b.vreg] = false;
    }
  free(ndef);
  return ok;
}

static void split_loops(IrFunc *f, const bool *remat) {
  ir_compute_cfg(f);
  int nb = f->nblocks, nv = f->nvregs;
  if (nb < 2 || nv == 0)
    return;
  // Back edges by DFS (iterative): u -> h with h on the stack.
  int *state = calloc(nb, sizeof(int));     // 0 new, 1 on stack, 2 done
  int *stk = malloc(sizeof(int) * (nb + 1)), *nxt = calloc(nb, sizeof(int));
  int *loop_of = malloc(sizeof(int) * nb);  // outermost loop header per block, -1
  for (int b = 0; b < nb; b++)
    loop_of[b] = -1;
  int *bes = malloc(sizeof(int) * 2 * (nb * 2 + 1)), nbe = 0;
  int sp = 0;
  stk[sp++] = 0;
  state[0] = 1;
  while (sp) {
    int u = stk[sp - 1];
    IrBlock *ub = f->blocks[u];
    if (nxt[u] < ub->nsuccs) {
      int w = ub->succs[nxt[u]++]->id;
      if (state[w] == 0) {
        state[w] = 1;
        stk[sp++] = w;
      } else if (state[w] == 1) {
        bes[2 * nbe] = u;
        bes[2 * nbe + 1] = w;
        nbe++;
      }
    } else {
      state[u] = 2;
      sp--;
    }
  }
  if (nbe == 0) {
    free(state);
    free(stk);
    free(nxt);
    free(loop_of);
    free(bes);
    return;
  }
  // Loop bodies (natural loop of each back edge), merged per header; then
  // outermost: a header inside another loop's body belongs to that loop.
  bool *body = calloc((size_t)nb * 1, sizeof(bool));
  int *hdrs = malloc(sizeof(int) * nbe), nh = 0;
  for (int e = 0; e < nbe; e++) {
    bool seen = false;
    for (int q = 0; q < nh; q++)
      seen |= hdrs[q] == bes[2 * e + 1];
    if (!seen)
      hdrs[nh++] = bes[2 * e + 1];
  }
  bool **bod = malloc(sizeof(bool *) * nh);
  for (int q = 0; q < nh; q++) {
    int h = hdrs[q];
    bod[q] = calloc(nb, sizeof(bool));
    bod[q][h] = true;
    sp = 0;
    for (int e = 0; e < nbe; e++)
      if (bes[2 * e + 1] == h && !bod[q][bes[2 * e]]) {
        bod[q][bes[2 * e]] = true;
        stk[sp++] = bes[2 * e];
      }
    while (sp) {
      int u = stk[--sp];
      IrBlock *ub = f->blocks[u];
      for (int p = 0; p < ub->npreds; p++) {
        int w = ub->preds[p]->id;
        if (!bod[q][w]) {
          bod[q][w] = true;
          stk[sp++] = w;
        }
      }
    }
  }
  free(body);
  bool *outer = malloc(nh ? nh : 1);
  for (int q = 0; q < nh; q++) {
    outer[q] = true;
    for (int r = 0; r < nh; r++)
      if (r != q && bod[r][hdrs[q]] && !(bod[q][hdrs[r]] && r > q))
        outer[q] = false;
  }

  // Liveness (live-in bitsets over vregs).
  size_t W = (size_t)(nv + 63) / 64;
  uint64_t *gen = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  uint64_t *kill = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  uint64_t *lin = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    uint64_t *g = gen + (size_t)b * W, *kl = kill + (size_t)b * W;
    for (int k = 0; k < bl->ninsts; k++) {
      int **ps;
      int n = inst_uses(&bl->insts[k], &ps);
      for (int i = 0; i < n; i++)
        if (!bit_get(kl, *ps[i]))
          bit_set(g, *ps[i]);
      int d = ir_inst_def(&bl->insts[k]);
      if (d >= 0)
        bit_set(kl, d);
    }
    // An aggregate call writes through b after returning: b stays live.
  }
  for (bool ch = true; ch;) {
    ch = false;
    for (int b = nb - 1; b >= 0; b--) {
      IrBlock *bl = f->blocks[b];
      for (size_t w = 0; w < W; w++) {
        uint64_t o = 0;
        for (int s2 = 0; s2 < bl->nsuccs; s2++)
          o |= lin[(size_t)bl->succs[s2]->id * W + w];
        uint64_t x = gen[(size_t)b * W + w] | (o & ~kill[(size_t)b * W + w]);
        if (x != lin[(size_t)b * W + w]) {
          lin[(size_t)b * W + w] = x;
          ch = true;
        }
      }
    }
  }

  int *map = malloc(sizeof(int) * nv);
  bool *in_loop_ref = malloc(nv), *out_ref = malloc(nv);
  for (int q = 0; q < nh; q++) {
    if (!outer[q] || hdrs[q] == 0)
      continue;
    bool *L = bod[q];
    int h = hdrs[q];
    bool has_call = false;
    for (int b = 0; b < nb && !has_call; b++)
      if (L[b])
        for (int k = 0; k < f->blocks[b]->ninsts; k++)
          if (f->blocks[b]->insts[k].op == IR_CALL)
            has_call = true;
    if (!has_call)
      continue;
    memset(in_loop_ref, 0, nv);
    memset(out_ref, 0, nv);
    for (int b = 0; b < nb; b++) {
      IrBlock *bl = f->blocks[b];
      bool *ref = L[b] ? in_loop_ref : out_ref;
      for (int k = 0; k < bl->ninsts; k++) {
        IrInst *in = &bl->insts[k];
        int **ps;
        int n = inst_uses(in, &ps);
        // Vregs made by an earlier loop's split (>= nv) are left alone.
        for (int i = 0; i < n; i++)
          if (*ps[i] < nv)
            ref[*ps[i]] = true;
        int d = ir_inst_def(in);
        if (d >= 0 && d < nv)
          ref[d] = true;
        // Values tied to an aggregate call or a vector are left alone.
        if (L[b] && in->op == IR_CALL && in->aggr && in->b.kind == IRO_VREG && in->b.vreg < nv)
          in_loop_ref[in->b.vreg] = false, out_ref[in->b.vreg] = false;
      }
    }
    int nsplit = 0;
    for (int v = 0; v < nv; v++) {
      map[v] = -1;
      if (!in_loop_ref[v] || !out_ref[v] || irt_is_vec(f->vregs[v].type) || nsplit >= SPLIT_MAX ||
          (remat && remat[v]))   // recomputed anywhere: no copies needed
        continue;
      map[v] = ir_new_vreg(f, f->vregs[v].type, f->vregs[v].name);
      nsplit++;
    }
    if (!nsplit)
      continue;
    // Exits: edges b (in L) -> x (not in L). Collect first (blocks are added).
    int nex = 0;
    int *exb = malloc(sizeof(int) * (nb * 2 + 1)), *exx = malloc(sizeof(int) * (nb * 2 + 1));
    for (int b = 0; b < nb; b++) {
      if (!L[b])
        continue;
      IrBlock *bl = f->blocks[b];
      for (int s2 = 0; s2 < bl->nsuccs; s2++) {
        int x = bl->succs[s2]->id;
        if (L[x])
          continue;
        bool dup = false;
        for (int e = 0; e < nex; e++)
          dup |= exb[e] == b && exx[e] == x;
        if (!dup) {
          exb[nex] = b;
          exx[nex] = x;
          nex++;
        }
      }
    }
    // Entry preds of the header (outside L).
    IrBlock *hb = f->blocks[h];
    int npre = 0;
    IrBlock **pre = malloc(sizeof(IrBlock *) * (hb->npreds + 1));
    for (int p = 0; p < hb->npreds; p++)
      if (!L[hb->preds[p]->id])
        pre[npre++] = hb->preds[p];
    // Rename inside the loop (before adding copies, which are outside it).
    for (int b = 0; b < nb; b++) {
      if (!L[b])
        continue;
      IrBlock *bl = f->blocks[b];
      for (int k = 0; k < bl->ninsts; k++) {
        IrInst *in = &bl->insts[k];
        int **ps;
        int n = inst_uses(in, &ps);
        for (int i = 0; i < n; i++)
          if (*ps[i] < nv && map[*ps[i]] >= 0)
            *ps[i] = map[*ps[i]];
        if (in->has_dst && in->dst < nv && map[in->dst] >= 0)
          in->dst = map[in->dst];
      }
    }
    // Preheader with the entry copies.
    IrBlock *P = edge_block(f, hb);
    for (int v = 0; v < nv; v++)
      if (map[v] >= 0 && bit_get(lin + (size_t)h * W, v)) {
        IrInst m;
        memset(&m, 0, sizeof m);
        m.op = IR_MOV;
        m.type = f->vregs[v].type;
        m.has_dst = true;
        m.dst = map[v];
        m.a = ir_vreg_op(f, v);
        insert_before_term(P, m);
      }
    for (int p = 0; p < npre; p++)
      retarget(&pre[p]->insts[pre[p]->ninsts - 1], hb, P);
    // Exit blocks with the copies back.
    for (int e = 0; e < nex; e++) {
      IrBlock *xb = f->blocks[exx[e]];
      IrBlock *E = edge_block(f, xb);
      bool any = false;
      for (int v = 0; v < nv; v++)
        if (map[v] >= 0 && bit_get(lin + (size_t)exx[e] * W, v)) {
          IrInst m;
          memset(&m, 0, sizeof m);
          m.op = IR_MOV;
          m.type = f->vregs[v].type;
          m.has_dst = true;
          m.dst = v;
          m.a = ir_vreg_op(f, map[v]);
          insert_before_term(E, m);
          any = true;
        }
      (void)any;
      IrBlock *bb = f->blocks[exb[e]];
      retarget(&bb->insts[bb->ninsts - 1], xb, E);
    }
    free(pre);
    free(exb);
    free(exx);
    // Later loops see the new preheader and exit blocks as predecessors.
    ir_compute_cfg(f);
  }
  free(map);
  free(in_loop_ref);
  free(out_ref);
  for (int q = 0; q < nh; q++)
    free(bod[q]);
  free(bod);
  free(outer);
  free(hdrs);
  free(gen);
  free(kill);
  free(lin);
  free(state);
  free(stk);
  free(nxt);
  free(loop_of);
  free(bes);
  ir_compute_cfg(f);
}

// Removes the IR_PARAM of every parameter whose vreg is never read. Its
// definition is dead, but a dead definition still gets a register (one
// position long), and the emitters' entry moves would write it: a parameter
// arriving in that register for a later, live parameter was then clobbered
// (unused p2 assigned r8, in which p5 arrives). Without the IR_PARAM, the
// parameter is simply not moved (the emitters handle removed IR_PARAMs; ir.h).
static void drop_unused_params(IrFunc *f) {
  int nv = f->nvregs;
  if (nv == 0 || f->nblocks == 0)
    return;
  bool *used = calloc(nv, sizeof(bool));
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      int **ps;
      int n = inst_uses(in, &ps);
      for (int i = 0; i < n; i++)
        used[*ps[i]] = true;
      // An aggregate-returning call reads b after it returns (see below).
      if (in->op == IR_CALL && in->aggr && in->b.kind == IRO_VREG)
        used[in->b.vreg] = true;
    }
  for (int b = 0; b < f->nblocks; b++) {
    IrBlock *bl = f->blocks[b];
    int w = 0;
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *in = &bl->insts[k];
      if (in->op == IR_PARAM && in->has_dst && !used[in->dst] && !in->aggr)
        continue;
      bl->insts[w++] = *in;
    }
    bl->ninsts = w;
  }
  free(used);
}

void ir_regalloc(IrFunc *f, const IrTarget *t) {
  ir_compute_cfg(f);
  build_webs(f);
  {
    bool *rm0 = compute_remat(f, t);
    split_loops(f, rm0);
    free(rm0);
  }
  if (opt_level >= 2)
    ir_layout(f);
  drop_unused_params(f);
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
    iv[v].alias_of = -1;
    iv[v].alias_head = iv[v].alias_next = -1;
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
    // A cold block (ir_layout) counts as run once, whatever its loop depth.
    int64_t pw = bl->cold ? 1 : pow10_tab[bl->loop_depth < 4 ? bl->loop_depth : 4];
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

  {
    bool *rm = compute_remat(f, t);
    if (rm) {
      for (int v = 0; v < nv; v++)
        iv[v].remat = rm[v] && iv[v].ref && !iv[v].fp && !iv[v].vec;
      free(rm);
    }
  }

  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    for (int k = 0; k < bl->ninsts; k++)
      hint_inst(iv, &bl->insts[k]);
  }

  // --- Truncation aliasing ---
  // d = trunc.i32 s may share s's register: the emitter then emits nothing
  // (the upper half of an I32 is undefined, ir.h; the move it would emit is
  // a 64-bit one, so d already held s's upper bits). Sound when s and d have
  // one definition each (so s's value never changes while it is live) and
  // every range of d lies inside one range of s, with s's definition not
  // inside d's ranges. Then at each position where d is live, s is live and
  // holds the value d was defined from, and s's occupancy of the register
  // already covers d. d is not entered in the occupancy lists.
  {
    int *ndef = calloc(nv + 1, sizeof(int));
    int64_t *defpos = calloc(nv + 1, sizeof(int64_t));
    bool *tied = calloc(nv + 1, sizeof(bool));
    for (int b = 0; b < nb; b++)
      for (int k = 0; k < f->blocks[b]->ninsts; k++) {
        IrInst *in = &f->blocks[b]->insts[k];
        int dv = ir_inst_def(in);
        if (dv >= 0) {
          ndef[dv]++;
          defpos[dv] = 2 * (int64_t)(first[b] + k) + 1;
        }
        if (in->op == IR_CALL && in->aggr && in->b.kind == IRO_VREG)
          tied[in->b.vreg] = true;
      }
    for (int b = 0; b < nb; b++)
      for (int k = 0; k < f->blocks[b]->ninsts; k++) {
        IrInst *in = &f->blocks[b]->insts[k];
        if (in->op != IR_TRUNC || in->type != IRT_I32 || !in->has_dst || in->a.kind != IRO_VREG)
          continue;
        int d = in->dst, s2 = in->a.vreg;
        if (d == s2 || ndef[d] != 1 || ndef[s2] != 1 || tied[d] || tied[s2])
          continue;
        if (iv[d].fp || iv[s2].fp || iv[d].vec || iv[s2].vec || !iv[d].ref || !iv[s2].ref)
          continue;
        bool ok = true;
        for (int i = 0; i < iv[d].nr && ok; i++) {
          Rng dr = iv[d].r[i];
          bool in_one = false;
          for (int j = 0; j < iv[s2].nr; j++)
            if (iv[s2].r[j].s <= dr.s && dr.e <= iv[s2].r[j].e) {
              in_one = true;
              break;
            }
          ok = in_one && !(dr.s <= defpos[s2] && defpos[s2] <= dr.e);
        }
        if (ok)
          iv[d].alias_of = s2;
      }
    free(ndef);
    free(defpos);
    free(tied);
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

    // d = trunc s: share s's register (see above). s is placed already (it
    // starts no later than d) and may be spilled or not allocated yet.
    if (c->alias_of >= 0) {
      const Iv *a = &iv[c->alias_of];
      if (a->reg >= 0 && !a->spilled && !a->aliased && may_hold(t, a->reg, c)) {
        c->reg = a->reg;
        c->aliased = true;
        c->alias_next = a->alias_head;
        iv[c->alias_of].alias_head = v;
        continue;
      }
    }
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
      // A vreg that shared an evicted register is placed again: its ranges
      // lie inside the evicted vreg's, so only what was placed since can
      // conflict with it (c is in the occupancy lists already).
      for (int j = 0; j < n; j++)
        for (int w2 = iv[victims[j]].alias_head; w2 >= 0; w2 = iv[w2].alias_next) {
          Iv *y = &iv[w2];
          y->aliased = false;
          y->reg = -1;
          int q = first_free(t, pl, np, o, y);
          if (q >= 0) {
            y->reg = pl[q];
            occ_add(&o[q], y, w2);
          } else {
            y->spilled = true;
          }
        }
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
    if (!c->spilled || c->remat)   // a remat vreg needs no slot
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
    if (iv[v].spilled && iv[v].remat) {
      r->loc = (IrLoc){.kind = IRL_REMAT};
    } else if (iv[v].spilled) {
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
