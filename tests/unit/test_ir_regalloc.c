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
void ir_tail_recursion(IrFunc *f, int level) {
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
  if ((in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR) &&
      in->addr.kind == IRA_VREG)
    out[n++] = in->addr.vreg;
  if (in->op == IR_CALL)
    for (int i = 0; i < in->nargs; i++)
      if (in->args[i].kind == IRO_VREG)
        out[n++] = in->args[i].vreg;
  return n;
}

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
      const int *pool = fp ? fp_regs : int_regs;
      int np = fp ? 2 : 4, found = 0;
      for (int i = 0; i < np; i++)
        found |= pool[i] == l->reg;
      CHECK(found, "%s: %%%d (%s) in register %d outside its target list", name, v,
            fp ? "fp" : "int", l->reg);
    } else if (l->kind == IRL_SPILL) {
      CHECK(l->slot >= 0 && l->slot < f->nslots, "%s: %%%d spill slot %d out of range", name, v,
            l->slot);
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
          if (l->kind == IRL_REG)
            CHECK(test_callee_saved(l->reg, irt_is_fp(f->vregs[v].type)),
                  "%s: %%%d crosses a call in caller-saved register %d", where, v, l->reg);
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
  if (n_failed) {
    fprintf(stderr, "ir_regalloc: %d of %d checks failed\n", n_failed, n_checks);
    return 1;
  }
  printf("ir_regalloc: %d functions, %d checks passed\n", n_cases, n_checks);
  return 0;
}
