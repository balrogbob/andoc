// ir_carry.c - keeps what a loop stores for its next iteration
//
//   for (...) a[i] = a[i - 1] + b[i];
//
// loads what the iteration before has just stored, and each iteration waits for
// that load. ir_carry_loads() runs at the end of ir_optimize, on loops of one
// block: the value stays in a register instead, and the first one is loaded
// before the loop.
//
// The addresses of a load L and a store S are written as sums of values that the
// registers have at the start of an iteration. If both have the same terms and
// their distance is what L's address moves by in one iteration, L reads what S
// stored in the iteration before, unless another store in between may have
// written there.
#include "ir.h"
#include <stdlib.h>
#include <string.h>

#define MAX_TERMS 4
#define MAX_CARRIED 4          // per loop: each takes a register

typedef struct {
  IrAddrKind kind;             // IRA_VREG: no slot or symbol
  int slot;
  Obj *sym;
  struct { int v; int64_t mul; } t[MAX_TERMS];
  int n;
  int64_t k;
  int64_t step;                // what one iteration adds
} Form;

static IrInst *last(IrBlock *b) { return &b->insts[b->ninsts - 1]; }

static bool add_term(Form *f, int v, int64_t mul) {
  int i = 0;
  while (i < f->n && f->t[i].v != v)
    i++;
  if (i == f->n) {
    if (f->n == MAX_TERMS)
      return false;
    f->t[f->n].v = v;
    f->t[f->n++].mul = 0;
  }
  f->t[i].mul += mul;
  if (!f->t[i].mul)
    f->t[i] = f->t[--f->n];
  return true;
}

// Adds mul * v, with the value that v has before instruction pos of b. If step is
// not set, f->step stays as it is.
static bool add_value(IrFunc *fn, IrBlock *b, Form *f, int v, int64_t mul, int pos, int depth, bool step) {
  if (depth > 6 || fn->vregs[v].type != IRT_I64)
    return false;
  int d = pos - 1;
  while (d >= 0 && !(b->insts[d].has_dst && b->insts[d].dst == v))
    d--;
  if (d < 0) {                 // from before this iteration
    int def = -1;
    for (int k = pos; step && k < b->ninsts; k++)
      if (b->insts[k].has_dst && b->insts[k].dst == v) {
        if (def >= 0)
          return false;
        def = k;
      }
    if (def >= 0) {
      Form next = {0};
      if (!add_value(fn, b, &next, v, 1, def + 1, depth + 1, false) || next.n != 1 || next.t[0].v != v || next.t[0].mul != 1)
        return false;
      f->step += next.k * mul;
    }
    return add_term(f, v, mul);
  }
  IrInst *in = &b->insts[d];
  if (in->type != IRT_I64)
    return false;
  bool imm = in->b.kind == IRO_IMM;
  switch (in->op) {
  case IR_CONST:
    f->k += in->imm * mul;
    return true;
  case IR_MOV:
    if (in->a.kind == IRO_IMM) {
      f->k += in->a.imm * mul;
      return true;
    }
    break;
  case IR_ADD: case IR_SUB:
    if (in->a.kind != IRO_VREG)
      return false;
    if (imm)
      f->k += in->op == IR_SUB ? -in->b.imm * mul : in->b.imm * mul;
    else if (!add_value(fn, b, f, in->b.vreg, in->op == IR_SUB ? -mul : mul, d, depth + 1, step))
      return false;
    break;
  case IR_SHL:
    if (!imm || in->b.imm < 0 || in->b.imm > 16)
      return false;
    mul *= 1LL << in->b.imm;
    break;
  case IR_MUL:
    if (!imm || in->b.imm > 65536 || in->b.imm < -65536)
      return false;
    mul *= in->b.imm;
    break;
  case IR_ADDR:
    if (in->addr.kind != IRA_VREG)
      return false;
    f->k += in->addr.offset * mul;
    if (in->addr.has_index && !add_value(fn, b, f, in->addr.index, mul * in->addr.scale, d, depth + 1, step))
      return false;
    return add_value(fn, b, f, in->addr.vreg, mul, d, depth + 1, step);
  default:
    return false;
  }
  if (mul > 1LL << 32 || mul < -(1LL << 32))
    return false;
  return in->a.kind == IRO_VREG && add_value(fn, b, f, in->a.vreg, mul, d, depth + 1, step);
}

// The address of the load or store at pos.
static bool form_of(IrFunc *fn, IrBlock *b, int pos, Form *f) {
  IrAddr *a = &b->insts[pos].addr;
  *f = (Form){.kind = a->kind, .k = a->offset};
  if (a->kind == IRA_SLOT)
    f->slot = a->slot;
  else if (a->kind == IRA_SYM)
    f->sym = a->sym;
  else if (!add_value(fn, b, f, a->vreg, 1, pos, 0, true))
    return false;
  return !a->has_index || add_value(fn, b, f, a->index, a->scale, pos, 0, true);
}

static bool same_terms(Form *a, Form *b) {
  if (a->kind != b->kind || a->slot != b->slot || a->sym != b->sym || a->n != b->n || a->step != b->step)
    return false;
  for (int i = 0; i < a->n; i++) {
    int j = 0;
    while (j < b->n && (b->t[j].v != a->t[i].v || b->t[j].mul != a->t[i].mul))
      j++;
    if (j == b->n)
      return false;
  }
  return true;
}

// The operations that a loop may have. The others may write memory.
static bool harmless(IrInst *in) {
  return in->op < IR_LOAD || in->op == IR_LOAD || in->op == IR_ADDR || in->op == IR_CBR;
}

// Whether instructions from..to leave alone the n bytes at f, moved by `ahead`.
static bool untouched(IrFunc *fn, IrBlock *b, int from, int to, IrInst *load, Form *f, int64_t ahead) {
  for (int k = from; k <= to; k++) {
    IrInst *in = &b->insts[k];
    if (harmless(in) || (in->op == IR_STORE && in->alias && load->alias && in->alias != load->alias))
      continue;
    Form w;
    if (in->op != IR_STORE || !form_of(fn, b, k, &w) || !same_terms(&w, f) ||
        (w.k < f->k + ahead + load->mem_size && f->k + ahead < w.k + in->mem_size))
      return false;
  }
  return true;
}

// The address of f before the loop, if one address can be that.
static bool address_of(Form *f, IrAddr *a) {
  *a = (IrAddr){.kind = f->kind, .slot = f->slot, .sym = f->sym, .offset = f->k};
  if (f->k > 1 << 30 || f->k < -(1 << 30))
    return false;
  int i = 0;
  if (f->kind == IRA_VREG) {
    while (i < f->n && f->t[i].mul != 1)
      i++;
    if (i == f->n)
      return false;
    a->kind = IRA_VREG;
    a->vreg = f->t[i].v;
  }
  int rest = f->n - (f->kind == IRA_VREG);
  if (rest > 1)
    return false;
  if (rest) {
    int j = f->kind == IRA_VREG ? 1 - i : 0;
    int64_t m = f->t[j].mul;
    if (m != 1 && m != 2 && m != 4 && m != 8)
      return false;
    a->has_index = true;
    a->index = f->t[j].v;
    a->scale = (int8_t)m;
  }
  return true;
}

static IrInst *insert(IrBlock *b, int at) {
  ir_append(b, IR_MOV);
  memmove(&b->insts[at + 1], &b->insts[at], sizeof(IrInst) * (b->ninsts - 1 - at));
  memset(&b->insts[at], 0, sizeof(IrInst));
  return &b->insts[at];
}

// The block that runs just before the loop b and only then.
static IrBlock *preheader(IrFunc *f, IrBlock *b) {
  IrBlock *p = b->preds[b->preds[0] == b];
  if (ir_unwind(p))
    return NULL;
  if (last(p)->op == IR_JMP)
    return p;
  if ((last(p)->op != IR_CBR && last(p)->op != IR_BR) || last(p)->target[0] == last(p)->target[1])
    return NULL;
  IrBlock *n = ir_new_block(f);
  IrInst *j = ir_append(n, IR_JMP);
  j->target[0] = b;
  last(p)->target[last(p)->target[1] == b] = n;
  b->preds[b->preds[0] == b] = n;
  return n;
}

static bool carry(IrFunc *f, IrBlock *b) {
  for (int l = 0; l < b->ninsts; l++) {
    IrInst *in = &b->insts[l];
    if (in->op != IR_LOAD || in->is_volatile || irt_is_vec(in->type))
      continue;
    Form lf;
    if (!form_of(f, b, l, &lf) || !lf.step)
      continue;
    for (int s = b->ninsts - 1; s > l; s--) {
      IrInst *st = &b->insts[s];
      Form sf;
      if (st->op != IR_STORE || st->is_volatile || st->mem_size != in->mem_size || st->a.kind != IRO_VREG)
        continue;
      IrType vt = f->vregs[st->a.vreg].type;
      bool narrow = in->mem_size < irt_size(in->type);
      if (narrow ? irt_is_fp(in->type) || irt_is_fp(vt) || (in->type == IRT_I32 && vt != IRT_I32) ||
                       (vt == IRT_I64 && in->type != vt)
                 : vt != in->type)
        continue;
      if (!form_of(f, b, s, &sf) || !same_terms(&sf, &lf) || sf.k - lf.k != lf.step)
        continue;
      IrAddr first;
      if (!untouched(f, b, s + 1, b->ninsts - 1, in, &lf, lf.step) || !untouched(f, b, 0, l - 1, in, &lf, 0) ||
          !address_of(&lf, &first))
        break;
      IrBlock *p = preheader(f, b);
      if (!p)
        return false;
      IrInst load = *in;
      int r = ir_new_vreg(f, in->type, NULL);
      IrOperand value = st->a;
      in->op = IR_MOV;
      in->a = (IrOperand){.kind = IRO_VREG, .type = load.type, .vreg = r};
      in->alias = in->mem_size = 0;
      in->is_bool = false;
      in->addr = (IrAddr){0};
      IrInst *keep = insert(b, s + 1);
      keep->op = !narrow ? IR_MOV : load.mem_signed ? IR_SEXT : IR_ZEXT;
      keep->type = load.type;
      keep->bits = narrow ? 8 * load.mem_size : 0;
      keep->has_dst = true;
      keep->dst = r;
      keep->a = value;
      IrInst *pre = insert(p, p->ninsts - 1);
      *pre = load;
      pre->dst = r;
      pre->addr = first;
      return true;
    }
  }
  return false;
}

// Removes the address arithmetic that nothing uses any more.
static void drop_unused(IrFunc *f) {
  int *uses = calloc(f->nvregs + 1, sizeof(int)), cap = 16;
  int **ops = malloc(sizeof(int *) * cap);
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      if (4 + in->nargs > cap)
        ops = realloc(ops, sizeof(int *) * (cap = 2 * (4 + in->nargs)));
      for (int n = ir_inst_uses(in, ops, cap) - 1; n >= 0; n--)
        uses[*ops[n]]++;
    }
  for (bool again = true; again;) {
    again = false;
    for (int i = 0; i < f->nblocks; i++) {
      IrBlock *b = f->blocks[i];
      for (int k = b->ninsts - 1; k >= 0; k--) {
        IrInst *in = &b->insts[k];
        if (!in->has_dst || uses[in->dst] || (in->op >= IR_SDIV && in->op <= IR_UREM) ||
            !(in->op < IR_CMP || in->op == IR_SEXT || in->op == IR_ZEXT || in->op == IR_ADDR))
          continue;
        for (int n = ir_inst_uses(in, ops, cap) - 1; n >= 0; n--)
          uses[*ops[n]]--;
        memmove(in, in + 1, sizeof(IrInst) * (b->ninsts-- - k - 1));
        again = true;
      }
    }
  }
  free(ops);
  free(uses);
}

void ir_carry_loads(IrFunc *f) {
  ir_compute_edges(f);
  int n = f->nblocks;
  bool any = false;
  for (int i = 0; i < n; i++) {
    IrBlock *b = f->blocks[i];
    if (!b->ninsts || b->pad || last(b)->op != IR_CBR || (last(b)->target[0] == b) == (last(b)->target[1] == b) ||
        b->npreds != 2 || b->ninsts > 400)
      continue;
    for (int k = 0; k < MAX_CARRIED && carry(f, b); k++)
      any = true;
  }
  if (any) {
    drop_unused(f);
    ir_compute_edges(f);
  }
}
