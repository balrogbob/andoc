// ir.c - IR construction helpers, CFG, verifier, printer, and the per-
// function driver of the optimizing backend. See ir.h.
#include "ir.h"
#include "insn.h"

static void *grow(void *p, int *cap, int need, size_t elem) {
  if (need <= *cap)
    return p;
  int n = *cap ? *cap : 8;
  while (n < need)
    n *= 2;
  p = realloc(p, elem * n);
  memset((char *)p + elem * *cap, 0, elem * (n - *cap));
  *cap = n;
  return p;
}

IrFunc *ir_new_func(Obj *fn) {
  IrFunc *f = calloc(1, sizeof(IrFunc));
  f->fn = fn;
  return f;
}

IrBlock *ir_new_block(IrFunc *f) {
  f->blocks = grow(f->blocks, &f->cap_blocks, f->nblocks + 1, sizeof(IrBlock *));
  IrBlock *b = calloc(1, sizeof(IrBlock));
  b->id = f->nblocks;
  f->blocks[f->nblocks++] = b;
  return b;
}

int ir_new_vreg(IrFunc *f, IrType t, char *name) {
  f->vregs = grow(f->vregs, &f->cap_vregs, f->nvregs + 1, sizeof(IrVreg));
  IrVreg *v = &f->vregs[f->nvregs];
  v->type = t;
  v->name = name;
  return f->nvregs++;
}

int ir_new_slot(IrFunc *f, int64_t size, int align, Obj *var) {
  f->slots = grow(f->slots, &f->cap_slots, f->nslots + 1, sizeof(IrSlot));
  IrSlot *s = &f->slots[f->nslots];
  s->size = size < 1 ? 1 : size;
  s->align = align < 1 ? 1 : align;
  s->var = var;
  s->whole = false;
  return f->nslots++;
}

bool ir_same_addr(const IrAddr *a, const IrAddr *b) {
  if (a->kind != b->kind || a->offset != b->offset || a->has_index != b->has_index)
    return false;
  if (a->has_index && (a->index != b->index || a->scale != b->scale))
    return false;
  switch (a->kind) {
  case IRA_VREG: return a->vreg == b->vreg;
  case IRA_SLOT: return a->slot == b->slot;
  case IRA_SYM: return a->sym == b->sym;
  }
  return false;
}

IrInst *ir_append(IrBlock *b, IrOp op) {
  if (b->ninsts == b->cap) {
    b->cap = b->cap ? b->cap * 2 : 4;
    b->insts = realloc(b->insts, sizeof(IrInst) * b->cap);
  }
  IrInst *in = &b->insts[b->ninsts++];
  memset(in, 0, sizeof(*in));
  in->op = op;
  in->dst = -1;
  return in;
}

bool ir_is_terminator(IrOp op) {
  return op == IR_JMP || op == IR_BR || op == IR_CBR || op == IR_RET || op == IR_UNREACHABLE ||
         op == IR_TRAP || op == IR_RESUME;
}

IrBlock *ir_unwind(IrBlock *b) {
  int k = b->ninsts - 2;
  if (k > 0 && b->insts[k].op == IR_RES2)
    k--;
  return k >= 0 && b->insts[k].op == IR_CALL ? b->insts[k].target[1] : NULL;
}

IrOperand ir_vreg_op(IrFunc *f, int vreg) {
  return (IrOperand){.kind = IRO_VREG, .vreg = vreg, .type = f->vregs[vreg].type};
}

IrOperand ir_imm_op(int64_t v, IrType t) {
  return (IrOperand){.kind = IRO_IMM, .imm = v, .type = t};
}

int ir_inst_def(IrInst *in) {
  return in->has_dst ? in->dst : -1;
}

int ir_inst_uses(IrInst *in, int **out, int max) {
  int n = 0;
#define USE(p) do { if (n < max) out[n] = (p); n++; } while (0)
  if (in->a.kind == IRO_VREG)
    USE(&in->a.vreg);
  if (in->b.kind == IRO_VREG)
    USE(&in->b.vreg);
  if (ir_has_addr(in) && in->addr.kind == IRA_VREG)
    USE(&in->addr.vreg);
  if (ir_has_addr(in) && in->addr.has_index)
    USE(&in->addr.index);
  if (ir_has_args(in))
    for (int i = 0; i < in->nargs; i++)
      if (in->args[i].kind == IRO_VREG)
        USE(&in->args[i].vreg);
#undef USE
  return n;
}

// --- CFG -----------------------------------------------------------------

static void add_pred(IrBlock *b, IrBlock *p) {
  if (b->npreds == b->cap_preds) {
    b->cap_preds = b->cap_preds ? 2 * b->cap_preds : 4;
    b->preds = realloc(b->preds, sizeof(IrBlock *) * b->cap_preds);
  }
  b->preds[b->npreds++] = p;
}

void ir_compute_edges(IrFunc *f) {
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    b->id = i;
    b->npreds = 0;
    b->nsuccs = 0;
    b->loop_depth = 0;
  }
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    if (b->ninsts == 0)
      continue;
    IrInst *t = &b->insts[b->ninsts - 1];
    int ns = (t->op == IR_JMP) ? 1 : (t->op == IR_BR || t->op == IR_CBR) ? 2 : 0;
    for (int k = 0; k < ns; k++) {
      IrBlock *s = t->target[k];
      if (k == 1 && s == t->target[0])
        break;
      b->succs[b->nsuccs++] = s;
      add_pred(s, b);
    }
    IrBlock *pad = ir_unwind(b);
    if (pad) {
      b->succs[b->nsuccs++] = pad;
      add_pred(pad, b);
    }
  }
}

void ir_compute_cfg(IrFunc *f) {
  ir_compute_edges(f);
  // Loop depth: the number of natural loops a block is in. Back edges are
  // found by a depth-first search from the entry (an edge to a block still on
  // the DFS stack); a loop's body is its header plus every block that reaches
  // one of its back edges' sources without passing through the header. This
  // does not depend on the layout order, which the layout pass changes.
  int nb = f->nblocks;
  if (nb == 0)
    return;
  int *state = calloc(nb, sizeof(int));        // 0 new, 1 on stack, 2 done
  int *stk = malloc(sizeof(int) * nb), *nxt = calloc(nb, sizeof(int));
  int *be = malloc(sizeof(int) * 2 * (2 * nb + 1)), nbe = 0;
  int sp = 0;
  stk[sp++] = 0;
  state[0] = 1;
  while (sp) {
    int u = stk[sp - 1];
    IrBlock *ub = f->blocks[u];
    if (nxt[u] < ub->nsuccs) {
      int w = ub->succs[nxt[u]++]->id;
      if (state[w] == 0) {
        state[w] = 1;
        stk[sp++] = w;
      } else if (state[w] == 1) {
        be[2 * nbe] = u;
        be[2 * nbe + 1] = w;
        nbe++;
      }
    } else {
      state[u] = 2;
      sp--;
    }
  }
  if (nbe > 0) {
    int *mark = malloc(sizeof(int) * nb);      // header id + 1 of the body being built
    for (int b = 0; b < nb; b++)
      mark[b] = 0;
    int *work = malloc(sizeof(int) * nb);
    for (int i = 0; i < nbe; i++) {
      int h = be[2 * i + 1];
      bool first = true;   // each header counts once, however many back edges
      for (int j = 0; j < i; j++)
        if (be[2 * j + 1] == h)
          first = false;
      if (!first)
        continue;
      int nw = 0, n = 0;
      mark[h] = h + 1;
      for (int j = i; j < nbe; j++) {
        if (be[2 * j + 1] != h)
          continue;
        int u = be[2 * j];
        if (mark[u] != h + 1) {
          mark[u] = h + 1;
          work[nw++] = u;
        }
      }
      for (; n < nw; n++) {
        IrBlock *x = f->blocks[work[n]];
        for (int k = 0; k < x->npreds; k++) {
          int p = x->preds[k]->id;
          if (mark[p] != h + 1 && state[p] != 0) {   // reachable blocks only
            mark[p] = h + 1;
            work[nw++] = p;
          }
        }
      }
      // A loop that can be entered past its header reaches back to the entry:
      // it is not a natural loop.
      if (h && mark[0] == h + 1)
        continue;
      f->blocks[h]->loop_depth++;
      for (n = 0; n < nw; n++)
        f->blocks[work[n]]->loop_depth++;
    }
    free(mark);
    free(work);
  }
  free(state);
  free(stk);
  free(nxt);
  free(be);
}

void ir_drop_unreachable(IrFunc *f) {
  if (f->nblocks == 0)
    return;
  bool *seen = calloc(f->nblocks, 1);
  IrBlock **stack = calloc(f->nblocks, sizeof(IrBlock *));
  int sp = 0;
  for (int i = 0; i < f->nblocks; i++)
    f->blocks[i]->id = i;
  stack[sp++] = f->blocks[0];
  seen[0] = true;
  while (sp) {
    IrBlock *b = stack[--sp];
    if (b->ninsts == 0)
      continue;
    IrInst *t = &b->insts[b->ninsts - 1];
    int ns = (t->op == IR_JMP) ? 1 : (t->op == IR_BR || t->op == IR_CBR) ? 2 : 0;
    for (int k = 0; k < ns; k++) {
      IrBlock *s = t->target[k];
      if (!seen[s->id]) {
        seen[s->id] = true;
        stack[sp++] = s;
      }
    }
    IrBlock *pad = ir_unwind(b);
    if (pad && !seen[pad->id]) {
      seen[pad->id] = true;
      stack[sp++] = pad;
    }
  }
  int n = 0;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    if (seen[i]) {
      f->blocks[n++] = b;
    } else {                           // its instructions are most of what it takes
      free(b->insts);
      b->insts = NULL;
      b->ninsts = b->cap = 0;
    }
  }
  f->nblocks = n;
  free(seen);
  free(stack);
  ir_compute_edges(f);
}

void ir_remove_unreachable(IrFunc *f) {
  ir_drop_unreachable(f);
  ir_compute_cfg(f);
}

// --- Printer -------------------------------------------------------------

static const char *op_names[IR_NUM_OPS] = {
  [IR_CONST] = "const", [IR_MOV] = "mov",
  [IR_ADD] = "add", [IR_SUB] = "sub", [IR_MUL] = "mul",
  [IR_SDIV] = "sdiv", [IR_UDIV] = "udiv", [IR_SREM] = "srem", [IR_UREM] = "urem",
  [IR_AND] = "and", [IR_OR] = "or", [IR_XOR] = "xor",
  [IR_SHL] = "shl", [IR_SAR] = "sar", [IR_SHR] = "shr",
  [IR_SMULH] = "smulh", [IR_UMULH] = "umulh",
  [IR_NEG] = "neg", [IR_NOT] = "not",
  [IR_FADD] = "fadd", [IR_FSUB] = "fsub", [IR_FMUL] = "fmul", [IR_FDIV] = "fdiv",
  [IR_FNEG] = "fneg", [IR_CMP] = "cmp",
  [IR_SEXT] = "sext", [IR_ZEXT] = "zext", [IR_TRUNC] = "trunc",
  [IR_SITOF] = "sitof", [IR_UITOF] = "uitof", [IR_FTOSI] = "ftosi", [IR_FTOUI] = "ftoui",
  [IR_FEXT] = "fext", [IR_FTRUNC] = "ftrunc", [IR_BITCAST] = "bitcast",
  [IR_LOAD] = "load", [IR_STORE] = "store", [IR_ADDR] = "addr",
  [IR_ALOAD] = "aload", [IR_ASTORE] = "astore", [IR_XCHG] = "xchg", [IR_RMW] = "rmw", [IR_CAS] = "cas",
  [IR_FENCE] = "fence", [IR_ENTER] = "enter", [IR_TLSADDR] = "tlsaddr",
  [IR_COPY] = "copy", [IR_ZERO] = "zero", [IR_CALL] = "call", [IR_PARAM] = "param",
  [IR_JMP] = "jmp", [IR_BR] = "br", [IR_CBR] = "cbr", [IR_RET] = "ret",
  [IR_UNREACHABLE] = "unreachable", [IR_TRAP] = "trap",
  [IR_ADDO] = "addo", [IR_SUBO] = "subo", [IR_MULO] = "mulo",
  [IR_CLZ] = "clz", [IR_CTZ] = "ctz", [IR_POPCNT] = "popcnt", [IR_BSWAP] = "bswap",
  [IR_VLOAD] = "vload", [IR_VSTORE] = "vstore", [IR_VSPLAT] = "vsplat", [IR_VBIN] = "vbin",
  [IR_VEXTRACT] = "vextract",
  [IR_RES2] = "res2", [IR_ASM] = "asm", [IR_ASMOUT] = "asmout", [IR_INSN] = "insn", [IR_CXMUL] = "cxmul", [IR_FPAIR] = "fpair", [IR_FPART] = "fpart",
  [IR_LPAD] = "lpad", [IR_RESUME] = "resume",
};

static const char *cond_names[] = {
  "eq", "ne", "slt", "sle", "sgt", "sge", "ult", "ule", "ugt", "uge",
  "feq", "fne", "flt", "fle", "fgt", "fge",
};

static const char *type_names[] = {"i32", "i64", "f32", "f64", "v128", "v256"};

static void print_vreg(IrFunc *f, int v, FILE *out) {
  fprintf(out, "%%%d", v);
  if (v >= 0 && v < f->nvregs) {
    IrLoc *l = &f->vregs[v].loc;
    if (l->kind == IRL_REG)
      fprintf(out, "{r%d}", l->reg);
    else if (l->kind == IRL_SPILL)
      fprintf(out, "{s%d}", l->slot);
    else if (l->kind == IRL_REMAT)
      fprintf(out, "{=}");
  }
}

static void print_operand(IrFunc *f, IrOperand *o, FILE *out) {
  if (o->kind == IRO_VREG)
    print_vreg(f, o->vreg, out);
  else if (o->kind == IRO_IMM)
    fprintf(out, "%lld", (long long)o->imm);
  else
    fprintf(out, "_");
}

static void print_addr(IrFunc *f, IrAddr *a, FILE *out) {
  fprintf(out, "[");
  if (a->kind == IRA_VREG)
    print_vreg(f, a->vreg, out);
  else if (a->kind == IRA_SLOT)
    fprintf(out, "slot%d", a->slot);
  else
    fprintf(out, "@%s", a->sym ? a->sym->name : "?");
  if (a->has_index) {
    fprintf(out, " + ");
    print_vreg(f, a->index, out);
    fprintf(out, "*%d", a->scale);
  }
  if (a->offset)
    fprintf(out, "%+lld", (long long)a->offset);
  fprintf(out, "]");
}

static void print_inst(IrFunc *f, IrInst *in, FILE *out) {
  fprintf(out, "    ");
  if (in->has_dst) {
    print_vreg(f, in->dst, out);
    fprintf(out, " = ");
  }
  fprintf(out, "%s", in->op < IR_NUM_OPS && op_names[in->op] ? op_names[in->op] : "?");
  if (in->op == IR_CMP || in->op == IR_CBR)
    fprintf(out, ".%s", cond_names[in->cond]);
  if (in->op == IR_ADDO || in->op == IR_SUBO || in->op == IR_MULO)
    fprintf(out, ".%s", in->is_signed ? "s" : "u");
  fprintf(out, ".%s", type_names[in->type]);
  if (in->op >= IR_VLOAD && in->op <= IR_VEXTRACT) {
    fprintf(out, " <%s x%d>", type_names[in->lane], irt_lanes(in->lane));
    if (in->op == IR_VBIN)
      fprintf(out, " %s", in->vop < IR_NUM_OPS && op_names[in->vop] ? op_names[in->vop] : "?");
    if (in->op == IR_VEXTRACT)
      fprintf(out, " lane %lld", (long long)in->imm);
  }
  switch (in->op) {
  case IR_VLOAD: case IR_VSTORE:
    fprintf(out, " ");
    print_addr(f, &in->addr, out);
    break;
  case IR_CONST:
    if (irt_is_fp(in->type))
      fprintf(out, " %.17g", in->fimm);
    else
      fprintf(out, " %lld", (long long)in->imm);
    break;
  case IR_SEXT: case IR_ZEXT:
    fprintf(out, " (%d bits of %s)", in->bits, type_names[in->from_type]);
    break;
  case IR_TRUNC: case IR_SITOF: case IR_UITOF: case IR_FTOSI: case IR_FTOUI:
  case IR_FEXT: case IR_FTRUNC: case IR_BITCAST:
    fprintf(out, " (from %s)", type_names[in->from_type]);
    break;
  case IR_RMW:
    fprintf(out, " %s", in->vop == IR_NOT ? "nand" : op_names[in->vop]);
    // fallthrough
  case IR_LOAD: case IR_STORE: case IR_ALOAD: case IR_ASTORE: case IR_XCHG: case IR_CAS:
    fprintf(out, " %s%d%s ", in->mem_signed ? "s" : "u", in->mem_size * 8,
            in->is_volatile ? " volatile" : "");
    print_addr(f, &in->addr, out);
    break;
  case IR_ADDR: case IR_TLSADDR:
    fprintf(out, " ");
    print_addr(f, &in->addr, out);
    break;
  case IR_COPY: case IR_ZERO:
    fprintf(out, " #%lld", (long long)in->imm);
    break;
  case IR_PARAM:
    fprintf(out, " #%lld", (long long)in->imm);
    if (in->aggr) {
      fprintf(out, " agg%d -> ", in->aggr->size);
      print_addr(f, &in->addr, out);
    }
    break;
  case IR_RET:
    if (in->aggr)
      fprintf(out, " agg%d", in->aggr->size);
    break;
  case IR_FPART:
    fprintf(out, " part %d", (int)in->imm);
    break;
  case IR_INSN:
    fprintf(out, " \"%s\"", in->insn->s.text);
    if (in->insn_mem) {
      fprintf(out, " ");
      print_addr(f, &in->addr, out);
    }
    // fallthrough
  case IR_ASM:
    fprintf(out, " (");
    for (int i = 0; i < in->nargs; i++) {
      if (i)
        fprintf(out, ", ");
      print_operand(f, &in->args[i], out);
    }
    fprintf(out, ")");
    break;
  case IR_ASMOUT: case IR_LPAD:
    fprintf(out, " #%d", (int)in->imm);
    break;
  case IR_CXMUL:
    fprintf(out, " part %d", (int)in->imm);
    // fallthrough
  case IR_CALL:
    fprintf(out, " %s%s(", in->callee ? "@" : "*", in->callee ? in->callee->name : "");
    for (int i = 0; i < in->nargs; i++) {
      if (i)
        fprintf(out, ", ");
      if (i == in->nfixed && in->variadic)
        fprintf(out, "... ");
      if (in->args[i].aggr)
        fprintf(out, "agg%d ", in->args[i].aggr->size);
      if (in->args[i].cx)
        fprintf(out, "cx ");
      print_operand(f, &in->args[i], out);
    }
    fprintf(out, ")");
    if (in->aggr)
      fprintf(out, " -> agg%d", in->aggr->size);
    if (in->target[1])
      fprintf(out, " unwind b%d", in->target[1]->id);
    break;
  default:
    break;
  }
  if (in->a.kind != IRO_NONE) {
    fprintf(out, " ");
    print_operand(f, &in->a, out);
  }
  if (in->b.kind != IRO_NONE) {
    fprintf(out, ", ");
    print_operand(f, &in->b, out);
  }
  if (in->op == IR_JMP || in->op == IR_BR || in->op == IR_CBR) {
    fprintf(out, " -> b%d", in->target[0]->id);
    if (in->op != IR_JMP)
      fprintf(out, ", b%d", in->target[1]->id);
    if (in->op == IR_CBR && in->hint)
      fprintf(out, in->hint > 0 ? " !likely" : " !unlikely");
  }
  fprintf(out, "\n");
}

void ir_print(IrFunc *f, FILE *out) {
  for (int i = 0; i < f->nblocks; i++)
    f->blocks[i]->id = i;
  fprintf(out, "function %s (%d vregs, %d slots)\n", f->fn ? f->fn->name : "?", f->nvregs,
          f->nslots);
  for (int i = 0; i < f->nslots; i++)
    fprintf(out, "  slot%d: size %lld align %d%s%s\n", i, (long long)f->slots[i].size,
            f->slots[i].align, f->slots[i].var ? " " : "",
            f->slots[i].var ? f->slots[i].var->name : "");
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    fprintf(out, "  b%d:", i);
    if (b->loop_depth)
      fprintf(out, "  ; loop depth %d", b->loop_depth);
    if (b->pad) {
      fprintf(out, "  ; landing pad:");
      for (int k = 0; k < b->pad->ntypes; k++)
        fprintf(out, " %d", b->pad->types[k]);
      if (b->pad->cleanup)
        fprintf(out, " cleanup");
    }
    fprintf(out, "\n");
    for (int k = 0; k < b->ninsts; k++)
      print_inst(f, &b->insts[k], out);
  }
}

// --- Verifier ------------------------------------------------------------

static IrFunc *verify_f;
static const char *verify_when;

static noreturn void vfail(IrBlock *b, int k, const char *msg) {
  fprintf(stderr, "IR verification failed %s: %s (b%d, instruction %d)\n", verify_when, msg,
          b ? b->id : -1, k);
  ir_print(verify_f, stderr);
  error("internal error: invalid IR in %s", verify_f->fn ? verify_f->fn->name : "?");
}

static void check_vreg(IrBlock *b, int k, int v) {
  if (v < 0 || v >= verify_f->nvregs)
    vfail(b, k, "vreg out of range");
}

static void check_operand(IrBlock *b, int k, IrOperand *o, IrType t, bool allow_imm) {
  if (o->kind == IRO_NONE)
    vfail(b, k, "missing operand");
  if (o->kind == IRO_IMM) {
    if (!allow_imm || irt_is_fp(t))
      vfail(b, k, "immediate not allowed here");
    return;
  }
  check_vreg(b, k, o->vreg);
  if (verify_f->vregs[o->vreg].type != t)
    vfail(b, k, "operand type mismatch");
}

static bool vec_vop_ok(IrOp vop, IrType lane) {
  bool fp = irt_is_fp(lane);
  switch (vop) {
  case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR:
  case IR_SHL: case IR_SAR: case IR_SHR:
    return !fp;
  case IR_MUL:
    return lane == IRT_I32;
  case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV:
    return fp;
  case IR_SITOF:
    return fp;
  case IR_SEXT: case IR_ZEXT:
    return lane == IRT_I64;
  default:
    return false;
  }
}

static void check_vector(IrFunc *f, IrBlock *b, int k, IrInst *in) {
  IrType lane = in->lane;
  if (lane != IRT_I32 && lane != IRT_I64 && lane != IRT_F32 && lane != IRT_F64)
    vfail(b, k, "vector instruction without a valid lane type");
  switch (in->op) {
  case IR_VLOAD:
    if (in->type != IRT_V128 || !in->has_dst)
      vfail(b, k, "vload must define a v128");
    break;
  case IR_VSTORE:
    check_operand(b, k, &in->a, IRT_V128, false);
    break;
  case IR_VSPLAT:
    if (in->type != IRT_V128)
      vfail(b, k, "vsplat must define a v128");
    check_operand(b, k, &in->a, lane, !irt_is_fp(lane));
    break;
  case IR_VBIN: {
    if (in->type != IRT_V128)
      vfail(b, k, "vbin must define a v128");
    if (!vec_vop_ok(in->vop, lane))
      vfail(b, k, "vbin operation not allowed for this lane type");
    check_operand(b, k, &in->a, IRT_V128, false);
    if (in->vop == IR_SHL || in->vop == IR_SAR || in->vop == IR_SHR) {
      if (in->b.kind != IRO_IMM || in->b.imm < 0 || in->b.imm >= irt_size(lane) * 8)
        vfail(b, k, "vector shift needs an immediate count below the lane width");
    } else if (in->vop == IR_SITOF) {
      if (in->b.kind != IRO_NONE)
        vfail(b, k, "vector int-to-float conversion takes one operand");
    } else if (in->vop == IR_SEXT || in->vop == IR_ZEXT) {
      if (in->b.kind != IRO_NONE || (in->imm != 0 && in->imm != 1))
        vfail(b, k, "vector extension takes one operand and a half (imm 0 or 1)");
    } else {
      check_operand(b, k, &in->b, IRT_V128, false);
    }
    break;
  }
  case IR_VEXTRACT:
    if (in->type != lane)
      vfail(b, k, "vextract result must have the lane type");
    check_operand(b, k, &in->a, IRT_V128, false);
    if (in->imm < 0 || in->imm >= irt_lanes(lane))
      vfail(b, k, "vextract lane out of range");
    break;
  default:
    break;
  }
  (void)f;
}

static bool v128_ok(IrOp op) {
  switch (op) {
  case IR_MOV: case IR_LOAD: case IR_STORE: case IR_CALL: case IR_PARAM: case IR_RET: case IR_ASMOUT:
  case IR_INSN: case IR_VLOAD: case IR_VSTORE: case IR_VSPLAT: case IR_VBIN: case IR_VEXTRACT:
    return true;
  default:
    return false;
  }
}

static void check_insn(IrBlock *b, int k, IrInst *in) {
  Insn *s = in->insn;
  int n = 0;
  if (s->kind != INSN_PURE ? !in->insn_mem : in->insn_mem && !s->mem_size)
    vfail(b, k, "memory of an instruction");
  for (int i = 0; i < s->nargs; i++) {
    AsmOperand *op = &s->s.ops[s->arg[i]];
    if (op->kind == AO_MEM || (i == s->nargs - 1 && in->insn_mem && s->kind == INSN_PURE))
      continue;
    for (int j = 0; j < s->nregs[s->arg[i]]; j++, n++) {
      if (n >= in->nargs)
        vfail(b, k, "too few operands of an instruction");
      IrOperand *o = &in->args[n];
      check_operand(b, k, o, o->type, true);
      if (irt_is_fp(o->type) != (op->cls == AC_FP))
        vfail(b, k, "operand of the wrong class");
    }
  }
  if (n != in->nargs)
    vfail(b, k, "too many operands of an instruction");
}

static bool live_into(IrFunc *f, IrBlock *b, int v);
static void verify_defs(IrFunc *f);
static void verify_unwind(IrFunc *f);

void ir_verify(IrFunc *f, const char *when) {
  verify_f = f;
  verify_when = when;
  if (f->nblocks == 0)
    vfail(NULL, -1, "no blocks");
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    b->id = i;
  }
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    if (b->ninsts == 0 || !ir_is_terminator(b->insts[b->ninsts - 1].op))
      vfail(b, b->ninsts, "block does not end in a terminator");
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (ir_is_terminator(in->op) && k != b->ninsts - 1)
        vfail(b, k, "terminator in the middle of a block");
      if (in->op == IR_PARAM && (i != 0))
        vfail(b, k, "param outside the entry block");
      if (irt_is_vec(in->type) && !v128_ok(in->op))
        vfail(b, k, "v128 type on a scalar instruction");
      if (in->aggr && in->has_dst)
        vfail(b, k, "aggregate call/param defines a vreg");
      if (in->op == IR_PARAM && in->aggr && in->addr.kind != IRA_SLOT)
        vfail(b, k, "aggregate param must store to a slot");
      if (in->op == IR_CALL && in->aggr) {
        if (in->b.kind != IRO_VREG)
          vfail(b, k, "aggregate call result needs an address vreg in b");
        else
          check_operand(b, k, &in->b, IRT_I64, false);
      }
      if (in->has_dst) {
        check_vreg(b, k, in->dst);
        bool flag_op = in->op == IR_CMP || in->op == IR_ADDO || in->op == IR_SUBO ||
                       in->op == IR_MULO;
        IrType want = flag_op ? IRT_I32 : in->type;
        if (f->vregs[in->dst].type != want)
          vfail(b, k, "dst type differs from instruction type (cmp: i32)");
      }
      for (int t = 0; t < 2; t++) {
        IrBlock *tg = in->target[t];
        if (!tg)
          continue;
        if (tg->id < 0 || tg->id >= f->nblocks || f->blocks[tg->id] != tg)
          vfail(b, k, "branch to a block that is not in the function");
      }
      switch (in->op) {
      case IR_ADD: case IR_SUB: case IR_MUL: case IR_SDIV: case IR_UDIV: case IR_SREM:
      case IR_UREM: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR:
      case IR_SMULH: case IR_UMULH:
        if (irt_is_fp(in->type))
          vfail(b, k, "integer op with fp type");
        check_operand(b, k, &in->a, in->type, false);
        check_operand(b, k, &in->b, in->type, true);
        break;
      case IR_ADDO: case IR_SUBO: case IR_MULO:
        if (irt_is_fp(in->type))
          vfail(b, k, "overflow check with fp type");
        if (!in->has_dst)
          vfail(b, k, "overflow check without dst");
        check_operand(b, k, &in->a, in->type, false);
        check_operand(b, k, &in->b, in->type, true);
        break;
      case IR_NEG: case IR_NOT: case IR_CLZ: case IR_CTZ: case IR_POPCNT: case IR_BSWAP:
        if (irt_is_fp(in->type))
          vfail(b, k, "integer op with fp type");
        check_operand(b, k, &in->a, in->type, false);
        break;
      case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV:
        if (!irt_is_fp(in->type))
          vfail(b, k, "fp op with integer type");
        check_operand(b, k, &in->a, in->type, false);
        check_operand(b, k, &in->b, in->type, false);
        break;
      case IR_FNEG:
        check_operand(b, k, &in->a, in->type, false);
        break;
      case IR_MOV:
        check_operand(b, k, &in->a, in->type, false);
        break;
      case IR_CMP:
      case IR_CBR:
        check_operand(b, k, &in->a, in->type, false);
        check_operand(b, k, &in->b, in->type, true);
        if ((in->cond >= IRC_FEQ) != irt_is_fp(in->type))
          vfail(b, k, "condition kind does not match operand type");
        if (in->op == IR_CMP && !in->has_dst)
          vfail(b, k, "cmp without dst");
        break;
      case IR_BR:
        if (in->a.kind != IRO_VREG)
          vfail(b, k, "br needs a vreg");
        check_vreg(b, k, in->a.vreg);
        if (irt_is_fp(f->vregs[in->a.vreg].type))
          vfail(b, k, "br needs an integer vreg");
        break;
      case IR_VSPLAT: case IR_VBIN: case IR_VEXTRACT:
        check_vector(f, b, k, in);
        break;
      case IR_INSN:
        check_insn(b, k, in);
        if (!in->insn_mem)
          break;
        // fallthrough
      case IR_LOAD: case IR_STORE: case IR_ADDR: case IR_VLOAD: case IR_VSTORE: case IR_TLSADDR:
      case IR_ALOAD: case IR_ASTORE: case IR_XCHG: case IR_RMW: case IR_CAS:
        if (in->op == IR_VLOAD || in->op == IR_VSTORE)
          check_vector(f, b, k, in);
        if (in->addr.kind == IRA_VREG) {
          check_vreg(b, k, in->addr.vreg);
          if (f->vregs[in->addr.vreg].type != IRT_I64)
            vfail(b, k, "address vreg must be i64");
        } else if (in->addr.kind == IRA_SLOT) {
          if (in->addr.slot < 0 || in->addr.slot >= f->nslots)
            vfail(b, k, "slot out of range");
        } else if (!in->addr.sym) {
          vfail(b, k, "symbol address without symbol");
        }
        if (in->addr.has_index) {
          check_vreg(b, k, in->addr.index);
          if (f->vregs[in->addr.index].type != IRT_I64)
            vfail(b, k, "index vreg must be i64");
          int sc = in->addr.scale;
          if (sc != 1 && sc != 2 && sc != 4 && sc != 8)
            vfail(b, k, "index scale must be 1, 2, 4 or 8");
        }
        if (in->op == IR_STORE)
          check_operand(b, k, &in->a, in->type, false);
        if (ir_is_atomic(in)) {
          if (in->addr.kind == IRA_SLOT)
            vfail(b, k, "atomic operation on a slot without its address");
          if (irt_is_fp(in->type) && in->op != IR_ALOAD)
            vfail(b, k, "atomic operation with fp type");
          if (in->op != IR_ALOAD)
            check_operand(b, k, &in->a, in->type, true);
          if (in->op == IR_CAS)
            check_operand(b, k, &in->b, in->type, true);
        }
        if (in->op == IR_TLSADDR && (in->addr.kind != IRA_SYM || in->addr.offset || in->addr.has_index))
          vfail(b, k, "tlsaddr of something else than a symbol");
        if (in->op != IR_ADDR && in->op != IR_TLSADDR && in->op < IR_VLOAD && in->op != IR_INSN && in->mem_size != 1 && in->mem_size != 2 &&
            in->mem_size != 4 && in->mem_size != 8 && (!irt_is_vec(in->type) || in->mem_size != irt_size(in->type)))
          vfail(b, k, "bad memory access size");
        if ((in->op == IR_ADDR || in->op == IR_TLSADDR) && in->type != IRT_I64)
          vfail(b, k, "addr must be i64");
        break;
      case IR_COPY: case IR_ZERO:
        check_operand(b, k, &in->a, IRT_I64, false);
        if (in->op == IR_COPY)
          check_operand(b, k, &in->b, IRT_I64, false);
        break;
      case IR_CALL:
        if (!in->callee)
          check_operand(b, k, &in->a, IRT_I64, false);
        for (int j = 0; j < in->nargs; j++) {
          IrOperand *o = &in->args[j];
          if (o->aggr && (o->kind != IRO_VREG || o->type != IRT_I64))
            vfail(b, k, "aggregate call argument must be an i64 address vreg");
          if (o->kind == IRO_VREG) {
            check_vreg(b, k, o->vreg);
            if (f->vregs[o->vreg].type != o->type)
              vfail(b, k, "call argument type mismatch");
          } else if (o->kind != IRO_IMM || irt_is_fp(o->type)) {
            vfail(b, k, "bad call argument");
          }
          if (o->cx) {
            if (j + 1 >= in->nargs || !o[1].cx || o[1].type != o->type || !irt_is_fp(o->type))
              vfail(b, k, "complex argument without its imaginary part");
            j++;
          }
        }
        break;
      case IR_RES2:
        if (k == 0 || b->insts[k - 1].op != IR_CALL || b->insts[k - 1].type != in->type ||
            !b->insts[k - 1].has_dst || !in->has_dst || !irt_is_fp(in->type))
          vfail(b, k, "second result without a call that returns it");
        break;
      case IR_ASM:
        for (int j = 0; j < in->nargs; j++)
          if (in->args[j].kind != IRO_NONE)
            check_operand(b, k, &in->args[j], in->args[j].type, true);
        break;
      case IR_ASMOUT:
        if (k == 0 || (b->insts[k - 1].op != IR_ASM && b->insts[k - 1].op != IR_INSN && b->insts[k - 1].op != IR_ASMOUT) || !in->has_dst)
          vfail(b, k, "result without its asm statement");
        break;
      case IR_CXMUL:
        if (!in->callee || in->nargs != 4 || !in->has_dst || !irt_is_fp(in->type))
          vfail(b, k, "bad complex multiplication");
        for (int j = 0; j < in->nargs; j++)
          check_operand(b, k, &in->args[j], in->type, false);
        break;
      case IR_FPAIR:
        if (in->type != IRT_F64)
          vfail(b, k, "fpair must define an f64");
        check_operand(b, k, &in->a, IRT_F32, false);
        check_operand(b, k, &in->b, IRT_F32, false);
        break;
      case IR_FPART:
        if (in->type != IRT_F32)
          vfail(b, k, "fpart must define an f32");
        check_operand(b, k, &in->a, IRT_F64, false);
        break;
      case IR_RET:
        if (in->aggr != f->ret_aggr)
          vfail(b, k, "aggregate return differs from the function's");
        if (in->aggr) {
          if (!in->has_a)
            vfail(b, k, "aggregate return without an address");
          check_operand(b, k, &in->a, IRT_I64, false);
          break;
        }
        if (in->has_a != f->has_ret)
          vfail(b, k, "return value presence differs from the function's");
        if (in->has_a)
          check_operand(b, k, &in->a, f->ret_type, false);
        if (f->ret_cx)
          check_operand(b, k, &in->b, f->ret_type, false);
        break;
      case IR_JMP:
        if (!in->target[0])
          vfail(b, k, "jmp without target");
        break;
      case IR_LPAD:
        if (!b->pad || !in->has_dst || in->type != (in->imm ? IRT_I32 : IRT_I64) ||
            (k > 0 && b->insts[k - 1].op != IR_LPAD))
          vfail(b, k, "misplaced landing pad value");
        break;
      case IR_RESUME:
        check_operand(b, k, &in->a, IRT_I64, false);
        check_operand(b, k, &in->b, IRT_I32, true);
        break;
      default:
        break;
      }
      if ((in->op == IR_BR || in->op == IR_CBR) && (!in->target[0] || !in->target[1]))
        vfail(b, k, "conditional branch without two targets");
    }
  }
  verify_defs(f);
  verify_unwind(f);
}

// See "Exceptions" in ir.h. The edges are up to date.
static void verify_unwind(IrFunc *f) {
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i], *pad = ir_unwind(b);
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op != IR_CALL || !in->target[1])
        continue;
      if (!pad || in->target[1] != pad || k < b->ninsts - 3)
        vfail(b, k, "a call with a landing pad does not end its block");
      if (in->nothrow || !pad->pad)
        vfail(b, k, "bad landing pad");
      IrInst *t = &b->insts[b->ninsts - 1];
      if (t->op != IR_UNREACHABLE && (t->op != IR_JMP || t->target[0]->npreds != 1 || t->target[0]->pad))
        vfail(b, k, "the block after a call with a landing pad has another predecessor");
      for (; k < b->ninsts - 1; k++) {
        int d = ir_inst_def(&b->insts[k]);
        if (d >= 0 && live_into(f, pad, d))
          vfail(b, k, "the result of a call is live in its landing pad");
      }
    }
    if (!b->pad)
      continue;
    if (i == 0)
      vfail(b, 0, "the entry is a landing pad");
    for (int p = 0; p < b->npreds; p++)
      if (ir_unwind(b->preds[p]) != b)
        vfail(b, 0, "a jump to a landing pad");
  }
}

// Whether v is read in b or after it before it is written.
static bool live_into(IrFunc *f, IrBlock *b, int v) {
  bool *seen = calloc(f->nblocks, 1), live = false;
  IrBlock **stack = calloc(f->nblocks, sizeof(IrBlock *));
  int sp = 0;
  seen[b->id] = true;
  stack[sp++] = b;
  while (sp && !live) {
    b = stack[--sp];
    bool def = false;
    for (int k = 0; k < b->ninsts && !live && !def; k++) {
      int *uses[64], n = ir_inst_uses(&b->insts[k], uses, 64);
      for (int u = 0; u < n && u < 64; u++)
        live |= *uses[u] == v;
      def = ir_inst_def(&b->insts[k]) == v;
    }
    for (int s = 0; s < b->nsuccs && !def; s++)
      if (!seen[b->succs[s]->id]) {
        seen[b->succs[s]->id] = true;
        stack[sp++] = b->succs[s];
      }
  }
  free(seen);
  free(stack);
  return live;
}

// Use-before-definition check: forward "possibly defined" dataflow. A use
// of a vreg that no path from the entry can have defined is a builder bug.
// The dataflow is about the vregs that some block uses before it defines
// them; for the others there is nothing to check.
static void verify_defs(IrFunc *f) {
  int nv = f->nvregs, ng = 0;
  ir_compute_edges(f);
  if (nv == 0)
    return;
  int *bit = calloc(nv, sizeof(int)), *mark = calloc(nv, sizeof(int));   // bit + 1; the last definer + 1
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      int *uses[64];
      int n = ir_inst_uses(&b->insts[k], uses, 64);
      for (int u = 0; u < n && u < 64; u++)
        if (mark[*uses[u]] != i + 1 && !bit[*uses[u]])
          bit[*uses[u]] = ++ng;
      int d = ir_inst_def(&b->insts[k]);
      if (d >= 0)
        mark[d] = i + 1;
    }
  }
  free(mark);
  if (ng == 0) {
    free(bit);
    return;
  }
  int w = ng / 64 + 1;
  uint64_t *defs = calloc((size_t)f->nblocks * w, 8), *out = calloc((size_t)f->nblocks * w, 8);
  uint64_t *cur = calloc(w, 8);
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      int d = ir_inst_def(&b->insts[k]);
      if (d >= 0)
        defs[(size_t)i * w + bit[d] / 64] |= 1ULL << (bit[d] % 64);
    }
  }
  bool *dirty = malloc(f->nblocks), changed = true;
  memset(dirty, 1, f->nblocks);
  while (changed) {
    changed = false;
    for (int i = 0; i < f->nblocks; i++) {
      if (!dirty[i])
        continue;
      dirty[i] = false;
      IrBlock *b = f->blocks[i];
      uint64_t *o = out + (size_t)i * w, diff = 0;
      memcpy(cur, defs + (size_t)i * w, 8 * w);
      for (int p = 0; p < b->npreds; p++)
        for (int k = 0; k < w; k++)
          cur[k] |= out[(size_t)b->preds[p]->id * w + k];
      for (int k = 0; k < w; k++) {
        diff |= cur[k] ^ o[k];
        o[k] = cur[k];
      }
      if (diff)
        for (int k = 0; k < b->nsuccs; k++) {
          dirty[b->succs[k]->id] = true;
          changed = true;
        }
    }
  }
  free(dirty);
  free(defs);
  // Blocks that cannot be reached from the entry are skipped: passes may
  // leave them behind until ir_remove_unreachable runs.
  bool *reach = calloc(f->nblocks, 1);
  IrBlock **stack = calloc(f->nblocks, sizeof(IrBlock *));
  int sp = 0;
  reach[0] = true;
  stack[sp++] = f->blocks[0];
  while (sp) {
    IrBlock *b = stack[--sp];
    for (int k = 0; k < b->nsuccs; k++)
      if (!reach[b->succs[k]->id]) {
        reach[b->succs[k]->id] = true;
        stack[sp++] = b->succs[k];
      }
  }
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    if (!reach[i])
      continue;
    memset(cur, 0, 8 * w);
    for (int p = 0; p < b->npreds; p++)
      for (int k = 0; k < w; k++)
        cur[k] |= out[(size_t)b->preds[p]->id * w + k];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      int *uses[64];
      int n = ir_inst_uses(in, uses, 64);
      for (int u = 0; u < n && u < 64; u++)
        if (bit[*uses[u]] && !(cur[bit[*uses[u]] / 64] & (1ULL << (bit[*uses[u]] % 64))))
          vfail(b, k, "vreg used before any definition can reach it");
      int d = ir_inst_def(in);
      if (d >= 0)
        cur[bit[d] / 64] |= 1ULL << (bit[d] % 64);
    }
  }
  free(bit);
  free(out);
  free(cur);
  free(reach);
  free(stack);
}

// --- Clone ---

EhPad *ir_copy_pad(EhPad *p) {
  EhPad *q = malloc(sizeof(EhPad));
  *q = *p;   // the list of types never changes
  return q;
}

IrFunc *ir_clone(IrFunc *src) {
  IrFunc *f = calloc(1, sizeof(IrFunc));
  *f = *src;
  f->blocks = calloc(src->nblocks ? src->nblocks : 1, sizeof(IrBlock *));
  f->cap_blocks = src->nblocks;
  for (int i = 0; i < src->nblocks; i++) {
    src->blocks[i]->id = i;
    IrBlock *b = calloc(1, sizeof(IrBlock));
    *b = *src->blocks[i];
    b->cap = b->ninsts ? b->ninsts : 1;
    b->insts = malloc(sizeof(IrInst) * b->cap);
    memcpy(b->insts, src->blocks[i]->insts, sizeof(IrInst) * b->ninsts);
    b->preds = NULL;
    b->npreds = b->cap_preds = 0;
    if (b->pad)
      b->pad = ir_copy_pad(b->pad);
    f->blocks[i] = b;
  }
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      for (int t = 0; t < 2; t++)
        if (in->target[t])
          in->target[t] = f->blocks[in->target[t]->id];
      if (in->nargs) {
        IrOperand *a = calloc(in->nargs, sizeof(IrOperand));
        memcpy(a, in->args, sizeof(IrOperand) * in->nargs);
        in->args = a;
      }
    }
  }
  f->vregs = calloc(src->nvregs ? src->nvregs : 1, sizeof(IrVreg));
  if (src->nvregs)
    memcpy(f->vregs, src->vregs, sizeof(IrVreg) * src->nvregs);
  f->cap_vregs = src->nvregs;
  f->slots = calloc(src->nslots ? src->nslots : 1, sizeof(IrSlot));
  if (src->nslots)
    memcpy(f->slots, src->slots, sizeof(IrSlot) * src->nslots);
  f->cap_slots = src->nslots;
  if (src->nparams) {
    f->param_types = calloc(src->nparams, sizeof(IrType));
    memcpy(f->param_types, src->param_types, sizeof(IrType) * src->nparams);
    if (src->param_aggr) {
      f->param_aggr = calloc(src->nparams, sizeof(Type *));
      memcpy(f->param_aggr, src->param_aggr, sizeof(Type *) * src->nparams);
    }
    if (src->param_cx) {
      f->param_cx = calloc(src->nparams, sizeof(bool));
      memcpy(f->param_cx, src->param_cx, sizeof(bool) * src->nparams);
    }
  }
  ir_compute_cfg(f);
  return f;
}

void ir_free(IrFunc *f) {
  for (int i = 0; i < f->nblocks; i++) {
    free(f->blocks[i]->insts);
    free(f->blocks[i]->preds);
    free(f->blocks[i]->pad);
    free(f->blocks[i]);
  }
  free(f->blocks);
  free(f->vregs);
  free(f->slots);
  free(f->packed);
  f->packed = NULL;
  f->blocks = NULL;
  f->vregs = NULL;
  f->slots = NULL;
  f->nblocks = f->cap_blocks = f->nvregs = f->cap_vregs = f->nslots = f->cap_slots = 0;
}

// Copies of an instruction share the list of arguments until this.
void ir_own_args(IrInst *in) {
  if (!in->nargs)
    return;
  IrOperand *args = malloc(sizeof(IrOperand) * in->nargs);
  memcpy(args, in->args, sizeof(IrOperand) * in->nargs);
  in->args = args;
}

// Gives back what f no longer needs: room in its arrays, and the numbers of
// registers and frame slots that no instruction has. What inlining and the
// passes leave is several times the rest, and a module keeps all its functions.
// The edges have to be computed again.
void ir_compact(IrFunc *f) {
  int *vmap = calloc(f->nvregs + 1, sizeof(int)), *smap = calloc(f->nslots + 1, sizeof(int));
  int **uses = NULL, cap = 0;
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < f->nblocks; i++)
      for (int k = 0; k < f->blocks[i]->ninsts; k++) {
        IrInst *in = &f->blocks[i]->insts[k];
        if (4 + in->nargs > cap)
          uses = realloc(uses, sizeof(int *) * (cap = 2 * (4 + in->nargs)));
        if (pass)
          ir_own_args(in);
        int n = ir_inst_uses(in, uses, cap);
        for (int u = 0; u < n; u++)
          if (pass)
            *uses[u] = vmap[*uses[u]];
          else
            vmap[*uses[u]] = 1;
        if (in->has_dst) {
          if (pass)
            in->dst = vmap[in->dst];
          else
            vmap[in->dst] = 1;
        }
        if (in->addr.kind == IRA_SLOT) {
          if (pass)
            in->addr.slot = smap[in->addr.slot];
          else
            smap[in->addr.slot] = 1;
        }
      }
    if (pass)
      break;
    int n = 0;
    for (int v = 0; v < f->nvregs; v++)
      if (vmap[v]) {
        f->vregs[n] = f->vregs[v];
        vmap[v] = n++;
      }
    f->nvregs = n;
    n = 0;
    for (int s = 0; s < f->nslots; s++)
      if (smap[s]) {
        f->slots[n] = f->slots[s];
        smap[s] = n++;
      }
    f->nslots = n;
  }
  free(vmap);
  free(smap);
  free(uses);
  f->cap_vregs = MAX(f->nvregs, 1);
  f->vregs = realloc(f->vregs, sizeof(IrVreg) * f->cap_vregs);
  f->cap_slots = MAX(f->nslots, 1);
  f->slots = realloc(f->slots, sizeof(IrSlot) * f->cap_slots);
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    b->cap = MAX(b->ninsts, 1);
    b->insts = realloc(b->insts, sizeof(IrInst) * b->cap);
    free(b->preds);
    b->preds = NULL;
    b->npreds = b->cap_preds = 0;
  }
}

// Most of an instruction is zero, and a big module has millions of them that
// wait for their turn. Packed, 8 bytes of zero take a bit, and others a byte
// that says which of them are not zero, and those.
static uint8_t *pack_buf;
static size_t pack_len, pack_cap;

static void pack_words(const void *data, size_t size) {
  size_t n = size / 8;
  if (pack_cap - pack_len < n * 9 + n / 8 + 1) {
    pack_cap = 2 * pack_cap + n * 9 + n / 8 + 1;
    pack_buf = realloc(pack_buf, pack_cap);
    if (!pack_buf)
      error("out of memory");
  }
  const uint8_t *p = data;
  uint8_t *q = pack_buf + pack_len;
  for (size_t i = 0; i < n; i += 8) {
    uint8_t *words = q++;
    *words = 0;
    for (size_t k = i; k < n && k < i + 8; k++) {
      uint64_t w;
      memcpy(&w, p + 8 * k, 8);
      if (!w)
        continue;
      *words |= 1 << (k - i);
      uint8_t *bytes = q++;
      *bytes = 0;
      for (int b = 0; w; b++, w >>= 8)
        if (w & 255) {
          *bytes |= 1 << b;
          *q++ = w & 255;
        }
    }
  }
  pack_len = q - pack_buf;
}

static const uint8_t *unpack_words(const uint8_t *q, void *data, size_t size) {
  size_t n = size / 8;
  uint8_t *p = data;
  for (size_t i = 0; i < n; i += 8) {
    int words = *q++;
    for (size_t k = i; k < n && k < i + 8; k++) {
      uint64_t w = 0;
      if (words >> (k - i) & 1)
        for (int bytes = *q++, b = 0; bytes; bytes >>= 1, b += 8)
          if (bytes & 1)
            w |= (uint64_t)*q++ << b;
      memcpy(p + 8 * k, &w, 8);
    }
  }
  return q;
}

void ir_pack(IrFunc *f) {
  _Static_assert(sizeof(IrInst) % 8 == 0 && sizeof(IrVreg) % 8 == 0, "packed by 8 bytes");
  if (f->packed)
    return;
  pack_len = 0;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    pack_words(b->insts, sizeof(IrInst) * b->ninsts);
    free(b->insts);
    b->insts = NULL;
    free(b->preds);
    b->preds = NULL;
    b->npreds = b->cap_preds = 0;
  }
  pack_words(f->vregs, sizeof(IrVreg) * f->nvregs);
  free(f->vregs);
  f->vregs = NULL;
  f->packed = malloc(pack_len + 1);
  if (!f->packed)
    error("out of memory");
  memcpy(f->packed, pack_buf, pack_len);
}

void ir_unpack(IrFunc *f) {
  if (!f->packed)
    return;
  const uint8_t *q = f->packed;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    b->cap = MAX(b->ninsts, 1);
    b->insts = xcalloc(b->cap, sizeof(IrInst));
    q = unpack_words(q, b->insts, sizeof(IrInst) * b->ninsts);
  }
  f->cap_vregs = MAX(f->nvregs, 1);
  f->vregs = xcalloc(f->cap_vregs, sizeof(IrVreg));
  unpack_words(q, f->vregs, sizeof(IrVreg) * f->nvregs);
  free(f->packed);
  f->packed = NULL;
}

// --- Frame slots -----------------------------------------------------------

static double *slot_weight;

static int by_weight(const void *p, const void *q) {
  int a = *(const int *)p, b = *(const int *)q;
  return slot_weight[a] != slot_weight[b] ? (slot_weight[a] < slot_weight[b] ? 1 : -1) : a - b;
}

int ir_slot_order(IrFunc *f, const bool *used, int *order) {
  double *w = calloc(f->nslots + 1, sizeof(double));
  int **uses = NULL, cap = 0;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if ((ir_has_addr(in) || (in->op == IR_PARAM && in->aggr)) && in->addr.kind == IRA_SLOT)
        w[in->addr.slot]++;
      if (in->has_dst && f->vregs[in->dst].loc.kind == IRL_SPILL)
        w[f->vregs[in->dst].loc.slot]++;
      if (4 + in->nargs > cap)
        uses = realloc(uses, sizeof(int *) * (cap = 2 * (4 + in->nargs)));
      int n = ir_inst_uses(in, uses, cap);
      for (int u = 0; u < n; u++)
        if (f->vregs[*uses[u]].loc.kind == IRL_SPILL)
          w[f->vregs[*uses[u]].loc.slot]++;
    }
  for (int v = 0; v < f->nvregs; v++)
    if (f->vregs[v].loc.kind == IRL_SPILL)
      w[f->vregs[v].loc.slot] += 0.01;
  int n = 0;
  for (int s = 0; s < f->nslots; s++)
    if (w[s] > 0 || used[s]) {
      w[s] /= MAX(f->slots[s].size, 8);
      order[n++] = s;
    }
  slot_weight = w;
  qsort(order, n, sizeof(int), by_weight);
  free(w);
  free(uses);
  return n;
}

// --- Driver --------------------------------------------------------------

// Per-module state: the IR as built (pristine, for inlining) and the set of
// functions handled here.
static HashMap built_ir;     // symbol name -> IrFunc* (as built)
static HashMap handled;      // symbol name -> (void *)1

// Bottom-up inlining. A callee is offered to its callers with its own calls
// already inlined and the result cleaned up (tail recursion, ir_inline,
// ir_optimize_early), so its size is measured the way it will be copied, and
// chains
// of small helpers (Py_TYPE inside Py_IS_TYPE inside PyObject_TypeCheck ...)
// are flattened whatever their depth, the way the depth limit alone cannot.
// Memoized per function; a function whose inlining is in progress (a call
// cycle) is offered as built. Afterwards nothing needs it as built.
static HashMap inlined_ir;   // symbol name -> IrFunc* (as built, then inlined)
static HashMap inlining;     // symbol name -> (void *)1 while in progress

static IrFunc *inlined_of(Obj *fn);
static bool only_once;       // mark_called_once() is done: only ir_inline_once() is to come

// Whether the linker may take another file's function of this name, which does
// something else. (Weak C++ inline functions and templates are the same everywhere.)
static bool may_be_replaced(Obj *fn) {
  return opt_cxx_version ? fn->is_weak_attr : fn->is_weak;
}

// The functions of inlined_ir that are not packed, oldest first: once they have
// more than IDLE_INSTS instructions, the oldest ones are packed until a caller
// wants them again. So nothing is packed in a module of ordinary size.
#define IDLE_INSTS 400000
static IrFunc **idle;
static int idle_head, idle_len, idle_cap;
static long idle_insts;

static long count_all_insts(IrFunc *f) {
  long n = 0;
  for (int i = 0; i < f->nblocks; i++)
    n += f->blocks[i]->ninsts;
  return n;
}

// f, which is not packed, is of use to callers that come later.
static void add_idle(IrFunc *f) {
  if (f->idle)
    return;
  if (idle_len == idle_cap) {
    if (idle_head)
      memmove(idle, idle + idle_head, sizeof(IrFunc *) * (idle_len - idle_head));
    idle_len -= idle_head;
    idle_head = 0;
    if (2 * idle_len >= idle_cap)
      idle = realloc(idle, sizeof(IrFunc *) * (idle_cap = 2 * idle_cap + 1024));
  }
  idle[idle_len++] = f;
  f->idle = true;
  idle_insts += count_all_insts(f);
  while (idle_insts > IDLE_INSTS && idle_head < idle_len - 1) {
    IrFunc *old = idle[idle_head++];
    idle_insts -= count_all_insts(old);
    old->idle = false;
    ir_pack(old);
  }
}

static void forget_idle(void) {
  while (idle_head < idle_len)
    idle[idle_head++]->idle = false;
  free(idle);
  idle = NULL;
  idle_head = idle_len = idle_cap = 0;
  idle_insts = 0;
}

static IrFunc *lookup_inlined(Obj *callee) {
  if (!callee || !callee->is_function)
    return NULL;
  if (may_be_replaced(callee) && !callee->is_always_inline)
    return NULL;
  if (!hashmap_get(&built_ir, callee->name))
    return NULL;
  IrFunc *f = inlined_of(callee);
  if (only_once) {
    if (!f->called_once)
      return NULL;
  } else if (hashmap_get(&inlining, callee->name)) {
    return f;
  } else if (ir_never_inlined(f)) {
    if (!f->idle)
      ir_pack(f);
    return NULL;
  }
  ir_unpack(f);
  add_idle(f);
  return f;
}

static IrFunc *inlined_of(Obj *fn) {
  IrFunc *done = hashmap_get(&inlined_ir, fn->name);
  if (done)
    return done;
  IrFunc *built = hashmap_get(&built_ir, fn->name);
  if (hashmap_get(&inlining, fn->name))
    return built;
  hashmap_put(&inlining, fn->name, (void *)1);
  IrFunc *f = ir_clone(built);
  ir_tail_recursion(f, opt_level);
  ir_verify(f, "after ir_tail_recursion");
  ir_inline(f, lookup_inlined, opt_level);
  ir_verify(f, "after ir_inline");
  opt_isa = fn->isa;
  ir_optimize_early(f, opt_level);
  ir_verify(f, "after ir_optimize_early");
  // Once inlined and cleaned up, a function may have lost what kept a call of itself
  // from being a loop: a variable in memory, or a destructor after the call.
  int nb = f->nblocks;
  ir_tail_recursion(f, opt_level);
  if (f->nblocks != nb) {
    ir_verify(f, "after the second ir_tail_recursion");
    ir_optimize_early(f, opt_level);
  }
  ir_compact(f);
  ir_verify(f, "after ir_compact");
  hashmap_delete(&inlining, fn->name);
  hashmap_put(&inlined_ir, fn->name, f);
  ir_free(built);
  return f;
}

bool ir_handled(Obj *fn) {
  return hashmap_get(&handled, fn->name) != NULL;
}

static bool emit_ir(IrFunc *f, ObjFile *out) {
  bool ok = target.arch == ARCH_ARM64 ? ir_emit_arm64(f, out) : ir_emit_x86_64(f, out);
  if (!ok && opt_dump_ir)
    fprintf(stderr, "; %s: emitter declined, direct backend\n", f->fn->name);
  return ok;
}

// Whether fn is emitted even if nothing in this file refers to it. A C++ inline
// function or template instantiation is not: each file that uses it has its own.
static bool is_kept_root(Obj *fn) {
  return fn->is_used_attr || fn->constructor_prio > 0 || fn->destructor_prio > 0 ||
         (!fn->is_static && (fn->is_root || !fn->is_inline));
}

// Whether the data o is emitted only if something kept refers to it.
static bool is_literal(Obj *o) {
  return o->is_static && !o->is_used_attr && !strncmp(o->name, ".L", 2);
}

static bool is_kept_on_use(Obj *o) {
  return !o->is_function && (o->emit_on_use || is_literal(o));
}

// What the module's kept functions and data refer to, transitively.
typedef struct {
  Obj *prog;
  HashMap objs;        // name -> Obj *
  HashMap index;       // name of a function with IR -> i + 1
  HashMap kept;        // names referred to
  int *work, nw;       // functions with IR that are kept and have not been seen to yet
  bool *queued;
  bool literals;       // all literals are kept
} Keep;

static void keep_obj_refs(Keep *k, Obj *o);

static void keep_name(Keep *k, char *name) {
  if (hashmap_get(&k->kept, name))
    return;
  hashmap_put(&k->kept, name, (void *)1);
  intptr_t i = (intptr_t)hashmap_get(&k->index, name);
  if (i) {
    if (!k->queued[i - 1]) {
      k->queued[i - 1] = true;
      k->work[k->nw++] = (int)(i - 1);
    }
    return;
  }
  Obj *o = hashmap_get(&k->objs, name);
  if (o)
    keep_obj_refs(k, o);
}

static void keep_obj_refs(Keep *k, Obj *o) {
  for (int r = 0; r < o->refs.len; r++)
    keep_name(k, o->refs.data[r]);
  for (Relocation *r = o->rel; r; r = r->next)
    keep_name(k, *r->label);
  if (o->alias_target)
    keep_name(k, o->alias_target);
  // The references of a function do not include literals.
  if (o->is_function && o->is_definition && !k->literals) {
    k->literals = true;
    for (Obj *l = k->prog; l; l = l->next)
      if (is_literal(l))
        keep_name(k, l->name);
  }
}

// What the IR of f refers to.
static void keep_ir_refs(Keep *k, IrFunc *f) {
  for (int b = 0; b < f->nblocks; b++) {
    IrBlock *bl = f->blocks[b];
    for (int j = 0; bl->pad && j < bl->pad->ntypes; j++)
      if (eh_type_obj(bl->pad->types[j]))
        keep_name(k, eh_type_obj(bl->pad->types[j])->name);
    for (int i = 0; i < bl->ninsts; i++) {
      IrInst *in = &bl->insts[i];
      if ((in->op == IR_CALL || in->op == IR_CXMUL) && in->callee)
        keep_name(k, in->callee->name);
      if (ir_has_addr(in) && in->addr.kind == IRA_SYM && in->addr.sym)
        keep_name(k, in->addr.sym->name);
    }
  }
}

static void keep_free(Keep *k) {
  free(k->objs.buckets);
  free(k->index.buckets);
  free(k->kept.buckets);
  free(k->work);
  free(k->queued);
}

// The roots, and what they refer to outside the IR.
static void keep_init(Keep *k, Obj *prog, Obj **fns, int nf) {
  memset(k, 0, sizeof(*k));
  k->prog = prog;
  for (Obj *o = prog; o; o = o->next)
    hashmap_put(&k->objs, o->name, o);
  k->work = calloc(nf ? nf : 1, sizeof(int));
  k->queued = calloc(nf ? nf : 1, sizeof(bool));
  for (int i = 0; i < nf; i++)
    hashmap_put(&k->index, fns[i]->name, (void *)(intptr_t)(i + 1));
  for (Obj *o = prog; o; o = o->next)
    if (o->is_function ? o->is_live && (o->alias_target || (o->is_definition && is_kept_root(o)))
                       : o->alias_target || !is_kept_on_use(o))
      keep_name(k, o->name);
}

// Inlines into the functions that will be emitted (inl[i] stays NULL for the
// others), and marks called_once (ir.h) on those static and inline ones that, after
// the bottom-up inlining, have exactly one call site among the functions that
// will be emitted, and no other reference. Emitted functions are found
// transitively from the roots (non-static, used, ctor/dtor, and whatever data
// or functions outside the IR reference); a static helper inlined everywhere
// is not emitted, so the calls inside its own body do not count. Counting
// after inlining matters: a helper called once from a small inline wrapper is
// copied into every caller of the wrapper, and is not called once at all.
static void mark_called_once(Obj *prog, Obj **fns, IrFunc **inl, int nf) {
  Keep keep;
  keep_init(&keep, prog, fns, nf);
  HashMap sites = {0};   // name -> call sites in kept functions; -1 with another reference
  while (keep.nw > 0) {
    int w = keep.work[--keep.nw];
    IrFunc *f = inl[w] = inlined_of(fns[w]);
    ir_unpack(f);
    keep_ir_refs(&keep, f);
    for (int b = 0; b < f->nblocks; b++)
      for (int k = 0; k < f->blocks[b]->ninsts; k++) {
        IrInst *in = &f->blocks[b]->insts[k];
        if ((in->op == IR_CALL || in->op == IR_CXMUL) && in->callee) {
          intptr_t c = (intptr_t)hashmap_get(&sites, in->callee->name);
          hashmap_put(&sites, in->callee->name, (void *)(c < 0 ? c : c + 1));
        } else if (ir_has_addr(in) && in->addr.kind == IRA_SYM && in->addr.sym) {
          hashmap_put(&sites, in->addr.sym->name, (void *)(intptr_t)-1);
        }
      }
    if (!ir_never_inlined(f))
      add_idle(f);
    else if (!f->idle)
      ir_pack(f);
  }
  // References from what is not in the IR.
  for (Obj *o = prog; o; o = o->next) {
    if (!hashmap_get(&keep.kept, o->name) || hashmap_get(&keep.index, o->name))
      continue;
    for (int r = 0; r < o->refs.len; r++)
      hashmap_put(&sites, o->refs.data[r], (void *)(intptr_t)-1);
    if (o->alias_target)
      hashmap_put(&sites, o->alias_target, (void *)(intptr_t)-1);
  }
  for (int i = 0; i < nf; i++)
    if (inl[i])
      inl[i]->called_once = !is_kept_root(fns[i]) && !fns[i]->is_noinline &&
                            (intptr_t)hashmap_get(&sites, fns[i]->name) == 1;
  free(sites.buckets);
  keep_free(&keep);
}

// Whether an exception can leave f, if the functions in `safe` let none out.
static bool lets_out(IrFunc *f, HashMap *safe) {
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if (in->op == IR_RESUME && !in->terminates)
        return true;
      if (in->op == IR_CALL && !in->nothrow && !(in->callee && hashmap_get(safe, in->callee->name)) &&
          !(in->target[1] && eh_catches_all(in->target[1]->pad)))
        return true;
    }
  return false;
}

// The functions that let no exception out, by name.
static HashMap nothrow_fns;

// Frees f from what would be done about an exception of one of those.
static void use_nothrow(IrFunc *f) {
  bool changed = false;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      if (in->op == IR_CALL && (!in->nothrow || in->terminates) && in->callee && hashmap_get(&nothrow_fns, in->callee->name)) {
        changed |= in->target[1] != NULL;
        in->target[1] = NULL;
        in->nothrow = true;
        in->terminates = false;
      }
    }
  if (changed) {
    ir_remove_unreachable(f);
    ir_verify(f, "after use_nothrow");
  }
}

static void mark_nothrow(Obj **fns, IrFunc **irs, int nf) {
  bool any = false;
  for (int i = 0; i < nf; i++)
    if (!may_be_replaced(fns[i])) {   // else another file's may be called
      hashmap_put(&nothrow_fns, fns[i]->name, (void *)1);
      any = true;
    }
  for (bool again = any; again;) {
    again = false;
    for (int i = nf - 1; i >= 0; i--)
      if (hashmap_get(&nothrow_fns, fns[i]->name) && lets_out(irs[i], &nothrow_fns)) {
        hashmap_delete(&nothrow_fns, fns[i]->name);
        again = true;
      }
  }
  for (int i = 0; i < nf; i++)
    use_nothrow(irs[i]);
}

// Optimizes the functions of k->work, and those that they refer to then.
// The later calls are for functions that nothing referred to until the emitter
// declined another one.
static void optimize_kept(Keep *k, Obj **fns, IrFunc **inl, IrFunc **irs, bool later) {
  while (k->nw > 0) {
    int i = k->work[--k->nw];
    IrFunc *f = inl[i];
    if (!f) {
      f = ir_build(fns[i], NULL);   // the first one was not kept
      if (!f)
        error("internal error: no IR for %s the second time", fns[i]->name);
      use_nothrow(f);
    } else if (f->called_once) {
      ir_unpack(f);
      f = ir_clone(f);              // its caller may want it yet
    } else {
      ir_unpack(f);
      ir_compute_cfg(f);
      inl[i] = NULL;
    }
    if (!later) {
      ir_inline_once(f, lookup_inlined, opt_level);
      ir_verify(f, "after ir_inline_once");
    }
    opt_isa = f->fn->isa;
    ir_vex(f);
    ir_optimize(f, opt_level);
    ir_verify(f, "after ir_optimize");
    ir_lower_complex_abi(f);
    ir_compact(f);
    ir_verify(f, "after ir_lower_complex_abi");
    irs[i] = f;
    keep_ir_refs(k, f);
    ir_pack(f);
  }
}

void ir_compile_module(Obj *prog, ObjFile *out) {
  memset(&built_ir, 0, sizeof(built_ir));
  memset(&handled, 0, sizeof(handled));
  memset(&inlined_ir, 0, sizeof(inlined_ir));
  memset(&inlining, 0, sizeof(inlining));
  memset(&nothrow_fns, 0, sizeof(nothrow_fns));
  int n = 0;
  for (Obj *fn = prog; fn; fn = fn->next)
    n++;
  Obj **fns = calloc(n ? n : 1, sizeof(Obj *));
  IrFunc **irs = calloc(n ? n : 1, sizeof(IrFunc *));
  int nf = 0;

  // 1. Build.
  for (Obj *fn = prog; fn; fn = fn->next) {
    if (!fn->is_function || !fn->is_definition || !fn->is_live || fn->alias_target)
      continue;
    const char *why = NULL;
    IrFunc *f = ir_build(fn, &why);
    if (!f) {
      if (opt_dump_ir)
        fprintf(stderr, "; %s: direct backend (%s)\n", fn->name, why ? why : "unsupported");
      continue;
    }
    ir_verify(f, "after ir_build");
    for (int b = 0; b < f->nblocks; b++) {     // they all stay until the last one is built
      IrBlock *bl = f->blocks[b];
      bl->cap = MAX(bl->ninsts, 1);
      bl->insts = realloc(bl->insts, sizeof(IrInst) * bl->cap);
    }
    hashmap_put(&built_ir, fn->name, f);
    fns[nf] = fn;
    irs[nf] = f;
    nf++;
  }

  if (opt_exceptions && opt_unwind_tables && !opt_non_call_exceptions)
    mark_nothrow(fns, irs, nf);

  // 2. Module passes, on copies (the built IR stays pristine for inlining
  //    into later functions), for the functions that will be emitted.
  IrFunc **inl = calloc(nf ? nf : 1, sizeof(IrFunc *));
  only_once = false;
  mark_called_once(prog, fns, inl, nf);
  only_once = true;
  forget_idle();
  for (int i = 0; i < nf; i++) {
    if (inl[i])
      continue;
    // Nothing refers to it once it is inlined.
    IrFunc *f = hashmap_get(&inlined_ir, fns[i]->name);
    hashmap_delete(&inlined_ir, fns[i]->name);
    ir_free(f ? f : irs[i]);
  }

  // 3. Optimization of what is still referred to. References come from the
  //    calls and symbol addresses in the optimized IR, and outside it from the
  //    recorded references of functions the old backend compiles, from data
  //    initializers, and from aliases.
  Keep keep;
  keep_init(&keep, prog, fns, nf);
  optimize_kept(&keep, fns, inl, irs, false);
  forget_idle();
  for (int i = 0; i < nf; i++)
    if (inl[i] && keep.queued[i])
      ir_free(inl[i]);

  // 4. Emission. An emitter may still decline a function; the old backend then
  //    compiles its AST, whose references (static callees the inliner absorbed,
  //    say) must be kept too. The functions that nothing keeps are dropped at
  //    the end.
  bool *done = calloc(nf ? nf : 1, sizeof(bool));
  for (bool again = true; again;) {
    again = false;
    for (int i = 0; i < nf; i++) {
      if (done[i] || !keep.queued[i])
        continue;
      done[i] = true;
      ir_unpack(irs[i]);
      if (opt_dump_ir)
        ir_print(irs[i], stderr);
      if (emit_ir(irs[i], out)) {
        hashmap_put(&handled, fns[i]->name, (void *)1);
      } else {
        again = true;
        keep_obj_refs(&keep, fns[i]);
        optimize_kept(&keep, fns, inl, irs, true);
      }
      ir_free(irs[i]);
    }
  }
  free(inl);
  for (Obj *o = prog; o; o = o->next) {
    if (!o->is_live || hashmap_get(&keep.kept, o->name) || !(o->is_function ? o->is_definition : is_kept_on_use(o)))
      continue;
    if (opt_dump_ir && o->is_function)
      fprintf(stderr, "; %s: dropped (no references left)\n", o->name);
    o->is_live = false;   // so emit_global_data emits no ctor entry etc.
    if (o->is_function)
      hashmap_put(&handled, o->name, (void *)1);
    else
      o->is_definition = false;
  }
  free(done);
  keep_free(&keep);
}

// Single function, no module passes (kept for tests and tools).
bool ir_compile_function(Obj *fn, ObjFile *out) {
  const char *why = NULL;
  IrFunc *f = ir_build(fn, &why);
  if (!f) {
    if (opt_dump_ir)
      fprintf(stderr, "; %s: direct backend (%s)\n", fn->name, why ? why : "unsupported");
    return false;
  }
  ir_verify(f, "after ir_build");
  ir_vex(f);
  ir_optimize(f, opt_level);
  ir_verify(f, "after ir_optimize");
  ir_lower_complex_abi(f);
  if (opt_dump_ir)
    ir_print(f, stderr);
  return emit_ir(f, out);
}
