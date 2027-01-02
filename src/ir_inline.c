// ir_inline.c - inlining and tail-recursion elimination (see ir.h).
//
// Both passes work on a clone of a function's built IR (ir.c). The built IR
// of every function stays pristine, because the inliner copies from it.
#include "ir.h"

// Inlining limits. A callee's size is its instruction count.
#define INLINE_DEPTH_MAX 3     // nesting of inlined bodies inside inlined bodies
#define INLINE_SIZE_O1 30      // callee size limit at -O1
#define INLINE_SIZE_O2 60      // at -O2 and above
#define INLINE_SIZE_INLINE 80  // for functions declared `inline`, and for templates
// In C++, where nearly every function is one of these, that made twice as much
// code as these limits do, which was no faster. (Not at -O3.)
#define INLINE_SIZE_CXX 35     // for such a function
#define INLINE_SIZE_CXX_LOOP 50 // called in a loop
#define INLINE_SIZE_CXX_CONST 8 // more for each constant argument: some of the body goes away
#define INLINE_SIZE_MOVED 200  // a static function with a single call site
#define INLINE_SIZE_SELF 100   // for a recursive call, with what is inlined into the function
#define INLINE_GROWTH_PCT 4    // a caller may grow to this many times its size...
#define INLINE_GROWTH_ADD 200  // ...plus this many instructions
#define INLINE_SIZE_TINY 12    // callees this small are inlined past the growth budget
#define INLINE_SIZE_ONCE 2000  // the same in a loop (-O2)
#define INLINE_SIZE_COLD 20    // in code that is rarely run (see ir_mark_cold)
#define INLINE_FRAME_MAX 1024  // callee frame (slot bytes) above which it is not inlined

// --- Helpers -------------------------------------------------------------

static int count_insts(IrFunc *f) {
  int n = 0;
  for (int i = 0; i < f->nblocks; i++)
    n += f->blocks[i]->ninsts;
  return n;
}

// Does `in` read vreg v (as an operand, an address part or a call argument)?
static bool uses_vreg(IrInst *in, int v) {
  if (in->a.kind == IRO_VREG && in->a.vreg == v)
    return true;
  if (in->b.kind == IRO_VREG && in->b.vreg == v)
    return true;
  if (ir_has_addr(in)) {
    if (in->addr.kind == IRA_VREG && in->addr.vreg == v)
      return true;
    if (in->addr.has_index && in->addr.index == v)
      return true;
  }
  if (ir_has_args(in))
    for (int i = 0; i < in->nargs; i++)
      if (in->args[i].kind == IRO_VREG && in->args[i].vreg == v)
        return true;
  return false;
}

// Number of instructions of f that read vreg v.
static int count_uses(IrFunc *f, int v) {
  int n = 0;
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++)
      if (uses_vreg(&f->blocks[i]->insts[k], v))
        n++;
  return n;
}

// Instructions that have no effect beyond their dst, so they may be moved
// or dropped as long as their operands stay valid. Memory accesses are
// excluded: a load after a call must not run before the call's effects.
static bool is_pure(IrInst *in) {
  switch (in->op) {
  case IR_LOAD: case IR_STORE: case IR_CALL: case IR_COPY: case IR_ZERO: case IR_PARAM:
  case IR_RES2: case IR_ASM: case IR_ASMOUT: case IR_LPAD:
  case IR_ALOAD: case IR_ASTORE: case IR_XCHG: case IR_RMW: case IR_CAS: case IR_FENCE:
    return false;
  case IR_INSN:
    return !in->insn_mem && in->has_dst;
  default:
    return !ir_is_terminator(in->op) && !in->is_volatile;
  }
}

static bool is_accumulate_op(IrOp op) {
  return op == IR_ADD || op == IR_MUL || op == IR_AND || op == IR_OR || op == IR_XOR;
}

// Identity element of an accumulate op (x OP identity == x).
static int64_t accumulate_identity(IrOp op) {
  switch (op) {
  case IR_MUL: return 1;
  case IR_AND: return -1;
  default: return 0;
  }
}

// Does f take or return an aggregate by value? Such functions are not turned
// into loops: their parameters are stored from memory and their result goes
// through an address.
static bool has_aggr_abi(IrFunc *f) {
  if (f->ret_aggr)
    return true;
  for (int i = 0; f->param_aggr && i < f->nparams; i++)
    if (f->param_aggr[i])
      return true;
  return false;
}

// Does this call pass an aggregate argument or receive an aggregate result?
// Its arguments are then copies of memory, not values the callee's IR_PARAMs
// can take over.
static bool call_has_aggr(IrInst *call) {
  if (call->aggr)
    return true;
  for (int i = 0; i < call->nargs; i++)
    if (call->args[i].aggr)
      return true;
  return false;
}

// An instruction with no operands and a given op; dst unset.
static IrInst mk_inst(IrOp op, IrType t) {
  IrInst in;
  memset(&in, 0, sizeof(in));
  in.op = op;
  in.type = t;
  in.dst = -1;
  return in;
}

// Inserts the n blocks of list right after index `after` of f->blocks.
// When depth is not NULL it is kept aligned with f->blocks (*depth is
// replaced); the new blocks get ins_depth[i].
static void splice_blocks(IrFunc *f, int after, IrBlock **list, int n, const int *ins_depth,
                          int **depth) {
  int old = f->nblocks;
  IrBlock **nbl = calloc(old + n, sizeof(IrBlock *));
  int *nd = depth ? calloc(old + n, sizeof(int)) : NULL;
  int m = 0;
  for (int i = 0; i < old; i++) {
    nbl[m] = f->blocks[i];
    if (nd)
      nd[m] = (*depth)[i];
    m++;
    if (i == after)
      for (int j = 0; j < n; j++) {
        nbl[m] = list[j];
        if (nd)
          nd[m] = ins_depth[j];
        m++;
      }
  }
  f->blocks = nbl;
  f->nblocks = m;
  f->cap_blocks = m;
  if (depth)
    *depth = nd;
}

// --- Tail recursion ------------------------------------------------------
//
// A self call `%c = call self(args)` is a tail call when the rest of its
// block is pure and the value reaches the function's return unchanged. The
// accepted shapes are, after the call in the same block b:
//   - pure instructions, MOVs copying the result, then a return of it;
//   - the same, but the value goes through one accumulate op `r = OP(c, x)`
//     (OP integer ADD/MUL/AND/OR/XOR; x is any other operand); the return
//     returns r;
//   - the same, ending in JMP to a block whose only instruction is the
//     return of the value.
// Every return of such a path returns exactly the call's value, so the
// function computes  acc OP (return value)  for each invocation, and the
// accumulator form rewrites the path as  acc = acc OP x; args -> params;
// jump to the body. An accumulate op without a path is never introduced.

#define TAIL_MAX_ALIAS 4

typedef struct {
  IrBlock *b;               // block holding the call
  int k;                    // index of the call in b
  int op_k;                 // index of the accumulating instruction in b, or -1
  IrOp acc_op;
  IrOperand x;              // the accumulating instruction's other operand
  int alias[TAIL_MAX_ALIAS];  // MOVs of the call's value (dropped by the rewrite)
  int nalias;
} Tail;

static bool ret_returns(IrInst *r, int v) {
  if (r->op != IR_RET)
    return false;
  if (v < 0)
    return !r->has_a;
  return r->has_a && r->a.kind == IRO_VREG && r->a.vreg == v;
}

// Analyses the path after the self call at b->insts[k]. On success fills t.
static bool find_tail(IrFunc *f, IrBlock *b, int k, Tail *t) {
  IrInst *call = &b->insts[k];
  int v = call->has_dst ? call->dst : -1;
  // The call's value must have no other reader: the call disappears.
  if (v >= 0 && count_uses(f, v) != 1)
    return false;
  memset(t, 0, sizeof(*t));
  t->b = b;
  t->k = k;
  t->op_k = -1;
  bool have_op = false;
  for (int i = k + 1; i < b->ninsts; i++) {
    IrInst *in = &b->insts[i];
    if (ir_is_terminator(in->op)) {
      if (ret_returns(in, v))
        return true;
      if (in->op == IR_JMP) {
        IrBlock *y = in->target[0];
        if (y != f->blocks[0] && y->ninsts == 1 && ret_returns(&y->insts[0], v))
          return true;
      }
      return false;
    }
    if (v >= 0 && uses_vreg(in, v)) {
      if (in->op == IR_MOV && in->a.kind == IRO_VREG && in->a.vreg == v) {
        if (t->nalias == TAIL_MAX_ALIAS)
          return false;
        t->alias[t->nalias++] = i;
        v = in->dst;
      } else if (!have_op && is_accumulate_op(in->op) && in->type == call->type && in->has_dst) {
        bool av = in->a.kind == IRO_VREG && in->a.vreg == v;
        bool bv = in->b.kind == IRO_VREG && in->b.vreg == v;
        if (av == bv)
          return false;
        have_op = true;
        t->op_k = i;
        t->acc_op = in->op;
        t->x = av ? in->b : in->a;
        if (t->x.kind == IRO_NONE)
          return false;
        v = in->dst;
      } else {
        return false;
      }
      continue;
    }
    if (!is_pure(in))
      return false;
    if (v >= 0 && in->has_dst && in->dst == v)
      return false;
  }
  return false;
}

// Rewrites the tail call described by t (block b, after any split) into
// parallel copies of the arguments, the accumulation, and a jump to hdr.
// pdst[j] is the vreg that holds parameter j in the body.
static void rewrite_tail(IrFunc *f, Tail *t, IrBlock *hdr, const int *pdst, int acc) {
  IrBlock *b = t->b;
  IrInst *old = b->insts;
  int n = b->ninsts;
  IrInst *call = &old[t->k];
  int np = f->nparams;
  int *tmp = calloc(np ? np : 1, sizeof(int));
  IrInst *out = calloc(n + 2 * np + 2, sizeof(IrInst));
  int m = 0;
  for (int i = 0; i < n; i++) {
    IrInst *in = &old[i];
    if (i == t->k) {
      for (int j = 0; j < np; j++) {
        IrType pt = f->param_types[j];
        tmp[j] = ir_new_vreg(f, pt, NULL);
        IrInst c = mk_inst(call->args[j].kind == IRO_VREG ? IR_MOV : IR_CONST, pt);
        c.has_dst = true;
        c.dst = tmp[j];
        if (call->args[j].kind == IRO_VREG)
          c.a = call->args[j];
        else
          c.imm = call->args[j].imm;
        out[m++] = c;
      }
      continue;
    }
    if (i == t->op_k) {
      // acc = acc OP x, in place of r = OP(c, x)
      IrInst u = *in;
      u.dst = acc;
      u.a = ir_vreg_op(f, acc);
      u.b = t->x;
      out[m++] = u;
      continue;
    }
    bool is_alias = false;
    for (int a = 0; a < t->nalias; a++)
      if (t->alias[a] == i)
        is_alias = true;
    if (is_alias)
      continue;
    if (ir_is_terminator(in->op)) {
      for (int j = 0; j < np; j++) {
        IrInst mv = mk_inst(IR_MOV, f->param_types[j]);
        mv.has_dst = true;
        mv.dst = pdst[j];
        mv.a = ir_vreg_op(f, tmp[j]);
        out[m++] = mv;
      }
      IrInst jmp = mk_inst(IR_JMP, IRT_I32);
      jmp.target[0] = hdr;
      out[m++] = jmp;
      continue;
    }
    out[m++] = *in;
  }
  b->insts = out;
  b->ninsts = m;
  b->cap = n + 2 * np + 2;
}

// Replaces every return of an accumulator function by  return acc OP value.
static void wrap_returns(IrFunc *f, IrOp op, int acc) {
  for (int bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = f->blocks[bi];
    if (b->ninsts == 0)
      continue;
    IrInst r = b->insts[b->ninsts - 1];
    if (r.op != IR_RET || !r.has_a)
      continue;
    b->ninsts--;
    IrInst *o = ir_append(b, op);
    o->type = f->ret_type;
    o->has_dst = true;
    o->dst = ir_new_vreg(f, f->ret_type, NULL);
    o->a = ir_vreg_op(f, acc);
    o->b = r.a;
    r.a = ir_vreg_op(f, o->dst);
    *ir_append(b, IR_RET) = r;
  }
}

typedef struct {
  IrBlock *b;
  int k;
  Tail t;
} Candidate;

void ir_tail_recursion(IrFunc *f, int level) {
  if (level < 1 || f->nblocks == 0 || !f->fn)
    return;
  // Aggregate parameters and results are not rebound to loop vregs, and
  // find_tail follows one result.
  if (has_aggr_abi(f) || f->ret_cx)
    return;
  // A frame slot whose address is taken may be reached from the next
  // iteration, where the same slot would be reused for a new invocation.
  for (int bi = 0; bi < f->nblocks; bi++)
    for (int k = 0; k < f->blocks[bi]->ninsts; k++) {
      IrInst *in = &f->blocks[bi]->insts[k];
      if (in->op == IR_ADDR && in->addr.kind == IRA_SLOT)
        return;
    }
  // The body's first block must be the one that the IR_PARAMs sit in, and
  // nothing may jump back to it (the loop header is a new block after it).
  IrBlock *entry = f->blocks[0];
  int np_entry = 0;
  while (np_entry < entry->ninsts && entry->insts[np_entry].op == IR_PARAM)
    np_entry++;
  if (np_entry != f->nparams)
    return;
  for (int bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = f->blocks[bi];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      for (int t = 0; t < 2; t++)
        if (in->target[t] == entry)
          return;
    }
  }

  // Find the tail calls.
  IrOp acc_op = IR_NUM_OPS;
  int ncand = 0, cap = 0;
  Candidate *cands = NULL;
  for (int bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = f->blocks[bi];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op != IR_CALL || in->callee != f->fn || in->is_noreturn || in->variadic || in->target[1] ||
          in->nargs != f->nparams || in->nfixed != in->nargs || in->has_dst != f->has_ret)
        continue;
      if (call_has_aggr(in))
        continue;
      if (f->has_ret && in->type != f->ret_type)
        continue;
      bool types_ok = true;
      for (int j = 0; j < in->nargs; j++)
        if (in->args[j].type != f->param_types[j])
          types_ok = false;
      if (!types_ok)
        continue;
      Tail t;
      if (!find_tail(f, b, k, &t))
        continue;
      if (t.op_k >= 0) {
        // One accumulate op for the whole function; a different op keeps its call.
        if (acc_op == IR_NUM_OPS)
          acc_op = t.acc_op;
        else if (t.acc_op != acc_op)
          continue;
        if (irt_is_fp(f->ret_type))
          continue;
      }
      if (ncand == cap) {
        cap = cap ? cap * 2 : 4;
        cands = realloc(cands, sizeof(Candidate) * cap);
      }
      cands[ncand].b = b;
      cands[ncand].k = k;
      cands[ncand].t = t;
      ncand++;
    }
  }
  if (ncand == 0)
    return;
  // At most one candidate per block (a later call would have failed the
  // earlier one's walk); keep the first of any duplicates.
  int nuse = 0;
  for (int c = 0; c < ncand; c++) {
    bool dup = false;
    for (int d = 0; d < nuse; d++)
      if (cands[d].b == cands[c].b)
        dup = true;
    if (!dup)
      cands[nuse++] = cands[c];
  }
  ncand = nuse;

  // Parameter vregs, from the entry's IR_PARAMs.
  int *pdst = calloc(f->nparams ? f->nparams : 1, sizeof(int));
  for (int i = 0; i < np_entry; i++) {
    IrInst *p = &entry->insts[i];
    pdst[p->imm] = p->dst;
  }

  // Split the entry: it keeps its IR_PARAMs, the accumulator's identity and
  // a jump; the rest becomes the loop header, which all back edges target.
  // A candidate in the entry moves with its instructions.
  bool acc = acc_op != IR_NUM_OPS;
  IrBlock *hdr = calloc(1, sizeof(IrBlock));
  int nrest = entry->ninsts - np_entry;
  hdr->ninsts = hdr->cap = nrest;
  hdr->insts = calloc(nrest ? nrest : 1, sizeof(IrInst));
  memcpy(hdr->insts, entry->insts + np_entry, sizeof(IrInst) * nrest);
  for (int c = 0; c < ncand; c++) {
    if (cands[c].b != entry)
      continue;
    Tail *t = &cands[c].t;
    t->b = hdr;
    t->k -= np_entry;
    if (t->op_k >= 0)
      t->op_k -= np_entry;
    for (int a = 0; a < t->nalias; a++)
      t->alias[a] -= np_entry;
  }
  entry->ninsts = np_entry;
  int acc_vreg = -1;
  if (acc) {
    acc_vreg = ir_new_vreg(f, f->ret_type, NULL);
    IrInst c = mk_inst(IR_CONST, f->ret_type);
    c.has_dst = true;
    c.dst = acc_vreg;
    c.imm = accumulate_identity(acc_op);
    *ir_append(entry, IR_CONST) = c;
  }
  IrInst j = mk_inst(IR_JMP, IRT_I32);
  j.target[0] = hdr;
  *ir_append(entry, IR_JMP) = j;
  splice_blocks(f, 0, &hdr, 1, (int[]){0}, NULL);

  for (int c = 0; c < ncand; c++)
    rewrite_tail(f, &cands[c].t, hdr, pdst, acc_vreg);
  if (acc)
    wrap_returns(f, acc_op, acc_vreg);
  ir_remove_unreachable(f);
}

// --- Inlining ------------------------------------------------------------

static int callee_index(IrFunc *cf, IrBlock *b) {
  if (b->id >= 0 && b->id < cf->nblocks && cf->blocks[b->id] == b)
    return b->id;
  for (int i = 0; i < cf->nblocks; i++)
    if (cf->blocks[i] == b)
      return i;
  return -1;
}

static bool jumps_to_entry(IrFunc *cf) {
  for (int bi = 0; bi < cf->nblocks; bi++)
    for (int k = 0; k < cf->blocks[bi]->ninsts; k++) {
      IrInst *in = &cf->blocks[bi]->insts[k];
      for (int t = 0; t < 2; t++)
        if (in->target[t] == cf->blocks[0])
          return true;
    }
  return false;
}

static bool calls_itself(IrFunc *cf) {
  for (int bi = 0; bi < cf->nblocks; bi++)
    for (int k = 0; k < cf->blocks[bi]->ninsts; k++) {
      IrInst *in = &cf->blocks[bi]->insts[k];
      if (in->op == IR_CALL && in->callee == cf->fn)
        return true;
    }
  return false;
}

// ir_inline_once: only callees called once, after the bottom-up inlining.
static bool once_mode;
static int site_loop_depth;   // loop depth of the block holding the call
static bool *is_const;        // the vregs of the caller that are constants
static int nis_const;
static bool site_cold;        // whether that block is rarely run

// The imaginary part of the call's result (IR_RES2), or NULL.
static IrInst *second_result(IrBlock *b, int k) {
  return k + 1 < b->ninsts && b->insts[k + 1].op == IR_RES2 ? &b->insts[k + 1] : NULL;
}

// Whether both are scalars, or aggregates that can be copied to each other.
static bool same_aggr(Type *a, Type *b) {
  return a && b ? a->size == b->size : a == b;
}

static bool may_inline(IrFunc *f, IrFunc *cf, IrInst *call, bool ret_cx, int depth, int level) {
  if (!cf->fn || cf->nblocks == 0 || !call->callee)
    return false;
  if (cf->fn->is_noinline || (cf->fn->isa & ~f->fn->isa))
    return false;
  if (cf->nparams != call->nargs || call->nfixed != call->nargs || call->variadic)
    return false;
  if (call->has_dst != cf->has_ret || (cf->has_ret && cf->ret_type != call->type))
    return false;
  if (cf->ret_cx != ret_cx)
    return false;
  if (!same_aggr(cf->ret_aggr, call->aggr))
    return false;
  for (int i = 0; i < cf->nparams; i++)
    if (cf->param_types[i] != call->args[i].type ||
        !same_aggr(cf->param_aggr ? cf->param_aggr[i] : NULL, call->args[i].aggr) ||
        (cf->param_cx && cf->param_cx[i]) != call->args[i].cx)
      return false;
  // Recursion is unrolled one level, from the function's own body only:
  // a self call of an inlined copy stays a call. Self inlining needs -O2.
  if (cf->fn == f->fn && level < 2)
    return false;
  if (depth >= INLINE_DEPTH_MAX)
    return false;
  if (depth > 0 && calls_itself(cf))
    return false;
  if (jumps_to_entry(cf))
    return false;
  // A called-once body of any size is moved into a loop; elsewhere (cold
  // argument parsing, module init) only up to the size of an inline function,
  // so rarely run code does not grow the caller for nothing.
  // The callee's locals become the caller's: a large frame would be paid by
  // every activation of the caller (deep recursion, small thread stacks)
  // instead of only while the callee runs.
  int64_t frame = 0;
  for (int s = 0; s < cf->nslots; s++)
    frame += cf->slots[s].size;
  if (frame > INLINE_FRAME_MAX && !cf->fn->is_always_inline)
    return false;
  if (once_mode)
    return cf->called_once &&
           count_insts(cf) <= (site_loop_depth > 0 ? INLINE_SIZE_ONCE : INLINE_SIZE_MOVED);
  if (cf->fn->is_always_inline)
    return true;
  if (site_cold)
    return count_insts(cf) <= INLINE_SIZE_COLD;
  int limit = cf->fn->is_inline ? INLINE_SIZE_INLINE : level >= 2 ? INLINE_SIZE_O2 : INLINE_SIZE_O1;
  if (cf->fn->is_inline && opt_cxx_version && level < 3) {
    limit = site_loop_depth ? INLINE_SIZE_CXX_LOOP : INLINE_SIZE_CXX;
    for (int i = 0; i < call->nargs; i++) {
      IrOperand *a = &call->args[i];
      if (a->kind == IRO_IMM || (a->kind == IRO_VREG && a->vreg < nis_const && is_const[a->vreg]))
        limit += INLINE_SIZE_CXX_CONST;
    }
  }
  return count_insts(cf) <= limit;
}

bool ir_never_inlined(IrFunc *f) {
  int limit = MAX(MAX(INLINE_SIZE_O1, INLINE_SIZE_O2), MAX(INLINE_SIZE_INLINE, INLINE_SIZE_COLD));
  limit = MAX(limit, MAX(INLINE_SIZE_CXX, INLINE_SIZE_CXX_LOOP) + f->nparams * INLINE_SIZE_CXX_CONST);
  return !f->fn->is_always_inline && count_insts(f) > limit;
}

// Where the exceptions that leave an inlined body go on: the landing pad's
// block without its IR_LPADs, which get the vregs *ptr and *sel. Returns NULL
// if that block is there already, and the new block otherwise.
static IrBlock *split_pad(IrBlock *pad, IrBlock **rest, int *ptr, int *sel) {
  int n = 0;
  *ptr = *sel = -1;
  for (; pad->insts[n].op == IR_LPAD; n++)
    *(pad->insts[n].imm ? sel : ptr) = pad->insts[n].dst;
  if (pad->insts[n].op == IR_JMP) {
    *rest = pad->insts[n].target[0];
    return NULL;
  }
  IrBlock *b = *rest = calloc(1, sizeof(IrBlock));
  b->ninsts = b->cap = pad->ninsts - n;
  b->insts = calloc(b->ninsts, sizeof(IrInst));
  memcpy(b->insts, pad->insts + n, sizeof(IrInst) * b->ninsts);
  pad->ninsts = n;
  ir_append(pad, IR_JMP)->target[0] = b;
  return b;
}

static void push_block(IrBlock ***list, int *n, IrBlock *b) {
  *list = realloc(*list, sizeof(IrBlock *) * (*n + 1));
  (*list)[(*n)++] = b;
}

static void copy_operand(IrBlock *b, IrType t, int dst, IrOperand a) {
  if (dst < 0)
    return;
  IrInst mv = mk_inst(a.kind == IRO_VREG ? IR_MOV : IR_CONST, t);
  mv.has_dst = true;
  mv.dst = dst;
  if (a.kind == IRO_VREG)
    mv.a = a;
  else
    mv.imm = a.imm;
  *ir_append(b, mv.op) = mv;
}

// Appends a copy of size bytes at the address in `from` to the one in vreg to.
static void put_copy(IrFunc *f, IrBlock *b, int to, IrOperand from, int64_t size) {
  IrInst c = mk_inst(IR_COPY, IRT_I64);
  c.a = ir_vreg_op(f, to);
  c.b = from;
  c.b.aggr = NULL;
  c.imm = size;
  *ir_append(b, IR_COPY) = c;
}

// Replaces the call at b->insts[k] by a copy of cf's body. The copied
// blocks are placed after b, followed by the continuation (the rest of b).
// If the call has a landing pad, so do the calls of the copy: their own ones
// also take what that pad takes, and what they pass on goes on after it. If an
// exception of the call ends the program, those of the copy's calls do.
static void inline_call(IrFunc *f, int bi, int k, IrFunc *cf, int **depth) {
  IrBlock *b = f->blocks[bi];
  IrInst call = b->insts[k];
  int nvr = cf->nvregs, ns = cf->nslots, nc = cf->nblocks;

  int *vmap = calloc(nvr ? nvr : 1, sizeof(int));
  for (int v = 0; v < nvr; v++)
    vmap[v] = ir_new_vreg(f, cf->vregs[v].type, cf->vregs[v].name);
  int *smap = calloc(ns ? ns : 1, sizeof(int));
  for (int s = 0; s < ns; s++)
    smap[s] = ir_new_slot(f, cf->slots[s].size, cf->slots[s].align, cf->slots[s].var);

  IrBlock **nb = calloc(nc, sizeof(IrBlock *));
  for (int j = 0; j < nc; j++)
    nb[j] = calloc(1, sizeof(IrBlock));
  IrBlock *cont = calloc(1, sizeof(IrBlock));
  IrInst *second = second_result(b, k);
  int im = second ? second->dst : -1;
  int next = k + 1 + (second != NULL), nrest = b->ninsts - next;
  cont->ninsts = cont->cap = nrest;
  cont->insts = calloc(nrest ? nrest : 1, sizeof(IrInst));
  memcpy(cont->insts, b->insts + next, sizeof(IrInst) * nrest);

  // The call's block now ends in a jump to the copied entry.
  b->ninsts = k;
  IrInst jmp = mk_inst(IR_JMP, IRT_I32);
  jmp.target[0] = nb[0];
  *ir_append(b, IR_JMP) = jmp;

  IrBlock *pad = call.target[1], *pad_rest = NULL, *pad_new = NULL;
  int pad_ptr = -1, pad_sel = -1;
  if (pad)
    pad_new = split_pad(pad, &pad_rest, &pad_ptr, &pad_sel);

  // Layout: the copies right after b, then the continuation.
  IrBlock **all = NULL;
  int nall = 0;
  for (int j = 0; j < nc; j++) {
    IrBlock *src = cf->blocks[j], *dst = nb[j];
    push_block(&all, &nall, dst);
    dst->cold = b->cold || src->cold;
    if (src->pad) {
      dst->pad = ir_copy_pad(src->pad);
      if (pad)
        eh_pad_add(dst->pad, pad->pad);
      dst->pad->cleanup |= call.terminates;
    }
    for (int q = 0; q < src->ninsts; q++) {
      IrInst *s = &src->insts[q];
      if (pad && q && s->op != IR_RES2 && s->op != IR_UNREACHABLE) {
        // After a call that had no landing pad.
        IrInst *p = &src->insts[q - 1 - (src->insts[q - 1].op == IR_RES2)];
        if (p->op == IR_CALL && !p->nothrow && !p->target[1]) {
          IrBlock *next = calloc(1, sizeof(IrBlock));
          ir_append(dst, IR_JMP)->target[0] = next;
          push_block(&all, &nall, next);
          next->cold = dst->cold;
          dst = next;
        }
      }
      IrInst *d = ir_append(dst, s->op);
      *d = *s;
      if (d->has_dst)
        d->dst = vmap[d->dst];
      if (d->a.kind == IRO_VREG)
        d->a.vreg = vmap[d->a.vreg];
      // A call's b is the result address of an aggregate result (IR_CALL
      // with aggr); the args are copied whole, so their aggr fields survive.
      if (d->b.kind == IRO_VREG)
        d->b.vreg = vmap[d->b.vreg];
      if (ir_has_addr(d)) {
        if (d->addr.kind == IRA_VREG)
          d->addr.vreg = vmap[d->addr.vreg];
        else if (d->addr.kind == IRA_SLOT)
          d->addr.slot = smap[d->addr.slot];
        if (d->addr.has_index)
          d->addr.index = vmap[d->addr.index];
      }
      if (d->nargs) {
        IrOperand *args = calloc(d->nargs, sizeof(IrOperand));
        memcpy(args, s->args, sizeof(IrOperand) * d->nargs);
        for (int a = 0; a < d->nargs; a++)
          if (args[a].kind == IRO_VREG)
            args[a].vreg = vmap[args[a].vreg];
        d->args = args;
      }
      for (int t = 0; t < 2; t++)
        if (d->target[t])
          d->target[t] = nb[callee_index(cf, d->target[t])];
      if (call.terminates && d->op == IR_CALL && !d->nothrow && !(s->target[1] && s->target[1]->pad->ntypes)) {
        d->target[1] = NULL;       // no cleanups on the way to std::terminate
        d->nothrow = d->terminates = true;
      }
      if (call.terminates && d->op == IR_RESUME)
        d->terminates = true;
      if (d->op == IR_CALL && !d->nothrow && !d->target[1]) {
        d->target[1] = pad;
        d->nothrow = call.nothrow;
      }
      if (d->op == IR_RESUME && pad && !d->terminates) {
        IrInst r = *d;
        dst->ninsts--;
        copy_operand(dst, IRT_I64, pad_ptr, r.a);
        copy_operand(dst, IRT_I32, pad_sel, r.b);
        ir_append(dst, IR_JMP)->target[0] = pad_rest;
        continue;
      }
      if (d->op == IR_PARAM && d->aggr) {
        // The slot gets a copy of the argument.
        IrAddr to = d->addr;
        int64_t size = d->aggr->size;
        *d = mk_inst(IR_ADDR, IRT_I64);
        d->has_dst = true;
        d->addr = to;
        d->addr.slot = smap[to.slot];
        d->dst = ir_new_vreg(f, IRT_I64, NULL);
        put_copy(f, dst, d->dst, call.args[s->imm], size);
      } else if (d->op == IR_RET && call.aggr) {
        IrOperand from = d->a;
        dst->ninsts--;
        put_copy(f, dst, call.b.vreg, from, call.aggr->size);
        ir_append(dst, IR_JMP)->target[0] = cont;
      } else if (d->op == IR_PARAM) {
        // The argument of the call, read at the entry of the copy.
        IrOperand arg = call.args[d->imm];
        if (arg.kind == IRO_VREG) {
          d->op = IR_MOV;
          d->a = arg;
        } else {
          d->op = IR_CONST;
          d->imm = arg.imm;
        }
      } else if (d->op == IR_RET) {
        if (d->has_a && call.has_dst) {
          d->op = IR_MOV;
          d->type = call.type;
          d->has_dst = true;
          d->dst = call.dst;
          d->has_a = false;
          if (im >= 0) {
            IrInst mv = mk_inst(IR_MOV, call.type);
            mv.has_dst = true;
            mv.dst = im;
            mv.a = d->b;
            d->b = (IrOperand){0};
            *ir_append(dst, IR_MOV) = mv;
          }
          IrInst jj = mk_inst(IR_JMP, IRT_I32);
          jj.target[0] = cont;
          *ir_append(dst, IR_JMP) = jj;
        } else {
          d->op = IR_JMP;
          d->has_a = false;
          d->target[0] = cont;
        }
      }
    }
  }

  int ncopy = nall;
  cont->cold = b->cold;
  if (pad_new)
    pad_new->cold = pad->cold;
  push_block(&all, &nall, cont);
  if (pad_new)
    push_block(&all, &nall, pad_new);
  int *ins_depth = calloc(nall, sizeof(int));
  for (int j = 0; j < nall; j++)
    ins_depth[j] = (*depth)[bi] + (j < ncopy);
  for (int j = 0; pad_new && j < f->nblocks; j++)
    if (f->blocks[j] == pad)
      ins_depth[nall - 1] = (*depth)[j];
  splice_blocks(f, bi, all, nall, ins_depth, depth);
}

// Cuts huge blocks into pieces, which ir_opt joins again: each call that is
// inlined copies the rest of its block.
static void cut_blocks(IrFunc *f) {
  enum { PIECE = 256, HUGE_BLOCK = 2048 };
  IrBlock **all = NULL;
  int n = 0;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    push_block(&all, &n, b);
    if (b->ninsts < HUGE_BLOCK)
      continue;
    IrInst *insts = b->insts;
    int total = b->ninsts, at = 0;
    b->insts = NULL;
    b->ninsts = b->cap = 0;
    while (at < total) {
      int end = total - at < 2 * PIECE ? total : at + PIECE;
      if (end < total && insts[end].op == IR_RES2)
        end++;
      for (; at < end; at++)
        *ir_append(b, insts[at].op) = insts[at];
      if (at == total)
        break;
      IrBlock *next = calloc(1, sizeof(IrBlock));
      next->cold = b->cold;
      next->loop_depth = b->loop_depth;
      ir_append(b, IR_JMP)->target[0] = next;
      push_block(&all, &n, next);
      b = next;
    }
    free(insts);
  }
  if (n == f->nblocks) {
    free(all);
    return;
  }
  f->blocks = all;
  f->nblocks = f->cap_blocks = n;
}

// The size of a recursive function with the bodies that it will take in.
static int full_size(IrFunc *f, IrLookup lookup) {
  int n = count_insts(f);
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      IrFunc *cf = in->op == IR_CALL && in->callee && in->callee != f->fn ? lookup(in->callee) : NULL;
      if (cf && !cf->fn->is_noinline && count_insts(cf) <= INLINE_SIZE_INLINE)
        n += count_insts(cf);
    }
  return n;
}

void ir_inline(IrFunc *f, IrLookup lookup, int level) {
  if (level < 1 || f->nblocks == 0)
    return;
  for (int s = 0; s < f->nslots; s++)
    f->slots[s].whole = false;     // for ir_sroa to look at again
  int budget = count_insts(f) * INLINE_GROWTH_PCT + INLINE_GROWTH_ADD;
  int cur = count_insts(f), self_size = 0;
  cut_blocks(f);
  int *depth = calloc(f->nblocks, sizeof(int));
  ir_mark_cold(f);
  bool *outer = is_const;        // lookup() inlines into the callees first
  int nouter = nis_const;
  bool *consts = calloc(f->nvregs + 1, sizeof(bool));
  int nconsts = f->nvregs;
  for (int i = 0; i < nconsts; i++)
    consts[i] = true;
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++)
      if (f->blocks[i]->insts[k].has_dst && f->blocks[i]->insts[k].op != IR_CONST)
        consts[f->blocks[i]->insts[k].dst] = false;
  // Blocks are visited in layout order; copies are inserted after the
  // block being visited, so they and the continuation get visited too.
  for (int bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = f->blocks[bi];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op != IR_CALL || !in->callee)
        continue;
      IrFunc *cf = lookup(in->callee);
      site_loop_depth = b->loop_depth;
      site_cold = b->cold;
      is_const = consts;
      nis_const = nconsts;
      if (!cf || !may_inline(f, cf, in, second_result(b, k) != NULL, depth[bi], level))
        continue;
      if (cf->fn == f->fn) {
        if (!self_size)
          self_size = full_size(cf, lookup);
        if (self_size > INLINE_SIZE_SELF)
          continue;
      }
      int csize = count_insts(cf);
      // Tiny callees (CPython/Cython helper macros as functions) are always
      // worth inlining; larger ones must fit the caller's growth budget.
      // A function called once is moved, not copied: no budget for it.
      if (csize > INLINE_SIZE_TINY && !cf->fn->is_always_inline && !once_mode &&
          cur + csize > budget)
        continue;
      inline_call(f, bi, k, cf, &depth);
      cur += csize;
      break;   // the rest of b is now in the continuation, visited later
    }
  }
  free(consts);
  is_const = outer;
  nis_const = nouter;
  ir_remove_unreachable(f);
}

// Inlines the callees marked called_once (a static function with one call
// site in the module), up to INLINE_SIZE_ONCE instructions in a loop and
// outside the growth budget: with its only call inlined, the out-of-line
// function has no reference left and is dropped, so the module does not grow. Run on a function as it is compiled, after the bottom-up inlining,
// so a called-once body never makes a small inline helper too big to be
// inlined into its own callers. A called-once body may contain calls to other
// called-once functions; the copies are visited too, so chains are flattened.
void ir_inline_once(IrFunc *f, IrLookup lookup, int level) {
  if (level < 2 || f->nblocks == 0)
    return;
  once_mode = true;
  ir_inline(f, lookup, level);
  once_mode = false;
}
