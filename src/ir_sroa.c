// ir_sroa.c - scalar replacement of small aggregates (see ir.h).
//
// A frame slot whose address does not get away is split into pieces, the byte
// ranges that the function's loads and stores access, and each piece becomes a
// vreg. IR_COPY and IR_ZERO on the slot become moves, loads, stores and
// constants of the pieces.
//
// What may be done with the address of such a slot (a vreg with one
// definition, an IR_ADDR of the slot):
//  - load, store, copy and zero, all inside the slot;
//  - pass or return the slot's contents by value: a copy of the slot is made
//    for that, which is marked IrSlot.whole and not split;
//  - compare it for equality with something else, which it is then not.
// The slot of an aggregate parameter is replaced by a copy, too.
//
// Two ranges that overlap without being equal are one piece that stays in
// memory ("mem"). The pieces of two slots with a copy between them are made to
// agree in the copied range. Bytes of a slot that are copied to memory without
// being accessed otherwise become pieces of up to 8 bytes, unless nothing has
// written them.
//
// The vregs have as many definitions as the slot had stores. A constant is
// assigned to each at the entry, for paths on which the slot is read before it
// is written; dead code elimination removes nearly all of these.
#include "ir.h"

#define SLOT_MAX 128      // larger slots are not split
#define PIECES_MAX 16     // nor are those with more pieces
#define COPY_CHUNKS_MAX 8 // pieces of bytes that are only copied

typedef struct {
  int off, size;    // size 0: replaced by a larger piece
  bool mem;         // stays in memory
  int fp, in;       // number of accesses as floating point and as integer
  IrType t;
  int vreg;
} Piece;

typedef struct {
  bool cand;
  bool copied;      // something copies it to memory
  Piece *p;
  int np, live, chunks;
  uint8_t own[SLOT_MAX];    // piece number + 1 of each byte
  bool wr[SLOT_MAX];        // written by a copy or IR_ZERO
} SlotInfo;

// A copy of n bytes; slot -1: from or to other memory.
typedef struct { int dslot, doff, sslot, soff, n; } CopyOp;

typedef struct { int slot; int64_t off; } SlotAddr;

typedef struct {
  IrFunc *f;
  SlotInfo *s;
  SlotAddr *ad;     // per vreg: the slot address it holds (slot -1: none)
  CopyOp *ops;
  int nops, cap_ops;
  IrInst *out;      // the block being rewritten
  int n, cap;
} Sroa;

static void escape(Sroa *r, IrOperand *op) {
  if (op->kind == IRO_VREG && r->ad[op->vreg].slot >= 0)
    r->s[r->ad[op->vreg].slot].cand = false;
}

// The slot that op points into, with n bytes there, or -1.
static int slot_of(Sroa *r, IrOperand *op, int64_t n, int *off) {
  if (op->kind != IRO_VREG || r->ad[op->vreg].slot < 0)
    return -1;
  SlotAddr a = r->ad[op->vreg];
  if (!r->s[a.slot].cand)
    return -1;
  if (a.off < 0 || a.off + n > r->f->slots[a.slot].size) {
    r->s[a.slot].cand = false;
    return -1;
  }
  *off = (int)a.off;
  return a.slot;
}

static void add_op(Sroa *r, CopyOp c) {
  if (c.dslot < 0 && c.sslot < 0)
    return;
  if (r->nops == r->cap_ops) {
    r->cap_ops = r->cap_ops ? 2 * r->cap_ops : 16;
    r->ops = realloc(r->ops, sizeof(CopyOp) * r->cap_ops);
  }
  r->ops[r->nops++] = c;
}

// Makes [off, off + size) a piece of s, or part of one that stays in memory.
// Returns the piece's number if something changed, and -1 otherwise.
static int add_piece(SlotInfo *s, int off, int size, bool mem) {
  int first = s->own[off];
  bool same = true, none = true;
  for (int i = off; i < off + size; i++) {
    same &= s->own[i] == first;
    none &= !s->own[i];
  }
  if (first && same) {
    Piece *p = &s->p[first - 1];
    if (p->mem || (p->off == off && p->size == size && !mem))
      return -1;
  }
  int lo = off, hi = off + size;
  if (!none) {
    mem = true;
    for (int i = off; i < off + size; i++)
      if (s->own[i]) {
        Piece *p = &s->p[s->own[i] - 1];
        if (p->size) {
          lo = MIN(lo, p->off);
          hi = MAX(hi, p->off + p->size);
          p->size = 0;
          s->live--;
        }
      }
  }
  if (s->np == 255) {
    s->cand = false;
    return -1;
  }
  s->p = realloc(s->p, sizeof(Piece) * (s->np + 1));
  s->p[s->np] = (Piece){.off = lo, .size = hi - lo, .mem = mem, .vreg = -1};
  s->np++;
  s->live++;
  memset(s->own + lo, s->np, hi - lo);
  return s->np - 1;
}

static void access_piece(Sroa *r, IrInst *in) {
  SlotInfo *s = &r->s[in->addr.slot];
  if (!s->cand)
    return;
  int64_t off = in->addr.offset;
  if (in->is_volatile || in->addr.has_index || off < 0 ||
      off + in->mem_size > r->f->slots[in->addr.slot].size) {
    s->cand = false;
    return;
  }
  add_piece(s, (int)off, in->mem_size, false);
  if (!s->cand)
    return;
  Piece *p = &s->p[s->own[off] - 1];
  if (irt_is_fp(in->type))
    p->fp++;
  else
    p->in++;
}

static void collect(Sroa *r) {
  IrFunc *f = r->f;
  for (int bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = f->blocks[bi];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR || in->op == IR_VLOAD ||
          in->op == IR_VSTORE) {
        if (in->addr.kind == IRA_VREG && r->ad[in->addr.vreg].slot >= 0)
          r->s[r->ad[in->addr.vreg].slot].cand = false;   // the next round has it as a slot address
        if (in->addr.has_index && r->ad[in->addr.index].slot >= 0)
          r->s[r->ad[in->addr.index].slot].cand = false;
        if (in->addr.kind == IRA_SLOT) {
          if (in->op == IR_LOAD || in->op == IR_STORE)
            access_piece(r, in);
          else if (in->op != IR_ADDR || in->addr.has_index || r->ad[in->dst].slot < 0)
            r->s[in->addr.slot].cand = false;
        }
        if (in->op != IR_ADDR)
          escape(r, &in->a);
        continue;
      }
      switch (in->op) {
      case IR_COPY: {
        CopyOp c = {-1, 0, -1, 0, (int)in->imm};
        if (in->imm <= 0 || in->imm > SLOT_MAX || in->is_volatile) {
          escape(r, &in->a);
          escape(r, &in->b);
          break;
        }
        c.dslot = slot_of(r, &in->a, in->imm, &c.doff);
        c.sslot = slot_of(r, &in->b, in->imm, &c.soff);
        add_op(r, c);
        break;
      }
      case IR_ZERO: {
        int off, s;
        if (in->imm <= 0 || in->imm > SLOT_MAX || in->is_volatile)
          escape(r, &in->a);
        else if ((s = slot_of(r, &in->a, in->imm, &off)) >= 0)
          add_op(r, (CopyOp){s, off, -1, 0, (int)in->imm});
        break;
      }
      case IR_PARAM:
        if (in->aggr) {
          if (in->addr.offset || in->aggr->size > r->f->slots[in->addr.slot].size)
            r->s[in->addr.slot].cand = false;
          else if (r->s[in->addr.slot].cand)
            add_op(r, (CopyOp){in->addr.slot, 0, -1, 0, in->aggr->size});
        }
        break;
      case IR_CALL:
      case IR_RET:
        for (int i = in->op == IR_RET ? -1 : 0; i < in->nargs; i++) {
          IrOperand *a = i < 0 ? &in->a : &in->args[i];
          Type *t = i < 0 ? in->aggr : a->aggr;
          int off, s;
          if (!t || t->size > SLOT_MAX)
            escape(r, a);
          else if ((s = slot_of(r, a, t->size, &off)) >= 0)
            add_op(r, (CopyOp){-1, 0, s, off, t->size});
        }
        if (in->op == IR_CALL) {
          escape(r, &in->a);
          escape(r, &in->b);
        }
        break;
      case IR_CMP:
      case IR_CBR:
        if (in->cond == IRC_EQ || in->cond == IRC_NE)
          if (in->a.kind != IRO_VREG || in->b.kind != IRO_VREG || r->ad[in->a.vreg].slot < 0 ||
              r->ad[in->b.vreg].slot < 0)
            break;
        // fall through
      default: {
        int *uses[64], n = ir_inst_uses(in, uses, 64);
        if (n > 64)
          for (int i = 0; i < in->nargs; i++)
            escape(r, &in->args[i]);
        for (int i = 0; i < n && i < 64; i++)
          if (r->ad[*uses[i]].slot >= 0)
            r->s[r->ad[*uses[i]].slot].cand = false;
      }
      }
    }
  }
}

// Gives d the pieces of s in the copied range, [so, so + n) of s.
static bool copy_pieces(SlotInfo *d, int doff, SlotInfo *s, int so, int n) {
  bool changed = false;
  for (int i = so; i < so + n && d->cand;) {
    if (!s->own[i]) {
      i++;
      continue;
    }
    Piece p = s->p[s->own[i] - 1];
    int lo = MAX(p.off, so), hi = MIN(p.off + p.size, so + n);
    int k = add_piece(d, doff + lo - so, hi - lo, p.mem);
    if (k >= 0) {
      changed = true;
      if (!d->p[k].mem) {
        d->p[k].fp = p.fp;
        d->p[k].in = p.in;
      }
    }
    i = hi;
  }
  return changed;
}

// A piece that is only partly in [off, off + n) stays in memory.
static bool keep_partial(SlotInfo *s, int off, int n) {
  bool changed = false;
  for (int end = 0; end < 2; end++) {
    int i = end ? off + n - 1 : off;
    Piece *p = s->own[i] ? &s->p[s->own[i] - 1] : NULL;
    if (p && !p->mem && (p->off < off || p->off + p->size > off + n))
      p->mem = changed = true;
  }
  return changed;
}

// Pieces for the bytes of [off, off + n) that have none but may matter.
static bool fill_gaps(SlotInfo *s, int off, int n) {
  bool changed = false;
  for (int i = off; i < off + n;) {
    if (s->own[i] || !s->wr[i]) {
      i++;
      continue;
    }
    int size = 8;
    for (bool ok = false; !ok && size > 1;) {
      ok = i % size == 0 && i + size <= off + n;
      for (int k = i; ok && k < i + size; k++)
        ok = !s->own[k] && s->wr[k];
      if (!ok)
        size /= 2;
    }
    add_piece(s, i, size, false);
    s->chunks++;
    changed = true;
    i += size;
  }
  if (s->chunks > COPY_CHUNKS_MAX)
    s->cand = false;
  return changed;
}

// Makes the pieces agree. False if there is nothing to do.
static bool partition(Sroa *r) {
  bool changed = true;
  for (int it = 0; changed; it++) {
    if (it == 64)
      return false;
    changed = false;
    for (int i = 0; i < r->nops; i++) {
      CopyOp *c = &r->ops[i];
      SlotInfo *d = c->dslot < 0 ? NULL : &r->s[c->dslot], *s = c->sslot < 0 ? NULL : &r->s[c->sslot];
      if (d && !d->cand)
        d = NULL;
      if (s && !s->cand)
        s = NULL;
      if (d)
        for (int k = 0; k < c->n; k++)
          if (!d->wr[c->doff + k]) {
            d->wr[c->doff + k] = true;
            changed = true;
          }
      if (d)
        changed |= keep_partial(d, c->doff, c->n);
      if (s)
        changed |= keep_partial(s, c->soff, c->n);
      if (d && s) {
        changed |= copy_pieces(d, c->doff, s, c->soff, c->n);
        if (d->cand && s->cand)
          changed |= copy_pieces(s, c->soff, d, c->doff, c->n);
      } else if (s) {
        changed |= fill_gaps(s, c->soff, c->n);
      }
      if ((d && (!d->cand || d->live > PIECES_MAX)) || (s && (!s->cand || s->live > PIECES_MAX))) {
        if (d && d->live > PIECES_MAX)
          d->cand = false;
        if (s && s->live > PIECES_MAX)
          s->cand = false;
        changed = true;
      }
    }
  }
  bool any = false;
  for (int i = 0; i < r->f->nslots; i++) {
    SlotInfo *s = &r->s[i];
    if (!s->cand)
      continue;
    // A slot with nothing for a register is left alone: its copies stay as
    // they are. The others then see it as memory, whose pieces are the same.
    bool good = false, piece = false;
    for (int k = 0; k < s->np; k++)
      if (s->p[k].size) {
        piece = true;
        good |= !s->p[k].mem;
      }
    if (s->live > PIECES_MAX || (piece && !good))
      s->cand = false;
    any |= s->cand;
  }
  return any;
}

// --- Rewriting ---

static IrInst *put(Sroa *r, IrOp op, IrType t) {
  if (r->n == r->cap) {
    r->cap = r->cap ? 2 * r->cap : 64;
    r->out = realloc(r->out, sizeof(IrInst) * r->cap);
  }
  IrInst *in = &r->out[r->n++];
  memset(in, 0, sizeof(*in));
  in->op = op;
  in->type = t;
  in->dst = -1;
  return in;
}

static IrInst *put_def(Sroa *r, IrOp op, IrType t, int dst) {
  IrInst *in = put(r, op, t);
  in->has_dst = true;
  in->dst = dst;
  return in;
}

static void put_unary(Sroa *r, IrOp op, IrType t, IrType from, int bits, int dst, int src) {
  IrInst *in = put_def(r, op, t, dst);
  in->from_type = from;
  in->bits = (uint8_t)bits;
  in->a = ir_vreg_op(r->f, src);
}

// dst = src, of the same size.
static void put_mov(Sroa *r, int dst, int src) {
  IrType d = r->f->vregs[dst].type, s = r->f->vregs[src].type;
  put_unary(r, d == s ? IR_MOV : IR_BITCAST, d, s, 0, dst, src);
}

static IrAddr slot_addr(int slot, int64_t off) {
  return (IrAddr){.kind = IRA_SLOT, .slot = slot, .offset = off};
}

static IrAddr at(IrAddr a, int64_t off) {
  a.offset += off;
  return a;
}

static int put_addr(Sroa *r, IrAddr a) {
  int v = ir_new_vreg(r->f, IRT_I64, NULL);
  put_def(r, IR_ADDR, IRT_I64, v)->addr = a;
  return v;
}

static void load_piece(Sroa *r, Piece *p, IrAddr a) {
  IrInst *in = put_def(r, IR_LOAD, p->t, p->vreg);
  in->addr = a;
  in->mem_size = (uint8_t)p->size;
}

static void store_piece(Sroa *r, IrAddr a, Piece *p) {
  IrInst *in = put(r, IR_STORE, p->t);
  in->addr = a;
  in->mem_size = (uint8_t)p->size;
  in->a = ir_vreg_op(r->f, p->vreg);
}

static void put_copy(Sroa *r, IrAddr d, IrAddr s, int n) {
  int dv = put_addr(r, d), sv = put_addr(r, s);
  IrInst *in = put(r, IR_COPY, IRT_I64);
  in->a = ir_vreg_op(r->f, dv);
  in->b = ir_vreg_op(r->f, sv);
  in->imm = n;
}

static void put_zero(Sroa *r, Piece *p) {
  IrInst *in = put_def(r, IR_CONST, p->t, p->vreg);
  if (irt_is_vec(p->t))
    ir_vec_zero(in);
}

// Copies n bytes from s (a slot that is split, at soff; or the address sa if s
// is NULL) to d (likewise).
static void put_transfer(Sroa *r, int dslot, int doff, IrAddr da, int sslot, int soff, IrAddr sa, int n) {
  SlotInfo *d = dslot < 0 ? NULL : &r->s[dslot], *s = sslot < 0 ? NULL : &r->s[sslot];
  SlotInfo *by = d ? d : s;
  int bo = d ? doff : soff;
  for (int i = 0; i < n;) {
    if (!by->own[bo + i]) {
      i++;
      continue;
    }
    Piece *p = &by->p[by->own[bo + i] - 1];
    int len = MIN(p->off + p->size - bo, n) - i;
    Piece *q = NULL;
    if (d && s) {
      int k = s->own[soff + i];
      if (!k) {        // no copy of the bytes has a value
        i += len;
        continue;
      }
      q = &s->p[k - 1];
    }
    IrAddr dm = d ? slot_addr(dslot, doff + i) : at(da, i), sm = s ? slot_addr(sslot, soff + i) : at(sa, i);
    if (p->mem ? q && !q->mem : q && !q->mem && q->size != p->size)
      error("internal error: ir_sroa: pieces differ");
    if (p->mem)
      put_copy(r, dm, sm, len);
    else if (!q)
      d ? load_piece(r, p, sm) : store_piece(r, dm, p);
    else if (q->mem)
      load_piece(r, p, sm);
    else
      put_mov(r, p->vreg, q->vreg);
    i += len;
  }
}

static void rewrite_load(Sroa *r, IrInst *in, Piece *p) {
  IrFunc *f = r->f;
  int src = p->vreg, dst = in->dst;
  IrType t = in->type;
  int vt = f->vregs[src].type;
  if (irt_size(t) == p->size && !(p->size == 4 && t == IRT_I64)) {
    put_mov(r, dst, src);
    return;
  }
  if (irt_is_fp(vt)) {      // an F32 read as an extended integer
    int v = ir_new_vreg(f, IRT_I32, NULL);
    put_unary(r, IR_BITCAST, IRT_I32, IRT_F32, 0, v, src);
    src = v;
  }
  put_unary(r, in->mem_signed ? IR_SEXT : IR_ZEXT, t, IRT_I32, p->size * 8, dst, src);
}

static void rewrite_store(Sroa *r, IrInst *in, Piece *p) {
  IrFunc *f = r->f;
  if (in->a.kind == IRO_IMM) {
    int v = p->vreg;
    IrType t = p->size == 8 ? IRT_I64 : IRT_I32;
    if (irt_is_fp(p->t))
      v = ir_new_vreg(f, t, NULL);
    put_def(r, IR_CONST, t, v)->imm = t == IRT_I32 ? (int32_t)in->a.imm : in->a.imm;
    if (v != p->vreg)
      put_mov(r, p->vreg, v);
    return;
  }
  int src = in->a.vreg;
  if (f->vregs[src].type == IRT_I64 && p->size < 8) {
    int v = irt_is_fp(p->t) ? ir_new_vreg(f, IRT_I32, NULL) : p->vreg;
    put_unary(r, IR_TRUNC, IRT_I32, IRT_I64, 0, v, src);
    if (v == p->vreg)
      return;
    src = v;
  }
  put_mov(r, p->vreg, src);
}

static bool split_slot(Sroa *r, int slot) {
  return slot >= 0 && r->s[slot].cand;
}

// Replaces the by-value operand a of type t by the address of a copy.
static void rewrite_by_value(Sroa *r, IrOperand *a, Type *t) {
  if (!t || a->kind != IRO_VREG || !split_slot(r, r->ad[a->vreg].slot))
    return;
  SlotAddr sa = r->ad[a->vreg];
  int tmp = ir_new_slot(r->f, t->size, t->align, NULL);
  r->f->slots[tmp].whole = true;
  put_transfer(r, -1, 0, slot_addr(tmp, 0), sa.slot, (int)sa.off, (IrAddr){0}, t->size);
  a->vreg = put_addr(r, slot_addr(tmp, 0));
}

static IrAddr vreg_addr(IrOperand *a) {
  return (IrAddr){.kind = IRA_VREG, .vreg = a->vreg};
}

static void rewrite(Sroa *r, IrInst *in) {
  IrFunc *f = r->f;
  switch (in->op) {
  case IR_LOAD:
  case IR_STORE:
    if (in->addr.kind == IRA_SLOT && split_slot(r, in->addr.slot)) {
      SlotInfo *s = &r->s[in->addr.slot];
      Piece *p = &s->p[s->own[in->addr.offset] - 1];
      if (!p->mem) {
        in->op == IR_LOAD ? rewrite_load(r, in, p) : rewrite_store(r, in, p);
        return;
      }
    }
    break;
  case IR_COPY: {
    int d = in->a.kind == IRO_VREG ? r->ad[in->a.vreg].slot : -1;
    int s = in->b.kind == IRO_VREG ? r->ad[in->b.vreg].slot : -1;
    if (!split_slot(r, d))
      d = -1;
    if (!split_slot(r, s))
      s = -1;
    if (d < 0 && s < 0)
      break;
    int doff = d < 0 ? 0 : (int)r->ad[in->a.vreg].off, soff = s < 0 ? 0 : (int)r->ad[in->b.vreg].off;
    if (d == s && doff == soff)
      return;
    put_transfer(r, d, doff, vreg_addr(&in->a), s, soff, vreg_addr(&in->b), (int)in->imm);
    return;
  }
  case IR_ZERO: {
    int slot = in->a.kind == IRO_VREG ? r->ad[in->a.vreg].slot : -1;
    if (!split_slot(r, slot))
      break;
    SlotInfo *s = &r->s[slot];
    int off = (int)r->ad[in->a.vreg].off, end = off + (int)in->imm;
    for (int i = off; i < end;) {
      if (!s->own[i]) {
        i++;
        continue;
      }
      Piece *p = &s->p[s->own[i] - 1];
      int hi = MIN(p->off + p->size, end);
      if (p->mem) {
        int v = put_addr(r, slot_addr(slot, i));
        IrInst *z = put(r, IR_ZERO, IRT_I64);
        z->a = ir_vreg_op(f, v);
        z->imm = hi - i;
      } else {
        put_zero(r, p);
      }
      i = hi;
    }
    return;
  }
  case IR_CALL:
    for (int i = 0; i < in->nargs; i++)
      rewrite_by_value(r, &in->args[i], in->args[i].aggr);
    break;
  case IR_RET:
    rewrite_by_value(r, &in->a, in->aggr);
    break;
  case IR_CMP:
  case IR_CBR: {
    bool own = (in->a.kind == IRO_VREG && split_slot(r, r->ad[in->a.vreg].slot)) ||
               (in->b.kind == IRO_VREG && split_slot(r, r->ad[in->b.vreg].slot));
    if (!own)
      break;
    if (in->op == IR_CMP) {
      put_def(r, IR_CONST, IRT_I32, in->dst)->imm = in->cond == IRC_NE;
    } else {
      IrBlock *t = in->target[in->cond == IRC_NE ? 0 : 1];
      put(r, IR_JMP, IRT_I32)->target[0] = t;
    }
    return;
  }
  default:
    break;
  }
  IrInst copy = *in;
  *put(r, in->op, in->type) = copy;
}

static bool touches(Sroa *r, IrBlock *b) {
  for (int k = 0; k < b->ninsts; k++) {
    IrInst *in = &b->insts[k];
    if ((in->op == IR_LOAD || in->op == IR_STORE) && in->addr.kind == IRA_SLOT &&
        split_slot(r, in->addr.slot))
      return true;
    int *uses[64], n = ir_inst_uses(in, uses, 64);
    if (n > 64)
      return true;
    for (int i = 0; i < n; i++)
      if (split_slot(r, r->ad[*uses[i]].slot))
        return true;
  }
  return false;
}

// Whether the function was changed. ir_drop_unreachable must follow then: a
// branch may have become a jump.
bool ir_sroa(IrFunc *f) {
  bool any = false;
  for (int i = 0; i < f->nslots; i++)
    any |= f->slots[i].size <= SLOT_MAX && !f->slots[i].whole;
  if (!any)
    return false;
  Sroa r = {.f = f};
  int nslots = f->nslots, nv = f->nvregs;
  bool *seen = calloc(nslots, sizeof(bool));
  r.ad = malloc(sizeof(SlotAddr) * (nv + 1));
  int *ndef = calloc(nv + 1, sizeof(int));
  for (int v = 0; v < nv; v++)
    r.ad[v].slot = -1;
  any = false;
  for (int bi = 0; bi < f->nblocks; bi++) {
    IrBlock *b = f->blocks[bi];
    for (int k = 0; k < b->ninsts; k++) {
      IrInst *in = &b->insts[k];
      if (in->has_dst && ndef[in->dst]++ == 0 && in->op == IR_ADDR && in->addr.kind == IRA_SLOT &&
          !in->addr.has_index)
        r.ad[in->dst] = (SlotAddr){in->addr.slot, in->addr.offset};
      if (in->op == IR_LOAD || in->op == IR_STORE || in->op == IR_ADDR || in->op == IR_PARAM)
        if (in->addr.kind == IRA_SLOT && (in->op != IR_PARAM || in->aggr)) {
          seen[in->addr.slot] = true;
          any |= f->slots[in->addr.slot].size <= SLOT_MAX && !f->slots[in->addr.slot].whole;
        }
      if (in->target[0] == f->blocks[0] || in->target[1] == f->blocks[0])
        any = false, bi = f->nblocks - 1, k = b->ninsts;    // the entry is a loop's header: rare
    }
  }
  bool changed = false;
  if (any) {
    for (int v = 0; v < nv; v++)
      if (ndef[v] != 1 && r.ad[v].slot >= 0)
        r.ad[v].slot = -1;      // collect() sees that the address goes elsewhere
    r.s = calloc(nslots, sizeof(SlotInfo));
    for (int i = 0; i < nslots; i++)
      r.s[i].cand = seen[i] && f->slots[i].size <= SLOT_MAX && !f->slots[i].whole;
    collect(&r);
    changed = partition(&r);
  }
  if (changed) {
    changed = false;
    for (int i = 0; i < nslots; i++) {
      SlotInfo *s = &r.s[i];
      for (int k = 0; s->cand && k < s->np; k++) {
        Piece *p = &s->p[k];
        if (!p->size || p->mem)
          continue;
        bool fp = p->fp > p->in;
        p->t = p->size == 32 ? IRT_V256 : p->size == 16 ? IRT_V128 : p->size == 8 ? (fp ? IRT_F64 : IRT_I64) : p->size == 4 && fp ? IRT_F32 : IRT_I32;
        p->vreg = ir_new_vreg(f, p->t, NULL);
      }
    }
    for (int bi = 0; bi < f->nblocks; bi++) {
      IrBlock *b = f->blocks[bi];
      if (bi && !touches(&r, b))
        continue;
      r.n = 0;
      int k = 0;
      if (bi == 0) {
        // The parameters, then the pieces of those that are split.
        for (; k < b->ninsts && b->insts[k].op == IR_PARAM; k++) {
          *put(&r, IR_PARAM, IRT_I32) = b->insts[k];
          if (b->insts[k].aggr && split_slot(&r, b->insts[k].addr.slot)) {
            IrSlot *sl = &f->slots[b->insts[k].addr.slot];
            int tmp = ir_new_slot(f, sl->size, sl->align, sl->var);
            f->slots[tmp].whole = true;
            r.out[r.n - 1].addr.slot = tmp;
          }
        }
        for (int i = 0; i < nslots; i++)
          for (int q = 0; r.s[i].cand && q < r.s[i].np; q++)
            if (r.s[i].p[q].size && !r.s[i].p[q].mem) {
              put_zero(&r, &r.s[i].p[q]);
              changed = true;
            }
        for (int j = 0; j < k; j++) {
          IrInst *in = &b->insts[j];
          if (in->aggr && split_slot(&r, in->addr.slot))
            put_transfer(&r, in->addr.slot, 0, (IrAddr){0}, -1, 0, slot_addr(r.out[j].addr.slot, 0),
                         in->aggr->size);
        }
      }
      for (; k < b->ninsts; k++) {
        IrInst in = b->insts[k];
        rewrite(&r, &in);
      }
      free(b->insts);
      b->insts = malloc(sizeof(IrInst) * r.n);
      memcpy(b->insts, r.out, sizeof(IrInst) * r.n);
      b->ninsts = b->cap = r.n;
    }
  }
  for (int i = 0; r.s && i < nslots; i++)
    free(r.s[i].p);
  free(r.s);
  free(r.ad);
  free(r.ops);
  free(r.out);
  free(ndef);
  free(seen);
  return changed;
}
