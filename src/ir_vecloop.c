// ir_vecloop.c - the last changes to loops that work with vectors
//
// ir_vec_loops() runs at the end of ir_optimize, on loops of one block that have
// a vector in them (loops of scalars keep their code):
//
//   - counters that start at constants and advance by the same step become one;
//   - a counter that only counts gives its test to another one, when the number of
//     iterations is a constant;
//   - on arm64, whose loads and stores take an index only if it is multiplied by
//     the size of the access, and no offset beside it, indexes count bytes, and
//     base + offset is computed before the loop.
#include "insn.h"
#include "ir.h"
#include <stdlib.h>
#include <string.h>

#define MAX_IVS 16
#define MAX_BASES 8

// A counter: i = i + step, the only definition of i in the loop.
typedef struct {
  int v;
  int64_t step;
  bool known;        // starts at the constant init
  int64_t init;
  int nindex;        // uses as an index
  int nother;        // other uses in the loop, but its update and the test
  bool tested;       // the first operand of the loop's test
  bool outside;      // used outside the loop
} Iv;

typedef struct {
  IrFunc *f;
  IrBlock *b, *ph;             // the loop and the block before it
  int *ndefs, *ldefs;          // definitions in the function and in the loop
  Iv iv[MAX_IVS];
  int n;
  struct { IrAddr addr; int v; } base[MAX_BASES];
  int nbases;
} VLoop;

static IrInst *last(IrBlock *b) { return &b->insts[b->ninsts - 1]; }

static bool is_loop(IrBlock *b) {
  if (!b->ninsts || b->pad || last(b)->op != IR_CBR || (last(b)->target[0] != b && last(b)->target[1] != b))
    return false;
  for (int k = 0; k < b->ninsts; k++)
    if (b->insts[k].op == IR_INSN || irt_is_vec(b->insts[k].type))
      return true;
  return false;
}

// Adds an instruction before the jump at the end of the preheader.
static IrInst *before_loop(VLoop *l, IrOp op, IrType t) {
  IrInst jmp = *last(l->ph);
  *ir_append(l->ph, IR_JMP) = jmp;
  IrInst *in = &l->ph->insts[l->ph->ninsts - 2];
  memset(in, 0, sizeof *in);
  in->op = op;
  in->type = t;
  in->has_dst = true;
  in->dst = ir_new_vreg(l->f, t, NULL);
  return in;
}

static IrBlock *new_preheader(IrFunc *f, int at) {
  IrBlock *b = f->blocks[at], *ph = ir_new_block(f);
  memmove(&f->blocks[at + 1], &f->blocks[at], sizeof(IrBlock *) * (f->nblocks - 1 - at));
  f->blocks[at] = ph;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *p = f->blocks[i];
    if (p == b || p == ph || !p->ninsts)
      continue;
    for (int s = 0; s < 2; s++)
      if (last(p)->target[s] == b)
        last(p)->target[s] = ph;
  }
  ir_append(ph, IR_JMP)->target[0] = b;
  return ph;
}

static Iv *find_iv(VLoop *l, int v) {
  for (int i = 0; i < l->n; i++)
    if (l->iv[i].v == v)
      return &l->iv[i];
  return NULL;
}

static bool is_update(IrInst *in, int v) {
  return in->op == IR_ADD && in->has_dst && in->dst == v && in->a.kind == IRO_VREG && in->a.vreg == v &&
         in->b.kind == IRO_IMM;
}

// Finds the counters and how they are used.
static void find_ivs(VLoop *l) {
  IrFunc *f = l->f;
  l->n = 0;
  for (int k = 0; k < l->b->ninsts && l->n < MAX_IVS; k++) {
    IrInst *in = &l->b->insts[k];
    if (in->has_dst && is_update(in, in->dst) && l->ldefs[in->dst] == 1 && (in->type == IRT_I64 || in->type == IRT_I32))
      l->iv[l->n++] = (Iv){.v = in->dst, .step = in->b.imm};
  }
  for (int i = 0; l->n && i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      Iv *iv;
      if (b != l->b && in->has_dst && in->op == IR_CONST && (iv = find_iv(l, in->dst)) && l->ndefs[iv->v] == 2) {
        iv->known = true;
        iv->init = in->imm;
      }
      int *few[8], n = ir_inst_uses(in, few, 8), **u = few;
      if (n > 8) {
        u = calloc(n, sizeof(int *));
        ir_inst_uses(in, u, n);
      }
      for (int j = 0; j < n; j++) {
        if (!(iv = find_iv(l, *u[j])))
          continue;
        if (b != l->b)
          iv->outside = true;
        else if (is_update(in, iv->v))
          ;
        else if (in == last(b) && u[j] == &in->a.vreg)
          iv->tested = true;
        else if (in->op != IR_ADDR && ir_has_addr(in) && u[j] == &in->addr.index)
          iv->nindex++;
        else
          iv->nother++;
      }
      if (u != few)
        free(u);
    }
  }
}

static int update_at(VLoop *l, int v) {
  for (int k = 0; k < l->b->ninsts; k++)
    if (is_update(&l->b->insts[k], v))
      return k;
  return -1;
}

static void remove_update(VLoop *l, int v) {
  IrBlock *b = l->b;
  int k = update_at(l, v);
  memmove(&b->insts[k], &b->insts[k + 1], sizeof(IrInst) * (b->ninsts - k - 1));
  b->ninsts--;
}

static bool drop_unused(VLoop *l) {
  for (int i = 0; i < l->n; i++)
    if (!l->iv[i].nindex && !l->iv[i].nother && !l->iv[i].tested && !l->iv[i].outside) {
      remove_update(l, l->iv[i].v);
      return true;
    }
  return false;
}

// Counters with the same step: indexes of d become indexes of a.
static bool merge_ivs(VLoop *l) {
  for (int i = 0; i < l->n; i++)
    for (int j = 0; j < l->n; j++) {
      Iv *a = &l->iv[i], *d = &l->iv[j];
      if (i == j || !a->known || !d->known || a->step != d->step || !d->nindex || d->nother || d->outside || d->tested ||
          l->f->vregs[a->v].type != IRT_I64)
        continue;
      int ka = update_at(l, a->v), kd = update_at(l, d->v);
      for (int k = 0; k < l->b->ninsts; k++) {
        IrInst *in = &l->b->insts[k];
        if (!ir_has_addr(in) || !in->addr.has_index || in->addr.index != d->v)
          continue;
        in->addr.index = a->v;
        // Between the two updates one of them is a step ahead.
        int64_t diff = d->init - a->init + ((k > kd) - (k > ka)) * a->step;
        in->addr.offset += diff * in->addr.scale;
      }
      remove_update(l, d->v);
      return true;
    }
  return false;
}

static bool holds(IrCond c, int64_t a, int64_t b) {
  uint64_t x = a, y = b;
  switch (c) {
  case IRC_NE: return a != b;
  case IRC_SLT: return a < b;
  case IRC_SLE: return a <= b;
  case IRC_SGT: return a > b;
  case IRC_SGE: return a >= b;
  case IRC_ULT: return x < y;
  case IRC_ULE: return x <= y;
  case IRC_UGT: return x > y;
  case IRC_UGE: return x >= y;
  default: return false;
  }
}

static bool is_small(__int128 v) { return v >= 0 && v < 1 << 30; }

// The number of iterations, or 0 if it is not known.
static int64_t iterations(VLoop *l, Iv *iv) {
  IrInst *t = last(l->b);
  if (!iv->known || !iv->step || t->b.kind != IRO_IMM || irt_is_fp(t->type) || t->cond == IRC_EQ ||
      t->target[0] != l->b || !is_small(iv->init) || !is_small(t->b.imm))
    return 0;
  // The counter moves in one direction without wrapping, so the test changes from
  // true to false once at most.
  int64_t n = (t->b.imm - iv->init) / iv->step;
  for (int64_t i = n < 2 ? 1 : n - 1; i <= n + 2; i++) {
    __int128 now = iv->init + (__int128)i * iv->step;
    if (is_small(now) && !holds(t->cond, (int64_t)now, t->b.imm) &&
        (i == 1 || holds(t->cond, (int64_t)now - iv->step, t->b.imm)))
      return i;
  }
  return 0;
}

// Gives the test of a counter that has no other use to another counter.
static bool move_test(VLoop *l) {
  for (int i = 0; i < l->n; i++) {
    Iv *a = &l->iv[i];
    if (!a->tested || a->nindex || a->nother || a->outside)
      continue;
    int64_t n = iterations(l, a);
    for (int j = 0; n && j < l->n; j++) {
      Iv *d = &l->iv[j];
      if (j == i || l->f->vregs[d->v].type != IRT_I64 || d->nindex + d->nother == 0 ||
          !d->step || !is_small(d->step < 0 ? -d->step : d->step))
        continue;
      IrOperand end;
      if (d->known) {
        end = ir_imm_op(d->init + n * d->step, IRT_I64);
      } else {
        IrInst *in = before_loop(l, IR_ADD, IRT_I64);
        in->a = ir_vreg_op(l->f, d->v);
        in->b = ir_imm_op(n * d->step, IRT_I64);
        end = ir_vreg_op(l->f, in->dst);
      }
      IrInst *t = last(l->b);
      t->a = ir_vreg_op(l->f, d->v);
      t->b = end;
      t->type = IRT_I64;
      t->cond = IRC_NE;
      remove_update(l, a->v);
      return true;
    }
  }
  return false;
}

// Whether arm64 has no form of the load or store for the address.
static bool costs_add(IrInst *in) {
  int size = in->op == IR_VLOAD || in->op == IR_VSTORE ? 16 : in->mem_size;
  return in->addr.has_index &&
         (in->addr.offset || in->addr.kind != IRA_VREG || (in->addr.scale != 1 && in->addr.scale != size));
}

static bool same_base(IrAddr *a, IrAddr *b) {
  return a->kind == b->kind && a->offset == b->offset &&
         (a->kind == IRA_VREG ? a->vreg == b->vreg : a->kind == IRA_SLOT ? a->slot == b->slot : a->sym == b->sym);
}

// The register with the address a without its index, computed before the loop, or -1.
static int base_reg(VLoop *l, IrAddr a) {
  a.has_index = false;
  a.scale = 0;
  a.index = 0;
  if (a.kind == IRA_VREG && !a.offset)
    return a.vreg;
  for (int i = 0; i < l->nbases; i++)
    if (same_base(&l->base[i].addr, &a))
      return l->base[i].v;
  if (l->nbases == MAX_BASES)
    return -1;
  IrInst *in = before_loop(l, IR_ADDR, IRT_I64);
  in->addr = a;
  l->base[l->nbases].addr = a;
  l->base[l->nbases].v = in->dst;
  return l->base[l->nbases++].v;
}

// Whether the bound of the test can be multiplied by the scale of an index. That is
// no problem for one that the counter reaches, since the loop uses the addresses up
// to it; a negative one that ends the loop at once must stay negative.
static bool bound_ok(VLoop *l, IrInst *t) {
  if (t->type != IRT_I64 || t->target[0] != l->b || (t->b.kind == IRO_VREG && l->ldefs[t->b.vreg]))
    return false;
  if (t->b.kind == IRO_IMM)
    return t->b.imm == (int32_t)t->b.imm;
  if (t->b.kind != IRO_VREG)
    return false;
  if (t->cond == IRC_ULT || t->cond == IRC_NE)
    return true;
  for (int i = 0; l->ndefs[t->b.vreg] == 1 && i < l->f->nblocks; i++)
    for (int k = 0; k < l->f->blocks[i]->ninsts; k++) {
      IrInst *in = &l->f->blocks[i]->insts[k];
      if (in->has_dst && in->dst == t->b.vreg)
        return (in->op == IR_SEXT || in->op == IR_ZEXT) && in->bits <= 32;
    }
  return false;
}

static void byte_index(VLoop *l, Iv *iv) {
  int v = iv->v, scale = 0, cost = 0;
  for (int k = 0; k < l->b->ninsts; k++) {
    IrInst *in = &l->b->insts[k];
    if (!ir_has_addr(in) || !in->addr.has_index || in->addr.index != v)
      continue;
    if (in->op == IR_ADDR || (in->addr.kind == IRA_VREG && l->ldefs[in->addr.vreg]) ||
        (scale && in->addr.scale != scale))
      return;
    cost += costs_add(in);
    scale = in->addr.scale;
  }
  // The new counter replaces this one if nothing else needs it.
  bool replace = !iv->nother && !iv->outside && (!iv->tested || bound_ok(l, last(l->b)));
  if (!cost || (scale > 1 && !replace && cost < 2))
    return;
  int x = v;
  if (scale > 1) {
    int shift = __builtin_ctz(scale);
    IrInst *in = before_loop(l, IR_SHL, IRT_I64);
    in->a = ir_vreg_op(l->f, v);
    in->b = ir_imm_op(shift, IRT_I64);
    x = in->dst;
    IrInst up = {.op = IR_ADD, .type = IRT_I64, .has_dst = true, .dst = x};
    up.a = ir_vreg_op(l->f, x);
    up.b = ir_imm_op(iv->step * scale, IRT_I64);
    int at = update_at(l, v);
    if (!replace) {
      at++;
      ir_append(l->b, IR_JMP);
      memmove(&l->b->insts[at + 1], &l->b->insts[at], sizeof(IrInst) * (l->b->ninsts - at - 1));
    }
    l->b->insts[at] = up;
    IrInst *t = last(l->b);
    if (replace && iv->tested) {
      t->a = ir_vreg_op(l->f, x);
      if (t->b.kind == IRO_IMM) {
        t->b.imm *= scale;
      } else {
        in = before_loop(l, IR_SHL, IRT_I64);
        in->a = t->b;
        in->b = ir_imm_op(shift, IRT_I64);
        t->b = ir_vreg_op(l->f, in->dst);
      }
    }
  }
  for (int k = 0; k < l->b->ninsts; k++) {
    IrInst *in = &l->b->insts[k];
    if (!ir_has_addr(in) || !in->addr.has_index || in->addr.index != v)
      continue;
    in->addr.index = x;
    in->addr.scale = 1;
    int r = costs_add(in) ? base_reg(l, in->addr) : -1;
    if (r >= 0) {
      in->addr.kind = IRA_VREG;
      in->addr.vreg = r;
      in->addr.offset = 0;
    }
  }
}

// A bound that the compare instruction cannot name goes into a register.
static void bound_reg(VLoop *l) {
  IrInst *t = last(l->b);
  if (t->type != IRT_I64 || t->b.kind != IRO_IMM || (t->b.imm >= 0 && t->b.imm <= 4095))
    return;
  int64_t imm = t->b.imm;
  IrInst *in = before_loop(l, IR_CONST, IRT_I64);
  in->imm = imm;
  t->b = ir_vreg_op(l->f, in->dst);
}

static void count_defs(VLoop *l) {
  free(l->ndefs);
  free(l->ldefs);
  l->ndefs = calloc(l->f->nvregs + 1, sizeof(int));
  l->ldefs = calloc(l->f->nvregs + 1, sizeof(int));
  for (int i = 0; i < l->f->nblocks; i++)
    for (int k = 0; k < l->f->blocks[i]->ninsts; k++) {
      int d = ir_inst_def(&l->f->blocks[i]->insts[k]);
      if (d >= 0) {
        l->ndefs[d]++;
        l->ldefs[d] += l->f->blocks[i] == l->b;
      }
    }
}

// The constant that o is, by its only definition or as it stands.
static bool is_const(IrOperand *o, IrInst **def, int64_t *v) {
  if (o->kind == IRO_IMM) {
    *v = o->imm;
    return true;
  }
  IrInst *d = o->kind == IRO_VREG ? def[o->vreg] : NULL;
  if (!d || d->op != IR_CONST || irt_is_fp(d->type))
    return false;
  *v = d->imm;
  return true;
}

static Insn *insn_of(char *text, Token *tok, IrType t, bool operand) {
  Type *ty = vector_of(ty_int, irt_size(t) / 4, NULL);
  Node arg = {.kind = ND_NULL_EXPR, .ty = ty, .tok = tok}, *args = operand ? &arg : NULL;
  return new_insn(INSN_PURE, text, ty, &args, tok);
}

// The forms with constants, for operands that became constants by inlining: a shift
// count in a vector register (x86), a splat (arm64).
static void constant_operand(IrInst *in, IrInst **def) {
  char *s = in->insn->s.text;
  int64_t v;
  if (target.arch == ARCH_ARM64) {
    if (in->nargs == 1 && !strncmp(s, "dup %0.", 7) && strstr(s, ", %w1") && !strstr(s, "%0.8") && !strstr(s, "%0.4h") &&
        !strstr(s, "%0.2") && in->type == IRT_V128 && is_const(&in->args[0], def, &v) && v >= 0 && v < 256) {
      in->insn = insn_of(format("movi %.*s, #%d", (int)(strchr(s, ',') - s - 4), s + 4, (int)v), in->tok, in->type, false);
      in->nargs = 0;
    }
    return;
  }
  if (in->nargs != 2 || !irt_is_vec(in->type) || in->args[1].kind != IRO_VREG)
    return;
  bool vex = *s == 'v';
  s += vex;
  if (strncmp(s, "psll", 4) && strncmp(s, "psrl", 4) && strncmp(s, "psra", 4))
    return;
  if (strcmp(s + 5, vex ? " %2, %1, %0" : " %2, %0"))
    return;
  IrInst *d = def[in->args[1].vreg];
  if (!d || d->op != IR_INSN || d->nargs != 1 || strcmp(d->insn->s.text + (vex && *d->insn->s.text == 'v'), "movd %k1, %0") ||
      !is_const(&d->args[0], def, &v))
    return;
  v = (uint32_t)v > 255 ? 255 : (uint32_t)v;
  in->insn = insn_of(format(vex ? "v%.5s $%d, %%1, %%0" : "%.5s $%d, %%0", s, (int)v), in->tok, in->type, true);
  in->nargs = 1;
}

// Better operands of instructions. Those without a text give a vector the type of
// its low half (or of twice its size); on arm64 the others can name the register
// that it comes from.
static void better_operands(IrFunc *f) {
  IrInst **def = calloc(f->nvregs + 1, sizeof(IrInst *));   // the only definition of a vreg
  int *uses = calloc(f->nvregs + 1, sizeof(int));
  bool *many = calloc(f->nvregs + 1, sizeof(bool)), any = false;
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      any |= in->op == IR_INSN;
      if (in->has_dst) {
        many[in->dst] |= def[in->dst] != NULL;
        def[in->dst] = in;
      }
    }
  for (int v = 0; v < f->nvregs; v++)
    if (many[v])
      def[v] = NULL;
  for (int i = 0; any && i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k], *d;
      for (int j = 0; target.arch == ARCH_ARM64 && in->op == IR_INSN && j < in->nargs; j++)
        while (j >= in->insn->tied && in->args[j].kind == IRO_VREG && (d = def[in->args[j].vreg]) && d->op == IR_INSN &&
               d->insn->is_move && d->nargs == 1 && d->args[0].kind == IRO_VREG && irt_is_fp(d->type) &&
               irt_is_fp(d->args[0].type) && def[d->args[0].vreg])
          in->args[j] = d->args[0];
      if (in->op == IR_INSN && in->insn->kind == INSN_PURE && in->has_dst && !in->insn_mem)
        constant_operand(in, def);
      int n = ir_inst_uses(in, NULL, 0);
      int **u = calloc(n + 1, sizeof(int *));
      ir_inst_uses(in, u, n);
      for (int j = 0; j < n; j++)
        uses[*u[j]]++;
      free(u);
    }
  // Definitions that nothing uses any more; from the end, so that chains go.
  for (int i = f->nblocks - 1; any && i >= 0; i--) {
    IrBlock *b = f->blocks[i];
    int n = b->ninsts;
    for (int k = b->ninsts - 1; k >= 0; k--) {
      IrInst *in = &b->insts[k];
      if (in->op == IR_INSN && in->insn->kind == INSN_PURE && in->has_dst && !uses[in->dst] && !in->insn_mem) {
        for (int j = 0; j < in->nargs; j++)
          if (in->args[j].kind == IRO_VREG)
            uses[in->args[j].vreg]--;
        memmove(in, in + 1, sizeof(IrInst) * (n - k - 1));
        n--;
      }
    }
    b->ninsts = n;
  }
  free(uses);
  free(def);
  free(many);
}

// Marks the loads and stores whose address is a multiple of 16 in every iteration:
// an array with that alignment, and an index that starts and advances suitably.
static void find_aligned(VLoop *l) {
  for (int k = 0; k < l->b->ninsts; k++) {
    IrInst *in = &l->b->insts[k];
    Iv *iv = ir_has_addr(in) && in->addr.has_index ? find_iv(l, in->addr.index) : NULL;
    if (!iv || !iv->known || in->type != IRT_V128 || (in->op != IR_LOAD && in->op != IR_STORE))
      continue;
    int64_t start = in->addr.offset + iv->init * in->addr.scale, step = iv->step * in->addr.scale;
    IrInst at = *in;
    at.addr.has_index = false;
    at.addr.offset = start;
    if (step % 16 == 0 && ir_aligned16(l->f, &at))
      in->exact = true;
  }
}

void ir_vec_loops(IrFunc *f) {
  if (!have_vectors)
    return;
  bool arm64 = target.arch == ARCH_ARM64;
  better_operands(f);
  for (int i = 1; i < f->nblocks; i++) {
    if (!is_loop(f->blocks[i]))
      continue;
    VLoop l = {.f = f, .b = f->blocks[i]};
    l.ph = new_preheader(f, i++);
    do {
      count_defs(&l);
      find_ivs(&l);
    } while (drop_unused(&l) || merge_ivs(&l) || move_test(&l));
    find_aligned(&l);
    int vs[MAX_IVS], n = l.n;
    for (int j = 0; j < n; j++)
      vs[j] = l.iv[j].v;
    for (int j = 0; arm64 && j < n; j++) {
      count_defs(&l);
      find_ivs(&l);
      Iv *iv = find_iv(&l, vs[j]);
      if (iv && iv->nindex && f->vregs[vs[j]].type == IRT_I64)
        byte_index(&l, iv);
    }
    if (arm64)
      bound_reg(&l);
    free(l.ndefs);
    free(l.ldefs);
  }
  ir_compute_cfg(f);
}
