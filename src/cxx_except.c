// cxx_except.c - throw, try, noexcept, and the code that exceptions run to
// destroy objects. It all becomes ND_TRY (docs/CXX.md, "Exceptions").
#include "cxx.h"
#include "cxx_parse.h"

bool opt_exceptions = true;
bool opt_non_call_exceptions;

// Whether an exception can pass through the code being parsed, so that what
// exists there has to be undone. One that leaves a noexcept function ends the
// program, and so does one in the initialization of a global variable.
bool unwinding(void) {
  return opt_exceptions && cx.fn && !cx.uneval && (cx.try_depth || !cx.fn->ty->is_noexcept);
}

// Whether an exception can leave the expression or statement n (not the ones
// after it). A block found not to throw is marked, so that scopes in scopes
// are not searched again and again.
bool may_throw(Node *n) {
  if (!n)
    return false;
  switch (n->kind) {
  case ND_NUM:
  case ND_VAR:
    return false;
  case ND_CXX_LIST:
    for (int i = 0; i < n->cxx->n; i++)
      if (may_throw(n->cxx->elems[i]))
        return true;
    return false;
  case ND_TRY:
    if (n->eh_cleanup)
      return true;
    for (int i = 0; i < nx(n)->eh_ntypes; i++)
      if (!nx(n)->eh_types[i])
        return may_throw(nx(n)->els);
    return may_throw(nx(n)->then) || may_throw(nx(n)->els);
  case ND_CXX_PRV:
    return may_throw(n->cxx->init);
  case ND_FUNCALL:
    if (!n->nothrow)
      return true;
    for (Node *a = n->args; a; a = a->next)
      if (may_throw(a))
        return true;
    break;
  case ND_BLOCK:
    if (n->nothrow)
      return false;
  }
  if (may_throw(n->lhs) || may_throw(n->rhs) || may_throw(nx(n)->cond) || may_throw(nx(n)->then) || may_throw(nx(n)->els) ||
      may_throw(nx(n)->init) || may_throw(nx(n)->inc))
    return true;
  for (Node *s = n->body; s; s = s->next)
    if (may_throw(s))
      return true;
  if (n->kind == ND_BLOCK)
    n->nothrow = true;
  return false;
}

static Node *terminate_try(Node *body, Token *tok);

Node *new_try(Node *body, Node *handler, Token *tok) {
  Node *n = new_node(ND_TRY, tok);
  nxw(n)->then = body;
  nxw(n)->els = handler;
  nxw(n)->eh_ptr = plain_temp(pointer_to(ty_void), tok);
  nxw(n)->eh_sel = plain_temp(ty_int, tok);
  return n;
}

// Runs body; an exception that leaves it runs the statements `undo` and goes on.
Node *cleanup_try(Node *body, Node *undo, Token *tok) {
  Node *all = new_block(undo, tok);
  if (may_throw(all))                  // a second exception ends the program
    undo = terminate_try(all, tok);
  Node **tail = &undo;
  while (*tail)
    tail = &(*tail)->next;
  *tail = new_node(ND_EH_RESUME, tok);
  Node *n = new_try(body, new_block(undo, tok), tok);
  n->eh_cleanup = true;
  return n;
}

// The void expression e, with the expression `undo` for when it throws.
Node *try_expr(Node *e, Node *undo, Token *tok) {
  Node *s = new_node(ND_STMT_EXPR, tok);
  s->ty = ty_void;
  s->body = new_block(cleanup_try(new_block(expr_stmt(e, tok), tok), expr_stmt(undo, tok), tok), tok);
  return s;
}

// Calls a function of the runtime, which throws only if its purpose is that.
Node *call_runtime(char *name, Type *ret, Node *arg, Token *tok) {
  Obj *f = arg ? runtime_fn(name, ret, 1, pointer_to(ty_void)) : runtime_fn(name, ret, 0);
  Node *n = raw_call(fn_ref(f, tok), ret, &arg, arg != NULL, tok);
  n->nothrow = strcmp(name, "__cxa_rethrow") != 0;     // see also undo_cleanup()
  return n;
}

static Node *value_of(Obj *o, Token *tok) {
  return set_cat(var_node(o, tok), CAT_PRVALUE);
}

// Runs body; an exception that leaves it ends the program.
static Node *terminate_try(Node *body, Token *tok) {
  Node *n = new_try(body, NULL, tok);
  Node *h = expr_stmt(call_runtime("__cxa_begin_catch", pointer_to(ty_void), value_of(nx(n)->eh_ptr, tok), tok), tok);
  h->next = expr_stmt(call_runtime("_ZSt9terminatev", ty_void, NULL, tok), tok);
  nxw(n)->els = new_block(h, tok);
  nxw(n)->eh_types = xcalloc(1, sizeof(Obj *));
  nxw(n)->eh_ntypes = 1;
  n->eh_terminate = true;
  return n;
}

// The body of a noexcept function.
Node *noexcept_body(Node *body, Token *tok) {
  return opt_exceptions && may_throw(body) ? new_block(terminate_try(body, tok), tok) : body;
}

static void need_exceptions(Token *tok) {
  if (!opt_exceptions)
    error_tok(tok, "'%.*s' with -fno-exceptions", tok->len, tok->loc);
}

//
// throw
//

static bool names(Node *callee, char *name) {
  return callee->kind == ND_VAR && callee->var && !strcmp(callee->var->name, name);
}

bool is_throw(Node *n) {
  while (n->kind == ND_COMMA)
    n = n->rhs;
  return n->kind == ND_FUNCALL && (names(n->lhs, "__cxa_throw") || names(n->lhs, "__cxa_rethrow"));
}

static Obj *local_of(Node *n) {
  return n->kind == ND_VAR ? n->var : n->kind == ND_DEREF && n->lhs->kind == ND_VAR ? n->lhs->var : NULL;
}

// Whether e names a variable that nothing uses after it has been thrown: one
// made since the innermost try block began.
static bool is_done_with(Node *e) {
  if (!is_movable(e))
    return false;
  if (opt_cxx_version >= 202002 && !cx.try_depth && local_of(e)->is_by_ptr)
    return true;                       // a parameter
  for (Cleanup *c = cx.cleanups; c != cx.try_cleanups; c = c->up)
    if (c->obj && local_of(c->obj) == local_of(e))
      return true;
  return false;
}

Node *throw_expr(Token **rest, Token *tok) {
  Token *start = tok;
  need_exceptions(tok);
  tok = tok->next;
  if (is(tok, T_SEMI) || is(tok, T_RPAREN) || is(tok, T_COMMA) || is(tok, T_COLON)) {
    *rest = tok;
    return call_runtime("__cxa_rethrow", ty_void, NULL, start);
  }
  Node *e = parse_assign(rest, tok);
  if (e->kind == ND_CXX_SET || e->ty->kind == TY_ARRAY || e->ty->kind == TY_FUNC)
    e = load(e);
  Type *ty = uncv(e->ty);
  if (ty->kind == TY_VOID)
    error_tok(tok, "throw of a value of type void");
  if (is_class(ty)) {
    require_complete(ty, tok);
    if (ty->cls->is_abstract)
      error_tok(tok, "an object of the abstract type '%s'", cxx_type_str(ty));
    if (is_done_with(e)) {
      Node *m = dup_node(e);
      m->cat = CAT_XVALUE;
      if (converts(m, ty))
        e = m;
    }
  }
  if (cx.uneval) {
    Node *n = call_runtime("__cxa_rethrow", ty_void, NULL, start);
    return comma(is_class(ty) ? NULL : e, n);
  }
  Type *vp = pointer_to(ty_void), *fp = pointer_to(func_type(ty_void));
  Obj *p = plain_temp(vp, start);
  Node *size = num(ty->size, ty_uintptr, start);
  Obj *alloc = runtime_fn("__cxa_allocate_exception", vp, 1, ty_uintptr);
  Node *mem = raw_call(fn_ref(alloc, start), vp, &size, 1, start);
  mem->nothrow = true;
  Node *pre = assign_node(var_node(p, start), mem);
  Node *init = init_copy(deref(cast(value_of(p, start), pointer_to(ty)), start), ty, e, tok);
  if (unwinding() && may_throw(init))
    init = try_expr(init, call_runtime("__cxa_free_exception", ty_void, value_of(p, start), start), start);
  Obj *ti = typeinfo_of(ty, start);
  Node *args[3] = {value_of(p, start), cast(addr_of(var_node(ti, start)), vp), num(0, fp, start)};
  if (needs_destroy(ty)) {
    check_dtor(ty, start);
    args[2] = cast(fn_ref(dtor_obj(find_dtor(ty->cls), 1), start), fp);
  }
  Obj *f = runtime_fn("__cxa_throw", ty_void, 3, vp, vp, fp);
  return comma(comma(pre, init), raw_call(fn_ref(f, start), ty_void, args, 3, start));
}

//
// try
//

// What a handler does before its body: the parameter gets its value from the
// exception's object, whose address (or, if it is a pointer, value) is in obj.
static void handler_parameter(Type *ty, Name *name, Obj *obj, Token *tok) {
  Type *t = nonref(ty);
  check_redeclared(name, tok);
  Decl *v = new_decl(D_VAR, name, tok, cx.scope);
  v->ty = ty;
  v->var = new_lvar(name->s, ty, tok);
  Node *dst = var_node(v->var, tok);
  bool pointer = t->kind == TY_PTR && !t->mclass && !t->is_nullptr;
  if (is_ref(ty)) {
    Node *p = value_of(obj, tok);
    if (pointer) {
      Obj *copy = plain_temp(uncv(t), tok);
      push(expr_stmt(assign_node(var_node(copy, tok), cast(p, uncv(t))), tok));
      p = addr_of(var_node(copy, tok));
    }
    push(expr_stmt(assign_node(dst, retype(p, ty)), tok));
  } else if (pointer) {
    push(expr_stmt(assign_node(dst, cast(value_of(obj, tok), uncv(t))), tok));
  } else {
    Node *src = deref(cast(value_of(obj, tok), pointer_to(is_class(t) ? t : uncv(t))), tok);
    Node *init = finish_expr(init_copy(dst, ty, src, tok));
    if (init) {
      Node *s = expr_stmt(init, tok);
      push(may_throw(s) ? terminate_try(s, tok) : s);
    }
  }
  push_cleanup(CL_OBJECT, var_node(v->var, tok), is_ref(ty) ? NULL : ty, NULL, tok);
  bind_decl(cx.scope, name, v);
}

// The handlers of the ND_TRY n. Those of a constructor or destructor as a
// whole throw the exception again at their end.
void handlers(Token **rest, Token *tok, Node *n, bool again) {
  Node **out = &nxw(n)->els;
  int cap = 0;
  if (!is(tok, T_CATCH))
    error_tok(tok, "expected 'catch'");
  while (is(tok, T_CATCH)) {
    Token *start = tok;
    if (nx(n)->eh_ntypes && !nx(n)->eh_types[nx(n)->eh_ntypes - 1])
      error_tok(tok, "a handler after 'catch (...)'");
    tok = skip_tok(tok->next, T_LPAREN);
    Block b;
    enter_block(&b, start);
    cx.scope->is_joined = cx.scope->parent->kind == SC_PARAMS;     // of a function's try block
    Type *vp = pointer_to(ty_void), *ty = NULL;
    Obj *ti = NULL, *obj = plain_temp(vp, start);
    Name *name = NULL;
    Token *at_name = NULL;
    if (is(tok, T_ELLIPSIS)) {
      tok = tok->next;
    } else {
      Token *at = tok;
      Spec s;
      parse_specifiers(&tok, tok, &s, IN_PARAM);
      if (!s.ty)
        error_tok(at, "expected a type");
      Declarator d;
      parse_declarator(&tok, tok, &d, s.ty, NAMED | ABSTRACT);
      tok = skip_attributes(tok);
      ty = d.ty;
      if (ty->kind == TY_ARRAY || ty->kind == TY_FUNC)
        ty = pointer_to(ty->kind == TY_ARRAY ? ty->base : ty);
      if (ty->ref == 2 || uses_auto(ty) || nonref(ty)->kind == TY_VOID)
        error_tok(at, "a handler for the type '%s'", cxx_type_str(ty));
      Type *of = nonref(ty)->kind == TY_PTR && !nonref(ty)->mclass ? nonref(ty)->base : nonref(ty);
      if (is_class(of) && nonref(ty) == of)
        require_complete(of, at);
      ti = typeinfo_of(nonref(ty), start);
      if (cur_ref_owner)
        add_ref(ti);
      for (int i = 0; i < nx(n)->eh_ntypes; i++)
        if (nx(n)->eh_types[i] == ti)
          diag_tok(at, DG_WARN, "exceptions", "an earlier handler catches '%s'", cxx_type_str(ty));
      name = d.name;
      at_name = d.tok;
    }
    tok = skip_tok(tok, T_RPAREN);
    push(expr_stmt(assign_node(var_node(obj, start), call_runtime("__cxa_begin_catch", vp, value_of(nx(n)->eh_ptr, start), start)), start));
    push_cleanup(CL_CATCH, NULL, ty, NULL, start);
    if (name)
      handler_parameter(ty, name, obj, at_name);
    if (!is(tok, T_LBRACE))
      error_tok(tok, "expected '{'");
    compound(&tok, tok);
    if (again)
      push(expr_stmt(call_runtime("__cxa_rethrow", ty_void, NULL, start), start));
    Node *body = leave_block(&b);
    PUSH(nxw(n)->eh_types, nxw(n)->eh_ntypes, cap, ti);
    if (!is(tok, T_CATCH)) {          // nothing else has come here
      *out = body;
      break;
    }
    Node *sel = new_node(ND_EH_SEL, start);
    sel->var = ti;
    sel->ty = ty_int;
    Node *test = new_if(arith(T_EQ, value_of(nx(n)->eh_sel, start), sel, start), body, NULL, start);
    *out = new_block(test, start);
    out = &nxw(test)->els;
  }
  *rest = tok;
}

void try_statement(Token **rest, Token *tok) {
  need_exceptions(tok);
  Node *n = new_try(NULL, NULL, tok);
  if (!is(tok->next, T_LBRACE))
    error_tok(tok->next, "expected '{'");
  Block b;
  enter_block(&b, tok);
  Cleanup *outer = cx.try_cleanups;
  cx.try_cleanups = push_cleanup(CL_OBJECT, NULL, NULL, NULL, tok);     // no jump may enter the block
  cx.try_depth++;
  compound(&tok, tok->next);
  nxw(n)->then = leave_block(&b);
  cx.try_depth--;
  cx.try_cleanups = outer;
  handlers(rest, tok, n, false);
  push(n);
}
