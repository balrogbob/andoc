// ir_asm.c - asm statements in the optimizing backend (see ir.h, IR_ASM).
//
//   ir_asm_prep     before register allocation: finds constants for the
//                   operands that may be immediates, and what the addresses
//                   of memory operands are made of
//   ir_asm_assign   after it: chooses the registers of the operands
//   ir_asm_emit     the statement with the moves around it
//   ir_asm_stubs    at the end of the function: the way from the labels of
//                   asm goto to their blocks
//
// The register allocator does not know the operands' registers. It only keeps
// values that live across a statement out of the registers that it changes
// (ir_asm_avoid), so that asm_pick usually finds each operand in place and
// each result where it is wanted; otherwise there are moves.
#include "asm_stmt.h"
#include "ir.h"
#include <ctype.h>

typedef struct {
  // From ir_asm_prep.
  bool imm;          // the constant sym + val
  Obj *sym;          // of imm, or a memory operand relative to a symbol
  int64_t val;       // or the displacement of a memory operand
  int slot;          // memory operand in this frame slot, or -1
  int index;         // memory operand: argument with the index, or -1
  int scale;
  // From ir_asm_assign.
  int pick, ipick;   // in IrAsmPlan.pick: the operand or base; the index; or -1
  int tmp;           // a register operand that is in this frame slot instead, or -1
} Place;

struct IrAsmPlan {
  Place *op;         // per operand
  AsmPick *pick;
  int *parg;         // per pick: the argument with its value, or -1
  int *pout;         // per pick: the operand it is the result of, or -1
  int npick;
  uint32_t save[2];  // registers with other values, kept in frame slots meanwhile
  int save_slot[64];
  uint32_t used[2];  // all registers that change
};

static bool is_arm(void) { return target.arch == ARCH_ARM64; }

static bool blank(AsmStmt *s) { return !s->text[strspn(s->text, " \t\n;")]; }

bool ir_asm_writes_mem(IrInst *in) {
  AsmStmt *s = in->as->s;
  for (int i = 0; i < s->nout; i++)
    if (s->ops[i].kind == AO_MEM)
      return true;
  return s->clobber_mem;
}

// Whether the statement may go when none of its results is used.
bool ir_asm_removable(IrInst *in) { return !in->as->s->is_volatile && !ir_asm_writes_mem(in); }

// --- Constants and addresses ------------------------------------------------

typedef struct {
  IrFunc *f;
  IrInst **def;      // the only definition of a vreg, or NULL
  bool *entry;       // which is in the entry block
} Prep;

// v = sym + val, by unique definitions?
static bool constant(Prep *p, int v, Obj **sym, int64_t *val, int depth) {
  IrInst *d = p->def[v];
  if (!d || depth > 20)
    return false;
  int64_t k;
  switch (d->op) {
  case IR_CONST:
    if (irt_is_fp(d->type))
      return false;
    *sym = NULL;
    *val = d->type == IRT_I32 ? (int32_t)d->imm : d->imm;
    return true;
  case IR_MOV:
    return d->a.kind == IRO_VREG && constant(p, d->a.vreg, sym, val, depth + 1);
  case IR_ADDR:
    if (d->addr.has_index || d->addr.kind == IRA_SLOT)
      return false;
    if (d->addr.kind == IRA_SYM) {
      *sym = d->addr.sym;
      *val = d->addr.offset;
      return true;
    }
    if (!constant(p, d->addr.vreg, sym, val, depth + 1))
      return false;
    *val += d->addr.offset;
    return true;
  case IR_ADD:
  case IR_SUB:
    if (d->a.kind != IRO_VREG || !constant(p, d->a.vreg, sym, val, depth + 1))
      return false;
    if (d->b.kind == IRO_IMM) {
      k = d->b.imm;
    } else {
      Obj *s2;
      if (!constant(p, d->b.vreg, &s2, &k, depth + 1) || s2)
        return false;
    }
    *val += d->op == IR_ADD ? k : -k;
    if (d->type == IRT_I32)
      *val = (int32_t)*val;
    return true;
  case IR_SEXT: case IR_ZEXT: case IR_TRUNC:
    if (d->a.kind != IRO_VREG || !constant(p, d->a.vreg, sym, val, depth + 1) || *sym)
      return false;
    k = d->op == IR_TRUNC ? 32 : d->bits;
    if (k < 64)
      *val = d->op == IR_ZEXT ? *val & (((int64_t)1 << k) - 1) : (int64_t)((uint64_t)*val << (64 - k)) >> (64 - k);
    return true;
  default:
    return false;
  }
}

// Whether v has at instruction k of b the value that it had at its use by d.
static bool same_value(Prep *p, IrBlock *b, int k, IrInst *d, int v) {
  if (p->def[v] && p->entry[v])
    return true;      // (parameters above all)
  for (k--; k >= 0; k--) {
    if (&b->insts[k] == d)
      return true;
    if (ir_inst_def(&b->insts[k]) == v)
      return false;
  }
  return false;
}

typedef struct {
  int base, index, scale, slot;
  Obj *sym;
  int64_t off;
} Where;

// What the address in vreg w->base is made of.
static void address(Prep *p, IrBlock *b, int k, Where *w) {
  for (int depth = 0; depth < 20; depth++) {
    IrInst *d = p->def[w->base];
    if (!d)
      return;
    if (d->op == IR_MOV && d->a.kind == IRO_VREG && same_value(p, b, k, d, d->a.vreg)) {
      w->base = d->a.vreg;
    } else if (d->op == IR_ADD && d->a.kind == IRO_VREG && same_value(p, b, k, d, d->a.vreg)) {
      if (d->b.kind == IRO_IMM) {
        w->off += d->b.imm;
      } else if (w->index < 0 && !is_arm() && same_value(p, b, k, d, d->b.vreg)) {
        w->index = d->b.vreg;
        w->scale = 1;
        IrInst *s = p->def[w->index];
        if (s && s->op == IR_SHL && s->b.kind == IRO_IMM && s->b.imm < 4 && s->a.kind == IRO_VREG &&
            same_value(p, b, k, s, s->a.vreg)) {
          w->index = s->a.vreg;
          w->scale = 1 << s->b.imm;
        }
      } else {
        return;
      }
      w->base = d->a.vreg;
    } else if (d->op == IR_ADDR) {
      if (d->addr.has_index) {
        if (w->index >= 0 || is_arm() || d->addr.kind == IRA_SYM || !same_value(p, b, k, d, d->addr.index))
          return;
        if (d->addr.kind == IRA_VREG && !same_value(p, b, k, d, d->addr.vreg))
          return;
        w->index = d->addr.index;
        w->scale = d->addr.scale;
      }
      if (d->addr.kind == IRA_VREG) {
        if (!same_value(p, b, k, d, d->addr.vreg))
          return;
        w->base = d->addr.vreg;
        w->off += d->addr.offset;
        continue;
      }
      if (d->addr.kind == IRA_SYM && w->index >= 0)
        return;                  // rip-relative: no index
      w->slot = d->addr.kind == IRA_SLOT ? d->addr.slot : -1;
      w->sym = d->addr.kind == IRA_SYM ? d->addr.sym : NULL;
      w->off += d->addr.offset;
      w->base = -1;
      return;
    } else {
      return;
    }
  }
}

// The symbol is in this module or cannot be replaced by another one at run
// time, so that it is addressed directly (as the emitters do).
static bool direct_symbol(Obj *v) {
  return startswith(obj_symbol_name(v), ".L") || !target.pic ||
         (v->is_definition && (v->is_static || v->is_hidden || v->is_protected || exe_variable(v)));
}

// The furthest offset from the frame register for a memory operand on
// aarch64, that of a scaled load or store of its size, or of a pair.
static int64_t arm_reach(AsmOperand *op) {
  int size = MIN(MAX(op->size, 1), 8);
  return (strstr(op->constraint, "Ump") ? 63 : 4095) * size;
}

// What an offset beyond 255 must be a multiple of there.
static int arm_unit(AsmOperand *op) { return op->size >= 16 ? 16 : MAX(op->size, 1); }

static int64_t slots_size(IrFunc *f) {
  int64_t total = 0;
  for (int i = 0; i < f->nslots; i++)
    total += f->slots[i].size + 16;
  return total;
}

static void prep_inst(Prep *p, IrBlock *b, int k) {
  IrInst *in = &b->insts[k];
  AsmStmt *s = in->as->s;
  IrAsm *as = calloc(1, sizeof(IrAsm));    // clones of the statement share the old one
  *as = *in->as;
  in->as = as;
  as->plan = calloc(1, sizeof(struct IrAsmPlan));
  as->plan->op = calloc(s->nops + 1, sizeof(Place));
  IrOperand *args = malloc(sizeof(IrOperand) * (in->nargs + s->nops + 1));
  memcpy(args, in->args, sizeof(IrOperand) * in->nargs);
  in->args = args;
  for (int i = 0; i < s->nops; i++) {
    AsmOperand *op = &s->ops[i];
    Place *pl = &as->plan->op[i];
    pl->slot = pl->index = pl->pick = pl->ipick = pl->tmp = -1;
    if (as->arg[i] < 0)
      continue;
    IrOperand *a = &in->args[as->arg[i]];
    if (op->kind == AO_MEM) {
      if (a->kind != IRO_VREG)
        continue;
      Where w = {.base = a->vreg, .index = -1, .scale = 1, .slot = -1};
      address(p, b, k, &w);
      if (w.off != (int32_t)w.off || labs((long)w.off) > 0x7FFF0000)
        continue;
      if (!is_arm()) {
        if (w.base < 0 && w.sym && !direct_symbol(w.sym))
          continue;
      } else if (op->base_only) {
        continue;
      } else if (w.slot >= 0) {
        // Not through a register even if one had the address: a statement
        // before this one may have moved the stack with its frame register
        // (stack switching). The frame may still grow by spill slots.
        if (w.off < 0 || w.off + slots_size(p->f) + 256 > arm_reach(op))
          continue;
      } else if (w.base < 0 || w.off < 0 || w.off > 63 * MIN(MAX(op->size, 1), 8) || w.off % arm_unit(op)) {
        continue;
      }
      if (w.base >= 0)
        a->vreg = w.base;
      else
        *a = (IrOperand){.kind = IRO_NONE, .type = IRT_I64};
      if (w.index >= 0) {
        pl->index = in->nargs;
        in->args[in->nargs++] = ir_vreg_op(p->f, w.index);
      }
      pl->scale = w.scale;
      pl->slot = w.slot;
      pl->sym = w.sym;
      pl->val = w.off;
      continue;
    }
    if (op->is_out || !op->imm)
      continue;
    pl->imm = true;
    if (a->kind == IRO_IMM)
      pl->val = a->type == IRT_I32 ? (int32_t)a->imm : a->imm;
    else
      pl->imm = constant(p, a->vreg, &pl->sym, &pl->val, 0);
    if (op->size < 8 && op->ty->is_unsigned)
      pl->val &= ((int64_t)1 << 8 * op->size) - 1;
    if (pl->imm && !asm_imm_ok(op, pl->sym, pl->val))
      pl->imm = false;
    if (pl->imm)
      *a = (IrOperand){.kind = IRO_NONE, .type = a->type};
    else if (op->kind == AO_IMM)
      error_tok(op->tok, "impossible constraint in 'asm': the operand is not a constant that fits");
  }
}

void ir_asm_prep(IrFunc *f) {
  bool any = false;
  for (int b = 0; b < f->nblocks && !any; b++)
    for (int k = 0; k < f->blocks[b]->ninsts && !any; k++)
      any = f->blocks[b]->insts[k].op == IR_ASM;
  if (!any)
    return;
  Prep p = {f, calloc(f->nvregs + 1, sizeof(IrInst *)), calloc(f->nvregs + 1, sizeof(bool))};
  bool *multi = calloc(f->nvregs + 1, sizeof(bool));
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      int d = ir_inst_def(in);
      if (d < 0)
        continue;
      multi[d] |= p.def[d] != NULL;
      p.def[d] = in;
      p.entry[d] = b == 0;
    }
  for (int v = 0; v < f->nvregs; v++)
    if (multi[v])
      p.def[v] = NULL;
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++)
      if (f->blocks[b]->insts[k].op == IR_ASM)
        prep_inst(&p, f->blocks[b], k);
  // Constants and addresses that nothing reads now.
  int *uses = calloc(f->nvregs + 1, sizeof(int));
  int cap = 0, **ptrs = NULL;
  for (int pass = 0; pass < 2; pass++)
    for (int b = f->nblocks - 1; b >= 0; b--) {
      IrBlock *bl = f->blocks[b];
      int n = bl->ninsts;
      for (int k = bl->ninsts - 1; k >= 0; k--) {
        IrInst *in = &bl->insts[k];
        int nu = ir_inst_uses(in, ptrs, cap);
        if (nu > cap) {
          cap = 2 * nu;
          ptrs = realloc(ptrs, sizeof(int *) * cap);
          ir_inst_uses(in, ptrs, cap);
        }
        bool dead = pass && in->has_dst && !uses[in->dst] &&
                    (in->op == IR_CONST || in->op == IR_ADDR || in->op == IR_ADD || in->op == IR_MOV ||
                     in->op == IR_SHL);
        for (int i = 0; i < nu; i++)
          uses[*ptrs[i]] += pass ? -dead : 1;
        if (dead) {
          memmove(in, in + 1, sizeof(IrInst) * (n - k - 1));
          n--;
        }
      }
      bl->ninsts = n;
    }
  free(uses);
  free(ptrs);
  free(multi);
  free(p.def);
  free(p.entry);
}

// --- Registers ----------------------------------------------------------------

static uint32_t fixed_regs(AsmOperand *op) {
  if (op->kind != AO_REG || op->match >= 0 || op->list || __builtin_popcount(op->regs) != 1)
    return 0;
  return op->regs;
}

// The registers that no value should be in that lives across the statement.
void ir_asm_avoid(IrInst *in, uint32_t avoid[2]) {
  AsmStmt *s = in->as->s;
  avoid[0] = s->clobber[AC_INT];
  avoid[1] = s->clobber[AC_FP];
  for (int i = 0; i < s->nops; i++)
    if (s->ops[i].kind == AO_REG && s->ops[i].cls <= AC_FP)
      avoid[s->ops[i].cls] |= fixed_regs(&s->ops[i]);
}

// The only register that the value of argument a (or the result of operand
// out, with a < 0) can go to, or -1.
int ir_asm_wants(IrInst *in, int a, int out) {
  AsmStmt *s = in->as->s;
  for (int i = 0; i < s->nops; i++) {
    int j = s->ops[i].match >= 0 ? s->ops[i].match : i;
    uint32_t r = fixed_regs(&s->ops[j]);
    if (r && (a >= 0 ? in->as->arg[i] == a : i == out))
      return __builtin_ctz(r);
  }
  return -1;
}

// The argument whose value starts in the place of result r, or -1.
int ir_asm_tied(IrInst *in, IrInst *r) {
  AsmStmt *s = in->as->s;
  int out = (int)r->imm;
  if (out >= s->nops)
    return -1;
  if (s->ops[out].kind == AO_REG && in->as->arg[out] >= 0)
    return in->as->arg[out] + r->nfixed;
  for (int i = s->nout; i < s->nops; i++)
    if (s->ops[i].match == out && s->ops[i].kind == AO_REG)
      return in->as->arg[i] + r->nfixed;
  return -1;
}

int ir_asm_outs(IrBlock *b, int k) {
  int n = 0;
  while (k + 1 + n < b->ninsts && b->insts[k + 1 + n].op == IR_ASMOUT)
    n++;
  return n;
}

static IrInst *result_of(IrInst *in, int nout, int op, int part) {
  for (int j = nout; j > 0; j--)       // the last one, if two go to one variable
    if (in[j].imm == op && in[j].nfixed == part)
      return &in[j];
  return NULL;
}

static int pick_count(AsmPick *q) { return MAX(q->list, 1); }

static uint32_t pick_regs(AsmPick *q) { return (((uint32_t)1 << pick_count(q)) - 1) << q->reg; }

// The size of the value of vreg v in the frame.
static int frame_size(IrFunc *f, int v) { return MAX(irt_size(f->vregs[v].type), 8); }

// The bytes of a register of class c that may have to be kept.
static int kept_size(int c) { return !c ? 8 : !is_arm() && (opt_isa & ISA_AVX) ? 32 : 16; }

// busy: registers of values that live across the statement; owned: callee-saved
// registers that the function saves.
void ir_asm_assign(IrFunc *f, IrInst *in, int nout, const uint32_t busy[2], uint32_t owned[2]) {
  AsmStmt *s = in->as->s;
  struct IrAsmPlan *pl = in->as->plan;
  uint32_t clobber[AC_NUM] = {0}, bz[AC_NUM] = {busy[0], busy[1]}, own[AC_NUM] = {owned[0], owned[1]}, save[AC_NUM];
  // Also of an empty statement: such ones make a function save registers.
  clobber[AC_INT] = s->clobber[AC_INT];
  clobber[AC_FP] = s->clobber[AC_FP];
  if (is_arm()) {
    // x17 and x16 reach far frame slots in the moves around the statement. An
    // operand that must be in one of them can have it: after() stores it first,
    // with the help of the other.
    uint32_t keep = 3u << 16;
    for (int i = 0; i < s->nops; i++)
      if (s->ops[i].kind == AO_REG && s->ops[i].cls == AC_INT && keep == 3u << 16 &&
          (s->ops[i].regs == 1u << 16 || s->ops[i].regs == 1u << 17))
        keep &= ~s->ops[i].regs;
    bool far = slots_size(f) > 16000;
    for (int i = 0; i < s->nops && !far; i++)
      far = pl->op[i].slot >= 0 && slots_size(f) > 200;    // below the frame register it is 256 bytes
    if (far)
      clobber[AC_INT] |= keep;
  }
  pl->pick = calloc(2 * s->nops + 1, sizeof(AsmPick));
  pl->parg = calloc(2 * s->nops + 1, sizeof(int));
  pl->pout = calloc(2 * s->nops + 1, sizeof(int));
  for (int tries = 0;; tries++) {
    int n = 0;
    for (int i = 0; i < s->nops; i++) {
      AsmOperand *op = &s->ops[i];
      Place *o = &pl->op[i];
      if (o->imm || op->match >= 0 || (op->kind == AO_REG && op->regs == (uint32_t)1 << asm_sp() && op->cls == AC_INT))
        continue;
      for (int part = 0; part < 2; part++) {   // the operand or the base, then the index
        int a = part ? o->index : in->as->arg[i];
        for (int j = s->nout; !part && a < 0 && j < s->nops; j++)
          if (s->ops[j].match == i && op->kind == AO_REG)
            a = in->as->arg[j];
        bool mem = op->kind == AO_MEM;
        if (part ? a < 0 : mem && in->args[a].kind == IRO_NONE)
          continue;
        if (tries && op->mem_ok && !part) {
          if (o->tmp < 0)
            o->tmp = ir_new_slot(f, 16, 16, NULL);
          o->pick = -1;
          continue;
        }
        AsmPick q = {.cls = mem || op->kind == AO_FLAG ? AC_INT : op->cls, .allowed = op->regs,
                     .in = a >= 0, .out = !mem && op->is_out, .early = op->early,
                     .list = op->kind == AO_REG ? op->list : 0,
                     .in_reg = -1, .out_reg = -1, .in_id = -1};
        if (mem)
          q.allowed = is_arm() ? 0x1FFBFFFF : 0xFFEF;
        if (a >= 0 && in->args[a].kind == IRO_VREG) {
          IrLoc *l = &f->vregs[in->args[a].vreg].loc;
          if (q.list < 2)
            q.in_id = l->kind == IRL_REG ? l->reg : 64 + in->args[a].vreg;
          if (l->kind == IRL_REG) {
            q.in_reg = l->reg;
            q.in_dies = !(busy[q.cls] >> l->reg & 1);
          }
          for (int j = 1; j < q.list && q.in_reg >= 0; j++) {   // all of a list, or nothing
            l = &f->vregs[in->args[a + j].vreg].loc;
            if (l->kind != IRL_REG || l->reg != q.in_reg + j)
              q.in_reg = -1;
            else
              q.in_dies &= !(busy[q.cls] >> l->reg & 1);
          }
        }
        if (q.out) {
          IrInst *r = result_of(in, nout, i, 0);
          if (r && f->vregs[r->dst].loc.kind == IRL_REG)
            q.out_reg = f->vregs[r->dst].loc.reg;
        }
        *(part ? &o->ipick : &o->pick) = n;
        pl->parg[n] = a;
        pl->pout[n] = q.out ? i : -1;
        pl->pick[n++] = q;
      }
    }
    pl->npick = n;
    if (asm_pick(pl->pick, n, clobber, bz, own, save))
      break;
    if (tries)
      error_tok(s->tok, "'asm' operand has impossible constraints or there are not enough registers");
  }
  pl->used[0] = s->clobber[AC_INT];
  pl->used[1] = s->clobber[AC_FP];
  for (int i = 0; i < pl->npick; i++)
    pl->used[pl->pick[i].cls] |= pick_regs(&pl->pick[i]);
  for (int c = 0; c < 2; c++) {
    pl->save[c] = save[c] | (busy[c] & clobber[c]);
    for (int r = 0; r < 32; r++) {
      if (pl->save[c] >> r & 1)
        pl->save_slot[32 * c + r] = ir_new_slot(f, kept_size(c), c ? 16 : 8, NULL);
      if (pl->used[c] >> r & 1 && asm_callee_saved(c, r))
        owned[c] |= (uint32_t)1 << r;
    }
  }
}

// What the statement needs of the frame: adds the registers that it changes to
// used and marks its slots. Returns whether it has code of its own, which may
// push something below the stack pointer.
bool ir_asm_frame(IrInst *in, uint32_t used[2], bool *slot_used) {
  AsmStmt *s = in->as->s;
  struct IrAsmPlan *pl = in->as->plan;
  used[0] |= pl->used[0];
  used[1] |= pl->used[1];
  for (int i = 0; slot_used && i < s->nops; i++) {
    if (pl->op[i].slot >= 0)
      slot_used[pl->op[i].slot] = true;
    if (pl->op[i].tmp >= 0)
      slot_used[pl->op[i].tmp] = true;
  }
  for (int r = 0; slot_used && r < 64; r++)
    if (pl->save[r / 32] >> r % 32 & 1)
      slot_used[pl->save_slot[r]] = true;
  return !blank(s);
}

// Whether it calls something: x30 changes, or there is a call instruction,
// which expects an aligned stack.
bool ir_asm_calls(IrInst *in) {
  char *t = in->as->s->text;
  for (char *p = t; !is_arm() && (p = strstr(p, "call")); p++)
    if (p == t || !isalpha((unsigned char)p[-1]))
      return true;
  return is_arm() && in->as->s->clobber[AC_INT] >> 30 & 1;
}

// --- Emission -------------------------------------------------------------------

typedef struct Pending Pending;
struct Pending {
  Pending *next;
  IrInst *in;            // with its results after it
  int nout, id;
  AsmRefs refs;
  uint64_t join;         // the place after the statement
  IrBlock **direct;      // per label: the block it leads to, if nothing is between, or NULL
};
static Pending *pending;

static int scratch(void) { return is_arm() ? 16 : 0; }

static void flush(IrAsmEnv *e, ByteBuf *b, IrInst *in) { asm_emit_buf(e->obj, e->sec, b, in->as->s->tok); }

// Argument a into register reg of class cls, unless it is in a register.
static void load_arg(IrAsmEnv *e, ByteBuf *b, IrInst *in, int a, int cls, int reg) {
  IrOperand *o = &in->args[a];
  if (o->kind == IRO_IMM) {
    asm_const(b, reg, o->type == IRT_I32 ? (int32_t)o->imm : o->imm);
    return;
  }
  if (o->kind != IRO_VREG)
    return;
  IrLoc *l = &e->f->vregs[o->vreg].loc;
  if (l->kind == IRL_SPILL) {
    asm_load(b, cls, reg, cls == AC_FP ? frame_size(e->f, o->vreg) : 8, e->base, e->slot(l->slot));
  } else if (l->kind == IRL_REMAT) {
    flush(e, b, in);
    e->remat(o->vreg, reg);
  }
}

// The results to their places and the saved registers back.
static void after(IrAsmEnv *e, ByteBuf *b, IrInst *in, int nout) {
  AsmStmt *s = in->as->s;
  struct IrAsmPlan *pl = in->as->plan;
  AsmMove *mv = calloc(4 * pl->npick + 1, sizeof(AsmMove));
  int n = 0;
  for (int i = 0; i < pl->npick; i++)
    if (pl->pout[i] >= 0 && s->ops[pl->pout[i]].kind == AO_FLAG)
      asm_flag(b, &s->ops[pl->pout[i]], pl->pick[i].reg);
  for (int k = 0; k < 2 * pl->npick; k++) {
    int i = k % pl->npick, op = pl->pout[i], cls = pl->pick[i].cls;
    bool first = is_arm() && cls == AC_INT && pl->pick[i].reg >= 16 && pl->pick[i].reg <= 17;
    if (op < 0 || first != (k < pl->npick))
      continue;
    if (s->ops[op].kind == AO_FLAG && !is_arm())
      asm_extend8(b, pl->pick[i].reg);
    for (int j = 0; j < pick_count(&pl->pick[i]); j++) {
      IrInst *r = result_of(in, nout, op, j);
      if (!r)
        continue;
      IrLoc *l = &e->f->vregs[r->dst].loc;
      if (l->kind == IRL_SPILL)
        asm_store(b, cls, pl->pick[i].reg + j, frame_size(e->f, r->dst), e->base, e->slot(l->slot));
      else if (l->kind == IRL_REG)
        mv[n++] = (AsmMove){cls, l->reg, pl->pick[i].reg + j};
    }
  }
  asm_moves(b, mv, n);
  free(mv);
  for (int r = 0; r < 64; r++)
    if (pl->save[r / 32] >> r % 32 & 1)
      asm_load(b, r / 32, r % 32, kept_size(r / 32), e->base, e->slot(pl->save_slot[r]));
  for (int i = 0; i < s->nout; i++) {
    IrInst *r = pl->op[i].tmp >= 0 ? result_of(in, nout, i, 0) : NULL;
    if (!r)
      continue;
    IrLoc *l = &e->f->vregs[r->dst].loc;
    bool reg = l->kind == IRL_REG;
    if (!reg && l->kind != IRL_SPILL)
      continue;
    int size = frame_size(e->f, r->dst);
    if (reg)
      asm_load(b, s->ops[i].cls, l->reg, size, e->base, e->slot(pl->op[i].tmp));
    for (int k = 0; !reg && k < size; k += 8) {
      asm_load(b, AC_INT, scratch(), 8, e->base, e->slot(pl->op[i].tmp) + k);
      asm_store(b, AC_INT, scratch(), 8, e->base, e->slot(l->slot) + k);
    }
  }
}

// The flags "label k was taken": one is 1 (or none, with taken < 0).
static void set_taken(IrAsmEnv *e, ByteBuf *b, IrInst *in, int nout, Pending *p, int taken) {
  AsmStmt *s = in->as->s;
  for (int k = 0; k < s->nlabels; k++) {
    IrInst *r = result_of(in, nout, s->nops + k, 0);
    if (!r || p->direct[k])
      continue;
    IrLoc *l = &e->f->vregs[r->dst].loc;
    if (l->kind != IRL_REG && l->kind != IRL_SPILL)
      continue;
    int reg = l->kind == IRL_REG ? l->reg : scratch();
    asm_const(b, reg, k == taken);
    if (l->kind == IRL_SPILL)
      asm_store(b, AC_INT, reg, 8, e->base, e->slot(l->slot));
  }
}

// After the statement come branches on its "taken" flags. A flag that only
// this branch reads need not exist: the label leads straight to the target.
static void find_direct(IrFunc *f, IrBlock *b, int k, int nout, Pending *p) {
  AsmStmt *s = p->in->as->s;
  int at = k + 1 + nout;
  while (at == b->ninsts - 1 && b->insts[at].op == IR_BR && b->insts[at].a.kind == IRO_VREG) {
    IrInst *br = &b->insts[at];
    int v = br->a.vreg, label = -1, uses = 0;
    for (int j = 1; j <= nout; j++)
      if (p->in[j].dst == v && p->in[j].imm >= s->nops)
        label = (int)p->in[j].imm - s->nops;
    if (label < 0)
      break;
    for (int i = 0; i < f->nblocks; i++)
      for (int j = 0; j < f->blocks[i]->ninsts; j++) {
        int *few[8], **u = few, nu = ir_inst_uses(&f->blocks[i]->insts[j], few, 8);
        if (nu > 8) {
          u = malloc(sizeof(int *) * nu);
          ir_inst_uses(&f->blocks[i]->insts[j], u, nu);
        }
        for (int q = 0; q < nu; q++)
          uses += *u[q] == v;
        if (u != few)
          free(u);
      }
    if (uses != 1)
      break;
    p->direct[label] = br->target[0];
    br->op = IR_JMP;
    br->target[0] = br->target[1];
    br->a.kind = IRO_NONE;
    if (br->target[0]->id <= b->id)
      break;
    b = br->target[0];
    at = 0;
  }
}

// A frame place out of reach of a load: its address in a register that no vreg
// can have and the statement does not touch.
static void far_slot(IrAsmEnv *e, ByteBuf *b, IrInst *in, AsmLoc *l) {
  uint32_t *used = in->as->plan->used;
  int r = !(used[AC_INT] >> 17 & 1) ? 17 : 16;
  if (used[AC_INT] >> r & 1)
    error_tok(in->as->s->tok, "not enough registers for an operand of 'asm' in the large frame");
  used[AC_INT] |= (uint32_t)1 << r;
  asm_const(b, r, l->val);
  asm_outf(b, l->base == 31 ? "add x%d, sp, x%d\n" : "add x%d, x%d, x%d\n", r, l->base == 31 ? r : l->base, r);
  l->base = r;
  l->val = 0;
}

void ir_asm_emit(IrAsmEnv *e, IrBlock *blk, int k) {
  IrInst *in = &blk->insts[k];
  AsmStmt *s = in->as->s;
  struct IrAsmPlan *pl = in->as->plan;
  int nout = ir_asm_outs(blk, k);
  ByteBuf b = {0};
  Pending *p = calloc(1, sizeof(Pending));
  p->in = in;
  p->nout = nout;
  p->id = asm_new_id();
  p->direct = calloc(s->nlabels + 1, sizeof(IrBlock *));
  if (s->nlabels)
    find_direct(e->f, blk, k, nout, p);

  // Operands that stay in memory, and registers that are lent.
  for (int i = 0; i < s->nops; i++) {
    int a = in->as->arg[i], t = pl->op[s->ops[i].match >= 0 ? s->ops[i].match : i].tmp;
    if (t < 0 || a < 0 || s->ops[i].kind != AO_REG)
      continue;
    IrLoc *l = in->args[a].kind == IRO_VREG ? &e->f->vregs[in->args[a].vreg].loc : NULL;
    bool reg = l && l->kind == IRL_REG;
    int size = l ? frame_size(e->f, in->args[a].vreg) : 8;
    if (size > 8) {
      if (reg)
        asm_store(&b, AC_FP, l->reg, size, e->base, e->slot(t));
      for (int c = 0; !reg && c < size; c += 8) {
        asm_load(&b, AC_INT, scratch(), 8, e->base, e->slot(l->slot) + c);
        asm_store(&b, AC_INT, scratch(), 8, e->base, e->slot(t) + c);
      }
      continue;
    }
    if (!reg)
      load_arg(e, &b, in, a, AC_INT, scratch());
    asm_store(&b, reg ? s->ops[i].cls : AC_INT, reg ? l->reg : scratch(), 8, e->base, e->slot(t));
  }
  for (int r = 0; r < 64; r++)
    if (pl->save[r / 32] >> r % 32 & 1)
      asm_store(&b, r / 32, r % 32, kept_size(r / 32), e->base, e->slot(pl->save_slot[r]));

  // Values into their registers.
  AsmMove *mv = calloc(4 * pl->npick + 1, sizeof(AsmMove));
  int n = 0;
  for (int i = 0; i < pl->npick; i++)
    for (int j = 0; j < pick_count(&pl->pick[i]) && pl->parg[i] >= 0; j++) {
      IrOperand *a = &in->args[pl->parg[i] + j];
      if (a->kind == IRO_VREG && e->f->vregs[a->vreg].loc.kind == IRL_REG)
        mv[n++] = (AsmMove){pl->pick[i].cls, pl->pick[i].reg + j, e->f->vregs[a->vreg].loc.reg};
    }
  asm_moves(&b, mv, n);
  free(mv);
  for (int c = 1; c >= 0; c--)
    for (int i = 0; i < pl->npick; i++)
      for (int j = 0; j < pick_count(&pl->pick[i]) && pl->pick[i].cls == c && pl->parg[i] >= 0; j++)
        load_arg(e, &b, in, pl->parg[i] + j, c, pl->pick[i].reg + j);

  AsmLoc *loc = calloc(s->nops + 1, sizeof(AsmLoc));
  for (int i = 0; i < s->nops; i++) {
    AsmOperand *op = &s->ops[i];
    Place *o = &pl->op[i];
    AsmLoc *l = &loc[i];
    if (op->match >= 0) {
      *l = loc[op->match];
      continue;
    }
    *l = (AsmLoc){.kind = op->kind, .reg = asm_sp(), .base = -1, .index = -1};
    if (o->imm) {
      l->kind = AO_IMM;
      l->sym = o->sym;
      l->val = o->val;
    } else if (o->tmp >= 0) {
      l->kind = AO_MEM;
      l->base = e->base;
      l->val = e->slot(o->tmp);
    } else if (op->kind == AO_MEM) {
      l->sym = o->sym;
      l->val = o->val;
      if (o->pick >= 0)
        l->base = pl->pick[o->pick].reg;
      if (o->slot >= 0) {
        l->base = e->base;
        l->val += e->slot(o->slot);
        if (is_arm() && (l->val > arm_reach(op) || l->val < (strstr(op->constraint, "Ump") ? -8 * arm_unit(op) : -256) || (l->val > 255 && l->val % arm_unit(op))))
          far_slot(e, &b, in, l);
      }
      if (o->ipick >= 0) {
        l->index = pl->pick[o->ipick].reg;
        l->scale = o->scale;
      }
    } else if (o->pick >= 0) {
      l->reg = pl->pick[o->pick].reg;
    }
  }
  flush(e, &b, in);
  asm_emit(e->obj, e->sec, s, loc, &p->refs, p->id);
  free(loc);
  after(e, &b, in, nout);
  set_taken(e, &b, in, nout, p, -1);
  flush(e, &b, in);
  p->join = e->sec->data.len;
  if (s->nlabels) {
    p->next = pending;
    pending = p;
  }
}

void ir_asm_stubs(IrAsmEnv *e) {
  for (Pending *p = pending; p; p = p->next) {
    AsmStmt *s = p->in->as->s;
    for (int k = 0; k < s->nlabels; k++) {
      ByteBuf b = {0};
      after(e, &b, p->in, p->nout);
      set_taken(e, &b, p->in, p->nout, p, k);
      if (p->direct[k] && !b.len) {
        asm_bind_label(e->obj, &p->refs, p->id, k, e->sec, e->block_pos(p->direct[k]));
        continue;
      }
      asm_bind_label(e->obj, &p->refs, p->id, k, e->sec, e->sec->data.len);
      flush(e, &b, p->in);
      if (p->direct[k])
        e->jump_block(p->direct[k]);
      else
        e->jump_to(p->join);
    }
  }
  pending = NULL;
}
