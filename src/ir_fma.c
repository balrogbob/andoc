// ir_fma.c - fused multiply-add: a * b + c with one rounding (-ffp-contract=fast).
//
// The rule is gcc's (convert_mult_to_fma), so that results agree with its: a
// product is fused if every use of it is an addition or subtraction in the same
// block with another value as its other operand, and then with all of them.
#include "insn.h"
#include "ir.h"

#define MAX_USES 16
#define MAX_DISTANCE 1000   // from the product to its last use

static int counted;          // registers from here on are new: uses and defs lack them

// An operation on floating-point numbers or vectors of them, with an IrOp of its own or
// an IR_INSN with a text of vector.c or the headers.
typedef struct {
  IrOp op;           // IR_FMUL, IR_FADD, IR_FSUB, IR_FNEG
  IrOperand *a, *b;
  char shape[8];     // vectors: "ps", "pd"; arm64: ".4s" and so on. Scalars: ""
  char *last;        // arm64: the text of the product's second operand after its
                     // number: the shape, or a lane
} Fp;

static bool decode(IrInst *in, Fp *r) {
  bool arm = target.arch == ARCH_ARM64;
  *r = (Fp){.op = in->op, .a = &in->a, .b = &in->b};
  switch (in->op) {
  case IR_FMUL: case IR_FADD: case IR_FSUB: case IR_FNEG:
    return true;
  case IR_VBIN:
    r->op = in->vop;
    strcpy(r->shape, in->lane == IRT_F32 ? arm ? ".4s" : "ps" : arm ? ".2d" : "pd");
    r->last = r->shape;
    return r->op == IR_FMUL || r->op == IR_FADD || r->op == IR_FSUB;
  case IR_INSN:
    break;
  default:
    return false;
  }
  if (in->insn->kind != INSN_PURE || in->insn_mem || !in->has_dst || in->nargs < 1)
    return false;
  char *t = in->insn->s.text;
  if (*t != (arm ? 'f' : 'v'))   // it may be empty, too
    return false;
  r->a = &in->args[0];
  r->b = in->nargs == 2 ? &in->args[1] : NULL;
  r->op = !strncmp(t + 1, "mul", 3) ? IR_FMUL : !strncmp(t + 1, "add", 3) ? IR_FADD : !strncmp(t + 1, "sub", 3) ? IR_FSUB
          : !strncmp(t + 1, "neg", 3) ? IR_FNEG : IR_NUM_OPS;
  if (r->op == IR_NUM_OPS || (r->op != IR_FNEG && !r->b))
    return false;
  if (!arm) {                  // "vmulps %2, %1, %0"
    memcpy(r->shape, t + 4, 2);
    return r->op != IR_FNEG && (!strncmp(t + 4, "ps ", 3) || !strncmp(t + 4, "pd ", 3)) &&
           !strcmp(t + 6, " %2, %1, %0");
  }
  if (strncmp(t + 4, " %0.", 4))     // "fmul %0.4s, %1.4s, %2.s[0]"
    return false;
  int n = strcspn(t + 7, ",");
  if (n > 3)
    return false;
  memcpy(r->shape, t + 7, n);
  char *same = format("%%0%s, %%1%s", r->shape, r->shape);
  if (strncmp(t + 5, same, strlen(same)))
    return false;
  t += 5 + strlen(same);
  if (r->op == IR_FNEG)
    return !*t;
  if (strncmp(t, ", %2", 4))
    return false;
  r->last = t + 4;
  return r->op == IR_FMUL || !strcmp(r->last, r->shape);
}

static bool is_reg(IrOperand *o, int v) { return o && o->kind == IRO_VREG && o->vreg == v; }

// One use of a product.
typedef struct {
  int at;            // of the addition or subtraction in the block
  int neg;           // of the negation in between, or -1
  IrOperand c;
  bool minus_product, minus_c;
} Use;

// Whether the instruction k of b, which reads the product v, can be fused with it.
static bool fusible(IrBlock *b, int k, int v, Fp *mul, IrType type, Use *u) {
  Fp s;
  IrInst *in = &b->insts[k];
  if (!decode(in, &s) || in->type != type || strcmp(s.shape, mul->shape) || s.op == IR_FMUL || s.op == IR_FNEG)
    return false;
  bool first = is_reg(s.a, v);
  if (first == is_reg(s.b, v))
    return false;                // both: 2 * a * b
  u->at = k;
  u->c = first ? *s.b : *s.a;
  u->minus_product ^= s.op == IR_FSUB && !first;
  u->minus_c = s.op == IR_FSUB && first;
  return u->c.kind == IRO_VREG;
}

// Whether o, the other operand of the instruction k of b, is a product too, with the
// consequence that this one stays as it is.
static bool other_product(IrBlock *b, int k, IrOperand *o, Fp *mul, bool arm_vector_minus, const int *uses) {
  Fp s;
  while (--k >= 0)
    if (b->insts[k].has_dst && b->insts[k].dst == o->vreg) {
      if (!decode(&b->insts[k], &s) || s.op != IR_FMUL)
        return false;
      if (s.a->kind == IRO_VREG && s.b->kind == IRO_VREG && is_reg(mul->b, s.a->vreg) && is_reg(mul->a, s.b->vreg))
        return true;             // a * b - b * a is 0
      return arm_vector_minus && uses[o->vreg] == 1;     // a * b - c * d is better done with fmls
    }
  return false;
}

static Insn *fma_insn(char *text, IrType type, Token *tok, int nargs) {
  Type *ty = type == IRT_F32 ? ty_float : type == IRT_F64 ? ty_double : vector_of(ty_int, irt_size(type) / 4, NULL);
  Node n[3], *args = NULL;
  for (int i = nargs - 1; i >= 0; i--) {
    n[i] = (Node){.kind = ND_NULL_EXPR, .ty = ty, .tok = tok, .next = args};
    args = &n[i];
  }
  return new_insn(INSN_PURE, text, ty, &args, tok);
}

// Marks an instruction that is no longer needed; ir_fuse removes it.
static void drop(IrInst *in) {
  in->op = IR_NUM_OPS;
  in->has_dst = false;
  in->a = in->b = (IrOperand){0};
  in->nargs = 0;
}

static void set_insn(IrInst *in, Insn *insn, IrOperand *args, int nargs) {
  in->op = IR_INSN;
  in->insn = insn;
  in->args = xcalloc(nargs, sizeof(IrOperand));
  memcpy(in->args, args, nargs * sizeof(IrOperand));
  in->nargs = nargs;
  in->a = in->b = (IrOperand){0};
  in->vop = 0;
}

// in becomes the use u of the product a * b.
static void fuse(IrInst *in, Use *u, Fp *mul, IrOperand a, IrOperand b, const int *uses, bool c_is_load) {
  if (target.arch == ARCH_ARM64) {
    if (!*mul->shape) {
      char *op = u->minus_product ? u->minus_c ? "fnmadd" : "fmsub" : u->minus_c ? "fnmsub" : "fmadd";
      char r = in->type == IRT_F32 ? 's' : 'd';
      set_insn(in, fma_insn(format("%s %%%c0, %%%c1, %%%c2, %%%c3", op, r, r, r, r), in->type, in->tok, 3),
               (IrOperand[]){a, b, u->c}, 3);
      return;
    }
    set_insn(in, fma_insn(format("%s %%0%s, %%2%s, %%3%s", u->minus_product ? "fmls" : "fmla", mul->shape, mul->shape, mul->last),
                          in->type, in->tok, 3), (IrOperand[]){u->c, a, b}, 3);
    return;
  }
  bool scalar = !*mul->shape;
  char *op = u->minus_product ? u->minus_c ? "vfnmsub" : "vfnmadd" : u->minus_c ? "vfmsub" : "vfmadd";
  char *type = scalar ? in->type == IRT_F32 ? "ss" : "sd" : mul->shape;
  char *mem = !scalar ? "{mu}" : in->type == IRT_F32 ? "{m4}" : "{m8}";
  // The result takes the place of c, as sums want it, or of a, if c is still needed or
  // can be read from memory.
  if (uses[b.vreg] == 1 && uses[a.vreg] != 1) {
    IrOperand t = a;
    a = b;
    b = t;
  }
  bool into_a = uses[a.vreg] == 1 && !is_reg(&b, a.vreg) && (uses[u->c.vreg] > 1 || c_is_load) && in->dst != u->c.vreg;
  set_insn(in, fma_insn(format("%s%s%s%s %%3, %%2, %%0", mem, op, into_a ? "213" : "231", type), in->type, in->tok, 3),
           into_a ? (IrOperand[]){a, b, u->c} : (IrOperand[]){u->c, a, b}, 3);
}

// Fuses the product that the instruction k computes, if that can be done.
static bool fuse_product(IrFunc *f, IrBlock *bl, int k, int *uses, const int *defs) {
  Fp mul;
  IrInst *in = &bl->insts[k];
  if (!decode(in, &mul) || mul.op != IR_FMUL || mul.a->kind != IRO_VREG || mul.b->kind != IRO_VREG)
    return false;
  int p = in->dst, n = uses[p], found = 0, nneg = 0;
  if (defs[p] != 1 || !n || n > MAX_USES)
    return false;
  IrOperand a = *mul.a, b = *mul.b;
  Use u[MAX_USES];
  // arm64 has no form of fmla that subtracts the sum: c has to be negated, in the place
  // of the product.
  bool arm_vector = target.arch == ARCH_ARM64 && *mul.shape;
  bool changed = false;          // a or b have other values now
  int neg = -1, q = -1;          // -p is in q
  for (int j = k + 1; found < n; j++) {
    if (j == bl->ninsts || j > k + MAX_DISTANCE)
      return false;
    IrInst *w = &bl->insts[j];
    int *r[64], m = ir_inst_uses(w, r, 64);
    bool reads_p = false, reads_q = false;
    for (int i = 0; i < MIN(m, 64); i++) {
      reads_p |= *r[i] == p;
      reads_q |= *r[i] == q;
    }
    if (m > 64 || (reads_p && reads_q))
      return false;
    Fp s;
    if (reads_p && q < 0 && decode(w, &s) && s.op == IR_FNEG && w->type == in->type && !strcmp(s.shape, mul.shape) &&
        w->dst < counted && uses[w->dst] == 1 && defs[w->dst] == 1) {
      neg = j;
      q = w->dst;
    } else if (reads_p || reads_q) {
      u[found] = (Use){.neg = reads_q ? neg : -1, .minus_product = reads_q};
      if (changed || !fusible(bl, j, reads_q ? q : p, &mul, in->type, &u[found]))
        return false;
      bool negate = arm_vector && u[found].minus_c;
      if ((negate && nneg++) || other_product(bl, j, &u[found].c, &mul, negate, uses))
        return false;
      found++;
      if (reads_q)
        q = -1;
    }
    changed |= w->has_dst && (w->dst == a.vreg || w->dst == b.vreg);
  }
  uses[a.vreg] += n - 1;
  uses[b.vreg] += n - 1;
  uses[p] = 0;
  for (int i = 0; i < n; i++) {
    IrInst *w = &bl->insts[u[i].at];
    bool c_is_load = false;
    for (int j = u[i].at - 1; j > k && !c_is_load; j--)
      if (bl->insts[j].has_dst && bl->insts[j].dst == u[i].c.vreg) {
        c_is_load = bl->insts[j].op == IR_LOAD || bl->insts[j].op == IR_CONST;
        break;
      }
    fuse(w, &u[i], &mul, a, b, uses, c_is_load);
    if (u[i].neg >= 0)
      drop(&bl->insts[u[i].neg]);
  }
  IrInst old = *in;
  drop(in);
  for (int i = 0; arm_vector && i < n; i++) {
    if (!u[i].minus_c)
      continue;
    int at = u[i].at;
    memmove(in, in + 1, (at - k - 1) * sizeof(IrInst));
    IrInst *w = &bl->insts[at - 1];
    *w = old;
    w->dst = ir_new_vreg(f, old.type, NULL);
    set_insn(w, fma_insn(format("fneg %%0%s, %%1%s", mul.shape, mul.shape), old.type, old.tok, 1), &u[i].c, 1);
    bl->insts[at].args[0].vreg = w->dst;
  }
  return true;
}

// A product of the block, by its register, and its place in the source.
typedef struct {
  char *loc;
  int at, dst;
} Product;

static int by_place(const void *pa, const void *pb) {
  const Product *a = pa, *b = pb;
  return a->loc != b->loc ? a->loc < b->loc ? -1 : 1 : a->at - b->at;
}

void ir_fuse(IrFunc *f) {
  if (!opt_fp_contract || (target.arch == ARCH_X86_64 && !(f->fn->isa & ISA_FMA)))
    return;
  bool any = false;
  for (int i = 0; i < f->nblocks && !any; i++)
    for (int k = 0; k < f->blocks[i]->ninsts && !any; k++) {
      Fp s;
      any = decode(&f->blocks[i]->insts[k], &s) && s.op == IR_FMUL;
    }
  if (!any)
    return;
  int *uses, *defs;
  ir_count_regs(f, &uses, &defs);
  counted = f->nvregs;
  Product *list = NULL;
  int cap = 0;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    int np = 0;
    char *loc = NULL;
    for (int k = 0; k < b->ninsts; k++) {
      Fp s;
      IrInst *in = &b->insts[k];
      if (!decode(in, &s) || s.op != IR_FMUL)
        continue;
      if (np == cap)
        list = realloc(list, (cap = cap * 2 + 16) * sizeof *list);
      if (in->tok)
        loc = in->tok->loc;
      list[np++] = (Product){loc, k, in->dst};
    }
    // For a * b + c * d gcc fuses a * b, the first in the source. In a block the
    // second operand is often computed first.
    qsort(list, np, sizeof *list, by_place);
    any = false;
    for (int j = 0; j < np; j++) {
      int k = list[j].at;        // or before that, after a negation was put in
      while (k >= 0 && !(b->insts[k].has_dst && b->insts[k].dst == list[j].dst))
        k--;
      any |= k >= 0 && fuse_product(f, b, k, uses, defs);
    }
    int n = 0;
    for (int k = 0; any && k < b->ninsts; k++)
      if (b->insts[k].op != IR_NUM_OPS)
        b->insts[n++] = b->insts[k];
    if (any) {
      b->ninsts = n;
      have_vectors = true;       // there are instructions with a text
    }
  }
  free(list);
  free(uses);
  free(defs);
}
