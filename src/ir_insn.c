// ir_insn.c - vectors and their instructions (IR_INSN) in the IR. See docs/SIMD.md.
#include "insn.h"
#include "ir.h"

// in, which defines a V128, becomes the instruction for zero.
void ir_vec_zero(IrInst *in) {
  static Insn *zero;
  if (!zero) {
    Node *none = NULL;
    Token *tok = in->tok;
    zero = new_insn(INSN_PURE, target.arch == ARCH_ARM64 ? "movi %0.2d, #0" : "pxor %0, %0",
                    vector_of(ty_int, 4, NULL), &none, tok);
  }
  in->op = IR_INSN;
  in->insn = zero;
}

// Whether the address is a multiple of 16 for sure.
static bool aligned16(IrFunc *f, IrInst *in) {
  if (in->exact)
    return true;
  IrAddr *a = &in->addr;
  if (a->has_index || a->offset % 16)
    return false;
  return a->kind == IRA_SLOT ? f->slots[a->slot].align >= 16
                             : a->kind == IRA_SYM && a->sym->is_definition && MAX(a->sym->align, a->sym->ty->align) >= 16;
}

// Whether w leaves the memory alone that the load ld reads.
static bool keeps_memory(IrInst *w, IrInst *ld) {
  switch (w->op) {
  case IR_CALL: case IR_ASM: case IR_COPY: case IR_ZERO: case IR_PARAM:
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

// Puts loads into the instructions that can read their last operand from
// memory ({m} in the text): those that nothing else uses, in the same block.
void ir_fold_insn_mem(IrFunc *f) {
  if (!have_vectors)
    return;
  int *uses = calloc(f->nvregs + 1, sizeof(int)), *defs = calloc(f->nvregs + 1, sizeof(int));
  bool any = false;
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      any |= in->op == IR_INSN && in->insn->mem_size;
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
  for (int i = 0; any && i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    bool gone = false;
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op != IR_INSN || !in->insn->mem_size || in->insn->kind != INSN_PURE || in->insn_mem || !in->nargs ||
          strpbrk(in->insn->s.text, ";\n"))
        continue;
      IrOperand *o = &in->args[in->nargs - 1];
      bool fp = o->kind == IRO_VREG && irt_is_fp(o->type) && uses[o->vreg] == 1 && defs[o->vreg] == 1 &&
                !(in->insn->tied && in->nargs == 1);
      for (int j = 0; j < in->nargs; j++)
        fp &= irt_is_fp(in->args[j].type);
      if (!fp)
        continue;
      int j = k - 1;
      while (j >= 0 && !(b->insts[j].has_dst && b->insts[j].dst == o->vreg))
        j--;
      IrInst *ld = j < 0 ? NULL : &b->insts[j];
      if (!ld || ld->op != IR_LOAD || ld->is_volatile || ld->mem_size < in->insn->mem_size ||
          (in->insn->mem_aligned && !aligned16(f, ld)))
        continue;
      bool ok = true;
      for (int q = j + 1; q < k && ok; q++) {
        IrInst *w = &b->insts[q];
        ok = keeps_memory(w, ld) && !(w->has_dst && ((ld->addr.kind == IRA_VREG && ld->addr.vreg == w->dst) ||
                                                    (ld->addr.has_index && ld->addr.index == w->dst)));
      }
      if (!ok)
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
