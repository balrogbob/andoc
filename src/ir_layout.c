// ir_layout.c - cold blocks and block layout (see ir.h).
//
// A block is cold when it is rarely run: it is reached from the entry only
// through unlikely edges. An edge is unlikely when
//   - it is the unlikely side of an IR_CBR with a hint (__builtin_expect,
//     carried by ir_build onto the branch), or
//   - it leads to a doomed block while the branch's other side does not. A
//     block is doomed when it ends in IR_UNREACHABLE, IR_TRAP or IR_RESUME (a
//     noreturn call is followed by IR_UNREACHABLE), or every successor is doomed
//     or a landing pad, or
//   - it leads to a landing pad (which is not followed below).
// Hot blocks are those reachable from the entry over the other edges; all
// others are cold. Cython guards every C-API call with unlikely(), so error
// handling and traceback code is cold, as are assertion failures.
//
// Layout: the hot blocks in their current order, then the cold ones in
// theirs. The hot path then falls through from block to block, and a hot
// loop is not interrupted by its error exits. The register allocator also
// weighs references in cold blocks as rarely run (ir_regalloc.c).
//
// Nothing here depends on the old order: loop depths come from natural loops
// (ir_compute_cfg), not from layout positions.
#include "ir.h"

static bool ends_doomed(IrBlock *b) {
  if (b->ninsts == 0)
    return false;
  IrOp op = b->insts[b->ninsts - 1].op;
  return op == IR_UNREACHABLE || op == IR_TRAP || op == IR_RESUME;
}

void ir_mark_cold(IrFunc *f) {
  int nb = f->nblocks;
  ir_compute_cfg(f);

  // Doomed blocks: least fixpoint, so a loop is doomed only through an
  // acyclic path of doomed blocks.
  bool *doomed = calloc(nb, sizeof(bool));
  for (int i = 0; i < nb; i++)
    doomed[i] = ends_doomed(f->blocks[i]);
  for (bool changed = true; changed;) {
    changed = false;
    for (int i = nb - 1; i >= 0; i--) {
      IrBlock *b = f->blocks[i];
      if (doomed[i] || b->nsuccs == 0)
        continue;
      bool all = true;
      for (int k = 0; k < b->nsuccs; k++)
        if (!doomed[b->succs[k]->id] && !b->succs[k]->pad)
          all = false;
      if (all) {
        doomed[i] = true;
        changed = true;
      }
    }
  }

  // Hot: reachable from the entry over edges that are not unlikely.
  bool *hot = calloc(nb, sizeof(bool));
  int *work = malloc(sizeof(int) * nb), nw = 0;
  hot[0] = true;
  work[nw++] = 0;
  while (nw) {
    IrBlock *b = f->blocks[work[--nw]];
    if (b->ninsts == 0)
      continue;
    IrInst *t = &b->insts[b->ninsts - 1];
    int nt = t->op == IR_JMP ? 1 : (t->op == IR_CBR || t->op == IR_BR) ? 2 : 0;
    for (int k = 0; k < nt; k++) {
      IrBlock *s = t->target[k];
      if (!s)
        continue;
      bool unlikely = false;
      if (t->op == IR_CBR) {
        if ((t->hint > 0 && k == 1) || (t->hint < 0 && k == 0))
          unlikely = true;
        IrBlock *o = t->target[1 - k];
        if (doomed[s->id] && o && !doomed[o->id])
          unlikely = true;
      } else if (t->op == IR_JMP && doomed[s->id] && !doomed[b->id]) {
        unlikely = true;   // cannot happen (b would be doomed); kept for clarity
      }
      if (!unlikely && !hot[s->id]) {
        hot[s->id] = true;
        work[nw++] = s->id;
      }
    }
  }

  for (int i = 0; i < nb; i++)
    f->blocks[i]->cold = !hot[i];
  free(doomed);
  free(hot);
  free(work);
}

void ir_layout(IrFunc *f) {
  int nb = f->nblocks;
  if (nb < 2)
    return;
  ir_mark_cold(f);
  IrBlock **order = malloc(sizeof(IrBlock *) * nb);
  int n = 0;
  bool moved = false;
  for (int i = 0; i < nb; i++)
    if (!f->blocks[i]->cold)
      order[n++] = f->blocks[i];
  for (int i = 0; i < nb; i++)
    if (f->blocks[i]->cold) {
      if (n != i)
        moved = true;
      order[n++] = f->blocks[i];
    }
  if (moved) {
    memcpy(f->blocks, order, sizeof(IrBlock *) * nb);
    ir_compute_cfg(f);   // block ids follow the new order
  }
  free(order);
}
