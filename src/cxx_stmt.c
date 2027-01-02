// cxx_stmt.c - function bodies, statements and the variables declared in them.
#include "cxx.h"
#include "cxx_parse.h"

// A goto: what it leaves is known when the function ends.
struct Jump {
  Jump *up;
  Node *block;             // the cleanups and the ND_GOTO go here
  Token *label;
  Cleanup *from;
};

static void statement(Token **rest, Token *tok);

//
// Statement lists: cx.stmts is where the next statement goes
//

void push_stmt(Node ***tail, Node *n) {
  **tail = n;
  while (**tail)
    *tail = &(**tail)->next;
}

void push(Node *n) {
  push_stmt(&cx.stmts, n);
}

Node *new_block(Node *stmts, Token *tok) {
  Node *b = new_node(ND_BLOCK, tok);
  b->body = stmts;
  return b;
}

Node *new_if(Node *cond, Node *then, Node *els, Token *tok) {
  Node *n = new_node(ND_IF, tok);
  nxw(n)->cond = cond;
  nxw(n)->then = then;
  nxw(n)->els = els;
  return n;
}

void enter_block(Block *b, Token *tok) {
  b->scope = cx.scope;
  b->stmts = cx.stmts;
  b->cleanups = cx.cleanups;
  b->block = new_block(NULL, tok);
  cx.scope = new_scope(SC_BLOCK, cx.scope, NULL);
  cx.stmts = &b->block->body;
}

Node *leave_block(Block *b) {
  close_scope(b->cleanups);
  cx.scope = b->scope;
  cx.stmts = b->stmts;
  return b->block;
}

// A statement that is part of another one, as a block of its own.
static Node *substatement(Token **rest, Token *tok) {
  Block b;
  enter_block(&b, tok);
  statement(rest, tok);
  return leave_block(&b);
}

// The statement of an if, switch, for or while, which cannot declare the names
// of the condition again.
static Node *controlled(Token **rest, Token *tok) {
  Block b;
  enter_block(&b, tok);
  cx.scope->is_joined = true;
  if (is(skip_attributes(tok), T_LBRACE))
    compound(rest, skip_attributes(tok));
  else
    statement(rest, tok);
  return leave_block(&b);
}

static void push_expr(Node *e, Token *tok) {
  e = finish_expr(e);
  if (e)
    push(expr_stmt(e, tok));
}

// Leaves the cleanups between here and `to`, then goes to the label.
static void push_goto(char *label, Cleanup *to, Token *tok) {
  push(run_cleanups(cx.cleanups, to, false));
  Node *g = new_node(ND_GOTO, tok);
  nxw(g)->unique_label = label;
  push(g);
}

//
// Initializers
//

static bool is_unsized(Type *ty) {
  return ty->kind == TY_ARRAY && ty->array_len < 0;
}

static void set_dst(Node *dst, Type *ty) {
  dst->ty = ty;
  if (dst->kind == ND_VAR && dst->var)
    dst->var->ty = ty;
}

// Initializes dst as `T dst = e` does; *ty gets what it leaves open.
static Node *init_with(Node *dst, Type **ty, Node *e, Token *tok) {
  if (uses_auto(*ty)) {
    Node *copy = copy_bound_array(dst, ty, e, tok);
    if (copy)
      return copy;
    *ty = deduce_auto(*ty, e, tok);
    set_dst(dst, *ty);
  }
  if (is_unsized(*ty)) {
    Node *list = e;
    if (e->kind != ND_CXX_LIST) {
      list = new_node(ND_CXX_LIST, tok);
      list->ty = ty_void;
      list->cxx = xcalloc(1, sizeof(CxxInfo));
      list->cxx->elems = xcalloc(1, sizeof(Node *));
      list->cxx->elems[0] = e;
      list->cxx->n = 1;
      if (e->tok->kind != TK_STR)
        error_tok(tok, "an array needs a braced list as its initializer");
    }
    Node *n = init_array_list(dst, ty, list, tok);
    set_dst(dst, *ty);
    return n;
  }
  return init_copy(dst, *ty, e, tok);
}

// The initializer at tok, which is '=', '(' or '{' or else the end of the
// declaration, for the object dst of type *ty. Returns a void expression, or
// NULL if there is nothing to do.
Node *parse_initializer(Token **rest, Token *tok, Node *dst, Type **ty, bool *is_list) {
  *is_list = false;
  if (is(tok, T_ASSIGN)) {
    Token *start = tok->next;
    Node *e = parse_init_clause(rest, start);
    *is_list = e->kind == ND_CXX_LIST;
    return init_with(dst, ty, e, start);
  }
  if (is(tok, T_LPAREN) || is(tok, T_LBRACE)) {
    Node **args;
    int n;
    Node *list = NULL;
    if (is(tok, T_LBRACE)) {
      list = braced_list(rest, tok);
      args = list->cxx->elems;
      n = list->cxx->n;
      *is_list = true;
    } else {
      n = parse_args(rest, tok, &args);
    }
    if (placeholder_template(*ty)) {
      *ty = deduce_class(*ty, list ? &list : args, list ? 1 : n, false, tok);
      set_dst(dst, *ty);
    }
    if (uses_auto(*ty)) {
      if (n != 1)
        error_tok(tok, "'auto' needs one initializer");
      return init_with(dst, ty, args[0], args[0]->tok);
    }
    if (is_unsized(*ty)) {
      if (!list && !(n == 1 && args[0]->tok->kind == TK_STR)) {
        if (opt_cxx_version < 202002 || !n)
          error_tok(tok, "an array needs a braced list as its initializer");
        *ty = array_of((*ty)->base, n);
        set_dst(dst, *ty);
        return init_direct(dst, *ty, args, n, tok);
      }
      return init_with(dst, ty, list ? list : args[0], tok);
    }
    if (!list && !n) {                  // of an empty pack: T x(args...)
      if (is(tok->next, T_RPAREN))
        error_tok(tok, "expected an initializer");
      require_complete(*ty, tok);
      return init_value(dst, *ty, tok);
    }
    return list ? init_list(dst, *ty, list, false, tok) : init_direct(dst, *ty, args, n, tok);
  }
  *rest = tok;
  if (placeholder_template(*ty)) {
    *ty = deduce_class(*ty, NULL, 0, false, tok);
    set_dst(dst, *ty);
  }
  if (uses_auto(*ty))
    error_tok(tok, "'auto' needs an initializer");
  if (is_unsized(*ty))
    error_tok(tok, "the size of the array is not known");
  if (is_ref(*ty))
    error_tok(tok, "a reference needs an initializer");
  if (is_const_type(*ty) && !const_default_ok(*ty))
    error_tok(tok, "a const object needs an initializer");
  return init_default(dst, *ty, tok);
}

//
// Local variables
//

int local_discriminator(LocalName **names, Name *name) {
  for (LocalName *l = *names; l; l = l->next)
    if (l->name == name && !l->is_closure)
      return ++l->n;
  LocalName *l = xcalloc(1, sizeof(LocalName));
  l->name = name;
  l->next = *names;
  *names = l;
  return 0;
}

static int num_refs(void) {
  return cur_ref_owner ? cur_ref_owner->refs.len : 0;
}

// The object itself, or for a reference the pointer that it is.
static Node *variable_node(Decl *v) {
  Node *n = var_node(v->var, v->tok);
  if (v->by_ptr)
    n = deref(set_cat(n, CAT_PRVALUE), v->tok);
  n->ty = v->ty;
  return n;
}

// Emits init, the initialization of the new variable v, before which cur_ref_owner
// had nrefs references.
static void initialized(Decl *v, Node *init, bool constant, int nrefs) {
  Obj *o = v->var;
  Type *ty = v->ty;
  Node *pre = NULL;
  extend_temps(false, v, &pre);
  bool scalar = !is_class(ty) && ty->kind != TY_ARRAY;
  if (init && !v->by_ptr && !cx.uneval &&
      (constant || (scalar && ty->is_const && !ty->is_volatile && is_integer(ty)))) {
    Temp *temps = cx.temps;
    bool ok = const_object(o, ty, has_destroyed_temps() ? finish_expr(init) : init);
    cx.temps = temps;
    if (constant && !ok && !is_ref(ty))
      error_tok(v->tok, "the initializer of '%s' is not a constant expression%s", v->name->s, const_failure(v->tok));
    if (ok && scalar && o->cval && o->cval->kind == ND_NUM && !pre) {
      init = assign_node(variable_node(v), dup_node(o->cval));
      if (cur_ref_owner)               // what computed it is not needed
        cur_ref_owner->refs.len = nrefs;
    }
  }
  init = finish_init(comma(pre, init), variable_node(v), ty);
  if (init)
    push(expr_stmt(init, v->tok));
  if (init || needs_destroy(ty))
    push_cleanup(CL_OBJECT, variable_node(v), ty, NULL, v->tok)->is_result = v->by_ptr;
}

// A variable without a name, for the compiler's own use, with the type and
// value of e.
Decl *hidden_variable(Type *ty, Node *e, Token *tok) {
  Decl *v = new_decl(D_VAR, NULL, tok, cx.scope);
  v->var = new_lvar("", ty, tok);
  v->ty = ty;
  Node *dst = variable_node(v);
  int nrefs = num_refs();
  Node *init = init_with(dst, &v->ty, e, tok);
  v->var->ty = v->ty;
  initialized(v, init, false, nrefs);
  return v;
}

// The variable that `return` names everywhere in the function, if there is
// one: it is made in the place of the result.
static Name *result_variable(Token *tok) {
  Name *name = NULL;
  int depth = 0;
  for (;; tok = tok->next) {
    if (tok->kind == TK_EOF)
      return NULL;
    if (is(tok, T_LBRACE)) {
      depth++;
    } else if (is(tok, T_RBRACE)) {
      if (!--depth)
        return name;
    } else if (is(tok, T_RETURN)) {
      Token *t = tok->next;
      if (t->kind != TK_IDENT || !is(t->next, T_SEMI) || (name && name != name_of(t)))
        return NULL;
      name = name_of(t);
    } else if (is(tok->next, T_LBRACKET)) {
      Token *body = find_lambda_body(tok);
      if (body) {                        // up to its last token
        Token *end = skip_balanced(body);
        for (tok = body; tok->next != end;)
          tok = tok->next;
      }
    }
  }
}

static bool is_result(Decl *v) {
  Type *ret = cx.fn->ty->return_ty;
  if (v->name != cx.result_name || !is_class(v->ty) || v->ty->is_volatile || cx.scope != cx.body_scope || cx.sret_used)
    return false;
  if (uses_auto(ret)) {
    if (!returns_by_address(v->ty) || (!is_plain_auto(ret) && ret != ty_decltype_auto))
      return false;
    set_return_type(v->ty);
    ret = cx.fn->ty->return_ty;
  }
  return cx.sret && is_class(ret) && ret->cls == v->ty->cls;
}

static void local_static_variable(Token **rest, Token *tok, Decl *v, Attr *attr, bool constant) {
  dxw(v)->discriminator = local_discriminator(&cx.fn->local_names, v->name);
  CxxFunc *fn = cx.fn;
  while (fn->cls && fn->cls->fn)
    fn = fn->cls->fn;
  v->is_internal = cx.fn->is_internal || fn->is_internal || !(cx.fn->is_inline || fn->is_inline);
  Obj *o = var_obj(v);
  o->is_static = v->is_internal;
  o->is_hidden |= cur_fn->is_hidden;
  o->is_weak = !v->is_internal;
  o->is_tls = v->is_tls;
  o->align = MAX(o->align, attr->align);
  symbol_attributes(o, attr);
  if (attr->asm_name)
    o->asm_name = attr->asm_name;
  Node *n = local_static(v, rest, tok, constant);
  if (n)
    push(n);
}

void check_redeclared(Name *name, Token *tok) {
  Decl *old = declared_here(cx.scope, name);
  for (Scope *sc = cx.scope; !old && sc->is_joined; sc = sc->parent)
    old = declared_here(sc->parent, name);
  if (!old && cx.scope == cx.body_scope)
    old = declared_here(cx.scope->parent, name);     // a parameter
  if (old && !old->is_tag)
    error_tok(tok, "redefinition of '%s'", name->s);
}

// The variable declared by d, whose initializer or end is at tok.
static Decl *local_variable(Token **rest, Token *tok, Spec *s, Declarator *d) {
  Type *ty = d->ty;
  if (ty->kind == TY_VOID && !uses_auto(ty))
    error_tok(d->tok, "variable '%s' has type void", d->name->s);
  if (d->qual || d->name->op)
    error_tok(d->tok, "expected a variable's name");
  check_redeclared(d->name, d->tok);
  if (s->is_constexpr && !is_ref(ty))
    ty = cv_type(ty, true, false);
  Decl *v = new_decl(D_VAR, d->name, d->tok, cx.scope);
  v->ty = ty;
  SET_X(dx, v, bindings, d->bindings);
  v->is_constexpr = s->is_constexpr;
  v->is_tls = s->is_tls;
  bool sized = !uses_auto(ty) && !is_unsized(ty);
  if (sized)
    require_complete(ty, d->tok);
  bind_decl(cx.scope, d->name, v);
  Attr attr = s->attr;
  merge_attributes(&attr, &d->attr);
  if (attr.init_priority)
    error_tok(d->tok, "init_priority is for an object of a class at namespace scope");
  SET_X(dx, v, abi_tags, attr.abi_tags);
  if (s->is_static || s->is_tls) {
    local_static_variable(rest, tok, v, &attr, s->is_constexpr || s->is_constinit);
    return v;
  }
  if (is_result(v)) {
    v->var = cx.sret;
    v->by_ptr = true;
    cx.sret_used = true;
    cx.result = v;
  } else {
    v->var = new_lvar(d->name->s, ty, d->tok);
    v->var->align = MAX(v->var->align, attr.align);
    v->var->is_register = false;
    attr.is_register = s->is_register;
    if (attr.asm_name)
      set_register(v->var, &attr, d->tok);
  }
  Node *dst = variable_node(v);
  v->is_tentative_auto = uses_auto(ty);
  bool is_list;
  bool has_init = is(tok, T_ASSIGN) || is(tok, T_LPAREN) || is(tok, T_LBRACE);
  if (s->is_constexpr && !has_init && !is_class(elem_type(ty)))
    error_tok(d->tok, "a constexpr variable needs an initializer");
  int nrefs = num_refs();
  Node *init = parse_initializer(rest, tok, dst, &v->ty, &is_list);
  v->is_tentative_auto = false;
  if (!v->by_ptr) {
    v->var->ty = v->ty;
    v->var->align = MAX(v->var->align, v->ty->align);
  }
  if (s->is_constexpr && !init && is_class(elem_type(ty)) && ty->size)
    init = zero_object(variable_node(v), d->tok);
  initialized(v, init, s->is_constexpr || s->is_constinit, nrefs);
  return v;
}

// extern int x; in a function names a variable of the namespace.
static void block_extern(Spec *s, Declarator *d) {
  Scope *ns = enclosing_ns(cx.scope);
  Decl *v = declared_here(ns, d->name);
  if (v && v->kind != D_VAR)
    error_tok(d->tok, "redeclaration of '%s' as a different kind of entity", d->name->s);
  if (!v) {
    v = new_decl(D_VAR, d->name, d->tok, ns);
    v->ty = d->ty;
    v->is_tls = s->is_tls;
    v->is_gnu_tls = s->attr.is_tls;
    v->is_hidden = true;
    bind_decl(ns, d->name, v);
    Attr attr = s->attr;
    merge_attributes(&attr, &d->attr);
    SET_X(dx, v, abi_tags, attr.abi_tags);
    Obj *o = var_obj(v);
    symbol_attributes(o, &attr);
    if (attr.asm_name)
      o->asm_name = attr.asm_name;
    o->is_extern = true;
    o->is_tls = s->is_tls;
  }
  Decl *a = new_decl(D_VAR, d->name, d->tok, cx.scope);
  a->ty = v->ty;
  a->target = v;
  bind_decl(cx.scope, d->name, a);
}

static void anonymous_union(Type *ty, Token *tok) {
  Obj *o = new_lvar("", ty, tok);
  for (Decl *d = ty->cls->scope->decls; d; d = d->scope_next) {
    if (d->kind != D_FIELD || !d->name)
      continue;
    check_redeclared(d->name, d->tok);
    Decl *a = new_decl(D_VAR, d->name, d->tok, cx.scope);
    a->ty = d->ty;
    a->var = o;
    dxw(a)->anon_field = d;
    bind_decl(cx.scope, d->name, a);
  }
}

// A declaration in a function, up to its ';'.
static void local_declaration(Token **rest, Token *tok) {
  Token *start = tok;
  Spec s;
  parse_specifiers(&tok, tok, &s, IN_BLOCK);
  if (is(tok, T_SEMI)) {
    if (s.ty && is_class(s.ty) && !s.ty->cls->name && s.defines_type && s.ty->cls->is_union)
      anonymous_union(s.ty, tok);
    *rest = tok->next;
    return;
  }
  if (starts_binding(tok)) {
    Declarator d;
    Decl **names = parse_binding(&tok, tok, &s, &d);
    Decl *v = local_variable(&tok, tok, &s, &d);
    bind_names(names, v);
    *rest = skip_tok(tok, T_SEMI);
    return;
  }
  Type *same = NULL;
  for (;;) {
    Declarator d;
    deduced_auto = NULL;
    parse_declarator(&tok, tok, &d, s.ty, NAMED | MAY_INIT);
    tok = declarator_end(tok, &d);
    if (!s.ty)
      error_tok(start, "a declaration needs a type");
    if (s.is_typedef) {
      declare_typedef(&s, &d, tok);
    } else if (d.ty->kind == TY_FUNC) {
      if (is(tok, T_LBRACE))
        error_tok(tok, "a function cannot be defined in another one");
      declare_function(&s, &d);
    } else if (s.is_extern) {
      block_extern(&s, &d);
    } else {
      local_variable(&tok, tok, &s, &d);
      check_same_auto(&s, &d, &same);
    }
    if (!is(tok, T_COMMA))
      break;
    tok = tok->next;
  }
  *rest = skip_tok(tok, T_SEMI);
}

//
// Conditions
//

// The condition of if, while, for or switch: an expression, or a declaration
// whose variable is the value. The scope and its cleanups are the caller's.
static Node *condition(Token **rest, Token *tok, bool is_switch) {
  Node *e;
  if (starts_declaration(tok)) {
    Spec s;
    Token *start = tok;
    parse_specifiers(&tok, tok, &s, IN_BLOCK);
    Declarator d;
    parse_declarator(&tok, tok, &d, s.ty, NAMED | MAY_INIT);
    if (!is(tok, T_ASSIGN) && !is(tok, T_LBRACE))
      error_tok(tok, "a declaration in a condition needs an initializer");
    Decl *v = local_variable(rest, tok, &s, &d);
    e = decl_expr(v, start);
  } else {
    e = parse_expr(rest, tok);
  }
  if (!is_switch)
    return full_expr_value(contextual_bool(e));
  if (e->kind != ND_CXX_SET && is_class(e->ty)) {
    e = to_builtin(e, WANT_SWITCH, tok);
    if (!e)
      error_tok(tok, "a switch needs an integer");
  }
  e = load(e);
  if (!is_integer(e->ty) || e->ty->mclass)
    error_tok(tok, "a switch needs an integer");
  return full_expr_value(cast(e, e->ty->kind == TY_ENUM && e->ty->is_scoped ? uncv(tx(e->ty)->enum_base) : promote(value_type(e))));
}

// Whether `init; condition` follows the '('.
static bool has_init_statement(Token *tok) {
  for (; !is(tok, T_RPAREN) && tok->kind != TK_EOF; tok = tok->next) {
    if (is(tok, T_SEMI))
      return true;
    if (is(tok, T_LPAREN) || is(tok, T_LBRACE) || is(tok, T_LBRACKET))
      for (Token *end = skip_balanced(tok); tok->next != end;)
        tok = tok->next;
  }
  return false;
}

static void init_statement(Token **rest, Token *tok) {
  if (is(tok, T_SEMI)) {
    *rest = tok->next;
  } else if (is(tok, T_USING) && !is(tok->next, T_NAMESPACE)) {
    *rest = common_declaration(tok);
  } else if (starts_declaration(tok)) {
    local_declaration(rest, tok);
  } else {
    push_expr(discard(parse_expr(&tok, tok)), tok);
    *rest = skip_tok(tok, T_SEMI);
  }
}

static Token *skip_statement(Token *tok) {
  tok = skip_attributes(tok);
  if (is(tok, T_LBRACE))
    return skip_balanced(tok);
  if (is(tok, T_IF)) {
    tok = is(tok->next, T_CONSTEXPR) ? tok->next->next : tok->next;
    tok = skip_statement(skip_balanced(tok));
    return is(tok, T_ELSE) ? skip_statement(tok->next) : tok;
  }
  if (is(tok, T_FOR) || is(tok, T_WHILE) || is(tok, T_SWITCH))
    return skip_statement(skip_balanced(tok->next));
  if (is(tok, T_DO))
    tok = skip_statement(tok->next);
  if (is(tok, T_TRY)) {
    tok = skip_balanced(tok->next);
    while (is(tok, T_CATCH))
      tok = skip_balanced(skip_balanced(tok->next));
    return tok;
  }
  if (tok->kind == TK_IDENT && is(tok->next, T_COLON))
    return skip_statement(tok->next->next);
  bool is_label = is(tok, T_CASE) || is(tok, T_DEFAULT);
  while (!is(tok, T_SEMI) && !(is_label && is(tok, T_COLON))) {
    if (tok->kind == TK_EOF || is(tok, T_RBRACE))
      error_tok(tok, "expected ';'");
    tok = is(tok, T_LPAREN) || is(tok, T_LBRACKET) || is(tok, T_LBRACE) ? skip_balanced(tok) : tok->next;
  }
  return is_label ? skip_statement(tok->next) : tok->next;
}

// if consteval { } else { }, and if !consteval
static void if_consteval(Token **rest, Token *tok, Token *start) {
  bool negated = is(tok, T_NOT);
  tok = negated ? tok->next->next : tok->next;
  Node *branch[2] = {NULL, NULL};
  for (int i = 0; i < 2; i++) {
    if (!is(tok, T_LBRACE) && (i == 0 || !is(tok, T_IF)))
      error_tok(tok, "expected '{' after 'if consteval'");
    cx.immediate += i == negated;
    branch[i] = substatement(&tok, tok);
    cx.immediate -= i == negated;
    if (i || !is(tok, T_ELSE))
      break;
    tok = tok->next;
  }
  // Only constant evaluation sees `init`: consteval functions have no code.
  Node *n = new_if(num(1, ty_bool, start), branch[!negated] ? branch[!negated] : new_block(NULL, start), NULL, start);
  nxw(n)->init = branch[negated] ? branch[negated] : new_block(NULL, start);
  push(n);
  *rest = tok;
}

static void if_statement(Token **rest, Token *tok) {
  Token *start = tok;
  tok = tok->next;
  bool is_constexpr = is(tok, T_CONSTEXPR);
  if (is_constexpr)
    tok = tok->next;
  if (is(tok, T_CONSTEVAL) || (is(tok, T_NOT) && is(tok->next, T_CONSTEVAL))) {
    if_consteval(rest, tok, start);
    return;
  }
  tok = skip_tok(tok, T_LPAREN);
  Block b;
  enter_block(&b, start);
  if (has_init_statement(tok))
    init_statement(&tok, tok);
  Node *c = condition(&tok, tok, false);
  tok = skip_tok(tok, T_RPAREN);
  bool known = is_constexpr;
  int64_t v = known ? const_int(c, "the condition of 'if constexpr'") : 0;
  Node *then, *els = NULL;
  if (known && (cx.fn->in_template || cx.fn->in_inst)) {        // the branch not taken need not be valid
    if (v) {
      push(substatement(&tok, tok));
      if (is(tok, T_ELSE))
        tok = skip_statement(tok->next);
    } else {
      tok = skip_statement(tok);
      if (is(tok, T_ELSE))
        push(substatement(&tok, tok->next));
    }
    push(leave_block(&b));
    *rest = tok;
    return;
  }
  cx.uneval += known && !v;
  then = controlled(&tok, tok);
  cx.uneval -= known && !v;
  if (is(tok, T_ELSE)) {
    cx.uneval += known && v;
    els = controlled(&tok, tok->next);
    cx.uneval -= known && v;
  }
  if (!known)
    push(new_if(c, then, els, start));
  else if (v || els)
    push(v ? then : els);
  push(leave_block(&b));
  *rest = tok;
}

//
// Loops and switch
//

typedef struct {
  char *brk, *cont;
  Cleanup *brk_cleanups, *cont_cleanups;
} LoopState;

static void enter_loop(LoopState *s, Node *n) {
  *s = (LoopState){cx.brk_label, cx.cont_label, cx.brk_cleanups, cx.cont_cleanups};
  cx.brk_label = nxw(n)->brk_label = new_label();
  cx.cont_label = nxw(n)->cont_label = new_label();
  cx.brk_cleanups = cx.cont_cleanups = cx.cleanups;
}

static void leave_loop(LoopState *s) {
  cx.brk_label = s->brk;
  cx.cont_label = s->cont;
  cx.brk_cleanups = s->brk_cleanups;
  cx.cont_cleanups = s->cont_cleanups;
}

// A loop whose condition declares a variable, which lives for one iteration:
// { decl; if (!v) break; body; continue: inc }
static void loop_with_declaration(Token **rest, Token *tok, Node *loop, Token *inc) {
  Block b;
  enter_block(&b, tok);
  cx.scope->is_joined = inc != NULL;
  Node *c = condition(&tok, tok, false);
  Node *stop = new_node(ND_NOT, tok);
  stop->lhs = c;
  stop->ty = ty_bool;
  Block out;
  enter_block(&out, tok);
  push_goto(cx.brk_label, cx.brk_cleanups, tok);
  push(new_if(stop, leave_block(&out), NULL, tok));
  Cleanup *outer = cx.cont_cleanups;
  char *outer_label = cx.cont_label;
  cx.cont_label = new_label();
  cx.cont_cleanups = cx.cleanups;
  if (inc) {
    tok = skip_tok(tok, T_SEMI);
    inc = tok;
    for (int depth = 0; depth || !is(tok, T_RPAREN); tok = tok->next)
      depth += is(tok, T_LPAREN) - is(tok, T_RPAREN);
  }
  tok = skip_tok(tok, T_RPAREN);
  push(controlled(&tok, tok));
  Node *l = new_node(ND_LABEL, tok);
  nxw(l)->unique_label = cx.cont_label;
  l->lhs = new_block(NULL, tok);
  push(l);
  if (inc && !is(inc, T_RPAREN)) {
    Token *end;
    push_expr(discard(parse_expr(&end, inc)), inc);
  }
  cx.cont_label = outer_label;
  cx.cont_cleanups = outer;
  nxw(loop)->then = leave_block(&b);
  *rest = tok;
}

static void while_statement(Token **rest, Token *tok) {
  Token *start = tok;
  Node *n = new_node(ND_FOR, tok);
  tok = skip_tok(tok->next, T_LPAREN);
  LoopState s;
  enter_loop(&s, n);
  if (starts_declaration(tok)) {
    loop_with_declaration(rest, tok, n, NULL);
  } else {
    nxw(n)->cond = condition(&tok, tok, false);
    nxw(n)->then = substatement(rest, skip_tok(tok, T_RPAREN));
  }
  leave_loop(&s);
  n->tok = start;
  push(n);
}

static void do_statement(Token **rest, Token *tok) {
  Node *n = new_node(ND_DO, tok);
  LoopState s;
  enter_loop(&s, n);
  nxw(n)->then = substatement(&tok, tok->next);
  leave_loop(&s);
  if (!is(tok, T_WHILE))
    error_tok(tok, "expected 'while'");
  tok = skip_tok(tok->next, T_LPAREN);
  nxw(n)->cond = full_expr_value(contextual_bool(parse_expr(&tok, tok)));
  *rest = skip_tok(skip_tok(tok, T_RPAREN), T_SEMI);
  push(n);
}

// The ':' of a range-based for whose declaration starts at tok, or NULL.
static Token *range_colon(Token *tok) {
  int questions = 0;
  for (; !is(tok, T_SEMI) && !is(tok, T_RPAREN) && tok->kind != TK_EOF; tok = tok->next) {
    if (is(tok, T_QUESTION))
      questions++;
    if (is(tok, T_COLON) && !questions--)
      return tok;
    if (is(tok, T_LPAREN) || is(tok, T_LBRACE) || is(tok, T_LBRACKET))
      for (Token *end = skip_balanced(tok); tok->next != end;)
        tok = tok->next;
  }
  return NULL;
}

static Node *range_end(Node *range, Name *name, Token *tok) {
  Node *arg = copy_glvalue(range);
  Decl *set = adl_lookup(name, &arg, 1, NULL);
  if (!set)
    error_tok(tok, "'%s' is no range: it has no '%s'", cxx_type_str(range->ty), name->s);
  return call_function(overload(set, NULL, NULL, &arg, 1, false, tok, false), NULL, &arg, 1, true, tok);
}

static void range_for(Token **rest, Token *tok, Token *colon, Token *start) {
  // auto &&range = e; auto i = begin, last = end;
  Token *at = colon->next;
  Token *t;
  Node *e = parse_init_clause(&t, at);
  t = skip_tok(t, T_RPAREN);
  if (e->kind == ND_CXX_SET)
    e = load(e);
  Decl *rv = hidden_variable(e->kind == ND_CXX_LIST ? ty_auto : ref_to(e->ty, cat_of(e) == CAT_LVALUE ? 1 : 2), e, at);
  Node *range = decl_expr(rv, at);
  Type *ty = range->ty;
  Name *b_name = intern_name("begin", 5), *e_name = intern_name("end", 3);
  bool members = false;
  if (ty->kind == TY_ARRAY) {
    if (ty->array_len < 0)
      error_tok(at, "the size of the array is not known");
  } else {
    if (!is_class(ty))
      error_tok(at, "'%s' is no range", cxx_type_str(ty));
    require_complete(ty, at);
    members = lookup_class(ty->cls, b_name, LK_ALL) && lookup_class(ty->cls, e_name, LK_ALL);
  }
  // Each is a full expression, with temporaries of its own.
  Node *e1 = ty->kind == TY_ARRAY ? load(copy_glvalue(range))
             : members ? call_member(copy_glvalue(range), b_name, NULL, 0, at) : range_end(range, b_name, at);
  Decl *i = hidden_variable(ty_auto, e1, at);
  Node *e2 = ty->kind == TY_ARRAY ? arith(T_PLUS, load(range), num(ty->array_len, ty_intptr, at), at)
             : members ? call_member(range, e_name, NULL, 0, at) : range_end(range, e_name, at);
  Decl *stop = hidden_variable(ty_auto, e2, at);

  Node *n = new_node(ND_FOR, start);
  LoopState s;
  enter_loop(&s, n);
  nxw(n)->cond = full_expr_value(contextual_bool(binary_op(T_NE, decl_expr(i, at), decl_expr(stop, at), at)));
  nxw(n)->inc = finish_expr(discard(unary_op(T_INC, decl_expr(i, at), false, at)));
  Block b;
  enter_block(&b, start);
  Spec sp;
  parse_specifiers(&tok, tok, &sp, IN_BLOCK);
  Declarator d;
  Decl **names = NULL;
  if (starts_binding(tok))
    names = parse_binding(&tok, tok, &sp, &d);
  else
    parse_declarator(&tok, tok, &d, sp.ty, NAMED);
  if (tok != colon || !sp.ty)
    error_tok(tok, "expected ':'");
  Decl *v = new_decl(D_VAR, d.name, d.tok, cx.scope);
  v->ty = d.ty;
  v->var = new_lvar(d.name->s, d.ty, d.tok);
  Node *init = init_with(variable_node(v), &v->ty, unary_op(T_STAR, decl_expr(i, at), false, at), at);
  v->var->ty = v->ty;
  v->var->align = v->ty->align;
  initialized(v, init, false, num_refs());
  bind_decl(cx.scope, d.name, v);
  if (names)
    bind_names(names, v);
  push(controlled(rest, t));
  nxw(n)->then = leave_block(&b);
  leave_loop(&s);
  push(n);
}

static void for_statement(Token **rest, Token *tok) {
  Token *start = tok;
  tok = skip_tok(tok->next, T_LPAREN);
  Block b;
  enter_block(&b, start);
  Token *colon = range_colon(tok);
  if (!colon) {
    init_statement(&tok, tok);
    colon = range_colon(tok);          // for (init; x : range)
  }
  if (colon) {
    range_for(rest, tok, colon, start);
    push(leave_block(&b));
    return;
  }
  Node *n = new_node(ND_FOR, start);
  LoopState s;
  enter_loop(&s, n);
  if (!is(tok, T_SEMI) && starts_declaration(tok)) {
    loop_with_declaration(rest, tok, n, tok);
  } else {
    if (!is(tok, T_SEMI))
      nxw(n)->cond = condition(&tok, tok, false);
    tok = skip_tok(tok, T_SEMI);
    if (!is(tok, T_RPAREN))
      nxw(n)->inc = finish_expr(discard(parse_expr(&tok, tok)));
    nxw(n)->then = controlled(rest, skip_tok(tok, T_RPAREN));
  }
  leave_loop(&s);
  push(n);
  push(leave_block(&b));
}

static void switch_statement(Token **rest, Token *tok) {
  Node *n = new_node(ND_SWITCH, tok);
  tok = skip_tok(tok->next, T_LPAREN);
  Block b;
  enter_block(&b, tok);
  if (has_init_statement(tok))
    init_statement(&tok, tok);
  nxw(n)->cond = condition(&tok, tok, true);
  tok = skip_tok(tok, T_RPAREN);
  Node *saved = cx.switch_node;
  Cleanup *saved_cleanups = cx.switch_cleanups, *saved_brk = cx.brk_cleanups;
  char *saved_label = cx.brk_label;
  cx.switch_node = n;
  cx.switch_cleanups = cx.brk_cleanups = cx.cleanups;
  cx.brk_label = nxw(n)->brk_label = new_label();
  nxw(n)->then = controlled(rest, tok);
  cx.switch_node = saved;
  cx.switch_cleanups = saved_cleanups;
  cx.brk_cleanups = saved_brk;
  cx.brk_label = saved_label;
  push(n);
  push(leave_block(&b));
}

static void case_label(Token **rest, Token *tok) {
  if (!cx.switch_node)
    error_tok(tok, "'%.*s' outside of a switch", tok->len, tok->loc);
  Node *n = new_node(ND_CASE, tok);
  nxw(n)->unique_label = nxw(n)->label = new_label();
  if (cx.cleanups != cx.switch_cleanups)
    error_tok(tok, "the jump to this label passes the initialization of a variable");
  if (is(tok, T_CASE)) {
    Type *to = nx(cx.switch_node)->cond->ty;
    nxw(n)->begin = nxw(n)->end = truncate_int(parse_const_int(&tok, tok->next, NULL), to);
    if (is(tok, T_ELLIPSIS))
      nxw(n)->end = truncate_int(parse_const_int(&tok, tok->next, NULL), to);
    for (Node *c = nx(cx.switch_node)->case_next; c; c = nx(c)->case_next)
      if (nx(c)->begin <= nx(n)->end && nx(n)->begin <= nx(c)->end)
        error_tok(n->tok, "duplicate case value");
    nxw(n)->case_next = nx(cx.switch_node)->case_next;
    nxw(cx.switch_node)->case_next = n;
  } else {
    if (nx(cx.switch_node)->default_case)
      error_tok(tok, "more than one default label in a switch");
    nxw(cx.switch_node)->default_case = n;
    tok = tok->next;
  }
  *rest = skip_tok(tok, T_COLON);
  n->lhs = new_block(NULL, n->tok);
  push(n);
}

//
// Jumps
//

static void label(Token **rest, Token *tok) {
  char *name = name_of(tok)->s;
  if (hashmap_get(&cur_labels, name))
    error_tok(tok, "label '%s' is defined twice", name);
  Node *n = new_node(ND_LABEL, tok);
  nxw(n)->label = name;
  nxw(n)->unique_label = new_label();
  n->lhs = new_block(NULL, tok);
  n->cxx = xcalloc(1, sizeof(CxxInfo));
  n->cxx->cleanups = cx.cleanups;
  hashmap_put(&cur_labels, name, n);
  push(n);
  *rest = skip_attributes(tok->next->next);
}

static void goto_statement(Token **rest, Token *tok) {
  if (is(tok->next, T_STAR)) {
    Node *n = new_node(ND_GOTO_EXPR, tok);
    n->lhs = full_expr_value(load(parse_expr(&tok, tok->next->next)));
    push(n);
  } else {
    if (tok->next->kind != TK_IDENT)
      error_tok(tok->next, "expected a label");
    Jump *j = xcalloc(1, sizeof(Jump));
    j->up = cx.jumps;
    j->label = tok->next;
    j->from = cx.cleanups;
    j->block = new_block(NULL, tok);
    cx.jumps = j;
    push(j->block);
    tok = tok->next->next;
  }
  *rest = skip_tok(tok, T_SEMI);
}

static void resolve_jumps(void) {
  for (Jump *j = cx.jumps; j; j = j->up) {
    Node *l = hashmap_get(&cur_labels, name_of(j->label)->s);
    if (!l)
      error_tok(j->label, "use of undeclared label '%s'", name_of(j->label)->s);
    Cleanup *to = j->from;
    while (to && to != l->cxx->cleanups)
      to = to->up;
    if (to != l->cxx->cleanups)
      error_tok(j->label, "the jump to '%s' passes the initialization of a variable", name_of(j->label)->s);
    Node *g = new_node(ND_GOTO, j->label);
    nxw(g)->label = nx(l)->label;
    nxw(g)->unique_label = nx(l)->unique_label;
    Node **tail = &j->block->body;
    j->block->nothrow = false;           // may_throw() has seen it empty
    push_stmt(&tail, run_cleanups(j->from, to, false));
    push_stmt(&tail, g);
  }
  resolve_gotos();              // of asm statements, and addresses of labels
}

//
// return
//

// The function's return type is found by its first return statement.
void set_return_type(Type *ty) {
  CxxFunc *fn = cx.fn;
  if (is_class(ty))
    require_complete(ty, fn->tok);
  fn->ty->return_ty = uncv(ty);
  Type *low = lowered_type(fn, fn->ty, fn->cls, false);
  cur_fn->ty = low;
  if (low->is_sret) {
    Obj *o = new_lvar("", low->params, fn->tok);
    cur_fn->locals = o->next;
    // It goes to the head of the parameters, which are the tail of the locals.
    Obj **p = &cur_fn->locals;
    while (*p != cur_fn->params)
      p = &(*p)->next;
    o->next = *p;
    *p = o;
    cur_fn->params = o;
    cx.sret = o;
  }
}

// Whether e names a variable of this function that `return` can move from.
bool is_movable(Node *e) {
  Obj *o = e->kind == ND_VAR ? e->var : e->kind == ND_DEREF && e->lhs->kind == ND_VAR && (e->lhs->var->is_by_ptr || e->lhs->var == cx.sret) ? e->lhs->var : NULL;
  return o && o->is_local && !is_ref(e->ty) && !e->ty->is_volatile && e->cat != CAT_XVALUE;
}

// Returns v, a value of the return type, where nothing is left to undo.
void return_value(Node *v, Token *tok) {
  Type *ret = cx.fn->ty->return_ty;
  Node *n = new_node(ND_RETURN, tok);
  if (ret->kind == TY_VOID) {
    push_expr(v, tok);
  } else if (returns_by_address(ret)) {
    push_expr(init_from_prvalue(deref(set_cat(var_node(cx.sret, tok), CAT_PRVALUE), tok), as_prvalue(v)), tok);
    n->lhs = set_cat(var_node(cx.sret, tok), CAT_PRVALUE);
  } else if (is_ref(ret)) {
    n->lhs = retype(addr_of(v), ret);
  } else {
    if (is_class(ret))
      v = class_value(v);
    cx.temps = NULL;
    if (cur_fn->ty->return_ty->kind == TY_VOID)
      push(expr_stmt(v, tok));
    else
      n->lhs = v;
  }
  push(n);
}

static void return_statement(Token **rest, Token *tok) {
  Token *start = tok;
  CxxFunc *fn = cx.fn;
  Node *e = NULL;
  tok = tok->next;
  if (!is(tok, T_SEMI))
    e = is(tok, T_LBRACE) ? braced_list(&tok, tok) : parse_expr(&tok, tok);
  *rest = skip_tok(tok, T_SEMI);
  bool no_type = fn->is_ctor || fn->is_dtor;
  if (fn->is_auto) {
    Type *t = !e ? ty_void : e->kind != ND_CXX_SET && e->kind != ND_CXX_LIST && e->ty->kind == TY_VOID
                                 ? ty_void : deduce_auto(cx.declared_ret, e, start->next);
    if (uses_auto(fn->ty->return_ty))
      set_return_type(t);
    else if (!same_type(uncv(t), fn->ty->return_ty))
      error_tok(start, "the return type is deduced as '%s' and as '%s'", cxx_type_str(fn->ty->return_ty), cxx_type_str(t));
  }
  Type *ret = fn->ty->return_ty;
  Node *n = new_node(ND_RETURN, start);
  if (no_type || ret->kind == TY_VOID) {
    if (e) {
      if (e->kind == ND_CXX_LIST || e->ty->kind != TY_VOID || e->kind == ND_CXX_SET || no_type)
        error_tok(start, "a function without a result returns a value");
      push_expr(e, start);
    }
    if (cx.rethrows) {
      if (fn->is_ctor)
        error_tok(start, "return in a handler of a constructor");
      push(expr_stmt(call_runtime("__cxa_rethrow", ty_void, NULL, start), start));
      return;
    }
    push(run_cleanups(cx.cleanups, cx.body_cleanups, true));
    if (cx.end_label) {
      n->kind = ND_GOTO;
      nxw(n)->unique_label = cx.end_label;
    }
    push(n);
    return;
  }
  if (!e)
    error_tok(start, "the function returns '%s'", cxx_type_str(ret));

  char *what = "a return statement";
  if (is_class(ret)) {
    require_complete(ret, start);
    bool by_address = returns_by_address(ret);
    if (cx.result && e->kind == ND_DEREF && e->lhs->kind == ND_VAR && e->lhs->var == cx.sret) {
      cx.temps = NULL;                  // the result is there already
    } else {
      if (is_movable(e)) {
        Node *m = dup_node(e);
        m->cat = CAT_XVALUE;
        if (m->kind == ND_VAR)
          m->ty = e->ty;
        if (converts(m, ret))
          e = m;
      }
      if (!by_address && !cx.cleanups && e->kind != ND_CXX_LIST) {
        Node *v = class_value(convert(e, ret, what, start));
        if (!cx.temps || !has_destroyed_temps()) {
          cx.temps = NULL;
          if (cur_fn->ty->return_ty->kind == TY_VOID) {
            if (has_effects(v))
              push(expr_stmt(v, start));
          } else {
            n->lhs = v;
          }
          push(n);
          return;
        }
        Obj *t = plain_temp(ret, start);
        push_expr(assign_node(var_node(t, start), v), start);
        n->lhs = set_cat(var_node(t, start), CAT_PRVALUE);
        push(n);
        return;
      }
      Obj *t = by_address && !cx.sret_used ? NULL : plain_temp(ret, start);
      Node *dst = t ? var_node(t, start) : deref(set_cat(var_node(cx.sret, start), CAT_PRVALUE), start);
      Node *undo = needs_destroy(ret) ? copy_glvalue(dst) : NULL;
      e = finish_init(init_copy(dst, ret, e, start), dst, ret);
      if (e)
        push(expr_stmt(e, start));
      Node *leave = run_cleanups(cx.cleanups, NULL, !by_address || !t);
      Node *all = new_block(leave, start);
      if (undo && unwinding() && may_throw(all))       // destroys the result too
        leave = cleanup_try(all, expr_stmt(destroy(undo, ret, start), start), start);
      push(leave);
      if (!by_address) {
        if (cur_fn->ty->return_ty->kind != TY_VOID)
          n->lhs = set_cat(var_node(t, start), CAT_PRVALUE);
        push(n);
        return;
      }
      if (t) {                          // another variable has been in the result's place
        Node *src = set_cat(var_node(t, start), CAT_XVALUE);
        push_expr(init_copy(deref(set_cat(var_node(cx.sret, start), CAT_PRVALUE), start), ret, src, start), start);
        Node *d = destroy(var_node(t, start), ret, start);
        if (d)
          push(expr_stmt(d, start));
      }
      n->lhs = set_cat(var_node(cx.sret, start), CAT_PRVALUE);
      push(n);
      return;
    }
    push(run_cleanups(cx.cleanups, NULL, true));
    n->lhs = set_cat(var_node(cx.sret, start), CAT_PRVALUE);
    push(n);
    return;
  }
  Node *v;
  if (e->kind == ND_CXX_LIST) {
    Obj *t = plain_temp(ret, start);
    push_expr(init_list(var_node(t, start), ret, e, true, start), start);
    v = set_cat(var_node(t, start), CAT_PRVALUE);
  } else {
    v = convert(e, ret, what, start);
    if (is_ref(ret))
      v = retype(addr_of(v), ret);
  }
  v = full_expr_value(v);
  bool any = false;
  for (Cleanup *c = cx.cleanups; c; c = c->up)
    any |= is_active(c);
  if (any && v->kind != ND_NUM) {
    Obj *t = plain_temp(uncv(v->ty), start);
    push(expr_stmt(assign_node(var_node(t, start), v), start));
    v = set_cat(var_node(t, start), CAT_PRVALUE);
    v->ty = ret;
  }
  push(run_cleanups(cx.cleanups, NULL, true));
  n->lhs = v;
  push(n);
}

//
// Statements
//

void compound(Token **rest, Token *tok) {
  tok = skip_tok(tok, T_LBRACE);
  while (!is(tok, T_RBRACE)) {
    if (tok->kind == TK_EOF)
      error_tok(tok, "expected '}'");
    statement(&tok, tok);
  }
  *rest = tok->next;
}

static void statement(Token **rest, Token *tok) {
  Token *attributes = tok;     // a declaration needs them
  tok = skip_attributes(tok);
  if (tok->kind == TK_IDENT && is(tok->next, T_COLON)) {
    label(&tok, tok);
    if (is(tok, T_RBRACE))
      *rest = tok;
    else
      statement(rest, tok);
    return;
  }
  Token *start = tok;
  switch (tok->kind <= TK_KEYWORD && tok->kind != TK_IDENT ? tok->val : 0) {
  case T_LBRACE: {
    Block b;
    enter_block(&b, tok);
    compound(rest, tok);
    push(leave_block(&b));
    return;
  }
  case T_SEMI:
    *rest = tok->next;
    return;
  case T_IF:
    if_statement(rest, tok);
    return;
  case T_WHILE:
    while_statement(rest, tok);
    return;
  case T_DO:
    do_statement(rest, tok);
    return;
  case T_FOR:
    for_statement(rest, tok);
    return;
  case T_SWITCH:
    switch_statement(rest, tok);
    return;
  case T_CASE:
  case T_DEFAULT:
    case_label(&tok, tok);
    if (is(tok, T_RBRACE))
      *rest = tok;
    else
      statement(rest, tok);
    return;
  case T_BREAK:
    if (!cx.brk_label)
      error_tok(tok, "break outside of a loop or switch");
    push_goto(cx.brk_label, cx.brk_cleanups, tok);
    *rest = skip_tok(tok->next, T_SEMI);
    return;
  case T_CONTINUE:
    if (!cx.cont_label)
      error_tok(tok, "continue outside of a loop");
    push_goto(cx.cont_label, cx.cont_cleanups, tok);
    *rest = skip_tok(tok->next, T_SEMI);
    return;
  case T_RETURN:
    return_statement(rest, tok);
    return;
  case T_GOTO:
    goto_statement(rest, tok);
    return;
  case T_TRY:
    try_statement(rest, tok);
    return;
  case T_ASM:
    push(asm_node(rest, tok));
    return;
  }
  Token *t = common_declaration(tok);
  if (t) {
    *rest = t;
    return;
  }
  if (starts_declaration(tok)) {
    local_declaration(rest, attributes);
    return;
  }
  Node *e = discard(parse_expr(&tok, tok));
  *rest = skip_tok(tok, T_SEMI);
  push_expr(e, start);
}

// The statements of ({ ... }), whose value is that of the last one.
Node *statement_expr_block(Token **rest, Token *tok) {
  Block b;
  enter_block(&b, tok);
  Token *start = tok;
  tok = skip_tok(tok, T_LBRACE);
  while (!is(tok, T_RBRACE)) {
    if (tok->kind == TK_EOF)
      error_tok(tok, "expected '}'");
    Token *end = tok;
    while (!is(end, T_SEMI) && !is(end, T_RBRACE) && end->kind != TK_EOF)
      end = is(end, T_LPAREN) || is(end, T_LBRACE) || is(end, T_LBRACKET) ? skip_balanced(end) : end->next;
    bool last = is(end, T_SEMI) && is(end->next, T_RBRACE) && tok->kind != TK_KEYWORD &&
                !(tok->kind == TK_IDENT && is(tok->next, T_COLON)) && !starts_declaration(tok);
    if (!last) {
      statement(&tok, tok);
      continue;
    }
    Node *e = parse_expr(&tok, tok);
    tok = skip_tok(tok, T_SEMI);
    if (e->kind == ND_CXX_SET || (!is_class(e->ty) && e->ty->kind != TY_VOID)) {
      e = full_expr_value(load(e));
    } else if (is_class(e->ty)) {
      Obj *t = plain_temp(uncv(e->ty), start);
      push_expr(init_copy(var_node(t, start), uncv(e->ty), e, start), start);
      e = set_cat(var_node(t, start), CAT_PRVALUE);
    } else {
      e = finish_expr(e);
    }
    if (cx.cleanups != b.cleanups && e->ty->kind != TY_VOID) {
      Node *pre = NULL;
      e = save_value(e, &pre);
      if (pre)
        push(expr_stmt(pre, start));
      close_scope(b.cleanups);
    }
    push(expr_stmt(e, start));
  }
  *rest = tok->next;
  return leave_block(&b);
}

//
// Function bodies
//

static Obj *new_param(char *name, Type *ty, Token *tok) {
  Type *t = copy_type(ty);
  t->next = NULL;
  return new_lvar(name, t, tok);
}

static bool in_pack(CxxFunc *fn, int i) {
  for (FnPack *p = fn->packs; p; p = p->next)
    if (i >= p->first && i < p->first + p->n)
      return true;
  return false;
}

// Makes the parser's state that of the body of fn, whose code goes to obj.
void begin_function(CxxFunc *fn, Obj *obj) {
  CxxClass *c = fn->is_static ? NULL : fn->cls;
  Instantiation *inst = cx.inst;
  memset(&cx, 0, sizeof(cx));
  cx.inst = inst;
  cx.linkage_c = fn->is_extern_c && strcmp(fn->name->s, "main");       // of functions declared in it
  cx.scope = new_scope(SC_PARAMS, fn->body_scope, NULL);
  cx.scope->fn = fn;
  cx.scope->has_packs = fn->body_scope->has_packs;
  cx.seq_limit = fn->seq ? fn->seq : INT32_MAX;
  cx.adl_limit = fn->in_template ? INT32_MAX : MAX(fn->adl_seq, cx.seq_limit);
  cx.fn = fn;
  cx.declared_ret = fn->ty->return_ty;
  cur_fn = cur_ref_owner = obj;
  memset(&cur_labels, 0, sizeof(cur_labels));
  pending_gotos = NULL;
  forget_local_names(fn);

  Type *ret = fn->ty->return_ty;
  if (is_class(ret) && !ret->cls->is_complete) {       // perhaps declared to return an unknown class
    require_complete(ret, fn->tok);
    obj->ty = lowered_type(fn, fn->ty, fn->cls, (fn->is_ctor || fn->is_dtor) && obj == func_obj(fn));
  }
  // The first parameter is the last to be made.
  fn->param_decls = xcalloc(fn->nparams + 1, sizeof(Decl *));
  bool *dropped = xcalloc(fn->nparams + 1, 1);
  for (int i = fn->nparams - 1; i >= 0; i--) {
    Param *p = &fn->params[i];
    Token *tok = p->tok ? p->tok : fn->tok;
    require_complete(p->ty, tok);
    Decl *d = new_decl(D_VAR, p->name, tok, cx.scope);
    d->ty = p->ty;
    d->is_param = true;
    fn->param_decls[i] = d;
    char *name = p->name ? p->name->s : "";
    if (passes_nothing(p->ty)) {
      dropped[i] = true;
      continue;
    }
    d->by_ptr = is_class(p->ty) && p->ty->cls->by_address;
    d->var = new_param(name, d->by_ptr ? pointer_to(uncv(p->ty)) : p->ty, tok);
    d->var->is_by_ptr = d->by_ptr;
  }
  if ((fn->is_ctor || fn->is_dtor) && obj == func_obj(fn) && c->nvbases)
    cx.vtt = new_param("", pointer_to(pointer_to(ty_void)), fn->tok);
  if (c) {
    cx.this_obj = new_param("this", pointer_to(c->ty), fn->tok);
    cx.this_cls = c;
    cx.this_cv = fn->ty->is_const | fn->ty->is_volatile << 1;
    if (lambda_of(fn)) {
      cx.closure = cx.this_obj;
      cx.this_obj = NULL;
      cx.this_cls = c->lambda->this_cls;
      cx.this_cv = c->lambda->this_cv;
      for (Capture *x = c->lambda->captures; x; x = x->next)
        if (x->is_this && x->is_copy && fn->ty->is_const)
          cx.this_cv |= 1;
    }
  }
  if (returns_by_address(fn->ty->return_ty))
    cx.sret = new_param("", pointer_to(uncv(fn->ty->return_ty)), fn->tok);
  obj->params = obj->locals;
  for (int i = 0; i < fn->nparams; i++) {
    Decl *d = fn->param_decls[i];
    if (dropped[i])
      d->var = new_lvar(d->name ? d->name->s : "", d->ty, d->tok);
    if (d->name && !in_pack(fn, i)) {
      if (declared_here(cx.scope, d->name))
        error_tok(d->tok, "two parameters are called '%s'", d->name->s);
      bind_decl(cx.scope, d->name, d);
    }
  }
  free(dropped);
  for (FnPack *p = fn->packs; p; p = p->next) {
    Decl *d = new_decl(D_PACK, p->name, fn->tok, cx.scope);
    dxw(d)->nelems = p->n;
    dxw(d)->elems = xcalloc(p->n + 1, sizeof(Decl *));
    for (int i = 0; i < p->n; i++) {
      dx(d)->elems[i] = fn->param_decls[p->first + i];
      dx(d)->elems[i]->pack = d;
    }
    cx.scope->has_packs = true;
    if (p->name)
      bind_decl(cx.scope, p->name, d);
  }
  obj->is_function = obj->is_definition = true;
  obj->is_extern = false;
  obj->is_variadic_def = fn->ty->is_variadic;
  obj->tok = fn->tok;
}

// Parses the body into obj. A constructor or destructor has one body for
// whole objects and one for bases if there are virtual bases.
static void function_code(CxxFunc *fn, Obj *obj, bool complete) {
  obj->locals = NULL;
  begin_function(fn, obj);
  Token *tok = fn->body;
  Node *body = new_block(NULL, fn->tok);
  cx.stmts = &body->body;
  cx.scope = new_scope(SC_BLOCK, cx.scope, NULL);
  cx.body_scope = cx.scope;
  if (tok && (returns_by_address(fn->ty->return_ty) || uses_auto(fn->ty->return_ty)))
    cx.result_name = result_variable(tok);
  Node *try = tok && is(tok, T_TRY) ? new_try(new_block(NULL, tok), NULL, tok) : NULL;
  if (try) {
    tok = tok->next;
    cx.stmts = &nx(try)->then->body;
    cx.try_depth++;
  }
  if (fn->is_ctor && !(fn->is_defaulted && fn->nparams)) {
    ctor_prologue(fn, &tok, tok, complete);
  } else if (fn->is_dtor) {
    dtor_prologue(fn, complete);
    cx.body_cleanups = cx.cleanups;
    cx.end_label = new_label();
  }
  if (tok)
    compound(&tok, tok);
  else if (!fn->is_dtor && !(fn->is_ctor && (!fn->nparams || fn->inherited_from)))
    defaulted_body(fn, complete);
  if (fn->is_dtor) {
    close_scope(cx.body_cleanups);
    Node *l = new_node(ND_LABEL, fn->tok);
    nxw(l)->unique_label = cx.end_label;
    l->lhs = new_block(NULL, fn->tok);
    push(l);
  }
  close_scope(NULL);
  if (try) {
    cx.stmts = &body->body;
    cx.scope = cx.scope->parent;
    cx.try_depth--;
    cx.rethrows = fn->is_ctor || fn->is_dtor;
    handlers(&tok, tok, try, cx.rethrows);
    push(try);
  }
  if (cx.closure)
    check_captures(fn);
  if (uses_auto(fn->ty->return_ty))
    set_return_type(ty_void);
  if (fn->is_extern_c && !strcmp(fn->name->s, "main")) {
    Node *r = new_node(ND_RETURN, fn->tok);
    r->lhs = num(0, ty_int, fn->tok);
    push(r);
  }
  resolve_jumps();
  obj->body = fn->ty->is_noexcept ? noexcept_body(body, fn->tok) : body;
}

static void make_alias(Obj *o, Obj *to) {
  o->is_function = o->is_definition = true;
  o->is_extern = false;
  o->alias_target = to->name;
  o->is_hidden = to->is_hidden;
}

// The deleting destructor.
static void deleting_dtor(CxxFunc *fn) {
  Obj *obj = dtor_obj(fn, 0);
  obj->locals = NULL;
  begin_function(fn, obj);
  Token *tok = fn->tok;
  Node *body = new_block(NULL, tok);
  cx.stmts = &body->body;
  Node *self = set_cat(var_node(cx.this_obj, tok), CAT_PRVALUE);
  Node *whole = destroy(deref(self, tok), fn->cls->ty, tok);
#define DELETE() delete_object(fn->cls->ty, set_cat(var_node(cx.this_obj, tok), CAT_PRVALUE), tok)
  if (unwinding() && may_throw(whole))
    whole = try_expr(whole, DELETE(), tok);
  if (whole)
    push(expr_stmt(whole, tok));
  push(expr_stmt(DELETE(), tok));
#undef DELETE
  obj->body = body;
}

void parse_body(CxxFunc *fn) {
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.fn = fn};
  if (fn->in_template)
    push_instantiation(&in, fn->used_at);
  if (fn->isa)
    opt_isa = fn->isa & ~ISA_KNOWN;
  Obj *obj = func_obj(fn);
  function_code(fn, obj, !(fn->is_ctor || fn->is_dtor) || !fn->cls->nvbases);
  if (fn->is_ctor || fn->is_dtor) {
    if (fn->cls->nvbases)
      function_code(fn, fn->is_ctor ? ctor_obj(fn) : dtor_obj(fn, 1), true);
    else if (!fn->is_inline)
      make_alias(variant_obj(fn, fn->is_ctor ? "C1" : "D1"), obj);
  }
  if (fn->is_dtor && fn->is_virtual)
    deleting_dtor(fn);
  fn->is_auto = false;
  restore_state(&saved);
  if (fn->is_virtual)
    virtual_defined(fn);
}
