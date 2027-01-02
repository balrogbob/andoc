// half.c - 2-byte floating types: _Float16, and on arm64 __fp16 and __bf16. The
// pass that rewrites them, run once the file is parsed (lower_halfs). See
// docs/SIMD.md, "Half precision".
//
// The code generators know such a type only as something in memory, above all in
// structures that are passed in registers. A value is for them a float whose low
// 16 bits are the half and whose other bits mean nothing: the ABIs pass a half in
// the same place as a float, and a register can hold it without further care.
// Variables whose address is not used become such floats. Arithmetic is done in
// float: it has more than twice the precision, so that rounding the result once
// more, to a half, gives the correctly rounded result of +, -, * and /.
#include "andoc.h"
#include "asm_stmt.h"
#include "insn.h"
#include "parse.h"

bool have_halfs;

static Obj *fn;               // the function being rewritten

static bool x86(void) { return target.arch == ARCH_X86_64; }

static Node *mk(NodeKind kind, Type *ty, Token *tok, Node *lhs, Node *rhs) {
  Node *n = xcalloc(1, sizeof(Node));
  n->kind = kind;
  n->ty = ty;
  n->tok = tok;
  n->lhs = lhs;
  n->rhs = rhs;
  return n;
}

static Node *cast(Node *e, Type *ty) { return e->ty == ty ? e : mk(ND_CAST, ty, e->tok, e, NULL); }

static Node *insn1(Type *ty, char *text, Node *a) {
  Node *n = mk(ND_INSN, ty, a->tok, NULL, NULL), *args = xcalloc(1, sizeof(Node));
  copy_node(args, a);
  args->next = NULL;
  if (is_const_node(a))      // an operand in a register all the same
    args = mk(ND_COMMA, a->ty, a->tok, mk(ND_NULL_EXPR, ty_void, a->tok, NULL, NULL), args);
  nxw(n)->insn = new_insn(INSN_PURE, text, ty, &args, a->tok);
  n->args = args;
  return n;
}

static Node *call1(char *name, Type *ret, Node *a) {
  Type *fty = func_type(ret);
  fty->params = copy_type(a->ty);
  fty->params->next = NULL;
  Node *c = mk(ND_FUNCALL, ret, a->tok, NULL, NULL);
  c->lhs = mk(ND_VAR, fty, a->tok, NULL, NULL);
  c->lhs->var = runtime_function(name, fty, fn, a->tok);
  c->func_ty = fty;
  c->args = xcalloc(1, sizeof(Node));
  copy_node(c->args, a);
  c->args->next = NULL;
  c->nothrow = true;
  return c;
}

// The low 16 bits of an int as a half, and back.
static Node *from_bits(Node *e) { return insn1(ty_float, x86() ? "movd %k1, %0" : "fmov %s0, %w1", cast(e, ty_int)); }
static bool is_carrier_constant(Node *e) { return e->kind == ND_NUM && e->ty == ty_float; }

static Node *to_bits(Node *e) {
  if (is_carrier_constant(e)) {
    Node *n = new_int_node(float_const_bits(nx(e)->fval), ty_int, e->tok);
    n->ty = ty_int;
    return n;
  }
  return insn1(ty_int, x86() ? "movd %1, %k0" : "fmov %w0, %s1", e);
}

static Node *constant(uint16_t bits, Token *tok) {
  uint32_t w = bits;
  float f;
  memcpy(&f, &w, 4);
  Node *n = mk(ND_NUM, ty_float, tok, NULL, NULL);
  nxw(n)->fval = f;
  return n;
}

// The float with the value of half e.
static Node *extend(Node *e) {
  if (is_carrier_constant(e)) {
    Node *n = mk(ND_NUM, ty_float, e->tok, NULL, NULL);
    nxw(n)->fval = half_value((uint16_t)float_const_bits(nx(e)->fval));
    return n;
  }
  return x86() ? call1("__extendhfsf2", ty_float, e) : insn1(ty_float, "fcvt %s0, %h1", e);
}

// The floating value e (of any type but a half one) as a half.
static Node *to_half(Node *e) {
  Type *ty = unqualified(e->ty);
  if (e->kind == ND_NUM)
    return constant(half_bits(nx(e)->fval), e->tok);
  if (ty->kind == TY_LDOUBLE && target.long_double_is_double)
    e = cast(e, ty = ty_double);
  if (ty->kind == TY_LDOUBLE)
    return call1(target.long_double_is_quad ? "__trunctfhf2" : "__truncxfhf2", ty_float, e);
  if (ty->kind == TY_DOUBLE)
    return x86() ? call1("__truncdfhf2", ty_float, e) : insn1(ty_float, "fcvt %h0, %d1", e);
  return x86() ? call1("__truncsfhf2", ty_float, e) : insn1(ty_float, "fcvt %h0, %s1", e);
}

static bool is_half(Type *ty) { return ty && ty->kind == TY_HALF; }

static Node *lower(Node *n);

// n as an element of a vector.
static Node *element(Node *n) {
  bool half = is_half(n->ty);
  n = lower(n);
  return half ? cast(to_bits(n), ty_ushort) : n;
}

// n for a condition or as an operand that is computed with: not a half.
static Node *plain(Node *n) {
  bool half = n && is_half(n->ty);
  if (half && tx(n->ty)->half == HALF_BF16)
    error_tok(n->tok, "operation not permitted on type '__bf16'");
  n = n ? lower(n) : NULL;
  return half ? extend(n) : n;
}

static bool in_register(Obj *v) { return v->is_local && v->ty->kind == TY_FLOAT; }

static bool in_register_node(Node *n) { return n->kind == ND_VAR && in_register(n->var); }

// The object n as an unsigned short.
static Node *as_short(Node *n) {
  Type *ty = ty_ushort;
  if (n->ty->is_volatile || n->ty->is_atomic) {
    ty = copy_type(ty_ushort);
    ty->is_volatile = n->ty->is_volatile;
    ty->is_atomic = n->ty->is_atomic;
  }
  return mk(ND_DEREF, ty, n->tok, cast(mk(ND_ADDR, pointer_to(n->ty), n->tok, n, NULL), pointer_to(ty)), NULL);
}

static void lower_children(Node *n);

// Atomic operations are done with unsigned shorts.
static void lower_atomic(Node *n) {
  Node **address[] = {&n->lhs, &nxw(n)->cas_addr, &nxw(n)->cas_old}, **operand[] = {&n->rhs, &nxw(n)->cas_new};
  for (int i = 0; i < 3; i++)
    if (*address[i])
      *address[i] = cast(lower(*address[i]), pointer_to(ty_ushort));
  for (int i = 0; i < 2; i++)
    if (*operand[i])
      *operand[i] = element(*operand[i]);
}

static void lower_list(Node **pp, Node *(*lower)(Node *)) {
  for (; *pp; pp = &(*pp)->next) {
    Node *next = (*pp)->next, *r = lower(*pp);
    if (r != *pp) {        // it may be in another place too: link a copy
      Node *c = xcalloc(1, sizeof(Node));
      copy_node(c, r);
      *pp = c;
    }
    (*pp)->next = next;
  }
}

// The half that e, a wider floating value, was made from, or NULL. To round it
// again changes nothing, and like gcc leaves a signaling NaN alone.
static Node *widened(Node *e) {
  if (e->kind == ND_CAST && is_flonum(e->ty) && is_half(e->lhs->ty) && tx(e->lhs->ty)->half != HALF_BF16)
    return e->lhs;
  if (e->kind != ND_COND || !is_flonum(e->ty) || is_half(e->ty))
    return NULL;
  Node *a = widened(nx(e)->then), *b = widened(nx(e)->els);
  if (!a || !b)
    return NULL;
  Node *n = mk(ND_COND, ty_half[HALF_FLOAT16], e->tok, NULL, NULL);
  nxw(n)->cond = nx(e)->cond;
  nxw(n)->then = a;
  nxw(n)->els = b;
  return n;
}

static Node *lower_half(Node *n) {
  Token *tok = n->tok;
  switch (n->kind) {
  case ND_NUM:
    return constant(half_bits(nx(n)->fval), tok);
  case ND_VAR:
    if (in_register(n->var)) {
      n->ty = n->var->ty;
      return n;
    }
    return from_bits(cast(as_short(n), ty_uint));
  case ND_MEMBER: case ND_DEREF:
    if (n->lhs->kind == ND_VA_ARG) {     // it is where a float would be
      n->lhs = lower(n->lhs);
      n->lhs->ty = pointer_to(ty_float);
      n->ty = ty_float;
      return n;
    }
    n->lhs = lower(n->lhs);
    return from_bits(cast(as_short(n), ty_uint));
  case ND_VELEM:                         // the vector is one of unsigned short
    lower_children(n);
    n->ty = ty_ushort;
    return from_bits(cast(n, ty_uint));
  case ND_ASSIGN: {
    Node *v = lower(n->rhs), *to = n->lhs;
    if (in_register_node(to)) {
      to->ty = to->var->ty;
      n->rhs = v;
      n->ty = ty_float;
      return n;
    }
    lower_children(to);
    if (to->kind == ND_VELEM)
      to->ty = ty_ushort;
    else
      to = as_short(to);
    if (is_carrier_constant(v))
      return mk(ND_COMMA, ty_float, tok, mk(ND_ASSIGN, ty_ushort, tok, to, cast(to_bits(v), ty_ushort)), v);
    Node *tmp = mk(ND_VAR, ty_float, tok, NULL, NULL);
    tmp->var = new_local_in(fn, ty_float, tok);
    Node *store = mk(ND_ASSIGN, ty_ushort, tok, to, cast(to_bits(tmp), ty_ushort));
    return mk(ND_COMMA, ty_float, tok, mk(ND_ASSIGN, ty_float, tok, tmp, v), mk(ND_COMMA, ty_float, tok, store, tmp));
  }
  case ND_CAST: {
    Type *from = n->lhs->ty;
    if (is_half(from)) {
      if (tx(from)->half != tx(n->ty)->half && (tx(from)->half == HALF_BF16 || tx(n->ty)->half == HALF_BF16))
        error_tok(tok, "invalid conversion to or from '__bf16'");
      return lower(n->lhs);
    }
    if (tx(n->ty)->half == HALF_BF16)
      error_tok(tok, "invalid conversion to type '__bf16'");
    Node *h = widened(n->lhs), *e = lower(h ? h : n->lhs);
    if (h)
      return e;
    if (e->kind == ND_NUM && is_integer(e->ty) && e->ty->size <= 8)
      return constant(half_bits(e->ty->is_unsigned ? (long double)(uint64_t)e->val : (long double)e->val), tok);
    // Whole numbers up to 2^24 are exact in float, and larger ones too large.
    return to_half(is_flonum(from) ? e : cast(e, ty_float));
  }
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_NEG:
    if (tx(n->ty)->half == HALF_BF16)
      error_tok(tok, "operation not permitted on type '__bf16'");
    if (n->kind == ND_NEG)
      return from_bits(mk(ND_BITXOR, ty_int, tok, to_bits(lower(n->lhs)), new_int_node(0x8000, ty_int, tok)));
    n->lhs = plain(n->lhs);
    n->rhs = plain(n->rhs);
    n->ty = ty_float;
    return to_half(n);
  case ND_EXCH: case ND_ATOMIC_LOAD:
    lower_atomic(n);
    n->ty = ty_ushort;
    return from_bits(cast(n, ty_uint));
  default:             // ?:, a comma, a call, a statement expression, an instruction...
    lower_children(n);
    n->ty = ty_float;
    return n;
  }
}

// Structures and calls name function types. Their parameters and results are floats.
static void lower_function_type(Type *fty) {
  if (is_half(fty->return_ty))
    fty->return_ty = ty_float;
  bool any = false;
  for (Type *p = fty->params; p; p = p->next)
    any |= is_half(p);
  if (!any)
    return;
  Type head = {0}, *cur = &head;        // expressions share the old ones
  for (Type *p = fty->params; p; p = p->next) {
    cur = cur->next = copy_type(is_half(p) ? ty_float : p);
    cur->next = NULL;
  }
  fty->params = head.next;
}

static void lower_children(Node *n) {
  bool operands = n->kind == ND_EQ || n->kind == ND_NE || n->kind == ND_LT || n->kind == ND_LE || n->kind == ND_NOT ||
                  n->kind == ND_LOGAND || n->kind == ND_LOGOR ||
                  (n->kind == ND_CAST && n->ty->kind != TY_VOID) || (is_flonum(n->ty ? n->ty : ty_void) && n->kind == ND_NEG);
  Node *(*sub)(Node *) = operands ? plain : n->kind == ND_VSPLAT ? element : lower;
  if (n->kind == ND_ADDR || (n->kind == ND_ASSIGN && !is_half(n->lhs->ty))) {
    if (n->lhs->kind == ND_COMMA || n->lhs->kind == ND_COND)
      n->lhs = lower(n->lhs);
    else
      lower_children(n->lhs);          // the object, not its value
  } else if (n->lhs) {
    n->lhs = sub(n->lhs);
  }
  if (n->rhs)
    n->rhs = sub(n->rhs);
  nxw(n)->cond = plain(nx(n)->cond);
  Node **child[] = {&nxw(n)->init, &nxw(n)->inc, &nxw(n)->then, &nxw(n)->els, &nxw(n)->cas_addr, &nxw(n)->cas_old, &nxw(n)->cas_new};
  for (int i = 0; i < (int)(sizeof(child) / sizeof(child[0])); i++)
    if (*child[i])
      *child[i] = lower(*child[i]);
  Node **list[] = {&n->body, &n->args, &nxw(n)->asm_inputs};
  for (int i = 0; i < 3; i++)
    if (*list[i])
      lower_list(list[i], n->kind == ND_VLANES ? element : lower);
  if (n->kind == ND_FUNCALL && n->func_ty)
    lower_function_type(n->func_ty);
  if (n->kind == ND_ASM) {
    for (Node *o = nx(n)->asm_outputs; o; o = o->next)
      o->ty = o->var->ty;
    for (int i = 0; i < nx(n)->asm_stmt->nops; i++) {
      AsmOperand *op = &nx(n)->asm_stmt->ops[i];
      if (is_half(op->ty) && op->kind == AO_REG) {
        op->ty = ty_float;
        op->size = 4;
      }
    }
  }
}

static Node *lower(Node *n) {
  if (n->half)
    return n->half;
  Node *r = n;
  if (is_half(n->ty))
    r = lower_half(n);
  else if ((n->kind == ND_ATOMIC_STORE && is_half(n->rhs->ty)) || (n->kind == ND_CAS && is_half(nx(n)->cas_new->ty)))
    lower_atomic(n);
  else
    lower_children(n);
  n->half = r;
  r->half = r;
  return r;
}

// The type ty, which is not shared with the elements of vectors: those become
// unsigned short.
static Type *scalar_type(Type *ty) {
  if (!is_half(ty) || canonical(ty) == ty_half[tx(ty)->half])
    return ty;
  Type *t = copy_type(ty_half[tx(ty)->half]);
  t->is_const = ty->is_const;
  t->is_volatile = ty->is_volatile;
  return t;
}

// Marks the variables whose address is used and clears Node.half.
static void scan(Node *n) {
  for (; n; n = n->next) {
    n->half = NULL;
    n->ty = scalar_type(n->ty);
    Type *v = n->ty && is_vector(n->ty) ? n->ty : n->lhs && n->lhs->ty && is_vector(n->lhs->ty) ? n->lhs->ty : NULL;
    if (v && is_half(v->base) && ((n->kind >= ND_ADD && n->kind <= ND_MOD) || (n->kind >= ND_EQ && n->kind <= ND_LE) ||
                                  n->kind == ND_VCONV))
      error_tok(n->tok, "arithmetic with vectors of a 2-byte floating type is not supported");
    if (n->kind == ND_ADDR && n->lhs->kind == ND_VAR)
      n->lhs->var->addr_taken = true;
    Node *child[] = {n->lhs, n->rhs, nx(n)->cond, nx(n)->then, nx(n)->els, nx(n)->init, nx(n)->inc, n->body, n->args,
                     nx(n)->cas_addr, nx(n)->cas_old, nx(n)->cas_new, nx(n)->asm_outputs, nx(n)->asm_inputs};
    for (int i = 0; i < (int)(sizeof(child) / sizeof(child[0])); i++)
      if (child[i])
        scan(child[i]);
  }
}

static void to_float(Obj *v) {
  bool is_volatile = v->ty->is_volatile;
  v->ty = ty_float;
  if (is_volatile) {
    v->ty = copy_type(ty_float);
    v->ty->is_volatile = true;
  }
  v->align = MAX(v->align, 4);
}

// Parameter *pp is used by its address: it is received as a float, and a copy
// of two bytes takes its place.
static void copy_parameter(Obj **pp, Node **first) {
  Obj *p = *pp, *q = xcalloc(1, sizeof(Obj));
  *q = *p;
  q->name = "";
  q->ty = ty_float;
  q->align = 4;
  q->addr_taken = false;
  Obj **l = &fn->locals;
  while (*l && *l != p)
    l = &(*l)->next;
  if (*l)
    *l = q;
  *pp = q;
  for (Obj *o = fn->params; o; o = o->next)
    if (o->next == p)
      o->next = q;
  p->next = fn->locals;
  fn->locals = p;
  Node *var = mk(ND_VAR, p->ty, p->tok, NULL, NULL), *from = mk(ND_VAR, ty_float, p->tok, NULL, NULL);
  var->var = p;
  from->var = q;
  Node *set = mk(ND_ASSIGN, ty_ushort, p->tok, as_short(var), cast(to_bits(from), ty_ushort));
  Node *s = mk(ND_EXPR_STMT, NULL, p->tok, set, NULL);
  s->next = *first;
  *first = s;
}

static void lower_function(void) {
  Node *copies = NULL;
  for (Obj *p = fn->params, *next; p; p = next) {
    next = p->next;
    if (is_half(p->ty) && !p->addr_taken)
      to_float(p);
    else if (is_half(p->ty)) {
      if (p == fn->params) {
        copy_parameter(&fn->params, &copies);
      } else {
        Obj *slot = p;
        copy_parameter(&slot, &copies);
      }
    }
  }
  for (Obj *o = fn->locals; o; o = o->next)
    if (is_half(o->ty) && !o->addr_taken && !in_register(o))
      to_float(o);
  lower_children(fn->body);
  if (copies) {
    Node *last = copies;
    while (last->next)
      last = last->next;
    last->next = fn->body->body;
    fn->body->body = copies;
  }
}

void lower_halfs(Obj *prog) {
  have_vectors = true;              // there will be instructions
  for (Obj *o = prog; o; o = o->next)
    if (o->is_function && o->is_definition && o->body) {
      scan(o->body);
      for (Obj *l = o->locals; l; l = l->next)
        l->ty = scalar_type(l->ty);
    }
  for (int i = 0; i < HALF_NUM; i++) {
    *half_element[i] = *ty_ushort;
    half_element[i]->origin = ty_ushort;
  }
  for (Obj *o = prog; o; o = o->next)
    if (o->is_function && o->ty->kind == TY_FUNC)
      lower_function_type(o->ty);
  for (Obj *o = prog; o; o = o->next)
    if (o->is_function && o->is_definition && o->body) {
      fn = o;
      lower_function();
    }
}
