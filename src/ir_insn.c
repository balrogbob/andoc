// ir_insn.c - vectors and their instructions (IR_INSN) in the IR. See docs/SIMD.md.
#include "insn.h"
#include "ir.h"

// in, which defines a vector, becomes the instruction for zero.
void ir_vec_zero(IrInst *in) {
  static Insn *of[2];
  bool wide = in->type == IRT_V256;
  Insn *zero = of[wide];
  if (!zero) {
    Node *none = NULL;
    Token *tok = in->tok;
    zero = new_insn(INSN_PURE, target.arch == ARCH_ARM64 ? "movi %0.2d, #0" : wide ? "pxor %x0, %x0" : "pxor %0, %0",
                    vector_of(ty_int, wide ? 8 : 4, NULL), &none, tok);
    of[wide] = zero;
  }
  in->op = IR_INSN;
  in->insn = irt_is_vec(in->type) && target.arch == ARCH_X86_64 && (opt_isa & ISA_AVX) ? insn_vex(zero) : zero;
}

// Whether the address is a multiple of 16 for sure.
bool ir_aligned16(IrFunc *f, IrInst *in) {
  if (in->exact)
    return true;
  IrAddr *a = &in->addr;
  if (a->has_index || a->offset % 16)
    return false;
  // The alignment of a static array is ours to choose, like that of a slot.
  if (a->kind == IRA_SYM && a->sym->is_static && a->sym->is_definition && !a->sym->is_function && !a->sym->section &&
      a->sym->align < 16 && a->sym->ty->size >= 16)
    a->sym->align = 16;
  return a->kind == IRA_SLOT ? f->slots[a->slot].align >= 16
                             : a->kind == IRA_SYM && a->sym->is_definition && MAX(a->sym->align, a->sym->ty->align) >= 16;
}

// Whether w leaves the memory alone that the load ld reads.
static bool keeps_memory(IrInst *w, IrInst *ld) {
  switch (w->op) {
  case IR_CALL: case IR_ASM: case IR_COPY: case IR_ZERO: case IR_PARAM:
  case IR_ALOAD: case IR_ASTORE: case IR_XCHG: case IR_RMW: case IR_CAS: case IR_FENCE:
    return false;
  case IR_INSN:
    return w->insn->kind != INSN_STORE;
  case IR_STORE: case IR_VSTORE: {
    IrAddr *a = &w->addr, *b = &ld->addr;
    if (w->alias && ld->alias && w->alias != ld->alias)
      return true;
    if (a->kind != b->kind || a->has_index || b->has_index)
      return false;
    if (a->kind == IRA_SLOT ? a->slot != b->slot : a->kind == IRA_SYM ? a->sym != b->sym : a->vreg != b->vreg)
      return a->kind != IRA_VREG;
    int n = w->op == IR_VSTORE ? 16 : w->mem_size;
    return a->offset + n <= b->offset || b->offset + ld->mem_size <= a->offset;
  }
  default:
    return true;
  }
}

// Whether the two operands can change places.
static bool commutes(Insn *s) {
  static char *ops[] = {"paddb", "paddw", "paddd", "paddq", "pmullw", "pmulld", "pmuludq", "pmaddwd", "pmulhw", "pmulhuw",
                        "pand", "por", "pxor", "pavgb", "pavgw", "pminub", "pmaxub", "pminsw", "pmaxsw", "pcmpeqb",
                        "pcmpeqw", "pcmpeqd", "addps", "addpd", "mulps", "mulpd", "andps", "andpd", "orps", "orpd",
                        "xorps", "xorpd"};
  char *t = s->s.text;
  bool vex = *t == 'v';
  t += vex;
  int n = strcspn(t, " ");
  if (strcmp(t + n, vex ? " %2, %1, %0" : " %2, %0"))
    return false;
  for (size_t i = 0; i < sizeof ops / sizeof *ops; i++)
    if ((int)strlen(ops[i]) == n && !memcmp(ops[i], t, n))
      return true;
  return false;
}

// The load that gives operand j of the instruction k of b, if it can be read by the
// instruction instead.
static IrInst *foldable_load(IrFunc *f, IrBlock *b, int k, int j, const int *uses, const int *defs) {
  IrInst *in = &b->insts[k];
  IrOperand *o = &in->args[j];
  bool gpr = o->kind == IRO_VREG && !irt_is_fp(o->type) && in->nargs == 1;   // movd, movq
  if (o->kind != IRO_VREG || !(irt_is_fp(o->type) || gpr) || uses[o->vreg] != 1 || defs[o->vreg] != 1 ||
      (in->insn->tied && in->nargs == 1))
    return NULL;
  for (int i = 0; i < in->nargs; i++)
    if (!irt_is_fp(in->args[i].type) && !gpr)
      return NULL;
  int at = k - 1;
  while (at >= 0 && !(b->insts[at].has_dst && b->insts[at].dst == o->vreg))
    at--;
  IrInst *ld = at < 0 ? NULL : &b->insts[at];
  if (!ld || ld->op != IR_LOAD || ld->is_volatile || ld->mem_size < in->insn->mem_size ||
      (in->insn->mem_aligned && !ir_aligned16(f, ld)))
    return NULL;
  for (int q = at + 1; q < k; q++) {
    IrInst *w = &b->insts[q];
    if (!keeps_memory(w, ld) || (w->has_dst && ((ld->addr.kind == IRA_VREG && ld->addr.vreg == w->dst) ||
                                               (ld->addr.has_index && ld->addr.index == w->dst))))
      return NULL;
  }
  return ld;
}

// Gives the instructions of a function with AVX the VEX encoding: its own, and
// those that came from functions without AVX by inlining.
void ir_vex(IrFunc *f) {
  if (target.arch != ARCH_X86_64 || !(f->fn->isa & ISA_AVX))
    return;
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++)
      if (f->blocks[i]->insts[k].op == IR_INSN)
        f->blocks[i]->insts[k].insn = insn_vex(f->blocks[i]->insts[k].insn);
}

// How often each register is read and written; the caller frees both.
void ir_count_regs(IrFunc *f, int **uses_ptr, int **defs_ptr) {
  int *uses = xcalloc(f->nvregs + 1, sizeof(int)), *defs = xcalloc(f->nvregs + 1, sizeof(int));
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      int *p[64], n = ir_inst_uses(in, p, 64);
      if (n > 64) {        // a call: its arguments count as used by others too
        for (int j = 0; j < in->nargs; j++)
          if (in->args[j].kind == IRO_VREG)
            uses[in->args[j].vreg] += 2;
        n = 0;
      }
      for (int j = 0; j < n; j++)
        uses[*p[j]]++;
      if (in->has_dst)
        defs[in->dst]++;
    }
  *uses_ptr = uses;
  *defs_ptr = defs;
}

// Puts loads into the instructions that can read their last operand from
// memory ({m} in the text): those that nothing else uses, in the same block.
void ir_fold_insn_mem(IrFunc *f) {
  if (!have_vectors)
    return;
  int *uses, *defs;
  bool any = false;
  for (int i = 0; i < f->nblocks && !any; i++)
    for (int k = 0; k < f->blocks[i]->ninsts && !any; k++)
      any = f->blocks[i]->insts[k].op == IR_INSN && f->blocks[i]->insts[k].insn->mem_size;
  if (!any)
    return;
  ir_count_regs(f, &uses, &defs);
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    bool gone = false;
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op != IR_INSN || !in->insn->mem_size || in->insn->kind != INSN_PURE || in->insn_mem || !in->nargs ||
          strpbrk(in->insn->s.text, ";\n"))
        continue;
      IrInst *ld = foldable_load(f, b, k, in->nargs - 1, uses, defs);
      if (!ld && in->nargs == 2 && commutes(in->insn) && (ld = foldable_load(f, b, k, 0, uses, defs)))
        in->args[0] = in->args[1];
      if (!ld)
        continue;
      in->addr = ld->addr;
      in->mem_size = ld->mem_size;
      in->insn_mem = true;
      in->nargs--;
      ld->op = IR_NUM_OPS;      // removed below
      ld->has_dst = false;
      gone = true;
    }
    int n = 0;
    for (int k = 0; gone && k < b->ninsts; k++)
      if (b->insts[k].op != IR_NUM_OPS)
        b->insts[n++] = b->insts[k];
    if (gone)
      b->ninsts = n;
  }
  free(uses);
  free(defs);
}
