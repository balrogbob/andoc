// test_ir_regalloc.c - checks ir_regalloc on hand-built IR functions.
//
// Each function is built with the ir.c API. After allocation the test
// recomputes liveness on its own (a per-block fixpoint over plain bool sets,
// then a backward walk per block) and checks:
//   - every referenced vreg has a location; registers come from the target
//     list of the vreg's class; spill slots exist;
//   - two vregs live at the same point never share a register or a slot.
//     The walk checks the live-after set plus the result, and the live-before
//     set. An operand that dies at an instruction may share a register with
//     that instruction's result, which the checks allow;
//   - a vreg live after a call (other than the call's own result) is in a
//     callee-saved register or spilled.
//
// Build: cc -std=c11 -g -Wall -Wno-switch -Isrc -o t tests/unit/test_ir_regalloc.c
//        src/util.c src/ir.c src/ir_regalloc.c
// The emitters, ir_build and ir_optimize are not linked; they are stubbed
// below because ir.c's driver refers to them.

#include "ir.h"

bool opt_exe;

// --- Stubs for symbols the ir.c driver refers to ---------------------------

Target target;
int opt_level;
bool opt_dump_ir;
bool opt_fast_math;

IrFunc *ir_build(Obj *fn, const char **why) {
  (void)fn;
  (void)why;
  return NULL;
}

void ir_inline(IrFunc *f, IrLookup lookup, int level) {
  (void)f;
  (void)lookup;
  (void)level;
}
bool ir_never_inlined(IrFunc *f) {
  return false;
}

void ir_inline_once(IrFunc *f, IrLookup lookup, int level) {
  (void)f;
  (void)lookup;
  (void)level;
}
void ir_tail_recursion(IrFunc *f, int level) {
  (void)f;
  (void)level;
}
void ir_optimize_early(IrFunc *f, int level) {
  (void)f;
  (void)level;
}

void ir_optimize(IrFunc *f, int level) {
  (void)f;
  (void)level;
}

bool ir_emit_x86_64(IrFunc *f, ObjFile *out) {
  (void)f;
  (void)out;
  return false;
}

bool ir_emit_arm64(IrFunc *f, ObjFile *out) {
  (void)f;
  (void)out;
  return false;
}

File **get_input_files(void) {
  return NULL;
}

// --- Target: int regs {1,2,3,4} (3,4 callee-saved), fp regs {10,11} ---------

static const int int_regs[] = {1, 2, 3, 4};
static const int fp_regs[] = {10, 11};

static bool test_callee_saved(int reg, bool is_fp) {
  return !is_fp && (reg == 3 || reg == 4);
}

static const IrTarget TARGET = {int_regs, 4, fp_regs, 2, test_callee_saved};

// --- Failure reporting ------------------------------------------------------

static int n_checks, n_failed;
static int n_cases;

#define CHECK(cond, ...)                                  \
  do {                                                    \
    n_checks++;                                           \
    if (!(cond)) {                                        \
      n_failed++;                                         \
      fprintf(stderr, "  %s:%d: ", __FILE__, __LINE__);   \
      fprintf(stderr, __VA_ARGS__);                       \
      fprintf(stderr, "\n");                              \
    }                                                     \
  } while (0)

// --- Building functions -----------------------------------------------------

static IrFunc *new_fn(IrType ret, bool has_ret) {
  IrFunc *f = ir_new_func(NULL);
  f->has_ret = has_ret;
  f->ret_type = ret;
  return f;
}

static int vr(IrFunc *f, IrType t) {
  return ir_new_vreg(f, t, NULL);
}

static IrInst *put(IrBlock *b, IrOp op, IrType t, int dst) {
  IrInst *in = ir_append(b, op);
  in->type = t;
  if (dst >= 0) {
    in->has_dst = true;
    in->dst = dst;
  }
  return in;
}

static void cnst(IrFunc *f, IrBlock *b, int dst, int64_t imm) {
  put(b, IR_CONST, f->vregs[dst].type, dst)->imm = imm;
}

static void fconst(IrFunc *f, IrBlock *b, int dst, double x) {
  put(b, IR_CONST, f->vregs[dst].type, dst)->fimm = x;
}

// dst = a op b (both vregs)
static void bin(IrFunc *f, IrBlock *b, IrOp op, int dst, int a, int c) {
  IrInst *in = put(b, op, f->vregs[dst].type, dst);
  in->a = ir_vreg_op(f, a);
  in->b = ir_vreg_op(f, c);
}

// dst = a op imm (integers)
static void binimm(IrFunc *f, IrBlock *b, IrOp op, int dst, int a, int64_t imm) {
  IrInst *in = put(b, op, f->vregs[dst].type, dst);
  in->a = ir_vreg_op(f, a);
  in->b = ir_imm_op(imm, f->vregs[dst].type);
}

static void unop(IrFunc *f, IrBlock *b, IrOp op, int dst, int a, IrType from) {
  IrInst *in = put(b, op, f->vregs[dst].type, dst);
  in->a = ir_vreg_op(f, a);
  in->from_type = from;
}

static void jmp(IrBlock *b, IrBlock *to) {
  put(b, IR_JMP, IRT_I32, -1)->target[0] = to;
}

// if (a <cond> imm) yes else no, with a an integer vreg
static void cbr_imm(IrFunc *f, IrBlock *b, int a, IrCond c, int64_t imm, IrBlock *yes,
                    IrBlock *no) {
  IrInst *in = put(b, IR_CBR, f->vregs[a].type, -1);
  in->cond = c;
  in->a = ir_vreg_op(f, a);
  in->b = ir_imm_op(imm, f->vregs[a].type);
  in->target[0] = yes;
  in->target[1] = no;
}

static void cbr_vv(IrFunc *f, IrBlock *b, int a, IrCond c, int bv, IrBlock *yes, IrBlock *no) {
  IrInst *in = put(b, IR_CBR, f->vregs[a].type, -1);
  in->cond = c;
  in->a = ir_vreg_op(f, a);
  in->b = ir_vreg_op(f, bv);
  in->target[0] = yes;
  in->target[1] = no;
}

static void ret(IrFunc *f, IrBlock *b, int a) {
  IrInst *in = put(b, IR_RET, f->ret_type, -1);
  if (a >= 0) {
    in->has_a = true;
    in->a = ir_vreg_op(f, a);
  }
}

static Obj fake_callee;

// dst = callee(args...); dst < 0 for a call without a result.
static void call(IrFunc *f, IrBlock *b, int dst, int nargs, const int *args) {
  IrInst *in = put(b, IR_CALL, dst >= 0 ? f->vregs[dst].type : IRT_I32, dst);
  in->callee = &fake_callee;
  in->nargs = nargs;
  in->nfixed = nargs;
  in->args = calloc(nargs ? nargs : 1, sizeof(IrOperand));
  for (int i = 0; i < nargs; i++)
    in->args[i] = ir_vreg_op(f, args[i]);
}

// --- Independent checker ----------------------------------------------------

// Vreg operands read by an instruction, written from the operand fields
// directly (not through ir_inst_uses).
static int manual_uses(IrInst *in, int *out) {
  int n = 0;
  if (in->a.kind == IRO_VREG)
    out[n++] = in->a.vreg;
  if (in->b.kind == IRO_VREG)
    out[n++] = in->b.vreg;
  if ((in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR || in->op == IR_VLOAD ||
       in->op == IR_VSTORE) && in->addr.kind == IRA_VREG)
    out[n++] = in->addr.vreg;
  if (in->op == IR_CALL)
    for (int i = 0; i < in->nargs; i++)
      if (in->args[i].kind == IRO_VREG)
        out[n++] = in->args[i].vreg;
  return n;
}

// The target the checker validates against (set by a case that uses another).
static const IrTarget *chk_target = &TARGET;

static int manual_def(IrInst *in) {
  return in->has_dst ? in->dst : -1;
}

static int block_index(IrFunc *f, IrBlock *b) {
  for (int i = 0; i < f->nblocks; i++)
    if (f->blocks[i] == b)
      return i;
  return -1;
}

static int manual_succs(IrFunc *f, IrBlock *b, int *out) {
  if (b->ninsts == 0)
    return 0;
  IrInst *t = &b->insts[b->ninsts - 1];
  int n = 0;
  if (t->op == IR_JMP || t->op == IR_BR || t->op == IR_CBR) {
    out[n++] = block_index(f, t->target[0]);
    if (t->op != IR_JMP)
      out[n++] = block_index(f, t->target[1]);
  }
  return n;
}

// Pairwise check of one set of simultaneously-live vregs.
static void check_group(IrFunc *f, const int *vs, int n, const char *where) {
  for (int i = 0; i < n; i++)
    for (int j = i + 1; j < n; j++) {
      IrLoc *a = &f->vregs[vs[i]].loc, *c = &f->vregs[vs[j]].loc;
      if (a->kind == IRL_REG && c->kind == IRL_REG)
        CHECK(a->reg != c->reg, "%s: vregs %%%d and %%%d share register %d", where, vs[i],
              vs[j], a->reg);
      if (a->kind == IRL_SPILL && c->kind == IRL_SPILL)
        CHECK(a->slot != c->slot, "%s: vregs %%%d and %%%d share spill slot %d", where, vs[i],
              vs[j], a->slot);
    }
}

static int collect(const bool *set, int nv, int *out) {
  int n = 0;
  for (int v = 0; v < nv; v++)
    if (set[v])
      out[n++] = v;
  return n;
}

static void check_allocation(IrFunc *f, const char *name) {
  int nv = f->nvregs, nb = f->nblocks;
  ir_verify(f, name);
  bool *buse = calloc((size_t)nb * nv + 1, 1), *bdef = calloc((size_t)nb * nv + 1, 1);
  bool *lin = calloc((size_t)nb * nv + 1, 1), *lout = calloc((size_t)nb * nv + 1, 1);
  int *tmp = calloc(nv + 16, sizeof(int));
  bool *cur = calloc(nv + 1, 1);
  int *list = calloc(nv + 1, sizeof(int));
  int *succ = calloc(2, sizeof(int));

#define BU(b, v) buse[(size_t)(b) * nv + (v)]
#define BD(b, v) bdef[(size_t)(b) * nv + (v)]
#define LI(b, v) lin[(size_t)(b) * nv + (v)]
#define LO(b, v) lout[(size_t)(b) * nv + (v)]

  // Referenced vregs must have a location from the target.
  bool *ref = calloc(nv + 1, 1);
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *in = &bl->insts[k];
      int n = manual_uses(in, tmp);
      for (int i = 0; i < n; i++)
        ref[tmp[i]] = true;
      if (manual_def(in) >= 0)
        ref[manual_def(in)] = true;
    }
  }
  for (int v = 0; v < nv; v++) {
    IrLoc *l = &f->vregs[v].loc;
    if (!ref[v]) {
      CHECK(l->kind == IRL_NONE, "%s: unreferenced %%%d has a location", name, v);
      continue;
    }
    CHECK(l->kind != IRL_NONE, "%s: %%%d has no location", name, v);
    if (l->kind == IRL_REG) {
      bool fp = irt_is_fp(f->vregs[v].type);
      const int *pool = fp ? chk_target->fp_regs : chk_target->int_regs;
      int np = fp ? chk_target->n_fp_regs : chk_target->n_int_regs, found = 0;
      for (int i = 0; i < np; i++)
        found |= pool[i] == l->reg;
      CHECK(found, "%s: %%%d (%s) in register %d outside its target list", name, v,
            fp ? "fp" : "int", l->reg);
      CHECK(!(irt_is_vec(f->vregs[v].type) && chk_target->callee_saved &&
              chk_target->callee_saved(l->reg, true)),
            "%s: V128 %%%d in callee-saved register %d", name, v, l->reg);
    } else if (l->kind == IRL_SPILL) {
      CHECK(l->slot >= 0 && l->slot < f->nslots, "%s: %%%d spill slot %d out of range", name, v,
            l->slot);
      if (l->slot >= 0 && l->slot < f->nslots) {
        // A slot holds the value: at least its size, aligned for it.
        int64_t need = irt_size(f->vregs[v].type);
        IrSlot *sl = &f->slots[l->slot];
        CHECK(sl->size >= need && sl->align >= need,
              "%s: %%%d (%s, %lld bytes) in slot %d of %lld bytes, align %d", name, v,
              irt_is_vec(f->vregs[v].type) ? "V128" : "scalar", (long long)need, l->slot,
              (long long)sl->size, sl->align);
      }
    }
  }

  // Liveness, recomputed with plain sets.
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    for (int k = 0; k < bl->ninsts; k++) {
      IrInst *in = &bl->insts[k];
      int n = manual_uses(in, tmp);
      for (int i = 0; i < n; i++)
        if (!BD(b, tmp[i]))
          BU(b, tmp[i]) = true;
      if (manual_def(in) >= 0)
        BD(b, manual_def(in)) = true;
    }
  }
  for (bool changed = true; changed;) {
    changed = false;
    for (int b = nb - 1; b >= 0; b--) {
      int ns = manual_succs(f, f->blocks[b], succ);
      for (int v = 0; v < nv; v++) {
        bool o = false;
        for (int s = 0; s < ns; s++)
          o |= LI(succ[s], v);
        bool in = BU(b, v) || (o && !BD(b, v));
        if (o != LO(b, v) || in != LI(b, v))
          changed = true;
        LO(b, v) = o;
        LI(b, v) = in;
      }
    }
  }

  // Backward walk per block: live-after of each instruction, then live-before.
  for (int b = 0; b < nb; b++) {
    IrBlock *bl = f->blocks[b];
    for (int v = 0; v < nv; v++)
      cur[v] = LO(b, v);
    for (int k = bl->ninsts - 1; k >= 0; k--) {
      IrInst *in = &bl->insts[k];
      int d = manual_def(in);
      char where[96];
      snprintf(where, sizeof where, "%s: b%d insn %d", name, b, k);

      // Live after, plus the result (both written at this point).
      bool *after = calloc(nv + 1, 1);
      for (int v = 0; v < nv; v++)
        after[v] = cur[v];
      if (d >= 0)
        after[d] = true;
      int n = collect(after, nv, list);
      check_group(f, list, n, where);
      free(after);

      // Calls: values live after the call (other than its result) cross it.
      if (in->op == IR_CALL)
        for (int v = 0; v < nv; v++) {
          if (!cur[v] || v == d)
            continue;
          IrLoc *l = &f->vregs[v].loc;
          if (l->kind == IRL_REG) {
            CHECK(!irt_is_vec(f->vregs[v].type),
                  "%s: V128 %%%d crosses a call in register %d", where, v, l->reg);
            CHECK(chk_target->callee_saved &&
                      chk_target->callee_saved(l->reg, irt_is_fp(f->vregs[v].type)),
                  "%s: %%%d crosses a call in caller-saved register %d", where, v, l->reg);
          }
        }

      // Live before: (live after - result) + operands.
      if (d >= 0)
        cur[d] = false;
      int nu = manual_uses(in, tmp);
      for (int i = 0; i < nu; i++)
        cur[tmp[i]] = true;
      n = collect(cur, nv, list);
      check_group(f, list, n, where);
    }
  }
  n_cases++;
#undef BU
#undef BD
#undef LI
#undef LO
}

// Counts spilled vregs.
static int count_spills(IrFunc *f) {
  int n = 0;
  for (int v = 0; v < f->nvregs; v++)
    n += f->vregs[v].loc.kind == IRL_SPILL;
  return n;
}

// Runs the allocator, checks the result, and returns the spill count.
static int allocate_and_check(IrFunc *f, const char *name) {
  ir_regalloc(f, &TARGET);
  check_allocation(f, name);
  return count_spills(f);
}

// --- Cases --------------------------------------------------------------------

// Leaf functions (no calls): an interval that does not cross a call takes a
// caller-saved register while one is free, whatever order the target lists
// its registers in. REVERSED lists the callee-saved ones first.
static const int rev_int_regs[] = {3, 4, 1, 2};
static const IrTarget REVERSED = {rev_int_regs, 4, fp_regs, 2, test_callee_saved};

static int count_callee_saved(IrFunc *f, const IrTarget *t) {
  int n = 0;
  for (int v = 0; v < f->nvregs; v++)
    if (f->vregs[v].loc.kind == IRL_REG && t->callee_saved(f->vregs[v].loc.reg, false))
      n++;
  return n;
}

static void case_leaf_prefers_caller_saved(void) {
  const IrTarget *targets[2] = {&TARGET, &REVERSED};
  const char *names[2] = {"leaf(list order 1,2,3,4)", "leaf(list order 3,4,1,2)"};
  for (int ti = 0; ti < 2; ti++) {
    // Two values live together: both must get caller-saved registers.
    IrFunc *f = new_fn(IRT_I32, true);
    int a = vr(f, IRT_I32), b = vr(f, IRT_I32), c = vr(f, IRT_I32);
    IrBlock *blk = ir_new_block(f);
    cnst(f, blk, a, 3);
    cnst(f, blk, b, 4);
    bin(f, blk, IR_ADD, c, a, b);
    ret(f, blk, c);
    ir_regalloc(f, targets[ti]);
    check_allocation(f, names[ti]);
    CHECK(count_callee_saved(f, targets[ti]) == 0,
          "%s: a value that crosses no call got a callee-saved register", names[ti]);

    // Three values live together: two caller-saved, one callee-saved.
    f = new_fn(IRT_I32, true);
    a = vr(f, IRT_I32);
    b = vr(f, IRT_I32);
    c = vr(f, IRT_I32);
    int t = vr(f, IRT_I32);
    blk = ir_new_block(f);
    cnst(f, blk, a, 1);
    cnst(f, blk, b, 2);
    cnst(f, blk, c, 3);
    bin(f, blk, IR_ADD, t, a, b);
    bin(f, blk, IR_ADD, t, t, c);
    ret(f, blk, t);
    ir_regalloc(f, targets[ti]);
    check_allocation(f, names[ti]);
    CHECK(count_callee_saved(f, targets[ti]) == 1,
          "%s: %d callee-saved registers for 3 leaf values, expected 1 (only when no caller-saved is free)",
          names[ti], count_callee_saved(f, targets[ti]));
    CHECK(count_spills(f) == 0, "%s: spills with 4 registers", names[ti]);
  }
}

static void case_straight_line(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int v0 = vr(f, IRT_I32), v1 = vr(f, IRT_I32), v2 = vr(f, IRT_I32), v3 = vr(f, IRT_I32);
  int dead = vr(f, IRT_I32);  // defined, never used: still gets a register
  vr(f, IRT_I32);             // never referenced: no location
  IrBlock *b = ir_new_block(f);
  cnst(f, b, v0, 1);
  cnst(f, b, v1, 2);
  bin(f, b, IR_ADD, v2, v0, v1);
  bin(f, b, IR_MUL, v3, v2, v2);
  cnst(f, b, dead, 7);
  ret(f, b, v3);
  int spills = allocate_and_check(f, "straight_line");
  CHECK(spills == 0, "straight_line: %d spills with 4 registers", spills);
  CHECK(f->vregs[dead].loc.kind == IRL_REG, "straight_line: dead def has no register");
  CHECK(f->vregs[5].loc.kind == IRL_NONE, "straight_line: unreferenced vreg has a location");
}

static void case_loop(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int i = vr(f, IRT_I32), acc = vr(f, IRT_I32), n = vr(f, IRT_I32);
  IrBlock *entry = ir_new_block(f), *head = ir_new_block(f), *body = ir_new_block(f),
          *exit = ir_new_block(f);
  cnst(f, entry, i, 0);
  cnst(f, entry, acc, 0);
  cnst(f, entry, n, 10);
  jmp(entry, head);
  cbr_vv(f, head, i, IRC_SLT, n, body, exit);
  bin(f, body, IR_ADD, acc, acc, i);
  binimm(f, body, IR_ADD, i, i, 1);
  jmp(body, head);
  ret(f, exit, acc);
  ir_compute_cfg(f);
  CHECK(body->loop_depth == 1 && head->loop_depth == 1, "loop: loop depth not estimated");
  int spills = allocate_and_check(f, "loop");
  CHECK(spills == 0, "loop: %d spills with 4 registers", spills);
  CHECK(f->vregs[i].loc.reg != f->vregs[acc].loc.reg && f->vregs[i].loc.reg != f->vregs[n].loc.reg,
        "loop: live loop values share a register");
}

static void case_diamond(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int x = vr(f, IRT_I32), y = vr(f, IRT_I32), z = vr(f, IRT_I32), w = vr(f, IRT_I32);
  IrBlock *entry = ir_new_block(f), *then_b = ir_new_block(f), *else_b = ir_new_block(f),
          *join = ir_new_block(f);
  cnst(f, entry, x, 5);
  cnst(f, entry, w, 9);  // live across both arms
  cbr_imm(f, entry, x, IRC_SLT, 3, then_b, else_b);
  binimm(f, then_b, IR_ADD, y, x, 1);
  jmp(then_b, join);
  binimm(f, else_b, IR_SUB, y, x, 1);
  jmp(else_b, join);
  bin(f, join, IR_ADD, z, y, x);
  bin(f, join, IR_ADD, z, z, w);
  ret(f, join, z);
  int spills = allocate_and_check(f, "diamond");
  CHECK(spills == 0, "diamond: %d spills with 4 registers", spills);
}

// Three integer values live across a call and two fp values; only two
// callee-saved integer registers exist and fp has none.
static void case_calls(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int a = vr(f, IRT_I32), b1 = vr(f, IRT_I32), c = vr(f, IRT_I32), d = vr(f, IRT_I32),
      e = vr(f, IRT_I32), p = vr(f, IRT_I32), q = vr(f, IRT_I32), r = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, a, 1);
  cnst(f, blk, b1, 2);
  cnst(f, blk, c, 3);
  cnst(f, blk, p, 4);
  cnst(f, blk, q, 5);
  cnst(f, blk, r, 6);
  int args[1] = {a};
  call(f, blk, d, 1, args);  // a is only an argument: it dies here
  bin(f, blk, IR_ADD, e, b1, c);
  bin(f, blk, IR_ADD, e, e, p);
  bin(f, blk, IR_ADD, e, e, q);
  bin(f, blk, IR_ADD, e, e, r);
  bin(f, blk, IR_ADD, e, e, d);  // d is only the result of the call
  ret(f, blk, e);
  int spills = allocate_and_check(f, "calls");
  CHECK(spills >= 3, "calls: %d spills, expected at least 3 (5 values cross the call)", spills);
}

// fp values live across a call have no callee-saved fp register here.
static void case_fp_across_call(void) {
  IrFunc *f = new_fn(IRT_F64, true);
  int x = vr(f, IRT_F64), y = vr(f, IRT_F64), z = vr(f, IRT_F64), k = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  fconst(f, blk, x, 1.5);
  fconst(f, blk, y, 2.5);
  cnst(f, blk, k, 1);
  call(f, blk, -1, 1, (int[]){k});
  bin(f, blk, IR_FADD, z, x, y);
  ret(f, blk, z);
  int spills = allocate_and_check(f, "fp_across_call");
  CHECK(f->vregs[x].loc.kind == IRL_SPILL && f->vregs[y].loc.kind == IRL_SPILL,
        "fp_across_call: fp values crossing a call were not spilled");
  CHECK(spills >= 2, "fp_across_call: %d spills", spills);
}

// Eight integer values are live at once with four registers.
static void case_pressure(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  enum { K = 8 };
  int v[K];
  IrBlock *blk = ir_new_block(f);
  for (int i = 0; i < K; i++) {
    v[i] = vr(f, IRT_I32);
    cnst(f, blk, v[i], i + 1);
  }
  int s = vr(f, IRT_I32);
  bin(f, blk, IR_ADD, s, v[0], v[1]);
  for (int i = 2; i < K; i++)
    bin(f, blk, IR_ADD, s, s, v[i]);
  ret(f, blk, s);
  int spills = allocate_and_check(f, "pressure");
  CHECK(spills >= 4, "pressure: %d spills with 4 registers and 8 live values", spills);
}

// Loop with int and fp accumulators: the fp pool has two registers and three
// fp values are live around the loop.
static void case_mixed_loop(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int i = vr(f, IRT_I32), n = vr(f, IRT_I32);
  int fa = vr(f, IRT_F64), fb = vr(f, IRT_F64), fc = vr(f, IRT_F64);
  int ia[5];
  for (int k = 0; k < 5; k++)
    ia[k] = vr(f, IRT_I32);
  IrBlock *entry = ir_new_block(f), *head = ir_new_block(f), *body = ir_new_block(f),
          *exit = ir_new_block(f);
  cnst(f, entry, i, 0);
  cnst(f, entry, n, 4);
  fconst(f, entry, fa, 1.0);
  fconst(f, entry, fb, 2.0);
  fconst(f, entry, fc, 3.0);
  for (int k = 0; k < 5; k++)
    cnst(f, entry, ia[k], k);
  jmp(entry, head);
  cbr_vv(f, head, i, IRC_SLT, n, body, exit);
  bin(f, body, IR_FADD, fa, fa, fb);
  bin(f, body, IR_FADD, fb, fb, fc);
  bin(f, body, IR_FADD, fc, fc, fa);
  for (int k = 0; k < 5; k++)
    bin(f, body, IR_ADD, ia[k], ia[k], i);
  binimm(f, body, IR_ADD, i, i, 1);
  jmp(body, head);
  unop(f, exit, IR_FTOSI, ia[0], fa, IRT_F64);
  bin(f, exit, IR_ADD, ia[0], ia[0], ia[1]);
  ret(f, exit, ia[0]);
  int spills = allocate_and_check(f, "mixed_loop");
  CHECK(spills >= 1, "mixed_loop: %d spills, expected at least 1 (3 fp values, 2 fp regs)",
        spills);
}

// A long chain of blocks with 80 values live across all of them: more than
// one 64-bit bitset word, many spills, and shared spill slots.
static void case_wide(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  enum { K = 80, NB = 20 };
  int c[K];
  for (int j = 0; j < K; j++)
    c[j] = vr(f, IRT_I32);
  IrBlock *prev = ir_new_block(f);
  for (int j = 0; j < K; j++)
    cnst(f, prev, c[j], j);
  for (int bi = 0; bi < NB; bi++) {
    IrBlock *nb = ir_new_block(f);
    jmp(prev, nb);
    for (int j = 0; j < K; j++)
      bin(f, nb, IR_ADD, c[j], c[j], c[(j + 1) % K]);
    prev = nb;
  }
  ret(f, prev, c[0]);
  int spills = allocate_and_check(f, "wide");
  CHECK(spills >= K - 4, "wide: %d spills for %d live values", spills, K);
  CHECK(f->nslots > 0, "wide: no spill slots created");
}

// A single value that crosses a call, with registers free: it must get a
// callee-saved register, not a spill, under either register order.
static void case_crossing_callee_saved(void) {
  const IrTarget *targets[2] = {&TARGET, &REVERSED};
  const char *names[2] = {"crossing(list order 1,2,3,4)", "crossing(list order 3,4,1,2)"};
  for (int ti = 0; ti < 2; ti++) {
    IrFunc *f = new_fn(IRT_I32, true);
    int x = vr(f, IRT_I32), y = vr(f, IRT_I32), z = vr(f, IRT_I32);
    IrBlock *blk = ir_new_block(f);
    cnst(f, blk, x, 5);
    call(f, blk, y, 0, NULL);
    bin(f, blk, IR_ADD, z, x, y);
    ret(f, blk, z);
    ir_regalloc(f, targets[ti]);
    check_allocation(f, names[ti]);
    CHECK(f->vregs[x].loc.kind == IRL_REG && test_callee_saved(f->vregs[x].loc.reg, false),
          "%s: value across a call is not in a callee-saved register", names[ti]);
  }
}

// --- Lifetime holes, hints, loops and spill choice ------------------------------

// Two locals whose hulls overlap but whose live ranges do not: a is live in
// its two ranges, b in its two, and the gaps are disjoint. With holes they
// share a register.
static void case_holes_share(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int a = vr(f, IRT_I32), b = vr(f, IRT_I32), d1 = vr(f, IRT_I32), d2 = vr(f, IRT_I32),
      d3 = vr(f, IRT_I32), d4 = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, a, 1);
  binimm(f, blk, IR_ADD, d1, a, 1);  // a's first range ends here
  cnst(f, blk, b, 2);
  binimm(f, blk, IR_ADD, d2, b, 1);  // b's first range ends here
  cnst(f, blk, a, 3);                // a's second range (a's hull covers b's)
  binimm(f, blk, IR_ADD, d3, a, 1);
  cnst(f, blk, b, 4);
  binimm(f, blk, IR_ADD, d4, b, 1);
  ret(f, blk, d4);
  int spills = allocate_and_check(f, "holes_share");
  CHECK(spills == 0, "holes_share: %d spills; interleaved locals with holes should share", spills);
  CHECK(f->vregs[a].loc.kind == IRL_REG && f->vregs[b].loc.kind == IRL_REG &&
            f->vregs[a].loc.reg == f->vregs[b].loc.reg,
        "holes_share: interleaved locals a and b did not share a register");
}

// Five values are never live at once, but the hull of m (live at the start
// and at the end, dead in the middle) covers four values live in the middle.
// Hulls need five registers; ranges need four.
static void case_holes_pressure(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int m = vr(f, IRT_I32), u = vr(f, IRT_I32), x1 = vr(f, IRT_I32), x2 = vr(f, IRT_I32),
      x3 = vr(f, IRT_I32), s = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, m, 1);
  binimm(f, blk, IR_ADD, u, m, 1);  // m dies here; u lives to the end
  cnst(f, blk, x1, 2);
  cnst(f, blk, x2, 3);
  cnst(f, blk, x3, 4);
  bin(f, blk, IR_ADD, s, x1, x2);
  bin(f, blk, IR_ADD, s, s, x3);
  bin(f, blk, IR_ADD, s, s, u);
  cnst(f, blk, m, 5);  // m is live again only from here on
  bin(f, blk, IR_ADD, s, s, m);
  ret(f, blk, s);
  int spills = allocate_and_check(f, "holes_pressure");
  CHECK(spills == 0, "holes_pressure: %d spills, the value dead in the middle should not block", spills);
}

// dst = op(src, x) where src dies at the instruction: dst takes src's
// register even when a free register comes earlier in the pool. z dies first
// (so reg of z is free and first in pool order), then a's register is the
// only sensible choice for d.
static void case_coalesce_two_address(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int z = vr(f, IRT_I32), a = vr(f, IRT_I32), q = vr(f, IRT_I32), d = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, z, 1);
  cnst(f, blk, a, 2);
  binimm(f, blk, IR_ADD, q, z, 1);  // z dies; q takes the first free register
  bin(f, blk, IR_ADD, d, a, q);     // a dies here: d should take a's register
  ret(f, blk, d);
  int spills = allocate_and_check(f, "coalesce_two_address");
  CHECK(spills == 0, "coalesce_two_address: %d spills", spills);
  CHECK(f->vregs[d].loc.kind == IRL_REG && f->vregs[a].loc.kind == IRL_REG &&
            f->vregs[d].loc.reg == f->vregs[a].loc.reg,
        "coalesce_two_address: d did not take the register of its dying operand a");
}

// dst = mov src, src dies: dst shares src's register.
static void case_coalesce_move(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int z = vr(f, IRT_I32), a = vr(f, IRT_I32), t = vr(f, IRT_I32), w = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, z, 1);
  cnst(f, blk, a, 2);
  binimm(f, blk, IR_ADD, w, z, 1);  // z dies; keeps reg of z busy only until here
  put(blk, IR_MOV, IRT_I32, t)->a = ir_vreg_op(f, a);  // a dies here
  bin(f, blk, IR_ADD, w, w, t);
  ret(f, blk, w);
  int spills = allocate_and_check(f, "coalesce_move");
  CHECK(spills == 0, "coalesce_move: %d spills", spills);
  CHECK(f->vregs[t].loc.kind == IRL_REG && f->vregs[a].loc.kind == IRL_REG &&
            f->vregs[t].loc.reg == f->vregs[a].loc.reg,
        "coalesce_move: t = mov a did not share a register with a");
}

// acc is live around the back edge, so it is live in the whole loop; t is
// defined and used inside the loop and must not share its register.
static void case_loop_carried(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int i = vr(f, IRT_I32), acc = vr(f, IRT_I32), n = vr(f, IRT_I32), t = vr(f, IRT_I32);
  IrBlock *entry = ir_new_block(f), *head = ir_new_block(f), *body = ir_new_block(f),
          *exit = ir_new_block(f);
  cnst(f, entry, i, 0);
  cnst(f, entry, acc, 0);
  cnst(f, entry, n, 8);
  jmp(entry, head);
  cbr_vv(f, head, i, IRC_SLT, n, body, exit);
  binimm(f, body, IR_MUL, t, i, 3);
  bin(f, body, IR_ADD, acc, acc, t);
  binimm(f, body, IR_ADD, i, i, 1);
  jmp(body, head);
  ret(f, exit, acc);
  ir_compute_cfg(f);
  int spills = allocate_and_check(f, "loop_carried");
  CHECK(spills == 0, "loop_carried: %d spills", spills);
  CHECK(f->vregs[t].loc.reg != f->vregs[acc].loc.reg && f->vregs[t].loc.reg != f->vregs[i].loc.reg,
        "loop_carried: a value defined in the loop shares a register with a loop-carried value");
}

// v is live into a call only in a hole: it is redefined after the call and
// not used across it, so it does not cross and may use a caller-saved
// register. k is live across the call and must be callee-saved.
static void case_crossing_with_holes(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int v = vr(f, IRT_I32), w = vr(f, IRT_I32), r = vr(f, IRT_I32), k = vr(f, IRT_I32),
      y = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, v, 1);
  binimm(f, blk, IR_ADD, w, v, 1);  // v's first range ends before the call
  cnst(f, blk, k, 7);
  call(f, blk, r, 0, NULL);
  cnst(f, blk, v, 2);  // v's second range starts after the call
  bin(f, blk, IR_ADD, y, v, r);
  bin(f, blk, IR_ADD, y, y, k);
  bin(f, blk, IR_ADD, y, y, w);
  ret(f, blk, y);
  int spills = allocate_and_check(f, "crossing_with_holes");
  CHECK(spills == 0, "crossing_with_holes: %d spills", spills);
  CHECK(f->vregs[v].loc.kind == IRL_REG && !test_callee_saved(f->vregs[v].loc.reg, false),
        "crossing_with_holes: v does not cross the call but got a callee-saved register");
  CHECK(f->vregs[k].loc.kind == IRL_REG && test_callee_saved(f->vregs[k].loc.reg, false),
        "crossing_with_holes: k crosses the call but is not in a callee-saved register");
}

// The call is the first instruction of a block laid out before the block
// that defines x, so x's first position is the call's own position. x
// crosses the call and must be callee-saved (an earlier version missed this).
static void case_live_in_at_call_block(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int x = vr(f, IRT_I32), r = vr(f, IRT_I32), y = vr(f, IRT_I32);
  IrBlock *entry = ir_new_block(f), *cb = ir_new_block(f), *def_b = ir_new_block(f);
  jmp(entry, def_b);
  call(f, cb, r, 0, NULL);
  bin(f, cb, IR_ADD, y, x, r);
  ret(f, cb, y);
  cnst(f, def_b, x, 5);
  jmp(def_b, cb);
  int spills = allocate_and_check(f, "live_in_at_call_block");
  (void)spills;
  CHECK(f->vregs[x].loc.kind == IRL_REG && test_callee_saved(f->vregs[x].loc.reg, false),
        "live_in_at_call_block: x crosses the call but is not in a callee-saved register");
}

// Seven values live in the loop, four registers. cc is used only after the
// loop (weight 2), so it is spilled before the values used in the loop.
static void case_spill_unused_in_loop(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int h1 = vr(f, IRT_I32), h2 = vr(f, IRT_I32), h3 = vr(f, IRT_I32), cc = vr(f, IRT_I32),
      i = vr(f, IRT_I32), n = vr(f, IRT_I32), acc = vr(f, IRT_I32);
  IrBlock *entry = ir_new_block(f), *head = ir_new_block(f), *body = ir_new_block(f),
          *exit = ir_new_block(f);
  cnst(f, entry, h1, 1);
  cnst(f, entry, h2, 2);
  cnst(f, entry, h3, 3);
  cnst(f, entry, cc, 4);
  cnst(f, entry, i, 0);
  cnst(f, entry, n, 10);
  cnst(f, entry, acc, 0);
  jmp(entry, head);
  cbr_vv(f, head, i, IRC_SLT, n, body, exit);
  bin(f, body, IR_ADD, acc, acc, h1);
  bin(f, body, IR_ADD, acc, acc, h2);
  bin(f, body, IR_ADD, acc, acc, h3);
  binimm(f, body, IR_ADD, i, i, 1);
  jmp(body, head);
  bin(f, exit, IR_ADD, acc, acc, cc);
  ret(f, exit, acc);
  ir_compute_cfg(f);
  int spills = allocate_and_check(f, "spill_unused_in_loop");
  CHECK(spills >= 3, "spill_unused_in_loop: %d spills, expected at least 3", spills);
  CHECK(f->vregs[cc].loc.kind == IRL_SPILL,
        "spill_unused_in_loop: a value used only after the loop was not spilled first");
  CHECK(f->vregs[i].loc.kind == IRL_REG && f->vregs[acc].loc.kind == IRL_REG,
        "spill_unused_in_loop: the loop counter or accumulator was spilled");
}

// An aggregate-returning call writes its result through operand b after
// the call returns (ir.h, IR_CALL), so b is live across the call even when
// nothing reads it afterwards. It must not get a caller-saved register.
static Type aggr_type_stub;

static void case_aggr_call_operand(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int p = vr(f, IRT_I64), y = vr(f, IRT_I32), k = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, p, 0x1000);  // p is the result address; no reads after the call
  cnst(f, blk, k, 3);
  IrInst *in = put(blk, IR_CALL, IRT_I32, -1);  // aggregate calls have no dst
  in->callee = &fake_callee;
  in->aggr = &aggr_type_stub;
  in->nargs = 0;
  in->nfixed = 0;
  in->args = calloc(1, sizeof(IrOperand));
  in->b = ir_vreg_op(f, p);
  binimm(f, blk, IR_ADD, y, k, 1);  // k is live across the call too
  ret(f, blk, y);
  ir_regalloc(f, &TARGET);
  check_allocation(f, "aggr_call_operand");
  CHECK(f->vregs[p].loc.kind == IRL_REG && test_callee_saved(f->vregs[p].loc.reg, false),
        "aggr_call_operand: the result address b is live across the call but is not callee-saved");
}

// --- 128-bit vectors (IRT_V128) ------------------------------------------------

// A target whose fp pool starts with a callee-saved register (20). V128 values
// must never be given it; scalar fp values may.
static const int fp_regs_cs[] = {20, 10, 11};
static bool test_callee_saved_fp(int reg, bool is_fp) {
  return is_fp ? reg == 20 : (reg == 3 || reg == 4);
}
static const IrTarget FPCS_TARGET = {int_regs, 4, fp_regs_cs, 3, test_callee_saved_fp};

// Allocates f with target t, checks it against t, and returns the spill count.
static int allocate_with(IrFunc *f, const IrTarget *t, const char *name) {
  ir_regalloc(f, t);
  chk_target = t;
  check_allocation(f, name);
  chk_target = &TARGET;
  return count_spills(f);
}

static void vload(IrFunc *f, IrBlock *b, int dst, int p) {
  (void)f;
  IrInst *in = put(b, IR_VLOAD, IRT_V128, dst);
  in->lane = IRT_I32;
  in->addr.kind = IRA_VREG;
  in->addr.vreg = p;
}

static void vstore(IrFunc *f, IrBlock *b, int p, int a) {
  IrInst *in = put(b, IR_VSTORE, IRT_V128, -1);
  in->lane = IRT_I32;
  in->a = ir_vreg_op(f, a);
  in->addr.kind = IRA_VREG;
  in->addr.vreg = p;
}

// dst = a <vop> c, lane-wise (I32 lanes)
static void vbin(IrFunc *f, IrBlock *b, IrOp vop, int dst, int a, int c) {
  IrInst *in = put(b, IR_VBIN, IRT_V128, dst);
  in->vop = vop;
  in->lane = IRT_I32;
  in->a = ir_vreg_op(f, a);
  in->b = ir_vreg_op(f, c);
}

// V128 vregs get fp registers, and their loads, adds and stores check out.
static void case_v128_fp_regs(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int p = vr(f, IRT_I64), x = vr(f, IRT_V128), y = vr(f, IRT_V128), z = vr(f, IRT_V128);
  int r = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, p, 0);
  vload(f, blk, x, p);
  vload(f, blk, y, p);
  vbin(f, blk, IR_ADD, z, x, y);
  vstore(f, blk, p, z);
  cnst(f, blk, r, 0);
  ret(f, blk, r);
  int spills = allocate_and_check(f, "v128_fp_regs");
  CHECK(spills == 0, "v128_fp_regs: %d spills with two fp registers", spills);
  int vs[3] = {x, y, z};
  for (int i = 0; i < 3; i++)
    CHECK(f->vregs[vs[i]].loc.kind == IRL_REG &&
              (f->vregs[vs[i]].loc.reg == 10 || f->vregs[vs[i]].loc.reg == 11),
          "v128_fp_regs: V128 %%%d not in an fp register", vs[i]);
}

// Three V128 values live together with two fp registers: one is spilled, and
// the spill slot is 16 bytes, aligned 16.
static void case_v128_spill_slots(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int p = vr(f, IRT_I64), x = vr(f, IRT_V128), y = vr(f, IRT_V128), z = vr(f, IRT_V128);
  int w = vr(f, IRT_V128), w2 = vr(f, IRT_V128), r = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, p, 0);
  vload(f, blk, x, p);
  vload(f, blk, y, p);
  vload(f, blk, z, p);
  vbin(f, blk, IR_ADD, w, x, y);
  vbin(f, blk, IR_ADD, w2, w, z);
  vstore(f, blk, p, w2);
  cnst(f, blk, r, 0);
  ret(f, blk, r);
  int spills = allocate_and_check(f, "v128_spill_slots");
  CHECK(spills >= 1, "v128_spill_slots: no spill with three V128 live and two fp registers");
  for (int v = 0; v < f->nvregs; v++)
    if (f->vregs[v].loc.kind == IRL_SPILL && irt_is_vec(f->vregs[v].type)) {
      IrSlot *sl = &f->slots[f->vregs[v].loc.slot];
      CHECK(sl->size == 16 && sl->align == 16,
            "v128_spill_slots: V128 %%%d in a slot of %lld bytes, align %d", v,
            (long long)sl->size, sl->align);
    }
}

// A scalar F64 spilled first (it crosses a call) takes an 8-byte slot. A V128
// spilled later, with disjoint range, must not share that 8-byte slot.
static void case_v128_slot_separation(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int p = vr(f, IRT_I64), xf = vr(f, IRT_F64), xr = vr(f, IRT_F64), k = vr(f, IRT_I32);
  int a = vr(f, IRT_V128), b = vr(f, IRT_V128), c = vr(f, IRT_V128);
  int w = vr(f, IRT_V128), w2 = vr(f, IRT_V128), r = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, p, 0);
  fconst(f, blk, xf, 1.5);
  cnst(f, blk, k, 1);
  call(f, blk, -1, 1, (int[]){k});
  bin(f, blk, IR_FADD, xr, xf, xf);  // xf dies here, after the call
  vload(f, blk, a, p);
  vload(f, blk, b, p);
  vload(f, blk, c, p);
  vbin(f, blk, IR_ADD, w, a, b);
  vbin(f, blk, IR_ADD, w2, w, c);
  vstore(f, blk, p, w2);
  cnst(f, blk, r, 0);
  ret(f, blk, r);
  allocate_and_check(f, "v128_slot_separation");
  CHECK(f->vregs[xf].loc.kind == IRL_SPILL, "v128_slot_separation: xf not spilled");
  int xslot = f->vregs[xf].loc.slot;
  CHECK(f->slots[xslot].size == 8, "v128_slot_separation: scalar slot is %lld bytes",
        (long long)f->slots[xslot].size);
  int nv128 = 0;
  for (int v = 0; v < f->nvregs; v++)
    if (f->vregs[v].loc.kind == IRL_SPILL && irt_is_vec(f->vregs[v].type)) {
      nv128++;
      CHECK(f->vregs[v].loc.slot != xslot,
            "v128_slot_separation: V128 %%%d shares the 8-byte slot of xf", v);
    }
  CHECK(nv128 >= 1, "v128_slot_separation: no V128 spilled with three live and two fp regs");
}

// A V128 live across a call is spilled, under both targets. A V128 that is
// not live across a call gets an fp register.
static void case_v128_across_call(void) {
  const IrTarget *targets[2] = {&TARGET, &FPCS_TARGET};
  const char *names[2] = {"v128_across_call", "v128_across_call(fp callee-saved)"};
  for (int ti = 0; ti < 2; ti++) {
    IrFunc *f = new_fn(IRT_I32, true);
    int p = vr(f, IRT_I64), x = vr(f, IRT_V128), y = vr(f, IRT_V128), k = vr(f, IRT_I32);
    int r = vr(f, IRT_I32);
    IrBlock *blk = ir_new_block(f);
    cnst(f, blk, p, 0);
    vload(f, blk, y, p);
    vstore(f, blk, p, y);  // y dies before the call
    vload(f, blk, x, p);
    cnst(f, blk, k, 1);
    call(f, blk, -1, 1, (int[]){k});
    vstore(f, blk, p, x);  // x is live across the call
    cnst(f, blk, r, 0);
    ret(f, blk, r);
    int spills = allocate_with(f, targets[ti], names[ti]);
    CHECK(f->vregs[x].loc.kind == IRL_SPILL, "%s: V128 across a call not spilled", names[ti]);
    CHECK(spills >= 1, "%s: %d spills", names[ti], spills);
    if (f->vregs[x].loc.kind == IRL_SPILL)
      CHECK(f->slots[f->vregs[x].loc.slot].size == 16,
            "%s: V128 across a call in a slot of %lld bytes", names[ti],
            (long long)f->slots[f->vregs[x].loc.slot].size);
    CHECK(f->vregs[y].loc.kind == IRL_REG, "%s: V128 not live across a call got no register",
          names[ti]);
  }
}

// With a callee-saved fp register in the pool, three V128 values live together
// get only the two caller-saved registers, so one spills. Three scalar F64
// values live together use the callee-saved one.
static void case_v128_never_callee_saved(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int p = vr(f, IRT_I64), x = vr(f, IRT_V128), y = vr(f, IRT_V128), z = vr(f, IRT_V128);
  int w = vr(f, IRT_V128), w2 = vr(f, IRT_V128), r = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, p, 0);
  vload(f, blk, x, p);
  vload(f, blk, y, p);
  vload(f, blk, z, p);
  vbin(f, blk, IR_ADD, w, x, y);
  vbin(f, blk, IR_ADD, w2, w, z);
  vstore(f, blk, p, w2);
  cnst(f, blk, r, 0);
  ret(f, blk, r);
  int spills = allocate_with(f, &FPCS_TARGET, "v128_never_callee_saved");
  CHECK(spills == 1, "v128_never_callee_saved: %d spills, expected 1", spills);
  for (int v = 0; v < f->nvregs; v++)
    CHECK(!(irt_is_vec(f->vregs[v].type) && f->vregs[v].loc.kind == IRL_REG &&
            f->vregs[v].loc.reg == 20),
          "v128_never_callee_saved: V128 %%%d in callee-saved register 20", v);

  // Control: scalars do use the callee-saved fp register when the rest are busy.
  f = new_fn(IRT_F64, true);
  int x2 = vr(f, IRT_F64), y2 = vr(f, IRT_F64), z2 = vr(f, IRT_F64);
  int s1 = vr(f, IRT_F64), s2 = vr(f, IRT_F64);
  blk = ir_new_block(f);
  fconst(f, blk, x2, 1.0);
  fconst(f, blk, y2, 2.0);
  fconst(f, blk, z2, 3.0);
  bin(f, blk, IR_FADD, s1, x2, y2);
  bin(f, blk, IR_FADD, s2, s1, z2);
  ret(f, blk, s2);
  spills = allocate_with(f, &FPCS_TARGET, "scalar_fp_callee_saved");
  CHECK(spills == 0, "scalar_fp_callee_saved: %d spills, expected 0", spills);
  int used20 = 0;
  int sv[3] = {x2, y2, z2};
  for (int i = 0; i < 3; i++)
    used20 += f->vregs[sv[i]].loc.kind == IRL_REG && f->vregs[sv[i]].loc.reg == 20;
  CHECK(used20 == 1, "scalar_fp_callee_saved: %d scalars in register 20, expected 1", used20);
}

// dst = a <vop> b (a V128) takes a's register when a dies here. y is defined
// first so that the first free fp register is not x's.
static void case_v128_vbin_hint(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int p = vr(f, IRT_I64), y = vr(f, IRT_V128), x = vr(f, IRT_V128), t = vr(f, IRT_V128);
  int r = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, p, 0);
  vload(f, blk, y, p);
  vload(f, blk, x, p);
  vbin(f, blk, IR_ADD, t, x, y);  // x and y die here
  vstore(f, blk, p, t);
  cnst(f, blk, r, 0);
  ret(f, blk, r);
  int spills = allocate_and_check(f, "v128_vbin_hint");
  CHECK(spills == 0, "v128_vbin_hint: %d spills", spills);
  CHECK(f->vregs[t].loc.kind == IRL_REG && f->vregs[x].loc.kind == IRL_REG &&
            f->vregs[t].loc.reg == f->vregs[x].loc.reg,
        "v128_vbin_hint: dst did not take the register of its dying operand a");
}

// dst = mov src (V128) with src dying: dst shares src's register.
static void case_v128_move_hint(void) {
  IrFunc *f = new_fn(IRT_I32, true);
  int p = vr(f, IRT_I64), b = vr(f, IRT_V128), a = vr(f, IRT_V128), m = vr(f, IRT_V128);
  int t = vr(f, IRT_V128), r = vr(f, IRT_I32);
  IrBlock *blk = ir_new_block(f);
  cnst(f, blk, p, 0);
  vload(f, blk, b, p);
  vload(f, blk, a, p);
  put(blk, IR_MOV, IRT_V128, m)->a = ir_vreg_op(f, a);  // a dies here
  vbin(f, blk, IR_ADD, t, b, m);
  vstore(f, blk, p, t);
  cnst(f, blk, r, 0);
  ret(f, blk, r);
  int spills = allocate_and_check(f, "v128_move_hint");
  CHECK(spills == 0, "v128_move_hint: %d spills", spills);
  CHECK(f->vregs[m].loc.kind == IRL_REG && f->vregs[a].loc.kind == IRL_REG &&
            f->vregs[m].loc.reg == f->vregs[a].loc.reg,
        "v128_move_hint: m = mov a did not share a register with a");
}

// --- Rotation and copy sinking: run the function before and after ---------
//
// The rotation `t = mov v; v = mov n; ...uses of t...` (sink_rotations) and
// the copy sinking move copies across blocks, and copy coalescing merges
// intervals. These cases run each function on a few inputs with a small
// interpreter (integer PARAM, CONST, MOV, ADD, SUB, MUL, AND, CBR, JMP, RET):
// first on vregs before allocation, then after allocation reading and writing
// the allocated registers and spill slots, which checks the moved copies and
// the shared locations together. The results must match. Each case also
// checks where the copy went.

static int64_t opval(IrFunc *f, IrOperand *o, bool by_loc, int64_t *vals, int64_t *regs,
                     int64_t *slots) {
  if (o->kind == IRO_IMM)
    return o->imm;
  if (!by_loc)
    return vals[o->vreg];
  IrLoc *l = &f->vregs[o->vreg].loc;
  return l->kind == IRL_REG ? regs[l->reg] : slots[l->slot];
}

static void setval(IrFunc *f, int v, int64_t x, bool by_loc, int64_t *vals, int64_t *regs,
                   int64_t *slots) {
  if (!by_loc) {
    vals[v] = x;
    return;
  }
  IrLoc *l = &f->vregs[v].loc;
  if (l->kind == IRL_REG)
    regs[l->reg] = x;
  else
    slots[l->slot] = x;
}

static int64_t interp(IrFunc *f, int64_t arg, bool by_loc) {
  int64_t *vals = calloc(f->nvregs + 1, sizeof(int64_t));
  int64_t regs[32] = {0};
  int64_t *slots = calloc(f->nslots + 1, sizeof(int64_t));
  IrBlock *b = f->blocks[0];
  int64_t r = -999999;
  for (long steps = 0; b && steps < 100000; steps++) {
    IrBlock *next = NULL;
    for (int k = 0; k < b->ninsts && !next; k++) {
      IrInst *in = &b->insts[k];
      int64_t x = opval(f, &in->a, by_loc, vals, regs, slots);
      int64_t y = opval(f, &in->b, by_loc, vals, regs, slots);
      int64_t res = 0;
      switch (in->op) {
      case IR_PARAM: res = arg; break;
      case IR_CONST: res = in->imm; break;
      case IR_MOV: res = x; break;
      case IR_ADD: res = x + y; break;
      case IR_SUB: res = x - y; break;
      case IR_MUL: res = x * y; break;
      case IR_AND: res = x & y; break;
      case IR_JMP: next = in->target[0]; break;
      case IR_CBR: {
        bool c = in->cond == IRC_EQ ? x == y : in->cond == IRC_NE ? x != y
               : in->cond == IRC_SLT ? x < y : x > y;   // the cases use EQ, NE, SLT, SGT
        next = in->target[c ? 0 : 1];
        break;
      }
      case IR_RET: r = x; break;
      default: CHECK(0, "interp: unexpected op %d", in->op); break;
      }
      if (in->has_dst)
        setval(f, in->dst, res, by_loc, vals, regs, slots);
      if (in->op == IR_RET) {
        free(vals);
        free(slots);
        return r;
      }
    }
    b = next;
  }
  CHECK(0, "interp: no return");
  free(vals);
  free(slots);
  return r;
}

static IrInst *param(IrBlock *b, int dst) {
  IrInst *in = put(b, IR_PARAM, IRT_I64, dst);
  in->imm = 0;
  return in;
}

static void mov(IrFunc *f, IrBlock *b, int dst, int src) {
  put(b, IR_MOV, f->vregs[dst].type, dst)->a = ir_vreg_op(f, src);
}

// Copies (IR_MOV) in the block that holds the instruction marked by op with
// immediate b == imm (each case marks its rotation block that way).
static int movs_in_marked(IrFunc *f, IrOp op, int64_t imm) {
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    bool marked = false;
    int n = 0;
    for (int k = 0; k < b->ninsts; k++) {
      marked |= b->insts[k].op == op && b->insts[k].b.kind == IRO_IMM && b->insts[k].b.imm == imm;
      n += b->insts[k].op == IR_MOV;
    }
    if (marked)
      return n;
  }
  return -1;
}

static void run_rot_case(IrFunc *f, const char *name) {
  int64_t before[6];
  int saved = opt_level;
  opt_level = 2;
  for (int a = 0; a < 6; a++)
    before[a] = interp(f, a * 3 - 1, false);
  ir_regalloc(f, &TARGET);
  check_allocation(f, name);
  for (int a = 0; a < 6; a++) {
    int64_t after = interp(f, a * 3 - 1, true);
    CHECK(after == before[a], "%s(%d): %lld after allocation, %lld before", name, a * 3 - 1,
          (long long)after, (long long)before[a]);
  }
  opt_level = saved;
  n_cases++;
}

// The common head: b0 sets up p (loop bound), v, i, s; b1 is the rotation
// block: n = i * 7 (marked by MUL 7), t = mov v, v = mov n, c = t & 1,
// cbr c != 0. The variants differ in what b2 does.
enum { ROT_JOIN, ROT_READS_V, ROT_WRITES_N, ROT_WRITES_V };

static IrFunc *rot_diamond(int variant) {
  IrFunc *f = new_fn(IRT_I64, true);
  int p = vr(f, IRT_I64), v = vr(f, IRT_I64), i = vr(f, IRT_I64), s = vr(f, IRT_I64);
  int n = vr(f, IRT_I64), t = vr(f, IRT_I64), c = vr(f, IRT_I64), r = vr(f, IRT_I64);
  IrBlock *b0 = ir_new_block(f), *b1 = ir_new_block(f), *b2 = ir_new_block(f);
  IrBlock *b3 = ir_new_block(f), *b4 = ir_new_block(f);
  param(b0, p);
  cnst(f, b0, v, 100);
  cnst(f, b0, i, 0);
  cnst(f, b0, s, 0);
  jmp(b0, b1);
  binimm(f, b1, IR_MUL, n, i, 7);
  mov(f, b1, t, v);
  mov(f, b1, v, n);
  binimm(f, b1, IR_AND, c, t, 1);
  cbr_imm(f, b1, c, IRC_NE, 0, b2, b3);
  // b2: t is used (so b2 joins the region unless it touches v or n).
  bin(f, b2, IR_ADD, s, s, t);
  if (variant == ROT_READS_V)
    bin(f, b2, IR_ADD, s, s, v);          // must see v's new value
  if (variant == ROT_WRITES_N)
    binimm(f, b2, IR_ADD, n, n, 1000);    // n changes after the copy
  if (variant == ROT_WRITES_V)
    cnst(f, b2, v, 5);                    // overrides the copy
  jmp(b2, b3);
  bin(f, b3, IR_ADD, s, s, v);
  bin(f, b3, IR_SUB, s, s, n);
  binimm(f, b3, IR_ADD, i, i, 1);
  cbr_vv(f, b3, i, IRC_SLT, p, b1, b4);
  bin(f, b4, IR_ADD, r, s, v);
  ret(f, b4, r);
  return f;
}

static void case_rot_join(void) {
  IrFunc *f = rot_diamond(ROT_JOIN);
  run_rot_case(f, "rot_join");
  // v = mov n went to the join; t = mov v is elided by coalescing but stays.
  CHECK(movs_in_marked(f, IR_MUL, 7) == 1, "rot_join: the copy is still in the rotation block");
}

static void case_rot_region_cut(void) {
  static const char *names[] = {"rot_join", "rot_reads_v", "rot_writes_n", "rot_writes_v"};
  for (int var = ROT_READS_V; var <= ROT_WRITES_V; var++) {
    IrFunc *f = rot_diamond(var);
    run_rot_case(f, names[var]);
  }
}

// Self-loop: b1 -> b1. With the branch on i, the copy goes before the
// terminator; with the branch on t, onto the split back edge (a new block)
// and the start of the exit block.
static void case_rot_self_loop(void) {
  for (int on_t = 0; on_t < 2; on_t++) {
    IrFunc *f = new_fn(IRT_I64, true);
    int p = vr(f, IRT_I64), v = vr(f, IRT_I64), i = vr(f, IRT_I64), s = vr(f, IRT_I64);
    int n = vr(f, IRT_I64), t = vr(f, IRT_I64), r = vr(f, IRT_I64);
    IrBlock *b0 = ir_new_block(f), *b1 = ir_new_block(f), *b2 = ir_new_block(f);
    param(b0, p);
    cnst(f, b0, v, 3);
    cnst(f, b0, i, 0);
    cnst(f, b0, s, 0);
    jmp(b0, b1);
    binimm(f, b1, IR_MUL, n, i, 7);
    mov(f, b1, t, v);
    mov(f, b1, v, n);
    bin(f, b1, IR_ADD, s, s, t);
    binimm(f, b1, IR_ADD, i, i, 1);
    if (on_t)
      cbr_vv(f, b1, t, IRC_SLT, p, b1, b2);
    else
      cbr_vv(f, b1, i, IRC_SLT, p, b1, b2);
    bin(f, b2, IR_ADD, r, s, v);
    ret(f, b2, r);
    int nb = f->nblocks;
    run_rot_case(f, on_t ? "rot_self_split" : "rot_self_term");
    if (on_t)
      CHECK(f->nblocks == nb + 1, "rot_self_split: back edge not split (%d blocks)", f->nblocks);
    else
      CHECK(f->nblocks == nb, "rot_self_term: %d blocks", f->nblocks);
  }
}

// No join: b2 (in the region) branches on t to b3 and b4, which b5 (outside
// the region: t is dead there) also reaches. The copies go on the split edges
// b2->b3 and b2->b4 and at the start of b5.
static void case_rot_split(void) {
  IrFunc *f = new_fn(IRT_I64, true);
  int p = vr(f, IRT_I64), v = vr(f, IRT_I64), i = vr(f, IRT_I64), s = vr(f, IRT_I64);
  int n = vr(f, IRT_I64), t = vr(f, IRT_I64), c = vr(f, IRT_I64), r = vr(f, IRT_I64);
  IrBlock *b0 = ir_new_block(f), *b1 = ir_new_block(f), *b2 = ir_new_block(f);
  IrBlock *b3 = ir_new_block(f), *b4 = ir_new_block(f), *b5 = ir_new_block(f);
  IrBlock *b6 = ir_new_block(f), *b7 = ir_new_block(f);
  param(b0, p);
  cnst(f, b0, v, 9);
  cnst(f, b0, i, 0);
  cnst(f, b0, s, 0);
  jmp(b0, b1);
  binimm(f, b1, IR_MUL, n, i, 7);
  mov(f, b1, t, v);
  mov(f, b1, v, n);
  binimm(f, b1, IR_AND, c, i, 1);
  cbr_imm(f, b1, c, IRC_NE, 0, b2, b5);
  bin(f, b2, IR_ADD, s, s, t);
  cbr_imm(f, b2, t, IRC_SGT, 20, b3, b4);
  bin(f, b3, IR_ADD, s, s, v);
  jmp(b3, b6);
  bin(f, b4, IR_SUB, s, s, v);
  jmp(b4, b6);
  binimm(f, b5, IR_AND, c, i, 2);
  cbr_imm(f, b5, c, IRC_NE, 0, b3, b4);
  binimm(f, b6, IR_ADD, i, i, 1);
  cbr_vv(f, b6, i, IRC_SLT, p, b1, b7);
  bin(f, b7, IR_ADD, r, s, v);
  ret(f, b7, r);
  int nb = f->nblocks;
  run_rot_case(f, "rot_split");
  CHECK(f->nblocks == nb + 2, "rot_split: expected 2 split edges, %d new blocks", f->nblocks - nb);
  CHECK(movs_in_marked(f, IR_MUL, 7) == 1, "rot_split: the copy is still in the rotation block");
}

// The region contains the latch: b1 header (branches on i), b2 rotation,
// b3/b4 use t, b4 is the latch. The copy goes before the latch's jump.
static void case_rot_latch(void) {
  IrFunc *f = new_fn(IRT_I64, true);
  int p = vr(f, IRT_I64), v = vr(f, IRT_I64), i = vr(f, IRT_I64), s = vr(f, IRT_I64);
  int n = vr(f, IRT_I64), t = vr(f, IRT_I64), c = vr(f, IRT_I64), r = vr(f, IRT_I64);
  IrBlock *b0 = ir_new_block(f), *b1 = ir_new_block(f), *b2 = ir_new_block(f);
  IrBlock *b3 = ir_new_block(f), *b4 = ir_new_block(f), *b5 = ir_new_block(f);
  param(b0, p);
  cnst(f, b0, v, 1);
  cnst(f, b0, i, 0);
  cnst(f, b0, s, 0);
  jmp(b0, b1);
  cbr_vv(f, b1, i, IRC_SLT, p, b2, b5);
  binimm(f, b2, IR_MUL, n, i, 7);
  mov(f, b2, t, v);
  mov(f, b2, v, n);
  binimm(f, b2, IR_AND, c, t, 1);
  cbr_imm(f, b2, c, IRC_NE, 0, b3, b4);
  binimm(f, b3, IR_MUL, s, s, 3);
  bin(f, b3, IR_ADD, s, s, t);
  jmp(b3, b4);
  bin(f, b4, IR_SUB, s, s, t);
  binimm(f, b4, IR_ADD, i, i, 1);
  jmp(b4, b1);
  bin(f, b5, IR_ADD, r, s, v);
  ret(f, b5, r);
  run_rot_case(f, "rot_latch");
  int in_latch = 0;
  for (int k = 0; k < b4->ninsts; k++)
    in_latch += b4->insts[k].op == IR_MOV;
  CHECK(in_latch == 1, "rot_latch: %d copies in the latch", in_latch);
}

// Five rotations in one block, with t's used in the next block, on a target
// with four integer registers: everything is done in one pass and most
// merged intervals are spilled and taken apart again.
static void case_rot_many(void) {
  IrFunc *f = new_fn(IRT_I64, true);
  enum { K = 5 };
  int p = vr(f, IRT_I64), i = vr(f, IRT_I64), s = vr(f, IRT_I64), r = vr(f, IRT_I64);
  int v[K], n[K], t[K];
  for (int k = 0; k < K; k++)
    v[k] = vr(f, IRT_I64), n[k] = vr(f, IRT_I64), t[k] = vr(f, IRT_I64);
  IrBlock *b0 = ir_new_block(f), *b1 = ir_new_block(f), *b2 = ir_new_block(f);
  IrBlock *b3 = ir_new_block(f);
  param(b0, p);
  for (int k = 0; k < K; k++)
    cnst(f, b0, v[k], 10 * k + 1);
  cnst(f, b0, i, 0);
  cnst(f, b0, s, 0);
  jmp(b0, b1);
  for (int k = 0; k < K; k++)
    binimm(f, b1, IR_MUL, n[k], i, 3 + k);
  for (int k = 0; k < K; k++) {
    mov(f, b1, t[k], v[k]);
    mov(f, b1, v[k], n[k]);
  }
  jmp(b1, b2);
  for (int k = 0; k < K; k++) {
    binimm(f, b2, IR_MUL, s, s, 2);
    bin(f, b2, IR_SUB, s, s, t[k]);
  }
  binimm(f, b2, IR_ADD, i, i, 1);
  cbr_vv(f, b2, i, IRC_SLT, p, b1, b3);
  bin(f, b3, IR_ADD, r, s, v[0]);
  for (int k = 1; k < K; k++)
    bin(f, b3, IR_ADD, r, r, v[k]);
  ret(f, b3, r);
  run_rot_case(f, "rot_many");
  CHECK(movs_in_marked(f, IR_MUL, 3) == K, "rot_many: %d copies left in the rotation block",
        movs_in_marked(f, IR_MUL, 3));
}

// Copy sinking: d = mov s before a branch, d live only into one successor
// (which has no other predecessor): the copy moves there.
static void case_sink_copy(void) {
  IrFunc *f = new_fn(IRT_I64, true);
  int p = vr(f, IRT_I64), x = vr(f, IRT_I64), d = vr(f, IRT_I64), r = vr(f, IRT_I64);
  IrBlock *b0 = ir_new_block(f), *b1 = ir_new_block(f), *b2 = ir_new_block(f);
  param(b0, p);
  binimm(f, b0, IR_MUL, x, p, 5);
  mov(f, b0, d, x);
  cbr_imm(f, b0, x, IRC_SGT, 4, b1, b2);
  binimm(f, b1, IR_ADD, r, d, 1);
  ret(f, b1, r);
  binimm(f, b2, IR_ADD, r, x, 2);
  ret(f, b2, r);
  run_rot_case(f, "sink_copy");
  CHECK(movs_in_marked(f, IR_MUL, 5) == 0, "sink_copy: the copy was not sunk");
}

int main(void) {
  case_straight_line();
  case_aggr_call_operand();
  case_holes_share();
  case_holes_pressure();
  case_coalesce_two_address();
  case_coalesce_move();
  case_loop_carried();
  case_crossing_with_holes();
  case_live_in_at_call_block();
  case_spill_unused_in_loop();
  case_loop();
  case_diamond();
  case_calls();
  case_fp_across_call();
  case_pressure();
  case_mixed_loop();
  case_wide();
  case_leaf_prefers_caller_saved();
  case_crossing_callee_saved();
  case_v128_fp_regs();
  case_v128_spill_slots();
  case_v128_slot_separation();
  case_v128_across_call();
  case_v128_never_callee_saved();
  case_v128_vbin_hint();
  case_v128_move_hint();
  case_rot_join();
  case_rot_region_cut();
  case_rot_self_loop();
  case_rot_split();
  case_rot_latch();
  case_rot_many();
  case_sink_copy();
  if (n_failed) {
    fprintf(stderr, "ir_regalloc: %d of %d checks failed\n", n_failed, n_checks);
    return 1;
  }
  printf("ir_regalloc: %d functions, %d checks passed\n", n_cases, n_checks);
  return 0;
}
