// ir_regalloc.c - liveness and linear-scan register allocation (stub; see
// ir.h). This placeholder gives every vreg its own spill slot, which is a
// valid allocation, so emitters can be tested before the real allocator.
#include "ir.h"

void ir_regalloc(IrFunc *f, const IrTarget *t) {
  (void)t;
  for (int v = 0; v < f->nvregs; v++) {
    IrVreg *r = &f->vregs[v];
    r->loc.kind = IRL_SPILL;
    r->loc.slot = ir_new_slot(f, 8, 8, NULL);
  }
}
