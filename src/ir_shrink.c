// ir_shrink.c - the frame only where it is needed (see ir.h).
//
// Many functions have a short way out: a test that says there is nothing to do,
// or the usual case that needs no call. That way does not have to save registers
// and restore them. Let S be the blocks that need the frame (they call, use a
// frame slot or a callee-saved register) with all that can be reached from them.
// When the entry is not in S, the prologue goes on the edges into S (IR_ENTER),
// and an IR_RET outside S returns at once. As S has no way out, there is no
// other place with a frame to undo, and the prologue runs once at most.
//
// Two steps:
//  - ir_split_frame, before the register allocation: a value that comes into S
//    and is live across a call there would get a callee-saved register, or a spill
//    slot, from its definition on, which is often the entry (a parameter). In S it
//    becomes a new vreg, with a copy on the edges into S.
//  - ir_place_frame, after it, when the locations tell which blocks need the frame.
#include "ir.h"

#define RET_COPY 4      // a returning block of so many instructions can be copied
#define MAX_ENTERS 3    // places for the prologue

static void retarget(IrBlock *b, IrBlock *from, IrBlock *to) {
  IrInst *t = &b->insts[b->ninsts - 1];
  for (int q = 0; q < (t->op == IR_JMP ? 1 : t->op == IR_BR || t->op == IR_CBR ? 2 : 0); q++)
    if (t->target[q] == from)
      t->target[q] = to;
}

// Grows s[] (nb flags, realloced) to all blocks that can be reached from it. A small
// returning block that is reached from both sides gets a copy for each. Returns
// whether it is worth it: the entry stays outside, and a likely way returns there.
static bool close_set(IrFunc *f, bool **sp) {
  int nb = f->nblocks;
  bool *s = *sp, *ret = calloc(nb + 1, sizeof(bool));
  int *work = malloc(sizeof(int) * (nb + 1)), nw = 0;
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    ret[b] = !s[b] && b && bl->ninsts && bl->ninsts <= RET_COPY && !bl->pad && bl->insts[bl->ninsts - 1].op == IR_RET;
    if (s[b])
      work[nw++] = b;
  }
  bool any = nw > 0;
  while (nw) {
    IrBlock *bl = f->blocks[work[--nw]];
    for (int q = 0; q < bl->nsuccs; q++) {
      int t = bl->succs[q]->id;
      if (!s[t] && !ret[t]) {
        s[t] = true;
        work[nw++] = t;
      }
    }
  }
  free(work);
  bool out = false;     // something likely returns without the frame
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    if (s[b] || bl->cold || !bl->ninsts || bl->insts[bl->ninsts - 1].op != IR_RET)
      continue;
    out |= b == 0;
    for (int p = 0; p < bl->npreds; p++)
      out |= !s[bl->preds[p]->id];
  }
  if (!any || s[0] || !out) {
    free(ret);
    return false;
  }
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    int in = 0;
    for (int p = 0; ret[b] && p < bl->npreds; p++)
      in += s[bl->preds[p]->id];
    if (!in)
      continue;
    if (in == bl->npreds) {
      s[b] = true;
      continue;
    }
    IrBlock *c = ir_new_block(f);
    c->cold = bl->cold;
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *in2 = ir_append(c, bl->insts[k].op);
      *in2 = bl->insts[k];
      if (in2->nargs) {
        in2->args = malloc(sizeof(IrOperand) * in2->nargs);
        memcpy(in2->args, bl->insts[k].args, sizeof(IrOperand) * in2->nargs);
      }
    }
    for (int p = 0; p < bl->npreds; p++) {
      IrBlock *from = bl->preds[p];
      if (s[from->id])
        retarget(from, bl, c);
    }
    s = *sp = realloc(s, f->nblocks + 1);
    s[f->nblocks - 1] = true;
  }
  free(ret);
  return true;
}

// Puts a new block that ends in a jump on the edges from outside s into it, one for
// each block they go to. s covers all blocks; the new ones are added to it, and to
// at[] (their targets are to[]). Returns how many, or -1 if there are too many.
static int enter_blocks(IrFunc *f, bool **sp, IrBlock **at, IrBlock **to) {
  ir_compute_edges(f);
  int nb = f->nblocks, n = 0;
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    bool from = false;
    for (int p = 0; p < bl->npreds; p++)
      from |= !(*sp)[bl->preds[p]->id];
    if (!(*sp)[b] || !from)
      continue;
    if (n == MAX_ENTERS || bl->pad)
      return -1;
    to[n++] = bl;
  }
  for (int i = 0; i < n; i++) {
    IrBlock *e = at[i] = ir_new_block(f);
    e->cold = to[i]->cold;
    for (int p = 0; p < to[i]->npreds; p++) {
      IrBlock *from = to[i]->preds[p];
      if (!(*sp)[from->id])
        retarget(from, to[i], e);
    }
    *sp = realloc(*sp, f->nblocks + 1);
    (*sp)[f->nblocks - 1] = true;
  }
  return n;
}

// The new order of the blocks: those outside s, then those of s, each at[i] just
// before to[i], if that is not in the way of an at[] being the first one of s.
static void order_blocks(IrFunc *f, const bool *s, IrBlock **at, IrBlock **to, int n) {
  int nb = f->nblocks, m = 0;
  IrBlock **o = malloc(sizeof(IrBlock *) * nb);
  for (int part = 0; part < 2; part++) {
    int first = m;
    for (int cold = 0; cold < 2; cold++)
      for (int b = 0; b < nb; b++) {
        IrBlock *bl = f->blocks[b];
        if (s[b] != part || bl->cold != cold)
          continue;
        bool is_at = false;
        for (int i = 0; i < n; i++) {
          is_at |= at[i] == bl;
          if (to[i] == bl)
            o[m++] = at[i];
        }
        if (!is_at)
          o[m++] = bl;
      }
    if (!part)
      continue;
    int k = first;
    while (o[k] != at[0] && !(n > 1 && o[k] == at[1]) && !(n > 2 && o[k] == at[2]))
      k++;
    IrBlock *e = o[k];
    memmove(o + first + 1, o + first, sizeof(IrBlock *) * (k - first));
    o[first] = e;
  }
  memcpy(f->blocks, o, sizeof(IrBlock *) * nb);
  free(o);
  for (int b = 0; b < nb; b++)
    f->blocks[b]->id = b;
}

static bool uses_slot(const IrInst *in) {
  return (ir_has_addr(in) || in->op == IR_PARAM) && in->addr.kind == IRA_SLOT && (in->op != IR_PARAM || in->aggr);
}

static bool calls(const IrInst *in) { return ir_is_call(in) || in->op == IR_CXMUL || in->op == IR_RESUME || in->op == IR_TLSADDR; }

static bool possible(IrFunc *f) {
  if (opt_level < 2 || target.ms_abi || f->nblocks < 3 || f->ret_aggr)
    return false;
  bool call = false;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      if (f->blocks[b]->insts[k].op == IR_ASM)
        return false;
      call |= calls(&f->blocks[b]->insts[k]);
    }
  return call;
}

static int **uses_of(IrInst *in, int *n) {
  static int **ps;
  static int cap;
  *n = ir_inst_uses(in, ps, cap);
  if (*n > cap) {
    cap = 2 * *n;
    ps = realloc(ps, sizeof(int *) * cap);
    ir_inst_uses(in, ps, cap);
  }
  return ps;
}

void ir_split_frame(IrFunc *f, const bool *remat) {
  if (!possible(f))
    return;
  ir_compute_edges(f);
  int nb = f->nblocks;
  bool *s = calloc(nb + 1, sizeof(bool));
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    s[b] = bl->pad != NULL;
    for (int k = 0; k < bl->ninsts && !s[b]; k++)
      s[b] = calls(&bl->insts[k]) || uses_slot(&bl->insts[k]);
  }
  // The copies on the edge into a loop with calls (split_loops) are for that loop.
  for (int b = 1; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    bool copies = bl->nsuccs == 1 && s[bl->succs[0]->id] && bl->ninsts > 1;
    for (int k = 0; k < bl->ninsts - 1 && copies; k++)
      copies = bl->insts[k].op == IR_MOV && bl->insts[k].split_copy;
    s[b] |= copies;
  }
  IrBlock *at[MAX_ENTERS], *to[MAX_ENTERS];
  int n;
  if (!close_set(f, &s) || (n = enter_blocks(f, &s, at, to)) < 0) {
    free(s);
    ir_compute_cfg(f);
    return;
  }
  ir_compute_edges(f);
  nb = f->nblocks;
  int nv = f->nvregs;
  size_t W = (size_t)(nv + 63) / 64;
  uint64_t *lin = ir_live_in(f, W), *cross = calloc(W + 1, sizeof(uint64_t)), *live = malloc(sizeof(uint64_t) * (W + 1));
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    if (!s[b])
      continue;
    memset(live, 0, sizeof(uint64_t) * W);
    for (int q = 0; q < bl->nsuccs; q++)
      for (size_t w = 0; w < W; w++)
        live[w] |= lin[bl->succs[q]->id * W + w];
    for (int k = bl->ninsts - 1; k >= 0; k--) {
      IrInst *in = &bl->insts[k];
      int d = ir_inst_def(in), nu;
      if (d >= 0)
        live[d / 64] &= ~(1ULL << d % 64);
      if (calls(in))
        for (size_t w = 0; w < W; w++)
          cross[w] |= live[w];
      int **ps = uses_of(in, &nu);
      for (int i = 0; i < nu; i++)
        live[*ps[i] / 64] |= 1ULL << *ps[i] % 64;
    }
  }
  int *map = calloc(nv + 1, sizeof(int));
  for (int i = 0; i < n; i++) {
    uint64_t *l = lin + to[i]->id * W;
    for (int v = 0; v < nv; v++)
      if (l[v / 64] & cross[v / 64] & 1ULL << v % 64 && !(remat && remat[v]) && !irt_is_vec(f->vregs[v].type)) {
        if (!map[v])
          map[v] = ir_new_vreg(f, f->vregs[v].type, f->vregs[v].name);
        IrInst *m = ir_append(at[i], IR_MOV);
        m->type = f->vregs[v].type;
        m->has_dst = true;
        m->dst = map[v];
        m->a = ir_vreg_op(f, v);
        m->split_copy = true;
      }
  }
  for (int b = 0; b < nb; b++)
    for (int k = 0; s[b] && k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      bool own = false;      // one of the copies
      for (int i = 0; i < n; i++)
        own |= at[i] == f->blocks[b];
      if (own)
        continue;
      int nu, **ps = uses_of(in, &nu);
      for (int i = 0; i < nu; i++)
        if (*ps[i] < nv && map[*ps[i]])
          *ps[i] = map[*ps[i]];
      int d = ir_inst_def(in);
      if (d >= 0 && d < nv && map[d])
        in->dst = map[d];
    }
  for (int i = 0; i < n; i++) {
    IrInst *j = ir_append(at[i], IR_JMP);
    j->type = IRT_I32;
    j->target[0] = to[i];
  }
  order_blocks(f, s, at, to, n);
  ir_compute_cfg(f);
  free(map);
  free(live);
  free(cross);
  free(lin);
  free(s);
}

bool ir_place_frame(IrFunc *f, bool (*saved)(int reg, bool fp), bool (*needs)(IrInst *in)) {
  if (!possible(f))
    return false;
  ir_compute_edges(f);
  int nb = f->nblocks, nv = f->nvregs;
  // The vregs whose use or definition needs the frame.
  bool *in_frame = calloc(nv + 1, sizeof(bool)), *s = calloc(nb + 1, sizeof(bool));
  for (int v = 0; v < nv; v++) {
    IrLoc *l = &f->vregs[v].loc;
    in_frame[v] = l->kind == IRL_SPILL || (l->kind == IRL_REG && saved(l->reg, irt_is_fp(f->vregs[v].type)));
  }
  for (int b = 0; b < nb; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      int d = ir_inst_def(in);
      if (d >= 0 && f->vregs[d].loc.kind == IRL_REMAT && in->op == IR_ADDR && in->addr.kind == IRA_SLOT)
        in_frame[d] = true;
    }
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    s[b] = bl->pad != NULL;
    for (int k = 0; k < bl->ninsts && !s[b]; k++) {
      IrInst *in = &bl->insts[k];
      int d = ir_inst_def(in), n, **ps = uses_of(in, &n);
      s[b] = calls(in) || uses_slot(in) || needs(in) || (d >= 0 && in_frame[d]);
      for (int i = 0; i < n; i++)
        s[b] |= in_frame[*ps[i]];
    }
  }
  free(in_frame);
  IrBlock *at[MAX_ENTERS], *to[MAX_ENTERS];
  int n = close_set(f, &s) ? enter_blocks(f, &s, at, to) : -1;
  for (int i = 0; i < n; i++) {
    ir_append(at[i], IR_ENTER);
    IrInst *j = ir_append(at[i], IR_JMP);
    j->type = IRT_I32;
    j->target[0] = to[i];
  }
  if (n > 0) {
    for (int b = 0; b < f->nblocks; b++)
      f->blocks[b]->framed = s[b];
    order_blocks(f, s, at, to, n);
  }
  free(s);
  ir_compute_edges(f);
  return n > 0;
}
