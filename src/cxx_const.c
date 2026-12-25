// cxx_const.c - constant evaluation: runs the lowered form of an expression,
// and of the constexpr functions it calls, on objects of its own. Whatever it
// does not know makes the expression not constant.
#include "cxx.h"

typedef struct Block Block;
typedef struct Ptr Ptr;

struct Ptr {               // an address stored in an object
  Ptr *next;
  int64_t at;
  Block *to;
  int64_t off;
};

struct Block {             // an object
  Block *next;
  Obj *var;                // NULL: a value on its way
  char *data;
  char *known;             // per byte: has been written
  int64_t size;
  Ptr *ptrs;
  bool is_const;           // may not be written
  bool is_changed;
};

typedef enum { V_VOID, V_INT, V_FP, V_PTR, V_OBJECT } ValueKind;

typedef struct {
  ValueKind kind;
  int64_t i;
  long double f;
  Block *b;                // V_PTR and V_OBJECT: where, at offset i
} Value;

typedef struct Frame Frame;
struct Frame {
  Frame *up;
  Block *vars;
  Value result;
  char *jump;              // label that control is on the way to
  bool returning;
  Node *seek;              // the ND_CASE that a switch has chosen
};

static jmp_buf *fail_to;
static int64_t steps;
static Frame *frame;
static Block *globals;
static int calls;

static noreturn void fail(void) {
  longjmp(*fail_to, 1);
}

static Value eval_node(Node *n);
static void exec(Node *n);

static Block *new_block_of(Obj *var, int64_t size) {
  if (size < 0 || size > (1 << 26))
    fail();
  Block *b = xcalloc(1, sizeof(Block));
  b->var = var;
  b->size = size;
  b->data = xcalloc(1, size + 1);
  b->known = xcalloc(1, size + 1);
  return b;
}

static void set_ptr(Block *b, int64_t at, Block *to, int64_t off) {
  Ptr *p = xcalloc(1, sizeof(Ptr));
  p->at = at;
  p->to = to;
  p->off = off;
  p->next = b->ptrs;
  b->ptrs = p;
}

static Block *block_of(Obj *var) {
  if (var->is_local && !var->is_constant) {
    for (Block *b = frame->vars; b; b = b->next)
      if (b->var == var)
        return b;
    Block *b = new_block_of(var, var->ty->size);
    b->next = frame->vars;
    frame->vars = b;
    return b;
  }
  for (Block *b = globals; b; b = b->next)
    if (b->var == var)
      return b;
  Block *b = xcalloc(1, sizeof(Block));
  b->var = var;
  b->is_const = true;
  b->next = globals;
  globals = b;
  if (!var->is_function) {
    b->size = var->ty->size;
    bool is_string = var->init_data && var->ty->kind == TY_ARRAY && !var->name[0];
    if (var->is_constant || is_string || (var->tok && var->tok->kind == TK_STR)) {
      Block *d = new_block_of(var, b->size);
      if (var->init_data)
        memcpy(d->data, var->init_data, b->size);
      memset(d->known, 1, b->size);
      b->data = d->data;
      b->known = d->known;
      for (Relocation *r = var->rel; r; r = r->next) {
        Obj *to = find_global_obj(*r->label);
        if (!to)
          fail();
        set_ptr(b, r->offset, block_of(to), r->addend);
      }
    } else if (startswith(var->name, "_ZGR") && !var->init_data) {
      Block *d = new_block_of(var, b->size);
      b->data = d->data;
      b->known = d->known;
      b->is_const = false;
    }
  }
  return b;
}

static void check_range(Block *b, int64_t at, int64_t size) {
  if (!b || !b->data || at < 0 || at + size > b->size)
    fail();
}

static Value int_value(int64_t v) {
  return (Value){.kind = V_INT, .i = v};
}

static Value read_at(Block *b, int64_t at, Type *ty) {
  check_range(b, at, ty->size);
  if (ty->kind == TY_STRUCT || ty->kind == TY_UNION || ty->kind == TY_ARRAY)
    return (Value){.kind = V_OBJECT, .b = b, .i = at};
  if (ty->size > 8 && ty->kind != TY_LDOUBLE)
    fail();
  for (int i = 0; i < (ty->kind == TY_LDOUBLE && !target.long_double_is_quad ? 10 : ty->size); i++)
    if (!b->known[at + i])
      fail();
  for (Ptr *p = b->ptrs; p; p = p->next)
    if (p->at < at + ty->size && at < p->at + 8) {
      if (p->at != at || ty->size != ty_uintptr->size)
        fail();
      return (Value){.kind = V_PTR, .b = p->to, .i = p->off};
    }
  if (is_flonum(ty))
    return (Value){.kind = V_FP, .f = fp_at(ty, b->data + at)};
  uint64_t v = 0;
  for (int i = 0; i < ty->size; i++)
    v |= (uint64_t)(uint8_t)b->data[at + i] << (8 * i);
  if (ty->size < 8 && !ty->is_unsigned && ty->kind != TY_BOOL && (v >> (ty->size * 8 - 1) & 1))
    v |= ~0ULL << (ty->size * 8);
  Value r = int_value(v);
  if (ty->kind == TY_PTR)
    r.kind = V_PTR;
  return r;
}

static void drop_ptrs(Block *b, int64_t at, int64_t size) {
  for (Ptr **p = &b->ptrs; *p;)
    if ((*p)->at < at + size && at < (*p)->at + 8)
      *p = (*p)->next;
    else
      p = &(*p)->next;
}

static void copy_bytes(Block *to, int64_t at, Block *from, int64_t off, int64_t size) {
  check_range(to, at, size);
  check_range(from, off, size);
  if (to->is_const)
    fail();
  to->is_changed = true;
  Ptr *moved = NULL;
  for (Ptr *p = from->ptrs; p; p = p->next)
    if (p->at >= off && p->at < off + size) {
      Ptr *q = xcalloc(1, sizeof(Ptr));
      *q = *p;
      q->at = p->at - off + at;
      q->next = moved;
      moved = q;
    }
  memmove(to->data + at, from->data + off, size);
  memmove(to->known + at, from->known + off, size);
  drop_ptrs(to, at, size);
  while (moved) {
    Ptr *next = moved->next;
    moved->next = to->ptrs;
    to->ptrs = moved;
    moved = next;
  }
}

static void write_at(Block *b, int64_t at, Type *ty, Value v) {
  check_range(b, at, ty->size);
  if (b->is_const)
    fail();
  b->is_changed = true;
  if (v.kind == V_OBJECT) {
    copy_bytes(b, at, v.b, v.i, ty->size);
    return;
  }
  drop_ptrs(b, at, ty->size);
  memset(b->known + at, 1, ty->size);
  if (v.kind == V_FP) {
    if (!is_flonum(ty))
      fail();
    char *saved = gbuf;
    gbuf = b->data;
    write_scalar(new_float_node(v.f, ty, NULL), ty, at);
    gbuf = saved;
    return;
  }
  if (v.kind == V_VOID || is_flonum(ty) || ty->size > 8)
    fail();
  if (v.b) {
    if (ty->size != ty_uintptr->size)
      fail();
    memset(b->data + at, 0, ty->size);
    set_ptr(b, at, v.b, v.i);
    return;
  }
  for (int i = 0; i < ty->size; i++)
    b->data[at + i] = (char)((uint64_t)v.i >> (8 * i));
}

// The object that a glvalue names.
static Value locate(Node *n) {
  switch (n->kind) {
  case ND_VAR:
    if (!n->var)
      fail();
    return (Value){.kind = V_OBJECT, .b = block_of(n->var)};
  case ND_MEMBER: {
    Value v = locate(n->lhs);
    v.i += n->member->offset;
    return v;
  }
  case ND_DEREF: {
    Value v = eval_node(n->lhs);
    if (!v.b)
      fail();
    v.kind = V_OBJECT;
    return v;
  }
  case ND_COMMA:
    eval_node(n->lhs);
    return locate(n->rhs);
  case ND_ASSIGN:
    eval_node(n);
    return locate(n->lhs);
  case ND_CAST:
    if (is_struct_or_union(n->ty))
      return locate(n->lhs);
    fail();
  case ND_COND:
  case ND_FUNCALL:
  case ND_STMT_EXPR: {
    Value v = eval_node(n);
    if (v.kind != V_OBJECT)
      fail();
    return v;
  }
  default:
    fail();
  }
}

static bool truth(Node *n) {
  Value v = eval_node(n);
  switch (v.kind) {
  case V_INT: return v.i != 0;
  case V_FP: return v.f != 0;
  case V_PTR: return v.b || v.i;
  default: fail();
  }
}

static Value convert_to(Value v, Type *from, Type *ty) {
  if (ty->kind == TY_VOID)
    return (Value){0};
  if (v.kind == V_OBJECT || v.kind == V_VOID) {
    if (is_struct_or_union(ty))
      return v;
    fail();
  }
  if (is_flonum(ty)) {
    long double x = v.kind == V_FP ? v.f : from->is_unsigned ? (long double)(uint64_t)v.i : (long double)v.i;
    if (v.b)
      fail();
    return (Value){.kind = V_FP, .f = round_fp(x, ty)};
  }
  if (ty->kind == TY_BOOL)
    return int_value(v.kind == V_FP ? v.f != 0 : v.b || v.i);
  if (ty->size > 8 || ty->kind == TY_COMPLEX || ty->kind == TY_BITINT)
    fail();
  if (v.kind == V_FP) {
    if (ty->kind == TY_PTR || !(v.f > -9.3e18L && v.f < 1.85e19L))
      fail();
    int64_t i = v.f < 0 ? (int64_t)v.f : (int64_t)(uint64_t)v.f;
    if (truncate_int(i, ty) != i)
      fail();
    return int_value(i);
  }
  if (v.b) {
    if (ty->size != ty_uintptr->size)
      fail();
  } else if (ty->kind != TY_PTR) {
    v.i = truncate_int(v.i, ty);
  }
  v.kind = ty->kind == TY_PTR ? V_PTR : v.b ? V_PTR : V_INT;
  return v;
}

static bool overflows(__int128 v, Type *ty) {
  if (ty->is_unsigned || ty->size > 8)
    return false;
  __int128 max = ((__int128)1 << (ty->size * 8 - 1)) - 1;
  return v > max || v < -max - 1;
}

static Value binary(Node *n) {
  Value a = eval_node(n->lhs), b = eval_node(n->rhs);
  Type *ty = n->ty, *ot = n->lhs->ty;
  bool compares = n->kind == ND_EQ || n->kind == ND_NE || n->kind == ND_LT || n->kind == ND_LE;
  if (a.kind == V_VOID || b.kind == V_VOID || a.kind == V_OBJECT || b.kind == V_OBJECT || ot->size > 16)
    fail();
  if (a.kind == V_FP || b.kind == V_FP) {
    if (a.kind != b.kind)
      fail();
    long double x = a.f, y = b.f, r;
    switch (n->kind) {
    case ND_ADD: r = x + y; break;
    case ND_SUB: r = x - y; break;
    case ND_MUL: r = x * y; break;
    case ND_DIV:
      if (y == 0)
        fail();
      r = x / y;
      break;
    case ND_EQ: return int_value(x == y);
    case ND_NE: return int_value(x != y);
    case ND_LT: return int_value(x < y);
    case ND_LE: return int_value(x <= y);
    default: fail();
    }
    return (Value){.kind = V_FP, .f = round_fp(r, ty)};
  }
  if (a.b || b.b) {
    switch (n->kind) {
    case ND_ADD:
      if (a.b && b.b)
        fail();
      if (b.b)
        a.b = b.b;
      a.i += b.i;
      a.kind = V_PTR;
      return a;
    case ND_SUB:
      if (b.b) {
        if (a.b != b.b)
          fail();
        return int_value(a.i - b.i);
      }
      a.i -= b.i;
      return a;
    case ND_EQ:
    case ND_NE: {
      if (a.b && b.b && a.b != b.b && a.b->var && b.b->var && (a.b->var->is_weak || b.b->var->is_weak))
        fail();
      bool eq = a.b == b.b && a.i == b.i;
      return int_value(eq == (n->kind == ND_EQ));
    }
    case ND_LT:
    case ND_LE:
      if (a.b != b.b)
        fail();
      return int_value(n->kind == ND_LT ? a.i < b.i : a.i <= b.i);
    default:
      fail();
    }
  }
  int64_t x = a.i, y = b.i;
  bool u = (compares ? ot : ty)->is_unsigned || (compares && ot->kind == TY_PTR);
  if ((compares ? ot : ty)->size > 8)
    fail();
  __int128 r;
  switch (n->kind) {
  case ND_ADD: r = (__int128)x + y; break;
  case ND_SUB: r = (__int128)x - y; break;
  case ND_MUL: r = u ? (__int128)((uint64_t)x * (uint64_t)y) : (__int128)x * y; break;
  case ND_DIV:
  case ND_MOD:
    if (!y)
      fail();
    if (u)
      r = n->kind == ND_DIV ? (uint64_t)x / (uint64_t)y : (uint64_t)x % (uint64_t)y;
    else
      r = n->kind == ND_DIV ? (__int128)x / y : (__int128)x % y;
    if (!u && y == -1 && overflows(-(__int128)x, ty))
      fail();
    break;
  case ND_BITAND: r = x & y; break;
  case ND_BITOR: r = x | y; break;
  case ND_BITXOR: r = x ^ y; break;
  case ND_SHL:
    if (y < 0 || y >= ty->size * 8)
      fail();
    r = (int64_t)((uint64_t)x << y);
    return int_value(truncate_int((int64_t)r, ty));
  case ND_SHR:
    if (y < 0 || y >= ty->size * 8)
      fail();
    r = u ? (__int128)((ty->size == 4 ? (uint64_t)(uint32_t)x : (uint64_t)x) >> y) : x >> y;
    break;
  case ND_EQ: return int_value(x == y);
  case ND_NE: return int_value(x != y);
  case ND_LT: return int_value(u ? (uint64_t)x < (uint64_t)y : x < y);
  case ND_LE: return int_value(u ? (uint64_t)x <= (uint64_t)y : x <= y);
  default: fail();
  }
  if (ty->kind != TY_PTR && overflows(r, ty))
    fail();
  Value v = int_value(ty->kind == TY_PTR ? (int64_t)r : truncate_int((int64_t)r, ty));
  if (ty->kind == TY_PTR)
    v.kind = V_PTR;
  return v;
}

static uint64_t get_bits(Block *b, int64_t at, Member *m) {
  uint64_t v = 0;
  for (int i = 0; i < m->bit_width; i++) {
    int64_t bit = at * 8 + m->bit_offset + i;
    check_range(b, bit / 8, 1);
    if (!b->known[bit / 8])
      fail();
    v |= (uint64_t)(b->data[bit / 8] >> (bit % 8) & 1) << i;
  }
  if (!m->ty->is_unsigned && m->ty->kind != TY_BOOL && m->bit_width < 64 && (v >> (m->bit_width - 1) & 1))
    v |= ~0ULL << m->bit_width;
  return v;
}

static Value call(Node *n) {
  Node *f = n->lhs;
  if (f->kind == ND_COMMA || f->kind == ND_DEREF || f->kind == ND_CAST || (f->kind == ND_VAR && !f->var->is_function)) {
    Value v = eval_node(f);
    if (!v.b || v.i || !v.b->var || !v.b->var->is_function)
      fail();
    f = new_node(ND_VAR, n->tok);
    f->var = v.b->var;
  }
  if (f->kind == ND_ADDR)
    f = f->lhs;
  if (f->kind != ND_VAR || !f->var->is_function)
    fail();
  Obj *o = f->var;
  Value args[64];
  int k = 0;
  for (Node *a = n->args; a; a = a->next) {
    if (k == 64)
      fail();
    args[k++] = eval_node(a);
  }
  if (!strcmp(o->name, "memset") && k == 3) {
    if (!args[0].b || args[1].i || args[2].b)
      fail();
    check_range(args[0].b, args[0].i, args[2].i);
    if (args[0].b->is_const)
      fail();
    drop_ptrs(args[0].b, args[0].i, args[2].i);
    memset(args[0].b->data + args[0].i, 0, args[2].i);
    memset(args[0].b->known + args[0].i, 1, args[2].i);
    args[0].b->is_changed = true;
    return args[0];
  }
  if (!strcmp(o->name, "__emutls_get_address") && k == 1)
    return args[0];
  CxxFunc *fn = o->fn;
  if (!fn || !(fn->is_constexpr || (fn->is_implicit && fn->is_dtor)) || !fn->is_defined || calls > 512)
    fail();
  ensure_body(fn);
  if (o->alias_target)
    o = find_global_obj(o->alias_target);
  if (!o || !o->body)
    fail();
  Frame fr = {.up = frame};
  int i = 0;
  Obj *p = o->params;
  Block *vars = NULL;
  for (; p && i < k; p = p->next, i++) {
    frame = &fr;
    Block *b = new_block_of(p, p->ty->size);
    if (args[i].kind == V_VOID)
      fail();
    write_at(b, 0, p->ty, args[i]);
    b->next = vars;
    vars = b;
  }
  if (p || i < k)
    fail();
  fr.vars = vars;
  frame = &fr;
  calls++;
  exec(o->body);
  calls--;
  frame = fr.up;
  if (fr.jump)
    fail();
  if (n->ty->kind == TY_VOID)
    return (Value){0};
  if (!fr.returning)
    fail();
  return fr.result;
}

static Value eval_node(Node *n) {
  if (++steps > 20000000)
    fail();
  Type *ty = n->ty;
  switch (n->kind) {
  case ND_NULL_EXPR:
    return (Value){0};
  case ND_NUM:
    if (n->wide)
      fail();
    if (is_flonum(ty))
      return (Value){.kind = V_FP, .f = n->fval};
    if (ty->size > 8)
      fail();
    return (Value){.kind = ty->kind == TY_PTR ? V_PTR : V_INT, .i = n->val};
  case ND_VAR:
    if (n->var && n->var->cval && !is_ref(n->var->ty))
      return eval_node(n->var->cval);
    if (n->var && n->var->cval)
      return eval_node(n->var->cval);
    /* fallthrough */
  case ND_DEREF: {
    if (ty->is_volatile)
      fail();
    Value v = locate(n);
    if (ty->kind == TY_FUNC)
      return (Value){.kind = V_PTR, .b = v.b, .i = v.i};
    return read_at(v.b, v.i, ty);
  }
  case ND_MEMBER: {
    if (ty->is_volatile)
      fail();
    Value v = locate(n);
    if (n->member->is_bitfield)
      return int_value(get_bits(v.b, v.i, n->member));
    return read_at(v.b, v.i, ty);
  }
  case ND_ADDR: {
    Value v = locate(n->lhs);
    v.kind = V_PTR;
    return v;
  }
  case ND_COMMA:
    eval_node(n->lhs);
    return eval_node(n->rhs);
  case ND_ASSIGN: {
    Value v = eval_node(n->rhs);
    Value to = locate(n->lhs);
    if (n->lhs->kind == ND_MEMBER && n->lhs->member->is_bitfield) {
      Member *m = n->lhs->member;
      if (v.kind != V_INT || !to.b || to.b->is_const)
        fail();
      int64_t first = to.i * 8 + m->bit_offset;
      check_range(to.b, first / 8, (first + m->bit_width - 1) / 8 - first / 8 + 1);
      put_bits(to.b->data, first, m->bit_width, v.i);
      for (int i = 0; i < m->bit_width; i++)
        to.b->known[(first + i) / 8] = 1;
      to.b->is_changed = true;
      return int_value(get_bits(to.b, to.i, m));
    }
    write_at(to.b, to.i, n->lhs->ty, v);
    return v;
  }
  case ND_COND:
    return eval_node(truth(n->cond) ? n->then : n->els);
  case ND_NOT:
    return int_value(!truth(n->lhs));
  case ND_LOGAND:
    return int_value(truth(n->lhs) && truth(n->rhs));
  case ND_LOGOR:
    return int_value(truth(n->lhs) || truth(n->rhs));
  case ND_NEG:
  case ND_BITNOT: {
    Value v = eval_node(n->lhs);
    if (v.kind == V_FP)
      return (Value){.kind = V_FP, .f = -v.f};
    if (v.kind != V_INT || ty->size > 8 || (n->kind == ND_NEG && overflows(-(__int128)v.i, ty)))
      fail();
    return int_value(truncate_int(n->kind == ND_NEG ? (int64_t)-(uint64_t)v.i : ~v.i, ty));
  }
  case ND_CAST: {
    if (ty->kind == TY_VOID) {
      eval_node(n->lhs);
      return (Value){0};
    }
    return convert_to(eval_node(n->lhs), n->lhs->ty, ty);
  }
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD: case ND_BITAND: case ND_BITOR: case ND_BITXOR:
  case ND_SHL: case ND_SHR: case ND_EQ: case ND_NE: case ND_LT: case ND_LE:
    return binary(n);
  case ND_MEMZERO: {
    Block *b = block_of(n->var);
    if (b->is_const)
      fail();
    b->ptrs = NULL;
    memset(b->data, 0, b->size);
    memset(b->known, 1, b->size);
    b->is_changed = true;
    return (Value){0};
  }
  case ND_STMT_EXPR: {
    Value v = {0};
    for (Node *s = n->body->body; s; s = s->next) {
      if (!s->next && s->kind == ND_EXPR_STMT)
        v = eval_node(s->lhs);
      else
        exec(s);
      if (frame->returning || frame->jump)
        fail();
    }
    return v;
  }
  case ND_FUNCALL:
    return call(n);
  default:
    fail();
  }
}

static bool stopped(void) {
  return frame->returning || frame->jump;
}

// Whether a jump on its way ends at the label.
static bool arrives(char *label) {
  if (frame->jump && label && !strcmp(frame->jump, label)) {
    frame->jump = NULL;
    return true;
  }
  return false;
}

static void exec(Node *n) {
  if (++steps > 20000000)
    fail();
  switch (n->kind) {
  case ND_NULL_EXPR:
    return;
  case ND_BLOCK:
    for (Node *s = n->body; s && !stopped(); s = s->next)
      exec(s);
    return;
  case ND_TRY:
    exec(n->then);
    return;
  case ND_EXPR_STMT:
    if (!frame->seek)
      eval_node(n->lhs);
    return;
  case ND_IF:
    if (frame->seek) {
      exec(n->then);
      if (n->els && frame->seek)
        exec(n->els);
    } else if (truth(n->cond)) {
      exec(n->then);
    } else if (n->els) {
      exec(n->els);
    }
    return;
  case ND_FOR:
    if (n->init && !frame->seek)
      exec(n->init);
    for (;;) {
      if (!frame->seek && n->cond && !truth(n->cond))
        return;
      exec(n->then);
      if (frame->seek)
        return;
      if (arrives(n->brk_label))
        return;
      arrives(n->cont_label);
      if (stopped())
        return;
      if (n->inc)
        eval_node(n->inc);
    }
  case ND_DO:
    do {
      exec(n->then);
      if (frame->seek || arrives(n->brk_label))
        return;
      arrives(n->cont_label);
      if (stopped())
        return;
    } while (truth(n->cond));
    return;
  case ND_SWITCH: {
    if (frame->seek)
      return;
    Value v = eval_node(n->cond);
    if (v.kind != V_INT)
      fail();
    Node *to = n->default_case;
    bool u = n->cond->ty->is_unsigned;
    for (Node *c = n->case_next; c; c = c->case_next)
      if (u ? (uint64_t)v.i >= (uint64_t)c->begin && (uint64_t)v.i <= (uint64_t)c->end : v.i >= c->begin && v.i <= c->end)
        to = c;
    if (!to)
      return;
    frame->seek = to;
    exec(n->then);
    if (frame->seek)
      fail();
    arrives(n->brk_label);
    return;
  }
  case ND_CASE:
    if (frame->seek == n)
      frame->seek = NULL;
    if (n->lhs)
      exec(n->lhs);
    return;
  case ND_LABEL:
    if (n->lhs)
      exec(n->lhs);
    return;
  case ND_GOTO:
    if (!frame->seek) {
      if (!n->unique_label)
        fail();
      frame->jump = n->unique_label;
    }
    return;
  case ND_RETURN:
    if (frame->seek)
      return;
    if (n->lhs) {
      Value v = eval_node(n->lhs);
      if (v.kind == V_OBJECT) {        // the object may be one of the function's
        Block *b = new_block_of(NULL, n->lhs->ty->size);
        copy_bytes(b, 0, v.b, v.i, b->size);
        v.b = b;
        v.i = 0;
      }
      frame->result = v;
    }
    frame->returning = true;
    return;
  default:
    fail();
  }
}

//
// Entry points
//

typedef struct {
  jmp_buf jb, *saved_fail;
  Frame top, *saved_frame;
  Block *saved_globals;
  int64_t saved_steps;
  int saved_calls;
  SavedState state;
} Run;

static void begin_run(Run *r) {
  r->saved_fail = fail_to;
  r->saved_frame = frame;
  r->saved_globals = globals;
  r->saved_steps = steps;
  r->saved_calls = calls;
  save_state(&r->state);
  memset(&r->top, 0, sizeof(r->top));
  frame = &r->top;
  globals = NULL;
  steps = calls = 0;
  fail_to = &r->jb;
}

static void end_run(Run *r) {
  fail_to = r->saved_fail;
  frame = r->saved_frame;
  globals = r->saved_globals;
  steps = r->saved_steps;
  calls = r->saved_calls;
  restore_state(&r->state);
}

static bool is_static_block(Block *b) {
  return b->var && !b->var->is_local && !b->var->is_tls;
}

static Node *value_node(Value v, Type *ty, Token *tok) {
  ty = uncv(ty);
  if (v.kind == V_FP)
    return new_float_node(v.f, ty, tok);
  if (!v.b)
    return num(ty->kind == TY_PTR || ty->mclass ? v.i : truncate_int(v.i, ty), ty, tok);
  Node *n = new_node(ND_ADDR, tok);
  n->lhs = new_node(ND_VAR, tok);
  n->lhs->var = v.b->var;
  n->lhs->ty = v.b->var->ty;
  n->ty = ty;
  if (v.i) {
    Node *a = new_node(ND_ADD, tok);
    a->lhs = n;
    a->rhs = num(v.i, ty_intptr, tok);
    a->ty = ty;
    n = a;
  }
  return n;
}

// The value of a scalar expression, which is left as it is.
bool const_value(Node *n, Node **out) {
  if (n->kind == ND_NUM) {
    *out = n;
    return true;
  }
  if (n->kind == ND_CXX_SET || n->kind == ND_CXX_LIST || n->kind == ND_CXX_PRV || is_struct_or_union(n->ty) ||
      n->ty->kind == TY_VOID)
    return false;
  Run r;
  begin_run(&r);
  bool ok = false;
  if (!setjmp(r.jb)) {
    Value v = eval_node(n);
    ok = v.kind != V_VOID && v.kind != V_OBJECT && (!v.b || is_static_block(v.b));
    if (ok) {
      Node *res = value_node(v, n->ty, n->tok);
      if (v.b && !cx.uneval && cur_ref_owner)
        add_ref(v.b->var);
      *out = res;
    }
  }
  end_run(&r);
  return ok;
}

int64_t const_int(Node *n, char *what) {
  Node *v;
  if (!const_value(n, &v) || v->kind != ND_NUM || is_flonum(v->ty))
    error_tok(n->tok, "%s is not an integer constant", what);
  return v->val;
}

// Writes the object's bytes into its Obj.
static bool store_block(Block *b, bool check) {
  Obj *o = b->var;
  Relocation head = {0};
  for (Ptr *p = b->ptrs; p; p = p->next)
    if (!is_static_block(p->to))
      return false;
  if (check)
    return true;
  // Relocations in the order of their offsets.
  for (Ptr *p = b->ptrs; p; p = p->next) {
    Relocation *r = xcalloc(1, sizeof(Relocation));
    r->offset = p->at;
    r->label = &p->to->var->name;
    r->addend = p->off;
    Relocation *at = &head;
    while (at->next && at->next->offset < r->offset)
      at = at->next;
    r->next = at->next;
    at->next = r;
    strarray_push(&o->refs, p->to->var->name);
  }
  o->init_data = b->data;
  o->rel = head.next;
  o->is_constant = true;
  return true;
}

// The parts of a C constant that the interpreter does not know: __int128 and
// complex numbers.
static bool c_constant(Obj *var, Type *ty, Node *init) {
  if (!init || init->kind != ND_ASSIGN || init->lhs->kind != ND_VAR || init->lhs->var != var ||
      (ty->kind != TY_INT128 && ty->kind != TY_COMPLEX && ty->kind != TY_BITINT) || !is_const_node(init->rhs))
    return false;
  char *saved = gbuf;
  gbuf = xcalloc(1, ty->size);
  write_scalar(init->rhs, uncv(ty), 0);
  var->init_data = gbuf;
  gbuf = saved;
  return true;
}

// Runs init, which initializes var, and leaves the object's bytes in it.
// Returns false if it is not constant.
bool const_object(Obj *var, Type *ty, Node *init) {
  if (!init) {
    if (is_const_type(ty) && !is_class(elem_type(ty)))
      var->is_constant = true;
    return true;
  }
  if (c_constant(var, ty, init))
    return true;
  if (ty->size < 0)
    return false;
  Run r;
  begin_run(&r);
  Node *volatile value = NULL;
  volatile bool ok = false;
  if (!setjmp(r.jb)) {
    Block *b = new_block_of(var, ty->size);
    b->next = globals;
    globals = b;
    if (var->is_local) {
      b->next = NULL;
      globals = NULL;
      r.top.vars = b;
    }
    eval_node(init);
    ok = store_block(b, true);
    for (Block *g = globals; g; g = g->next)
      if (g->is_changed)
        ok = ok && store_block(g, true);
    if (ok) {
      bool scalar = is_numeric(ty) || ty->kind == TY_PTR;
      if (scalar && ty->size <= 8 + 8 * (ty->kind == TY_LDOUBLE)) {
        Value v = read_at(b, 0, uncv(ty));
        value = value_node(v, ty, var->tok);
      }
      store_block(b, false);
      for (Block *g = globals; g; g = g->next)
        if (g->is_changed && g != b)
          store_block(g, false);
    }
  }
  end_run(&r);
  if (ok && value)
    var->cval = value;
  return ok;
}
