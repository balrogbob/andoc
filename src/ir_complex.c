// ir_complex.c - complex arguments and results as the ABI passes them (ir.h).
//
// Up to here the two parts of a complex argument or result are two values,
// so that inlining and the optimizer see plain floating-point code. The ABIs
// pass them as they pass a structure of two members:
//
//                 x86_64 SysV              Windows x64             AArch64
//   float         one xmm: both parts in   an integer of 8 bytes   two s registers
//                 the low 64 bits
//   double        two xmm registers        by reference            two d registers
//
// and in memory when the registers have run out. Each argument, parameter and
// result gets one of these forms; the emitters know the rest already.
#include "ir.h"

typedef enum {
  CX_TWO,     // two floating values
  CX_PACK,    // one F64 value that holds two floats
  CX_INT,     // the same bits as an I64 value
  CX_AGG,     // a structure in memory
} Form;

static bool seen;              // the module has a complex argument or result
static Type *cx_type[2];       // the structures of two floats and two doubles

void ir_complex_seen(IrType t, Type *ty) {
  seen = true;
  cx_type[t == IRT_F64] = ty;
}

// What the arguments before the current one have used.
typedef struct {
  int fp;       // floating argument registers
  bool agg;     // there was an aggregate, which may have used some, too
} Used;

// The form of a complex argument whose parts have type t.
static Form arg_form(Used *u, IrType t) {
  if (target.arch == ARCH_ARM64) {
    if (!u->agg && u->fp + 2 <= 8) {
      u->fp += 2;
      return CX_TWO;
    }
    // On the stack; the registers that are left stay unused. Two doubles
    // there are as good as a structure, two floats are not: each takes 8 bytes.
    bool full = u->fp >= 8;
    u->fp = 8;
    return full && !u->agg && t == IRT_F64 ? CX_TWO : CX_AGG;
  }
  if (target.ms_abi)
    return t == IRT_F32 ? CX_INT : CX_AGG;
  if (t == IRT_F32) {
    u->fp++;
    return CX_PACK;
  }
  if (u->agg || u->fp == 7)   // one register is not enough: it stays free
    return CX_AGG;
  u->fp += 2;
  return CX_TWO;
}

static Form ret_form(IrType t) {
  if (target.arch == ARCH_ARM64)
    return CX_TWO;
  if (target.ms_abi)
    return t == IRT_F32 ? CX_INT : CX_AGG;
  return t == IRT_F32 ? CX_PACK : CX_TWO;
}

// An ordinary argument.
static void use_arg(Used *u, IrType t, bool aggr) {
  if (aggr)
    u->agg = true;
  else if (irt_is_fp(t))
    u->fp++;
}

//
// Instructions
//

static IrBlock *out;           // the block being rebuilt

static IrInst *def(IrFunc *f, IrOp op, IrType t, int dst) {
  IrInst *in = ir_append(out, op);
  in->type = t;
  in->has_dst = true;
  in->dst = dst >= 0 ? dst : ir_new_vreg(f, t, NULL);
  return in;
}

static int pack(IrFunc *f, IrOperand re, IrOperand im, Form form) {
  IrInst *p = def(f, IR_FPAIR, IRT_F64, -1);
  p->a = re;
  p->b = im;
  int v = p->dst;
  if (form == CX_INT) {
    IrInst *c = def(f, IR_BITCAST, IRT_I64, -1);
    c->from_type = IRT_F64;
    c->a = ir_vreg_op(f, v);
    v = c->dst;
  }
  return v;
}

// dst[0], dst[1] = the parts of the packed value v; a part < 0 is not wanted.
static void unpack(IrFunc *f, int v, const int *dst, Form form) {
  if (form == CX_INT) {
    IrInst *c = def(f, IR_BITCAST, IRT_F64, -1);
    c->from_type = IRT_I64;
    c->a = ir_vreg_op(f, v);
    v = c->dst;
  }
  for (int k = 0; k < 2; k++)
    if (dst[k] >= 0) {
      IrInst *p = def(f, IR_FPART, IRT_F32, dst[k]);
      p->a = ir_vreg_op(f, v);
      p->imm = k;
    }
}

static int new_slot(IrFunc *f, IrType t) {
  return ir_new_slot(f, 2 * irt_size(t), 8, NULL);
}

static IrAddr part_addr(int slot, IrType t, int k) {
  return (IrAddr){.kind = IRA_SLOT, .slot = slot, .offset = k * irt_size(t)};
}

static int slot_addr(IrFunc *f, int slot) {
  IrInst *a = def(f, IR_ADDR, IRT_I64, -1);
  a->addr = (IrAddr){.kind = IRA_SLOT, .slot = slot};
  return a->dst;
}

// The address of slot, after storing the parts there.
static int store_parts(IrFunc *f, int slot, IrOperand re, IrOperand im) {
  IrType t = re.type;
  for (int k = 0; k < 2; k++) {
    IrInst *s = ir_append(out, IR_STORE);
    s->type = t;
    s->a = k ? im : re;
    s->addr = part_addr(slot, t, k);
    s->mem_size = irt_size(t);
  }
  return slot_addr(f, slot);
}

static void load_parts(IrFunc *f, int slot, IrType t, const int *dst) {
  for (int k = 0; k < 2; k++)
    if (dst[k] >= 0) {
      IrInst *l = def(f, IR_LOAD, t, dst[k]);
      l->addr = part_addr(slot, t, k);
      l->mem_size = irt_size(t);
    }
}

//
// Parameters, calls and returns
//

// Rewrites the IR_PARAMs, which head insts, into out. Returns their number.
static int lower_params(IrFunc *f, IrInst *insts, int n) {
  int np = 0;
  while (np < n && insts[np].op == IR_PARAM)
    np++;
  if (!f->param_cx)
    return 0;

  int old = f->nparams, m = 0;
  IrInst **by_index = calloc(old, sizeof(IrInst *));
  for (int i = 0; i < np; i++)
    by_index[insts[i].imm] = &insts[i];
  IrType *types = calloc(old, sizeof(IrType));
  Type **aggr = calloc(old, sizeof(Type *));
  struct Late { Form form; IrType t; int from; int dst[2]; } *late = calloc(old, sizeof(*late));
  int nlate = 0;

  Used u = {0};
  for (int i = 0; i < old; i++) {
    IrInst *p = by_index[i];
    IrType t = f->param_types[i];
    Type *a = f->param_aggr ? f->param_aggr[i] : NULL;
    if (!f->param_cx[i]) {
      use_arg(&u, t, a);
      types[m] = t;
      aggr[m] = a;
      if (p) {
        IrInst *q = ir_append(out, IR_PARAM);
        *q = *p;
        q->imm = m;
      }
      m++;
      continue;
    }
    IrInst *p2 = by_index[++i];
    Form form = arg_form(&u, t);
    if (form == CX_TWO) {
      for (int k = 0; k < 2; k++) {
        types[m] = t;
        IrInst *q = k ? p2 : p;
        if (q)
          def(f, IR_PARAM, t, q->dst)->imm = m;
        m++;
      }
      continue;
    }
    struct Late l = {form, t, 0, {p ? p->dst : -1, p2 ? p2->dst : -1}};
    if (form == CX_AGG) {
      types[m] = IRT_I64;
      aggr[m] = cx_type[t == IRT_F64];
      l.from = new_slot(f, t);
      IrInst *q = ir_append(out, IR_PARAM);
      q->type = IRT_I64;
      q->aggr = aggr[m];
      q->addr = (IrAddr){.kind = IRA_SLOT, .slot = l.from};
      q->imm = m;
      late[nlate++] = l;
    } else {
      types[m] = form == CX_INT ? IRT_I64 : IRT_F64;
      if (p || p2) {
        IrInst *q = def(f, IR_PARAM, types[m], -1);
        q->imm = m;
        l.from = q->dst;
        late[nlate++] = l;
      }
    }
    m++;
  }
  for (int i = 0; i < nlate; i++)
    if (late[i].form == CX_AGG)
      load_parts(f, late[i].from, late[i].t, late[i].dst);
    else
      unpack(f, late[i].from, late[i].dst, late[i].form);

  f->nparams = m;
  f->param_types = types;
  f->param_aggr = NULL;
  for (int i = 0; i < m; i++)
    if (aggr[i])
      f->param_aggr = aggr;
  f->param_cx = NULL;
  free(by_index);
  free(late);
  return np;
}

// Slots for arguments and results in memory, one per position, shared by all
// calls of the function.
static int *arg_slot;
static int cap_slot;

static int position_slot(IrFunc *f, int i) {
  if (i >= cap_slot) {
    arg_slot = realloc(arg_slot, sizeof(int) * (i + 8));
    for (; cap_slot < i + 8; cap_slot++)
      arg_slot[cap_slot] = -1;
  }
  if (arg_slot[i] < 0)
    arg_slot[i] = new_slot(f, IRT_F64);
  return arg_slot[i];
}

// The call at insts[k]. Returns the number of instructions it took.
static int lower_call(IrFunc *f, IrInst *insts, int k, int n) {
  IrInst call = insts[k];
  bool any = false;
  for (int j = 0; j < call.nargs; j++)
    any |= call.args[j].cx;
  if (any) {
    IrOperand *args = calloc(call.nargs, sizeof(IrOperand));
    int m = 0, nfixed = call.nfixed;
    Used u = {0};
    for (int j = 0; j < call.nargs; j++) {
      IrOperand *o = &call.args[j];
      if (!o->cx) {
        use_arg(&u, o->type, o->aggr);
        args[m++] = *o;
        continue;
      }
      IrOperand re = o[0], im = o[1];
      re.cx = im.cx = false;
      Form form = arg_form(&u, re.type);
      if (form == CX_TWO) {
        args[m++] = re;
        args[m++] = im;
      } else {
        if (j < call.nfixed)
          nfixed--;
        if (form == CX_AGG) {
          args[m] = ir_vreg_op(f, store_parts(f, position_slot(f, m + 1), re, im));
          args[m++].aggr = cx_type[re.type == IRT_F64];
        } else {
          args[m++] = ir_vreg_op(f, pack(f, re, im, form));
        }
      }
      j++;
    }
    call.args = args;
    call.nargs = m;
    call.nfixed = nfixed;
  }

  if (k + 1 >= n || insts[k + 1].op != IR_RES2 || ret_form(call.type) == CX_TWO) {
    *ir_append(out, IR_CALL) = call;
    return 1;
  }
  Form form = ret_form(call.type);
  IrType t = call.type;
  int dst[2] = {call.dst, insts[k + 1].dst};
  if (form == CX_AGG) {
    int slot = position_slot(f, 0);
    call.type = IRT_I64;
    call.has_dst = false;
    call.dst = -1;
    call.aggr = cx_type[t == IRT_F64];
    call.b = ir_vreg_op(f, slot_addr(f, slot));
    *ir_append(out, IR_CALL) = call;
    load_parts(f, slot, t, dst);
  } else {
    call.type = form == CX_INT ? IRT_I64 : IRT_F64;
    call.dst = ir_new_vreg(f, call.type, NULL);
    *ir_append(out, IR_CALL) = call;
    unpack(f, call.dst, dst, form);
  }
  return 2;
}

static void lower_ret(IrFunc *f, IrInst ret, Form form) {
  if (form == CX_AGG) {
    ret.a = ir_vreg_op(f, store_parts(f, position_slot(f, 0), ret.a, ret.b));
    ret.aggr = cx_type[ret.type == IRT_F64];
    ret.type = IRT_I64;
  } else {
    ret.a = ir_vreg_op(f, pack(f, ret.a, ret.b, form));
    ret.type = form == CX_INT ? IRT_I64 : IRT_F64;
  }
  ret.b = (IrOperand){0};
  *ir_append(out, IR_RET) = ret;
}

static bool uses_complex(IrFunc *f) {
  if (f->ret_cx || f->param_cx)
    return true;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op == IR_RES2)
        return true;
      if (in->op == IR_CALL)
        for (int j = 0; j < in->nargs; j++)
          if (in->args[j].cx)
            return true;
    }
  }
  return false;
}

// What takes the result of a call with a landing pad apart goes to the next
// block (see "Exceptions" in ir.h).
static void move_after_call(IrFunc *f) {
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    int k = 0;
    while (k < b->ninsts && !(b->insts[k].op == IR_CALL && b->insts[k].target[1]))
      k++;
    if (k + 1 < b->ninsts && b->insts[k + 1].op == IR_RES2)
      k++;
    int n = b->ninsts - k - 2;
    if (n <= 0)
      continue;
    IrInst *t = &b->insts[b->ninsts - 1];
    if (t->op == IR_JMP) {
      IrBlock *next = t->target[0];
      IrInst *insts = malloc(sizeof(IrInst) * (n + next->ninsts));
      memcpy(insts, t - n, sizeof(IrInst) * n);
      memcpy(insts + n, next->insts, sizeof(IrInst) * next->ninsts);
      free(next->insts);
      next->insts = insts;
      next->ninsts = next->cap = n + next->ninsts;
    }
    b->insts[k + 1] = *t;
    b->ninsts = k + 2;
  }
}

void ir_lower_complex_abi(IrFunc *f) {
  if (!seen || !uses_complex(f))
    return;
  cap_slot = 0;
  Form ret = f->ret_cx ? ret_form(f->ret_type) : CX_TWO;
  for (int i = 0; i < f->nblocks; i++) {
    IrBlock *b = f->blocks[i];
    IrInst *insts = b->insts;
    int n = b->ninsts;
    b->insts = NULL;
    b->ninsts = b->cap = 0;
    out = b;
    int k = i == 0 ? lower_params(f, insts, n) : 0;
    while (k < n) {
      if (insts[k].op == IR_CALL) {
        k += lower_call(f, insts, k, n);
        continue;
      }
      if (insts[k].op == IR_RET && ret != CX_TWO)
        lower_ret(f, insts[k], ret);
      else
        *ir_append(b, insts[k].op) = insts[k];
      k++;
    }
    free(insts);
  }
  move_after_call(f);
  if (ret == CX_AGG) {
    f->ret_aggr = cx_type[f->ret_type == IRT_F64];
    f->has_ret = false;
    f->ret_type = IRT_I64;
  } else if (ret != CX_TWO) {
    f->ret_type = ret == CX_INT ? IRT_I64 : IRT_F64;
  }
  if (ret != CX_TWO)
    f->ret_cx = false;
}
