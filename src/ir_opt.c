// ir_opt.c - IR optimizations (see ir.h).
//
// ir_optimize runs rounds of the passes below until nothing changes (at most
// OPT_MAX_ROUNDS, plus one per round with IV steps):
//
//   1. remove unreachable blocks, thread jumps through jump-only blocks,
//      merge a block into its only predecessor              (simplify_cfg)
//   2. availability of "facts" and a forward walk over every block that uses
//      them: copy and constant propagation (also into IRO_IMM operands),
//      address folding, constant folding, algebraic simplification,
//      redundant extension removal, constant branch folding and compare /
//      branch fusion                                        (walk_block)
//   3. dead code elimination by global liveness             (dce)
//   4. loop-invariant code motion                           (licm_step)
//      (level >= 2) wide immediates of a loop go to vregs in the preheader
//      (in the same step)
//   5. (level >= 2) redundant-load elimination and store-to-load forwarding
//      (mem_opt), and induction-variable strength reduction of affine i64
//      indexes into pointer IVs, one step per round          (iv_step)
//   6. once, before the rounds: division by constants (lower_const_divs);
//      once, at the end: loop rotation, so each iteration has one
//      conditional branch and no unconditional jump         (loop_rotate),
//      then the loop vectorizer (ir_vec.c)
//
// Why this is valid without SSA. A fact is one definition site whose result
// is a known function of a source at a later point:
//
//   FK_CONST  d = const k
//   FK_COPY   d = mov s
//   FK_ADDI   d = add s, k              (i64, k immediate)
//   FK_ADDR   d = addr [slot / sym / s + off]
//
// A fact is available at a point when, on every path from the entry, the last
// definition of d is that site and (for facts with a source s) s has not been
// redefined since. The analysis is a forward intersection over predecessors
// with the usual gen/kill transfer function (kill: every fact whose dst or
// source is redefined), started optimistically everywhere but the entry.
// Because the transfer functions are distributive, the result is the
// all-paths solution, so it holds for any CFG: loops, reassigned promoted
// locals and merges included. Two facts with the same dst are never both
// available (each would have to be the last definition on every path), so a
// lookup by destination is unambiguous.
//
// A use of d may be replaced by a use of s, a constant, or a folded address
// only where the fact is available, i.e. the value read is the same on every
// path. An instruction reads all its operands before it writes its result,
// so a rewritten operand never sees the instruction's own result. Every
// rewrite keeps the value of the instruction's result unchanged, so the fact
// bits computed before the walk remain true after it.
//
// Memory is never reordered: loads and stores keep their order and their
// volatile flag, and calls, copies and zeroing are never touched. Loads are
// removed only by dead code elimination (non-volatile loads whose results are
// not live) and by mem_opt (a non-volatile load whose value is already in a
// vreg on every path; see its section); stores are never removed.
//
// Indexed addresses (form_indexed below) and loop-invariant code motion
// (licm_step) are described at their definitions. The algebraic rules of
// simplify_int_bin, simplify_ext and fold_xor_cmp use local records (DefRec)
// that are valid only inside one block: a record is trusted while its source
// has not been redefined (the serial wser), and a block's epoch ends it.
#include "insn.h"
#include "ir.h"

#define OPT_MAX_ROUNDS 6
// New IVs per loop (pointer IVs and the shared counter): iv_loop makes no new
// IV in a loop that already has 1 + IV_NEW_MAX basic IVs.
#define IV_NEW_MAX 4
// Rounds with IV steps, per function.
#define IV_ROUNDS_MAX 64
// Rounds in which ir_sroa has split slots.
#define SROA_ROUNDS_MAX 8

// Host 128-bit integers for the magic-number and overflow arithmetic.
typedef unsigned __int128 u128;
#define OPT_TERM_HOPS 16

// Indexed addresses (IrAddr.has_index) are formed below. The emitters accept
// them for every base kind.
static const bool form_indexed = true;

typedef enum {
  FK_CONST, FK_COPY, FK_ADDI, FK_ADDR,
  FK_ADD2,   // d = add src, src2             (i64, two vregs)
  FK_SHL,    // d = shl src, imm              (i64, imm in 0..3: a scale 1..8)
} FactKind;

typedef struct {
  FactKind kind;
  int dst;
  int src;        // vreg whose redefinition kills the fact; -1 for none
  int src2;       // FK_ADD2: second source (also kills the fact); -1 otherwise
  IrType type;    // FK_CONST, FK_COPY: the value's type
  int64_t imm;    // FK_CONST (integer), FK_ADDI
  double fimm;    // FK_CONST (floating point)
  IrAddr addr;    // FK_ADDR
} Fact;

// Local definition record (Opt.dr).
typedef struct {
  int epoch;             // 0: no record
  IrOp op;               // see walk_inst
  int src;               // the vreg read
  int ser;               // wser[src] when the record was made
  int64_t imm;           // the immediate operand (canonical for type)
  IrCond cond;           // IR_CMP
  IrType type;           // the operand type
  bool exact;            // IR_SAR
} DefRec;

typedef struct {
  IrFunc *f;
  int nv;
  // All facts, by number. dst_list / src_list hold fact numbers in CSR form:
  // the facts with dst v are dst_list[dst_start[v] .. dst_start[v+1]).
  Fact *facts;
  int nfacts, cap_facts;
  int *dst_start, *dst_list;
  int *src_start, *src_list;
  // gen[base[b] + k]: the fact instruction k of block b generates, or -1.
  int *gen, *base;
  // Availability: per block (indexed by block id), w words each.
  int w;
  uint64_t *in, *out;
  uint64_t *cur;         // the state while walking one block
  // Local extension facts: vreg v holds the value of its low `ext_bits[v]`
  // bits extended by `ext_signed[v]`. Valid while ext_epoch[v] == epoch (one
  // epoch per block, so they never cross a block boundary).
  int *ext_epoch, *ext_bits;
  bool *ext_signed;
  int epoch;
  // Number of uses of each vreg in the whole function (start of a round).
  int *uses;
  int changes;
  // Local definition records (walk_inst), valid in the block of their epoch:
  // dr[d] describes d = xor src, imm or d = cmp cond src, imm (type, the
  // operand type). It holds while src has not been redefined since: the
  // serial wser[src] recorded in it is still current.
  DefRec *dr;
  int *wser;             // serial of the last definition of each vreg
  int tick;
  // b01_epoch[v] == epoch: v holds 0 or 1 at this point of the block.
  int *b01_epoch;
  // Whether every definition of v gives 0 or 1.
  bool *b01_all;
  // Where the instruction being walked may put one instruction before
  // itself (walk_block inserts it): see mul_bool.
  IrInst *pre;
  bool *has_pre;
  // Buffers of walk_block, for the longest block so far.
  bool *walk_keep, *walk_has;
  IrInst *walk_pre;
  int walk_cap;
} Opt;

// The optimization level of the current ir_optimize call (1 or more).
static int ir_opt_level = 1;

// Scratch buffer for ir_inst_uses pointers.
static int **use_buf;
static int use_cap;

static int inst_uses(IrInst *in, int ***out) {
  if (4 + in->nargs > use_cap) {
    use_cap = 2 * (4 + in->nargs);
    use_buf = realloc(use_buf, sizeof(int *) * use_cap);
  }
  *out = use_buf;
  return ir_inst_uses(in, use_buf, use_cap);
}

static IrOperand no_operand(void) {
  IrOperand o;
  memset(&o, 0, sizeof(o));
  return o;
}

static IrType vtype_of(Opt *o, int v) {
  return o->f->vregs[v].type;
}

// --- Bit sets --------------------------------------------------------------

static inline bool bget(const uint64_t *s, int j) { return (s[j >> 6] >> (j & 63)) & 1; }
static inline void bset(uint64_t *s, int j) { s[j >> 6] |= (uint64_t)1 << (j & 63); }
static inline void bclr(uint64_t *s, int j) { s[j >> 6] &= ~((uint64_t)1 << (j & 63)); }

// --- Value helpers ---------------------------------------------------------

// The canonical form of an integer of type t (see imm_of in ir_build.c): I32
// values are sign-extended from 32 bits.
static int64_t canon(IrType t, uint64_t r) {
  return t == IRT_I32 ? (int64_t)(int32_t)(uint32_t)r : (int64_t)r;
}

// Whether an integer immediate of type t fits the signed 32-bit field of an
// instruction (every I32 value does).
static bool imm_fits32(IrType t, int64_t x) {
  return t == IRT_I32 || (x >= -2147483647LL - 1 && x <= 2147483647LL);
}

// The value of x as an unsigned integer of type t.
static uint64_t uwide(IrType t, int64_t x) {
  return t == IRT_I32 ? (uint64_t)(uint32_t)x : (uint64_t)x;
}

// Arithmetic shift right of a 64-bit value (the shift is in range).
static int64_t sar64(int64_t x, int s) {
  return x < 0 ? ~((~x) >> s) : x >> s;
}

static bool is_pow2(uint64_t v) {
  return v && !(v & (v - 1));
}

static int log2u(uint64_t v) {
  int k = 0;
  while (v >>= 1)
    k++;
  return k;
}

static IrCond mirror_cond(IrCond c) {
  switch (c) {
  case IRC_SLT: return IRC_SGT;
  case IRC_SGT: return IRC_SLT;
  case IRC_SLE: return IRC_SGE;
  case IRC_SGE: return IRC_SLE;
  case IRC_ULT: return IRC_UGT;
  case IRC_UGT: return IRC_ULT;
  case IRC_ULE: return IRC_UGE;
  case IRC_UGE: return IRC_ULE;
  default: return c;   // EQ, NE
  }
}

// The condition whose truth is the negation of c (integer conditions only).
static IrCond inverse_cond(IrCond c) {
  switch (c) {
  case IRC_EQ: return IRC_NE;
  case IRC_NE: return IRC_EQ;
  case IRC_SLT: return IRC_SGE;
  case IRC_SGE: return IRC_SLT;
  case IRC_SLE: return IRC_SGT;
  case IRC_SGT: return IRC_SLE;
  case IRC_ULT: return IRC_UGE;
  case IRC_UGE: return IRC_ULT;
  case IRC_ULE: return IRC_UGT;
  case IRC_UGT: return IRC_ULE;
  default: return c;
  }
}

// Integer binary operation on constants. Returns false when the operation is
// undefined or not folded: division or remainder by zero, INT_MIN / -1, and
// shifts whose count is outside [0, width).
static bool eval_int_bin(IrOp op, IrType t, int64_t x, int64_t y, int64_t *r) {
  int w = t == IRT_I32 ? 32 : 64;
  uint64_t ux = (uint64_t)x, uy = (uint64_t)y;
  int64_t lo = t == IRT_I32 ? INT32_MIN : INT64_MIN;
  switch (op) {
  case IR_ADD: *r = canon(t, ux + uy); return true;
  case IR_SUB: *r = canon(t, ux - uy); return true;
  case IR_MUL: *r = canon(t, ux * uy); return true;
  case IR_AND: *r = canon(t, ux & uy); return true;
  case IR_OR: *r = canon(t, ux | uy); return true;
  case IR_XOR: *r = canon(t, ux ^ uy); return true;
  case IR_SHL:
    if (y < 0 || y >= w)
      return false;
    *r = canon(t, ux << y);
    return true;
  case IR_SHR:
    if (y < 0 || y >= w)
      return false;
    *r = canon(t, uwide(t, x) >> y);
    return true;
  case IR_SAR:
    if (y < 0 || y >= w)
      return false;
    *r = canon(t, (uint64_t)sar64(x, (int)y));
    return true;
  case IR_SDIV:
    if (y == 0 || (y == -1 && x == lo))
      return false;
    *r = canon(t, (uint64_t)(x / y));
    return true;
  case IR_SREM:
    if (y == 0 || (y == -1 && x == lo))
      return false;
    *r = canon(t, (uint64_t)(x % y));
    return true;
  case IR_UDIV:
    if (uwide(t, y) == 0)
      return false;
    *r = canon(t, uwide(t, x) / uwide(t, y));
    return true;
  case IR_UREM:
    if (uwide(t, y) == 0)
      return false;
    *r = canon(t, uwide(t, x) % uwide(t, y));
    return true;
  case IR_SMULH:   // high half of the 2w-bit product; folded for I32 only
    if (t != IRT_I32)
      return false;
    *r = canon(t, (uint64_t)(((int64_t)x * (int64_t)y) >> 32));
    return true;
  case IR_UMULH:
    if (t != IRT_I32)
      return false;
    *r = canon(t, (uwide(t, x) * uwide(t, y)) >> 32);
    return true;
  default:
    return false;
  }
}

// IR_ADDO / IR_SUBO / IR_MULO on constants: 1 when the exact result is
// outside the range of t (signed or unsigned, as the instruction says).
// The 32-bit cases are exact in 64 bits; the 64-bit cases use the builtins.
static int64_t eval_ovf(IrOp op, IrType t, bool sg, int64_t x, int64_t y) {
  bool ovf = false;
  if (t == IRT_I32) {
    if (sg) {
      int64_t r = op == IR_ADDO ? x + y : op == IR_SUBO ? x - y : x * y;
      ovf = r < INT32_MIN || r > INT32_MAX;
    } else {
      uint64_t a = uwide(t, x), b = uwide(t, y), r;
      if (op == IR_SUBO) {
        ovf = a < b;
      } else {
        r = op == IR_ADDO ? a + b : a * b;
        ovf = r > UINT32_MAX;
      }
    }
  } else if (sg) {
    int64_t r;
    if (op == IR_ADDO)
      ovf = __builtin_add_overflow((int64_t)x, (int64_t)y, &r);
    else if (op == IR_SUBO)
      ovf = __builtin_sub_overflow((int64_t)x, (int64_t)y, &r);
    else
      ovf = __builtin_mul_overflow((int64_t)x, (int64_t)y, &r);
  } else {
    uint64_t r;
    uint64_t a = (uint64_t)x, b = (uint64_t)y;
    if (op == IR_ADDO)
      ovf = __builtin_add_overflow(a, b, &r);
    else if (op == IR_SUBO)
      ovf = __builtin_sub_overflow(a, b, &r);
    else
      ovf = __builtin_mul_overflow(a, b, &r);
  }
  return ovf ? 1 : 0;
}

static bool eval_int_cmp(IrCond c, IrType t, int64_t x, int64_t y) {
  switch (c) {
  case IRC_EQ: return x == y;
  case IRC_NE: return x != y;
  case IRC_SLT: return x < y;
  case IRC_SLE: return x <= y;
  case IRC_SGT: return x > y;
  case IRC_SGE: return x >= y;
  case IRC_ULT: return uwide(t, x) < uwide(t, y);
  case IRC_ULE: return uwide(t, x) <= uwide(t, y);
  case IRC_UGT: return uwide(t, x) > uwide(t, y);
  case IRC_UGE: return uwide(t, x) >= uwide(t, y);
  default: return false;
  }
}

// Floating-point comparisons follow ir.h: NaN makes everything false except
// FNE (C's !=).
static bool eval_fp_cmp(IrCond c, double x, double y) {
  switch (c) {
  case IRC_FEQ: return x == y;
  case IRC_FNE: return x != y;
  case IRC_FLT: return x < y;
  case IRC_FLE: return x <= y;
  case IRC_FGT: return x > y;
  case IRC_FGE: return x >= y;
  default: return false;
  }
}

// F32 operations are performed in float, as the target does.
static bool eval_fp_bin(IrOp op, IrType t, double x, double y, double *r) {
  if (t == IRT_F32) {
    float a = (float)x, b = (float)y, q;
    switch (op) {
    case IR_FADD: q = a + b; break;
    case IR_FSUB: q = a - b; break;
    case IR_FMUL: q = a * b; break;
    case IR_FDIV: q = a / b; break;
    default: return false;
    }
    *r = (double)q;
    return true;
  }
  switch (op) {
  case IR_FADD: *r = x + y; return true;
  case IR_FSUB: *r = x - y; return true;
  case IR_FMUL: *r = x * y; return true;
  case IR_FDIV: *r = x / y; return true;
  default: return false;
  }
}

// --- Facts -----------------------------------------------------------------

static void add_fact(Opt *o, Fact fct) {
  if (o->nfacts == o->cap_facts) {
    o->cap_facts = o->cap_facts ? 2 * o->cap_facts : 64;
    o->facts = realloc(o->facts, sizeof(Fact) * o->cap_facts);
  }
  o->facts[o->nfacts++] = fct;
}

// Collects the facts of every instruction. A fact whose source is its own dst
// (d = mov d, d = add d, k) is not a fact: its source is killed by the same
// definition. An address fact is not recorded for an indexed address: its
// index vreg would be a second source that the fact does not track.
static void collect_facts(Opt *o) {
  IrFunc *f = o->f;
  int nb = f->nblocks, total = 0;
  for (int i = 0; i < nb; i++)
    total += f->blocks[i]->ninsts;
  o->nfacts = 0;
  o->gen = realloc(o->gen, sizeof(int) * (total + 1));
  o->base = realloc(o->base, sizeof(int) * (nb + 1));
  int pos = 0;
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    o->base[i] = pos;
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      o->gen[pos + k] = -1;
      if (!in->has_dst)
        continue;
      Fact fct;
      memset(&fct, 0, sizeof(fct));
      fct.dst = in->dst;
      fct.src = -1;
      fct.src2 = -1;
      bool ok = false;
      switch (in->op) {
      case IR_CONST:
        fct.kind = FK_CONST;
        fct.type = in->type;
        fct.imm = in->imm;
        fct.fimm = in->fimm;
        ok = true;
        break;
      case IR_MOV:
        if (in->a.kind == IRO_VREG && in->a.vreg != in->dst) {
          fct.kind = FK_COPY;
          fct.type = in->type;
          fct.src = in->a.vreg;
          ok = true;
        }
        break;
      case IR_ADD:
        if (in->type == IRT_I64 && in->a.kind == IRO_VREG && in->b.kind == IRO_IMM &&
            in->a.vreg != in->dst) {
          fct.kind = FK_ADDI;
          fct.type = IRT_I64;
          fct.src = in->a.vreg;
          fct.imm = in->b.imm;
          ok = true;
        } else if (in->type == IRT_I64 && in->a.kind == IRO_VREG && in->b.kind == IRO_VREG &&
                   in->a.vreg != in->dst && in->b.vreg != in->dst) {
          fct.kind = FK_ADD2;
          fct.type = IRT_I64;
          fct.src = in->a.vreg;
          fct.src2 = in->b.vreg;
          ok = true;
        }
        break;
      case IR_SHL:
      case IR_MUL:
        // A scaling: shl by k, or a multiplication by 2^k with k <= 3.
        if (in->type == IRT_I64 && in->a.kind == IRO_VREG && in->b.kind == IRO_IMM &&
            in->a.vreg != in->dst) {
          int64_t k = -1;
          if (in->op == IR_SHL && in->b.imm >= 0 && in->b.imm <= 3)
            k = in->b.imm;
          else if (in->op == IR_MUL && in->b.imm >= 1 && in->b.imm <= 8 && is_pow2((uint64_t)in->b.imm))
            k = log2u((uint64_t)in->b.imm);
          if (k >= 0) {
            fct.kind = FK_SHL;
            fct.type = IRT_I64;
            fct.src = in->a.vreg;
            fct.imm = k;
            ok = true;
          }
        }
        break;
      case IR_ADDR:
        if (in->addr.kind == IRA_VREG && in->addr.vreg == in->dst)
          break;
        if (in->addr.has_index)
          break;
        fct.kind = FK_ADDR;
        fct.type = IRT_I64;
        fct.addr = in->addr;
        fct.src = in->addr.kind == IRA_VREG ? in->addr.vreg : -1;
        ok = true;
        break;
      default:
        break;
      }
      if (ok) {
        o->gen[pos + k] = o->nfacts;
        add_fact(o, fct);
      }
    }
    pos += b->ninsts;
  }
  // CSR lists by dst and by source (a fact with two sources is listed under
  // both; the same fact may be listed twice under one vreg, which is harmless).
  int nv = o->nv;
  o->dst_start = calloc(nv + 1, sizeof(int));
  o->src_start = calloc(nv + 1, sizeof(int));
  o->dst_list = realloc(o->dst_list, sizeof(int) * (o->nfacts + 1));
  o->src_list = realloc(o->src_list, sizeof(int) * (2 * o->nfacts + 1));
  for (int j = 0; j < o->nfacts; j++) {
    o->dst_start[o->facts[j].dst + 1]++;
    if (o->facts[j].src >= 0)
      o->src_start[o->facts[j].src + 1]++;
    if (o->facts[j].src2 >= 0)
      o->src_start[o->facts[j].src2 + 1]++;
  }
  for (int v = 0; v < nv; v++) {
    o->dst_start[v + 1] += o->dst_start[v];
    o->src_start[v + 1] += o->src_start[v];
  }
  int *dfill = calloc(nv + 1, sizeof(int)), *sfill = calloc(nv + 1, sizeof(int));
  for (int j = 0; j < o->nfacts; j++) {
    int d = o->facts[j].dst;
    o->dst_list[o->dst_start[d] + dfill[d]++] = j;
    int s = o->facts[j].src;
    if (s >= 0)
      o->src_list[o->src_start[s] + sfill[s]++] = j;
    s = o->facts[j].src2;
    if (s >= 0)
      o->src_list[o->src_start[s] + sfill[s]++] = j;
  }
  free(dfill);
  free(sfill);
}

// Clears the facts that a redefinition of v kills.
static void kill_vreg(Opt *o, uint64_t *s, int v) {
  for (int q = o->dst_start[v]; q < o->dst_start[v + 1]; q++)
    bclr(s, o->dst_list[q]);
  for (int q = o->src_start[v]; q < o->src_start[v + 1]; q++)
    bclr(s, o->src_list[q]);
}

// The fact with dst v that is available in the current state, or -1.
static int avail(Opt *o, int v) {
  if (v < 0 || v >= o->nv)
    return -1;
  for (int q = o->dst_start[v]; q < o->dst_start[v + 1]; q++)
    if (bget(o->cur, o->dst_list[q]))
      return o->dst_list[q];
  return -1;
}

// Transfer function of one block over the availability bit set s.
static void transfer_block(Opt *o, IrBlock *b, uint64_t *s) {
  int base = o->base[b->id];
  for (int k = 0; k < b->ninsts; k++) {
    IrInst *in = &b->insts[k];
    if (in->has_dst)
      kill_vreg(o, s, in->dst);
    int g = o->gen[base + k];
    if (g >= 0)
      bset(s, g);
  }
}

// Forward all-paths availability. The entry starts with nothing available;
// every other block starts with everything available (the optimistic top),
// and the sets only shrink, so the iteration terminates.
static void compute_avail(Opt *o) {
  IrFunc *f = o->f;
  int nb = f->nblocks, w = o->w;
  o->in = calloc((size_t)nb * w, sizeof(uint64_t));
  o->out = malloc((size_t)nb * w * sizeof(uint64_t));
  memset(o->out, 0xff, (size_t)nb * w * sizeof(uint64_t));
  bool *dirty = malloc(nb), changed = true;   // blocks with a new input
  memset(dirty, 1, nb);
  while (changed) {
    changed = false;
    for (int i = 0; i < nb; i++) {
      if (!dirty[i])
        continue;
      dirty[i] = false;
      IrBlock *b = f->blocks[i];
      uint64_t *in = o->in + (size_t)i * w;
      if (i == 0 || b->npreds == 0) {
        memset(in, 0, sizeof(uint64_t) * w);
      } else {
        memset(in, 0xff, sizeof(uint64_t) * w);
        for (int p = 0; p < b->npreds; p++) {
          uint64_t *po = o->out + (size_t)b->preds[p]->id * w;
          for (int q = 0; q < w; q++)
            in[q] &= po[q];
        }
      }
      memcpy(o->cur, in, sizeof(uint64_t) * w);
      transfer_block(o, b, o->cur);
      uint64_t *out = o->out + (size_t)i * w;
      if (memcmp(out, o->cur, sizeof(uint64_t) * w)) {
        memcpy(out, o->cur, sizeof(uint64_t) * w);
        for (int q = 0; q < b->nsuccs; q++) {
          dirty[b->succs[q]->id] = true;
          changed = true;
        }
      }
    }
  }
  free(dirty);
}

// --- Operand queries -------------------------------------------------------

// The integer value of an operand, when it is an immediate or a vreg with an
// available integer constant.
static bool int_const_of(Opt *o, IrOperand *op, int64_t *v) {
  if (op->kind == IRO_IMM) {
    *v = op->imm;
    return true;
  }
  if (op->kind != IRO_VREG)
    return false;
  int j = avail(o, op->vreg);
  if (j < 0 || o->facts[j].kind != FK_CONST || irt_is_fp(o->facts[j].type))
    return false;
  *v = o->facts[j].imm;
  return true;
}

static bool fp_const_of(Opt *o, IrOperand *op, double *v) {
  if (op->kind != IRO_VREG)
    return false;
  int j = avail(o, op->vreg);
  if (j < 0 || o->facts[j].kind != FK_CONST || !irt_is_fp(o->facts[j].type))
    return false;
  *v = o->facts[j].fimm;
  return true;
}

// Replaces a vreg operand by its copy source, or by an immediate when the
// operand slot accepts one (imm_ok: integer binary operators, integer
// compares and branches, integer call arguments). A copy is followed while
// its source is itself a copy; the loop bound is a safety limit.
static void rewrite_val(Opt *o, IrOperand *op, bool imm_ok) {
  for (int it = 0; it < 8 && op->kind == IRO_VREG; it++) {
    int j = avail(o, op->vreg);
    if (j < 0)
      return;
    Fact *F = &o->facts[j];
    if (F->kind == FK_COPY) {
      op->vreg = F->src;
      o->changes++;
      continue;
    }
    // At -O2 a wide I64 constant stays in its vreg: licm_step moves such
    // immediates out of loops into a vreg, and substituting them back here
    // would make the two undo each other.
    if (F->kind == FK_CONST && imm_ok && !irt_is_fp(F->type) &&
        !(ir_opt_level >= 2 && !imm_fits32(F->type, F->imm))) {
      op->kind = IRO_IMM;
      op->imm = F->imm;
      o->changes++;
    }
    return;
  }
}

// Folds an address through available facts. The address is
// base + index*scale + offset (the index part only when has_index).
//
// Base: a base that is `add s, k` is s with offset k; a copy of s is s; a
// base that is `addr [A]` is A (the index and scale are kept); with form set,
// a base that is `add x, t` where t is `shl i, k` (or any t, scale 1) becomes
// base x with index i (or t) and scale 2^k. A constant t becomes an offset.
// Each step is valid because the fact is available here: a fact about d is
// only available while its sources are unchanged since d's definition, so the
// value read through the rewritten address is the value d had.
//
// Index: a copy of s is s; a constant index folds into the offset.
static void rewrite_addr(Opt *o, IrAddr *ad, bool form) {
  for (int it = 0; it < 8 && ad->kind == IRA_VREG; it++) {
    int j = avail(o, ad->vreg);
    if (j < 0)
      break;
    Fact *F = &o->facts[j];
    if (F->kind == FK_COPY) {
      ad->vreg = F->src;
    } else if (F->kind == FK_ADDI) {
      ad->vreg = F->src;
      ad->offset += F->imm;
    } else if (F->kind == FK_ADDR) {
      // The base becomes the slot / symbol; an index already present stays.
      int64_t off = ad->offset;
      bool hi = ad->has_index;
      int idx = ad->index, sc = ad->scale;
      *ad = F->addr;
      ad->offset += off;
      ad->has_index = hi;
      ad->index = idx;
      ad->scale = sc;
    } else if (F->kind == FK_ADD2 && form && !ad->has_index) {
      // p = x + t: the address is x + t, i.e. x + index*scale.
      int xv = F->src, tv = F->src2;
      int jt = avail(o, tv);
      if (jt >= 0 && o->facts[jt].kind == FK_CONST && !irt_is_fp(o->facts[jt].type)) {
        ad->vreg = xv;
        ad->offset += o->facts[jt].imm;
      } else {
        int iv = tv, sc = 1;
        if (jt >= 0 && o->facts[jt].kind == FK_SHL) {
          iv = o->facts[jt].src;
          sc = 1 << o->facts[jt].imm;
        }
        ad->vreg = xv;
        ad->has_index = true;
        ad->index = iv;
        ad->scale = sc;
      }
    } else {
      break;
    }
    o->changes++;
  }
  for (int it = 0; it < 8 && ad->has_index; it++) {
    int j = avail(o, ad->index);
    if (j < 0)
      break;
    Fact *F = &o->facts[j];
    if (F->kind == FK_COPY) {
      ad->index = F->src;
    } else if (F->kind == FK_ADDI && llabs(F->imm) < 1 << 20) {
      ad->index = F->src;
      ad->offset += F->imm * ad->scale;
    } else if (F->kind == FK_CONST && !irt_is_fp(F->type)) {
      ad->offset += (int64_t)((uint64_t)F->imm * (uint64_t)ad->scale);
      ad->has_index = false;
      ad->index = 0;
      ad->scale = 0;
    } else if (form && F->kind == FK_SHL && (ad->scale << (int)F->imm) <= 8) {
      // index = s << k with scale sc: the same address as s with scale
      // sc * 2^k, which is a valid scale (1, 2, 4 or 8) when it is at most 8.
      ad->index = F->src;
      ad->scale <<= (int)F->imm;
    } else {
      break;
    }
    o->changes++;
  }
}

// --- Extension facts -------------------------------------------------------

static bool ext_get(Opt *o, int v, int *bits, bool *sg) {
  if (o->ext_epoch[v] != o->epoch)
    return false;
  *bits = o->ext_bits[v];
  *sg = o->ext_signed[v];
  return true;
}

static bool op_ext(Opt *o, IrOperand *op, int *bits, bool *sg) {
  return op->kind == IRO_VREG && ext_get(o, op->vreg, bits, sg);
}

// dst = sext/zext(bits) of a source that already has the fact (fb, fs) is
// the identity on the value. Zero-extension keeps values below 2^fb; a
// sign-extension of a sign-extended value, or of a zero-extended value whose
// sign bit is clear, is the identity too.
static bool ext_identity(bool sext, int k, int fb, bool fs) {
  if (!sext)
    return !fs && fb <= k;
  if (fs)
    return fb <= k;
  return fb < k;
}

// Records the extension fact of the value an instruction defines. Called
// after the instruction was simplified, so a MOV copies its source's fact.
static void update_ext(Opt *o, IrInst *in) {
  int d = in->dst;
  int nb = 0;
  bool sg = false, have = false, ks = false;
  int kb = 0;
  if (o->has_pre && *o->has_pre) {      // its operand is not the old value of d
    o->ext_epoch[d] = 0;
    return;
  }
  switch (in->op) {
  case IR_MOV:
    if (in->a.kind == IRO_VREG && ext_get(o, in->a.vreg, &nb, &sg))
      have = true;
    break;
  case IR_LOAD: case IR_ALOAD: case IR_XCHG: case IR_RMW: case IR_CAS:
    // Narrow loads are extended to their type (ir.h: loads extend).
    if (in->mem_size == 1 || in->mem_size == 2) {
      nb = in->mem_size * 8;
      sg = in->mem_signed;
      have = true;
    } else if (in->mem_size == 4 && in->type == IRT_I64) {
      nb = 32;
      sg = in->mem_signed;
      have = true;
    }
    break;
  case IR_SEXT: case IR_ZEXT:
    nb = in->bits;
    sg = in->op == IR_SEXT;
    have = nb > 0 && nb < 64;
    break;
  case IR_AND:
    // A non-negative mask keeps the value within its low bits.
    if (in->b.kind == IRO_IMM && in->b.imm >= 0) {
      if (in->b.imm <= 0xff) {
        nb = 8;
        have = true;
      } else if (in->b.imm <= 0xffff) {
        nb = 16;
        have = true;
      }
    }
    if (op_ext(o, &in->a, &kb, &ks) && !ks && (!have || kb < nb)) {
      nb = kb;
      have = true;
    }
    if (op_ext(o, &in->b, &kb, &ks) && !ks && (!have || kb < nb)) {
      nb = kb;
      have = true;
    }
    break;
  case IR_OR: case IR_XOR:
    // As wide as the wider one.
    if (!op_ext(o, &in->a, &nb, &ks) || ks)
      break;
    if (in->b.kind == IRO_IMM) {
      have = in->b.imm >= 0 && in->b.imm < (int64_t)1 << nb;
    } else if (op_ext(o, &in->b, &kb, &ks) && !ks) {
      nb = MAX(nb, kb);
      have = true;
    }
    break;
  case IR_SHR:
    if (op_ext(o, &in->a, &nb, &ks) && !ks)
      have = true;
    break;
  default:
    break;
  }
  o->ext_epoch[d] = have ? o->epoch : 0;
  o->ext_bits[d] = nb;
  o->ext_signed[d] = sg;
}

// --- Simplification of one instruction --------------------------------------

static void set_const_int(Opt *o, IrInst *in, int64_t v) {
  in->op = IR_CONST;
  in->type = vtype_of(o, in->dst);
  in->imm = canon(in->type, (uint64_t)v);
  in->fimm = 0;
  in->a = no_operand();
  in->b = no_operand();
  in->cond = 0;
  o->changes++;
}

static void set_const_fp(Opt *o, IrInst *in, double v) {
  in->op = IR_CONST;
  in->type = vtype_of(o, in->dst);
  in->fimm = in->type == IRT_F32 ? (double)(float)v : v;
  in->imm = 0;
  in->a = no_operand();
  in->b = no_operand();
  in->cond = 0;
  o->changes++;
}

// dst = a (a is a vreg of dst's type).
static void set_mov(Opt *o, IrInst *in, IrOperand src) {
  in->op = IR_MOV;
  in->type = vtype_of(o, in->dst);
  in->a = src;
  in->b = no_operand();
  o->changes++;
}

// The same operation with a different right operand.
static void set_bin(Opt *o, IrInst *in, IrOp op, int64_t imm) {
  in->op = op;
  in->b = ir_imm_op(canon(in->type, (uint64_t)imm), in->type);
  o->changes++;
}

// --- Local definition records and 0/1 values -------------------------------

// The record of v when it is a definition of kind op that still holds.
static bool rec_get(Opt *o, int v, IrOp op, DefRec **out) {
  DefRec *r = &o->dr[v];
  if (r->epoch != o->epoch || r->op != op || o->wser[r->src] != r->ser)
    return false;
  *out = r;
  return true;
}

static bool op_b01(Opt *o, IrOperand *op) {
  return op->kind == IRO_VREG && (o->b01_epoch[op->vreg] == o->epoch || o->b01_all[op->vreg]);
}

// Whether the value that in defines is 0 or 1. Reads the operands as they
// are before the definition.
static bool defines_b01(Opt *o, IrInst *in) {
  if (irt_is_fp(in->type) && in->op != IR_CMP)
    return false;
  switch (in->op) {
  case IR_CMP:
    return true;   // a compare result is 0 or 1
  case IR_CONST:
    return in->imm == 0 || in->imm == 1;
  case IR_MOV: case IR_TRUNC:
    return op_b01(o, &in->a);
  case IR_LOAD: case IR_PARAM:
    return in->is_bool;
  case IR_OR: case IR_XOR:
    return op_b01(o, &in->a) && (op_b01(o, &in->b) || (in->b.kind == IRO_IMM && (in->b.imm | 1) == 1));
  case IR_AND:
    return (in->b.kind == IRO_IMM && in->b.imm == 1) || op_b01(o, &in->a) || op_b01(o, &in->b);
  case IR_ZEXT:
    return in->bits == 1 || in->is_bool || op_b01(o, &in->a);   // low bit only, or a 0/1 value
  case IR_SEXT:
    return in->bits >= 2 && op_b01(o, &in->a);   // sign bit clear for a 0/1 value
  case IR_ASMOUT:
    return in->bits == 1;
  default:
    return false;
  }
}

// Finds the vregs that only ever hold 0 or 1, whatever the block.
static void find_b01(Opt *o) {
  IrFunc *f = o->f;
  memset(o->b01_all, 0, o->nv + 1);
  for (int i = 0; i < f->nblocks; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++)
      if (f->blocks[i]->insts[k].has_dst)
        o->b01_all[f->blocks[i]->insts[k].dst] = true;
  o->epoch++;            // no facts of a block
  for (bool again = true; again;) {
    again = false;
    for (int i = 0; i < f->nblocks; i++)
      for (int k = 0; k < f->blocks[i]->ninsts; k++) {
        IrInst *in = &f->blocks[i]->insts[k];
        if (in->has_dst && o->b01_all[in->dst] && !defines_b01(o, in))
          again = !(o->b01_all[in->dst] = false);
      }
  }
}

// A 0/1 value compared with 0 or 1: that is the value itself, or a comparison
// with 0.
static void fold_b01_cmp(Opt *o, IrInst *in) {
  if ((in->op != IR_CMP && in->op != IR_CBR) || irt_is_fp(in->type) || (in->cond != IRC_EQ && in->cond != IRC_NE) ||
      in->b.kind != IRO_IMM || (in->b.imm != 0 && in->b.imm != 1) || !op_b01(o, &in->a))
    return;
  if (in->b.imm == 1) {
    in->b.imm = 0;
    in->cond = in->cond == IRC_EQ ? IRC_NE : IRC_EQ;
    o->changes++;
  }
  DefRec *r;
  if (in->op == IR_CMP && in->cond == IRC_NE) {
    bool wide = vtype_of(o, in->a.vreg) == IRT_I64;
    set_mov(o, in, in->a);
    if (wide) {
      in->op = IR_TRUNC;
      in->type = IRT_I32;
    }
  } else if (rec_get(o, in->a.vreg, IR_CMP, &r)) {
    // The comparison of a comparison is the first one, or its opposite.
    in->cond = in->cond == IRC_NE ? r->cond : inverse_cond(r->cond);
    in->type = r->type;
    in->a = (IrOperand){.kind = IRO_VREG, .vreg = r->src, .type = r->type};
    in->b = ir_imm_op(r->imm, r->type);
    o->changes++;
  }
}

// (x ^ c) < 0 is x < 0 for c >= 0 and x >= 0 for c < 0, and (x ^ c) >= 0 is
// the other way round: the sign of x ^ c is the sign of x, complemented when
// c is negative. Applies to compares and branches against zero.
static void fold_xor_cmp(Opt *o, IrInst *in) {
  if ((in->op != IR_CMP && in->op != IR_CBR) || irt_is_fp(in->type))
    return;
  if (in->a.kind != IRO_VREG || in->b.kind != IRO_IMM || in->b.imm != 0)
    return;
  if (in->cond != IRC_SLT && in->cond != IRC_SGE)
    return;
  DefRec *r;
  if (!rec_get(o, in->a.vreg, IR_XOR, &r) || r->type != in->type)
    return;
  bool neg = canon(r->type, (uint64_t)r->imm) < 0;
  bool lt = (in->cond == IRC_SLT) != neg;
  in->cond = lt ? IRC_SLT : IRC_SGE;
  in->a.vreg = r->src;
  o->changes++;
}

// (x != 0) & (x < 0) is x < 0, and it is the same with the operands swapped:
// a negative x is not zero. Both operands are compares of the same x.
static void fold_and_cmp(Opt *o, IrInst *in) {
  if (in->type != IRT_I32 || in->a.kind != IRO_VREG || in->b.kind != IRO_VREG)
    return;
  for (int s = 0; s < 2; s++) {
    IrOperand *p = s ? &in->b : &in->a, *q = s ? &in->a : &in->b;
    DefRec *rp, *rq;
    if (!rec_get(o, p->vreg, IR_CMP, &rp) || !rec_get(o, q->vreg, IR_CMP, &rq))
      continue;
    if (rp->cond != IRC_NE || rq->cond != IRC_SLT || rp->imm != 0 || rq->imm != 0)
      continue;
    if (rp->src != rq->src || rp->ser != rq->ser || rp->type != rq->type)
      continue;
    in->op = IR_CMP;
    in->type = rp->type;
    in->cond = IRC_SLT;
    in->a = (IrOperand){.kind = IRO_VREG, .vreg = rp->src, .imm = 0, .type = rp->type, .aggr = NULL};
    in->b = ir_imm_op(0, rp->type);
    o->changes++;
    return;
  }
}

// b * c for b in {0, 1} and a constant c that is not a power of two is
// (-b) & c. The negation goes in front of the instruction (walk_block puts
// it there), so the result is d = neg b; d = and d, c.
static void mul_bool(Opt *o, IrInst *in) {
  if (!o->pre)
    return;
  IrInst n;
  memset(&n, 0, sizeof n);
  n.op = IR_NEG;
  n.type = in->type;
  n.has_dst = true;
  n.dst = in->dst;
  n.a = in->a;
  n.b = no_operand();
  *o->pre = n;
  *o->has_pre = true;
  in->op = IR_AND;
  in->a = (IrOperand){.kind = IRO_VREG, .vreg = in->dst, .imm = 0, .type = in->type, .aggr = NULL};
  o->changes++;
}

// (x & c1) & c2 is x & (c1 & c2), when the inner and is the last definition
// of its destination in this block and x has not been redefined since (the
// DefRec of the inner and, see walk_inst): then the value of the operand is
// x & c1 at this point, whatever the number of definitions of x and of the
// destination. Both operands have the same type (the mask is computed in
// that width). The inner instruction stays; dead code elimination removes it
// once nothing reads it. An empty mask makes the result the constant 0.
static void fold_and_and(Opt *o, IrInst *in, int64_t c2) {
  DefRec *r;
  if (!rec_get(o, in->a.vreg, IR_AND, &r) || r->type != in->type)
    return;
  int64_t m = canon(in->type, uwide(in->type, r->imm) & uwide(in->type, c2));
  if (m == 0) {
    set_const_int(o, in, 0);
    return;
  }
  in->a.vreg = r->src;
  in->b = ir_imm_op(m, in->type);
  o->changes++;
}

// ((x & c1) | c2) & c3 is (x & (c1 & c3)) | (c2 & c3): what is left of setting one
// bit-field after another, once nothing is stored in between.
static void fold_or_and(Opt *o, IrInst *in, int64_t c3) {
  DefRec *r, *q;
  if (!o->pre || !rec_get(o, in->a.vreg, IR_OR, &r) || r->type != in->type || !rec_get(o, r->src, IR_AND, &q) ||
      q->type != in->type)
    return;
  int64_t m = canon(in->type, uwide(in->type, q->imm) & uwide(in->type, c3));
  int64_t c = canon(in->type, uwide(in->type, r->imm) & uwide(in->type, c3));
  if (!imm_fits32(in->type, m) || !imm_fits32(in->type, c))
    return;
  IrInst n;
  memset(&n, 0, sizeof n);
  n.op = IR_AND;
  n.type = in->type;
  n.has_dst = true;
  n.dst = in->dst;
  n.a = ir_vreg_op(o->f, q->src);
  n.b = ir_imm_op(m, in->type);
  *o->pre = n;
  *o->has_pre = true;
  in->op = IR_OR;
  in->a = ir_vreg_op(o->f, in->dst);
  in->b = ir_imm_op(c, in->type);
  o->changes++;
}

static void simplify_int_bin(Opt *o, IrInst *in) {
  IrType t = in->type;
  int64_t x = 0, y = 0;
  bool ca = int_const_of(o, &in->a, &x);
  bool cb = int_const_of(o, &in->b, &y);
  if (ca && cb) {
    int64_t r;
    if (eval_int_bin(in->op, t, x, y, &r))
      set_const_int(o, in, r);
    return;
  }
  // Both operands the same vreg: x - x, x ^ x are 0; x & x, x | x are x.
  if (in->a.kind == IRO_VREG && in->b.kind == IRO_VREG && in->a.vreg == in->b.vreg) {
    if (in->op == IR_SUB || in->op == IR_XOR) {
      set_const_int(o, in, 0);
      return;
    }
    if (in->op == IR_AND || in->op == IR_OR) {
      set_mov(o, in, in->a);
      return;
    }
  }
  if (!cb) {
    if (in->op == IR_AND)
      fold_and_cmp(o, in);
    return;
  }
  uint64_t uy = uwide(t, y);
  uint64_t ones = t == IRT_I32 ? 0xffffffffULL : ~0ULL;
  DefRec *r;
  switch (in->op) {
  case IR_SHL:
    // The size of n elements, where n is a pointer difference.
    if (y != 0 && in->a.kind == IRO_VREG && rec_get(o, in->a.vreg, IR_SAR, &r) && r->exact && r->type == t &&
        r->imm > 0 && y > 0 && y < (t == IRT_I32 ? 32 : 64)) {
      if (r->imm != y)
        set_bin(o, in, y > r->imm ? IR_SHL : IR_SAR, y > r->imm ? y - r->imm : r->imm - y);
      else
        set_mov(o, in, in->a);
      in->exact = in->op == IR_SAR;
      in->a.vreg = r->src;
      return;
    }
    // Fall through.
  case IR_ADD: case IR_SUB: case IR_OR: case IR_XOR:
  case IR_SHR: case IR_SAR:
    // The bits left after a shift up and down again.
    if (in->op == IR_SHR && in->a.kind == IRO_VREG && y > 0 && y < (t == IRT_I32 ? 32 : 64) &&
        rec_get(o, in->a.vreg, IR_SHL, &r) && r->type == t && r->imm == y && imm_fits32(t, canon(t, ones >> y))) {
      set_bin(o, in, IR_AND, canon(t, ones >> y));
      in->a.vreg = r->src;
      return;
    }
    // Shifts by 0 and identities; counts other than 0 are left alone.
    if (y == 0) {
      set_mov(o, in, in->a);
    } else if (in->op == IR_OR && in->a.kind == IRO_VREG && rec_get(o, in->a.vreg, IR_OR, &r) && r->type == t &&
               imm_fits32(t, canon(t, uy | uwide(t, r->imm)))) {
      set_bin(o, in, IR_OR, canon(t, uy | uwide(t, r->imm)));
      in->a.vreg = r->src;
    }
    return;
  case IR_MUL:
    if (y == 0)
      set_const_int(o, in, 0);
    else if (uy == 1)
      set_mov(o, in, in->a);
    else if (is_pow2(uy))
      set_bin(o, in, IR_SHL, log2u(uy));
    else if (op_b01(o, &in->a))
      mul_bool(o, in);
    else if (in->a.kind == IRO_VREG && rec_get(o, in->a.vreg, IR_MUL, &r) && r->type == t) {
      set_bin(o, in, IR_MUL, canon(t, (uint64_t)y * (uint64_t)r->imm));
      in->a.vreg = r->src;
    }
    return;
  case IR_AND:
    if (y == 0)
      set_const_int(o, in, 0);
    else if (uy == ones)
      set_mov(o, in, in->a);
    else {
      fold_and_and(o, in, y);
      if (in->op == IR_AND && in->b.kind == IRO_IMM)
        fold_or_and(o, in, y);
      int nb;
      bool sg;
      if (in->op == IR_AND && in->b.kind == IRO_IMM && op_ext(o, &in->a, &nb, &sg) && !sg) {
        // Of the masks that do the same to these low bits, the shortest.
        int64_t low = ((int64_t)1 << nb) - 1, v = in->b.imm & low;
        if (v == low) {
          set_mov(o, in, in->a);
        } else if (v != in->b.imm && (in->b.imm < -128 || in->b.imm > 127)) {
          in->b.imm = (v | ~low) >= -128 ? v | ~low : v;
          o->changes++;
        }
      }
    }
    return;
  case IR_UDIV:
    if (uy == 1)
      set_mov(o, in, in->a);
    else if (is_pow2(uy))
      set_bin(o, in, IR_SHR, log2u(uy));
    return;
  case IR_UREM:
    if (uy == 1)
      set_const_int(o, in, 0);
    else if (is_pow2(uy))
      set_bin(o, in, IR_AND, (int64_t)(uy - 1));
    return;
  default:
    return;
  }
}

// Constant or identity rewrite of an extension (dst = sext/zext bits of a).
static void simplify_ext(Opt *o, IrInst *in) {
  int64_t x;
  bool sext = in->op == IR_SEXT;
  int m = in->bits;
  if (int_const_of(o, &in->a, &x)) {
    int64_t r;
    if (m >= 64) {
      r = x;
    } else if (sext) {
      int sh = 64 - m;
      r = sar64((int64_t)((uint64_t)x << sh), sh);
    } else {
      r = (int64_t)((uint64_t)x & ((1ULL << m) - 1));
    }
    set_const_int(o, in, r);
    return;
  }
  // A 0/1 value is unchanged by a zero extension, and by a sign extension
  // of 2 bits or more (the sign bit is clear): a copy when the types agree,
  // otherwise a zero extension.
  if (in->a.kind == IRO_VREG && op_b01(o, &in->a) && m >= (sext ? 2 : 1)) {
    if (vtype_of(o, in->a.vreg) == in->type) {
      set_mov(o, in, in->a);
      return;
    }
    if (sext) {
      in->op = IR_ZEXT;
      o->changes++;
    }
    return;
  }
  if (in->a.kind != IRO_VREG || vtype_of(o, in->a.vreg) != in->type)
    return;   // only same-type extensions are copies
  if (in->type == IRT_I32 && m == 32) {
    set_mov(o, in, in->a);
    return;
  }
  int fb = 0;
  bool fs = false;
  if (ext_get(o, in->a.vreg, &fb, &fs) && ext_identity(sext, m, fb, fs))
    set_mov(o, in, in->a);
}

// Constant folding and algebraic simplification of a value-producing
// instruction whose operands were already rewritten.
static void simplify_inst(Opt *o, IrInst *in) {
  switch (in->op) {
  case IR_ADD: case IR_SUB: case IR_MUL:
  case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM:
  case IR_AND: case IR_OR: case IR_XOR:
  case IR_SHL: case IR_SAR: case IR_SHR:
    simplify_int_bin(o, in);
    return;
  case IR_NEG: case IR_NOT: {
    int64_t x;
    if (int_const_of(o, &in->a, &x))
      set_const_int(o, in, in->op == IR_NEG ? (int64_t)(0 - (uint64_t)x) : ~x);
    return;
  }
  case IR_ADDO: case IR_SUBO: case IR_MULO: {
    int64_t x, y;
    if (int_const_of(o, &in->a, &x) && int_const_of(o, &in->b, &y))
      set_const_int(o, in, eval_ovf(in->op, in->type, in->is_signed, x, y));
    return;
  }
  case IR_FNEG: {
    double x;
    if (fp_const_of(o, &in->a, &x))
      set_const_fp(o, in, -x);
    return;
  }
  case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: {
    double x, y, r;
    if (fp_const_of(o, &in->a, &x) && fp_const_of(o, &in->b, &y) &&
        eval_fp_bin(in->op, in->type, x, y, &r))
      set_const_fp(o, in, r);
    return;
  }
  case IR_CMP: {
    if (irt_is_fp(in->type)) {
      double x, y;
      if (fp_const_of(o, &in->a, &x) && fp_const_of(o, &in->b, &y))
        set_const_int(o, in, eval_fp_cmp(in->cond, x, y));
      return;
    }
    int64_t x, y;
    if (int_const_of(o, &in->a, &x) && int_const_of(o, &in->b, &y))
      set_const_int(o, in, eval_int_cmp(in->cond, in->type, x, y));
    return;
  }
  case IR_SEXT: case IR_ZEXT:
    simplify_ext(o, in);
    return;
  case IR_TRUNC: {
    int64_t x;
    if (int_const_of(o, &in->a, &x))
      set_const_int(o, in, x);
    return;
  }
  case IR_SITOF: case IR_UITOF: {
    int64_t x;
    if (int_const_of(o, &in->a, &x)) {
      // Round once, straight to the destination type: int64 -> double ->
      // float would round twice (e.g. 2^54 + 2^30 + 1).
      double r;
      if (vtype_of(o, in->dst) == IRT_F32)
        r = in->op == IR_SITOF ? (double)(float)x : (double)(float)uwide(in->from_type, x);
      else
        r = in->op == IR_SITOF ? (double)x : (double)uwide(in->from_type, x);
      set_const_fp(o, in, r);
    }
    return;
  }
  case IR_FEXT: case IR_FTRUNC: {
    double x;
    if (fp_const_of(o, &in->a, &x))
      set_const_fp(o, in, x);
    return;
  }
  case IR_MOV: {
    int64_t x;
    double fx;
    if (int_const_of(o, &in->a, &x))
      set_const_int(o, in, x);
    else if (fp_const_of(o, &in->a, &fx))
      set_const_fp(o, in, fx);
    return;
  }
  default:
    return;
  }
}

// --- Terminators -----------------------------------------------------------

static void make_jmp(Opt *o, IrInst *in, IrBlock *t) {
  in->op = IR_JMP;
  in->target[0] = t;
  in->target[1] = NULL;
  in->a = no_operand();
  in->b = no_operand();
  in->cond = 0;
  o->changes++;
}

// Fuses the compare that defines a branch's condition into the branch:
//   t = cmp.c x, y ; br t              ->  cbr.c x, y
//   t = cmp.c x, y ; cbr t != 0        ->  cbr.c x, y
//   t = cmp.c x, y ; cbr t == 0        ->  cbr.!c x, y   (integer compares)
// Only when t has no other use in the function (the use count is taken at
// the start of the round, and no rewrite can add a use of t: a new read of t
// would need an existing copy or address fact that reads t). The compare
// must be the instruction just before the branch, so its operands are not
// redefined in between.
static void fuse_cmp(Opt *o, IrBlock *b, int k, IrInst *in) {
  if (k < 1 || in->a.kind != IRO_VREG)
    return;
  IrInst *c = &b->insts[k - 1];
  if (c->op != IR_CMP || !c->has_dst || c->dst != in->a.vreg || o->uses[c->dst] != 1)
    return;
  if (in->op == IR_BR) {
    in->op = IR_CBR;
    in->type = c->type;
    in->cond = c->cond;
    in->a = c->a;
    in->b = c->b;
    o->changes++;
    return;
  }
  // IR_CBR on the compare's I32 result.
  if (in->b.kind != IRO_IMM || in->b.imm != 0)
    return;
  IrCond nc;
  if (in->cond == IRC_NE) {
    nc = c->cond;
  } else if (in->cond == IRC_EQ) {
    if (irt_is_fp(c->type))
      return;   // the negation of an fp compare is not one compare (NaN)
    nc = inverse_cond(c->cond);
  } else {
    return;
  }
  in->type = c->type;
  in->cond = nc;
  in->a = c->a;
  in->b = c->b;
  o->changes++;
}

static void walk_term(Opt *o, IrBlock *b, int k, IrInst *in) {
  int64_t x, y;
  double fx, fy;
  switch (in->op) {
  case IR_BR:
    if (int_const_of(o, &in->a, &x)) {
      make_jmp(o, in, x != 0 ? in->target[0] : in->target[1]);
      return;
    }
    fuse_cmp(o, b, k, in);
    return;
  case IR_CBR:
    if (irt_is_fp(in->type)) {
      if (fp_const_of(o, &in->a, &fx) && fp_const_of(o, &in->b, &fy))
        make_jmp(o, in, eval_fp_cmp(in->cond, fx, fy) ? in->target[0] : in->target[1]);
      return;
    }
    if (int_const_of(o, &in->a, &x) && int_const_of(o, &in->b, &y)) {
      make_jmp(o, in, eval_int_cmp(in->cond, in->type, x, y) ? in->target[0] : in->target[1]);
      return;
    }
    fuse_cmp(o, b, k, in);
    return;
  default:
    return;
  }
}

// --- Block walk ------------------------------------------------------------

// Integer operators whose right operand may be an immediate (the overflow
// checks included: ir.h allows an immediate b for them).
static bool is_int_binop(IrOp op) {
  switch (op) {
  case IR_ADD: case IR_SUB: case IR_MUL: case IR_SDIV: case IR_UDIV: case IR_SREM:
  case IR_UREM: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR:
  case IR_ADDO: case IR_SUBO: case IR_MULO: case IR_SMULH: case IR_UMULH:
    return true;
  default:
    return false;
  }
}

static bool is_commutative(IrOp op) {
  return op == IR_ADD || op == IR_MUL || op == IR_AND || op == IR_OR || op == IR_XOR;
}

// Processes one instruction against the current state, then updates the state
// with its definition. Returns false when the instruction is to be deleted.
// The largest memcpy or memset that is not left to the library.
#define MEM_INLINE_MAX 64

// memcpy(d, s, n) and memset(d, 0, n) with a small constant n are IR_COPY and
// IR_ZERO, when nothing reads the result.
static void fold_mem_call(Opt *o, IrInst *in) {
  Obj *fn = in->callee;
  if (!fn || in->nargs != 3 || in->aggr || in->target[1] || (in->has_dst && o->uses[in->dst]) ||
      (fn->is_definition && fn->is_static))
    return;
  bool copy = !strcmp(fn->name, "memcpy");
  int64_t n, c;
  if ((!copy && strcmp(fn->name, "memset")) || in->args[0].kind != IRO_VREG ||
      (copy && in->args[1].kind != IRO_VREG) || !int_const_of(o, &in->args[2], &n) || n < 0 || n > MEM_INLINE_MAX ||
      (!copy && (!int_const_of(o, &in->args[1], &c) || (c & 255))))
    return;
  IrOperand d = in->args[0], s = in->args[1];
  Token *tok = in->tok;
  memset(in, 0, sizeof *in);
  in->op = copy ? IR_COPY : IR_ZERO;
  in->type = IRT_I64;
  in->a = d;
  if (copy)
    in->b = s;
  in->imm = n;
  in->tok = tok;
  o->changes++;
}

static bool walk_inst(Opt *o, IrBlock *b, int k, IrInst *in, int g) {
  // Constant operands move to the right of commutative operators and of
  // integer compares (the mirrored condition keeps the meaning).
  if (is_commutative(in->op) || ((in->op == IR_CMP || in->op == IR_CBR) && !irt_is_fp(in->type))) {
    int64_t tmp;
    if (in->a.kind == IRO_VREG && in->b.kind == IRO_VREG && int_const_of(o, &in->a, &tmp) &&
        !int_const_of(o, &in->b, &tmp)) {
      IrOperand s = in->a;
      in->a = in->b;
      in->b = s;
      if (in->op == IR_CMP || in->op == IR_CBR)
        in->cond = mirror_cond(in->cond);
      o->changes++;
    }
  }

  // Uses: copies and constants (immediates where the slot allows them).
  if (ir_has_args(in)) {
    for (int i = 0; i < in->nargs; i++)
      rewrite_val(o, &in->args[i], !irt_is_fp(in->args[i].type) && !in->args[i].aggr);
    if (in->op == IR_CALL && !in->callee)
      rewrite_val(o, &in->a, false);
    if (in->op == IR_CALL)
      fold_mem_call(o, in);
    if (in->op == IR_INSN && in->insn_mem) {
      // Such an instruction has an address in a register, without an offset.
      IrOperand p = ir_vreg_op(o->f, in->addr.vreg);
      rewrite_val(o, &p, false);
      in->addr.vreg = p.vreg;
    }
  } else {
    bool imm_ok = (is_int_binop(in->op) || in->op == IR_CMP || in->op == IR_CBR || ir_is_atomic(in)) &&
                  !irt_is_fp(in->type);
    if (in->a.kind == IRO_VREG)
      rewrite_val(o, &in->a, ir_is_atomic(in));
    if (in->b.kind == IRO_VREG)
      rewrite_val(o, &in->b, imm_ok);
    if (in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR)
      rewrite_addr(o, &in->addr, form_indexed && in->op != IR_ADDR);
    if (ir_is_atomic(in) && in->op != IR_FENCE) {
      IrAddr ad = in->addr;
      int changes = o->changes;
      rewrite_addr(o, &ad, form_indexed);
      if (ad.kind == IRA_SLOT)
        o->changes = changes;   // (ir.h: never a slot)
      else
        in->addr = ad;
    }
  }

  fold_xor_cmp(o, in);
  fold_b01_cmp(o, in);

  bool keep = true;
  if (ir_is_terminator(in->op)) {
    walk_term(o, b, k, in);
  } else if (in->has_dst) {
    simplify_inst(o, in);
    if (in->op == IR_MOV && in->a.kind == IRO_VREG && in->a.vreg == in->dst) {
      keep = false;   // d = mov d
      o->changes++;
    }
  }

  if (in->has_dst) {
    int d = in->dst;
    // Records and 0/1 facts are read from the operands before the definition
    // changes the serial of d (a record of d = xor d, c is then stale).
    // Not for an instruction that put a negation in front of itself: the
    // result of mul_bool is not 0/1 (and its operand is the old value of d).
    bool b01 = !(o->has_pre && *o->has_pre) && defines_b01(o, in);
    DefRec rec;
    memset(&rec, 0, sizeof rec);
    if ((in->op == IR_XOR || in->op == IR_CMP || in->op == IR_AND || in->op == IR_SAR || in->op == IR_MUL ||
         in->op == IR_SHL || in->op == IR_OR) &&
        in->a.kind == IRO_VREG &&
        in->b.kind == IRO_IMM && !irt_is_fp(in->type)) {
      rec.epoch = o->epoch;
      rec.op = in->op;
      rec.src = in->a.vreg;
      rec.ser = o->wser[rec.src];
      rec.imm = in->b.imm;
      rec.cond = in->cond;
      rec.type = in->type;
      rec.exact = in->exact;
    }
    // The extension fact is read (through update_ext) before the definition
    // kills the old state, so a MOV can copy its source's fact.
    update_ext(o, in);
    kill_vreg(o, o->cur, d);
    if (g >= 0)
      bset(o->cur, g);
    o->wser[d] = ++o->tick;
    o->dr[d] = rec;
    o->b01_epoch[d] = b01 ? o->epoch : 0;
  }
  return keep;
}

static void walk_block(Opt *o, IrBlock *b, int i) {
  int w = o->w;
  memcpy(o->cur, o->in + (size_t)i * w, sizeof(uint64_t) * w);
  o->epoch++;
  int n = b->ninsts;
  // pre: instructions that walk_inst asks to put in front of one of the block's
  // instructions (see mul_bool); they are not walked themselves.
  if (n > o->walk_cap) {
    o->walk_cap = 2 * n;
    o->walk_keep = realloc(o->walk_keep, sizeof(bool) * o->walk_cap);
    o->walk_has = realloc(o->walk_has, sizeof(bool) * o->walk_cap);
    free(o->walk_pre);
    o->walk_pre = malloc(sizeof(IrInst) * o->walk_cap);
  }
  bool *keep = o->walk_keep, *has_pre = o->walk_has;
  IrInst *pre = o->walk_pre;
  if (n)
    memset(has_pre, 0, n);
  int base = o->base[i];
  int npre = 0;
  for (int k = 0; k < n; k++) {
    o->pre = &pre[k];
    o->has_pre = &has_pre[k];
    keep[k] = walk_inst(o, b, k, &b->insts[k], o->gen[base + k]);
    npre += has_pre[k];
  }
  o->pre = NULL;
  o->has_pre = NULL;
  if (npre) {
    // Rebuild the block with the insertions (the old array is not freed).
    IrInst *ni = calloc(n + npre + 1, sizeof(IrInst));
    int m = 0;
    for (int k = 0; k < n; k++) {
      if (has_pre[k])
        ni[m++] = pre[k];
      if (keep[k])
        ni[m++] = b->insts[k];
    }
    b->insts = ni;
    b->ninsts = m;
    b->cap = n + npre + 1;
    return;
  }
  int m = 0;
  for (int k = 0; k < n; k++) {
    if (!keep[k])
      continue;
    if (m != k)
      b->insts[m] = b->insts[k];
    m++;
  }
  b->ninsts = m;
}

// --- Global passes ---------------------------------------------------------

static void count_uses(Opt *o) {
  IrFunc *f = o->f;
  memset(o->uses, 0, sizeof(int) * (o->nv + 1));
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      int **ptrs;
      int n = inst_uses(&b->insts[k], &ptrs);
      for (int u = 0; u < n; u++)
        o->uses[*ptrs[u]]++;
    }
  }
}

// Retargets a branch past blocks that only jump onward.
static bool thread_target(IrFunc *f, IrBlock **tp) {
  IrBlock *t = *tp;
  for (int hop = 0; hop < OPT_TERM_HOPS; hop++) {
    if (t == f->blocks[0] || t->ninsts != 1 || t->insts[0].op != IR_JMP)
      break;
    IrBlock *n = t->insts[0].target[0];
    if (n == t)
      break;
    t = n;
  }
  if (t == *tp)
    return false;
  *tp = t;
  return true;
}

// Replaces pred `from` of block s by `to` (or drops `from` when `to` is
// already a predecessor).
static void replace_pred(IrBlock *s, IrBlock *from, IrBlock *to) {
  int idx = -1;
  bool has_to = false;
  for (int j = 0; j < s->npreds; j++) {
    if (s->preds[j] == from)
      idx = j;
    if (s->preds[j] == to)
      has_to = true;
  }
  if (idx < 0)
    return;
  if (has_to)
    s->preds[idx] = s->preds[--s->npreds];
  else
    s->preds[idx] = to;
}

static void append_insts(IrBlock *a, IrBlock *b) {
  int need = a->ninsts + b->ninsts;
  if (need > a->cap) {
    a->cap = 2 * need;
    a->insts = realloc(a->insts, sizeof(IrInst) * a->cap);
  }
  memcpy(a->insts + a->ninsts, b->insts, sizeof(IrInst) * b->ninsts);
  a->ninsts = need;
}

// CFG cleanup: jump threading, merging of a block into its only predecessor,
// and removal of unreachable blocks. The entry block is never merged away
// or threaded through.
static void simplify_cfg(Opt *o) {
  IrFunc *f = o->f;
  ir_compute_edges(f);
  bool retargeted = false;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    if (b->ninsts == 0)
      continue;
    IrInst *t = &b->insts[b->ninsts - 1];
    if ((t->op == IR_JMP && !ir_unwind(b)) || t->op == IR_BR || t->op == IR_CBR) {
      for (int s = 0; s < (t->op == IR_JMP ? 1 : 2); s++)
        if (t->target[s] && thread_target(f, &t->target[s])) {
          retargeted = true;
          o->changes++;
        }
    }
  }
  if (retargeted)
    ir_compute_edges(f);

  bool merged = false;
  for (int i = 0; i < f->nblocks; i++) {
    for (;;) {
      IrBlock *a = f->blocks[i];
      if (a->ninsts == 0 || a->insts[a->ninsts - 1].op != IR_JMP || ir_unwind(a))
        break;
      IrBlock *b = a->insts[a->ninsts - 1].target[0];
      if (b == a || b == f->blocks[0] || b->ninsts == 0 || b->npreds != 1 || b->preds[0] != a)
        break;
      // b's successors now have a as their predecessor instead of b.
      IrInst *bt = &b->insts[b->ninsts - 1];
      int ns = bt->op == IR_JMP ? 1 : (bt->op == IR_BR || bt->op == IR_CBR) ? 2 : 0;
      IrBlock *succ[2] = {NULL, NULL};
      for (int s = 0; s < ns; s++)
        succ[s] = bt->target[s];
      IrBlock *pad = ir_unwind(b);
      if (pad)
        succ[ns++] = pad;   // after a jump: ns was 0 or 1
      a->ninsts--;   // drop a's jump to b
      append_insts(a, b);
      for (int s = 0; s < ns; s++)
        if (succ[s] && !(s == 1 && succ[1] == succ[0]))
          replace_pred(succ[s], b, a);
      b->ninsts = 0;   // now unreachable; ir_remove_unreachable drops it
      b->npreds = 0;
      merged = true;
      o->changes++;
    }
  }
  if (retargeted || merged || o->changes)
    ir_drop_unreachable(f);
}

// --- Jump threading over known constants -------------------------------------
//
// J is a small block that only computes and then branches (`br v` or
// `cbr v <cond> imm`). A predecessor P that ends in `jmp J` and defines the
// branch operands as constants last decides the branch: P jumps straight to
// the decided successor S, after a copy of J's instructions (so everything J
// defines is still defined on that path). Typical source: the null-guarded
// slot lookup `f = p ? p->x : NULL; if (f) ...`, where the NULL arm assigns 0
// and joins J.
//
// Soundness (the IR is not SSA): the constants are found by a forward scan of
// P, so the value of a vreg at the end of P is its last definition in P; J's
// instructions are then evaluated in order on top of that state (CONST and MOV
// only; any other definition makes the vreg unknown), so a redefinition inside
// J is honoured. The copies run at the end of P, which is exactly the state on
// entry to J from P. J's instructions are limited to non-volatile, effect-free
// ones, so copying them neither adds nor drops an effect. A block that J
// dominates a predecessor of (a loop header) is threaded only when every
// predecessor is, so the header disappears rather than gaining a second entry
// (which would make the loop irreducible).
#define JT_MAX_PRE 4

static bool removable(IrInst *in);

static bool jthread_enabled(void) {
  static int on = -1;
  if (on < 0) {
    char *e = getenv("ANDOC_IR_JT");
    on = !(e && *e == '0');
  }
  return on;
}

static bool jt_dominates_pred(IrFunc *f, IrBlock *j) {
  bool *seen = calloc(f->nblocks, sizeof(bool));
  IrBlock **stk = malloc(sizeof(IrBlock *) * f->nblocks);
  int n = 0;
  if (f->blocks[0] != j) {
    seen[0] = true;
    stk[n++] = f->blocks[0];
  }
  while (n > 0) {
    IrBlock *b = stk[--n];
    for (int s = 0; s < b->nsuccs; s++) {
      IrBlock *t = b->succs[s];
      if (t != j && !seen[t->id]) {
        seen[t->id] = true;
        stk[n++] = t;
      }
    }
  }
  bool hdr = false;
  for (int i = 0; i < j->npreds && !hdr; i++)
    if (!seen[j->preds[i]->id])
      hdr = true;   // a predecessor reachable only through j
  free(seen);
  free(stk);
  return hdr;
}

// What a branch on the way to P tells: `a cond b` holds for vreg a.
#define JT_CHAIN 6
typedef struct {
  IrCond cond;
  IrType type;
  int a;
  IrOperand b;
} JtFact;

typedef struct {
  int64_t *val;
  int *stamp;
  int cur;
  JtFact fact[JT_CHAIN + 1];
  int nfacts;
} JtState;

static void jt_set(JtState *s, int v, int64_t x) {
  s->val[v] = x;
  s->stamp[v] = s->cur;
}

static bool jt_get(JtState *s, IrOperand *op, IrType t, int64_t *x) {
  if (op->kind == IRO_IMM) {
    *x = canon(t, (uint64_t)op->imm);
    return true;
  }
  if (op->kind != IRO_VREG || s->stamp[op->vreg] != s->cur)
    return false;
  *x = s->val[op->vreg];
  return true;
}

static void jt_step(JtState *s, IrInst *in) {
  if (!in->has_dst)
    return;
  for (int i = 0; i < s->nfacts; i++)
    if (s->fact[i].a == in->dst || (s->fact[i].b.kind == IRO_VREG && s->fact[i].b.vreg == in->dst))
      s->fact[i--] = s->fact[--s->nfacts];
  if (in->op == IR_CONST && !irt_is_fp(in->type))
    jt_set(s, in->dst, canon(in->type, (uint64_t)in->imm));
  else if (in->op == IR_MOV && !irt_is_fp(in->type)) {
    int64_t x;
    if (jt_get(s, &in->a, in->type, &x))
      jt_set(s, in->dst, x);
    else
      s->stamp[in->dst] = 0;
  } else
    s->stamp[in->dst] = 0;
}

// The condition of an integer branch as a fact about a vreg.
static bool jt_branch_fact(IrInst *t, JtFact *f) {
  if (t->op == IR_BR && t->a.kind == IRO_VREG && !irt_is_fp(t->type)) {
    *f = (JtFact){IRC_NE, t->type, t->a.vreg, {.kind = IRO_IMM}};
    return true;
  }
  if (t->op != IR_CBR || irt_is_fp(t->type) || t->a.kind != IRO_VREG)
    return false;
  *f = (JtFact){t->cond, t->type, t->a.vreg, t->b};
  if (f->b.kind == IRO_IMM)
    f->b.imm = canon(f->type, (uint64_t)f->b.imm);
  return true;
}

// Going from b to its successor `to`.
static void jt_edge(IrFunc *fn, JtState *s, IrBlock *b, IrBlock *to) {
  IrInst *t = &b->insts[b->ninsts - 1];
  JtFact f;
  if (!jt_branch_fact(t, &f) || t->target[0] == t->target[1] || s->nfacts > JT_CHAIN)
    return;
  if (t->target[0] != to)
    f.cond = inverse_cond(f.cond);
  if (f.cond == IRC_EQ && f.b.kind == IRO_IMM && fn->vregs[f.a].type == f.type)
    jt_set(s, f.a, f.b.imm);
  s->fact[s->nfacts++] = f;
}

// 1 if a known fact makes q true, 0 if false, -1 if neither.
static int jt_known(JtState *s, JtFact *q) {
  for (int i = 0; i < s->nfacts; i++) {
    JtFact *f = &s->fact[i];
    if (f->a != q->a || f->type != q->type || f->b.kind != q->b.kind ||
        (f->b.kind == IRO_IMM ? f->b.imm != q->b.imm : f->b.vreg != q->b.vreg))
      continue;
    // Of <, =, > (signed: bits 0 to 2, unsigned: bits 3 to 5), those that the
    // condition allows.
    static const uint8_t allows[] = {
      [IRC_EQ] = 0x12, [IRC_NE] = 0x2d, [IRC_SLT] = 0x29, [IRC_SLE] = 0x3b, [IRC_SGT] = 0x2c,
      [IRC_SGE] = 0x3e, [IRC_ULT] = 0x0d, [IRC_ULE] = 0x1f, [IRC_UGT] = 0x25, [IRC_UGE] = 0x37,
    };
    uint8_t m = allows[f->cond], n = allows[q->cond];
    if (!(m & ~n))
      return 1;
    if (!(m & n & 7) || !(m & n & 0x38))
      return 0;
  }
  return -1;
}

// The successor that J's branch selects when J is entered from P, or NULL.
static IrBlock *jt_decide(Opt *o, JtState *s, IrBlock *p, IrBlock *j) {
  s->cur++;
  s->nfacts = 0;
  // The blocks that are always run just before P.
  IrBlock *chain[JT_CHAIN];
  int n = 0;
  for (IrBlock *b = p; b->npreds == 1 && n < JT_CHAIN && !b->pad && b->preds[0] != p; b = b->preds[0]) {
    if (ir_unwind(b->preds[0]))
      break;
    chain[n++] = b->preds[0];
  }
  while (n--) {
    IrBlock *b = chain[n];
    for (int k = 0; k < b->ninsts - 1; k++)
      jt_step(s, &b->insts[k]);
    jt_edge(o->f, s, b, n ? chain[n - 1] : p);
  }
  for (int k = 0; k < p->ninsts - 1; k++)
    jt_step(s, &p->insts[k]);
  jt_edge(o->f, s, p, j);
  for (int k = 0; k < j->ninsts - 1; k++)
    jt_step(s, &j->insts[k]);
  IrInst *t = &j->insts[j->ninsts - 1];
  int64_t x, y;
  if (t->op == IR_BR && jt_get(s, &t->a, t->type, &x))
    return x != 0 ? t->target[0] : t->target[1];
  if (t->op == IR_CBR && !irt_is_fp(t->type) && jt_get(s, &t->a, t->type, &x) && jt_get(s, &t->b, t->type, &y))
    return eval_int_cmp(t->cond, t->type, x, y) ? t->target[0] : t->target[1];
  JtFact q;
  int known = jt_branch_fact(t, &q) ? jt_known(s, &q) : -1;
  return known < 0 ? NULL : t->target[!known];
}

static void jump_thread(Opt *o) {
  IrFunc *f = o->f;
  ir_compute_edges(f);
  JtState st = {calloc(o->nv + 1, sizeof(int64_t)), calloc(o->nv + 1, sizeof(int)), 0};
  int nb0 = f->nblocks;
  for (int ji = 1; ji < nb0; ji++) {
    IrBlock *j = f->blocks[ji];
    if (j->ninsts < 1 || j->ninsts - 1 > JT_MAX_PRE || j->npreds < 2 || j->pad)
      continue;
    IrInst *t = &j->insts[j->ninsts - 1];
    if (t->op != IR_BR && t->op != IR_CBR)
      continue;
    if (t->target[0] == t->target[1])
      continue;
    bool ok = true;
    for (int k = 0; k < j->ninsts - 1 && ok; k++)
      ok = removable(&j->insts[k]) && j->insts[k].op != IR_CALL && j->insts[k].op != IR_CXMUL &&
           j->insts[k].op != IR_ASMOUT && j->insts[k].op != IR_TLSADDR;
    if (!ok)
      continue;
    int np = j->npreds;
    IrBlock **dec = calloc(np, sizeof(IrBlock *));
    int nthr = 0;
    for (int i = 0; i < np; i++) {
      IrBlock *p = j->preds[i];
      IrInst *e = p->ninsts ? &p->insts[p->ninsts - 1] : NULL;
      if (p == j || !e || (e->op != IR_JMP && e->op != IR_BR && e->op != IR_CBR) || ir_unwind(p) ||
          (e->op != IR_JMP && e->target[0] == e->target[1]))
        continue;
      IrBlock *s = jt_decide(o, &st, p, j);
      if (s && s != j) {
        dec[i] = s;
        nthr++;
      }
    }
    if (nthr == 0 || (nthr < np && jt_dominates_pred(f, j))) {
      free(dec);
      continue;
    }
    // Copy the preds first: the CFG is recomputed lazily (below), j->preds is
    // not touched here, but keep a private list for clarity.
    IrBlock **pl = malloc(sizeof(IrBlock *) * np);
    memcpy(pl, j->preds, sizeof(IrBlock *) * np);
    for (int i = 0; i < np; i++) {
      if (!dec[i])
        continue;
      IrBlock *p = pl[i];
      int npre = j->ninsts - 1;
      IrInst *e = &p->insts[p->ninsts - 1];
      if (e->op != IR_JMP) {          // on one side of a branch
        int side = e->target[1] == j;
        if (!npre) {
          e->target[side] = dec[i];
          o->changes++;
          continue;
        }
        IrBlock *b = ir_new_block(f);
        b->insts = malloc(sizeof(IrInst));
        b->cap = b->ninsts = 1;
        b->insts[0] = (IrInst){.op = IR_JMP, .target = {j}};
        e->target[side] = b;
        p = b;
      }
      IrInst jmp = p->insts[p->ninsts - 1];
      p->ninsts--;
      if (p->ninsts + npre + 1 > p->cap) {
        p->cap = 2 * (p->ninsts + npre + 1);
        p->insts = realloc(p->insts, sizeof(IrInst) * p->cap);
      }
      for (int k = 0; k < npre; k++)
        p->insts[p->ninsts++] = j->insts[k];
      jmp.target[0] = dec[i];
      p->insts[p->ninsts++] = jmp;
      o->changes++;
    }
    free(pl);
    free(dec);
    ir_compute_edges(f);
  }
  free(st.val);
  free(st.stamp);
}

// Definition forwarding: `t = op ...` immediately followed by `v = mov t`,
// where t has no other use, becomes `v = op ...`. The operands are read before
// the result is written, so the old value of v (if an operand) is read as
// before; t disappears entirely, so nothing else can observe the change. The
// use count is the one taken at the start of the round, which is what makes
// "no other use" exact here (this pass runs before any rewrite).
static void forward_defs(Opt *o) {
  IrFunc *f = o->f;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    bool *drop = NULL;
    for (int k = 1; k < b->ninsts; k++) {
      IrInst *m = &b->insts[k], *p = &b->insts[k - 1];
      if (drop && drop[k - 1])
        continue;   // p is a MOV that is being removed
      // t = load.4 I32 [a]; d = zext/sext32 t (t used once) -> d = load.4 I64.
      if ((m->op == IR_ZEXT || m->op == IR_SEXT) && m->type == IRT_I64 && m->bits == 32 &&
          m->a.kind == IRO_VREG && p->op == IR_LOAD && p->type == IRT_I32 &&
          p->mem_size == 4 && p->has_dst && p->dst == m->a.vreg && o->uses[p->dst] == 1 &&
          p->dst != m->dst && !(p->addr.kind == IRA_VREG && p->addr.vreg == m->dst) &&
          !(p->addr.has_index && p->addr.index == m->dst)) {
        o->uses[p->dst] = 0;
        p->type = IRT_I64;
        p->mem_signed = m->op == IR_SEXT;
        p->dst = m->dst;
        if (!drop)
          drop = calloc(b->ninsts, sizeof(bool));
        drop[k] = true;
        o->changes++;
        continue;
      }
      if (m->op != IR_MOV || m->a.kind != IRO_VREG || !p->has_dst || ir_is_terminator(p->op))
        continue;
      int t = m->a.vreg, v = m->dst;
      if (p->dst != t || t == v || o->uses[t] != 1)
        continue;
      p->dst = v;
      if (!drop)
        drop = calloc(b->ninsts, sizeof(bool));
      drop[k] = true;
      o->uses[t] = 0;
      o->changes++;
    }
    if (!drop)
      continue;
    int n = 0;
    for (int k = 0; k < b->ninsts; k++) {
      if (drop[k])
        continue;
      if (n != k)
        b->insts[n] = b->insts[k];
      n++;
    }
    b->ninsts = n;
    free(drop);
  }
}

// Dead code elimination: backward liveness over vregs, then removal of
// side-effect-free definitions whose result is dead. Stores, calls, copies,
// zeroing, parameters, volatile loads and terminators are kept.
static bool removable(IrInst *in) {
  if (!in->has_dst)
    return false;
  switch (in->op) {
  case IR_LOAD:
    return !in->is_volatile;
  case IR_INSN:
  case IR_CONST: case IR_MOV: case IR_ADD: case IR_SUB: case IR_MUL:
  case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM: case IR_AND: case IR_OR:
  case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR: case IR_NEG: case IR_NOT:
  case IR_ADDO: case IR_SUBO: case IR_MULO: case IR_SMULH: case IR_UMULH:
  case IR_CLZ: case IR_CTZ: case IR_POPCNT: case IR_BSWAP:
  case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: case IR_FNEG: case IR_CMP:
  case IR_SEXT: case IR_ZEXT: case IR_TRUNC: case IR_SITOF: case IR_UITOF:
  case IR_FTOSI: case IR_FTOUI: case IR_FEXT: case IR_FTRUNC: case IR_BITCAST:
  case IR_ADDR: case IR_CXMUL: case IR_ASMOUT: case IR_LPAD: case IR_TLSADDR:
    return true;
  default:
    return false;
  }
}

// Liveness is a problem only of the vregs that some block reads before it
// writes them; the others (most of them) live inside one block. Only the
// former get a bit in the sets.
static void dce(Opt *o) {
  IrFunc *f = o->f;
  ir_compute_edges(f);
  int nb = f->nblocks, ng = 0;
  int *bit = malloc(sizeof(int) * (o->nv + 1));    // vreg -> bit, or -1
  int *glob = malloc(sizeof(int) * (o->nv + 1));   // bit -> vreg
  int *mark = calloc(o->nv + 1, sizeof(int));      // the last block (+ 1) that ...
  memset(bit, 0xff, sizeof(int) * (o->nv + 1));
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      int **ptrs;
      int n = inst_uses(in, &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (mark[v] != i + 1 && bit[v] < 0) {      // ... defines it
          bit[v] = ng;
          glob[ng++] = v;
        }
      }
      if (in->has_dst)
        mark[in->dst] = i + 1;
    }
  }
  int w = (ng + 63) / 64;
  // live-in = gen | (live-out & ~kill), live-out = union of successors' live-in.
  uint64_t *kill = calloc((size_t)nb * 2 * w + w + 1, 8), *lin = kill + (size_t)nb * w;
  uint64_t *live = lin + (size_t)nb * w;
  if (w) {
    for (int i = 0; i < nb; i++) {
      IrBlock *b = f->blocks[i];
      uint64_t *g = lin + (size_t)i * w, *kl = kill + (size_t)i * w;
      for (int k = 0; k < b->ninsts; k++) {
        IrInst *in = &b->insts[k];
        int **ptrs;
        int n = inst_uses(in, &ptrs);
        for (int u = 0; u < n; u++) {
          int j = bit[*ptrs[u]];
          if (j >= 0 && !bget(kl, j))
            bset(g, j);
        }
        if (in->has_dst && bit[in->dst] >= 0)
          bset(kl, bit[in->dst]);
      }
    }
    bool *dirty = malloc(nb), changed = true;
    memset(dirty, 1, nb);
    while (changed) {
      changed = false;
      for (int i = nb - 1; i >= 0; i--) {
        if (!dirty[i])
          continue;
        dirty[i] = false;
        IrBlock *b = f->blocks[i];
        uint64_t *li = lin + (size_t)i * w, *kl = kill + (size_t)i * w, diff = 0;
        for (int s = 0; s < b->nsuccs; s++) {
          uint64_t *ls = lin + (size_t)b->succs[s]->id * w;
          for (int q = 0; q < w; q++) {
            uint64_t v = li[q] | (ls[q] & ~kl[q]);
            diff |= v ^ li[q];
            li[q] = v;
          }
        }
        if (diff)
          for (int q = 0; q < b->npreds; q++) {
            dirty[b->preds[q]->id] = true;
            changed = true;
          }
      }
    }
    free(dirty);
  }
  int removed = 0;
  bool *keep = NULL;
  int keepcap = 0;
  memset(mark, 0, sizeof(int) * (o->nv + 1));      // ... needs it, going up
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    for (int q = 0; q < w; q++)
      live[q] = 0;
    for (int s = 0; s < b->nsuccs; s++) {
      uint64_t *ls = lin + (size_t)b->succs[s]->id * w;
      for (int q = 0; q < w; q++)
        live[q] |= ls[q];
    }
    for (int q = 0; q < w; q++)
      for (uint64_t x = live[q]; x; x &= x - 1)
        mark[glob[q * 64 + __builtin_ctzll(x)]] = i + 1;
    if (b->ninsts > keepcap) {
      keepcap = 2 * b->ninsts;
      keep = realloc(keep, keepcap);
    }
    int gone = 0;
    bool asm_used = false;    // a result of the next asm statement is read
    for (int k = b->ninsts - 1; k >= 0; k--) {
      IrInst *in = &b->insts[k];
      bool dead = in->has_dst && mark[in->dst] != i + 1 && removable(in);
      if (in->op == IR_ASMOUT)
        asm_used |= !dead;
      if (in->op == IR_ASM) {
        dead = !asm_used && ir_asm_removable(in);
        asm_used = false;
      } else if (in->op == IR_INSN && !in->has_dst) {
        dead = !asm_used && in->insn->kind != INSN_STORE;
        asm_used = false;
      }
      keep[k] = !dead;
      if (dead) {
        gone++;
        continue;
      }
      if ((in->op == IR_CALL || ir_is_atomic(in)) && in->has_dst && mark[in->dst] != i + 1 && !in->aggr &&
          !(k + 1 < b->ninsts && in[1].op == IR_RES2))
        in->has_dst = false;   // nothing reads the result
      if (in->has_dst)
        mark[in->dst] = 0;
      int **ptrs;
      int n = inst_uses(in, &ptrs);
      for (int u = 0; u < n; u++)
        mark[*ptrs[u]] = i + 1;
    }
    if (gone) {
      int m = 0;
      for (int k = 0; k < b->ninsts; k++) {
        if (!keep[k])
          continue;
        if (m != k)
          b->insts[m] = b->insts[k];
        m++;
      }
      b->ninsts = m;
    }
    removed += gone;
  }
  o->changes += removed;
  free(keep);
  free(kill);
  free(bit);
  free(glob);
  free(mark);
}

// --- Loop-invariant code motion ----------------------------------------------
//
// licm_step finds one natural loop with something to hoist, moves its
// invariant instructions into a preheader and returns true; the driver repeats
// it until nothing moves (each move goes one loop level outward, so this ends).
//
// A natural loop: for a back edge p -> h (h dominates p), the body is h plus
// every block that reaches p without passing h. A preheader is a block whose
// only successor is h, reached from every edge into h from outside the loop.
//
// An instruction I of the loop moves to the preheader when all of these hold:
//  - its operation is pure and cannot trap (integer arithmetic except division
//    and remainder, conversions except FTOSI/FTOUI, fp arithmetic, compares,
//    address computations, constants). Stores, calls and division are never
//    moved: a division may trap on a path the loop guards. Loads are, when
//    nothing in the loop can write what they read (LoopMem) and they cannot
//    trap or are executed whenever the loop is entered.
//  - I defines its dst and no other instruction in the function defines dst.
//    So the value of dst is always the value I computes.
//  - Every use of dst is dominated by I (in the same block, after I). So every
//    read of dst sees I's value; running I earlier changes no read.
//  - Every vreg I reads is either not defined in the loop (its value is the
//    same at I's execution and at the preheader, since the loop does not
//    write it and the path into the loop goes through the preheader) or is
//    defined by an instruction already hoisted. Hoisting in the order found
//    keeps definitions before their uses.
//
// The copies made into the preheader keep their relative order, so the order
// of definitions is the order of the dependency chain above.

static bool mem_fwd_enabled(void);

static bool licm_pure(IrInst *in) {
  switch (in->op) {
  case IR_INSN:
    return in->has_dst && !in->insn_mem;
  case IR_CONST: case IR_MOV: case IR_ADD: case IR_SUB: case IR_MUL:
  case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR:
  case IR_NEG: case IR_NOT: case IR_ADDO: case IR_SUBO: case IR_MULO:
  case IR_SMULH: case IR_UMULH:
  case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: case IR_FNEG: case IR_CMP:
  case IR_SEXT: case IR_ZEXT: case IR_TRUNC: case IR_SITOF: case IR_UITOF:
  case IR_FEXT: case IR_FTRUNC: case IR_BITCAST: case IR_ADDR: case IR_TLSADDR:
    return true;
  default:
    return false;
  }
}

// The dominator tree, as preorder intervals: block a dominates block b when
// b's number lies in [pre[a], last[a]].
typedef struct { int *pre, *last, *idom; } Dom;

static bool dominates(const Dom *d, int a, int b) {
  return d->pre[b] >= d->pre[a] && d->pre[b] <= d->last[a];
}

static void dom_free(Dom *d) {
  free(d->pre);
  free(d->last);
  free(d->idom);
}

// Every block must be reachable (ir_remove_unreachable). Immediate dominators
// by iteration over reverse postorder (Cooper, Harvey and Kennedy).
static Dom compute_dominators(IrFunc *f) {
  int nb = f->nblocks;
  int *mem = malloc(sizeof(int) * 5 * nb);
  int *post = mem, *order = mem + nb, *stk = mem + 2 * nb, *next = mem + 3 * nb, *size = mem + 4 * nb;
  Dom d = {malloc(sizeof(int) * nb), malloc(sizeof(int) * nb), malloc(sizeof(int) * nb)};
  int *idom = d.idom, sp = 0, n = 0;
  for (int i = 0; i < nb; i++) {
    next[i] = 0;
    post[i] = -1;       // -1: not seen
    idom[i] = -1;
  }
  stk[sp++] = 0;
  post[0] = -2;
  while (sp) {
    int u = stk[sp - 1];
    IrBlock *b = f->blocks[u];
    if (next[u] < b->nsuccs) {
      int v = b->succs[next[u]++]->id;
      if (post[v] == -1) {
        post[v] = -2;
        stk[sp++] = v;
      }
    } else {
      post[u] = n;
      order[n++] = u;
      sp--;
    }
  }
  idom[0] = 0;
  bool changed = true;
  while (changed) {
    changed = false;
    for (int r = n - 2; r >= 0; r--) {
      int u = order[r], m = -1;
      IrBlock *b = f->blocks[u];
      for (int q = 0; q < b->npreds; q++) {
        int x = b->preds[q]->id;
        if (idom[x] < 0)
          continue;
        if (m < 0) {
          m = x;
          continue;
        }
        while (x != m) {
          while (post[x] < post[m])
            x = idom[x];
          while (post[m] < post[x])
            m = idom[m];
        }
      }
      if (idom[u] != m) {
        idom[u] = m;
        changed = true;
      }
    }
  }
  // Subtree sizes, children before parents; then preorder numbers, parents
  // first: each child takes the next free part of its parent's interval.
  for (int i = 0; i < nb; i++)
    size[i] = 1;
  for (int r = 0; r < n - 1; r++)
    size[idom[order[r]]] += size[order[r]];
  d.pre[0] = 0;
  next[0] = 1;
  for (int r = n - 2; r >= 0; r--) {
    int u = order[r], q = idom[u];
    d.pre[u] = next[q];
    next[q] += size[u];
    next[u] = d.pre[u] + 1;
  }
  for (int i = 0; i < nb; i++)
    d.last[i] = d.pre[i] + size[i] - 1;
  free(mem);
  return d;
}

// An instruction whose right operand is an I64 immediate outside the signed
// 32-bit range: the emitters must build it in a register (a movabs) each time.
static bool wide_imm_inst(IrInst *in) {
  if (in->type != IRT_I64 || in->b.kind != IRO_IMM || imm_fits32(IRT_I64, in->b.imm))
    return false;
  switch (in->op) {
  case IR_ADD: case IR_SUB: case IR_MUL:
  case IR_SDIV: case IR_UDIV: case IR_SREM: case IR_UREM:
  case IR_AND: case IR_OR: case IR_XOR:
  case IR_SMULH: case IR_UMULH:
  case IR_ADDO: case IR_SUBO: case IR_MULO:
  case IR_CMP: case IR_CBR:
    return true;
  default:
    return false;
  }
}

// Moves the invariant instructions of one loop to a preheader. Returns true
// when the function changed.
static bool range_overlap(const IrAddr *a, int na, const IrAddr *b, int nb);
static int mem_size_of(IrInst *in);
static bool insn_stores(IrInst *in) { return in->op == IR_INSN && in->insn->kind == INSN_STORE; }

// What a loop writes.
typedef struct {
  IrInst **w;      // its stores, and copies and calls that may write anything
  int n, cap;
  int *exits;      // the blocks that leave it or jump back to the header
  int nexits;
} LoopMem;

// Whether the write w may change what the load in reads. The loop does not
// change in's address. escaped: the slots whose address is taken.
static bool may_write(IrInst *w, IrInst *in, const bool *escaped) {
  bool own = in->addr.kind == IRA_SLOT && !escaped[in->addr.slot];   // reached only by its slot
  if (w->op != IR_STORE && w->op != IR_VSTORE && w->op != IR_INSN)
    return !own;
  const IrAddr *a = &w->addr, *b = &in->addr;
  if (a->kind == b->kind && (a->kind == IRA_SLOT   ? a->slot == b->slot
                             : a->kind == IRA_SYM ? a->sym == b->sym
                                                  : a->vreg == b->vreg))
    return range_overlap(a, mem_size_of(w), b, in->mem_size);
  if (own || (a->kind != IRA_VREG && b->kind != IRA_VREG))
    return false;
  if (a->kind == IRA_SLOT && !escaped[a->slot])
    return false;
  return !w->alias || !in->alias || w->alias == in->alias;
}

// Whether the load in, in block b of the loop, can be done before the loop.
static bool load_can_move(LoopMem *m, const Dom *dom, IrInst *in, int b, const bool *escaped) {
  if (in->is_volatile)
    return false;
  for (int i = 0; i < m->n; i++)
    if (may_write(m->w[i], in, escaped)) {
      // It comes first for the next load, which it is likely to hold back too.
      IrInst *w = m->w[i];
      m->w[i] = m->w[0];
      m->w[0] = w;
      return false;
    }
  if (in->addr.kind != IRA_VREG && !in->addr.has_index)
    return true;
  for (int i = 0; i < m->n; i++)
    if (m->w[i]->op == IR_CALL || m->w[i]->op == IR_ASM)
      return false;   // it may not come back
  for (int i = 0; i < m->nexits; i++)
    if (!dominates(dom, b, m->exits[i]))
      return false;
  return m->nexits > 0;
}

// Whether block b of the loop with header h runs in each iteration.
static bool each_time(const Dom *dom, IrBlock *h, int b) {
  for (int q = 0; q < h->npreds; q++)
    if (dominates(dom, h->id, h->preds[q]->id) && !dominates(dom, b, h->preds[q]->id))
      return false;
  return true;
}

static void loop_mem(IrFunc *f, const Dom *dom, int h, const bool *inloop, LoopMem *m) {
  m->n = m->nexits = 0;
  for (int i = 0; i < f->nblocks; i++) {
    if (!inloop[i])
      continue;
    IrBlock *b = f->blocks[i];
    bool out = false;
    for (int s = 0; s < b->nsuccs; s++)
      out |= !inloop[b->succs[s]->id] || b->succs[s]->id == h;
    if (out || !b->nsuccs)
      m->exits[m->nexits++] = i;
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op != IR_STORE && in->op != IR_VSTORE && in->op != IR_COPY && in->op != IR_ZERO &&
          in->op != IR_CALL && in->op != IR_ASM && !insn_stores(in) && !ir_is_atomic(in))
        continue;
      if (m->n == m->cap) {
        m->cap = m->cap ? 2 * m->cap : 32;
        m->w = realloc(m->w, sizeof(IrInst *) * m->cap);
      }
      m->w[m->n++] = in;
    }
  }
}

// Whether f may have a loop: a loop has an edge to an earlier block or to its
// own, whatever the order of the blocks. Most small functions have none.
static bool may_loop(IrFunc *f) {
  for (int i = 0; i < f->nblocks; i++)
    for (int s = 0; s < f->blocks[i]->nsuccs; s++)
      if (f->blocks[i]->succs[s]->id <= i)
        return true;
  return false;
}

static bool licm_step(IrFunc *f) {
  ir_drop_unreachable(f);   // also computes predecessors and successors
  int nb = f->nblocks;
  int nv = f->nvregs;
  if (nb < 2 || !may_loop(f))
    return false;
  Dom dom = compute_dominators(f);

  // Definition counts and the (single) definition site of each vreg.
  int *ndefs = calloc(nv + 1, sizeof(int));
  int *defb = calloc(nv + 1, sizeof(int)), *defk = calloc(nv + 1, sizeof(int));
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      if (!b->insts[k].has_dst)
        continue;
      int d = b->insts[k].dst;
      ndefs[d]++;
      defb[d] = i;
      defk[d] = k;
    }
  }

  // Dominance of every use by the (single) definition of its vreg.
  bool *dom_uses = malloc(sizeof(bool) * (nv + 1));
  for (int v = 0; v <= nv; v++)
    dom_uses[v] = ndefs[v] == 1;
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      int **ptrs;
      int n = inst_uses(&b->insts[k], &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (!dom_uses[v])
          continue;
        int db = defb[v];
        bool ok = dominates(&dom, db, i) && (i != db || k > defk[v]);
        if (!ok)
          dom_uses[v] = false;
      }
    }
  }

  bool did = false;
  bool *inloop = malloc(nb);
  int *varies = calloc(nv + 1, sizeof(int));   // == h: defined in loop h, and not hoisted
  // hoisted: per instruction, hat[i] on for block i. Nothing is marked in it
  // until a loop changes, and that loop is the last one.
  int *hat = malloc(sizeof(int) * (nb + 1)), total = 0;
  for (int i = 0; i < nb; i++) {
    hat[i] = total;
    total += f->blocks[i]->ninsts;
  }
  bool *hoisted = calloc(total + 1, sizeof(bool));
  int *stack = malloc(sizeof(int) * (nb + 1));
  LoopMem mem = {.exits = malloc(sizeof(int) * nb)};
  bool *escaped = calloc(f->nslots + 1, sizeof(bool));
  for (int i = 0; i < nb; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      if (in->op == IR_ADDR && in->addr.kind == IRA_SLOT)
        escaped[in->addr.slot] = true;
    }
  for (int h = 1; h < nb && !did; h++) {
    IrBlock *hb = f->blocks[h];
    // Back edges into h: loop body = h plus the blocks that reach a latch.
    bool has_latch = false;
    for (int q = 0; q < hb->npreds && !has_latch; q++)
      has_latch = dominates(&dom, h, hb->preds[q]->id);
    if (!has_latch || hb->pad)   // nothing can come before a landing pad
      continue;
    memset(inloop, 0, nb);
    inloop[h] = true;
    int sp = 0;
    for (int q = 0; q < hb->npreds; q++) {
      int p = hb->preds[q]->id;
      if (!inloop[p] && dominates(&dom, h, p)) {
        inloop[p] = true;
        stack[sp++] = p;
      }
    }
    while (sp) {
      int x = stack[--sp];
      IrBlock *xb = f->blocks[x];
      for (int q = 0; q < xb->npreds; q++) {
        int pid = xb->preds[q]->id;
        if (!inloop[pid]) {
          inloop[pid] = true;
          stack[sp++] = pid;
        }
      }
    }

    if (ir_opt_level >= 2 && mem_fwd_enabled())
      loop_mem(f, &dom, h, inloop, &mem);
    // Vregs defined in the loop; the invariant ones start as those with no
    // definition in the loop at all.
    // posb: the instructions that may move if their operands are invariant.
    int npos = 0, npos_cap = 0;
    struct { int b, k; } *posb = NULL;
    for (int i = 0; i < nb; i++) {
      if (!inloop[i])
        continue;
      IrBlock *b = f->blocks[i];
      for (int k = 0; k < b->ninsts; k++) {
        IrInst *in = &b->insts[k];
        if (!in->has_dst)
          continue;
        varies[in->dst] = h;
        bool load = in->op == IR_LOAD && ir_opt_level >= 2 && mem_fwd_enabled();
        if (!(load || licm_pure(in)) || ndefs[in->dst] != 1 || !dom_uses[in->dst])
          continue;
        if (npos == npos_cap) {
          npos_cap = npos_cap ? 2 * npos_cap : 32;
          posb = realloc(posb, sizeof(*posb) * npos_cap);
        }
        posb[npos].b = i;
        posb[npos++].k = k;
      }
    }

    // Candidates in marking order (a valid order for the preheader).
    int ncand = 0;
    int *cb = malloc(sizeof(int) * (npos + 1)), *ck = malloc(sizeof(int) * (npos + 1));
    bool changed = true;
    while (changed) {
      changed = false;
      int rest = 0;
      for (int c = 0; c < npos; c++) {
        IrInst *in = &f->blocks[posb[c].b]->insts[posb[c].k];
        int **ptrs;
        int n = inst_uses(in, &ptrs);
        bool ok = true;
        for (int u = 0; u < n && ok; u++)
          if (varies[*ptrs[u]] == h)
            ok = false;
        if (!ok) {
          posb[rest++] = posb[c];
          continue;
        }
        // (Its address does not change in the loop, as may_write wants it.)
        if (in->op == IR_LOAD && !load_can_move(&mem, &dom, in, posb[c].b, escaped))
          continue;
        // This one may be a call: not from a path that the loop does not always take.
        if (in->op == IR_TLSADDR && !each_time(&dom, hb, posb[c].b))
          continue;
        hoisted[hat[posb[c].b] + posb[c].k] = true;
        varies[in->dst] = 0;
        cb[ncand] = posb[c].b;
        ck[ncand++] = posb[c].k;
        changed = true;
      }
      npos = rest;
    }
    free(posb);

    // Wide immediates left in the loop (level >= 2): their distinct values,
    // each loaded once into a vreg of the preheader.
    int nw = 0, wcap = 0;
    int64_t *wval = NULL;
    if (ir_opt_level >= 2) {
      for (int i = 0; i < nb; i++) {
        if (!inloop[i])
          continue;
        IrBlock *b = f->blocks[i];
        for (int k = 0; k < b->ninsts; k++) {
          if (hoisted[hat[i] + k] || !wide_imm_inst(&b->insts[k]))
            continue;
          int64_t v = b->insts[k].b.imm;
          int q = 0;
          while (q < nw && wval[q] != v)
            q++;
          if (q == nw) {
            if (nw == wcap) {
              wcap = wcap ? 2 * wcap : 4;
              wval = realloc(wval, sizeof(int64_t) * wcap);
            }
            wval[nw++] = v;
          }
        }
      }
    }
    int *wreg = malloc(sizeof(int) * (nw + 1));

    if (ncand > 0 || nw > 0) {
      // Snapshot the moved instructions and the block pointers before the
      // layout changes: inserting the preheader shifts block indexes.
      IrInst *hin = malloc(sizeof(IrInst) * ncand);
      for (int c = 0; c < ncand; c++)
        hin[c] = f->blocks[cb[c]]->insts[ck[c]];
      IrBlock **lb = malloc(sizeof(IrBlock *) * nb);
      memcpy(lb, f->blocks, sizeof(IrBlock *) * nb);
      // Find or create the preheader.
      int nout = 0, out_idx = -1;
      for (int q = 0; q < hb->npreds; q++)
        if (!inloop[hb->preds[q]->id]) {
          nout++;
          out_idx = q;
        }
      IrBlock *ph = NULL;
      if (nout == 1) {
        IrBlock *pp = hb->preds[out_idx];
        IrInst *pt = pp->ninsts ? &pp->insts[pp->ninsts - 1] : NULL;
        if (pt && pt->op == IR_JMP && pt->target[0] == hb)
          ph = pp;
      }
      if (!ph) {
        // A new block in layout order just before the header. It is entered
        // from the outside predecessors only, and its one successor is h.
        IrBlock *nbk = ir_new_block(f);
        int pos = h;
        memmove(&f->blocks[pos + 1], &f->blocks[pos], sizeof(IrBlock *) * (f->nblocks - 1 - pos));
        f->blocks[pos] = nbk;
        IrInst *jmp = ir_append(nbk, IR_JMP);
        jmp->target[0] = hb;
        for (int q = 0; q < hb->npreds; q++) {
          IrBlock *pp = hb->preds[q];
          if (inloop[pp->id] || pp->ninsts == 0)
            continue;
          IrInst *pt = &pp->insts[pp->ninsts - 1];
          if (pt->op == IR_JMP || pt->op == IR_BR || pt->op == IR_CBR)
            for (int s = 0; s < (pt->op == IR_JMP ? 1 : 2); s++)
              if (pt->target[s] == hb)
                pt->target[s] = nbk;
        }
        ph = nbk;
      }
      // Insert the hoisted instructions before the preheader's jump.
      IrInst jmp;
      memset(&jmp, 0, sizeof(jmp));
      bool had_jmp = ph->ninsts && ph->insts[ph->ninsts - 1].op == IR_JMP;
      if (had_jmp) {
        jmp = ph->insts[ph->ninsts - 1];
        ph->ninsts--;
      }
      for (int c = 0; c < ncand; c++) {
        IrInst *d = ir_append(ph, hin[c].op);
        *d = hin[c];
      }
      free(hin);
      for (int q = 0; q < nw; q++) {
        wreg[q] = ir_new_vreg(f, IRT_I64, NULL);
        IrInst *d = ir_append(ph, IR_CONST);
        d->type = IRT_I64;
        d->has_dst = true;
        d->dst = wreg[q];
        d->imm = wval[q];
      }
      if (had_jmp) {
        IrInst *d = ir_append(ph, IR_JMP);
        *d = jmp;
      }
      // Remove them from the loop blocks.
      for (int i = 0; i < nb; i++) {
        if (!inloop[i])
          continue;
        IrBlock *b = lb[i];
        int m = 0;
        for (int k = 0; k < b->ninsts; k++) {
          if (hoisted[hat[i] + k])
            continue;
          if (m != k)
            b->insts[m] = b->insts[k];
          m++;
        }
        b->ninsts = m;
      }
      // The loop's wide immediates now read their preheader vregs.
      for (int i = 0; i < nb && nw > 0; i++) {
        if (!inloop[i])
          continue;
        IrBlock *b = lb[i];
        for (int k = 0; k < b->ninsts; k++) {
          IrInst *in = &b->insts[k];
          if (!wide_imm_inst(in))
            continue;
          for (int q = 0; q < nw; q++)
            if (wval[q] == in->b.imm) {
              in->b = (IrOperand){.kind = IRO_VREG, .vreg = wreg[q], .imm = 0, .type = IRT_I64, .aggr = NULL};
              break;
            }
        }
      }
      free(lb);
      did = true;
    }
    free(wval);
    free(wreg);
    free(cb);
    free(ck);
  }
  free(inloop);
  free(varies);
  free(hat);
  free(hoisted);
  free(stack);
  free(mem.w);
  free(mem.exits);
  free(escaped);
  free(dom_uses);
  free(ndefs);
  free(defb);
  free(defk);
  dom_free(&dom);
  if (did)
    ir_compute_edges(f);
  return did;
}

// --- Division by a constant ----------------------------------------------------
//
// x / d and x % d for a constant d are rewritten with a high multiply
// (IR_SMULH / IR_UMULH) and shifts, with the magic numbers of Granlund and
// Montgomery, "Division by Invariant Integers using Multiplication" (PLDI
// 1994): signed for |d| >= 2 (Figure 5.2), unsigned for d >= 3 that is not a
// power of two, in the add form (Figure 4.1). Powers of two are already
// shifts for UDIV (simplify_int_bin). The results are exact for every
// dividend, with C's truncation toward zero. Both emitters implement the high
// multiplies; lower_const_div is a switch for bisecting.
//
// Signed, width N, |d| >= 2, l = ceil(log2 |d|), m' = 1 + floor(2^(N+l-1) / |d|)
// reduced to a signed N-bit value (m' = m - 2^N), s = l - 1:
//   q0 = SAR(n + SMULH(m', n), s) - SAR(n, N-1);  q = d < 0 ? -q0 : q0.
// Unsigned, d not a power of two, l = ceil(log2 d), m = floor(2^N (2^l - d) / d) + 1
// (which must be below 2^N), s = l - 1:
//   t = UMULH(m, n);  q = (t + ((n - t) >> 1)) >> s.
// Both were checked exhaustively on the host against C division for the
// divisors listed in tests/ir/opt_check.sh.
static const bool lower_const_div = true;

typedef struct {
  IrInst *v;
  int n, cap;
} InstBuf;

static void ib_push(InstBuf *ib, IrInst in) {
  if (ib->n == ib->cap) {
    ib->cap = ib->cap ? 2 * ib->cap : 16;
    ib->v = realloc(ib->v, sizeof(IrInst) * ib->cap);
  }
  ib->v[ib->n++] = in;
}

static void ib_bin(IrFunc *f, InstBuf *ib, IrOp op, IrType t, int dst, int a, IrOperand b, IrInst *orig) {
  IrInst in;
  memset(&in, 0, sizeof(in));
  in.op = op;
  in.type = t;
  in.has_dst = true;
  in.dst = dst;
  in.a = ir_vreg_op(f, a);
  in.b = b;
  in.tok = orig->tok;
  ib_push(ib, in);
}

static bool signed_magic(int64_t d, IrType t, int64_t *m, int *sh) {
  int N = t == IRT_I32 ? 32 : 64;
  if (d == 0 || d == 1 || d == -1)
    return false;
  u128 ad = d < 0 ? (uint64_t)0 - (uint64_t)d : (uint64_t)d;   // exact for INT_MIN
  int l = 0;
  while (((u128)1 << l) < ad)
    l++;
  u128 mm = 1 + (((u128)1 << (N + l - 1)) / ad);
  *m = canon(t, (uint64_t)mm);   // m - 2^N as a signed N-bit value
  *sh = l - 1;
  return true;
}

static bool unsigned_magic(uint64_t d, IrType t, int64_t *m, int *sh) {
  int N = t == IRT_I32 ? 32 : 64;
  if (d < 3 || is_pow2(d))
    return false;
  int l = 0;
  while (((u128)1 << l) < d)
    l++;
  u128 mm = (((u128)1 << N) * (((u128)1 << l) - d)) / d + 1;
  if (mm >= ((u128)1 << N))
    return false;
  *m = canon(t, (uint64_t)mm);
  *sh = l - 1;
  return true;
}

// Expands one division or remainder by a constant into ib. Returns false,
// emitting nothing, when the instruction is not lowered. Temporaries are
// fresh single-definition vregs. The original dst is written only by the
// last instruction, which reads the operand a only before that write.
static bool lower_div(IrFunc *f, IrInst *in, InstBuf *ib) {
  if (in->b.kind != IRO_IMM || in->a.kind != IRO_VREG)
    return false;
  IrType t = in->type;
  if (t != IRT_I32 && t != IRT_I64)
    return false;
  bool sgn = in->op == IR_SDIV || in->op == IR_SREM;
  bool rem = in->op == IR_SREM || in->op == IR_UREM;
  int a = in->a.vreg, N = t == IRT_I32 ? 32 : 64;
  int64_t m;
  int sh;
  InstBuf local = {NULL, 0, 0};
  int q = rem ? ir_new_vreg(f, t, NULL) : in->dst;
  int64_t d = in->b.imm;
  if (sgn && in->exact && !rem && d > 1) {
    // Shift out the factor 2^k and multiply by the inverse of the odd one.
    int k = __builtin_ctzll(d);
    uint64_t odd = (uint64_t)d >> k, inv = odd;
    for (int i = 0; i < 5; i++)
      inv *= 2 - odd * inv;
    int s = odd == 1 ? q : k ? ir_new_vreg(f, t, NULL) : a;
    if (k) {
      ib_bin(f, &local, IR_SAR, t, s, a, ir_imm_op(k, t), in);
      local.v[local.n - 1].exact = true;
    }
    if (odd != 1)
      ib_bin(f, &local, IR_MUL, t, q, s, ir_imm_op(canon(t, inv), t), in);
  } else if (sgn && d > 1 && is_pow2((uint64_t)d)) {
    // The quotient rounds toward 0: add d - 1 to a negative dividend first.
    int k = log2u((uint64_t)d);
    int u = ir_new_vreg(f, t, NULL), v = ir_new_vreg(f, t, NULL), s = a;
    if (k > 1)
      ib_bin(f, &local, IR_SAR, t, s = ir_new_vreg(f, t, NULL), a, ir_imm_op(N - 1, t), in);
    ib_bin(f, &local, IR_SHR, t, u, s, ir_imm_op(N - k, t), in);
    ib_bin(f, &local, IR_ADD, t, v, a, ir_vreg_op(f, u), in);
    if (rem) {
      int w = ir_new_vreg(f, t, NULL);
      ib_bin(f, &local, IR_AND, t, w, v, ir_imm_op(-d, t), in);
      ib_bin(f, &local, IR_SUB, t, in->dst, a, ir_vreg_op(f, w), in);
      rem = false;
    } else {
      ib_bin(f, &local, IR_SAR, t, q, v, ir_imm_op(k, t), in);
    }
  } else if (sgn) {
    if (!signed_magic(d, t, &m, &sh))
      return false;
    int h = ir_new_vreg(f, t, NULL), s1 = ir_new_vreg(f, t, NULL), s2 = ir_new_vreg(f, t, NULL);
    int s3 = ir_new_vreg(f, t, NULL), q0 = d < 0 ? ir_new_vreg(f, t, NULL) : q;
    ib_bin(f, &local, IR_SMULH, t, h, a, ir_imm_op(m, t), in);
    ib_bin(f, &local, IR_ADD, t, s1, a, ir_vreg_op(f, h), in);
    ib_bin(f, &local, IR_SAR, t, s2, s1, ir_imm_op(sh, t), in);
    ib_bin(f, &local, IR_SAR, t, s3, a, ir_imm_op(N - 1, t), in);
    ib_bin(f, &local, IR_SUB, t, q0, s2, ir_vreg_op(f, s3), in);
    if (d < 0) {
      IrInst neg;
      memset(&neg, 0, sizeof(neg));
      neg.op = IR_NEG;
      neg.type = t;
      neg.has_dst = true;
      neg.dst = q;
      neg.a = ir_vreg_op(f, q0);
      neg.tok = in->tok;
      ib_push(&local, neg);
    }
  } else {
    uint64_t d = uwide(t, in->b.imm);
    if (!unsigned_magic(d, t, &m, &sh))
      return false;
    int th = ir_new_vreg(f, t, NULL), u = ir_new_vreg(f, t, NULL), v = ir_new_vreg(f, t, NULL);
    int w = ir_new_vreg(f, t, NULL);
    ib_bin(f, &local, IR_UMULH, t, th, a, ir_imm_op(m, t), in);
    ib_bin(f, &local, IR_SUB, t, u, a, ir_vreg_op(f, th), in);
    ib_bin(f, &local, IR_SHR, t, v, u, ir_imm_op(1, t), in);
    ib_bin(f, &local, IR_ADD, t, w, th, ir_vreg_op(f, v), in);
    ib_bin(f, &local, IR_SHR, t, q, w, ir_imm_op(sh, t), in);
  }
  if (rem) {
    int r0 = ir_new_vreg(f, t, NULL);
    ib_bin(f, &local, IR_MUL, t, r0, q, ir_imm_op(in->b.imm, t), in);
    ib_bin(f, &local, IR_SUB, t, in->dst, a, ir_vreg_op(f, r0), in);
  }
  for (int i = 0; i < local.n; i++)
    ib_push(ib, local.v[i]);
  free(local.v);
  return true;
}

// Rewrites the constant divisions of every block (only when lower_const_div).
static int lower_const_divs(IrFunc *f) {
  int n = 0;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    InstBuf out = {NULL, 0, 0};
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      bool div = in->op == IR_SDIV || in->op == IR_UDIV || in->op == IR_SREM || in->op == IR_UREM;
      if (!div || !lower_div(f, in, &out))
        ib_push(&out, *in);
      else
        n++;
    }
    free(b->insts);
    b->insts = out.v;
    b->ninsts = out.n;
    b->cap = out.cap;
  }
  return n;
}

// --- Induction variables (level >= 2) ---------------------------------------
//
// iv_step strength-reduces address and index arithmetic in loops. It looks at
// one natural loop at a time (the header h, the body = inloop[]), and at a
// basic induction variable i:
//   - exactly one definition inside the loop, i = add i, c (c a constant, i32
//     or i64), and exactly one definition outside it, which dominates every
//     entry edge of the loop (so i holds its initial value in the preheader).
// The in-loop definition may sit in a conditional block: the IV update below
// is placed right after it, so the relation below still holds.
//
// An "affine" vreg of i is a vreg w, defined once in the loop, whose value is
// computed from i by ADD, SUB, MUL (one operand invariant), SHL by a constant,
// NEG, SEXT and MOV, where every operand is i, a loop-invariant vreg, or an
// affine vreg defined earlier in the same block with no update of i in
// between. So w is a function of i's value at its definition point.
//
// When an i64 affine w is used only in its own block, after its definition,
// with no update of i between them, and at least one use is not itself an
// affine node (a load address, a call, a store...), w becomes a pointer IV p:
//   preheader:  p = w(i)                     (clone of the chain with i)
//               step = w(i + c) - w(i)      (two clones; exact for affine w)
//   loop:       w = mov p                    (replaces the definition of w)
//               p = add p, step             (right after i's update)
// Invariant p == w(i) holds at every point of the loop: it holds in the
// preheader, and both p and i change at the same instruction by amounts that
// keep the relation, so the mov reads the same value the chain would have
// computed. The chain becomes dead and DCE removes it.
//
// Signed widening (sext). A chain through SEXT of an i32 value is computed as
// its i64 value. C signed overflow is undefined, so an i32 IV or an i32
// expression that is sign-extended is not allowed to wrap in a conforming
// program; the i64 pointer IV therefore equals the sign-extended i32 value.
// This is applied only where the widening is SEXT. ZEXT (unsigned) chains are
// never rewritten, because unsigned arithmetic wraps and the two would differ.
//
// Multiple exits and continue need no special handling: the transformation
// keeps the relation at every point, whatever the control flow between them.
// Zero-trip loops execute the preheader clones, which are pure and cannot trap.
//
// Addresses and the shared counter. An index that is sext(i) of a signed I32
// counter is one shared I64 counter C for the whole loop (iv_widen below), so
// a[i] and b[i] both use [base + C*k] and need no pointer IV of their own. The
// exit test is moved onto C when i has no other use. Pointer IVs (iv_try)
// are still made for other affine chains, such as i*n + j with a variable
// stride. Sharing of those between accesses with the same step, and the
// once-per-stride strength reduction of i*n, are not done.
static bool iv_allowed = true;   // false during the pre-pass for ir_vectorize_outer

static bool has_loop_nest(IrFunc *f) {
  ir_compute_cfg(f);
  for (int i = 0; i < f->nblocks; i++)
    if (f->blocks[i]->loop_depth >= 2)
      return true;
  return false;
}

typedef struct {
  IrFunc *f;
  int h;
  Dom *dom;
  int *ndefs, *defb, *defk;
  int *firstb;    // the first block with a definition (defb has the last)
  int *useb;      // the block with every use, -1 none, -2 several
  bool *dom_uses;
  bool *inloop;
  int *ldefn;     // number of definitions inside the loop, per vreg
} IvCtx;

// Clones of an affine chain, emitted into ph's instruction list.
typedef struct {
  IvCtx *c;
  int iv;         // the basic IV
  int ivsrc;      // the vreg that stands for iv in this clone
  int *memo;      // old vreg -> clone (or -1)
  InstBuf *out;
} Cloner;

static bool iv_is_affine_op(IrOp op) {
  switch (op) {
  case IR_ADD: case IR_SUB: case IR_MUL: case IR_SHL: case IR_NEG: case IR_SEXT: case IR_MOV:
    return true;
  default:
    return false;
  }
}

static int clone_vreg(Cloner *cl, int v) {
  IvCtx *c = cl->c;
  IrFunc *f = c->f;
  if (v == cl->iv)
    return cl->ivsrc;
  if (!c->ldefn[v])
    return v;                 // loop-invariant: the same value in the preheader
  if (cl->memo[v] >= 0)
    return cl->memo[v];
  IrInst src = f->blocks[c->defb[v]]->insts[c->defk[v]];
  IrInst in = src;
  if (src.a.kind == IRO_VREG)
    in.a.vreg = clone_vreg(cl, src.a.vreg);
  if (src.b.kind == IRO_VREG)
    in.b.vreg = clone_vreg(cl, src.b.vreg);
  int nv = ir_new_vreg(f, f->vregs[v].type, NULL);
  in.dst = nv;
  in.tok = src.tok;
  ib_push(cl->out, in);
  cl->memo[v] = nv;
  return nv;
}

// Inserts `in` after instruction idx of block b.
static void insert_after(IrBlock *b, int idx, IrInst in) {
  if (b->ninsts == b->cap) {
    b->cap = b->cap ? 2 * b->cap : 8;
    b->insts = realloc(b->insts, sizeof(IrInst) * b->cap);
  }
  memmove(&b->insts[idx + 2], &b->insts[idx + 1], sizeof(IrInst) * (b->ninsts - idx - 1));
  b->insts[idx + 1] = in;
  b->ninsts++;
}

// The preheader of the loop headed by h: the unique outside predecessor, when
// it ends in a jump to h. NULL when there is none yet.
static IrBlock *ready_preheader(IvCtx *c) {
  IrBlock *hb = c->f->blocks[c->h];
  IrBlock *ph = NULL;
  int nout = 0;
  for (int q = 0; q < hb->npreds; q++)
    if (!c->inloop[hb->preds[q]->id]) {
      nout++;
      ph = hb->preds[q];
    }
  if (nout != 1 || ph->ninsts == 0)
    return NULL;
  IrInst *t = &ph->insts[ph->ninsts - 1];
  return (t->op == IR_JMP && t->target[0] == hb) ? ph : NULL;
}

// Creates a block just before the header h, entered from the outside
// predecessors of h, that jumps to h.
static void make_preheader(IvCtx *c) {
  IrFunc *f = c->f;
  IrBlock *hb = f->blocks[c->h];
  IrBlock *nbk = ir_new_block(f);
  int pos = c->h;
  memmove(&f->blocks[pos + 1], &f->blocks[pos], sizeof(IrBlock *) * (f->nblocks - 1 - pos));
  f->blocks[pos] = nbk;
  IrInst *jmp = ir_append(nbk, IR_JMP);
  jmp->target[0] = hb;
  for (int q = 0; q < hb->npreds; q++) {
    IrBlock *pp = hb->preds[q];
    if (c->inloop[pp->id] || pp->ninsts == 0)
      continue;
    IrInst *pt = &pp->insts[pp->ninsts - 1];
    if (pt->op == IR_JMP || pt->op == IR_BR || pt->op == IR_CBR)
      for (int s = 0; s < (pt->op == IR_JMP ? 1 : 2); s++)
        if (pt->target[s] == hb)
          pt->target[s] = nbk;
  }
  ir_compute_edges(f);
}

// The natural loop of the header h: fills c->inloop; false when h is not the
// header of any loop (that can have a preheader).
static bool natural_loop(IvCtx *c, int *stack) {
  IrFunc *f = c->f;
  IrBlock *hb = f->blocks[c->h];
  int sp = 0;
  for (int q = 0; q < hb->npreds; q++)
    if (dominates(c->dom, c->h, hb->preds[q]->id))
      stack[sp++] = hb->preds[q]->id;
  if (!sp || hb->pad)   // nothing can come before a landing pad
    return false;
  memset(c->inloop, 0, f->nblocks);
  c->inloop[c->h] = true;
  for (int q = 0; q < sp; q++)
    c->inloop[stack[q]] = true;
  while (sp) {
    int x = stack[--sp];
    if (x == c->h)
      continue;       // a block that is its own latch
    IrBlock *xb = f->blocks[x];
    for (int q = 0; q < xb->npreds; q++) {
      int pid = xb->preds[q]->id;
      if (!c->inloop[pid]) {
        c->inloop[pid] = true;
        stack[sp++] = pid;
      }
    }
  }
  return true;
}

// The definition of iv outside the loop (iv has one there and one inside) must
// reach every entry edge, so iv holds its initial value in the preheader.
static bool iv_init_ok(IvCtx *c, int iv) {
  IrBlock *hb = c->f->blocks[c->h];
  int b = c->inloop[c->defb[iv]] ? c->firstb[iv] : c->defb[iv];
  for (int q = 0; q < hb->npreds; q++) {
    int pid = hb->preds[q]->id;
    if (!c->inloop[pid] && !dominates(c->dom, b, pid))
      return false;
  }
  return true;
}

// Tries to strength-reduce one affine i64 value of the basic IV iv (its
// in-loop update is instruction (bu, ku), adding step). Returns true when the
// function changed (a preheader was made, or an IV was introduced).
// The constant coefficient k of iv in the affine chain of v (v = k*iv +
// invariant), when the chain has one; false otherwise (e.g. a multiplication
// by a run-time value). Extensions keep the coefficient: the induction
// variable passes already assume the narrow values do not wrap.
static bool iv_coef(IvCtx *c, int v, int iv, int depth, int64_t *k) {
  if (v == iv) {
    *k = 1;
    return true;
  }
  if (!c->ldefn[v]) {
    *k = 0;
    return true;
  }
  if (depth > 32 || c->ndefs[v] != 1)
    return false;
  IrInst *in = &c->f->blocks[c->defb[v]]->insts[c->defk[v]];
  int64_t ka = 0, kb = 0;
  bool ia = in->a.kind == IRO_IMM, ib = in->b.kind == IRO_IMM;
  if (in->a.kind == IRO_VREG && !iv_coef(c, in->a.vreg, iv, depth + 1, &ka))
    return false;
  switch (in->op) {
  case IR_MOV: case IR_SEXT:
    *k = ka;
    return true;
  case IR_NEG:
    *k = -ka;
    return true;
  case IR_ADD: case IR_SUB:
    if (in->b.kind == IRO_VREG && !iv_coef(c, in->b.vreg, iv, depth + 1, &kb))
      return false;
    *k = in->op == IR_ADD ? ka + kb : ka - kb;
    return true;
  case IR_SHL:
    if (!ib || in->b.imm < 0 || in->b.imm > 32)
      return false;
    *k = (int64_t)((uint64_t)ka << in->b.imm);
    return true;
  case IR_MUL:
    if (in->b.kind == IRO_VREG && !iv_coef(c, in->b.vreg, iv, depth + 1, &kb))
      return false;
    if (ib) {
      *k = ka * in->b.imm;
      return true;
    }
    if (ia) {
      *k = kb * in->a.imm;
      return true;
    }
    if (ka == 0 && kb == 0) {
      *k = 0;
      return true;
    }
    return false;   // iv times a run-time value
  default:
    return false;
  }
}

static bool iv_try(IvCtx *c, int iv, int bu, int ku, int64_t step, IrType t) {
  IrFunc *f = c->f;
  int nb = f->nblocks, nv = f->nvregs;
  if (!iv_init_ok(c, iv))
    return false;

  // Affine nodes (inS): single definition, in the loop, dominating its uses.
  bool *inS = calloc(nv + 1, sizeof(bool));
  for (int b = 0; b < nb; b++) {
    if (!c->inloop[b])
      continue;
    IrBlock *blk = f->blocks[b];
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      if (!in->has_dst || !iv_is_affine_op(in->op))
        continue;
      if (in->type != IRT_I32 && in->type != IRT_I64)
        continue;
      int d = in->dst;
      if (c->ndefs[d] != 1 || !c->dom_uses[d])
        continue;
      int ndep = 0;
      bool bad = false;
      int nops = (in->op == IR_ADD || in->op == IR_SUB || in->op == IR_MUL) ? 2 : 1;
      if (in->op == IR_SHL)
        nops = 1;
      for (int o = 0; o < nops && !bad; o++) {
        IrOperand *op = o == 0 ? &in->a : &in->b;
        if (op->kind == IRO_IMM)
          continue;
        if (op->kind != IRO_VREG) {
          bad = true;
          break;
        }
        int v = op->vreg;
        if (v == iv) {
          ndep++;
        } else if (!c->ldefn[v]) {
          // invariant
        } else if (inS[v] && c->defb[v] == b && c->defk[v] < k &&
                   !(bu == b && ku > c->defk[v] && ku < k)) {
          ndep++;
        } else {
          bad = true;
        }
      }
      if (in->op == IR_SHL && in->b.kind != IRO_IMM)
        bad = true;
      if (bad || ndep == 0 || ndep > 1)
        continue;
      inS[d] = true;
    }
  }

  // A candidate: an i64 affine node used only later in its block, not across
  // an update of iv, with at least one use outside the affine nodes.
  int cb = -1, ck = -1, cw = -1;
  for (int b = 0; b < nb && cw < 0; b++) {
    if (!c->inloop[b])
      continue;
    IrBlock *blk = f->blocks[b];
    for (int k = 0; k < blk->ninsts && cw < 0; k++) {
      IrInst *in = &blk->insts[k];
      // A copy is never a candidate: a copy of an IV (e.g. of the shared
      // counter below) is folded by copy propagation, not given a new IV.
      if (!in->has_dst || !inS[in->dst] || in->type != IRT_I64 || in->op == IR_MOV)
        continue;
      // Nor is iv + constant: an address takes it as an offset, and it costs
      // one instruction where it is used, as the new IV would.
      if ((in->op == IR_ADD || in->op == IR_SUB) && in->a.kind == IRO_VREG && in->a.vreg == iv &&
          in->b.kind == IRO_IMM && imm_fits32(IRT_I64, in->b.imm))
        continue;
      int w = in->dst;
      bool ok = true, nonS = false;
      int maxu = -1;
      if (c->useb[w] != b)
        continue;
      for (int kk = 0; kk < blk->ninsts && ok; kk++) {
        int **ptrs;
        int n = inst_uses(&blk->insts[kk], &ptrs);
        bool uses = false;
        for (int u = 0; u < n; u++)
          if (*ptrs[u] == w)
            uses = true;
        if (!uses)
          continue;
        if (kk <= k) {
          ok = false;
        } else {
          maxu = kk;
          if (!(blk->insts[kk].has_dst && inS[blk->insts[kk].dst]))
            nonS = true;
        }
      }
      if (!ok || !nonS || maxu < 0)
        continue;
      if (bu == b && ku > k && ku < maxu)
        continue;
      cb = b;
      ck = k;
      cw = w;
    }
  }
  free(inS);
  if (cw < 0)
    return false;

  IrBlock *ph = ready_preheader(c);
  if (!ph) {
    make_preheader(c);   // the next iv_step finds it
    return true;
  }

  // Clones of the chain of cw: with i (the value at the preheader) and with
  // i + step (for the step). i holds its initial value there (see above).
  InstBuf out = {NULL, 0, 0};
  IrInst inc;
  memset(&inc, 0, sizeof(inc));
  inc.op = IR_ADD;
  inc.type = t;
  inc.has_dst = true;
  inc.dst = ir_new_vreg(f, t, NULL);
  inc.a = ir_vreg_op(f, iv);
  inc.b = ir_imm_op(step, t);
  ib_push(&out, inc);
  int i1 = inc.dst;

  int *memo0 = malloc(sizeof(int) * (nv + 1)), *memo1 = malloc(sizeof(int) * (nv + 1));
  for (int v = 0; v <= nv; v++)
    memo0[v] = memo1[v] = -1;
  Cloner c0 = {c, iv, iv, memo0, &out};
  Cloner c1 = {c, iv, i1, memo1, &out};
  int p = clone_vreg(&c0, cw);
  // The step of w: a constant when w's coefficient of iv is one, otherwise
  // the difference of the chain evaluated at i + step and at i.
  int64_t coef;
  IrOperand stepop;
  if (iv_coef(c, cw, iv, 0, &coef)) {
    out.n--;   // i + step is not needed (it is the first instruction)
    memmove(out.v, out.v + 1, sizeof(IrInst) * out.n);
    stepop = ir_imm_op(coef * step, IRT_I64);
  } else {
    int q = clone_vreg(&c1, cw);
    IrInst sub;
    memset(&sub, 0, sizeof(sub));
    sub.op = IR_SUB;
    sub.type = IRT_I64;
    sub.has_dst = true;
    sub.dst = ir_new_vreg(f, IRT_I64, NULL);
    sub.a = ir_vreg_op(f, q);
    sub.b = ir_vreg_op(f, p);
    ib_push(&out, sub);
    stepop = ir_vreg_op(f, sub.dst);
  }
  free(memo0);
  free(memo1);

  // Splice the preheader code before its jump.
  IrInst jmp;
  memset(&jmp, 0, sizeof(jmp));
  bool had_jmp = ph->ninsts && ph->insts[ph->ninsts - 1].op == IR_JMP;
  if (had_jmp) {
    jmp = ph->insts[ph->ninsts - 1];
    ph->ninsts--;
  }
  for (int n = 0; n < out.n; n++) {
    IrInst *d = ir_append(ph, out.v[n].op);
    *d = out.v[n];
  }
  if (had_jmp) {
    IrInst *d = ir_append(ph, IR_JMP);
    *d = jmp;
  }
  free(out.v);

  // The loop: w = p, and p advances with i (after i's update).
  IrInst *win = &f->blocks[cb]->insts[ck];
  win->op = IR_MOV;
  win->type = IRT_I64;
  win->a = ir_vreg_op(f, p);
  win->b = no_operand();
  IrInst upd;
  memset(&upd, 0, sizeof(upd));
  upd.op = IR_ADD;
  upd.type = IRT_I64;
  upd.has_dst = true;
  upd.dst = p;
  upd.a = ir_vreg_op(f, p);
  upd.b = stepop;
  insert_after(f->blocks[bu], ku, upd);
  return true;
}

// The vregs i + constant (I32) that iv_widen can compute from the wide counter,
// because they are used through SEXT in their block with no update of i between:
// 1, or 2 if they have other uses as well.
static int *iv_plus(IvCtx *c, int iv, int bu, int ku, int *nsx) {
  IrFunc *f = c->f;
  int *plus = calloc(f->nvregs + 1, sizeof(int)), *other = calloc(f->nvregs + 1, sizeof(int));
  for (int b = 0; b < f->nblocks; b++)
    for (int k = 0; k < f->blocks[b]->ninsts; k++) {
      IrInst *in = &f->blocks[b]->insts[k];
      int **ptrs;
      int n = inst_uses(in, &ptrs);
      for (int u = 0; u < n; u++) {
        int w = *ptrs[u];
        bool ok = c->inloop[b] && in->op == IR_SEXT && in->type == IRT_I64 && in->bits == 32 && c->ndefs[w] == 1 &&
                  c->defb[w] == b && c->defk[w] < k && !(bu == b && ku > c->defk[w] && ku < k);
        IrInst *d = ok ? &f->blocks[b]->insts[c->defk[w]] : NULL;
        if (d && (d->op == IR_ADD || d->op == IR_SUB) && d->type == IRT_I32 && d->a.kind == IRO_VREG &&
            d->a.vreg == iv && d->b.kind == IRO_IMM)
          plus[w]++;
        else
          other[w]++;
      }
    }
  for (int v = 0; v < f->nvregs; v++)
    if (plus[v]) {
      *nsx += plus[v];
      plus[v] = other[v] ? 2 : 1;
    }
  free(other);
  return plus;
}

// Shared widened counter (signed I32 IVs). An I32 counter i that is used
// through SEXT as an index gets one I64 counter C in the loop, shared by every
// such use, instead of one pointer IV per access:
//   preheader:  C = sext(i)
//   loop:       every "x = sext i" becomes "x = mov C";
//               C = add C, step        (right after i's update)
// C equals sext(i) at every point of the loop, because both change at the
// same instruction boundary by the same step. C is exact only because signed
// overflow is undefined: an i32 counter that is sign-extended does not wrap in
// a conforming program, so sext(i) is the mathematical value C holds. This is
// why the counter is widened only for signed tests (below): an unsigned
// counter (zext, or a sext of a wrapping value) must not be widened.
//
// Linear function test replacement. When i has no use outside its update and
// the loop's signed compares with i against an invariant bound n, those compares
// become C against sext(n) (computed in the preheader). Both are exact for
// every trip count, including zero trips and bounds near INT_MAX, because
// sext(a) < sext(b) is the same as a < b for i32 values. Then i's update is
// removed and i is dead. Only done when every use of i is such a compare.
//
// Returns true when the function changed.
static bool iv_widen(IvCtx *c, int iv, int bu, int ku, int64_t step) {
  IrFunc *f = c->f;
  int nb = f->nblocks;
  int nsx = 0;
  bool sgn_test = false;
  for (int b = 0; b < nb; b++) {
    if (!c->inloop[b])
      continue;
    IrBlock *blk = f->blocks[b];
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      if (in->op == IR_SEXT && in->has_dst && in->type == IRT_I64 && in->bits == 32 &&
          in->a.kind == IRO_VREG && in->a.vreg == iv)
        nsx++;
      if (in->op == IR_CBR && in->a.kind == IRO_VREG && in->a.vreg == iv &&
          (in->cond == IRC_SLT || in->cond == IRC_SLE || in->cond == IRC_SGT || in->cond == IRC_SGE))
        sgn_test = true;
    }
  }
  // In files with vectors, sext(i + constant) too: loops that work on several
  // elements at a time are full of a[i + 1], a[i + 2]...
  int *plus = have_vectors && sgn_test ? iv_plus(c, iv, bu, ku, &nsx) : NULL;
  if (nsx == 0 || !sgn_test || !iv_init_ok(c, iv)) {
    free(plus);
    return false;
  }
  IrBlock *ph = ready_preheader(c);
  if (!ph) {
    free(plus);
    make_preheader(c);   // the next iv_step finds it
    return true;
  }

  // Linear function test: every use of iv is its update, a widened sext (which
  // becomes a copy of the counter below), or a signed compare (I32) of iv with
  // one invariant bound. No use of iv may be outside the loop.
  bool lftr = true;
  bool have_b = false;
  IrOperand bound = no_operand();
  int ncmp = 0;
  for (int b = 0; b < nb && lftr; b++) {
    IrBlock *blk = f->blocks[b];
    for (int k = 0; k < blk->ninsts && lftr; k++) {
      IrInst *in = &blk->insts[k];
      int **ptrs;
      int n = inst_uses(in, &ptrs);
      bool uses = false;
      for (int u = 0; u < n; u++)
        if (*ptrs[u] == iv)
          uses = true;
      if (!uses)
        continue;
      if (!c->inloop[b]) {
        lftr = false;
        break;
      }
      if (b == bu && k == ku)
        continue;   // iv's own update
      if (in->op == IR_SEXT && in->has_dst && in->type == IRT_I64 && in->bits == 32)
        continue;   // a widened use: replaced by a copy of the counter
      if (plus && in->has_dst && plus[in->dst] == 1)
        continue;   // i + constant without other uses
      bool okc = in->op == IR_CBR && in->type == IRT_I32 && in->a.kind == IRO_VREG &&
                 in->a.vreg == iv && (in->cond == IRC_EQ || in->cond == IRC_NE || in->cond == IRC_SLT ||
                 in->cond == IRC_SLE || in->cond == IRC_SGT || in->cond == IRC_SGE);
      if (okc && in->b.kind == IRO_VREG)
        okc = in->b.vreg != iv && !c->ldefn[in->b.vreg] && f->vregs[in->b.vreg].type == IRT_I32;
      else if (okc && in->b.kind != IRO_IMM)
        okc = false;
      if (!okc) {
        lftr = false;
        break;
      }
      if (have_b) {
        bool same = in->b.kind == bound.kind &&
                    (in->b.kind == IRO_IMM ? in->b.imm == bound.imm : in->b.vreg == bound.vreg);
        if (!same)
          lftr = false;
      } else {
        bound = in->b;
        have_b = true;
      }
      ncmp++;
    }
  }
  if (ncmp == 0)
    lftr = false;

  // The shared counter: replace every in-loop sext(iv) by a copy of C.
  int C = ir_new_vreg(f, IRT_I64, NULL);
  for (int b = 0; b < nb; b++) {
    if (!c->inloop[b])
      continue;
    IrBlock *blk = f->blocks[b];
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      if (in->op == IR_SEXT && in->has_dst && in->type == IRT_I64 && in->bits == 32 &&
          in->a.kind == IRO_VREG && in->a.vreg == iv) {
        in->op = IR_MOV;
        in->a = ir_vreg_op(f, C);
        in->b = no_operand();
      } else if (plus && in->op == IR_SEXT && in->has_dst && in->type == IRT_I64 && in->bits == 32 &&
                 in->a.kind == IRO_VREG && plus[in->a.vreg]) {
        IrInst *w = &f->blocks[c->defb[in->a.vreg]]->insts[c->defk[in->a.vreg]];
        in->op = w->op;
        in->a = ir_vreg_op(f, C);
        in->b = ir_imm_op(w->b.imm, IRT_I64);
      }
    }
  }
  free(plus);

  // Preheader: C = sext(iv), and the bound as I64 when the test is replaced.
  InstBuf out = {NULL, 0, 0};
  IrInst init;
  memset(&init, 0, sizeof(init));
  init.op = IR_SEXT;
  init.type = IRT_I64;
  init.bits = 32;
  init.has_dst = true;
  init.dst = C;
  init.a = ir_vreg_op(f, iv);
  ib_push(&out, init);
  IrOperand nbound = bound;
  if (lftr && bound.kind == IRO_VREG) {
    IrInst bx;
    memset(&bx, 0, sizeof(bx));
    bx.op = IR_SEXT;
    bx.type = IRT_I64;
    bx.bits = 32;
    bx.has_dst = true;
    bx.dst = ir_new_vreg(f, IRT_I64, NULL);
    bx.a = ir_vreg_op(f, bound.vreg);
    ib_push(&out, bx);
    nbound = ir_vreg_op(f, bx.dst);
  } else if (lftr && bound.kind == IRO_IMM) {
    nbound = ir_imm_op(bound.imm, IRT_I64);
  }
  IrBlock *pbk = ph;
  IrInst jmp;
  memset(&jmp, 0, sizeof(jmp));
  bool had_jmp = pbk->ninsts && pbk->insts[pbk->ninsts - 1].op == IR_JMP;
  if (had_jmp) {
    jmp = pbk->insts[pbk->ninsts - 1];
    pbk->ninsts--;
  }
  for (int n = 0; n < out.n; n++) {
    IrInst *d = ir_append(pbk, out.v[n].op);
    *d = out.v[n];
  }
  if (had_jmp) {
    IrInst *d = ir_append(pbk, IR_JMP);
    *d = jmp;
  }
  free(out.v);

  // The loop: C advances with iv, right after iv's update.
  IrInst upd;
  memset(&upd, 0, sizeof(upd));
  upd.op = IR_ADD;
  upd.type = IRT_I64;
  upd.has_dst = true;
  upd.dst = C;
  upd.a = ir_vreg_op(f, C);
  upd.b = ir_imm_op(step, IRT_I64);
  insert_after(f->blocks[bu], ku, upd);

  if (lftr) {
    // Compares of iv become compares of C; iv's update is removed (it is
    // only a self-cycle, which the liveness-based DCE would keep).
    for (int b = 0; b < nb; b++) {
      if (!c->inloop[b])
        continue;
      IrBlock *blk = f->blocks[b];
      for (int k = 0; k < blk->ninsts; k++) {
        IrInst *in = &blk->insts[k];
        if (in->op == IR_CBR && in->type == IRT_I32 && in->a.kind == IRO_VREG && in->a.vreg == iv) {
          in->type = IRT_I64;
          in->a = ir_vreg_op(f, C);
          in->b = nbound;
        }
      }
    }
    // The update of iv sits at ku, C's update at ku + 1 (after the insert).
    IrBlock *ub = f->blocks[bu];
    memmove(&ub->insts[ku], &ub->insts[ku + 1], sizeof(IrInst) * (ub->ninsts - ku - 1));
    ub->ninsts--;
  }
  return true;
}

// One basic IV of the loop: its update is the only in-loop definition, the
// outside one is the initial value.
static bool iv_loop(IvCtx *c) {
  IrFunc *f = c->f;
  // At most IV_NEW_MAX new IVs per loop: once a loop has 1 + IV_NEW_MAX basic
  // IVs (the source's counters and the ones this pass made), no more are made.
  int nivs = 0;
  for (int b = 0; b < f->nblocks; b++) {
    if (!c->inloop[b])
      continue;
    IrBlock *blk = f->blocks[b];
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      if (in->has_dst && (in->op == IR_ADD || in->op == IR_SUB) && in->a.kind == IRO_VREG &&
          in->a.vreg == in->dst && in->b.kind == IRO_IMM && c->ldefn[in->dst] == 1 && c->ndefs[in->dst] == 2)
        nivs++;
    }
  }
  if (nivs > 1 + IV_NEW_MAX)
    return false;
  for (int b = 0; b < f->nblocks; b++) {
    if (!c->inloop[b])
      continue;
    IrBlock *blk = f->blocks[b];
    for (int k = 0; k < blk->ninsts; k++) {
      IrInst *in = &blk->insts[k];
      if (!in->has_dst || (in->op != IR_ADD && in->op != IR_SUB))
        continue;
      if (in->type != IRT_I32 && in->type != IRT_I64)
        continue;
      int iv = in->dst;
      if (in->a.kind != IRO_VREG || in->a.vreg != iv || in->b.kind != IRO_IMM)
        continue;
      // i = i - c is the step -c (not for the most negative constant).
      int64_t step = in->b.imm;
      if (in->op == IR_SUB) {
        int64_t lo = in->type == IRT_I32 ? INT32_MIN : INT64_MIN;
        if (step == lo)
          continue;
        step = -step;
      }
      if (c->ldefn[iv] != 1 || c->ndefs[iv] != 2)
        continue;
      if (in->type == IRT_I32 && iv_widen(c, iv, b, k, step))
        return true;
      if (iv_try(c, iv, b, k, step, in->type))
        return true;
    }
  }
  return false;
}

// One step for each loop that wants one. Loops that share a block with a loop
// that has had its step (iv_done: the loops inside and around it) wait for the
// next round, which folds the copies the step leaves: a sext replaced by a copy
// of the shared counter, say. The others have nothing to do with it: what the
// step changed is in its loop and in the preheader, and names no vreg defined
// in another loop that was not used there before.
static bool iv_step(IrFunc *f) {
  ir_drop_unreachable(f);
  int nb = f->nblocks, nv = f->nvregs;
  if (nb < 2 || !may_loop(f))
    return false;
  Dom dom = compute_dominators(f);
  int *ndefs = calloc(nv + 1, sizeof(int));
  int *defb = calloc(nv + 1, sizeof(int)), *defk = calloc(nv + 1, sizeof(int));
  int *firstb = malloc(sizeof(int) * (nv + 1)), *useb = malloc(sizeof(int) * (nv + 1));
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++)
      if (b->insts[k].has_dst) {
        int d = b->insts[k].dst;
        if (!ndefs[d]++)
          firstb[d] = i;
        defb[d] = i;
        defk[d] = k;
      }
  }
  bool *dom_uses = malloc(sizeof(bool) * (nv + 1));
  for (int v = 0; v <= nv; v++) {
    dom_uses[v] = ndefs[v] == 1;
    useb[v] = -1;
  }
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      int **ptrs;
      int n = inst_uses(&b->insts[k], &ptrs);
      for (int u = 0; u < n; u++) {
        int v = *ptrs[u];
        if (useb[v] != i)
          useb[v] = useb[v] == -1 ? i : -2;
        if (!dom_uses[v])
          continue;
        int db = defb[v];
        bool ok = dominates(&dom, db, i) && (i != db || k > defk[v]);
        if (!ok)
          dom_uses[v] = false;
      }
    }
  }
  bool did = false;
  bool *inloop = malloc(nb);
  int *ldefn = calloc(nv + 1, sizeof(int));
  int *stack = malloc(sizeof(int) * (nb + 1));
  for (int h = 1; h < nb; h++) {
    IvCtx c = {f, h, &dom, ndefs, defb, defk, firstb, useb, dom_uses, inloop, ldefn};
    if (!natural_loop(&c, stack))
      continue;
    bool busy = false;
    for (int i = 0; i < nb && !busy; i++)
      busy = inloop[i] && f->blocks[i]->iv_done;
    if (busy)
      continue;
    for (int i = 0; i < nb; i++) {
      if (!inloop[i])
        continue;
      IrBlock *b = f->blocks[i];
      for (int k = 0; k < b->ninsts; k++)
        if (b->insts[k].has_dst)
          ldefn[b->insts[k].dst]++;
    }
    if (iv_loop(&c)) {
      did = true;
      if (f->nblocks != nb)
        break;      // a new preheader; the indexes have changed
      for (int i = 0; i < nb; i++)
        if (inloop[i])
          f->blocks[i]->iv_done = true;
      memset(ldefn, 0, sizeof(int) * (nv + 1));
      continue;
    }
    for (int i = 0; i < nb; i++)
      if (inloop[i])
        for (int k = 0; k < f->blocks[i]->ninsts; k++)
          if (f->blocks[i]->insts[k].has_dst)
            ldefn[f->blocks[i]->insts[k].dst] = 0;
  }
  free(firstb);
  free(useb);
  free(inloop);
  free(ldefn);
  free(stack);
  free(dom_uses);
  free(ndefs);
  free(defb);
  free(defk);
  dom_free(&dom);
  if (did)
    ir_compute_edges(f);
  return did;
}

// --- Loop rotation (level >= 1) -----------------------------------------------
//
// A loop header that holds only a few pure instructions and a conditional
// terminator is copied into each of its back edges: the JMP at the end of a
// latch becomes the header's code and terminator. The header itself stays, so
// the first test still runs before the first iteration; each iteration then
// executes one conditional branch and no unconditional jump. Copying is valid
// for any header that is pure, because the copy runs at the same point of the
// execution as the jump would have led to the header. Loads are not copied.
//
// One of the header's successors must be outside the loop: a loop whose header
// chooses between two paths of its body would get a second entry.
static bool leaves_loop(IrFunc *f, const Dom *dom, IrBlock *h, int *mark, int *work) {
  int n = 0;
  for (int q = 0; q < h->npreds; q++)
    if (h->preds[q] != h && dominates(dom, h->id, h->preds[q]->id) && mark[h->preds[q]->id] != h->id) {
      mark[h->preds[q]->id] = h->id;
      work[n++] = h->preds[q]->id;
    }
  mark[h->id] = h->id;
  while (n) {
    IrBlock *b = f->blocks[work[--n]];
    for (int q = 0; q < b->npreds; q++)
      if (mark[b->preds[q]->id] != h->id) {
        mark[b->preds[q]->id] = h->id;
        work[n++] = b->preds[q]->id;
      }
  }
  return mark[h->succs[0]->id] != h->id || (h->nsuccs > 1 && mark[h->succs[1]->id] != h->id);
}

// Header instructions copied at most, with the branch.
#define ROTATE_MAX 9

static bool loop_rotate(IrFunc *f) {
  ir_remove_unreachable(f);
  int nb = f->nblocks;
  if (nb < 2 || !may_loop(f))
    return false;
  Dom dom = compute_dominators(f);
  bool changed = false;
  int *mark = calloc(nb, sizeof(int)), *work = malloc(sizeof(int) * nb);
  int nv = f->nvregs;
  int *home = calloc(nv + 1, sizeof(int));   // the block (+ 1) with all uses and definitions, or -1
  for (int i = 0; i < nb; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      int **ptrs;
      int n = inst_uses(in, &ptrs);
      for (int u = 0; u < n; u++)
        home[*ptrs[u]] = home[*ptrs[u]] == i + 1 ? i + 1 : -1;   // a definition comes first
      if (in->has_dst)
        home[in->dst] = home[in->dst] ? -1 : i + 1;
    }
  for (int h = 1; h < nb; h++) {
    IrBlock *hb = f->blocks[h];
    if (hb->ninsts < 1 || hb->ninsts > ROTATE_MAX)
      continue;
    IrInst *ht = &hb->insts[hb->ninsts - 1];
    if (ht->op != IR_BR && ht->op != IR_CBR)
      continue;
    bool pure = true;
    for (int k = 0; k + 1 < hb->ninsts && pure; k++)
      if (!licm_pure(&hb->insts[k]) && hb->insts[k].op != IR_LOAD && hb->insts[k].op != IR_ALOAD)
        pure = false;
    if (!pure || ht->target[0] == hb || ht->target[1] == hb || !leaves_loop(f, &dom, hb, mark, work))
      continue;
    for (int q = 0; q < hb->npreds; q++) {
      IrBlock *pb = hb->preds[q];
      if (pb == hb || pb->ninsts == 0 || !dominates(&dom, h, pb->id))
        continue;
      IrInst *pt = &pb->insts[pb->ninsts - 1];
      if (pt->op != IR_JMP || pt->target[0] != hb)
        continue;
      pb->ninsts--;
      // A value that only the header reads gets a vreg of its own in the copy.
      int to[ROTATE_MAX], from[ROTATE_MAX], n = 0;
      for (int k = 0; k < hb->ninsts; k++) {
        IrInst *d = ir_append(pb, hb->insts[k].op);
        *d = hb->insts[k];
        ir_own_args(d);
        int **ptrs;
        int nu = inst_uses(d, &ptrs);
        for (int u = 0; u < nu; u++)
          for (int i = n - 1; i >= 0; i--)
            if (*ptrs[u] == from[i]) {
              *ptrs[u] = to[i];
              break;
            }
        if (d->has_dst && d->dst < nv && home[d->dst] == h + 1) {
          from[n] = d->dst;
          to[n++] = d->dst = ir_new_vreg(f, f->vregs[d->dst].type, f->vregs[d->dst].name);
        }
      }
      changed = true;
    }
  }
  dom_free(&dom);
  free(mark);
  free(work);
  free(home);
  if (changed)
    ir_compute_cfg(f);
  return changed;
}

// --- Driver ----------------------------------------------------------------

// --- Redundant loads and store-to-load forwarding ---------------------------
//
// A forward all-paths availability problem over memory facts: each load and
// each store generates the fact "the memory at addr holds the value of vreg
// v" (v the load's dst or the stored operand; a stored integer immediate is
// a fact too). A later load of the same address with a compatible size and
// type becomes a copy (or an extension / truncation of the stored value).
//
// A fact dies when a vreg it names (value, base, index) is redefined, or
// when memory it may describe is written. Aliasing is decided by the base
// alone, conservatively:
// - a frame slot whose address is never taken (no IR_ADDR names it) is only
//   reached through IRA_SLOT addresses of itself, so only those (and the
//   aggregate IR_PARAM that fills it) can change it;
// - distinct symbols are distinct objects; distinct slots are distinct;
// - an access through a vreg pointer may reach any symbol, any address-taken
//   slot, and any other vreg pointer, but not a different byte range off the
//   same base vreg (same index, if any);
// - calls may write everything but non-escaped slots; IR_COPY and IR_ZERO are
//   writes through their address vreg.
// Volatile accesses are never facts and are never replaced.

typedef struct {
  IrAddr addr;
  int size;           // bytes
  IrType type;        // the value's type (load dst / stored operand)
  bool sg;            // load: mem_signed
  bool is_store;
  bool val_imm;       // store of an integer immediate
  int val;            // vreg, when !val_imm
  int64_t imm;
  int cls;            // MC_*
  int alias;          // IrInst.alias
} MemFact;

enum { MC_SLOT, MC_ESLOT, MC_SYM, MC_VREG };

#define MEM_MAX_FACTS 20000

typedef struct {
  IrFunc *f;
  MemFact *facts;
  int n, cap;
  int *gen, *base;           // per instruction position: fact or -1
  bool *escaped;             // per slot
  int nv, w;
  int *vstart, *vlist;       // CSR: facts naming vreg v
  int *sstart, *slist;       // CSR: facts of slot s
  int *symlist, nsym;        // facts with a symbol base
  int *ahead, *anext;        // facts by addr_hash, in order; -1 ends a list
  unsigned nhash;
  uint64_t *mask_any;        // vreg, symbol and escaped-slot facts
  uint64_t *mask_vreg;       // vreg-based facts
  uint64_t *other[IR_ALIAS_CLASSES];   // facts that a store of this class cannot
                             // change, unless it is to the same address
  uint64_t *in, *out, *cur, *tmp;
  int changes;
} MemOpt;

// Equal for addresses that addr_eq calls equal. Of a symbol its name counts and
// not its place in memory, or a collision could change the code from run to run.
static unsigned addr_hash(const IrAddr *a) {
  uint64_t h = a->kind == IRA_VREG ? (uint64_t)a->vreg : a->kind == IRA_SLOT ? (uint64_t)a->slot : 0;
  if (a->kind == IRA_SYM)
    for (const char *p = a->sym->name; p && *p; p++)
      h = (h ^ (unsigned char)*p) * 1099511628211ULL;
  h = (h * 4 + a->kind) * 1099511628211ULL + (uint64_t)a->offset;
  if (a->has_index)
    h = h * 1099511628211ULL + (uint64_t)a->index * 8 + a->scale;
  h *= 0x9E3779B97F4A7C15ULL;
  return (unsigned)(h >> 32);
}

// Whether the byte ranges of two accesses with the same base may overlap.
static bool range_overlap(const IrAddr *a, int na, const IrAddr *b, int nb) {
  if (a->has_index != b->has_index)
    return true;
  if (a->has_index && (a->index != b->index || a->scale != b->scale))
    return true;
  return a->offset < b->offset + nb && b->offset < a->offset + na;
}

static int mem_size_of(IrInst *in) {
  return in->op == IR_VSTORE ? 16 : in->mem_size ? in->mem_size : 1 << 20;   // (IR_INSN: any size)
}

// The fact instruction `in` generates, if any.
static bool mem_fact_of(MemOpt *m, IrInst *in, MemFact *mf) {
  if (in->is_volatile)
    return false;
  memset(mf, 0, sizeof(*mf));
  if (in->op == IR_LOAD) {
    if ((in->addr.kind == IRA_VREG && in->addr.vreg == in->dst) ||
        (in->addr.has_index && in->addr.index == in->dst))
      return false;
    mf->val = in->dst;
    mf->sg = in->mem_signed;
  } else if (in->op == IR_STORE) {
    mf->is_store = true;
    if (in->a.kind == IRO_VREG) {
      mf->val = in->a.vreg;
    } else if (in->a.kind == IRO_IMM && !irt_is_fp(in->type)) {
      mf->val_imm = true;
      mf->val = -1;
      mf->imm = in->a.imm;
    } else {
      return false;
    }
  } else {
    return false;
  }
  mf->addr = in->addr;
  mf->size = in->mem_size;
  mf->type = in->type;
  mf->alias = in->alias;
  switch (in->addr.kind) {
  case IRA_SLOT: mf->cls = m->escaped[in->addr.slot] ? MC_ESLOT : MC_SLOT; break;
  case IRA_SYM: mf->cls = MC_SYM; break;
  case IRA_VREG: mf->cls = MC_VREG; break;
  }
  return true;
}

static void mem_collect(MemOpt *m) {
  IrFunc *f = m->f;
  int nb = f->nblocks, total = 0;
  m->escaped = calloc(f->nslots + 1, sizeof(bool));
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    total += b->ninsts;
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op == IR_ADDR && in->addr.kind == IRA_SLOT)
        m->escaped[in->addr.slot] = true;
    }
  }
  m->gen = malloc(sizeof(int) * (total + 1));
  m->base = malloc(sizeof(int) * (nb + 1));
  // A fact is of use only when another load reads the same address: the loads
  // per hash of their address (a collision only keeps a fact too many).
  unsigned nh = 64;
  int nload = 0;
  for (int i = 0; i < nb; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++)
      nload += f->blocks[i]->insts[k].op == IR_LOAD;
  while (nh < 4u * nload)
    nh *= 2;
  int *loads = calloc(nh, sizeof(int));
  for (int i = 0; i < nb && nload; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++)
      if (f->blocks[i]->insts[k].op == IR_LOAD)
        loads[addr_hash(&f->blocks[i]->insts[k].addr) & (nh - 1)]++;
  int pos = 0;
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    m->base[i] = pos;
    for (int k = 0; k < b->ninsts; k++) {
      MemFact mf;
      m->gen[pos + k] = -1;
      if (m->n < MEM_MAX_FACTS && mem_fact_of(m, &b->insts[k], &mf) &&
          loads[addr_hash(&mf.addr) & (nh - 1)] > !mf.is_store) {
        if (m->n == m->cap) {
          m->cap = m->cap ? m->cap * 2 : 64;
          m->facts = realloc(m->facts, sizeof(MemFact) * m->cap);
        }
        m->gen[pos + k] = m->n;
        m->facts[m->n++] = mf;
      }
    }
    pos += b->ninsts;
  }
  // From here on the table holds the facts.
  m->ahead = loads;
  m->nhash = nh;
  m->anext = malloc(sizeof(int) * (m->n + 1));
  memset(m->ahead, 0xff, sizeof(int) * nh);
  for (int j = m->n - 1; j >= 0; j--) {
    int *head = &m->ahead[addr_hash(&m->facts[j].addr) & (nh - 1)];
    m->anext[j] = *head;
    *head = j;
  }

  int n = m->n, nv = m->nv, ns = f->nslots;
  m->w = (n + 63) / 64;
  if (m->w == 0)
    m->w = 1;
  // CSR by vreg (value, base, index) and by slot.
  m->vstart = calloc(nv + 2, sizeof(int));
  m->sstart = calloc(ns + 2, sizeof(int));
  for (int j = 0; j < n; j++) {
    MemFact *mf = &m->facts[j];
    if (!mf->val_imm && mf->val >= 0 && mf->val < nv)
      m->vstart[mf->val + 1]++;
    if (mf->addr.kind == IRA_VREG && mf->addr.vreg < nv)
      m->vstart[mf->addr.vreg + 1]++;
    if (mf->addr.has_index && mf->addr.index < nv)
      m->vstart[mf->addr.index + 1]++;
    if (mf->addr.kind == IRA_SLOT)
      m->sstart[mf->addr.slot + 1]++;
  }
  for (int v = 0; v < nv; v++)
    m->vstart[v + 1] += m->vstart[v];
  for (int s = 0; s < ns; s++)
    m->sstart[s + 1] += m->sstart[s];
  m->vlist = malloc(sizeof(int) * (3 * n + 1));
  m->slist = malloc(sizeof(int) * (n + 1));
  m->symlist = malloc(sizeof(int) * (n + 1));
  m->mask_any = calloc(m->w, sizeof(uint64_t));
  m->mask_vreg = calloc(m->w, sizeof(uint64_t));
  m->other[0] = calloc((size_t)m->w * IR_ALIAS_CLASSES, sizeof(uint64_t));
  for (int c = 1; c < IR_ALIAS_CLASSES; c++)
    m->other[c] = m->other[0] + (size_t)m->w * c;
  int *vf = calloc(nv + 1, sizeof(int)), *sf = calloc(ns + 1, sizeof(int));
  for (int j = 0; j < n; j++) {
    MemFact *mf = &m->facts[j];
    if (!mf->val_imm && mf->val >= 0 && mf->val < nv)
      m->vlist[m->vstart[mf->val] + vf[mf->val]++] = j;
    if (mf->addr.kind == IRA_VREG && mf->addr.vreg < nv)
      m->vlist[m->vstart[mf->addr.vreg] + vf[mf->addr.vreg]++] = j;
    if (mf->addr.has_index && mf->addr.index < nv)
      m->vlist[m->vstart[mf->addr.index] + vf[mf->addr.index]++] = j;
    if (mf->addr.kind == IRA_SLOT)
      m->slist[m->sstart[mf->addr.slot] + sf[mf->addr.slot]++] = j;
    if (mf->cls == MC_SYM)
      m->symlist[m->nsym++] = j;
    if (mf->cls != MC_SLOT)
      bset(m->mask_any, j);
    for (int c = 1; c < IR_ALIAS_CLASSES && mf->alias; c++)
      if (c != mf->alias)
        bset(m->other[c], j);
    if (mf->cls == MC_VREG)
      bset(m->mask_vreg, j);
  }
  free(vf);
  free(sf);
}

static void mem_kill_vreg(MemOpt *m, uint64_t *s, int v) {
  if (v < 0 || v >= m->nv)
    return;
  for (int q = m->vstart[v]; q < m->vstart[v + 1]; q++)
    bclr(s, m->vlist[q]);
}

static void mem_kill_any(MemOpt *m, uint64_t *s) {
  for (int q = 0; q < m->w; q++)
    s[q] &= ~m->mask_any[q];
}

// The effect of a write of n bytes at *ad on the facts in s. alias is the
// class of the write (IrInst.alias).
static void mem_kill_write(MemOpt *m, uint64_t *s, const IrAddr *ad, int n, int alias) {
  const uint64_t *other = m->other[alias];
  switch (ad->kind) {
  case IRA_SLOT:
    for (int q = m->sstart[ad->slot]; q < m->sstart[ad->slot + 1]; q++) {
      int j = m->slist[q];
      if (range_overlap(&m->facts[j].addr, m->facts[j].size, ad, n))
        bclr(s, j);
    }
    if (m->escaped[ad->slot])   // a vreg pointer may point into this slot
      for (int q = 0; q < m->w; q++)
        s[q] &= ~m->mask_vreg[q] | other[q];
    break;
  case IRA_SYM:
    for (int q = 0; q < m->nsym; q++) {
      int j = m->symlist[q];
      if (m->facts[j].addr.sym == ad->sym &&
          range_overlap(&m->facts[j].addr, m->facts[j].size, ad, n))
        bclr(s, j);
    }
    for (int q = 0; q < m->w; q++)
      s[q] &= ~m->mask_vreg[q] | other[q];
    break;
  case IRA_VREG: {
    // Of the facts off the same base, the ranges decide.
    memcpy(m->tmp, s, sizeof(uint64_t) * m->w);
    for (int q = 0; q < m->w; q++)
      s[q] &= ~m->mask_any[q] | other[q];
    int v = ad->vreg;
    if (v >= 0 && v < m->nv)
      for (int q = m->vstart[v]; q < m->vstart[v + 1]; q++) {
        int j = m->vlist[q];
        MemFact *mf = &m->facts[j];
        if (!bget(m->tmp, j) || mf->addr.kind != IRA_VREG || mf->addr.vreg != v)
          continue;
        if (range_overlap(&mf->addr, mf->size, ad, n))
          bclr(s, j);
        else
          bset(s, j);
      }
    break;
  }
  }
}

// The transfer of one instruction (fact g, or -1) on s.
static void mem_transfer(MemOpt *m, IrInst *in, int g, uint64_t *s) {
  switch (in->op) {
  case IR_STORE:
  case IR_VSTORE:
    mem_kill_write(m, s, &in->addr, mem_size_of(in), in->alias);
    break;
  case IR_COPY:
  case IR_ZERO:
    if (in->imm <= 1 << 20) {
      IrAddr ad = {.kind = IRA_VREG, .vreg = in->a.vreg};
      mem_kill_write(m, s, &ad, (int)in->imm, 0);
      break;
    }
    // Fall through.
  case IR_CALL:
  case IR_ALOAD: case IR_ASTORE: case IR_XCHG: case IR_RMW: case IR_CAS: case IR_FENCE:
    mem_kill_any(m, s);
    break;
  case IR_ASM:
    if (ir_asm_writes_mem(in))
      mem_kill_any(m, s);
    break;
  case IR_INSN:
    if (insn_stores(in))
      mem_kill_write(m, s, &in->addr, mem_size_of(in), 0);
    break;
  case IR_PARAM:
    if (in->aggr)
      mem_kill_write(m, s, &in->addr, (int)in->aggr->size, 0);
    break;
  default:
    break;
  }
  if (in->has_dst)
    mem_kill_vreg(m, s, in->dst);
  if (g >= 0)
    bset(s, g);
}

static void mem_avail(MemOpt *m) {
  IrFunc *f = m->f;
  int nb = f->nblocks, w = m->w;
  m->in = calloc((size_t)nb * w, sizeof(uint64_t));
  m->out = malloc((size_t)nb * w * sizeof(uint64_t));
  memset(m->out, 0xff, (size_t)nb * w * sizeof(uint64_t));
  bool *dirty = malloc(nb), changed = true;   // blocks with a new input
  memset(dirty, 1, nb);
  while (changed) {
    changed = false;
    for (int i = 0; i < nb; i++) {
      if (!dirty[i])
        continue;
      dirty[i] = false;
      IrBlock *b = f->blocks[i];
      uint64_t *in = m->in + (size_t)i * w;
      if (i == 0 || b->npreds == 0) {
        memset(in, 0, sizeof(uint64_t) * w);
      } else {
        memset(in, 0xff, sizeof(uint64_t) * w);
        for (int p = 0; p < b->npreds; p++) {
          uint64_t *po = m->out + (size_t)b->preds[p]->id * w;
          for (int q = 0; q < w; q++)
            in[q] &= po[q];
        }
      }
      memcpy(m->cur, in, sizeof(uint64_t) * w);
      for (int k = 0; k < b->ninsts; k++)
        mem_transfer(m, &b->insts[k], m->gen[m->base[i] + k], m->cur);
      uint64_t *out = m->out + (size_t)i * w;
      if (memcmp(out, m->cur, sizeof(uint64_t) * w)) {
        memcpy(out, m->cur, sizeof(uint64_t) * w);
        for (int q = 0; q < b->nsuccs; q++) {
          dirty[b->succs[q]->id] = true;
          changed = true;
        }
      }
    }
  }
  free(dirty);
}

static void mem_set_unary(MemOpt *m, IrInst *in, IrOp op, IrType from, int bits, int src) {
  in->op = op;
  in->from_type = from;
  in->bits = bits;
  in->a = ir_vreg_op(m->f, src);
  in->b = no_operand();
  m->changes++;
}

// Replaces load `in` by the value of available fact mf, when they match.
static bool mem_forward_1(MemOpt *m, IrInst *in, MemFact *mf);
static bool mem_forward(MemOpt *m, IrInst *in, MemFact *mf) {
  if (!mem_forward_1(m, in, mf))
    return false;
  // The instruction is no load any more: drop its memory fields.
  memset(&in->addr, 0, sizeof(in->addr));
  in->mem_size = 0;
  in->mem_signed = false;
  return true;
}

static bool mem_forward_1(MemOpt *m, IrInst *in, MemFact *mf) {
  IrType t = in->type;
  int n = in->mem_size;
  int full = irt_size(t);
  if (!mf->is_store) {
    if (mf->type != t || mf->size != n || (n < full && mf->sg != in->mem_signed))
      return false;
    in->op = IR_MOV;   // d = mov d when the load reloads its own value
    in->a = ir_vreg_op(m->f, mf->val);
    in->b = no_operand();
    m->changes++;
    return true;
  }
  if (mf->size != n)
    return false;
  if (mf->val_imm) {
    if (irt_is_fp(t))
      return false;
    uint64_t x = (uint64_t)mf->imm;
    if (n < 8) {
      uint64_t mask = ((uint64_t)1 << (8 * n)) - 1;
      x &= mask;
      if (in->mem_signed && (x >> (8 * n - 1)) & 1)
        x |= ~mask;
    }
    in->op = IR_CONST;
    in->imm = canon(t, x);
    in->fimm = 0;
    in->a = no_operand();
    in->b = no_operand();
    m->changes++;
    return true;
  }
  IrType st = mf->type;
  bool exact = st == t && n == full;
  if (mf->val == in->dst && !exact)
    return false;
  if (irt_is_fp(t) || irt_is_fp(st)) {
    if (st != t || n != full)
      return false;
    in->op = IR_MOV;
    in->a = ir_vreg_op(m->f, mf->val);
    in->b = no_operand();
    m->changes++;
    return true;
  }
  // Integers: the stored value truncated to n bytes, extended as the load does.
  if (n == full && st == t) {
    in->op = IR_MOV;
    in->a = ir_vreg_op(m->f, mf->val);
    in->b = no_operand();
    m->changes++;
    return true;
  }
  if (n == 4 && t == IRT_I32 && st == IRT_I64) {
    mem_set_unary(m, in, IR_TRUNC, IRT_I64, 0, mf->val);
    return true;
  }
  if (n < 4 || (n == 4 && t == IRT_I64)) {
    mem_set_unary(m, in, in->mem_signed ? IR_SEXT : IR_ZEXT, st, 8 * n, mf->val);
    return true;
  }
  return false;
}

static void mem_free(MemOpt *m) {
  free(m->facts);
  free(m->gen);
  free(m->base);
  free(m->escaped);
  free(m->vstart);
  free(m->vlist);
  free(m->sstart);
  free(m->slist);
  free(m->symlist);
  free(m->ahead);
  free(m->anext);
  free(m->mask_any);
  free(m->mask_vreg);
  free(m->other[0]);
  free(m->in);
  free(m->out);
  free(m->cur);
  free(m->tmp);
}

// Returns the number of loads replaced.
static bool mem_fwd_enabled(void) {
  static int on = -1;
  if (on < 0) {
    char *e = getenv("ANDOC_IR_MEMFWD");
    on = !(e && *e == '0');
  }
  return on;
}

// Removes stores to what the same block stores again before anything can read it.
#define DEAD_STORES_MAX 8      // stores looked at at a time
static int dead_stores(IrFunc *f) {
  int changes = 0;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    IrInst *later[DEAD_STORES_MAX];      // stores after this point, with nothing between that reads there
    int n = 0;
    bool any = false;
    for (int k = b->ninsts - 1; k >= 0; k--) {
      IrInst *in = &b->insts[k];
      if (in->has_dst)
        for (int j = 0; j < n; j++)
          if ((later[j]->addr.kind == IRA_VREG && later[j]->addr.vreg == in->dst) ||
              (later[j]->addr.has_index && later[j]->addr.index == in->dst))
            later[j--] = later[--n];
      if (in->op == IR_STORE && !in->is_volatile) {
        bool dead = false;
        for (int j = 0; j < n && !dead; j++) {
          IrAddr at = later[j]->addr;
          at.offset = in->addr.offset;
          dead = ir_same_addr(&at, &in->addr) && later[j]->addr.offset <= in->addr.offset &&
                 in->addr.offset + in->mem_size <= later[j]->addr.offset + later[j]->mem_size;
        }
        if (dead) {
          in->op = IR_CONST;             // of nothing: removed below
          in->dst = -1;
          any = true;
        } else {
          if (n == DEAD_STORES_MAX)
            memmove(later, later + 1, sizeof(IrInst *) * --n);
          later[n++] = in;
        }
      } else if (in->op == IR_LOAD && !in->is_volatile) {
        for (int j = 0; j < n; j++) {
          IrAddr *p = &later[j]->addr, *q = &in->addr;
          bool same = p->kind == q->kind && (p->kind == IRA_VREG ? p->vreg == q->vreg : p->kind == IRA_SLOT ? p->slot == q->slot : p->sym == q->sym);
          bool apart = same ? !range_overlap(p, later[j]->mem_size, q, in->mem_size) : p->kind == IRA_SLOT && q->kind == IRA_SLOT;
          if (!apart)
            later[j--] = later[--n];
        }
      } else if (!licm_pure(in) && in->op != IR_CMP && in->op != IR_MOV && in->op != IR_CONST && in->op != IR_ADDR) {
        n = 0;
      }
    }
    if (!any)
      continue;
    int m = 0;
    for (int k = 0; k < b->ninsts; k++)
      if (b->insts[k].op != IR_CONST || b->insts[k].dst >= 0)
        b->insts[m++] = b->insts[k];
    changes += b->ninsts - m;
    b->ninsts = m;
  }
  return changes;
}

static int mem_opt(IrFunc *f) {
  if (f->nblocks == 0)
    return 0;
  ir_compute_edges(f);
  MemOpt m;
  memset(&m, 0, sizeof(m));
  m.f = f;
  m.nv = f->nvregs;
  mem_collect(&m);
  if (m.n == 0 || (size_t)f->nblocks * m.w > 4000000) {
    mem_free(&m);
    return 0;
  }
  m.cur = malloc(sizeof(uint64_t) * m.w);
  m.tmp = malloc(sizeof(uint64_t) * m.w);
  mem_avail(&m);
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    memcpy(m.cur, m.in + (size_t)i * m.w, sizeof(uint64_t) * m.w);
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      int g = m.gen[m.base[i] + k];
      if (in->op == IR_LOAD && !in->is_volatile) {
        // The most recent matching fact is as good as any: all available
        // facts for one address hold the same value.
        for (int j = m.ahead[addr_hash(&in->addr) & (m.nhash - 1)]; j >= 0; j = m.anext[j]) {
          if (j == g || !bget(m.cur, j) || !ir_same_addr(&m.facts[j].addr, &in->addr))
            continue;
          // A store of this load's class may have changed what a fact of
          // another class says.
          if (m.facts[j].alias && m.facts[j].alias != in->alias)
            continue;
          if (mem_forward(&m, in, &m.facts[j]))
            break;
        }
      }
      // A replaced load still leaves its dst equal to the memory, so the
      // transfer (kill dst, gen g) is that of the original load.
      mem_transfer(&m, in, g, m.cur);
    }
  }
  int changes = m.changes;
  mem_free(&m);
  return changes;
}

// Partly redundant loads: a load at which some of the ways into its block have the
// value in a register already, because they have loaded or stored it. The others
// load it at their end, or on the edge into a loop, so no way loads more than before.
// That takes such loads out of loops, and out of the usual way when only an unusual
// one (which caught an exception, say) lost the value.
#define PRE_PREDS 8        // predecessors
#define PRE_LOADS 2        // that get a load

typedef struct { IrBlock *b, *edge; IrInst in; } PreIns;   // before b's jump, or on its edge to `edge`

// Whether the value of mf is what load `in` gives, without a conversion.
static bool pre_same(const MemFact *mf, const IrInst *in) {
  if (mf->size != in->mem_size || mf->type != in->type || (mf->alias && mf->alias != in->alias))
    return false;
  if (mf->size == irt_size(in->type))
    return !(mf->val_imm && irt_is_fp(in->type));
  return !mf->is_store && mf->sg == in->mem_signed;
}

static int load_pre(IrFunc *f) {
  ir_compute_cfg(f);
  MemOpt m;
  memset(&m, 0, sizeof(m));
  m.f = f;
  m.nv = f->nvregs;
  mem_collect(&m);
  if (m.n == 0 || (size_t)f->nblocks * m.w > 4000000) {
    mem_free(&m);
    return 0;
  }
  m.cur = malloc(sizeof(uint64_t) * m.w);
  m.tmp = malloc(sizeof(uint64_t) * m.w);
  mem_avail(&m);
  PreIns *ins = NULL;
  int nins = 0, cap = 0, changes = 0;
  for (int i = 1; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    bool ok = b->npreds >= 2 && b->npreds <= PRE_PREDS && !b->pad;
    for (int p = 0; ok && p < b->npreds; p++)
      ok = !ir_unwind(b->preds[p]);
    if (!ok)
      continue;
    // The facts that hold here if they hold at the start of the block.
    memset(m.cur, 0xff, sizeof(uint64_t) * m.w);
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op == IR_LOAD && !in->is_volatile && !irt_is_vec(in->type)) {
        int have[PRE_PREDS], nhave = 0, nload = 0;
        for (int p = 0; p < b->npreds; p++) {
          uint64_t *out = m.out + (size_t)b->preds[p]->id * m.w;
          have[p] = -1;
          for (int j = m.ahead[addr_hash(&in->addr) & (m.nhash - 1)]; j >= 0 && have[p] < 0; j = m.anext[j])
            if (bget(out, j) && bget(m.cur, j) && ir_same_addr(&m.facts[j].addr, &in->addr) && pre_same(&m.facts[j], in))
              have[p] = j;
          nhave += have[p] >= 0;
          if (have[p] < 0)
            nload += b->preds[p]->nsuccs == 1 || b->preds[p]->loop_depth < b->loop_depth ? 1 : PRE_LOADS + 1;
        }
        if (nhave && nload <= PRE_LOADS) {
          int t = ir_new_vreg(f, in->type, f->vregs[in->dst].name);
          for (int p = 0; p < b->npreds; p++) {
            // Its only predecessor may be one of these too, and have set t.
            IrBlock *from = b->preds[p]->npreds == 1 ? b->preds[p]->preds[0] : NULL;
            bool set = false;
            for (int q = 0; q < b->npreds; q++)
              set |= q != p && have[p] >= 0 && b->preds[q] == from && have[q] == have[p];
            if (set)
              continue;
            if (nins == cap)
              ins = realloc(ins, sizeof(PreIns) * (cap = cap ? 2 * cap : 16));
            PreIns *x = &ins[nins++];
            x->b = b->preds[p];
            x->edge = have[p] < 0 && x->b->nsuccs > 1 ? b : NULL;
            x->in = *in;
            x->in.dst = t;
            if (have[p] < 0)
              continue;
            MemFact *mf = &m.facts[have[p]];
            memset(&x->in, 0, sizeof(IrInst));
            x->in.op = mf->val_imm ? IR_CONST : IR_MOV;
            x->in.type = in->type;
            x->in.has_dst = true;
            x->in.dst = t;
            if (mf->val_imm)
              x->in.imm = canon(in->type, (uint64_t)mf->imm);
            else
              x->in.a = ir_vreg_op(f, mf->val);
          }
          int d = in->dst;
          IrType type = in->type;
          memset(in, 0, sizeof(*in));
          in->op = IR_MOV;
          in->type = type;
          in->has_dst = true;
          in->dst = d;
          in->a = ir_vreg_op(f, t);
          changes++;
        }
      }
      // What this instruction makes known is no matter: only what it ends.
      mem_transfer(&m, in, -1, m.cur);
    }
  }
  for (int i = 0; i < nins; i++) {
    IrBlock *b = ins[i].b;
    if (ins[i].edge) {
      IrBlock *e = ir_new_block(f), *to = ins[i].edge;
      IrInst *j = ir_append(e, IR_JMP), *t = &b->insts[b->ninsts - 1];
      j->type = IRT_I32;
      j->target[0] = to;
      for (int q = 0; q < 2; q++)
        if (t->target[q] == to)
          t->target[q] = e;
      for (int q = i; q < nins; q++)     // the others on this edge
        if (ins[q].b == b && ins[q].edge == to) {
          ins[q].b = e;
          ins[q].edge = NULL;
        }
      b = e;
    }
    ir_append(b, IR_JMP);
    b->insts[b->ninsts - 1] = b->insts[b->ninsts - 2];
    b->insts[b->ninsts - 2] = ins[i].in;
  }
  free(ins);
  mem_free(&m);
  return changes;
}

// --- Dominator-scoped value numbering and redundant-branch folding -----------
//
// Single-definition values only (see DESIGN.md, "Value numbering"). A vreg
// defined exactly once, by a definition that dominates the use, has one value
// from the moment it is last defined until the next time the definition runs.
// So two instructions I1 (dominating) and I2 that compute the same pure
// function of such vregs compute the same value: after the last definition of
// an operand that precedes I2, I1 must run again before I2 (it dominates I2),
// with the same operand values.

typedef struct {
  int kind;          // 0: compare form (cond, a, b); 1: truth of vreg a
  IrOp op;
  IrType type, from_type;
  int bits;
  bool is_signed;
  IrCond cond;
  int ak, bk;        // operand kinds
  int64_t ai, bi;    // vreg or immediate
  // IR_ADDR (vreg base)
  int64_t off;
  bool has_index;
  int64_t index;
  int scale;
} VKey;

typedef struct { VKey key; int blk, k, dst, next; } VEnt;

typedef struct {
  IrFunc *f;
  Dom dom;
  int *ndefs, *defb, *defk;
  // A vreg with several definitions has one value between two of them in a
  // block: ver numbers the last definition walked, bstart the block's start.
  // ver is NULL when only values that hold everywhere are wanted.
  int *ver, bstart;
} Gvn;

static bool gvn_dominates(Gvn *g, int db, int dk, int blk, int k) {
  return dominates(&g->dom, db, blk) && (db != blk || dk < k);
}

// The canonical single-definition vreg standing for v at (blk, k), looking
// through copies; -1 when v is not single-definition or its definition does
// not dominate the position.
static int gvn_canon(Gvn *g, int v, int blk, int k) {
  if (g->ndefs[v] != 1 || !gvn_dominates(g, g->defb[v], g->defk[v], blk, k))
    return -1;
  for (;;) {
    int db = g->defb[v], dk = g->defk[v];
    IrInst *d = &g->f->blocks[db]->insts[dk];
    if (d->op != IR_MOV || d->a.kind != IRO_VREG)
      return v;
    int s = d->a.vreg;
    if (g->ndefs[s] != 1 || !gvn_dominates(g, g->defb[s], g->defk[s], db, dk))
      return v;
    v = s;
  }
}

// The number of the value of v at (blk, k), or -1.
static int64_t gvn_value(Gvn *g, int v, int blk, int k) {
  int c = gvn_canon(g, v, blk, k);
  if (c >= 0 || !g->ver)
    return c;
  return (int64_t)MAX(g->ver[v], g->bstart) << 32 | v;
}

static bool gvn_operand(Gvn *g, IrOperand *op, int blk, int k, int *kind, int64_t *val) {
  *kind = op->kind;
  *val = 0;
  if (op->kind == IRO_IMM)
    *val = op->imm;
  else if (op->kind == IRO_VREG) {
    *val = gvn_value(g, op->vreg, blk, k);
    if (*val < 0)
      return false;
  }
  return true;
}

static bool gvn_cond_int(IrCond c) { return c <= IRC_UGE; }

// Orders the operands of a commutative operation / compare canonically.
static void gvn_normalize(VKey *key) {
  bool swap = false;
  if (key->op == IR_CMP) {
    if (!gvn_cond_int(key->cond))
      return;
  } else if (key->op == IR_CBR) {
    if (!gvn_cond_int(key->cond) && key->cond != IRC_FEQ && key->cond != IRC_FNE)
      return;
  } else if (!((key->op == IR_ADD || key->op == IR_MUL || key->op == IR_AND ||
                key->op == IR_OR || key->op == IR_XOR) && !irt_is_fp(key->type))) {
    return;
  }
  if (key->ak == IRO_IMM && key->bk == IRO_VREG)
    swap = true;
  else if (key->ak == IRO_VREG && key->bk == IRO_VREG && key->ai > key->bi)
    swap = true;
  if (!swap)
    return;
  int tk = key->ak; key->ak = key->bk; key->bk = tk;
  int64_t ti = key->ai; key->ai = key->bi; key->bi = ti;
  if (key->op == IR_CMP || key->op == IR_CBR)
    key->cond = mirror_cond(key->cond);
}

static bool gvn_pure(IrInst *in) {
  switch (in->op) {
  case IR_ADD: case IR_SUB: case IR_MUL:
  case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SAR: case IR_SHR:
  case IR_NEG: case IR_NOT: case IR_ADDO: case IR_SUBO: case IR_MULO:
  case IR_SMULH: case IR_UMULH: case IR_CLZ: case IR_CTZ: case IR_POPCNT: case IR_BSWAP:
  case IR_FADD: case IR_FSUB: case IR_FMUL: case IR_FDIV: case IR_FNEG: case IR_CMP:
  case IR_SEXT: case IR_ZEXT: case IR_TRUNC: case IR_SITOF: case IR_UITOF:
  case IR_FTOSI: case IR_FTOUI: case IR_FEXT: case IR_FTRUNC: case IR_BITCAST:
    return !irt_is_vec(in->type);
  case IR_ADDR:
    return in->addr.kind == IRA_VREG;
  case IR_TLSADDR:
    return true;
  case IR_INSN:
    return in->has_dst && !in->insn_mem && in->nargs <= 3;
  default:
    return false;
  }
}

// (x + c) - c, where the first value is needed anyway: x.
static bool gvn_undone(Gvn *g, IrInst *in, int blk, int k) {
  if ((in->op != IR_ADD && in->op != IR_SUB) || in->a.kind != IRO_VREG || in->b.kind != IRO_IMM)
    return false;
  int v = gvn_canon(g, in->a.vreg, blk, k);
  if (v < 0)
    return false;
  int db = g->defb[v], dk = g->defk[v];
  IrInst *d = &g->f->blocks[db]->insts[dk];
  if ((d->op != IR_ADD && d->op != IR_SUB) || d->type != in->type || d->a.kind != IRO_VREG || d->b.kind != IRO_IMM)
    return false;
  uint64_t c = d->op == IR_ADD ? (uint64_t)d->b.imm : -(uint64_t)d->b.imm;
  c += in->op == IR_ADD ? (uint64_t)in->b.imm : -(uint64_t)in->b.imm;
  int x = gvn_canon(g, d->a.vreg, db, dk);
  if (x < 0 || (in->type == IRT_I32 ? (uint32_t)c : c) != 0 || g->f->vregs[x].type != in->type)
    return false;
  in->op = IR_MOV;
  in->a = ir_vreg_op(g->f, x);
  in->b = no_operand();
  return true;
}

static bool gvn_key(Gvn *g, IrInst *in, int blk, int k, VKey *key) {
  memset(key, 0, sizeof(*key));
  key->op = in->op;
  key->type = in->type;
  key->from_type = in->from_type;
  key->bits = in->bits;
  key->is_signed = in->is_signed;
  key->cond = in->op == IR_CMP ? in->cond : 0;
  if (in->op == IR_INSN) {
    // Its text and constants, and up to three operands.
    key->off = (intptr_t)in->insn;
    int kind[3] = {0};
    int64_t val[3] = {0};
    for (int i = 0; i < in->nargs; i++)
      if (!gvn_operand(g, &in->args[i], blk, k, &kind[i], &val[i]))
        return false;
    key->ak = kind[0], key->ai = val[0];
    key->bk = kind[1], key->bi = val[1];
    key->scale = kind[2], key->index = val[2];
    return true;
  }
  if (!gvn_operand(g, &in->a, blk, k, &key->ak, &key->ai) ||
      !gvn_operand(g, &in->b, blk, k, &key->bk, &key->bi))
    return false;
  if (in->op == IR_TLSADDR)
    key->off = (intptr_t)in->addr.sym;
  if (in->op == IR_ADDR) {
    int64_t bv = gvn_value(g, in->addr.vreg, blk, k);
    if (bv < 0)
      return false;
    key->ak = IRO_VREG;
    key->ai = bv;
    key->off = in->addr.offset;
    if (in->addr.has_index) {
      int64_t iv = gvn_value(g, in->addr.index, blk, k);
      if (iv < 0)
        return false;
      key->has_index = true;
      key->index = iv;
      key->scale = in->addr.scale;
    }
  }
  gvn_normalize(key);
  return true;
}

static bool vkey_eq(const VKey *x, const VKey *y) {
  return x->kind == y->kind && x->op == y->op && x->type == y->type &&
         x->from_type == y->from_type && x->bits == y->bits &&
         x->is_signed == y->is_signed && x->cond == y->cond &&
         x->ak == y->ak && x->bk == y->bk && x->ai == y->ai && x->bi == y->bi &&
         x->off == y->off && x->has_index == y->has_index &&
         x->index == y->index && x->scale == y->scale;
}

static uint64_t vkey_hash(const VKey *x) {
  uint64_t h = 1469598103934665603ULL;
#define MIX(v) h = (h ^ (uint64_t)(v)) * 1099511628211ULL; h ^= h >> 29
  MIX(x->kind); MIX(x->op); MIX(x->type); MIX(x->from_type); MIX(x->bits);
  MIX(x->is_signed); MIX(x->cond); MIX(x->ak); MIX(x->bk); MIX(x->ai); MIX(x->bi);
  MIX(x->off); MIX(x->has_index); MIX(x->index); MIX(x->scale);
#undef MIX
  return h;
}

// The condition of a conditional terminator as a key: `cbr` is a compare;
// `br c` is the compare that defines c when there is one, else the truth of c.
static bool gvn_cond_key(Gvn *g, IrInst *t, int blk, int k, VKey *key) {
  memset(key, 0, sizeof(*key));
  if (t->op == IR_CBR) {
    key->kind = 0;
    key->op = IR_CBR;
    key->type = t->type;
    key->cond = t->cond;
    if (!gvn_operand(g, &t->a, blk, k, &key->ak, &key->ai) ||
        !gvn_operand(g, &t->b, blk, k, &key->bk, &key->bi))
      return false;
    gvn_normalize(key);
    return true;
  }
  if (t->op != IR_BR || t->a.kind != IRO_VREG)
    return false;
  int c = gvn_canon(g, t->a.vreg, blk, k);
  if (c < 0)
    return false;
  IrInst *d = &g->f->blocks[g->defb[c]]->insts[g->defk[c]];
  if (d->op == IR_CMP) {
    key->kind = 0;
    key->op = IR_CBR;
    key->type = d->type;
    key->cond = d->cond;
    if (!gvn_operand(g, &d->a, g->defb[c], g->defk[c], &key->ak, &key->ai) ||
        !gvn_operand(g, &d->b, g->defb[c], g->defk[c], &key->bk, &key->bi))
      return false;
    gvn_normalize(key);
    return true;
  }
  key->kind = 1;
  key->op = IR_BR;
  key->type = t->a.type;
  key->ak = IRO_VREG;
  key->ai = c;
  return true;
}

// 1: b's condition is true when a's is true; 0: false; -1: unknown.
static int gvn_implies(const VKey *a, const VKey *b) {
  if (a->kind != b->kind || a->op != b->op || a->type != b->type ||
      a->ak != b->ak || a->bk != b->bk || a->ai != b->ai || a->bi != b->bi)
    return -1;
  if (a->kind == 1)
    return 1;
  if (a->cond == b->cond)
    return 1;
  if (gvn_cond_int(a->cond) && gvn_cond_int(b->cond) && b->cond == inverse_cond(a->cond))
    return 0;
  return -1;
}

// A compare of an i64 vreg with zero whose outcome is known once the vreg is
// non-null: the vreg in *v and the outcome (0 / 1), or -1 for any other inst.
static int nn_pattern(IrInst *in, int *v) {
  if ((in->op != IR_CBR && in->op != IR_CMP) || in->type != IRT_I64 || !gvn_cond_int(in->cond))
    return -1;
  IrCond cond = in->cond;
  IrOperand *pv = &in->a, *z = &in->b;
  if (pv->kind == IRO_IMM) {
    pv = &in->b; z = &in->a;
    cond = mirror_cond(cond);
  }
  if (pv->kind != IRO_VREG || z->kind != IRO_IMM || z->imm != 0)
    return -1;
  *v = pv->vreg;
  switch (cond) {
  case IRC_EQ: case IRC_ULE: case IRC_ULT: return 0;
  case IRC_NE: case IRC_UGT: case IRC_UGE: return 1;
  default: return -1;
  }
}

static void nn_fold(Opt *o, IrInst *in, int res) {
  if (in->op == IR_CBR)
    make_jmp(o, in, in->target[res ? 0 : 1]);
  else
    set_const_int(o, in, res);
}

// An access that proves its base non-null: a non-volatile scalar load/store
// through a vreg base without index and with a small offset.
static bool nn_deref_base(IrInst *in, int *base) {
  if ((in->op != IR_LOAD && in->op != IR_STORE) || in->is_volatile || irt_is_vec(in->type) ||
      in->addr.kind != IRA_VREG || in->addr.has_index ||
      in->addr.offset >= 4096 || in->addr.offset <= -4096)
    return false;
  *base = in->addr.vreg;
  return true;
}

// Forward must-analysis "this vreg is non-null here", for vregs with several
// definitions (the per-path dereferences of a join, as in a loop that picks an
// item from one of two arrays). IN of a block is the intersection of its
// predecessors' OUT (the entry starts empty); a dereference of v sets v;
// `d = mov s` copies s's bit; any other definition of d clears it. A vreg with
// a constant definition (or a copy of one) never gets a bit from a dereference:
// its value may be a literal address. Only the vregs of the null tests, and
// those whose copies reach one, have a bit. Returns true when it folded something.
typedef struct {
  int op;         // NN_*
  int dst, src;   // bits
} NnEvent;
enum { NN_SET, NN_CLEAR, NN_COPY };

static void nn_apply(const NnEvent *e, uint64_t *cur) {
  if (e->op == NN_SET || (e->op == NN_COPY && bget(cur, e->src)))
    bset(cur, e->dst);
  else
    bclr(cur, e->dst);
}

// What an instruction does to the bits: at most two events.
static int nn_events(IrInst *in, const int *bit, const bool *cv, NnEvent *e) {
  int base, n = 0;
  if (nn_deref_base(in, &base) && bit[base] >= 0 && !cv[base])
    e[n++] = (NnEvent){NN_SET, bit[base], 0};
  if (in->has_dst && bit[in->dst] >= 0) {
    if (in->op == IR_MOV && in->a.kind == IRO_VREG)
      e[n++] = (NnEvent){NN_COPY, bit[in->dst], bit[in->a.vreg]};
    else
      e[n++] = (NnEvent){NN_CLEAR, bit[in->dst], 0};
  }
  return n;
}

static bool nonnull_flow(Opt *o, const int *rpo, int nr) {
  IrFunc *f = o->f;
  int nb = f->nblocks, nv = f->nvregs, ng = 0;
  int *bit = malloc(sizeof(int) * (nv + 1));
  memset(bit, 0xff, sizeof(int) * (nv + 1));
  int nmov = 0, capmov = 0;
  IrInst **mov = NULL;       // the copies and constants
  for (int i = 0; i < nb; i++)
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      IrInst *in = &f->blocks[i]->insts[k];
      int v;
      if (nn_pattern(in, &v) >= 0 && bit[v] < 0)
        bit[v] = ng++;
      if (in->has_dst && (in->op == IR_CONST || (in->op == IR_MOV && in->a.kind == IRO_VREG))) {
        if (nmov == capmov) {
          capmov = capmov ? 2 * capmov : 64;
          mov = realloc(mov, sizeof(IrInst *) * capmov);
        }
        mov[nmov++] = in;
      }
    }
  if (ng == 0) {
    free(bit);
    free(mov);
    return false;
  }
  for (bool grew = true; grew;) {
    grew = false;
    for (int j = nmov - 1; j >= 0; j--)
      if (mov[j]->op == IR_MOV && bit[mov[j]->dst] >= 0 && bit[mov[j]->a.vreg] < 0) {
        bit[mov[j]->a.vreg] = ng++;
        grew = true;
      }
  }
  bool *cv = calloc(nv + 1, 1);
  for (bool grew = true; grew;) {
    grew = false;
    for (int j = 0; j < nmov; j++)
      if (!cv[mov[j]->dst] && bit[mov[j]->dst] >= 0 && (mov[j]->op == IR_CONST || cv[mov[j]->a.vreg]))
        cv[mov[j]->dst] = grew = true;
  }
  free(mov);

  // The events of each block; without a dereference there is nothing to do.
  int nev = 0, capev = 0;
  NnEvent *ev = NULL;
  int *evat = malloc(sizeof(int) * (nb + 1));
  bool any = false;
  for (int i = 0; i < nb; i++) {
    evat[i] = nev;
    for (int k = 0; k < f->blocks[i]->ninsts; k++) {
      if (nev + 2 > capev) {
        capev = capev ? 2 * capev : 64;
        ev = realloc(ev, sizeof(NnEvent) * capev);
      }
      int n = nn_events(&f->blocks[i]->insts[k], bit, cv, ev + nev);
      any |= n && ev[nev].op == NN_SET;
      nev += n;
    }
  }
  evat[nb] = nev;
  bool did = false;
  int w = (ng + 63) / 64;
  if (any && (double)nb * w * 8 <= 64e6) {
    size_t sz = sizeof(uint64_t) * w;
    uint64_t *in_ = malloc(sz * nb), *out = malloc(sz * nb), *cur = malloc(sz);
    memset(in_, 0xff, sz * nb);
    memset(out, 0xff, sz * nb);
    bool *dirty = malloc(nb), stable = false;
    memset(dirty, 1, nb);
    for (int round = 0; round < 40 && !stable; round++) {
      stable = true;
      for (int r = nr - 1; r >= 0; r--) {
        int bi = rpo[r];
        if (!dirty[bi])
          continue;
        dirty[bi] = false;
        IrBlock *b = f->blocks[bi];
        uint64_t *bin = in_ + (size_t)bi * w;
        if (bi == 0) {
          memset(bin, 0, sz);
        } else {
          memset(bin, 0xff, sz);
          for (int p = 0; p < b->npreds; p++) {
            uint64_t *po = out + (size_t)b->preds[p]->id * w;
            for (int x = 0; x < w; x++)
              bin[x] &= po[x];
          }
        }
        memcpy(cur, bin, sz);
        for (int k = evat[bi]; k < evat[bi + 1]; k++)
          nn_apply(&ev[k], cur);
        uint64_t *bo = out + (size_t)bi * w;
        if (memcmp(bo, cur, sz)) {
          memcpy(bo, cur, sz);
          for (int q = 0; q < b->nsuccs; q++)
            dirty[b->succs[q]->id] = true;
          stable = false;
        }
      }
    }
    if (stable) {
      for (int r = 0; r < nr; r++) {
        int bi = rpo[r];
        IrBlock *b = f->blocks[bi];
        memcpy(cur, in_ + (size_t)bi * w, sz);
        for (int k = 0; k < b->ninsts; k++) {
          IrInst *in = &b->insts[k];
          int v, res = nn_pattern(in, &v);
          if (res >= 0 && bget(cur, bit[v])) {
            nn_fold(o, in, res);
            did = true;
          }
          NnEvent e[2];
          int n = nn_events(in, bit, cv, e);
          for (int j = 0; j < n; j++)
            nn_apply(&e[j], cur);
        }
      }
    }
    free(in_); free(out); free(cur); free(dirty);
  }
  free(bit); free(cv); free(ev); free(evat);
  return did;
}

static bool gvn_run(Opt *o) {
  IrFunc *f = o->f;
  ir_drop_unreachable(f);   // also computes predecessors and successors
  int nb = f->nblocks, nv = f->nvregs;
  if (nb == 0)
    return false;
  Gvn g = {f, compute_dominators(f), calloc(nv + 1, sizeof(int)),
           calloc(nv + 1, sizeof(int)), calloc(nv + 1, sizeof(int))};
  int ninst = 0;
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    ninst += b->ninsts;
    for (int k = 0; k < b->ninsts; k++) {
      if (!b->insts[k].has_dst)
        continue;
      int d = b->insts[k].dst;
      g.ndefs[d]++;
      g.defb[d] = i;
      g.defk[d] = k;
    }
  }
  bool did = false;

  // Reverse postorder: dominators come before the blocks they dominate.
  int *rpo = malloc(sizeof(int) * nb), nr = 0;
  int *stk = malloc(sizeof(int) * nb), *si = calloc(nb, sizeof(int));
  bool *seen = calloc(nb, 1);
  int sp = 0;
  stk[sp++] = 0;
  seen[0] = true;
  while (sp) {
    int bi = stk[sp - 1];
    IrBlock *b = f->blocks[bi];
    if (si[bi] < b->nsuccs) {
      int s = b->succs[si[bi]++]->id;
      if (!seen[s]) {
        seen[s] = true;
        stk[sp++] = s;
      }
    } else {
      rpo[nr++] = bi;
      sp--;
    }
  }

  // 1. Value numbering.
  int nbuck = 64;
  while (nbuck < 2 * ninst)
    nbuck <<= 1;
  int *buck = malloc(sizeof(int) * nbuck);
  memset(buck, 0xff, sizeof(int) * nbuck);
  VEnt *ents = malloc(sizeof(VEnt) * (ninst + 1));
  int nent = 0, serial = 0;
  g.ver = calloc(nv + 1, sizeof(int));
  for (int r = nr - 1; r >= 0; r--) {
    int bi = rpo[r];
    IrBlock *b = f->blocks[bi];
    g.bstart = ++serial;
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (k > 0 && in[-1].has_dst)
        g.ver[in[-1].dst] = ++serial;
      if (!in->has_dst || !gvn_pure(in))
        continue;
      if (gvn_undone(&g, in, bi, k)) {
        o->changes++;
        did = true;
        continue;
      }
      VKey key;
      if (!gvn_key(&g, in, bi, k, &key))
        continue;
      int h = (int)(vkey_hash(&key) & (uint64_t)(nbuck - 1));
      int hit = -1;
      for (int e = buck[h]; e >= 0; e = ents[e].next)
        if (vkey_eq(&ents[e].key, &key) &&
            gvn_dominates(&g, ents[e].blk, ents[e].k, bi, k) &&
            f->vregs[ents[e].dst].type == f->vregs[in->dst].type) {
          hit = e;
          break;
        }
      if (hit >= 0) {
        int src = ents[hit].dst;
        in->op = IR_MOV;
        in->type = f->vregs[in->dst].type;
        in->a = ir_vreg_op(f, src);
        in->b = no_operand();
        in->cond = 0;
        in->bits = 0;
        in->is_signed = false;
        memset(&in->addr, 0, sizeof(in->addr));
        o->changes++;
        did = true;
      } else if (g.ndefs[in->dst] == 1 && nent < ninst) {
        ents[nent] = (VEnt){key, bi, k, in->dst, buck[h]};
        buck[h] = nent++;
      }
    }
  }

  free(g.ver);
  g.ver = NULL;

  // 2. Branches decided by a dominating branch on the same condition.
  VKey *tk = calloc(nb, sizeof(VKey));
  bool *hk = calloc(nb, 1);
  for (int i = 0; i < nb; i++) {
    IrBlock *b = f->blocks[i];
    if (b->ninsts == 0)
      continue;
    IrInst *t = &b->insts[b->ninsts - 1];
    if ((t->op == IR_CBR || t->op == IR_BR) && t->target[0] != t->target[1])
      hk[i] = gvn_cond_key(&g, t, i, b->ninsts - 1, &tk[i]);
  }
  for (int i = 0; i < nb; i++) {
    if (!hk[i])
      continue;
    IrBlock *b = f->blocks[i];
    IrInst *t = &b->insts[b->ninsts - 1];
    if (t->op != IR_CBR && t->op != IR_BR)
      continue;
    int outcome = -1;
    // Of the dominating branches that decide it, the first in block order.
    for (int d = i, best = nb; d != 0;) {
      d = g.dom.idom[d];
      if (d >= best || !hk[d])
        continue;
      IrBlock *db = f->blocks[d];
      IrInst *dt = &db->insts[db->ninsts - 1];
      if (dt->op != IR_CBR && dt->op != IR_BR)
        continue;
      int im = gvn_implies(&tk[d], &tk[i]);
      if (im < 0)
        continue;
      for (int e = 0; e < 2; e++) {
        IrBlock *sb = dt->target[e];
        if (sb->id == 0 || sb->npreds != 1 || !dominates(&g.dom, sb->id, i))
          continue;
        outcome = e == 0 ? im : !im;
        best = d;
        break;
      }
    }
    if (outcome >= 0) {
      make_jmp(o, t, t->target[outcome ? 0 : 1]);
      did = true;
    }
  }

  // 3. A pointer that has been dereferenced is not null at any point the
  // dereference dominates (the access would otherwise have been undefined
  // behaviour, as gcc's -fdelete-null-pointer-checks assumes), so a compare of
  // it with zero there is decided.
  if (opt_delete_null_checks) {
    typedef struct { int blk, k, next; } Dref;
    Dref *drs = malloc(sizeof(Dref) * (ninst + 1));
    int ndr = 0;
    int *dhead = malloc(sizeof(int) * (nv + 1));
    memset(dhead, 0xff, sizeof(int) * (nv + 1));
    for (int i = 0; i < nb; i++) {
      IrBlock *b = f->blocks[i];
      for (int k = 0; k < b->ninsts; k++) {
        IrInst *in = &b->insts[k];
        if ((in->op != IR_LOAD && in->op != IR_STORE) || in->is_volatile || irt_is_vec(in->type) ||
            in->addr.kind != IRA_VREG || in->addr.has_index ||
            in->addr.offset >= 4096 || in->addr.offset <= -4096)
          continue;
        int c = gvn_canon(&g, in->addr.vreg, i, k);
        if (c < 0 || f->blocks[g.defb[c]]->insts[g.defk[c]].op == IR_CONST)
          continue;
        drs[ndr] = (Dref){i, k, dhead[c]};
        dhead[c] = ndr++;
      }
    }
    if (ndr) {
      for (int i = 0; i < nb; i++) {
        IrBlock *b = f->blocks[i];
        for (int k = 0; k < b->ninsts; k++) {
          IrInst *in = &b->insts[k];
          int pvreg, res = nn_pattern(in, &pvreg);
          if (res < 0)
            continue;
          int c = gvn_canon(&g, pvreg, i, k);
          if (c < 0)
            continue;
          bool nn = false;
          for (int e = dhead[c]; e >= 0 && !nn; e = drs[e].next)
            nn = gvn_dominates(&g, drs[e].blk, drs[e].k, i, k);
          if (!nn)
            continue;
          nn_fold(o, in, res);
          did = true;
        }
      }
    }
    free(drs); free(dhead);
    if (nonnull_flow(o, rpo, nr))
      did = true;
  }

  free(tk); free(hk);
  free(buck); free(ents);
  free(rpo); free(stk); free(si); free(seen);
  dom_free(&g.dom); free(g.ndefs); free(g.defb); free(g.defk);
  return did;
}

static bool gvn_enabled(void) {
  static int on = -1;
  if (on < 0) {
    char *e = getenv("ANDOC_IR_GVN");
    on = !(e && *e == '0');
  }
  return on;
}

static void opt_rounds(IrFunc *f);

// ANDOC_IR_SROA=0 turns ir_sroa off.
static bool sroa_enabled(void) {
  static int on = -1;
  if (on < 0) {
    const char *e = getenv("ANDOC_IR_SROA");
    on = !(e && !strcmp(e, "0"));
  }
  return on;
}

// The induction-variable pass creates vregs between rounds: grow the per-vreg
// arrays of the optimizer state to match.
static void opt_resize(Opt *o) {
  int nv = o->f->nvregs;
  if (nv == o->nv)
    return;
  int old = o->nv;
  o->nv = nv;
  o->ext_epoch = realloc(o->ext_epoch, sizeof(int) * (nv + 1));
  o->ext_bits = realloc(o->ext_bits, sizeof(int) * (nv + 1));
  o->ext_signed = realloc(o->ext_signed, sizeof(bool) * (nv + 1));
  o->uses = realloc(o->uses, sizeof(int) * (nv + 1));
  o->dr = realloc(o->dr, sizeof(DefRec) * (nv + 1));
  o->wser = realloc(o->wser, sizeof(int) * (nv + 1));
  o->b01_epoch = realloc(o->b01_epoch, sizeof(int) * (nv + 1));
  o->b01_all = realloc(o->b01_all, nv + 1);
  memset(o->dr + old + 1, 0, sizeof(DefRec) * (nv - old));
  memset(o->wser + old + 1, 0, sizeof(int) * (nv - old));
  memset(o->b01_epoch + old + 1, 0, sizeof(int) * (nv - old));
  memset(o->ext_epoch + old + 1, 0, sizeof(int) * (nv - old));
  memset(o->ext_bits + old + 1, 0, sizeof(int) * (nv - old));
  memset(o->ext_signed + old + 1, 0, sizeof(bool) * (nv - old));
  memset(o->uses + old + 1, 0, sizeof(int) * (nv - old));
}

// A store of 1, 2 or 4 bytes takes the value as it was before an extension, or
// a mask, that only changes the bits above them.
static int narrow_stores(IrFunc *f) {
  int folds = 0;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 1; k < b->ninsts; k++) {
      IrInst *st = &b->insts[k];
      if (st->op != IR_STORE || st->a.kind != IRO_VREG || irt_is_fp(st->type) || st->mem_size >= irt_size(st->type))
        continue;
      int d = k - 1;
      while (d > 0 && k - d < 8 && !(b->insts[d].has_dst && b->insts[d].dst == st->a.vreg))
        d--;
      IrInst *in = &b->insts[d];
      uint64_t low = (1ULL << 8 * st->mem_size) - 1;
      if (!in->has_dst || in->dst != st->a.vreg || in->a.kind != IRO_VREG || in->a.vreg == in->dst ||
          !(((in->op == IR_SEXT || in->op == IR_ZEXT) && in->bits >= 8 * st->mem_size) ||
            (in->op == IR_AND && in->b.kind == IRO_IMM && ((uint64_t)in->b.imm & low) == low)) ||
          f->vregs[in->a.vreg].type != st->type)
        continue;
      bool same = true;
      for (int j = d + 1; j < k && same; j++)
        same = !b->insts[j].has_dst || b->insts[j].dst != in->a.vreg;
      if (!same)
        continue;
      st->a.vreg = in->a.vreg;
      folds++;
      k--;                     // there may be another one before
    }
  }
  return folds;
}

// The 32 bits of (x & c), c not negative, extended to 64: a zero extension, and for a
// c of 8 or 16 bits one of x itself. These are the indexes of tables.
static int mask_exts(IrFunc *f) {
  int folds = 0;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 1; k < b->ninsts; k++) {
      IrInst *e = &b->insts[k];
      if ((e->op != IR_SEXT && e->op != IR_ZEXT) || e->bits != 32 || e->type != IRT_I64 || e->a.kind != IRO_VREG)
        continue;
      int d = k - 1;
      while (d > 0 && k - d < 8 && !(b->insts[d].has_dst && b->insts[d].dst == e->a.vreg))
        d--;
      IrInst *in = &b->insts[d];
      if (!in->has_dst || in->dst != e->a.vreg || in->op != IR_AND || in->type != IRT_I32 ||
          in->a.kind != IRO_VREG || in->b.kind != IRO_IMM || (int32_t)in->b.imm < 0)
        continue;
      if (e->op == IR_SEXT) {
        e->op = IR_ZEXT;
        folds++;
      }
      bool same = in->a.vreg != in->dst && (in->b.imm == 0xFF || in->b.imm == 0xFFFF);
      for (int j = d + 1; j < k && same; j++)
        same = !b->insts[j].has_dst || b->insts[j].dst != in->a.vreg;
      if (same) {
        e->bits = in->b.imm == 0xFF ? 8 : 16;
        e->a.vreg = in->a.vreg;
        folds++;
      }
    }
  }
  return folds;
}

// --- Truncated and-with-constant (and_trunc_fold) ---------------------------
// Block-local records, as in DefRec: a record is trusted while the serials it
// stored still match (wser of each vreg; a definition takes a new serial) and
// it belongs to the current block (ep).
//   AndRec[t]:   t = and.i64 src, imm (src and t unchanged since, see ser_*)
//   TruncRec[u]: u = trunc.i32 t, made while t's AndRec was valid
typedef struct { int src; int64_t imm; int ser_src, ser_dst, ep; } AndRec;
typedef struct { int src; int ser_src, ser_dst, ep; } TruncRec;

// t = and.i64 x, c1; u = trunc.i32 t; v = and.i32 u, c2 becomes
//   w = trunc.i32 x; v = and.i32 w, c1 & c2   (in front of v, w a new vreg)
// The low 32 bits of x & c1 are low32(x) & low32(c1), so v's value is the
// same. x and t must be unchanged from t's definition to v (the serials), and
// u from its trunc to v. The old chain is left for DCE. Returns the number
// of folds; creates vregs, so the optimizer's arrays must be resized after.
static int and_trunc_fold(IrFunc *f) {
  int nv = f->nvregs;
  int *wser = calloc(nv + 1, sizeof(int));
  AndRec *ar = calloc(nv + 1, sizeof(AndRec));
  TruncRec *tr = calloc(nv + 1, sizeof(TruncRec));
  int tick = 0, ep = 0, folds = 0;
  for (int bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = f->blocks[bi];
    ep++;
    int n = b->ninsts;
    IrInst *ni = NULL;      // the new list, once there is a fold
    int m = 0;
    for (int k = 0; k < n; k++) {
      IrInst *in = &b->insts[k];
      IrInst pre;
      bool has_pre = false;
      if (in->op == IR_AND && in->type == IRT_I32 && in->has_dst && in->a.kind == IRO_VREG &&
          in->b.kind == IRO_IMM) {
        int u = in->a.vreg;
        TruncRec *t = &tr[u];
        if (t->ep == ep && wser[u] == t->ser_dst) {
          AndRec *a = &ar[t->src];
          if (a->ep == ep && wser[t->src] == t->ser_src && wser[t->src] == a->ser_dst &&
              wser[a->src] == a->ser_src) {
            int64_t mk = canon(IRT_I32, uwide(IRT_I32, a->imm) & uwide(IRT_I32, in->b.imm));
            int w = ir_new_vreg(f, IRT_I32, NULL);
            memset(&pre, 0, sizeof pre);
            pre.op = IR_TRUNC;
            pre.type = IRT_I32;
            pre.from_type = IRT_I64;
            pre.has_dst = true;
            pre.dst = w;
            pre.a = ir_vreg_op(f, a->src);
            pre.b = no_operand();
            has_pre = true;
            in->a = ir_vreg_op(f, w);
            in->b = ir_imm_op(mk, IRT_I32);
            folds++;
          }
        }
      }
      if (has_pre) {
        if (!ni) {
          ni = calloc(2 * n + 1, sizeof(IrInst));
          memcpy(ni, b->insts, sizeof(IrInst) * k);
          m = k;
        }
        ni[m++] = pre;
      }
      if (in->has_dst) {
        int d = in->dst;
        bool isand = in->op == IR_AND && in->type == IRT_I64 && in->a.kind == IRO_VREG &&
                     in->b.kind == IRO_IMM;
        bool istr = in->op == IR_TRUNC && in->type == IRT_I32 && in->a.kind == IRO_VREG;
        int sx = isand ? in->a.vreg : -1;
        int ser_sx = isand ? wser[sx] : 0;
        int tsrc = istr ? in->a.vreg : -1;
        bool trec = istr && ar[tsrc].ep == ep && wser[tsrc] == ar[tsrc].ser_dst &&
                    wser[ar[tsrc].src] == ar[tsrc].ser_src;
        int ser_t = istr ? wser[tsrc] : 0;
        wser[d] = ++tick;
        ar[d].ep = 0;
        tr[d].ep = 0;
        if (isand)
          ar[d] = (AndRec){.src = sx, .imm = in->b.imm, .ser_src = ser_sx, .ser_dst = wser[d], .ep = ep};
        if (trec) {
          tr[d] = (TruncRec){.src = tsrc, .ser_src = ser_t, .ser_dst = wser[d], .ep = ep};
        }
      }
      if (ni)
        ni[m++] = *in;
    }
    if (ni) {
      free(b->insts);
      b->insts = ni;
      b->ninsts = m;
      b->cap = 2 * n + 1;
    }
  }
  free(wser);
  free(ar);
  free(tr);
  return folds;
}

// [symbol + index] in a loop: neither target has such an address, so each
// access computes the symbol's address first. That goes into a vreg of its own,
// which can leave the loop (and is computed again at its use when no register is
// free, as before).
static void symbol_bases(IrFunc *f) {
  enum { MAX_SYM = 8 };
  bool any = false;
  ir_compute_cfg(f);           // the loops
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    Obj *sym[MAX_SYM];
    int base[MAX_SYM], n = 0;
    for (int k = 0; k < b->ninsts && b->loop_depth > 0; k++) {
      IrInst *in = &b->insts[k];
      if ((in->op != IR_LOAD && in->op != IR_STORE) || in->addr.kind != IRA_SYM || !in->addr.has_index)
        continue;
      int j = 0;
      while (j < n && sym[j] != in->addr.sym)
        j++;
      if (j == n) {
        if (n == MAX_SYM)
          break;
        IrInst a = {.op = IR_ADDR, .type = IRT_I64, .has_dst = true, .tok = in->tok,
                    .addr = {.kind = IRA_SYM, .sym = in->addr.sym}};
        a.dst = base[n] = ir_new_vreg(f, IRT_I64, NULL);
        sym[n++] = in->addr.sym;
        insert_after(b, k - 1, a);
        in = &b->insts[++k];
      }
      in->addr.kind = IRA_VREG;
      in->addr.vreg = base[j];
      in->addr.sym = NULL;
      any = true;
    }
  }
  while (any && licm_step(f))
    ;
}

void ir_optimize(IrFunc *f, int level) {
  if (level < 1 || f->nblocks == 0)
    return;
  ir_opt_level = level;
  if (lower_const_div)
    lower_const_divs(f);
  // Outer-loop vectorization needs the address arithmetic as written
  // (base + sext(i*n + j)*8, ...), before IV strength reduction turns it into
  // pointer and offset IVs with run-time steps. So a function with a loop
  // nest is first optimized without IV steps, offered to the outer-loop
  // vectorizer, and then optimized again with them.
  if (level >= 2 && has_loop_nest(f)) {
    iv_allowed = false;
    opt_rounds(f);
    iv_allowed = true;
    ir_vectorize_outer(f, level);
  }
  opt_rounds(f);
  // Propagation can turn more divisors into constants (e.g. an inlined
  // helper's parameter); lower those too and tidy up once more.
  if (lower_const_div && lower_const_divs(f) > 0)
    opt_rounds(f);
  // Last: the loop shape the emitters see (one conditional branch per
  // iteration). Nothing after this relies on the natural loops.
  // Now the first block of a loop's body is its header, and more loads are sure
  // to be executed: another round for what can leave the loop.
  if (loop_rotate(f) && level >= 2) {
    bool did = false;
    while (licm_step(f))
      did = true;
    (void)did;
    opt_rounds(f);
  }
  // Loop vectorizer (ir_vec.c): after rotation, so each innermost loop is one
  // block. ANDOC_IR_VEC=0 turns it off.
  if (level >= 2)
    ir_vectorize(f, level);
  if (level >= 2 && load_pre(f))
    opt_rounds(f);
  if (level >= 2)
    ir_vec_loops(f);
  if (level >= 2)
    ir_carry_loads(f);
  if (level >= 2)
    ir_fuse(f);
  if (level >= 2)
    symbol_bases(f);
}

void ir_optimize_early(IrFunc *f, int level) {
  if (level < 1 || f->nblocks == 0)
    return;
  ir_opt_level = level;
  iv_allowed = false;
  opt_rounds(f);
  iv_allowed = true;
}

static void opt_rounds(IrFunc *f) {
  Opt *o = calloc(1, sizeof(Opt));
  o->f = f;
  o->nv = f->nvregs;
  o->ext_epoch = calloc(o->nv + 1, sizeof(int));
  o->ext_bits = calloc(o->nv + 1, sizeof(int));
  o->ext_signed = calloc(o->nv + 1, sizeof(bool));
  o->uses = calloc(o->nv + 1, sizeof(int));
  o->dr = calloc(o->nv + 1, sizeof(DefRec));
  o->wser = calloc(o->nv + 1, sizeof(int));
  o->b01_epoch = calloc(o->nv + 1, sizeof(int));
  o->b01_all = calloc(o->nv + 1, 1);
  // A round with IV steps (at most IV_ROUNDS_MAX of them) buys one more, because
  // they leave copies and dead chains for the next round to fold.
  int ivrounds = 0, srounds = 0;
  for (int round = 0; round < OPT_MAX_ROUNDS + ivrounds + srounds; round++) {
    o->changes = 0;
    opt_resize(o);
    ir_drop_unreachable(f);     // also computes predecessors
    o->changes += and_trunc_fold(f) + narrow_stores(f) + mask_exts(f);
    opt_resize(o);
    count_uses(o);
    forward_defs(o);
    collect_facts(o);
    o->w = (o->nfacts + 63) / 64;
    if (o->w == 0)
      o->w = 1;
    o->cur = realloc(o->cur, sizeof(uint64_t) * o->w);
    compute_avail(o);
    find_b01(o);
    for (int i = 0; i < f->nblocks; i++)
      walk_block(o, f->blocks[i], i);
    if (ir_opt_level >= 2 && jthread_enabled())
      jump_thread(o);
    free(o->in);
    free(o->out);
    free(o->dst_start);
    free(o->src_start);
    simplify_cfg(o);
    dce(o);
    if (ir_opt_level >= 2 && gvn_enabled())
      gvn_run(o);
    while (licm_step(f))
      o->changes++;
    if (ir_opt_level >= 2 && mem_fwd_enabled() && mem_opt(f) + dead_stores(f) > 0)
      o->changes++;
    if (sroa_enabled() && srounds < SROA_ROUNDS_MAX && ir_sroa(f)) {
      o->changes++;
      srounds++;
      opt_resize(o);
      ir_drop_unreachable(f);
      dce(o);
      continue;
    }
    if (ir_opt_level >= 2 && iv_allowed && ivrounds < IV_ROUNDS_MAX) {
      for (int i = 0; i < f->nblocks; i++)
        f->blocks[i]->iv_done = false;
      bool did = false;
      for (int nb = 0; nb != f->nblocks;) {   // again after a new preheader
        nb = f->nblocks;
        did |= iv_step(f);
      }
      if (did) {
        o->changes++;
        ivrounds++;
      }
    }
    if (o->changes == 0)
      break;
  }
  free(o->ext_epoch);
  free(o->ext_bits);
  free(o->ext_signed);
  free(o->uses);
  free(o->dr);
  free(o->wser);
  free(o->b01_epoch);
  free(o->b01_all);
  free(o->facts);
  free(o->gen);
  free(o->base);
  free(o->dst_list);
  free(o->src_list);
  free(o->cur);
  free(o->walk_keep);
  free(o->walk_has);
  free(o->walk_pre);
  free(o);
  ir_compute_cfg(f);
}
