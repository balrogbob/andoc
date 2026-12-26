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
// Copies. Before liveness, some copies are moved to where they cost less
// (sink_copies, sink_rotations). After the ranges are built, a copy whose
// source and result have disjoint ranges has them merged into one interval
// (copy coalescing), so the copy needs no move. See those sections.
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

#include "insn.h"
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
  int64_t peak;        // largest block weight among its references
  // Copy coalescing: a representative's own ranges, weight and call flag from
  // before it absorbed others (own == NULL while it has not).
  Rng *own;
  int nown;
  int64_t own_num;
  bool own_crosses;
  uint32_t avoid;      // registers that an asm statement or call in its ranges changes
  uint32_t own_avoid;
  int want;            // the register that an asm statement or a call needs it in, or -1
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
static inline void bit_clr(uint64_t *s, int v) { s[v >> 6] &= ~((uint64_t)1 << (v & 63)); }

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
  if (4 + in->nargs > use_cap) {
    use_cap = 2 * (4 + in->nargs);
    use_ptrs = realloc(use_ptrs, sizeof(int *) * use_cap);
  }
  *ptrs = use_ptrs;
  return ir_inst_uses(in, use_ptrs, use_cap);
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

// Whether the program has vectors of its own. Loops of the vectorizer alone do
// without callee-saved registers and coalesced copies for V128 values.
static bool own_vectors;

// May c be given reg? A value that crosses a call needs a callee-saved
// register; a V128 that does has none (its upper 64 bits are not preserved).
static bool may_hold(const IrTarget *t, int reg, const Iv *c) {
  bool cs = is_callee_saved(t, reg, c->fp);
  if (c->avoid >> reg & 1)
    return false;
  if (cs && c->vec && (c->crosses || !own_vectors))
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
  case IR_INSN:
    if (in->insn->tied && in->nargs && in->args[0].kind == IRO_VREG)
      set_hint(iv, d, in->args[0].vreg);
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

// The vregs live on entry to each block: a row of W words (one bit per vreg)
// for each, malloc'ed. Needs the edges (ir_compute_cfg). Only vregs that some
// block reads before it writes them can be live there, and the dataflow is
// about those alone.
uint64_t *ir_live_in(IrFunc *f, size_t W) {
  int nb = f->nblocks, nv = f->nvregs, ng = 0;
  int *bit = malloc(sizeof(int) * (nv + 1)), *glob = malloc(sizeof(int) * (nv + 1));
  int *defd = calloc(nv + 1, sizeof(int));   // the last block (+ 1) that defines it
  memset(bit, 0xff, sizeof(int) * (nv + 1));
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    for (int k = 0; k < bl->ninsts; k++) {
      int **ps;
      int n = inst_uses(&bl->insts[k], &ps);
      for (int i = 0; i < n; i++)
        if (defd[*ps[i]] != b + 1 && bit[*ps[i]] < 0) {
          glob[ng] = *ps[i];
          bit[*ps[i]] = ng++;
        }
      int d = ir_inst_def(&bl->insts[k]);
      if (d >= 0)
        defd[d] = b + 1;
    }
  }
  free(defd);
  uint64_t *lin = calloc((size_t)nb * W + 1, sizeof(uint64_t));
  size_t w = (size_t)(ng + 63) / 64;
  uint64_t *kill = calloc((size_t)nb * w + 1, sizeof(uint64_t));
  uint64_t *live = calloc((size_t)nb * w + 1, sizeof(uint64_t));
  for (int b = 0; b < nb && w; b++) {
    IrBlock *bl = f->blocks[b];
    uint64_t *g = live + (size_t)b * w, *kl = kill + (size_t)b * w;
    for (int k = 0; k < bl->ninsts; k++) {
      int **ps;
      int n = inst_uses(&bl->insts[k], &ps);
      for (int i = 0; i < n; i++)
        if (bit[*ps[i]] >= 0 && !bit_get(kl, bit[*ps[i]]))
          bit_set(g, bit[*ps[i]]);
      int d = ir_inst_def(&bl->insts[k]);
      if (d >= 0 && bit[d] >= 0)
        bit_set(kl, bit[d]);
    }
  }
  bool *dirty = malloc(nb + 1);
  memset(dirty, 1, nb + 1);
  for (bool changed = w > 0; changed;) {
    changed = false;
    for (int b = nb - 1; b >= 0; b--) {
      if (!dirty[b])
        continue;
      dirty[b] = false;
      IrBlock *bl = f->blocks[b];
      uint64_t *li = live + (size_t)b * w, *kl = kill + (size_t)b * w, diff = 0;
      for (int q = 0; q < bl->nsuccs; q++) {
        uint64_t *ls = live + (size_t)bl->succs[q]->id * w;
        for (size_t x = 0; x < w; x++) {
          uint64_t v = li[x] | (ls[x] & ~kl[x]);
          diff |= v ^ li[x];
          li[x] = v;
        }
      }
      if (diff)
        for (int q = 0; q < bl->npreds; q++)
          dirty[bl->preds[q]->id] = changed = true;
    }
  }
  for (int b = 0; b < nb; b++)
    for (size_t q = 0; q < w; q++)
      for (uint64_t x = live[(size_t)b * w + q]; x; x &= x - 1)
        bit_set(lin + (size_t)b * W, glob[q * 64 + __builtin_ctzll(x)]);
  free(dirty);
  free(kill);
  free(live);
  free(bit);
  free(glob);
  return lin;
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
    // A loop that can be entered past its header reaches back to the entry. It
    // has no single place for the copies.
    if (h && bod[q][0]) {
      free(bod[q]);
      hdrs[q--] = hdrs[--nh];
    }
  }
  free(body);
  bool *outer = malloc(nh > 0 ? nh : 1);
  for (int q = 0; q < nh; q++) {
    outer[q] = true;
    for (int r = 0; r < nh; r++)
      if (r != q && bod[r][hdrs[q]] && !(bod[q][hdrs[r]] && r > q))
        outer[q] = false;
  }

  // Liveness (live-in bitsets over vregs).
  size_t W = (size_t)(nv + 63) / 64;
  uint64_t *lin = ir_live_in(f, W);

  int *map = malloc(sizeof(int) * nv);
  bool *in_loop_ref = malloc(nv), *out_ref = malloc(nv);
  for (int q = 0; q < nh; q++) {
    if (!outer[q] || hdrs[q] == 0 || f->blocks[hdrs[q]]->pad)
      continue;
    bool *L = bod[q];
    int h = hdrs[q];
    bool has_call = false;
    for (int b = 0; b < nb && !has_call; b++)
      if (L[b])
        for (int k = 0; k < f->blocks[b]->ninsts; k++)
          if (ir_is_call(&f->blocks[b]->insts[k]))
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
    // No copy can be put between a call and a landing pad outside the loop.
    for (int b = 0; b < nb; b++) {
      IrBlock *pad = L[b] ? ir_unwind(f->blocks[b]) : NULL;
      if (!pad || (pad->id < nb && L[pad->id]))
        continue;
      for (int v = 0; v < nv; v++)
        if (bit_get(lin + (size_t)pad->id * W, v))
          in_loop_ref[v] = false;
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
        if ((x < nb && L[x]) ||   // blocks added for earlier loops (>= nb) are outside
            bl->succs[s2]->pad)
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
      if (hb->preds[p]->id >= nb || !L[hb->preds[p]->id])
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
        m.split_copy = true;
        insert_before_term(P, m);
      }
    for (int p = 0; p < npre; p++)
      retarget(&pre[p]->insts[pre[p]->ninsts - 1], hb, P);
    // Exit blocks with the copies back.
    for (int e = 0; e < nex; e++) {
      IrBlock *xb = f->blocks[exx[e]];
      IrBlock *E = edge_block(f, xb);
      // An earlier loop's new block (no entry in lin) needs what the block it
      // leads to needs.
      IrBlock *lb = xb;
      while (lb->id >= nb)
        lb = lb->succs[0];
      const uint64_t *live = lin + (size_t)lb->id * W;
      for (int v = 0; v < nv; v++)
        if (map[v] >= 0 && bit_get(live, v)) {
          IrInst m;
          memset(&m, 0, sizeof m);
          m.op = IR_MOV;
          m.type = f->vregs[v].type;
          m.has_dst = true;
          m.dst = v;
          m.a = ir_vreg_op(f, map[v]);
          m.split_copy = true;
          insert_before_term(E, m);
        }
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

// ANDOC_RA_SINK=0, ANDOC_RA_ROT=0 and ANDOC_RA_COAL=0 switch off copy
// sinking, rotation sinking and copy coalescing (for bisecting).
static bool ra_pass_on(const char *name) {
  const char *e = getenv(name);
  return !(e && *e == '0');
}

// --- Copy sinking ---------------------------------------------------------
// A copy d = mov s near the end of a block that ends in a two-way branch,
// whose result is live into only one successor S, moves to the start of S
// when S has no other predecessor: the other path no longer executes it, and
// s and d no longer overlap there (so they can be coalesced). Typical: the
// error-path copy of a call result (`t = r; if (!r) goto error`). Sound when
// nothing after the copy in its block (the branch included) reads d or writes
// d or s: S then sees the same s, d is dead on the other edge, and S (not the
// entry, which is also entered from outside) is reached only over this edge.
// Copies are taken from the end of the block backwards, and each goes to the
// start of S, so several keep their order.
static void sink_copies(IrFunc *f) {
  if (!ra_pass_on("ANDOC_RA_SINK"))
    return;
  ir_compute_cfg(f);
  int nb = f->nblocks, nv = f->nvregs;
  if (nb < 2 || nv == 0)
    return;
  size_t W = (size_t)(nv + 63) / 64;
  uint64_t *lin = ir_live_in(f, W);
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    if (bl->ninsts < 2 || bl->nsuccs != 2 || bl->succs[0] == bl->succs[1])
      continue;
    IrInst *term = &bl->insts[bl->ninsts - 1];
    if (term->op != IR_CBR)
      continue;
    for (int k = bl->ninsts - 2; k >= 0; k--) {
      IrInst *in = &bl->insts[k];
      if (in->op != IR_MOV || !in->has_dst || in->a.kind != IRO_VREG || in->split_copy)
        continue;
      int d = in->dst, sv = in->a.vreg;
      if (d == sv)
        continue;
      bool l0 = bit_get(lin + (size_t)bl->succs[0]->id * W, d);
      bool l1 = bit_get(lin + (size_t)bl->succs[1]->id * W, d);
      if (l0 == l1)
        continue;
      IrBlock *S = l0 ? bl->succs[0] : bl->succs[1];
      if (S->npreds != 1 || S == bl || S == f->blocks[0])
        continue;
      bool ok = true;
      for (int j = k + 1; j < bl->ninsts && ok; j++) {
        IrInst *x = &bl->insts[j];
        int dv = ir_inst_def(x);
        if (dv == d || dv == sv)
          ok = false;
        int **ps;
        int n = inst_uses(x, &ps);
        for (int i = 0; i < n; i++)
          if (*ps[i] == d)
            ok = false;
      }
      if (!ok)
        continue;
      IrInst m = *in;
      memmove(&bl->insts[k], &bl->insts[k + 1], sizeof(IrInst) * (bl->ninsts - k - 1));
      bl->ninsts--;
      ir_append(S, IR_MOV);
      memmove(&S->insts[1], &S->insts[0], sizeof(IrInst) * (S->ninsts - 1));
      S->insts[0] = m;
      // s is now live into S (d already was; it is defined there first).
      bit_set(lin + (size_t)S->id * W, sv);
    }
  }
  free(lin);
}

// --- Uses after a copy ------------------------------------------------------
// After d = mov s the later uses of s read d, if that is possible for all of them:
// s then ends at the copy, and the two can share a register. (Copy propagation
// prefers s, so of `x = x + a; y = y + x` in a loop both live on.)
// If there are calls after a loop with the copy, d should not live as long as s.
// Then s gets a new vreg from the exit of the loop on.
#define COPY_BLOCKS 64

typedef struct {
  IrFunc *f;
  uint64_t *lin;
  size_t W;
  int d, s, n;
  int *mark, stamp;         // by block: whether it is in blocks
  IrBlock *blocks[COPY_BLOCKS];
} CopyUses;

static bool reads_vreg(IrInst *in, int v) {
  int **ps, n = inst_uses(in, &ps);
  for (int i = 0; i < n; i++)
    if (*ps[i] == v)
      return true;
  return false;
}

// Whether d still has the value of s at every read of s in bl from instruction
// `from` on, and at the start of the successors in which s is live. Those are added.
static bool copy_lasts(CopyUses *u, IrBlock *bl, int from) {
  bool changed = false;
  for (int j = from; j < bl->ninsts; j++) {
    IrInst *in = &bl->insts[j];
    if (changed && reads_vreg(in, u->s))
      return false;
    int dv = ir_inst_def(in);
    if (dv == u->s)
      return false;
    changed |= dv == u->d;
  }
  for (int i = 0; i < bl->nsuccs; i++) {
    IrBlock *S = bl->succs[i];
    if (!bit_get(u->lin + (size_t)S->id * u->W, u->s))
      continue;
    // A landing pad is entered from the middle of a block.
    if (changed || S == u->blocks[0] || S == u->f->blocks[0] || S->pad)
      return false;
    if (u->mark[S->id] == u->stamp)
      continue;
    if (u->n == COPY_BLOCKS)
      return false;
    u->mark[S->id] = u->stamp;
    u->blocks[u->n++] = S;
  }
  return true;
}

// Collects the block of the copy and all others in which s is live after it.
static bool copy_blocks(CopyUses *u, IrBlock *bl, int from) {
  u->stamp++;
  u->n = 0;
  u->blocks[u->n++] = bl;
  u->mark[bl->id] = u->stamp;
  if (!copy_lasts(u, bl, from))
    return false;
  for (int i = 1; i < u->n; i++)
    if (!copy_lasts(u, u->blocks[i], 0))
      return false;
  // No other way in.
  for (int i = 1; i < u->n; i++)
    for (int p = 0; p < u->blocks[i]->npreds; p++)
      if (u->mark[u->blocks[i]->preds[p]->id] != u->stamp)
        return false;
  return true;
}

static void read_instead(IrBlock *bl, int from, int s, int d) {
  for (int j = from; j < bl->ninsts; j++) {
    int **ps, n = inst_uses(&bl->insts[j], &ps);
    for (int q = 0; q < n; q++)
      if (*ps[q] == s)
        *ps[q] = d;
  }
}

static bool calls_after(CopyUses *u) {
  for (int i = 1; i < u->n; i++)
    for (int j = 0; j < u->blocks[i]->ninsts; j++)
      if (u->blocks[i]->insts[j].op == IR_CALL)
        return true;
  return false;
}

static void use_copies(IrFunc *f) {
  if (!ra_pass_on("ANDOC_RA_COPY"))
    return;
  ir_compute_cfg(f);
  int nb = f->nblocks, nv = f->nvregs;
  if (nv == 0)
    return;
  CopyUses u = {.f = f, .W = (size_t)(nv + 63) / 64};
  u.lin = ir_live_in(f, u.W);
  u.mark = calloc(nb, sizeof(int));
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *in = &bl->insts[k];
      if (in->op != IR_MOV || !in->has_dst || in->a.kind != IRO_VREG || in->split_copy)
        continue;
      int d = in->dst, s = in->a.vreg;
      if (d == s || d >= nv || s >= nv || f->vregs[d].type != f->vregs[s].type || in->type != f->vregs[s].type)
        continue;
      u.d = d, u.s = s;
      if (!copy_blocks(&u, bl, k + 1))
        continue;
      int later = d;
      if (calls_after(&u)) {
        bool exits = true;
        for (int i = 0; i < bl->nsuccs; i++) {
          IrBlock *S = bl->succs[i];
          if (bit_get(u.lin + (size_t)S->id * u.W, s))
            exits &= S->npreds == 1 && S->loop_depth < bl->loop_depth;
        }
        if (!exits)
          continue;
        later = ir_new_vreg(f, f->vregs[s].type, f->vregs[s].name);
      }
      read_instead(bl, k + 1, s, d);
      for (int i = 1; i < u.n; i++) {
        IrBlock *x = u.blocks[i];
        read_instead(x, 0, s, later);
        bit_clr(u.lin + (size_t)x->id * u.W, s);
        if (later == d)
          bit_set(u.lin + (size_t)x->id * u.W, d);
        else if (x->preds[0] == bl) {
          IrInst m = bl->insts[k];
          m.dst = later;
          m.a.vreg = d;
          m.split_copy = true;
          ir_append(x, IR_MOV);
          memmove(&x->insts[1], &x->insts[0], sizeof(IrInst) * (x->ninsts - 1));
          x->insts[0] = m;
        }
      }
    }
  }
  free(u.lin);
  free(u.mark);
}

// --- Rotation sinking ------------------------------------------------------
//
// The loop-carried rotation (Cython's `tmp = t; t = r; Py_DECREF(tmp)` and
// __Pyx_XDECREF_SET)
//     T = mov V          V's old value, kept for later
//     ...
//     V = mov N          V's new value                 <- point p
//     ... uses of T ...
// keeps V's old and new values live together, so T, V and N need three
// registers and two copies. When `V = mov N` moves past the uses of T, V's
// old value dies at `T = mov V`, T and V no longer overlap, and the copy
// coalescing in ir_regalloc merges them: one copy remains, where gcc's
// out-of-SSA also puts it.
//
// Region R (for the copy in block B): blocks other than B and the entry, all
// of whose predecessors are B or in R, that neither read V nor write V or N,
// and into which T is live (past T's last use there is nothing to gain). B's
// instructions after p must not read V or write V or N either. R is entered
// only over B's terminator (after p) or from R, and it is acyclic: a block
// joins R only when all its predecessors are in R or are B, so the first
// block of a cycle that avoids B could never join. Every path from p
// therefore leaves R+B exactly once, over an exit edge X -> Y (X in R+B, Y
// not in R; Y may be B itself: a latch edge or a self-loop), or ends at a
// return inside R.
//
// Placement, in this order:
//  - Join: exactly one exit target Y has V live-in, every predecessor of Y is
//    B or in R, Y is neither B nor the entry, and Y would not itself join R:
//    the copy goes to the start of Y. Exit targets where V is dead need none.
//  - Otherwise, on each exit edge X -> Y with V live into Y: before X's
//    terminator when all of X's successors are exits and the terminator does
//    not read T; at the start of Y when X is Y's only predecessor (Y neither B
//    nor the entry); else in a new block that splits the edge, placed right
//    after X in the block order. Nothing goes between a call with a landing
//    pad and the end of its block, and the edge to a landing pad cannot be
//    split.
// Copies "at the start" go after copies this pass already put there, and
// those are checked like the region (they run between p and the copy).
//
// Soundness for the non-SSA IR (a vreg may have many definitions): a path
// from p to a placed copy runs only B's tail, blocks of R, and earlier copies
// at the head of the target, and none of these reads V or writes V or N. So N
// holds the same value at the copy as at p, nothing sees V's new value early,
// and nothing writes V where the original's value of V would be overwritten.
// Every placement is reached only from p: a join's predecessors are B or in
// R, a block of R is entered only from R or B's terminator, a
// single-predecessor target only over its edge, and a split block only over
// its edge. Each exit edge into a block where V is live gets exactly one
// copy; on an edge where V is dead V's value is never read before it is
// written again, so missing the copy (or running the one before X's
// terminator) does not matter.
//
// All rotations of a function are done in one pass. Liveness is kept exact
// while the IR changes: a rotation only changes where V and N are live, so
// their live-in bits are recomputed after each one, and a split block's
// live-in row starts as its target's. New blocks are appended (block ids stay
// stable during the pass) and moved after their source at the end.
typedef struct {
  IrFunc *f;
  size_t W;
  int cap;            // rows of the per-block arrays
  uint64_t *lin;      // live-in bits, W words per block
  int *nhead;         // IR_LPADs and copies this pass placed at the start of the block
  int *in_r, *in_x;   // == stamp: in R / a live exit target (current candidate)
  int *seen, *npin;   // == stamp: npin is the number of predecessors in R+B
  int *inq;           // == stamp: queued to join R
  int *work;          // R in the order the blocks joined it
  IrBlock **src;      // a split block: the block it follows; else NULL
  char *ue, *df, *lv; // live_one scratch
  int stamp;
} Rot;

static bool inst_reads(IrInst *x, int v) {
  int **ps;
  int n = inst_uses(x, &ps);
  for (int i = 0; i < n; i++)
    if (*ps[i] == v)
      return true;
  return false;
}

// x reads V or writes V or N.
static bool inst_touches(IrInst *x, int V, int N) {
  int dv = ir_inst_def(x);
  return dv == V || dv == N || inst_reads(x, V);
}

static bool insts_touch(IrBlock *b, int from, int to, int V, int N) {
  for (int j = from; j < to; j++)
    if (inst_touches(&b->insts[j], V, N))
      return true;
  return false;
}

static void rot_grow(Rot *R, int n) {
  if (n <= R->cap)
    return;
  int old = R->cap, cap = 2 * n + 8;
  R->lin = realloc(R->lin, sizeof(uint64_t) * ((size_t)cap * R->W + 1));
  memset(R->lin + (size_t)old * R->W, 0, sizeof(uint64_t) * (size_t)(cap - old) * R->W);
#define GROW(p, T)                                         \
  do {                                                     \
    (p) = realloc((p), sizeof(T) * cap);                   \
    memset((p) + old, 0, sizeof(T) * (cap - old));         \
  } while (0)
  GROW(R->nhead, int);
  GROW(R->in_r, int);
  GROW(R->in_x, int);
  GROW(R->seen, int);
  GROW(R->npin, int);
  GROW(R->inq, int);
  GROW(R->work, int);
  GROW(R->src, IrBlock *);
  GROW(R->ue, char);
  GROW(R->df, char);
  GROW(R->lv, char);
#undef GROW
  R->cap = cap;
}

// Recomputes where v is live-in, for every block.
static void live_one(Rot *R, int v) {
  IrFunc *f = R->f;
  int nb = f->nblocks;
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    char ue = 0, df = 0;
    for (int k = 0; k < bl->ninsts && !df; k++) {
      if (inst_reads(&bl->insts[k], v))
        ue = 1;
      if (ir_inst_def(&bl->insts[k]) == v)
        df = 1;
    }
    R->ue[b] = ue;
    R->df[b] = df;
    R->lv[b] = ue;
  }
  for (bool ch = true; ch;) {
    ch = false;
    for (int b = nb - 1; b >= 0; b--) {
      if (R->lv[b] || R->df[b])
        continue;
      IrBlock *bl = f->blocks[b];
      for (int q = 0; q < bl->nsuccs; q++)
        if (R->lv[bl->succs[q]->id]) {
          R->lv[b] = 1;
          ch = true;
          break;
        }
    }
  }
  uint64_t m = (uint64_t)1 << (v & 63);
  for (int b = 0; b < nb; b++) {
    uint64_t *w = R->lin + (size_t)b * R->W + (v >> 6);
    *w = R->lv[b] ? (*w | m) : (*w & ~m);
  }
}

static void insert_at(IrBlock *b, int at, IrInst in) {
  ir_append(b, in.op);
  memmove(&b->insts[at + 1], &b->insts[at], sizeof(IrInst) * (b->ninsts - 1 - at));
  b->insts[at] = in;
}

enum { PL_TERM, PL_HEAD, PL_SPLIT };

// Tries the rotation whose `V = mov N` is instruction k of block b. On
// success the instruction is gone from b; *into_b tells whether a copy was
// put back before b's terminator.
static bool rot_try(Rot *R, int b, int k, bool *into_b) {
  IrFunc *f = R->f;
  IrBlock *B = f->blocks[b];
  IrInst *in = &B->insts[k];
  *into_b = false;
  if (in->op != IR_MOV || !in->has_dst || in->a.kind != IRO_VREG || in->split_copy)
    return false;
  int V = in->dst, N = in->a.vreg;
  if (V == N)
    return false;
  int T = -1;
  for (int j = 0; j < k; j++) {
    IrInst *x = &B->insts[j];
    if (x->op == IR_MOV && x->has_dst && x->a.kind == IRO_VREG && x->a.vreg == V &&
        x->dst != N && x->dst != V)
      T = x->dst;
  }
  if (T < 0 || insts_touch(B, k + 1, B->ninsts, V, N))
    return false;
#define LIVE(y, v) bit_get(R->lin + (size_t)(y) * R->W, (v))
  // Worth it only when T is still live after p.
  bool tlive = false;
  for (int j = k + 1; j < B->ninsts && !tlive; j++)
    tlive = inst_reads(&B->insts[j], T);
  for (int q = 0; q < B->nsuccs && !tlive; q++)
    tlive = LIVE(B->succs[q]->id, T);
  if (!tlive)
    return false;

  // Grow R, one block at a time (in the order they become eligible), and
  // stop at the first join.
  int st = ++R->stamp;
  int nlive = 0, xlive = 0;   // live exit targets: how many, xor of their ids
  int nw = 0, head = 0, join = -1;
  for (int X = b;;) {
    IrBlock *XB = f->blocks[X];
    for (int q = 0; q < XB->nsuccs; q++) {
      IrBlock *Y = XB->succs[q];
      int y = Y->id;
      if (R->seen[y] != st) {
        R->seen[y] = st;
        R->npin[y] = 0;
      }
      R->npin[y]++;
      if (LIVE(y, V) && R->in_x[y] != st && R->in_r[y] != st) {
        R->in_x[y] = st;
        nlive++;
        xlive ^= y;
      }
      if (y != b && y != 0 && R->npin[y] == Y->npreds && LIVE(y, T) &&
          !insts_touch(Y, 0, Y->ninsts, V, N)) {
        R->inq[y] = st;
        R->work[nw++] = y;
      }
    }
    if (nlive == 1) {
      int y = xlive;
      IrBlock *Y = f->blocks[y];
      if (y != b && y != 0 && R->seen[y] == st && R->npin[y] == Y->npreds && R->inq[y] != st &&
          !insts_touch(Y, 0, R->nhead[y], V, N)) {
        join = y;
        break;
      }
    }
    if (head == nw)
      break;
    X = R->work[head++];
    R->in_r[X] = st;
    if (R->in_x[X] == st) {
      R->in_x[X] = 0;
      nlive--;
      xlive ^= X;
    }
  }

  // Plan the placements (nothing changes until all are known to be valid).
  int np = 0;
  int (*plan)[3] = NULL;   // {kind, X, Y}
  if (join < 0) {
    plan = malloc(sizeof(int[3]) * (2 * (size_t)head + 2));
    for (int i = -1; i < head; i++) {
      int X = i < 0 ? b : R->work[i];
      IrBlock *XB = f->blocks[X];
      bool all_exit = true, any = false;
      for (int q = 0; q < XB->nsuccs; q++) {
        int y = XB->succs[q]->id;
        if (R->in_r[y] == st)
          all_exit = false;
        else if (LIVE(y, V))
          any = true;
      }
      if (!any)
        continue;
      if (all_exit && !ir_unwind(XB) && !inst_reads(&XB->insts[XB->ninsts - 1], T)) {
        plan[np][0] = PL_TERM, plan[np][1] = X, plan[np][2] = -1, np++;
        continue;
      }
      for (int q = 0; q < XB->nsuccs; q++) {
        IrBlock *Y = XB->succs[q];
        int y = Y->id;
        if (R->in_r[y] == st || !LIVE(y, V))
          continue;
        if (Y->npreds == 1 && y != 0 && y != b) {
          if (insts_touch(Y, 0, R->nhead[y], V, N)) {
            free(plan);
            return false;
          }
          plan[np][0] = PL_HEAD, plan[np][1] = X, plan[np][2] = y, np++;
        } else if (Y->pad) {
          free(plan);
          return false;
        } else {
          plan[np][0] = PL_SPLIT, plan[np][1] = X, plan[np][2] = y, np++;
        }
      }
    }
  }
#undef LIVE

  // Apply.
  IrInst m = *in;
  memmove(&B->insts[k], &B->insts[k + 1], sizeof(IrInst) * (B->ninsts - k - 1));
  B->ninsts--;
  bool split = false;
  if (join >= 0) {
    insert_at(f->blocks[join], R->nhead[join]++, m);
  } else {
    rot_grow(R, f->nblocks + np);
    for (int i = 0; i < np; i++) {
      IrBlock *X = f->blocks[plan[i][1]];
      if (plan[i][0] == PL_TERM) {
        insert_before_term(X, m);
        *into_b |= plan[i][1] == b;
      } else if (plan[i][0] == PL_HEAD) {
        insert_at(f->blocks[plan[i][2]], R->nhead[plan[i][2]]++, m);
      } else {
        IrBlock *Y = f->blocks[plan[i][2]];
        IrBlock *E = edge_block(f, Y);
        retarget(&X->insts[X->ninsts - 1], Y, E);
        insert_before_term(E, m);
        R->nhead[E->id] = 1;
        R->src[E->id] = X;
        memcpy(R->lin + (size_t)E->id * R->W, R->lin + (size_t)Y->id * R->W,
               sizeof(uint64_t) * R->W);
        split = true;
      }
    }
  }
  free(plan);
  if (split)
    ir_compute_cfg(f);
  live_one(R, V);
  live_one(R, N);
  return true;
}

static void emit_after(Rot *R, IrBlock *b, int nb0, int nb, IrBlock **order, int *n) {
  order[(*n)++] = b;
  for (int e = nb0; e < nb; e++)
    if (R->src[e] == b)
      emit_after(R, R->f->blocks[e], nb0, nb, order, n);
}

static void sink_rotations(IrFunc *f) {
  if (!ra_pass_on("ANDOC_RA_ROT"))
    return;
  ir_compute_cfg(f);
  int nb0 = f->nblocks, nv = f->nvregs;
  if (nb0 < 2 || nv == 0)
    return;
  Rot R = {.f = f, .W = (size_t)(nv + 63) / 64};
  rot_grow(&R, nb0 + 1);
  uint64_t *lin0 = ir_live_in(f, R.W);
  memcpy(R.lin, lin0, sizeof(uint64_t) * (size_t)nb0 * R.W);
  free(lin0);
  for (int b = 0; b < nb0; b++)
    while (f->blocks[b]->pad && f->blocks[b]->insts[R.nhead[b]].op == IR_LPAD)
      R.nhead[b]++;
  for (int b = 0; b < nb0; b++) {
    IrBlock *B = f->blocks[b];
    // Copies put back before B's terminator are not candidates again: lim
    // is the number of B's own instructions before its terminator.
    int lim = B->ninsts - 1;
    for (int k = 1; k < lim; k++) {
      bool into_b;
      if (rot_try(&R, b, k, &into_b)) {
        k--;
        lim--;
      }
    }
  }
  int nb = f->nblocks;
  if (nb > nb0) {
    IrBlock **order = malloc(sizeof(IrBlock *) * nb);
    int n = 0;
    for (int b = 0; b < nb0; b++)
      emit_after(&R, f->blocks[b], nb0, nb, order, &n);
    memcpy(f->blocks, order, sizeof(IrBlock *) * nb);
    free(order);
  }
  ir_compute_cfg(f);
  free(R.lin);
  free(R.nhead);
  free(R.in_r);
  free(R.in_x);
  free(R.seen);
  free(R.npin);
  free(R.inq);
  free(R.work);
  free(R.src);
  free(R.ue);
  free(R.df);
  free(R.lv);
}

// --- Lists of registers ------------------------------------------------------
//
// aarch64 instructions like ld2 and tbl take 2 to 4 consecutive registers. The
// emitter copies values that are elsewhere; so that it seldom has to, the
// members of a list get their registers together when the first one is placed.
typedef struct { int n, v[4]; } RegList;
typedef struct {
  RegList *l;
  int n;
  int *of;         // per vreg: 1 + the index in l, or 0
} RegLists;

static void add_reg_list(RegLists *g, RegList l, const int *coal) {
  for (int i = 0; i < l.n; i++) {
    while (coal && coal[l.v[i]] != l.v[i])
      l.v[i] = coal[l.v[i]];
    if (g->of[l.v[i]])
      return;       // a member of two lists: the first has it
    for (int j = 0; j < i; j++)
      if (l.v[i] == l.v[j])
        return;
  }
  if (g->n % 16 == 0)
    g->l = realloc(g->l, sizeof(RegList) * (g->n + 16));
  g->l[g->n++] = l;
  for (int i = 0; i < l.n; i++)
    g->of[l.v[i]] = g->n;
}

// The operands from args[at] on, if they are values.
static void operand_list(RegLists *g, const IrInst *in, int at, int n, const int *coal) {
  RegList l = {n};
  for (int i = 0; i < n; i++) {
    if (in->args[at + i].kind != IRO_VREG)
      return;
    l.v[i] = in->args[at + i].vreg;
  }
  add_reg_list(g, l, coal);
}

static void result_list(RegLists *g, const IrBlock *b, int k, int op, int n, const int *coal) {
  RegList l = {n, {-1, -1, -1, -1}};
  bool insn = b->insts[k].op == IR_INSN;
  for (int j = k + 1; j < b->ninsts && b->insts[j].op == IR_ASMOUT; j++) {
    const IrInst *o = &b->insts[j];
    if (insn || o->imm == op)
      l.v[insn ? o->imm : o->nfixed] = o->dst;
  }
  for (int i = 0; i < n; i++)
    if (l.v[i] < 0)
      return;
  add_reg_list(g, l, coal);
}

static RegLists find_reg_lists(IrFunc *f, const int *coal) {
  RegLists g = {0};
  if (!have_vectors || target.arch != ARCH_ARM64)
    return g;
  g.of = calloc(f->nvregs + 1, sizeof(int));
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      const IrInst *in = &f->blocks[b]->insts[k];
      if (in->op == IR_INSN) {
        const Insn *s = in->insn;
        if (s->kind != INSN_STORE && s->nregs[0] > 1)
          result_list(&g, f->blocks[b], k, 0, s->nregs[0], coal);
        for (int i = 0, at = 0; i < s->nargs; i++) {
          int n = s->arg[i];
          if (s->s.ops[n].kind == AO_MEM)
            continue;
          if (s->nregs[n] > 1)
            operand_list(&g, in, at, s->nregs[n], coal);
          at += s->nregs[n];
        }
      } else if (in->op == IR_ASM) {
        const AsmStmt *s = in->as->s;
        for (int i = 0; i < s->nops; i++)
          if (s->ops[i].list) {
            if (s->ops[i].is_out)
              result_list(&g, f->blocks[b], k, i, s->ops[i].list, coal);
            if (in->as->arg[i] >= 0)
              operand_list(&g, in, in->as->arg[i], s->ops[i].list, coal);
          }
      }
    }
  return g;
}

// --- asm statements (ir_asm.c) ---------------------------------------------
//
// The results (IR_ASMOUT) are all defined at the position after the statement
// itself. A result that is written before the inputs are read (early clobber)
// is defined at the statement's own position, so that it does not share a
// register with an input that ends there. (Not where a value that is live into
// the block also starts there.)
typedef struct {
  IrInst *in;
  int nout;
  int64_t pos;
  bool first;      // of its block
} AsmAt;

static int64_t asm_def_pos(IrBlock *b, int k, int64_t pos) {
  int j = k;
  while (b->insts[j].op == IR_ASMOUT)
    j--;
  pos -= 2 * (int64_t)(k - j);
  if (b->insts[j].op == IR_INSN)
    return pos + 1;
  AsmStmt *s = b->insts[j].as->s;
  int64_t op = b->insts[k].imm;
  bool early = j > 0 && op < s->nops && s->ops[op].early && ir_asm_tied(&b->insts[j], &b->insts[k]) < 0;
  return pos + !early;
}

static AsmAt *find_asms(IrFunc *f, const int *first, int *n) {
  AsmAt *a = NULL;
  *n = 0;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++)
      if (f->blocks[b]->insts[k].op == IR_ASM) {
        a = realloc(a, sizeof(AsmAt) * (*n + 1));
        a[(*n)++] = (AsmAt){&f->blocks[b]->insts[k], ir_asm_outs(f->blocks[b], k), 2 * (int64_t)(first[b] + k), k == 0};
      }
  return a;
}

static bool lives_across(const Iv *x, const AsmAt *a) {
  for (int i = 0; i < x->nr && x->r[i].s <= a->pos; i++)
    if (x->r[i].e > a->pos + 1 && (x->r[i].s < a->pos || a->first))
      return true;
  return false;
}

// Before the scan: what the statements ask of the vregs' registers.
static void asm_wishes(IrFunc *f, Iv *iv, int nv, const AsmAt *a, int na) {
  for (int i = 0; i < na; i++) {
    uint32_t avoid[2];
    ir_asm_avoid(a[i].in, avoid);
    for (int v = 0; v < nv; v++)
      if (iv[v].ref && avoid[iv[v].fp] && lives_across(&iv[v], &a[i]))
        iv[v].avoid |= avoid[iv[v].fp];
    for (int j = 0; j < a[i].in->nargs; j++) {
      int w = a[i].in->args[j].kind == IRO_VREG ? ir_asm_wants(a[i].in, j, -1) : -1;
      if (w >= 0)
        iv[a[i].in->args[j].vreg].want = w;
    }
    for (int j = 1; j <= a[i].nout; j++) {
      IrInst *o = &a[i].in[j];
      int w = ir_asm_wants(a[i].in, -1, (int)o->imm), tied = ir_asm_tied(a[i].in, o);
      if (w >= 0)
        iv[o->dst].want = w;
      if (tied >= 0 && a[i].in->args[tied].kind == IRO_VREG &&
          irt_is_fp(f->vregs[a[i].in->args[tied].vreg].type) == iv[o->dst].fp)
        set_hint(iv, o->dst, a[i].in->args[tied].vreg);
    }
  }
}

// After it: the registers of the operands. A vreg that was merged with
// another one has its place, but no ranges in use.
static void asm_registers(IrFunc *f, const IrTarget *t, const Iv *iv, const AsmAt *a, int na) {
  int nv = f->nvregs;
  uint32_t owned[2] = {0};
  for (int v = 0; v < nv; v++)
    if (f->vregs[v].loc.kind == IRL_REG && is_callee_saved(t, f->vregs[v].loc.reg, irt_is_fp(f->vregs[v].type)))
      owned[irt_is_fp(f->vregs[v].type)] |= (uint32_t)1 << f->vregs[v].loc.reg;
  for (int i = 0; i < na; i++) {
    uint32_t busy[2] = {0};
    for (int v = 0; v < nv; v++)
      if (iv[v].nr && f->vregs[v].loc.kind == IRL_REG && lives_across(&iv[v], &a[i]))
        busy[irt_is_fp(f->vregs[v].type)] |= (uint32_t)1 << f->vregs[v].loc.reg;
    ir_asm_assign(f, a[i].in, a[i].nout, busy, owned);
  }
}

// Whether all members of l can have registers from base on.
static bool list_fits(const IrTarget *t, const RegList *l, const Iv *iv, int base, const int *pl, int np, const Occs *o) {
  for (int i = 0; i < l->n; i++) {
    const Iv *c = &iv[l->v[i]];
    int p = pool_index(pl, np, base + i);
    if (p < 0 || !may_hold(t, base + i, c) || !occ_free(&o[p], c) || (!c->crosses && is_callee_saved(t, base + i, true)))
      return false;
  }
  return true;
}

// Before the first member of l is placed: says which registers all want.
static void place_list(const IrTarget *t, const RegList *l, Iv *iv, const int *pl, int np, const Occs *o) {
  int base = -1;
  for (int i = 0; i < l->n; i++) {
    const Iv *c = &iv[l->v[i]];
    if (c->reg >= 0 || c->spilled || c->want >= 0 || !c->ref)
      return;
  }
  for (int i = 0; i < l->n && base < 0; i++) {
    int h = iv[l->v[i]].hint;
    if (h >= 0 && iv[h].reg >= i && iv[h].fp && list_fits(t, l, iv, iv[h].reg - i, pl, np, o))
      base = iv[h].reg - i;
  }
  for (int p = 0; p < np && base < 0; p++)
    if (list_fits(t, l, iv, pl[p], pl, np, o))
      base = pl[p];
  for (int i = 0; i < l->n && base >= 0; i++)
    iv[l->v[i]].want = base + i;
}

// Whether the emitters write nothing for in: its result is not used or is
// recomputed at the uses, or it is a copy within one register or slot.
static bool emits_nothing(IrFunc *f, const IrInst *in) {
  if (in->op != IR_MOV && in->op != IR_CONST && in->op != IR_ADDR)
    return false;
  const IrLoc *d = &f->vregs[in->dst].loc;
  if (d->kind == IRL_NONE || d->kind == IRL_REMAT)
    return true;
  if (in->op != IR_MOV || in->a.kind != IRO_VREG)
    return false;
  const IrLoc *s = &f->vregs[in->a.vreg].loc;
  return d->kind == s->kind && (d->kind == IRL_REG ? d->reg == s->reg : d->slot == s->slot);
}

// Removes the blocks that only jump on; the jumps to them go to where they lead.
static void thread_jumps(IrFunc *f) {
  int nb = f->nblocks, n = 0;
  IrBlock **to = calloc(nb + 1, sizeof(IrBlock *));   // by id; NULL: stays
  for (int b = 0; b < nb; b++)
    f->blocks[b]->id = b;
  for (int b = 1; b < nb; b++) {
    IrBlock *x = f->blocks[b];
    int last = x->ninsts - 1;
    if (x->pad || last < 0 || x->insts[last].op != IR_JMP)
      continue;
    bool empty = true;
    for (int k = 0; k < last && empty; k++)
      empty = emits_nothing(f, &x->insts[k]);
    // Not when that closes a circle of such blocks.
    IrBlock *t = x->insts[last].target[0];
    for (int hops = 0; t && to[t->id] && hops < nb; hops++)
      t = to[t->id];
    if (empty && t && t != x) {
      to[b] = t;
      n++;
    }
  }
  for (int b = 0; b < nb && n; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      for (int i = 0; i < 2; i++)
        while (in->target[i] && to[in->target[i]->id])
          in->target[i] = to[in->target[i]->id];
    }
  if (n) {
    int m = 0;
    for (int b = 0; b < nb; b++) {
      IrBlock *x = f->blocks[b];
      if (!to[b]) {
        f->blocks[m++] = x;
        continue;
      }
      // The emitters look up what defines a recomputed value.
      IrBlock *t = x->insts[x->ninsts - 1].target[0];
      for (int k = 0; k < x->ninsts; k++) {
        int **ps;
        int nu = inst_uses(&x->insts[k], &ps);
        for (int i = 0; i < nu; i++)
          f->vregs[*ps[i]].also_read = true;
        if (x->insts[k].has_dst && f->vregs[x->insts[k].dst].loc.kind == IRL_REMAT) {
          ir_append(t, IR_CONST);
          memmove(t->insts + 1, t->insts, sizeof(IrInst) * (t->ninsts - 1));
          t->insts[0] = x->insts[k];
        }
      }
    }
    f->nblocks = m;
    ir_compute_cfg(f);
  }
  free(to);
}

// Spills the rematerializable vregs that need no register at any use.
static void spill_free_remats(IrFunc *f, const IrTarget *t, Iv *iv, bool *rm) {
  IrInst **def = calloc(f->nvregs + 1, sizeof(IrInst *));
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      int d = ir_inst_def(&f->blocks[b]->insts[k]);
      if (d >= 0 && rm[d])
        def[d] = &f->blocks[b]->insts[k];
    }
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      int **ps;
      int n = inst_uses(in, &ps);
      for (int i = 0; i < n; i++)
        if (rm[*ps[i]] && !t->remat_free(def[*ps[i]], in, ps[i]))
          rm[*ps[i]] = false;
    }
  for (int v = 0; v < f->nvregs; v++)
    if (rm[v] && iv[v].remat)
      iv[v].spilled = true;
  free(def);
}

void ir_regalloc(IrFunc *f, const IrTarget *t) {
  ir_compute_cfg(f);
  build_webs(f);
  ir_asm_prep(f);
  {
    bool *rm0 = compute_remat(f, t);
    split_loops(f, rm0);
    free(rm0);
  }
  sink_copies(f);
  sink_rotations(f);
  if (opt_level >= 2)
    use_copies(f);
  bool pads = false;
  for (int b = 0; b < f->nblocks; b++)
    pads |= f->blocks[b]->pad != NULL;
  if (opt_level >= 2 || pads)
    ir_layout(f);
  {
    bool *rm0 = compute_remat(f, t);
    ir_split_frame(f, rm0);
    free(rm0);
  }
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
  uint64_t *live_in = ir_live_in(f, W);
  uint64_t *live_out = calloc((size_t)nb * W + 1, sizeof(uint64_t));
#define ROW(p, b) ((p) + (size_t)(b) * W)
  for (int b = 0; b < nb; b++)
    for (int s = 0; s < f->blocks[b]->nsuccs; s++) {
      uint64_t *o = ROW(live_out, b), *i = ROW(live_in, f->blocks[b]->succs[s]->id);
      for (size_t w = 0; w < W; w++)
        o[w] |= i[w];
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
    iv[v].want = -1;
  }
  const char *wants = getenv("ANDOC_RA_WANTS");
  if (t->wants && !(wants && !strcmp(wants, "0"))) {
    int *want = malloc(sizeof(int) * (nv + 1));
    for (int v = 0; v < nv; v++)
      want[v] = -1;
    t->wants(f, want);
    for (int v = 0; v < nv; v++)
      iv[v].want = want[v];
    free(want);
  }
  // Call positions, in increasing order (layout order is position order).
  int64_t *calls = NULL;
  int ncalls = 0;
  for (int b = 0; b < nb; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++)
      ncalls += ir_is_call(&f->blocks[b]->insts[k]);
  calls = malloc(sizeof(int64_t) * (ncalls + 1));
  ncalls = 0;
  for (int b = 0; b < nb; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++)
      if (ir_is_call(&f->blocks[b]->insts[k]))
        calls[ncalls++] = 2 * (int64_t)(first[b] + k);
  // Per vreg: the end of its open range while walking a block backwards
  // (-1 when not live there). Every open vreg at a block's start is live-in,
  // so closing the live-in set closes them all.
  int64_t *open_end = malloc(sizeof(int64_t) * (nv + 1));
  own_vectors = false;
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
        int64_t dpos = in->op == IR_ASMOUT ? asm_def_pos(bl, k, pos) : pos + 1;
        Iv *x = &iv[dv];
        x->ref = true;
        x->num += pw;
        if (pw > x->peak)
          x->peak = pw;
        if (open_end[dv] >= 0) {
          add_range(x, dpos, open_end[dv]);
          open_end[dv] = -1;
        } else {
          add_range(x, dpos, pos + 1);  // dead definition
        }
      }
      // An aggregate-returning call writes its result through operand b
      // after the call returns (ir.h, IR_CALL): b is live across the call,
      // so its range must reach past the call's result slot (pos+1).
      if (in->op == IR_CALL && in->aggr && in->b.kind == IRO_VREG &&
          open_end[in->b.vreg] < 0)
        open_end[in->b.vreg] = pos + 2;
      if (in->op == IR_INSN) {
        own_vectors = true;
        // The other operands of an instruction that writes its result early do
        // not have the register of that, unless they are the value it starts with.
        int tie = in->insn->tied && in->nargs && in->args[0].kind == IRO_VREG ? in->args[0].vreg : -1;
        for (int i = 0; in->insn->early && i < in->nargs; i++)
          if (in->args[i].kind == IRO_VREG && in->args[i].vreg != tie && open_end[in->args[i].vreg] < 0)
            open_end[in->args[i].vreg] = pos + 1;
        if (in->insn->early && in->insn_mem) {
          if (in->addr.kind == IRA_VREG && open_end[in->addr.vreg] < 0)
            open_end[in->addr.vreg] = pos + 1;
          if (in->addr.has_index && open_end[in->addr.index] < 0)
            open_end[in->addr.index] = pos + 1;
        }
      } else if (irt_is_vec(in->type) && in->op < IR_VLOAD && in->op != IR_MOV) {
        own_vectors = true;
      }
      int **ps;
      int n = inst_uses(in, &ps);
      for (int i = 0; i < n; i++) {
        int u = *ps[i];
        iv[u].ref = true;
        iv[u].num += pw;
        if (pw > iv[u].peak)
          iv[u].peak = pw;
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
    for (int i = 0; t->call_fp && iv[v].fp && i < iv[v].nr; i++) {
      Rng r = iv[v].r[i];
      int lo = 0, hi = ncalls;
      while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (calls[mid] >= r.s)
          hi = mid;
        else
          lo = mid + 1;
      }
      if (lo < ncalls && calls[lo] <= r.e) {
        iv[v].avoid |= t->call_fp;
        break;
      }
    }
    // A V128 that crosses a call has no register it may use: spill it now.
    if (iv[v].crosses && iv[v].vec)
      iv[v].spilled = true;
  }
  free(calls);

  int nasm;
  AsmAt *asms = find_asms(f, first, &nasm);
  if (nasm)
    asm_wishes(f, iv, nv, asms, nasm);

  {
    bool *rm = compute_remat(f, t);
    if (rm) {
      for (int v = 0; v < nv; v++)
        iv[v].remat = rm[v] && iv[v].ref && !iv[v].fp && !iv[v].vec;
      if (t->remat_free)
        spill_free_remats(f, t, iv, rm);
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
          if (in->op == IR_ASMOUT)
            defpos[dv] = asm_def_pos(f->blocks[b], k, defpos[dv] - 1);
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

  // --- Copy coalescing ---
  // d = mov s, where the live ranges of s and d are disjoint (s dies at the
  // copy, d is not live where s is): s and d may share one location, so they
  // are merged into one interval before the scan and the copy becomes a
  // same-register move, which the emitters elide. Sharing a location is
  // what the scan does anyway for vregs with disjoint ranges; merging only
  // makes it certain. Copies are taken hottest first (block loop depth, cold
  // blocks last); a merged interval can absorb further copies. Left alone:
  // split_loops' copies (merging them would undo the split), vregs tied to
  // aggregate calls, truncation aliasing, V128 values and rematerializable
  // vregs. A merged interval that is spilled is taken apart after the scan
  // (below).
  int *coal = malloc(sizeof(int) * (nv + 1));
  for (int v = 0; v < nv; v++)
    coal[v] = v;
  if (ra_pass_on("ANDOC_RA_COAL")) {
    bool *skip = calloc(nv + 1, sizeof(bool));
    for (int v = 0; v < nv; v++)
      if (iv[v].alias_of >= 0) {
        skip[v] = true;
        skip[iv[v].alias_of] = true;
      }
    for (int b = 0; b < nb; b++)
      for (int k = 0; k < f->blocks[b]->ninsts; k++) {
        IrInst *in = &f->blocks[b]->insts[k];
        if (in->op == IR_CALL && in->aggr && in->b.kind == IRO_VREG)
          skip[in->b.vreg] = true;
      }
    for (int depth = 4; depth >= 0; depth--)
      for (int b = 0; b < nb; b++) {
        IrBlock *bl = f->blocks[b];
        int bd = bl->cold ? 0 : (bl->loop_depth < 4 ? bl->loop_depth : 4);
        if (bd != depth)
          continue;
        for (int k = 0; k < bl->ninsts; k++) {
          IrInst *in = &bl->insts[k];
          if (in->op != IR_MOV || !in->has_dst || in->a.kind != IRO_VREG || in->split_copy)
            continue;
          int d = in->dst, s2 = in->a.vreg;
          while (coal[d] != d)
            d = coal[d];
          while (coal[s2] != s2)
            s2 = coal[s2];
          if (d == s2 || skip[d] || skip[s2])
            continue;
          Iv *x = &iv[d], *y = &iv[s2];
          if (!x->ref || !y->ref || x->fp != y->fp || x->vec != y->vec || (x->vec && !own_vectors) || x->remat ||
              y->remat || x->spilled || y->spilled)
            continue;
          // Disjoint?
          int i = 0, j = 0;
          bool overlap = false;
          while (i < x->nr && j < y->nr) {
            if (x->r[i].e < y->r[j].s)
              i++;
            else if (y->r[j].e < x->r[i].s)
              j++;
            else {
              overlap = true;
              break;
            }
          }
          if (overlap)
            continue;
          // Hot into cold: a value referenced only in cold or outer code can
          // have a long range that drags a hot value's weight down, so the
          // merged interval loses its register where the hot one alone would
          // keep it. Skipped when the peaks differ tenfold and the merged
          // weight falls below half the heavier member's.
          int64_t plo = x->peak < y->peak ? x->peak : y->peak;
          int64_t phi = x->peak < y->peak ? y->peak : x->peak;
          if (phi >= 10 * plo) {
            const Iv *h = weight_less(x, y) ? y : x;
            if (2 * h->len * (x->num + y->num) < h->num * (x->len + y->len))
              continue;
          }
          if (!x->own) {
            x->own = malloc(sizeof(Rng) * x->nr);
            memcpy(x->own, x->r, sizeof(Rng) * x->nr);
            x->nown = x->nr;
            x->own_num = x->num;
            x->own_crosses = x->crosses;
            x->own_avoid = x->avoid;
          }
          for (int q = 0; q < y->nr; q++)
            add_range(x, y->r[q].s, y->r[q].e);
          finish_ranges(x);
          x->num += y->num;
          x->crosses |= y->crosses;
          x->avoid |= y->avoid;
          if (x->want < 0)
            x->want = y->want;
          if (y->peak > x->peak)
            x->peak = y->peak;
          if (x->hint < 0)
            x->hint = y->hint;
          // y keeps its own ranges: if the merged interval is spilled, y
          // may still get a register of its own after the scan.
          y->ref = false;
          coal[s2] = d;
        }
      }
    free(skip);
    // Representatives only; hints point to representatives.
    int k2 = 0;
    for (int i = 0; i < nref; i++)
      if (coal[order[i]] == order[i])
        order[k2++] = order[i];
    nref = k2;
    for (int v = 0; v < nv; v++) {
      int h = iv[v].hint;
      if (h < 0)
        continue;
      while (coal[h] != h)
        h = coal[h];
      iv[v].hint = h == v ? -1 : h;
    }
  }

  sort_iv = iv;
  qsort(order, nref, sizeof(int), cmp_order);

  // --- Linear scan with holes ---
  const int *pool[2] = {t->int_regs, t->fp_regs};
  int npool[2] = {t->n_int_regs, t->n_fp_regs};
  RegLists lists = find_reg_lists(f, coal);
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
    if (lists.of && lists.of[v])
      place_list(t, &lists.l[lists.of[v] - 1], iv, pl, np, o);
    if (c->want >= 0 && may_hold(t, c->want, c) && (p = pool_index(pl, np, c->want)) >= 0 && !occ_free(&o[p], c))
      p = -1;
    // The register of the hinted vreg, when it is allowed and free for c.
    if (p < 0 && c->hint >= 0) {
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

  // --- Undo coalescing into spilled intervals ---
  // A merged interval that was spilled is taken apart again: each member
  // (the representative included, with its own ranges again) takes a free
  // register if there is one, heaviest first, so a short hot value is not
  // forced into memory with a long cold one. Members' ranges are disjoint.
  // The members that find none are spilled on their own (and get slots of
  // their own below, shared when their ranges allow).
  for (int v = 0; v < nv; v++) {
    int h = v;
    while (coal[h] != h)
      h = coal[h];
    coal[v] = h;
  }
  {
    bool *diss = calloc(nv + 1, sizeof(bool));
    for (int v = 0; v < nv; v++)
      if (coal[v] != v && iv[coal[v]].spilled)
        diss[coal[v]] = true;
    int nd = 0;
    int *dl = malloc(sizeof(int) * (nv + 1));
    for (int v = 0; v < nv; v++) {
      if (!diss[coal[v]])
        continue;
      Iv *y = &iv[v];
      if (y->own) {
        free(y->r);
        y->r = y->own;
        y->nr = y->capr = y->nown;
        y->own = NULL;
        y->num = y->own_num;
        y->crosses = y->own_crosses;
        y->avoid = y->own_avoid;
        finish_ranges(y);
      }
      if (coal[v] != v)
        order[nref++] = v;   // the representative is there already
      coal[v] = v;
      y->ref = true;
      y->spilled = true;
      y->reg = -1;
      dl[nd++] = v;
    }
    // Heaviest first (insertion sort: groups are small).
    for (int i = 1; i < nd; i++)
      for (int j = i; j > 0 && weight_less(&iv[dl[j - 1]], &iv[dl[j]]); j--) {
        int tmp = dl[j];
        dl[j] = dl[j - 1];
        dl[j - 1] = tmp;
      }
    for (int i = 0; i < nd; i++) {
      Iv *y = &iv[dl[i]];
      int cl = y->fp ? 1 : 0;
      int q = first_free(t, pool[cl], npool[cl], occ[cl], y);
      if (q < 0)
        continue;
      y->reg = pool[cl][q];
      y->spilled = false;
      occ_add(&occ[cl][q], y, dl[i]);
    }
    if (nd)
      qsort(order, nref, sizeof(int), cmp_order);
    free(diss);
    free(dl);
  }

  // --- Spill slots: first fit in start order, so vregs with disjoint ranges share ---
  // A slot is 8, 16 or 32 bytes (the last two are 16-aligned). A value prefers a
  // slot of its size and may use a larger one only when there is none free.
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
        int size = c->vec ? irt_size(f->vregs[v].type) : 8;
        bool usable = pass == 0 ? slot_sz[j] == size : slot_sz[j] > size;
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
      int size = c->vec ? irt_size(f->vregs[v].type) : 8;
      slot_of[nso] = ir_new_slot(f, size, MIN(size, 16), NULL);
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
    if (coal[v] != v)
      continue;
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
    if (coal[v] != v) {
      int h = v;
      while (coal[h] != h)
        h = coal[h];
      f->vregs[v].loc = f->vregs[h].loc;
    }
  if (nasm)
    asm_registers(f, t, iv, asms, nasm);
  free(asms);
  free(coal);
  if (!nasm)
    thread_jumps(f);
  {
    const char *dn = getenv("ANDOC_RA_DUMP");
    if (dn && f->fn && !strcmp(dn, f->fn->name)) {
      ir_print(f, stderr);
      for (int b = 0; b < f->nblocks; b++)
        fprintf(stderr, "; b%d first pos %lld\n", b, 2 * (long long)first[b]);
      for (int v = 0; v < nv; v++) {
        if (!iv[v].ref)
          continue;
        fprintf(stderr, "; %%%d: %s%d%s hint %%%d w %lld/%lld start %lld :", v,
                iv[v].spilled ? "SPILL" : "r", iv[v].reg, iv[v].crosses ? " X" : "",
                iv[v].hint, (long long)iv[v].num, (long long)iv[v].len, (long long)iv[v].start);
        for (int i = 0; i < iv[v].nr && i < 12; i++)
          fprintf(stderr, " [%lld,%lld]", (long long)iv[v].r[i].s, (long long)iv[v].r[i].e);
        fprintf(stderr, iv[v].nr > 12 ? " ...\n" : "\n");
      }
    }
  }
  for (int v = 0; v < nv; v++) {
    free(iv[v].r);
    free(iv[v].own);
  }
  free(iv);
  free(order);
  free(first);
  free(live_in);
  free(live_out);
  free(mark);
  free(lists.l);
  free(lists.of);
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
