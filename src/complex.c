// complex.c - complex numbers: the pass that rewrites them, run once the file
// is parsed (lower_complex), into operations on their real and imaginary
// parts. See docs/DESIGN.md, "Complex numbers".
//
// An expression of complex type becomes a list of assignments to temporaries,
// real ones and complex ones, and an expression without side effects for the
// value. Whole complex values remain where they are read, stored, passed or
// returned; for the code generators they are structures of two members.
#include "andoc.h"

bool opt_cx_limited_range;
bool opt_cx_fortran_rules;

static Obj *fn;                // the function being rewritten

// Temporaries of the full expression being lowered, reused by later ones.
static Obj **temps;
static int ntemps, cap_temps;  // temps[0..ntemps_live) are in use
static int ntemps_live;
static int stmt_expr_depth;
static char temp_name[] = "";  // Obj.name of the temporaries

// The two parts of a complex value; im is NULL for a real operand.
typedef struct {
  Node *re, *im;
} Parts;

//
// Tree construction
//

static Node *mk(NodeKind kind, Type *ty, Token *tok, Node *lhs, Node *rhs) {
  Node *n = xcalloc(1, sizeof(Node));
  n->kind = kind;
  n->ty = ty;
  n->tok = tok;
  n->lhs = lhs;
  n->rhs = rhs;
  n->cx = n;
  return n;
}

static Node *zero(Type *ty, Token *tok) {
  return mk(ND_NUM, ty, tok, NULL, NULL);
}

static Node *var(Obj *o, Token *tok) {
  Node *n = mk(ND_VAR, o->ty, tok, NULL, NULL);
  n->var = o;
  return n;
}

static Node *cast(Node *e, Type *ty) {
  return e->ty == ty ? e : mk(ND_CAST, ty, e->tok, e, NULL);
}

static Node *bin(NodeKind kind, Node *a, Node *b) {
  return mk(kind, a->ty, a->tok, a, b);
}

static Node *neg(Node *a) {
  return mk(ND_NEG, a->ty, a->tok, a, NULL);
}

static Node *compare(NodeKind kind, Node *a, Node *b) {
  return mk(kind, ty_int, a->tok, a, b);
}

static Node *assign(Node *lhs, Node *rhs) {
  return mk(ND_ASSIGN, lhs->ty, lhs->tok, lhs, rhs);
}

// a, then b; either may be NULL.
static Node *seq(Node *a, Node *b) {
  return !a ? b : !b ? a : mk(ND_COMMA, b->ty, b->tok, a, b);
}

static void then(Node **pre, Node *e) {
  *pre = seq(*pre, e);
}

static Obj *new_temp(Type *ty, Token *tok) {
  for (int i = ntemps_live; i < ntemps; i++)
    if (temps[i]->ty == ty) {
      Obj *o = temps[i];
      temps[i] = temps[ntemps_live];
      temps[ntemps_live++] = o;
      return o;
    }
  Obj *o = new_local_in(fn, ty, tok);
  o->name = temp_name;
  if (ntemps == cap_temps) {
    cap_temps = cap_temps ? 2 * cap_temps : 16;
    temps = realloc(temps, sizeof(Obj *) * cap_temps);
  }
  temps[ntemps++] = temps[ntemps_live];
  temps[ntemps_live++] = o;
  return o;
}

// At the end of a full expression its temporaries become free, except in a
// statement expression, whose value may be one of them.
static void end_full_expression(void) {
  if (!stmt_expr_depth)
    ntemps_live = 0;
}

static bool is_temp(Node *n) {
  return n->kind == ND_VAR && n->var->name == temp_name;
}

// Part k of the complex lvalue z, an lvalue.
static Node *part(Node *z, int k) {
  Member *m = k == 0 ? z->ty->members : z->ty->members->next;
  Type *ty = m->ty;
  if (z->ty->is_volatile) {
    ty = copy_type(ty);
    ty->is_volatile = true;
  }
  Node *n = mk(ND_MEMBER, ty, z->tok, z, NULL);
  n->member = m;
  return n;
}

//
// Lowering
//

static Node *lower(Node *n);
static Node *lower_lvalue(Node *n);
static Node *lower_truth(Node *n);

// e as an expression that can be evaluated any number of times, also after
// assignments to variables of the program.
static Node *hold(Node *e, Node **pre) {
  Type *ty = e->ty;
  if (ty->is_volatile || ty->is_const) {   // the temporary is neither
    while (ty->origin)
      ty = ty->origin;
    e = cast(e, ty);
  }
  if (e->kind == ND_NUM || is_temp(e) || (e->kind == ND_MEMBER && is_temp(e->lhs)))
    return e;
  Obj *t = new_temp(ty, e->tok);
  then(pre, assign(var(t, e->tok), e));
  return var(t, e->tok);
}

// Makes r, a lowered expression, an lvalue that can be evaluated repeatedly
// and has no side effects; those go to *pre.
static Node *stable(Node *r, Node **pre) {
  switch (r->kind) {
  case ND_VAR:
    return r;
  case ND_MEMBER: {
    Node *m = mk(ND_MEMBER, r->ty, r->tok, stable(r->lhs, pre), NULL);
    m->member = r->member;
    return m;
  }
  case ND_COMMA:
    then(pre, r->lhs);
    return stable(r->rhs, pre);
  case ND_DEREF: {
    Obj *p = new_temp(ty_uintptr, r->tok);
    then(pre, assign(var(p, r->tok), cast(r->lhs, ty_uintptr)));
    return mk(ND_DEREF, r->ty, r->tok, cast(var(p, r->tok), pointer_to(r->ty)), NULL);
  }
  default: {
    Obj *t = new_temp(r->ty, r->tok);
    then(pre, assign(var(t, r->tok), r));
    return var(t, r->tok);
  }
  }
}

// Whether the complex constant n can be evaluated without a diagnostic.
static bool safe_constant(Node *n) {
  if (!n)
    return true;
  if ((n->kind == ND_DIV || n->kind == ND_MOD) && is_integer(n->ty) &&
      (!is_constant(n->rhs) || is_wide_int(n->ty) || eval_int(n->rhs) == 0))
    return false;
  return safe_constant(n->lhs) && safe_constant(n->rhs) && safe_constant(nx(n)->cond) &&
         safe_constant(nx(n)->then) && safe_constant(nx(n)->els);
}

// The parts of n, an operation on constants. Folding them would lose the
// exceptions that a function with FENV_ACCESS may look for.
static bool constant_parts(Node *n, Parts *p) {
  if (fn->fenv_access || !is_constant(n) || !safe_constant(n))
    return false;
  Type *ty = n->ty, *base = ty->base;
  char *bytes = xcalloc(ty->size, 1);
  complex_constant(n, bytes);
  if (base->kind == TY_LDOUBLE) {   // a host value may not hold it
    Node *z = var(new_const_object(ty, bytes, fn, n->tok), n->tok);
    p->re = part(z, 0);
    p->im = part(z, 1);
    return true;
  }
  Node **v[2] = {&p->re, &p->im};
  for (int k = 0; k < 2; k++) {
    *v[k] = zero(base, n->tok);
    if (is_flonum(base)) {
      nxw((*v[k]))->fval = constant_part(bytes + k * base->size, base);
    } else {
      Node *i = *v[k];
      for (int b = base->size - 1; b >= 0; b--)
        i->val = (int64_t)((uint64_t)i->val << 8 | (uint8_t)bytes[k * base->size + b]);
      if (!base->is_unsigned && base->size < 8)
        i->val = (int64_t)((uint64_t)i->val << (64 - 8 * base->size)) >> (64 - 8 * base->size);
    }
  }
  return true;
}

// name(a, b, c, d) for real a..d of type T, with a complex result.
static Node *runtime_call(char *name, Parts a, Parts b, Type *ty) {
  Token *tok = a.re->tok;
  Node *v[4] = {a.re, a.im, b.re, b.im};
  Type *fty = func_type(ty);
  Type **param = &fty->params;
  Node *c = mk(ND_FUNCALL, ty, tok, NULL, NULL), **arg = &c->args;
  c->nothrow = true;
  for (int i = 0; i < 4; i++) {
    Type *p = copy_type(ty->base);
    p->next = NULL;
    *param = p;
    param = &p->next;
    Node *e = mk(ND_NULL_EXPR, NULL, tok, NULL, NULL);
    if (v[i]) {
      copy_node(e, v[i]);
      e->cx = e;
      e->next = NULL;
    } else {
      copy_node(e, zero(ty->base, tok));
      e->cx = e;
    }
    *arg = e;
    arg = &e->next;
  }
  c->lhs = var(runtime_function(name, fty, fn, tok), tok);
  c->func_ty = fty;
  c->ret_buffer = new_temp(ty, tok);
  return c;
}

// __mulsc3, __divtc3, ...: the letter names the format of the parts.
static char *runtime_name(char *op, Type *base) {
  char *mode = base->kind == TY_FLOAT ? "sc"
               : base->kind == TY_DOUBLE || target.long_double_is_double ? "dc"
               : target.long_double_is_quad ? "tc" : "xc";
  return format("__%s%s3", op, mode);
}

static Parts parts(Node *n, Node **pre);

// A factor or divisor: a real one keeps im == NULL.
static Parts operand(Node *n, Node **pre) {
  if (is_complex(n->ty)) {
    Parts p = parts(n, pre);
    return (Parts){hold(p.re, pre), hold(p.im, pre)};
  }
  return (Parts){hold(lower(n), pre), NULL};
}

static Parts multiply(Node *n, Node **pre) {
  Type *base = n->ty->base;
  Parts a = operand(n->lhs, pre), b = operand(n->rhs, pre);
  if (!a.im)
    return (Parts){bin(ND_MUL, a.re, b.re), bin(ND_MUL, a.re, b.im)};
  if (!b.im)
    return (Parts){bin(ND_MUL, a.re, b.re), bin(ND_MUL, a.im, b.re)};
  Node *re = bin(ND_SUB, bin(ND_MUL, a.re, b.re), bin(ND_MUL, a.im, b.im));
  Node *im = bin(ND_ADD, bin(ND_MUL, a.re, b.im), bin(ND_MUL, a.im, b.re));
  if (!is_flonum(base) || n->cx_limited || opt_cx_limited_range || opt_cx_fortran_rules)
    return (Parts){re, im};

  // Both parts are NaN when the operands have one, and also when infinities
  // or an overflow cancel out: the runtime function tells these apart (Annex
  // G). In every other case the values are right.
  Node *t = var(new_temp(n->ty, n->tok), n->tok);
  Parts r = {part(t, 0), part(t, 1)};
  then(pre, assign(r.re, re));
  then(pre, assign(r.im, im));
  Node *call = mk(ND_COND, ty_void, n->tok, NULL, NULL);
  nxw(call)->cond = mk(ND_LOGAND, ty_int, n->tok, compare(ND_NE, r.re, r.re), compare(ND_NE, r.im, r.im));
  nx(call)->cond->expect = nx(call)->cond->lhs->expect = 1;
  nxw(call)->then = cast(assign(t, runtime_call(runtime_name("mul", base), a, b, n->ty)), ty_void);
  nxw(call)->els = mk(ND_NULL_EXPR, ty_void, n->tok, NULL, NULL);
  then(pre, call);
  return r;
}

static Parts divide(Node *n, Node **pre) {
  Type *base = n->ty->base;
  Parts a = operand(n->lhs, pre), b = operand(n->rhs, pre);
  if (!b.im)
    return (Parts){bin(ND_DIV, a.re, b.re), bin(ND_DIV, a.im, b.re)};
  if (n->cx_limited || opt_cx_limited_range) {
    if (!a.im)
      a.im = zero(base, n->tok);
    Node *den = hold(bin(ND_ADD, bin(ND_MUL, b.re, b.re), bin(ND_MUL, b.im, b.im)), pre);
    Node *re = bin(ND_ADD, bin(ND_MUL, a.re, b.re), bin(ND_MUL, a.im, b.im));
    Node *im = bin(ND_SUB, bin(ND_MUL, a.im, b.re), bin(ND_MUL, a.re, b.im));
    return (Parts){bin(ND_DIV, re, den), bin(ND_DIV, im, den)};
  }
  Node *t = var(new_temp(n->ty, n->tok), n->tok);
  then(pre, assign(t, runtime_call(runtime_name("div", base), a, b, n->ty)));
  return (Parts){part(t, 0), part(t, 1)};
}

// Whether parts() computes n itself, rather than read an object.
static bool is_operation(Node *n) {
  switch (n->kind) {
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_NEG: case ND_BITNOT:
  case ND_COMPLEX:
    return true;
  case ND_CAST:
    return is_complex(n->lhs->ty) && n->lhs->ty->base != n->ty->base;
  default:
    return false;
  }
}

// The parts of the complex expression n (not yet lowered). Its side effects
// go to *pre; the parts have none, and each may be used once.
static Parts parts(Node *n, Node **pre) {
  Parts a, b;
  Type *base = n->ty->base;
  if (is_operation(n) && !n->cx) {
    if (n->kind != ND_COMPLEX && constant_parts(n, &a))
      return a;
    switch (n->kind) {
    case ND_COMPLEX:
      a.re = hold(lower(n->lhs), pre);
      a.im = hold(lower(n->rhs), pre);
      return a;
    case ND_CAST:
      a = parts(n->lhs, pre);
      return (Parts){cast(a.re, base), cast(a.im, base)};
    case ND_NEG:
      a = parts(n->lhs, pre);
      return (Parts){neg(a.re), neg(a.im)};
    case ND_BITNOT:
      a = parts(n->lhs, pre);
      return (Parts){a.re, neg(a.im)};
    case ND_ADD: case ND_SUB:
      a = operand(n->lhs, pre);
      b = operand(n->rhs, pre);
      a.re = bin(n->kind, a.re, b.re);
      a.im = !b.im ? a.im : a.im ? bin(n->kind, a.im, b.im) : n->kind == ND_SUB ? neg(b.im) : b.im;
      return a;
    case ND_MUL:
      return multiply(n, pre);
    default:
      return divide(n, pre);
    }
  }
  if (n->kind == ND_COMMA && !n->cx) {
    then(pre, lower(n->lhs));
    return parts(n->rhs, pre);
  }
  Node *z = stable(lower(n), pre);
  a = (Parts){part(z, 0), part(z, 1)};
  if (z->kind == ND_VAR && z->var->is_local && !z->var->addr_taken && !z->ty->is_volatile)
    return a;
  a.re = hold(a.re, pre);   // read now, once
  a.im = hold(a.im, pre);
  return a;
}

// lhs = p, both parts computed before the first is stored.
static void store_parts(Node *lhs, Parts p, Node **pre) {
  p.re = hold(p.re, pre);
  p.im = hold(p.im, pre);
  then(pre, assign(part(lhs, 0), p.re));
  then(pre, assign(part(lhs, 1), p.im));
}

static Node *lower_complex_value(Node *n) {
  Node *pre = NULL;
  if (is_operation(n)) {
    Parts p = parts(n, &pre);
    Node *t = var(new_temp(n->ty, n->tok), n->tok);
    then(&pre, assign(part(t, 0), p.re));
    then(&pre, assign(part(t, 1), p.im));
    return seq(pre, t);
  }
  if (n->kind == ND_ASSIGN && is_operation(n->rhs) && !n->rhs->cx) {
    Node *lhs = stable(lower_lvalue(n->lhs), &pre);
    Parts p = parts(n->rhs, &pre);
    p.re = hold(p.re, &pre);
    p.im = hold(p.im, &pre);
    store_parts(lhs, p, &pre);
    if (!lhs->ty->is_volatile)
      return seq(pre, lhs);
    Node *t = var(new_temp(n->ty, n->tok), n->tok);   // the value, without a read of lhs
    then(&pre, assign(part(t, 0), p.re));
    then(&pre, assign(part(t, 1), p.im));
    return seq(pre, t);
  }
  return NULL;
}

static void lower_list(Node **pp) {
  for (; *pp; pp = &(*pp)->next) {
    Node *next = (*pp)->next, *r = lower(*pp);
    if (r != *pp) {   // the replacement may be shared: link a copy
      Node *c = mk(ND_NULL_EXPR, NULL, r->tok, NULL, NULL);
      copy_node(c, r);
      c->cx = c;
      c->next = next;
      *pp = c;
    }
  }
}

static bool is_object(Node *n) {
  return n->kind == ND_VAR || n->kind == ND_DEREF || (n->kind == ND_COMMA && n->is_literal) ||
         (n->kind == ND_MEMBER && is_object(n->lhs));
}

// The object that n designates, with every expression inside it lowered.
static Node *lower_lvalue(Node *n) {
  switch (n->kind) {
  case ND_VAR: case ND_VLA_PTR:
    return n;
  case ND_MEMBER:
    n->lhs = lower_lvalue(n->lhs);
    return n;
  case ND_DEREF:
    n->lhs = lower(n->lhs);
    return n;
  case ND_COMMA:
    if (!n->cx) {
      n->lhs = lower(n->lhs);
      n->rhs = lower_lvalue(n->rhs);
    }
    return n;
  default:
    return lower(n);
  }
}

// Lowers the operands of a node that needs no change itself.
static void lower_children(Node *n) {
  bool value = n->ty != NULL;
  if (n->kind == ND_ASSIGN || n->kind == ND_ADDR || n->kind == ND_MEMBER) {
    n->lhs = lower_lvalue(n->lhs);
  } else if (n->kind == ND_NOT || n->kind == ND_LOGAND || n->kind == ND_LOGOR) {
    n->lhs = lower_truth(n->lhs);
    if (n->rhs)
      n->rhs = lower_truth(n->rhs);
    return;
  } else if (n->lhs) {
    n->lhs = lower(n->lhs);
  }
  if (n->kind == ND_EXPR_STMT || n->kind == ND_RETURN)
    end_full_expression();
  if (n->rhs)
    n->rhs = lower(n->rhs);
  if (nx(n)->init)
    nxw(n)->init = lower(nx(n)->init);
  if (nx(n)->cond) {
    if (n->kind == ND_SWITCH || n->kind == ND_BUILTIN)
      nxw(n)->cond = lower(nx(n)->cond);
    else
      nxw(n)->cond = lower_truth(nx(n)->cond);
    if (!value)
      end_full_expression();
  }
  if (nx(n)->inc) {
    nxw(n)->inc = lower(nx(n)->inc);
    end_full_expression();
  }
  if (nx(n)->then)
    nxw(n)->then = lower(nx(n)->then);
  if (nx(n)->els)
    nxw(n)->els = lower(nx(n)->els);
  if (n->body) {
    bool se = n->kind == ND_STMT_EXPR;
    stmt_expr_depth += se;
    lower_list(&n->body);
    stmt_expr_depth -= se;
  }
  if (n->args)
    lower_list(&n->args);
  if (nx(n)->cas_addr) {
    nxw(n)->cas_addr = lower(nx(n)->cas_addr);
    nxw(n)->cas_old = lower(nx(n)->cas_old);
    nxw(n)->cas_new = lower(nx(n)->cas_new);
  }
  if (nx(n)->asm_outputs)
    lower_list(&nxw(n)->asm_outputs);
  if (nx(n)->asm_inputs)
    lower_list(&nxw(n)->asm_inputs);
}

// n, a scalar whose value matters only as zero or not.
static Node *lower_truth(Node *n) {
  if (!is_complex(n->ty) || n->cx)
    return lower(n);
  Node *pre = NULL;
  Parts p = parts(n, &pre);
  Node *z = zero(n->ty->base, n->tok);
  return seq(pre, mk(ND_LOGOR, ty_int, n->tok, compare(ND_NE, p.re, z), compare(ND_NE, p.im, z)));
}

static Node *lower_equality(Node *n) {
  Node *pre = NULL;
  Parts a = operand(n->lhs, &pre), b = operand(n->rhs, &pre);
  Node *z = zero(a.re->ty, n->tok);
  Node *re = compare(n->kind, a.re, b.re), *im = compare(n->kind, a.im ? a.im : z, b.im ? b.im : z);
  return seq(pre, mk(n->kind == ND_EQ ? ND_LOGAND : ND_LOGOR, ty_int, n->tok, re, im));
}

static Node *rewrite(Node *n) {
  Type *ty = n->ty;
  if (is_complex(ty)) {
    Node *r = lower_complex_value(n);
    if (r)
      return r;
  }
  switch (n->kind) {
  case ND_CAST:
    if (is_complex(ty) && is_complex(n->lhs->ty))   // of qualifiers only
      return lower(n->lhs);
    if (is_complex(n->lhs->ty) && ty->kind == TY_BOOL)
      return cast(lower_truth(n->lhs), ty);
    break;
  case ND_EQ: case ND_NE:
    if (is_complex(n->lhs->ty) || is_complex(n->rhs->ty))
      return lower_equality(n);
    break;
  case ND_MEMBER:
    if (is_complex(n->lhs->ty) && !is_object(n->lhs) && !n->lhs->cx) {   // a part of a value
      Node *pre = NULL;
      Parts p = parts(n->lhs, &pre);
      return seq(pre, n->member->idx ? p.im : p.re);
    }
    return lower_lvalue(n);
  case ND_VAR: case ND_DEREF:
    return lower_lvalue(n);
  default:
    break;
  }
  lower_children(n);
  return n;
}

// The replacement of n, an expression whose value is used or a statement.
// Trees share nodes, so each node remembers its replacement.
static Node *lower(Node *n) {
  if (n->cx)
    return n->cx;
  Node *r = rewrite(n);
  if (!r->expect)
    r->expect = n->expect;
  n->cx = r;
  r->cx = r;
  return r;
}

// Whether the tree at n has a complex value; marks the locals whose address is
// used on the way.
static bool scan(Node *n) {
  bool found = false;
  for (; n; n = n->next) {
    if (n->kind == ND_ADDR)
      for (Node *v = n->lhs; v; v = v->kind == ND_COMMA ? v->rhs : v->kind == ND_MEMBER ? v->lhs : NULL)
        if (v->kind == ND_VAR)
          v->var->addr_taken = true;
    found |= is_complex(n->ty);
    found |= scan(n->lhs) | scan(n->rhs) | scan(nx(n)->cond) | scan(nx(n)->then) | scan(nx(n)->els);
    found |= scan(nx(n)->init) | scan(nx(n)->inc) | scan(n->body) | scan(n->args);
    found |= scan(nx(n)->cas_addr) | scan(nx(n)->cas_old) | scan(nx(n)->cas_new);
    found |= scan(nx(n)->asm_outputs) | scan(nx(n)->asm_inputs);
  }
  return found;
}

void lower_complex(Obj *prog) {
  for (Obj *o = prog; o; o = o->next)
    if (o->is_function && o->is_definition && o->body && scan(o->body)) {
      fn = o;
      ntemps = ntemps_live = 0;
      lower_children(o->body);
    }

  for (Type *t = complex_types; t; t = tx(t)->next_complex)
    t->kind = TY_STRUCT;
}
