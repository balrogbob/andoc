// cxx_compare.c - C++20 comparisons: the built-in operator<=>, what a == b and
// a < b become if only other operators are declared, and defaulted comparisons.
#include "cxx.h"
#include "cxx_parse.h"

//
// The comparison category types of <compare>
//

enum { NO_ORDER, PARTIAL, WEAK, STRONG };

static Type *category(int kind, Token *tok) {
  static char *names[] = {NULL, "partial_ordering", "weak_ordering", "strong_ordering"};
  Decl *d = lookup_in(std_ns, intern_name(names[kind], strlen(names[kind])), LK_ALL);
  if (!d || d->kind != D_TYPE || !is_class(d->ty) || !d->ty->cls->is_complete)
    error_tok(tok, "operator<=> needs 'std::%s' from the header <compare>", names[kind]);
  return d->ty;
}

static int category_of(Type *ty) {
  Name *n = is_class(ty) ? ty->cls->name : NULL;
  Scope *sc = n ? ty->cls->decl->scope : NULL;
  while (sc && sc->kind == SC_NAMESPACE && sc != std_ns)
    sc = sc->parent;
  if (!sc || sc != std_ns)
    return NO_ORDER;
  return !strcmp(n->s, "strong_ordering") ? STRONG : !strcmp(n->s, "weak_ordering") ? WEAK
         : !strcmp(n->s, "partial_ordering") ? PARTIAL : NO_ORDER;
}

// The member of a category type that holds its value.
static Member *value_member(Type *ty, Token *tok) {
  CxxClass *c = ty->cls;
  if (c->nfields != 1 || !is_integer(c->fields[0].member->ty))
    error_tok(tok, "'%s' is not the type of <compare>", cxx_type_str(ty));
  return c->fields[0].member;
}

// What the constant ty::name holds.
static int64_t value_named(Type *ty, char *name, Token *tok) {
  Decl *d = lookup_class(ty->cls, intern_name(name, strlen(name)), LK_ALL);
  Node *v;
  if (!d || d->kind != D_VAR || !const_value(load(member_object(decl_expr(d, tok), value_member(ty, tok), tok)), &v) ||
      v->kind != ND_NUM)
    error_tok(tok, "'%s::%s' is not the constant of <compare>", cxx_type_str(ty), name);
  return v->val;
}

static Node *choose(Node *c, Node *a, Node *b, Token *tok) {
  Node *n = new_node(ND_COND, tok);
  nxw(n)->cond = c;
  nxw(n)->then = a;
  nxw(n)->els = b;
  n->ty = a->ty;
  return n;
}

// a <=> b for loaded values of builtin types; NULL if there is no such operator.
Node *three_way(Node *a, Node *b, Token *tok) {
  Type *x = a->ty, *y = b->ty;
  int kind = STRONG;
  if (is_numeric(x) && is_numeric(y) && !is_complex(x) && !is_complex(y)) {
    if (x->kind == TY_ENUM && same_type_nocv(x, y)) {
      a = cast(a, uncv(tx(x)->enum_base));
      b = cast(b, uncv(tx(x)->enum_base));
    } else {
      if ((x->kind == TY_BOOL) != (y->kind == TY_BOOL) || (x->kind == TY_ENUM && x->is_scoped) ||
          (y->kind == TY_ENUM && y->is_scoped) || (x->kind == TY_ENUM && (y->kind == TY_ENUM || is_flonum(y))) ||
          (y->kind == TY_ENUM && is_flonum(x)))
        return NULL;
      Type *t = arith(T_PLUS, copy_glvalue(num(0, uncv(x), tok)), num(0, uncv(y), tok), tok)->ty;
      if (is_integer(t)) {
        // A value that the common type does not have must be a constant.
        check_narrowing(a, t, tok);
        check_narrowing(b, t, tok);
      }
      kind = is_flonum(t) ? PARTIAL : STRONG;
      a = cast(a, t);
      b = cast(b, t);
    }
  } else if (x->kind == TY_PTR || y->kind == TY_PTR) {
    if (is_null_constant(a) || is_null_constant(b) || x->is_nullptr || y->is_nullptr || is_integer(x) || is_integer(y))
      return NULL;
    Type *t = composite_pointer(a, b);
    if (!t || t->mclass || t->base->kind == TY_FUNC)
      return NULL;
    a = std_convert(a, t, tok);
    b = std_convert(b, t, tok);
  } else {
    return NULL;
  }
  Type *ty = category(kind, tok);
  Node *dst;
  Node *p = new_prvalue(ty, tok, &dst);
  Node *pre = NULL;
  a = save_value(a, &pre);
  b = save_value(b, &pre);
  int64_t less = value_named(ty, "less", tok), greater = value_named(ty, "greater", tok);
  int64_t equal = value_named(ty, kind == STRONG ? "equal" : "equivalent", tok);
  Member *m = value_member(ty, tok);
  Node *lt = arith(T_LT, dup_node(a), dup_node(b), tok), *gt = arith(T_GT, dup_node(a), dup_node(b), tok);
  Node *v;
  if (kind == STRONG && less == -1 && !equal && greater == 1) {
    v = arith(T_MINUS, gt, lt, tok);
  } else {
    Node *rest = num(greater, ty_int, tok);
    if (kind == PARTIAL)
      rest = choose(gt, rest, num(value_named(ty, "unordered", tok), ty_int, tok), tok);
    v = choose(lt, num(less, ty_int, tok), rest, tok);
    v = choose(arith(T_EQ, dup_node(a), dup_node(b), tok), num(equal, ty_int, tok), v, tok);
  }
  p->cxx->init = as_void(assign_node(member_object(dst, m, tok), cast(v, uncv(m->ty))), tok);
  return comma(pre, p);
}

//
// Operators that stand for others
//

// Whether `op` on class or enumeration operands may be done by other operators.
bool is_rewritable(int op) {
  return opt_cxx_version >= 202002 && (op == T_EQ || op == T_NE || op == T_LT || op == T_GT || op == T_LE || op == T_GE ||
                                       op == T_SPACESHIP);
}

// Whether the operator== fn may be used for != and with exchanged operands: not
// if an operator!= like it is declared next to it.
bool is_rewrite_target(CxxFunc *fn) {
  if (fn->name->op != T_EQ)
    return true;
  Name *ne = operator_name(T_NE);
  Decl *d = fn->cls ? lookup_class(fn->cls, ne, LK_ALL) : declared_here(fn->scope, ne);
  for (; d; d = d->next)
    if (d->kind == D_FUNC && same_params(d->fn->ty, fn->ty) && d->fn->ty->is_const == fn->ty->is_const &&
        d->fn->ty->is_volatile == fn->ty->is_volatile && d->fn->ty->ref == fn->ty->ref)
      return false;
  return true;
}

// What `a op b` is, if r is the result of the operator that was called for it.
Node *rewritten(int op, Node *r, bool reversed, Token *tok) {
  if (op == T_SPACESHIP) {
    // 0 <=> r: the opposite order.
    return reversed ? binary_op(T_SPACESHIP, num(0, ty_int, tok), r, tok) : r;
  }
  if (op == T_EQ || op == T_NE) {
    if (uncv(r->ty)->kind != TY_BOOL)
      error_tok(tok, "the operator== that is used here returns '%s' instead of 'bool'", cxx_type_str(r->ty));
    return op == T_EQ ? r : arith(T_EQ, r, num(0, ty_bool, tok), tok);
  }
  Node *zero = num(0, ty_int, tok);
  return reversed ? binary_op(op, zero, r, tok) : binary_op(op, r, zero, tok);
}

//
// Defaulted comparisons
//

// The class that a defaulted comparison operator compares, or NULL.
CxxClass *compared_class(CxxFunc *fn) {
  int n = fn->nparams + (fn->cls && !fn->is_static);
  if (!is_rewritable(fn->name->op) || n != 2)
    return NULL;
  Type *a = nonref(fn->params[0].ty), *b = nonref(fn->params[fn->nparams - 1].ty);
  return is_class(a) && same_type_nocv(a, b) && (!fn->cls || fn->is_static || fn->cls == a->cls) ? a->cls : NULL;
}

// t = l <=> r, or l == r, for one element of an array or for a part.
typedef struct {
  Token *tok;
  Obj *from;               // points to the element of the right operand
  Obj *result;
  bool three_way;
} Compare;

// l <=> r as a value of the category ty. Types without operator<=> are compared
// by == and < if ty was written out.
static Node *order(Node *l, Node *r, Type *ty, Token *tok) {
  Node *args[2] = {l, r};
  if (!is_class(l->ty) || has_operator(T_SPACESHIP, args, tok))
    return convert(binary_op(T_SPACESHIP, l, r, tok), ty, NULL, tok);
  int kind = category_of(ty);
#define VALUE(name) load(copy_glvalue(member_object(decl_expr(lookup_class(ty->cls, intern_name(name, strlen(name)), LK_ALL), tok), m, tok)))
  Member *m = value_member(ty, tok);
  char *equal = kind == STRONG ? "equal" : "equivalent";
  Node *rest = VALUE("greater");
  if (kind == PARTIAL)
    rest = choose(contextual_bool(binary_op(T_LT, copy_glvalue(r), copy_glvalue(l), tok)), rest, VALUE("unordered"), tok);
  rest = choose(contextual_bool(binary_op(T_LT, copy_glvalue(l), copy_glvalue(r), tok)), VALUE("less"), rest, tok);
  rest = choose(contextual_bool(binary_op(T_EQ, l, r, tok)), VALUE(equal), rest, tok);
#undef VALUE
  Node *dst;
  Node *p = new_prvalue(ty, tok, &dst);
  p->cxx->init = as_void(assign_node(member_object(dst, m, tok), cast(rest, uncv(m->ty))), tok);
  return p;
}

// Compares one more part, unless the ones before it differ.
static Node *step(Compare *c, Node *l, Node *r) {
  Token *tok = c->tok;
  Node *res = var_node(c->result, tok);
  if (!c->three_way)
    return assign_node(copy_glvalue(res), arith(T_ANDAND, res, contextual_bool(binary_op(T_EQ, l, r, tok)), tok));
  Type *ty = c->result->ty;
  Node *equal = arith(T_EQ, load(member_object(copy_glvalue(res), value_member(ty, tok), tok)), num(0, ty_int, tok), tok);
  Node *n = init_copy(res, ty, order(l, r, ty, tok), tok);
  return choose(equal, as_void(n, tok), num_void(tok), tok);
}

static Node *compare_element(Node *elem, void *arg) {
  Compare *c = arg;
  Node *r = set_cat(deref(set_cat(var_node(c->from, c->tok), CAT_PRVALUE), c->tok), CAT_LVALUE);
  return comma(finish_expr(step(c, elem, r)), unary_op(T_INC, var_node(c->from, c->tok), false, c->tok));
}

// Statements that compare the parts l and r.
static void compare_part(Compare *c, Node *l, Node *r) {
  if (l->ty->kind != TY_ARRAY) {
    push(expr_stmt(finish_expr(step(c, l, r)), c->tok));
    return;
  }
  Type *e = elem_type(l->ty);
  c->from = plain_temp(pointer_to(e), c->tok);
  Node *n = assign_node(var_node(c->from, c->tok), retype(addr_of(r), c->from->ty));
  n = comma(n, array_loop(l, num(l->ty->size / MAX(e->size, 1), ty_intptr, c->tok), e, FORWARDS, compare_element, c, c->tok));
  push(expr_stmt(n, c->tok));
}

static Node *operand(CxxFunc *fn, int i) {
  if (i < 2 - fn->nparams)
    return deref(this_expr(fn->tok), fn->tok);
  return decl_expr(fn->param_decls[i - (2 - fn->nparams)], fn->tok);
}

static Node *an_operand(CxxFunc *fn, int i) {
  Type *ty = i < 2 - fn->nparams ? cv_type(fn->cls->ty, fn->ty->is_const, fn->ty->is_volatile)
                                 : nonref(fn->params[i - (2 - fn->nparams)].ty);
  return set_cat(deref(num(0, pointer_to(ty), fn->tok), fn->tok), CAT_LVALUE);
}

typedef struct {
  CxxFunc *fn;
  int kind;                // of the result, if it is deduced
  bool ok;
} Judged;

static void judge_part(Judged *j, Node *l, Node *r) {
  Token *tok = j->fn->tok;
  Type *e = elem_type(l->ty);
  if (l->ty->kind == TY_ARRAY) {
    l = set_cat(deref(num(0, pointer_to(e), tok), tok), CAT_LVALUE);
    r = set_cat(deref(num(0, pointer_to(e), tok), tok), CAT_LVALUE);
  }
  if (j->fn->name->op == T_EQ) {
    Node *n = binary_op(T_EQ, l, r, tok);
    contextual_bool(n);
    return;
  }
  Type *ret = j->fn->ty->return_ty;
  if (!uses_auto(ret)) {
    order(l, r, ret, tok);
    return;
  }
  int k = category_of(binary_op(T_SPACESHIP, l, r, tok)->ty);
  if (!k)
    error_tok(tok, "no comparison category");
  j->kind = MIN(j->kind, k);
}

static void judge(void *arg) {
  Judged *j = arg;
  CxxFunc *fn = j->fn;
  CxxClass *c = compared_class(fn);
  Token *tok = fn->tok;
  cx.uneval++;
  cx.scope = c->scope;
  int op = fn->name->op;
  if (op != T_EQ && op != T_SPACESHIP) {
    Node *n = binary_op(op == T_NE ? T_EQ : T_SPACESHIP, an_operand(fn, 0), an_operand(fn, 1), tok);
    contextual_bool(op == T_NE ? n : binary_op(op, n, num(0, ty_int, tok), tok));
    j->ok = true;
    return;
  }
  if (c->is_union && c->nfields)
    return;
  for (int i = 0; i < c->nbases; i++)
    judge_part(j, direct_base(an_operand(fn, 0), &c->bases[i], tok), direct_base(an_operand(fn, 1), &c->bases[i], tok));
  for (int i = 0; i < c->nfields; i++) {
    Field *f = &c->fields[i];
    if (f->anon || (f->decl && is_ref(f->member->ty)))
      return;
    if (f->decl)
      judge_part(j, member_object(an_operand(fn, 0), f->member, tok), member_object(an_operand(fn, 1), f->member, tok));
  }
  j->ok = true;
}

// False for a defaulted comparison that cannot compare every part: it is
// deleted, and not even found by operators. Finds a deduced result type too.
bool comparison_exists(CxxFunc *fn) {
  CxxClass *c = fn->is_defaulted ? compared_class(fn) : NULL;
  if (!c || !c->is_complete || fn->is_judged)
    return !(fn->is_judged && fn->is_deleted);
  fn->is_judged = true;
  Judged j = {.fn = fn, .kind = STRONG};
  SavedState s;
  save_state(&s);
  bool ok = cxx_try(judge, &j) && j.ok;
  restore_state(&s);
  if (!ok) {
    fn->is_deleted = true;
    return false;
  }
  if (uses_auto(fn->ty->return_ty)) {
    fn->ty->return_ty = category(j.kind, fn->tok);
    fn->is_auto = false;
  }
  return true;
}

// The body of the defaulted comparison fn.
void defaulted_comparison(CxxFunc *fn) {
  CxxClass *c = compared_class(fn);
  Token *tok = fn->tok;
  int op = fn->name->op;
  if (!comparison_exists(fn))
    error_tok(tok, "'%s' cannot compare each part of the class", func_str(fn));
  if (op != T_EQ && op != T_SPACESHIP) {
    Node *n = op == T_NE ? arith(T_EQ, contextual_bool(binary_op(T_EQ, operand(fn, 0), operand(fn, 1), tok)), num(0, ty_bool, tok), tok)
                         : binary_op(op, binary_op(T_SPACESHIP, operand(fn, 0), operand(fn, 1), tok), num(0, ty_int, tok), tok);
    Node *r = new_node(ND_RETURN, tok);
    r->lhs = full_expr_value(cast(load(n), ty_bool));
    push(r);
    return;
  }
  Compare s = {.tok = tok, .three_way = op == T_SPACESHIP};
  Type *ty = uncv(fn->ty->return_ty);
  s.result = new_lvar("", ty, tok);
  Node *res = var_node(s.result, tok);
  if (s.three_way) {
    Member *m = value_member(ty, tok);
    res = assign_node(member_object(res, m, tok), num(value_named(ty, category_of(ty) == STRONG ? "equal" : "equivalent", tok), uncv(m->ty), tok));
  } else {
    res = assign_node(res, num(1, ty_bool, tok));
  }
  push(expr_stmt(res, tok));
  for (int i = 0; i < c->nbases; i++)
    compare_part(&s, direct_base(operand(fn, 0), &c->bases[i], tok), direct_base(operand(fn, 1), &c->bases[i], tok));
  for (int i = 0; i < c->nfields; i++)
    if (c->fields[i].decl)
      compare_part(&s, member_object(operand(fn, 0), c->fields[i].member, tok),
                   member_object(operand(fn, 1), c->fields[i].member, tok));
  Node *v = var_node(s.result, tok);
  return_value(s.three_way ? convert(set_cat(v, CAT_LVALUE), ty, NULL, tok) : load(v), tok);
}

// Each defaulted operator<=> of the class declares an operator== like it, if the
// class declares none.
void implicit_equality(CxxClass *c) {
  Name *eq = operator_name(T_EQ);
  if (opt_cxx_version < 202002 || declared_here(c->scope, eq))
    return;
  for (int i = 0; i < c->nfriend_fns; i++)
    if (c->friend_fns[i]->name == eq)
      return;
  int n = c->nfuncs, nfriends = c->nfriend_fns;
  for (int i = 0; i < n + nfriends; i++) {
    CxxFunc *f = i < n ? c->funcs[i] : c->friend_fns[i - n];
    if (f->name->op != T_SPACESHIP || !f->is_defaulted || !f->is_defined)
      continue;
    Type *ty = copy_type(f->ty);
    ty->origin = NULL;
    ty->return_ty = ty_bool;
    CxxFunc *g = new_function(eq, f->tok, f->scope, ty);
    g->params = f->params;
    g->nparams = f->nparams;
    g->body_scope = f->body_scope;
    g->is_static = f->is_static;
    g->is_virtual = f->is_virtual;
    g->is_constexpr = g->is_inline = g->is_defaulted = g->is_defined = true;
    g->is_internal = f->is_internal;
    g->is_local = f->is_local;
    g->seq = decl_seq;
    Decl *d = add_function(f->scope, g);
    d->access = f->decl->access;
    d->is_hidden = f->decl->is_hidden;
    if (i >= n)
      PUSH(c->friend_fns, c->nfriend_fns, c->cap_friend_fns, g);
  }
}
