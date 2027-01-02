// cxx_lambda.c - lambda-expressions. A closure is an object of a class with
// one member for each capture and operator(), whose body is parsed on the spot.
//
// What a capture-default captures is known when the body has been parsed, so
// members are added while it is, and the class gets its layout afterwards. The
// nodes of the body refer to a Member, whose offset is filled in then.
//
// In a class or function template the tokens of the lambda are parsed again for
// each specialization, as part of another function: its closure is numbered
// there from the start. A generic lambda's operator() is a member template,
// declared with tokens made for it, in which a parameter's `auto` is the name of
// a template parameter. Its captures have to be known when the closure is made:
// they are the variables around it that the body's tokens name.
#include "cxx.h"
#include "cxx_parse.h"

// Closures of initializers and default arguments, whose tokens are parsed at
// each use, but which are one type.
static Lambda **reusable;
static int nreusable, cap_reusable;
static LocalName *loose_names;     // of closures in no such context

LambdaContext *lambda_context(Decl *var, CxxFunc *fn, int arg) {
  LambdaContext *x = xcalloc(1, sizeof(LambdaContext));
  x->var = var;
  x->fn = fn;
  x->arg = arg;
  return x;
}

//
// Captures
//

Lambda *lambda_of(CxxFunc *fn) {
  Lambda *l = fn && fn->cls ? fn->cls->lambda : NULL;
  return l && (fn == l->op || (l->tmpl && fn->tmpl == l->tmpl)) ? l : NULL;
}

// Whether d is a variable of fn itself.
static bool owns(CxxFunc *fn, Decl *d) {
  Lambda *l = lambda_of(fn);
  return d->scope->fn == fn || (l && l->names && l->names == d->scope);
}

static Capture *add_capture(Lambda *l, Token *tok) {
  Capture *c = xcalloc(1, sizeof(Capture));
  c->tok = tok;
  c->member = xcalloc(1, sizeof(Member));
  c->member->tok = tok;
  *l->tail = c;
  l->tail = &c->next;
  return c;
}

// Whether d is a variable of a function around the lambda, with nothing but
// other lambdas in between.
static bool reaches(Lambda *l, Decl *d) {
  for (CxxFunc *fn = l->cls->fn; fn;) {
    if (owns(fn, d))
      return true;
    Lambda *up = lambda_of(fn);
    fn = up ? up->cls->fn : NULL;
  }
  return false;
}

static bool is_automatic(Decl *d) {
  return d->kind == D_VAR && (dx(d)->capture || (d->var && d->var->is_local) || is_automatic_binding(d));
}

// Whether the variable's value is known without the variable.
static bool is_known(Decl *d) {
  Obj *o = d->var;
  return !dx(d)->capture && !d->by_ptr && o && (o->cval || (d->is_constexpr && o->is_constant));
}

// Whether d is constant for l because a lambda around l has a copy of it and
// is not mutable.
static bool sees_const(Lambda *l, Decl *d) {
  Lambda *up = lambda_of(l->cls->fn);
  if (!up)
    return false;
  Capture *c = up->captures;
  while (c && c->entity != d && c->var != d)
    c = c->next;
  if (!c && owns(l->cls->fn, d))
    return false;
  if (c ? !c->is_copy : up->mode == T_AND)
    return c ? elem_type(nonref(c->member->ty))->is_const : sees_const(up, d);
  return up->op->ty->is_const;
}

static void capture_variable(Lambda *l, Capture *c, Decl *d, bool by_ref) {
  Type *ty = nonref(d->ty);
  if (by_ref && ty->kind != TY_FUNC && sees_const(l, d))
    ty = cv_type(ty, true, false);
  c->entity = d;
  c->is_copy = !by_ref;
  c->member->ty = by_ref || ty->kind == TY_FUNC ? ref_to(ty, 1) : ty;
}

// The closure, in the body of its operator().
static Node *closure(Token *tok) {
  Node *p = set_cat(var_node(cx.closure, tok), CAT_PRVALUE);
  Type *ty = cx.fn->cls->ty;
  p->ty = pointer_to(cv_type(ty, cx.fn->ty->is_const, false));
  return deref(p, tok);
}

static Node *capture_node(Capture *c, Token *tok) {
  Node *n = field_node(closure(tok), c->member, false, tok);
  n->cxx = xcalloc(1, sizeof(CxxInfo));
  n->cxx->capture = c;
  if (!cx.uneval)
    c->uses++;
  return n;
}

// The capture of the variable d, or of `this` for NULL, which the capture-default
// makes if need be. A variable that is further out is captured by the lambdas
// around l too, and before l does.
static Capture *find_capture(Lambda *l, Decl *d, Token *tok) {
  Capture *c = l->captures;
  while (c && (d ? c->entity != d && c->var != d : !c->is_this))
    c = c->next;
  if (c)
    return c;
  if (!l->mode && !(d && is_known(d)))
    error_tok(tok, d ? "'%s' is not captured" : "'this' is not captured", d ? d->name->s : "");
  if (l->tmpl && l->cls->is_defined) {
    for (c = l->loose; c; c = c->next)
      if (c->entity == d)
        return c;
    c = xcalloc(1, sizeof(Capture));
    c->tok = tok;
    c->member = xcalloc(1, sizeof(Member));
    capture_variable(l, c, d, false);
    c->next = l->loose;
    l->loose = c;
    return c;
  }
  Lambda *up = lambda_of(l->cls->fn);
  if (up && !(d && owns(l->cls->fn, d)))
    find_capture(up, d, tok);
  if (d && dx(d)->anon_field)
    error_tok(tok, "a member of an anonymous union cannot be captured");
  c = add_capture(l, tok);
  c->is_implicit = true;
  if (d) {
    capture_variable(l, c, d, l->mode == T_AND);
  } else {
    c->is_this = true;
    c->member->ty = pointer_to(cv_type(l->this_cls->ty, l->this_cv & 1, l->this_cv & 2));
  }
  return c;
}

void check_captures(CxxFunc *fn) {
  for (Capture *c = lambda_of(fn)->loose; c; c = c->next)
    if (c->uses > 0)
      error_tok(c->tok, "'%s' is not captured", c->entity->name->s);
}

// What a variable of an enclosing function is in the body of a lambda.
Node *captured(Decl *d, Token *tok) {
  Lambda *l = cx.closure ? lambda_of(cx.fn) : NULL;
  if (!l || !is_automatic(d) || !(dx(d)->capture || reaches(l, d)))
    return NULL;
  if (cx.uneval) {
    Capture *c = l->captures;
    while (c && c->entity != d && c->var != d)
      c = c->next;
    return c ? capture_node(c, tok) : NULL;
  }
  return capture_node(find_capture(l, d, tok), tok);
}

// `this` in the body of a lambda.
Node *captured_this(Token *tok) {
  if (cx.uneval)
    return num(0, pointer_to(cv_type(cx.this_cls->ty, cx.this_cv & 1, cx.this_cv & 2)), tok);
  Capture *c = find_capture(lambda_of(cx.fn), NULL, tok);
  Node *n = field_node(closure(tok), c->member, false, tok);
  if (c->is_copy)
    return addr_of(n);
  n->ty = c->member->ty;
  return set_cat(n, CAT_PRVALUE);
}

// n is read. If it is a captured constant, or a part of one, that needs no
// capture: its value is returned.
Node *captured_constant(Node *n) {
  Node *root = n;
  while (root && !(root->cxx && root->cxx->capture))
    root = root->kind == ND_MEMBER || root->kind == ND_DEREF || root->kind == ND_ADDR || root->kind == ND_ADD ||
           root->kind == ND_CAST ? root->lhs : NULL;
  Capture *c = root ? root->cxx->capture : NULL;
  if (!c || !c->entity || !is_known(c->entity))
    return n;
  Decl *d = c->entity;
  Node *v = NULL;
  if (is_ref(d->ty)) {
    Node saved = *root;
    root->kind = ND_DEREF;
    root->lhs = d->var->cval;
    if (!const_value(n, &v))
      v = NULL;
    *root = saved;
  } else if (root == n && d->var->cval) {
    v = dup_node(d->var->cval);
  } else {
    Node saved = *root;
    copy_node(root, new_var_node(d->var, root->tok));
    root->ty = saved.ty;
    if (!const_value(n, &v))
      v = NULL;
    *root = saved;
  }
  if (!v)
    return n;
  c->uses--;
  v = dup_node(v);
  v->tok = n->tok;
  return v;
}

//
// The parts of the expression
//

static bool ends_capture(Token *tok) {
  return is(tok, T_COMMA) || is(tok, T_RBRACKET);
}

// x = e, x(e), x{e}: a variable `auto x = e` that lives in the closure.
static void init_capture(Token **rest, Token *tok, Lambda *l, Scope *names, Node *object) {
  bool by_ref = is(tok, T_AND);
  Token *name = by_ref ? tok->next : tok;
  Decl *d = new_decl(D_VAR, name_of(name), name, names);
  d->ty = by_ref ? ref_to(ty_auto, 1) : ty_auto;
  d->is_tentative_auto = true;
  Capture *c = add_capture(l, name);
  c->var = d;
  c->is_copy = !by_ref;
  c->member->ty = d->ty;
  Node *dst = member_object(object, c->member, name);
  bool is_list;
  c->init = parse_initializer(rest, name->next, dst, &d->ty, &is_list);
  if (!c->init)        // copying an empty object does nothing
    c->init = num_void(name);
  c->member->ty = d->ty;
  dxw(d)->capture = c;
  d->is_tentative_auto = false;
  bind_decl(names, d->name, d);
}

static void capture_named(Lambda *l, Decl *d, bool by_ref, Token *tok) {
  bool own = owns(cx.fn, d);
  if (!own && !reaches(l, d))
    error_tok(tok, "'%s' is a variable of the enclosing function", d->name->s);
  if (dx(d)->anon_field)
    error_tok(tok, "a member of an anonymous union cannot be captured");
  if (!own || dx(d)->capture)
    find_capture(lambda_of(cx.fn), d, tok);
  capture_variable(l, add_capture(l, tok), d, by_ref);
}

static void parse_captures(Token **rest, Token *tok, Lambda *l, Scope *names, Node *object) {
  tok = skip_tok(tok, T_LBRACKET);
  if ((is(tok, T_ASSIGN) || is(tok, T_AND)) && ends_capture(tok->next)) {
    l->mode = tok->val;
    if (!cx.fn && !cx.this_cls)
      error_tok(tok, "a lambda outside of a function cannot have a capture-default");
    tok = tok->next;
    if (is(tok, T_COMMA) && is(tok->next, T_RBRACKET))
      error_tok(tok, "expected a capture");
  } else if (!is(tok, T_RBRACKET)) {
    goto first;
  }
  while (is(tok, T_COMMA)) {
    tok = tok->next;
  first:;
    Token *start = tok;
    bool star = is(tok, T_STAR) && is(tok->next, T_THIS), by_ref = is(tok, T_AND);
    if (star || by_ref)
      tok = tok->next;
    if (is(tok, T_THIS) && !by_ref) {
      if (!cx.this_cls)
        error_tok(tok, "'this' is not available here");
      for (Capture *c = l->captures; c; c = c->next)
        if (c->is_this)
          error_tok(tok, "'this' is captured twice");
      Capture *c = add_capture(l, tok);
      Type *ty = cv_type(cx.this_cls->ty, cx.this_cv & 1, cx.this_cv & 2);
      if (lambda_of(cx.fn) && !cx.this_obj)
        find_capture(lambda_of(cx.fn), NULL, tok);
      c->is_this = true;
      c->is_copy = star;
      c->member->ty = star ? ty : pointer_to(ty);
      tok = tok->next;
      continue;
    }
    if (is(tok, T_ELLIPSIS))
      error_tok(tok, "a pack of captures with initializers is not supported yet");
    if (tok->kind != TK_IDENT)
      error_tok(tok, "expected a capture");
    Name *name = name_of(tok);
    for (Capture *c = l->captures; c; c = c->next)
      if ((c->entity && c->entity->name == name) || (c->var && c->var->name == name))
        error_tok(tok, "'%s' is captured twice", name->s);
    if (is(tok->next, T_ELLIPSIS)) {
      Decl *d = lookup(name, LK_ALL);
      if (!d || d->kind != D_PACK || d->is_type_pack)
        error_tok(tok, "'%s' is no parameter pack", name->s);
      for (int i = 0; i < dx(d)->nelems; i++)
        capture_named(l, dx(d)->elems[i], by_ref, tok);
      tok = tok->next->next;
      continue;
    }
    if (!ends_capture(tok->next)) {
      if (!is(tok->next, T_ASSIGN) && !is(tok->next, T_LPAREN) && !is(tok->next, T_LBRACE))
        error_tok(tok->next, "expected ',' or ']'");
      init_capture(&tok, start, l, names, object);
      continue;
    }
    Decl *d = lookup(name, LK_ALL);
    if (!d)
      error_tok(tok, "'%s' was not declared in this scope", name->s);
    d = real_decl(d);
    if (d->kind != D_VAR)
      error_tok(tok, "'%s' is no variable and cannot be captured", name->s);
    if (is_automatic(d)) {
      capture_named(l, d, by_ref, tok);
    } else {
      diag_tok(tok, DG_WARN, NULL, "'%s' is not a local variable and needs no capture", name->s);
    }
    tok = tok->next;
  }
  *rest = skip_tok(tok, T_RBRACKET);
}

// What is between the captures and the body. The result is operator() without
// a class; its scope is that of the parameters.
static CxxFunc *parse_signature(Token **rest, Token *tok, Token *start) {
  int n = 0;
  bool variadic = false, is_mutable = false, is_consteval = false;
  Param *params = NULL;
  FnPack *packs = NULL;
  Attr attr;
  init_attr(&attr);
  any_attributes(&tok, tok, &attr);
  if (is(tok, T_LPAREN))
    params = parse_params(&tok, tok, &n, &variadic, &packs);
  Type *ty = func_type(ty_auto);
  CxxFunc *fn = new_function(operator_name(T_CALL), start, cx.scope, ty);
  for (;; tok = tok->next) {
    if (is(tok, T_MUTABLE))
      is_mutable = true;
    else if (is(tok, T_CONSTEVAL))
      is_consteval = true;
    else if (!is(tok, T_CONSTEXPR))
      break;
  }
  if (is(tok, T_NOEXCEPT) || is(tok, T_THROW)) {
    fn->has_noexcept_spec = true;
    ty->is_noexcept = is_noexcept_spec(&tok, tok);
  }
  any_attributes(&tok, tok, &attr);
  if (is(tok, T_ARROW))
    ty->return_ty = parse_type_id(&tok, tok->next);
  any_attributes(&tok, tok, &attr);
  if (!is(tok, T_LBRACE))
    error_tok(tok, "expected '{'");
  *rest = tok;
  Type **tail = &ty->params;
  for (int i = 0; i < n; i++) {
    *tail = copy_type(uncv(params[i].ty));
    (*tail)->next = NULL;
    tail = &(*tail)->next;
  }
  ty->is_variadic = variadic;
  ty->is_const = !is_mutable;
  fn->params = params;
  fn->nparams = n;
  fn->packs = packs;
  if (!attr.has_target && cx.fn)     // may use what the function around it may
    attr.isa |= cx.fn->isa;
  set_fn_attr(fn, &attr);
  fn->is_auto = uses_auto(ty->return_ty);
  fn->is_inline = fn->is_defined = fn->is_user_provided = true;
  fn->is_constexpr = opt_cxx_version >= 201703;
  fn->is_consteval = is_consteval;
  return fn;
}

//
// Generic lambdas
//

// Whether the lambda's parameters from the '(' or '<' at tok on make its
// operator() a template.
static bool is_generic(Token *tok) {
  if (is(tok, T_LT))
    return true;
  if (!is(tok, T_LPAREN))
    return false;
  return has_auto_param(tok);
}

// Declares operator() of a generic lambda, whose parameters start at tok, as if
// it were written in the class as
//   template<class A, class... B> auto operator()(A x, B&... y) const {...}
// Returns the token after the lambda-expression.
static Token *declare_generic(Lambda *l, Token *tok, Token **body) {
  Token *start = tok, *own = NULL;
  Attr attr;
  init_attr(&attr);
  if (is(tok, T_LT)) {
    own = tok;
    tok = skip_angles(tok);
    if (!tok)
      error_tok(own, "expected '>'");
    tok = tok->next;
  }
  Token *clause = own && is_requires(tok) ? tok : NULL, *clause_end = NULL;
  if (clause)
    clause_end = tok = skip_requires_clause(tok->next);
  any_attributes(&tok, tok, &attr);
  TokenList head = {.at = start}, sig = {.at = start};
  head.tail = &head.first;
  sig.tail = &sig.first;
  add_id(&head, T_TEMPLATE);
  add_id(&head, T_LT);
  int n = 0;
  if (own) {
    n = own->next != skip_angles(own);
    add_tokens(&head, own->next, skip_angles(own));
  }
  if (is(tok, T_LPAREN)) {
    tok = name_auto_params(&head, &sig, tok, n);
  } else {
    add_id(&sig, T_LPAREN);
    add_id(&sig, T_RPAREN);
  }
  head.at = start;
  add_id(&head, T_GT);
  if (clause)
    add_tokens(&head, clause, clause_end);
  bool is_mutable = false;
  for (; is(tok, T_MUTABLE) || is(tok, T_CONSTEXPR) || is(tok, T_CONSTEVAL); tok = tok->next)
    is_mutable |= is(tok, T_MUTABLE);
  if (!is_mutable)
    add_id(&sig, T_CONST);
  if (opt_cxx_version >= 201703)
    add_id(&head, T_CONSTEXPR);
  add_id(&head, T_AUTO);
  add_id(&head, T_OPERATOR);
  add_id(&head, T_LPAREN);
  add_id(&head, T_RPAREN);
  *head.tail = sig.first;
  *sig.tail = tok;
  while (!is(tok, T_LBRACE)) {
    if (tok->kind == TK_EOF || is(tok, T_SEMI))
      error_tok(start, "expected '{'");
    tok = is(tok, T_LPAREN) || is(tok, T_LBRACKET) ? skip_balanced(tok) : is_requires(tok) ? skip_requires_clause(tok->next) : tok->next;
  }
  *body = tok;
  Cx saved = cx;
  cx.scope = l->cls->scope;
  cx.access = AC_PUBLIC;
  cx.explicit_spec = 0;
  template_declaration(head.first, false);
  cx = saved;
  l->op = declared_here(l->cls->scope, operator_name(T_CALL))->fn;
  l->op->decl->seq = 0;
  l->tmpl = l->op->tmpl;
  parse_pattern(l->tmpl);
  l->op->ty = l->tmpl->pattern;
  return skip_balanced(*body);
}

// Captures what the body from tok to end names of the functions around l.
static void capture_all(Lambda *l, Token *tok, Token *end) {
  for (Token *prev = tok; tok != end; prev = tok, tok = tok->next) {
    if (is(tok, T_THIS)) {
      if (cx.this_cls)
        find_capture(l, NULL, tok);
      continue;
    }
    if (tok->kind != TK_IDENT || is(prev, T_DOT) || is(prev, T_ARROW) || is(prev, T_SCOPE))
      continue;
    Decl *d = lookup(name_of(tok), LK_ALL);
    if (!d || lookup_ambiguous || (d->ty && uses_auto(d->ty)))
      continue;
    bool is_param = false;
    for (int i = 0; i < l->tmpl->npparams; i++)
      is_param |= l->tmpl->pparams[i].name == d->name;
    if (is_param)
      continue;
    if (d->kind == D_PACK && !d->is_type_pack) {
      for (int i = 0; i < dx(d)->nelems; i++)
        if (is_automatic(dx(d)->elems[i]) && (dx(dx(d)->elems[i])->capture || reaches(l, dx(d)->elems[i])))
          find_capture(l, dx(d)->elems[i], tok);
      continue;
    }
    bool is_member = d->scope && d->scope->kind == SC_CLASS && (d->kind == D_FIELD || (d->kind == D_FUNC && !d->fn->is_static));
    d = real_decl(d);
    if (is_member && cx.this_cls && derived_from(cx.this_cls, d->scope->cls))
      find_capture(l, NULL, tok);
    else if (is_automatic(d) && !dx(d)->anon_field && (dx(d)->capture || reaches(l, d)))
      find_capture(l, d, tok);
  }
}

//
// The class
//

// Closures of a function are its own unless other files have the function too.
static bool is_internal(Lambda *l) {
  LambdaContext *x = l->context;
  if (x && x->fn)
    return x->fn->is_internal || !x->fn->cls;
  if (x && x->var && x->var->kind == D_FIELD)
    return x->var->scope->cls->is_internal;
  if (x && x->var)                     // those of static members are numbered across the file
    return x->var->is_internal || x->var->scope->kind == SC_CLASS;
  CxxFunc *fn = cx.fn;
  if (!fn)
    return true;
  while (fn->cls && fn->cls->fn)
    fn = fn->cls->fn;
  return cx.fn->is_internal || fn->is_internal || !fn->is_inline;
}

// The number among names of the closure at tok with the function type ty. It
// keeps the one it got when the same function's tokens were parsed before.
static int closure_number(LocalName **names, Token *tok, Type *ty) {
  char *s = mangle_params(ty);
  Name *name = intern_name(s, strlen(s));
  LocalName *count = NULL;
  for (LocalName *n = *names; n; n = n->next) {
    if (!n->is_closure || n->name != name)
      continue;
    if (n->tok == tok)
      return n->n;
    if (!n->tok)
      count = n;
  }
  if (!count) {
    count = xcalloc(1, sizeof(LocalName));
    count->name = name;
    count->is_closure = true;
    count->next = *names;
    *names = count;
  }
  LocalName *n = xcalloc(1, sizeof(LocalName));
  *n = *count;
  n->tok = tok;
  count->next = n;
  return count->n++;
}

// Whether a '[' behind tok starts a lambda-expression.
static bool starts_lambda(Token *tok) {
  bool operand = tok->kind == TK_IDENT || tok->kind == TK_NUM || tok->kind == TK_STR || is(tok, T_RPAREN) ||
                 is(tok, T_RBRACKET) || is(tok, T_RBRACE) || is(tok, T_THIS) || is(tok, T_DELETE) || is(tok, T_LBRACKET);
  return is(tok->next, T_LBRACKET) && !is(tok->next->next, T_LBRACKET) && !operand;
}

// The body of the lambda-expression that is behind tok, or NULL.
Token *find_lambda_body(Token *tok) {
  if (!starts_lambda(tok))
    return NULL;
  tok = skip_balanced(tok->next);
  while (!is(tok, T_LBRACE)) {
    if (tok->kind == TK_EOF || is(tok, T_SEMI) || is(tok, T_RPAREN) || is(tok, T_COMMA))
      return NULL;
    tok = is(tok, T_LPAREN) || is(tok, T_LBRACKET) ? skip_balanced(tok) : tok->next;
  }
  return tok;
}

typedef struct {
  Token *tok, *body;
  Type *ty;
} Signature;

static void try_signature(void *arg) {
  Signature *s = arg;
  Token *tok = skip_balanced(s->tok);
  cx.scope = new_scope(SC_PARAMS, cx.scope, NULL);
  s->ty = parse_signature(&s->body, tok, s->tok)->ty;
}

// Numbers the closures of the tokens in the order they are written in, where
// they are parsed in another one, or not always.
void number_closures(Token *tok, Token *end) {
  for (Token *t = tok; t != end;) {
    Token *next = t->next;
    bool found = next != end && starts_lambda(t);
    Signature s = {.tok = next};
    t = next;
    if (!found)
      continue;
    Cx saved = cx;
    bool ok = cxx_try(try_signature, &s);
    cx = saved;
    if (!ok)
      continue;
    closure_number(&cx.fn->local_names, next, s.ty);
    t = skip_balanced(s.body);
    if (t == end)
      break;
  }
}

// The body of fn is parsed, perhaps again.
void forget_local_names(CxxFunc *fn) {
  LocalName **p = &fn->local_names;
  while (*p)
    if ((*p)->is_closure)
      p = &(*p)->next;
    else
      *p = (*p)->next;
}

static CxxFunc *closure_member(Lambda *l, Name *name, Type *ty) {
  CxxFunc *fn = new_function(name, l->tok, l->cls->scope, ty);
  fn->is_inline = fn->is_defined = fn->is_user_provided = true;
  fn->is_internal = l->cls->is_internal;
  fn->is_local = l->cls->fn != NULL;
  fn->is_constexpr = l->op->is_constexpr;
  fn->seq = decl_seq;
  add_function(l->cls->scope, fn);
  fn->decl->seq = 0;                   // seen from replayed tokens too
  return fn;
}

// A closure without captures converts to a pointer to a function, which calls
// operator().
static CxxFunc *new_conversion(Lambda *l, CxxFunc *op) {
  ClosureConv *v = xcalloc(1, sizeof(ClosureConv));
  Type *fty = copy_type(op->ty);
  fty->origin = NULL;
  fty->is_const = false;
  v->op = op;
  v->invoker = closure_member(l, intern_name("_FUN", 4), fty);
  v->invoker->is_static = true;
  v->invoker->params = op->params;
  v->invoker->nparams = op->nparams;
  Type *cty = func_type(pointer_to(fty));
  cty->is_const = cty->is_noexcept = true;
  v->conversion = closure_member(l, operator_name(T_CONVERSION), cty);
  v->conversion->is_conversion = true;
  v->next = l->convs;
  l->convs = v;
  return v->conversion;
}

static void add_conversion(Lambda *l) {
  if (!l->captures && !l->mode && !l->op->ty->is_variadic && !l->op->is_consteval && !l->tmpl)
    new_conversion(l, l->op);
}

CxxFunc *generic_conversion(CxxClass *c, Type *to, Token *tok) {
  Lambda *l = c->lambda;
  to = nonref(to);
  if (!l || !l->tmpl || l->captures || l->mode || l->op->is_consteval || to->kind != TY_PTR || to->base->kind != TY_FUNC)
    return NULL;
  Type *fty = copy_type(to->base);
  fty->is_const = l->op->ty->is_const;
  CxxFunc *op = deduce_address(l->op->decl, fty, tok);
  if (!op)
    return NULL;
  for (ClosureConv *v = l->convs; v; v = v->next)
    if (v->op == op)
      return NULL;                     // it is declared
  return new_conversion(l, op);
}

static ClosureConv *conversion_of(CxxFunc *fn) {
  ClosureConv *v = fn->cls->lambda->convs;
  while (v && v->conversion != fn && v->invoker != fn)
    v = v->next;
  return v;
}

CxxFunc *closure_invoker(CxxFunc *conversion) {
  return conversion_of(conversion)->invoker;
}

static void finish_class(Lambda *l) {
  CxxClass *c = l->cls;
  Capture **p = &l->captures;
  while (*p) {
    Capture *x = *p;
    if (x->is_implicit && x->entity && is_known(x->entity) && !l->tmpl) {
      if (x->uses <= 0) {              // only its value was used
        *p = x->next;
        continue;
      }
      if (!l->mode)
        error_tok(x->tok, "'%s' is not captured", x->entity->name->s);
    }
    Decl *d = new_decl(D_FIELD, intern_name("__capture", 9), x->tok, c->scope);
    d->ty = x->member->ty;
    d->member = x->member;
    Field f = {.decl = d, .member = x->member};
    PUSH(c->fields, c->nfields, c->cap_fields, f);
    p = &x->next;
  }
  l->tail = p;
  add_conversion(l);
  c->is_defined = true;
  c->end_seq = decl_seq;
  layout_class(c);
  c->is_parsing = false;
  c->is_aggregate = false;
  // There is no default constructor or assignment, but for C++20 where nothing
  // is captured.
  if (opt_cxx_version >= 202002 && !l->captures && !l->mode)
    return;
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *f = c->funcs[i];
    if ((f->is_ctor && !f->nparams) || f->name->op == T_ASSIGN)
      f->is_deleted = true;
  }
  c->trivial_default = c->trivial_assign = c->trivial_move_assign = false;
  c->has_odd_special = true;
}

// The closure of the lambda-expression: a prvalue whose members are initialized
// in the order of the captures.
static Node *closure_value(Lambda *l, Node *p, Node *object) {
  int n = 0;
  for (Capture *c = l->captures; c; c = c->next)
    n++;
  Node **inits = xcalloc(n + 1, sizeof(Node *)), **objs = xcalloc(n + 1, sizeof(Node *));
  Type **ty = xcalloc(n + 1, sizeof(Type *));
  int i = 0;
  for (Capture *c = l->captures; c; c = c->next, i++) {
    ty[i] = c->member->ty;
    objs[i] = member_object(object, c->member, c->tok);
    if (c->init) {
      inits[i] = c->init;
      c->init = NULL;
      continue;
    }
    Node *dst = member_object(object, c->member, c->tok);
    Node *src = c->is_this ? this_expr(c->tok) : decl_expr(c->entity, c->tok);
    if (c->is_this && c->is_copy)
      src = deref(src, c->tok);
    if (ty[i]->kind == TY_ARRAY)
      inits[i] = copy_array(dst, src, ty[i], false, false, c->tok);
    else if (is_ref(ty[i]) || c->is_this)
      inits[i] = init_copy(dst, ty[i], src, c->tok);
    else
      inits[i] = init_direct(dst, ty[i], &src, 1, c->tok);
  }
  p->cxx->init = init_members(inits, objs, ty, n, l->tok);
  return p;
}

static Lambda *find_reusable(Token *tok) {
  LambdaContext *x = cx.context;
  for (int i = 0; x && i < nreusable; i++) {
    Lambda *l = reusable[i];
    if (l->tok == tok && l->context->var == x->var && l->context->fn == x->fn)
      return l;
  }
  return NULL;
}

Node *lambda_expr(Token **rest, Token *tok) {
  Token *start = tok;
  Lambda *old = find_reusable(tok);
  Lambda *l = xcalloc(1, sizeof(Lambda));
  l->tok = tok;
  l->tail = &l->captures;
  l->context = cx.context;
  l->this_cls = cx.this_cls;
  l->this_cv = cx.this_cv;
  bool generic = is_generic(skip_balanced(tok));
  if (generic)
    l->names = new_scope(SC_TEMPLATE, cx.scope, NULL);
  CxxClass *c = l->cls = new_class(NULL, tok, cx.scope, TY_STRUCT,
                                   generic ? l->names : cx.scope->kind == SC_TEMPLATE ? cx.scope : NULL);
  c->lambda = l;
  c->is_parsing = true;
  c->decl->scope->nunnamed--;          // it has a number of its own kind
  Scope *names = generic ? l->names : new_scope(SC_PARAMS, c->scope, NULL);
  Node *object;
  Node *value = new_prvalue(old ? old->cls->ty : c->ty, tok, &object);
  parse_captures(&tok, tok, l, names, object);
  if (old) {
    // Only the values of the captures are new.
    while (!is(tok, T_LBRACE))
      tok = is(tok, T_LPAREN) ? skip_balanced(tok) : tok->next;
    *rest = skip_balanced(tok);
    Capture *to = old->captures;
    for (Capture *from = l->captures; from; from = from->next, to = to->next)
      if (from->init) {
        to->init = from->init;
        from->member->offset = to->member->offset;
      }
    return closure_value(old, value, object);
  }

  LocalName **counts = closure_context(c->scope) ? &cx.context->names :
                       cx.fn && !cx.context ? &cx.fn->local_names : &loose_names;
  if (generic) {
    c->is_internal = is_internal(l);
    Token *body;
    *rest = declare_generic(l, tok, &body);
    l->number = closure_number(counts, start, l->op->ty);
    if (l->mode)
      capture_all(l, body, *rest);
    finish_class(l);
    if (cx.context)
      PUSH(reusable, nreusable, cap_reusable, l);
    return closure_value(l, value, object);
  }
  Scope *saved = cx.scope;
  cx.scope = new_scope(SC_PARAMS, cx.scope, NULL);
  CxxFunc *op = l->op = parse_signature(&tok, tok, start);
  cx.scope = saved;
  for (int i = 0; i < op->nparams; i++)
    for (Capture *x = l->captures; x && op->params[i].name; x = x->next)
      if ((x->entity ? x->entity : x->var ? x->var : c->decl)->name == op->params[i].name)
        error_tok(op->params[i].tok, "the parameter '%s' is captured too", op->params[i].name->s);
  op->scope = c->scope;
  op->cls = c;
  op->body = tok;
  op->body_scope = names;
  op->seq = cx.seq_limit;
  op->adl_seq = cx.adl_limit;
  op->in_inst = cx.fn ? cx.fn->in_template || cx.fn->in_inst : cx.inst != NULL;
  op->is_local = c->fn != NULL;
  names->fn = op;
  l->number = closure_number(counts, start, op->ty);
  c->is_internal = op->is_internal = is_internal(l);
  add_function(c->scope, op);
  op->decl->seq = 0;
  *rest = skip_balanced(tok);
  ensure_body(op);
  finish_class(l);
  if (cx.context)
    PUSH(reusable, nreusable, cap_reusable, l);
  return closure_value(l, value, object);
}

//
// The function behind the conversion to a pointer
//

// The parameters of the function being parsed as arguments of a call that gets
// the very same objects.
Node **pass_params(CxxFunc *fn, Token *tok) {
  Node **args = xcalloc(fn->nparams + 1, sizeof(Node *));
  for (int i = 0; i < fn->nparams; i++) {
    Node *p = decl_expr(fn->param_decls[i], tok);
    args[i] = is_ref(fn->params[i].ty) || is_class(p->ty) ? p : load(p);
  }
  return args;
}

void lambda_body(CxxFunc *fn) {
  Lambda *l = fn->cls->lambda;
  Token *tok = fn->tok;
  Node *v;
  if (fn->is_conversion) {
    v = load(fn_expr(closure_invoker(fn), tok));
  } else {
    CxxFunc *op = conversion_of(fn)->op;
    use_function(op);
    Node *self = num(0, pointer_to(l->cls->ty), tok);     // not used
    v = make_call(fn_ref(func_obj(op), tok), op->ty, op, self, NULL, pass_params(fn, tok), fn->nparams, tok);
  }
  return_value(v, tok);
}
