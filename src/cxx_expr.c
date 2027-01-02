// cxx_expr.c - expressions of C++.
#include "cxx.h"
#include "cxx_parse.h"

static Node *static_cast_to(Node *e, Type *ty, Token *tok);
static Node *reinterpret_cast_to(Node *e, Type *ty, Token *tok);
static Node *downcast(Node *p, int64_t off, Type *ty, Token *tok);
static Node *const_cast_to(Node *e, Type *ty, Token *tok);

static Node *parse_cast(Token **rest, Token *tok);
static Node *parse_unary(Token **rest, Token *tok);
static Node *try_static_cast(Node *e, Type *ty, bool unchecked, Token *tok);
static bool conditional_target(Node *e, Type **ty);

//
// Building nodes
//

static Node *typed(NodeKind kind, Node *lhs, Node *rhs, Type *ty, Token *tok) {
  Node *n = new_node(kind, tok);
  n->lhs = lhs;
  n->rhs = rhs;
  n->ty = ty;
  return n;
}

int cat_of(Node *n) {
  if (n->cat)
    return n->cat;
  switch (n->kind) {
  case ND_VAR:
  case ND_DEREF:
  case ND_CXX_SET:
    return CAT_LVALUE;
  case ND_MEMBER:
  case ND_VELEM:
    return cat_of(n->lhs) == CAT_LVALUE ? CAT_LVALUE : CAT_XVALUE;
  case ND_COMMA:
    return cat_of(n->rhs);
  default:
    return CAT_PRVALUE;
  }
}

Node *set_cat(Node *n, int cat) {
  n->cat = cat;
  return n;
}

Node *num(int64_t v, Type *ty, Token *tok) {
  Node *n = new_node(ND_NUM, tok);
  n->val = v;
  n->ty = ty;
  return n;
}

Node *zero_value(Type *ty, Token *tok) {
  if (ty->kind == TY_STRUCT && ty->mclass)
    return pmf_value(num(0, ty_intptr, tok), 0, ty, tok);
  if (is_complex(ty))
    return new_cast(num(0, ty_int, tok), ty);
  if (is_vector(ty)) {
    Node *z = is_flonum(ty->base) ? new_float_node(0, ty->base, tok) : num(0, ty->base, tok);
    return typed(ND_VSPLAT, z, NULL, uncv(ty), tok);
  }
  return num(ty->mclass ? -1 : 0, uncv(ty), tok);
}

Node *var_node(Obj *var, Token *tok) {
  Node *n = new_var_node(var, tok);
  if (!var->is_local && !cx.uneval && !cx.const_ctx)
    add_ref(var);
  return n;
}

// The function itself, by its lowered type.
Node *fn_ref(Obj *fn, Token *tok) {
  if (fn->fn && fn->fn->is_consteval)    // never emitted
    return new_var_node(fn, tok);
  return var_node(fn, tok);
}

// The function as an lvalue of its C++ type.
Node *fn_expr(CxxFunc *fn, Token *tok) {
  need_type(fn, tok);
  if (fn->is_deleted)
    error_tok(tok, "use of the deleted function '%s'", func_str(fn));
  if (needs_constant_call(fn))
    error_tok(tok, "the address of the consteval function '%s' is not a constant that can be used here", func_str(fn));
  use_function(fn);
  Node *n = fn_ref(func_obj(fn), tok);
  n->ty = fn->ty;
  return n;
}

Node *comma(Node *a, Node *b) {
  if (!a)
    return b;
  if (!b)
    return a;
  if (b->kind == ND_CXX_PRV) {
    b->cxx->init = comma(a, b->cxx->init);
    return b;
  }
  return typed(ND_COMMA, a, b, b->ty, b->tok);
}

Node *deref(Node *p, Token *tok) {
  if (p->kind == ND_ADDR) {
    Node *n = p->lhs;
    if (n->kind != ND_VAR || n->ty == p->ty->base) {
      n->ty = p->ty->base;
      n->cat = CAT_LVALUE;
      return n;
    }
  }
  return typed(ND_DEREF, p, NULL, p->ty->base, tok);
}

Node *addr_of(Node *n) {
  Type *ty = pointer_to(n->ty);
  switch (n->kind) {
  case ND_COMMA: {
    Node *r = addr_of(n->rhs);
    return comma(n->lhs, r);
  }
  case ND_DEREF:
    n->lhs->ty = ty;
    return n->lhs;
  case ND_ASSIGN: {        // a = b as an lvalue
    Node *pre = NULL;
    Node *g = save_glvalue(n, &pre);
    return comma(pre, addr_of(g));
  }
  default:
    return typed(ND_ADDR, n, NULL, ty, n->tok);
  }
}

// n with another type of the same representation.
Node *retype(Node *n, Type *ty) {
  if (n->kind == ND_COMMA)
    n->rhs = retype(n->rhs, ty);
  n->ty = ty;
  return n;
}

// The same object as an lvalue of type ty.
Node *view_as(Node *n, Type *ty) {
  if (n->kind == ND_ASSIGN)
    return typed(ND_DEREF, retype(addr_of(n), pointer_to(ty)), NULL, ty, n->tok);
  return retype(n, ty);
}

Node *cast(Node *n, Type *ty) {
  if (n->ty == ty)
    return n;
  if (n->kind == ND_NUM && !nx(n)->wide && !is_complex(n->ty) && !is_complex(ty) && ty->kind != TY_VOID) {
    bool from_int = is_integer(n->ty) || n->ty->kind == TY_PTR;
    if (from_int && (is_integer(ty) || ty->kind == TY_PTR) && ty->size <= 8 && n->ty->size <= 8)
      return num(ty->kind == TY_PTR ? n->val : truncate_int(n->val, ty), ty, n->tok);
    if (from_int && is_flonum(ty) && n->ty->size <= 8)
      return new_float_node(round_fp(n->ty->is_unsigned ? (long double)(uint64_t)n->val : (long double)n->val, ty), ty, n->tok);
    if (is_flonum(n->ty) && is_flonum(ty) && ty->size >= n->ty->size)
      return new_float_node(nx(n)->fval, ty, n->tok);
  }
  if (is_complex(ty) || is_complex(n->ty))
    return new_cast(n, ty);
  if (ty->kind == TY_ENUM && tx(ty)->enum_base && tx(ty)->enum_base->kind == TY_BOOL)
    n = cast(n, ty_bool);
  return typed(ND_CAST, n, NULL, ty, n->tok);
}

Node *raw_member(Node *obj, Member *m) {
  Node *n = member_node(obj, m, obj->tok);
  return n;
}

// Member m of the object: a reference member is what it refers to.
Node *field_node(Node *obj, Member *m, bool is_mutable, Token *tok) {
  Node *n = new_node(ND_MEMBER, tok);
  n->lhs = obj;
  n->member = m;
  n->ty = is_ref(m->ty) ? m->ty : cv_type(m->ty, obj->ty->is_const && !is_mutable, obj->ty->is_volatile);
  if (is_ref(m->ty)) {
    n = typed(ND_DEREF, n, NULL, m->ty->base, tok);
    n->cat = CAT_LVALUE;
  }
  return n;
}

bool has_effects(Node *n) {
  if (!n)
    return false;
  switch (n->kind) {
  case ND_NUM:
  case ND_VAR:
    return false;
  case ND_FUNCALL:
  case ND_ASSIGN:
  case ND_STMT_EXPR:
  case ND_ASM:
  case ND_CAS:
  case ND_EXCH:
  case ND_ATOMIC_RMW:
  case ND_ATOMIC_STORE:
  case ND_FENCE:
  case ND_VA_START:
  case ND_VA_ARG:
  case ND_VA_COPY:
  case ND_MEMZERO:
  case ND_BUILTIN:
  case ND_ALLOCA:
    return true;
  case ND_CXX_PRV:
    return true;
  default:
    return has_effects(n->lhs) || has_effects(n->rhs) || has_effects(nx(n)->cond) || has_effects(nx(n)->then) ||
           has_effects(nx(n)->els);
  }
}

// Whether n can be copied and evaluated again.
static bool is_simple(Node *n) {
  switch (n->kind) {
  case ND_VAR:
  case ND_NUM:
    return true;
  case ND_MEMBER:
  case ND_ADDR:
  case ND_CAST:
    return is_simple(n->lhs);
  case ND_DEREF:
    return n->lhs->kind == ND_VAR ? n->lhs->var && n->lhs->var->is_local : is_simple(n->lhs);
  case ND_ADD:
    return is_simple(n->lhs) && n->rhs->kind == ND_NUM;
  default:
    return false;
  }
}

Node *copy_glvalue(Node *n) {
  Node *c = dup_node(n);
  if (is_hole(n)) {
    c->next = n->cxx->dests;
    n->cxx->dests = c;
    return c;
  }
  if (n->kind == ND_VAR && !n->var->is_local && !cx.uneval)
    add_ref(n->var);
  if (n->lhs)
    c->lhs = copy_glvalue(n->lhs);
  if (n->rhs)
    c->rhs = copy_glvalue(n->rhs);
  return c;
}

// Makes the glvalue n usable more than once (through copy_glvalue); what has
// to be done before goes to *pre.
Node *save_glvalue(Node *n, Node **pre) {
  if (n->kind == ND_COMMA) {
    *pre = comma(*pre, n->lhs);
    return save_glvalue(n->rhs, pre);
  }
  if (is_simple(n))
    return n;
  if (n->kind == ND_ASSIGN) {
    Node *g = save_glvalue(n->lhs, pre);
    n->lhs = copy_glvalue(g);
    n->cat = CAT_PRVALUE;
    *pre = comma(*pre, n);
    return g;
  }
  if (n->kind == ND_MEMBER) {
    n->lhs = save_glvalue(n->lhs, pre);
    return n;
  }
  if (n->kind == ND_VELEM) {
    n->lhs = save_glvalue(n->lhs, pre);
    n->rhs = save_value(n->rhs, pre);
    return n;
  }
  Type *ty = n->ty;
  int cat = cat_of(n);
  Obj *p = plain_temp(pointer_to(ty), n->tok);
  *pre = comma(*pre, assign_node(var_node(p, n->tok), addr_of(n)));
  Node *r = typed(ND_DEREF, var_node(p, n->tok), NULL, ty, n->tok);
  r->cat = cat;
  return r;
}

Node *save_value(Node *n, Node **pre) {
  if (n->kind == ND_NUM)
    return n;
  Obj *t = plain_temp(uncv(n->ty), n->tok);
  *pre = comma(*pre, assign_node(var_node(t, n->tok), n));
  return set_cat(var_node(t, n->tok), CAT_PRVALUE);
}

// A store of an already converted value: an lvalue in C++.
Node *assign_node(Node *dst, Node *val) {
  Node *n = typed(ND_ASSIGN, dst, val, dst->ty, dst->tok);
  n->cat = CAT_LVALUE;
  return n;
}

// A constant whose value was used needs no definition for that.
static void drop_ref(Obj *var) {
  if (var->is_local || cx.uneval || cx.const_ctx || !cur_ref_owner)
    return;
  StringArray *refs = &cur_ref_owner->refs;
  for (int i = refs->len - 1; i >= 0 && i >= refs->len - 16; i--)
    if (refs->data[i] == var->name) {
      refs->len--;
      memmove(refs->data + i, refs->data + i + 1, (refs->len - i) * sizeof(char *));
      return;
    }
}

// The value of a scalar glvalue; arrays and functions become pointers.
Node *load(Node *n) {
  Type *ty = n->ty;
  if (n->kind == ND_CXX_SET) {
    CxxFunc *fn = single_function(n);
    if (!fn)
      error_tok(n->tok, "an overloaded function is used without a type to choose by");
    if (fn->cls && !fn->is_static)
      error_tok(n->tok, "invalid use of the member function '%s'", func_str(fn));
    return std_convert(n, pointer_to(fn->ty), n->tok);
  }
  if (n->kind == ND_CXX_LIST)
    error_tok(n->tok, "a braced list is not allowed here");
  if (ty->kind == TY_FUNC)
    return addr_of(n);
  if (ty->kind == TY_ARRAY) {
    Node *a = addr_of(n->kind == ND_CXX_PRV ? materialize(n) : n);
    return retype(a, pointer_to(ty->base));
  }
  if (cat_of(n) == CAT_PRVALUE)
    return n;
  if (is_class(ty))
    return n;
  if (cx.closure) {
    Node *v = captured_constant(n);
    if (v != n)
      return v;
  }
  if (n->kind == ND_COMMA) {
    n->rhs = load(n->rhs);
    n->ty = n->rhs->ty;
    n->cat = CAT_PRVALUE;
    return n;
  }
  if (n->kind == ND_VAR && n->var->cval) {
    if (n->var->cval->kind == ND_NUM)
      drop_ref(n->var);
    Node *c = dup_node(n->var->cval);
    c->tok = n->tok;
    // A reference may have become a pointer to the first element.
    return ty->kind == TY_PTR ? set_cat(retype(c, uncv(ty)), CAT_PRVALUE) : c;
  }
  if (ty->kind == TY_VOID)
    return n;
  if (ty->size < 0 || ty->array_len == INCOMPLETE_TAG)
    error_tok(n->tok, "a value of the incomplete type '%s'", cxx_type_str(ty));
  if (ty->is_nullptr)
    return has_effects(n) ? comma(n, num(0, ty_nullptr, n->tok)) : num(0, ty_nullptr, n->tok);
  n->cat = CAT_PRVALUE;
  if (ty->is_volatile)
    return typed(ND_CAST, n, NULL, uncv(ty), n->tok);
  if (ty->is_const)
    n->ty = uncv(ty);
  return n;
}

Node *this_expr(Token *tok) {
  if (!cx.this_obj && !cx.this_cls)
    error_tok(tok, "'this' is not available here");
  if (!cx.this_obj && cx.closure)
    return captured_this(tok);
  Type *ty = pointer_to(cv_type(cx.this_cls->ty, cx.this_cv & 1, cx.this_cv & 2));
  if (!cx.this_obj) {           // in a declaration: only its type matters
    Node *z = num(0, ty, tok);
    return z;
  }
  Node *n = var_node(cx.this_obj, tok);
  n->ty = ty;
  n->cat = CAT_PRVALUE;
  return n;
}

//
// Literals
//

static Node *string_literal(Token **rest, Token *tok) {
  Token *first = tok, *suffix = NULL;
  for (Token *t = tok; t->kind == TK_STR; t = t->next)
    if (t->loc[t->len - 1] != '"')
      suffix = t;
  Token *t = concat_strings(rest, tok);
  Type *elem = cv_type(t->ty->base, true, false);
  Node *n = string_node(t);
  n->var->is_definition = false;      // emitted if something that is refers to it
  n->var->emit_on_use = true;
  if (!cx.uneval)
    add_ref(n->var);
  n->ty = n->var->ty = array_of(elem, t->ty->array_len);
  n->tok = first;
  if (!suffix)
    return n;
  int len = 0;
  while (suffix->loc[suffix->len - 1 - len] != '"')
    len++;
  char *s = format("operator\"\"%.*s", len, suffix->loc + suffix->len - len);
  Decl *d = lookup(intern_name(s, strlen(s)), LK_ALL);
  if (!d)
    error_tok(first, "no literal operator for the suffix '%s'", s + 10);
  Node *args[] = {n, num(t->ty->array_len - 1, ty_uintptr, first)};
  CxxFunc *fn = overload(d, NULL, NULL, args, 2, false, first, false);
  return call_function(fn, NULL, args, 2, true, first);
}

// 1.0i as a constant of a complex type, where <complex> declares no operator
// for it.
static Node *imaginary_literal(Token *tok, bool fp) {
  int c = tok->str[1];
  Type *ty = fp ? c == 'f' ? ty_float : c == 'l' ? ty_ldouble : ty_double : c == 'l' ? ty_long : tok->ty;
  Node *im = fp ? new_float_node(round_fp(token_fval(tok), ty), ty, tok) : num(tok->val, ty, tok);
  return typed(ND_COMPLEX, cast(num(0, ty_int, tok), ty), im, complex_type(ty), tok);
}

static Node *user_literal(Token *tok) {
  char *s = format("operator\"\"%s", tok->str);
  Decl *d = lookup(intern_name(s, strlen(s)), LK_ALL);
  if (!d && (!strcmp(tok->str, "i") || !strcmp(tok->str, "il") || (!strcmp(tok->str, "if") && is_flonum(tok->ty))))
    return imaginary_literal(tok, is_flonum(tok->ty));
  if (!d)
    error_tok(tok, "no literal operator for the suffix '%s'", tok->str);
  bool is_char = *tok->loc == '\'' || (tok->loc[0] != '.' && !isdigit((unsigned char)*tok->loc));
  Node *arg;
  if (is_char)
    arg = num(tok->val, tok->ty, tok);
  else if (is_flonum(tok->ty))
    arg = new_float_node(token_fval(tok), ty_ldouble, tok);
  else
    arg = num(tok->val, ty_ullong, tok);
  CxxFunc *fn = overload(d, NULL, NULL, &arg, 1, false, tok, true);
  if (!fn && !is_char) {      // a raw literal operator
    Token *t = xcalloc(1, sizeof(Token));
    *t = *tok;
    int n = tok->len - strlen(tok->str);
    t->kind = TK_STR;
    t->str = xstrndup(tok->loc, n);
    t->ty = array_of(ty_char, n + 1);
    arg = string_node(t);
    add_ref(arg->var);
    arg->ty = arg->var->ty = array_of(cv_type(ty_char, true, false), n + 1);
  }
  if (!fn)
    fn = overload(d, NULL, NULL, &arg, 1, false, tok, false);
  return call_function(fn, NULL, &arg, 1, true, tok);
}

//
// Pointers to members
//

// The value {ptr, adj} of pointer to member function type ty.
Node *pmf_value(Node *ptr, int64_t adj, Type *ty, Token *tok) {
  Obj *t = plain_temp(uncv(ty), tok);
  Node *a = assign_node(raw_member(var_node(t, tok), ty->members), ptr);
  Node *b = assign_node(raw_member(var_node(t, tok), ty->members->next), num(adj, ty_intptr, tok));
  return comma(comma(a, b), set_cat(var_node(t, tok), CAT_PRVALUE));
}

int64_t base_offset(CxxClass *c, CxxClass *base, Token *tok) {
  Base *path[32];
  bool ambiguous;
  int n = base_path(c, base, path, 32, &ambiguous);
  int64_t off = 0;
  if (n < 0 || ambiguous)
    error_tok(tok, "'%s' is not an unambiguous base of '%s'", cxx_type_str(base->ty), cxx_type_str(c->ty));
  for (int i = 0; i < n; i++) {
    if (path[i]->is_virtual)
      error_tok(tok, "a pointer to a member of a virtual base cannot be converted");
    off += path[i]->offset;
  }
  return off;
}

Node *member_function_ptr(CxxFunc *fn, Type *ty, Token *tok) {
  if (fn->is_deleted)
    error_tok(tok, "use of the deleted function '%s'", func_str(fn));
  Type *own = member_ptr_to(fn->ty, fn->cls);
  bool arm = target.arch == ARCH_ARM64;
  Node *v;
  if (fn->is_virtual) {
    int64_t off = (int64_t)fn->vindex * ty_intptr->size;
    v = pmf_value(num(arm ? off : off + 1, ty_intptr, tok), arm, own, tok);
  } else {
    use_function(fn);
    v = pmf_value(cast(addr_of(fn_ref(func_obj(fn), tok)), ty_intptr), 0, own, tok);
  }
  return std_convert(v, ty, tok);
}

// The pointer to member as a condition.
Node *member_ptr_truth(Node *e, Token *tok) {
  if (e->ty->kind != TY_STRUCT)
    return arith(T_NE, retype(load(e), ty_intptr), num(-1, ty_intptr, tok), tok);
  Node *pre = NULL;
  Member *m = e->ty->members;
  Node *g = save_glvalue(materialize(e), &pre);
  Node *r = arith(T_NE, load(raw_member(g, m)), num(0, ty_intptr, tok), tok);
  if (target.arch == ARCH_ARM64) {
    Node *low = arith(T_AND, load(raw_member(copy_glvalue(g), m->next)), num(1, ty_intptr, tok), tok);
    r = typed(ND_LOGOR, r, arith(T_NE, low, num(0, ty_intptr, tok), tok), ty_bool, tok);
  }
  return comma(pre, r);
}

static Node *compare_member_ptrs(int op, Node *a, Node *b, Token *tok) {
  Type *ty = is_null_constant(a) ? b->ty : a->ty;
  if (!is_null_constant(a) && !is_null_constant(b) && a->ty->mclass->cls != b->ty->mclass->cls &&
      derived_from(b->ty->mclass->cls, a->ty->mclass->cls))
    ty = b->ty;
  a = convert(a, uncv(ty), NULL, tok);
  b = convert(b, uncv(ty), NULL, tok);
  if (ty->kind != TY_STRUCT)
    return arith(op, retype(a, ty_intptr), retype(b, ty_intptr), tok);
  Node *pre = NULL;
  Member *m = ty->members;
  a = save_glvalue(materialize(a), &pre);
  b = save_glvalue(materialize(b), &pre);
  Node *ptr = arith(T_EQ, load(raw_member(copy_glvalue(a), m)), load(raw_member(copy_glvalue(b), m)), tok);
  Node *adj = arith(T_EQ, load(raw_member(copy_glvalue(a), m->next)), load(raw_member(copy_glvalue(b), m->next)), tok);
  Node *null = arith(T_EQ, load(raw_member(copy_glvalue(a), m)), num(0, ty_intptr, tok), tok);
  if (target.arch == ARCH_ARM64) {
    Node *both = arith(T_OR, load(raw_member(copy_glvalue(a), m->next)), load(raw_member(copy_glvalue(b), m->next)), tok);
    Node *even = arith(T_EQ, arith(T_AND, both, num(1, ty_intptr, tok), tok), num(0, ty_intptr, tok), tok);
    null = typed(ND_LOGAND, null, even, ty_bool, tok);
  }
  Node *eq = typed(ND_LOGAND, ptr, typed(ND_LOGOR, null, adj, ty_bool, tok), ty_bool, tok);
  return comma(pre, op == T_EQ ? eq : typed(ND_NOT, eq, NULL, ty_bool, tok));
}

// obj.*p and ptr->*p
static Node *member_ptr_access(Node *obj, Node *p, Token *tok) {
  if (is_class(p->ty))
    p = to_builtin(p, WANT_SCALAR, tok);
  if (!p || !p->ty->mclass)
    error_tok(tok, "expected a pointer to a member");
  CxxClass *c = p->ty->mclass->cls;
  if (!is_class(obj->ty) || !derived_from(obj->ty->cls, c))
    error_tok(tok, "'%s' has no members of '%s'", cxx_type_str(obj->ty), cxx_type_str(c->ty));
  bool is_lvalue = cat_of(obj) == CAT_LVALUE;
  obj = upcast(materialize(obj), c, tok, false);
  if (p->ty->kind == TY_STRUCT) {
    Type *fn = p->ty->base;
    if ((fn->ref == 1 && !is_lvalue && !(fn->is_const && !fn->is_volatile)) || (fn->ref == 2 && is_lvalue))
      error_tok(tok, "a '%s' cannot be called on an %s", cxx_type_str(p->ty), is_lvalue ? "lvalue" : "rvalue");
    if (!cv_covers(fn, obj->ty))
      error_tok(tok, "a '%s' cannot be called on a '%s'", cxx_type_str(p->ty), cxx_type_str(obj->ty));
    Node *n = new_node(ND_CXX_SET, tok);
    n->ty = ty_void;
    n->cxx = xcalloc(1, sizeof(CxxInfo));
    n->cxx->object = obj;
    n->cxx->pmf = p;
    return n;
  }
  Type *ty = cv_type(p->ty->base, obj->ty->is_const, obj->ty->is_volatile);
  int cat = cat_of(obj);
  Node *at = typed(ND_ADD, addr_of(obj), retype(load(p), ty_intptr), pointer_to(ty), tok);
  return set_cat(typed(ND_DEREF, at, NULL, ty, tok), cat);
}

//
// Names
//

// An expression for a variable, by its declaration.
Node *decl_expr(Decl *d, Token *tok) {
  if (d->kind == D_PACK)
    error_tok(tok, "the parameter pack '%s' is not expanded", d->name->s);
  d = real_decl(d);
  if (d->kind == D_ENUMERATOR)
    return d->targ ? arg_value(d->targ, tok) : num(d->val, d->ty, tok);
  if (d->kind == D_VAR && (dx(d)->init_tok || (d->in_template && !d->is_defined)) &&
      (!cx.uneval || cx.const_ctx || uses_auto(d->ty) || (d->ty->kind == TY_ARRAY && d->ty->array_len < 0)))
    ensure_static_init(d);
  if (d->is_tentative_auto || (d->ty && uses_auto(d->ty)))
    error_tok(tok, "'%s' is used in its own initializer", d->name->s);
  if (cx.closure && (dx(d)->capture || d->scope->fn != cx.fn)) {
    Node *n = captured(d, tok);
    if (n)
      return n;
  }
  if (dx(d)->binding)
    return binding_expr(d, tok);
  Obj *o = d->var;
  if (dx(d)->anon_field) {
    Node *n = field_node(var_node(o, tok), dx(d)->anon_field->member, false, tok);
    for (Decl *f = dx(d)->anon_field; dx(f)->inner; f = dx(f)->inner)
      n = field_node(n, dx(f)->inner->member, false, tok);
    return n;
  }
  if (!o)
    o = d->is_param ? d->var = new_obj(d->name ? d->name->s : "", d->ty, tok) : var_obj(d);
  if (o->is_local && cx.access_fn && !cx.uneval && !o->cval)
    error_tok(tok, "a default argument cannot use the local variable '%s'", d->name->s);
  if (o->is_local && d->scope->fn != cx.fn && !cx.uneval) {
    if (o->cval)
      return dup_node(o->cval);
    error_tok(tok, "'%s' is a variable of the enclosing function", d->name->s);
  }
  Node *n = d->is_tls ? tls_variable(d, tok) : var_node(o, tok);
  if (is_ref(d->ty) || d->by_ptr) {
    if (o->cval && is_ref(d->ty) && cx.const_ctx)
      n = dup_node(o->cval);
    n = typed(ND_DEREF, n, NULL, nonref(d->ty), tok);
    n->cat = CAT_LVALUE;
    return n;
  }
  n->ty = d->ty;
  return n;
}

Node *function_set(Decl *d, Node *obj, Scope *naming, bool qualified, Token *tok) {
  Node *n = new_node(ND_CXX_SET, tok);
  n->ty = ty_void;
  n->cxx = xcalloc(1, sizeof(CxxInfo));
  n->cxx->set = d;
  n->cxx->object = obj;
  n->cxx->naming = naming;
  n->cxx->qualified = qualified;
  n->cxx->name = d ? d->name : name_of(tok);
  return n;
}

// Member d of the object obj (a glvalue), which was looked up in `naming`.
static Node *member_expr(Node *obj, Decl *d, CxxClass *naming, Token *tok) {
  check_access(d, naming, tok);
  warn_if_deprecated(d, tok);
  Decl *r = real_decl(d);
  if (r->kind != D_FIELD)
    return comma(has_effects(obj) ? obj : NULL, decl_expr(r, tok));
  int cat = cat_of(obj);
  obj = upcast(obj, r->scope->cls, tok, true);
  for (; dx(r)->inner; r = dx(r)->inner)
    obj = field_node(obj, r->member, false, tok);
  Node *n = field_node(obj, r->member, r->is_mutable, tok);
  if (cat != CAT_LVALUE && !is_ref(r->ty))
    n->cat = CAT_XVALUE;
  return n;
}

// Whether `this` can be the object for a member of class c.
static bool this_is(CxxClass *c) {
  return cx.this_cls && derived_from(cx.this_cls, c);
}

// The object of `this` in a lambda, for overload resolution only.
static Node *unknown_this(Token *tok) {
  Type *ty = cv_type(cx.this_cls->ty, cx.this_cv & 1, cx.this_cv & 2);
  Node *n = typed(ND_DEREF, num(0, pointer_to(ty), tok), NULL, ty, tok);
  n->cxx = xcalloc(1, sizeof(CxxInfo));
  n->cxx->is_this = true;
  return n;
}

static Node *named(Decl *d, Scope *naming, bool qualified, Token *tok) {
  if (lookup_ambiguous)
    error_tok(tok, "reference to '%s' is ambiguous", d->name->s);
  CxxClass *nc = naming && naming->kind == SC_CLASS ? naming->cls : NULL;
  if (d->kind == D_PACK)
    error_tok(tok, "the parameter pack '%s' is not expanded", d->name->s);
  if (d->kind == D_FUNC) {
    Node *obj = NULL;
    CxxClass *c = d->scope->kind == SC_CLASS ? d->scope->cls : NULL;
    if (c && this_is(c)) {
      bool all_static = true;
      for (Decl *e = d; e; e = e->next)
        all_static &= e->fn->is_static;
      // Whether a lambda needs `this` depends on the function that is chosen.
      if (!cx.closure || cx.this_obj)
        obj = deref(this_expr(tok), tok);
      else if (!all_static)
        obj = d->next ? unknown_this(tok) : deref(this_expr(tok), tok);
    }
    Node *n = function_set(d, obj, naming, qualified, tok);
    n->cxx->adl = !qualified && !c && d->scope->kind != SC_BLOCK && !d->in_block;
    return n;
  }
  if (d->kind == D_TYPE || d->kind == D_NAMESPACE || d->kind == D_TEMPLATE)
    error_tok(tok, "expected an expression, not the %s '%s'",
              d->kind == D_TYPE ? "type" : d->kind == D_TEMPLATE ? "template" : "namespace", d->name->s);
  if (d->kind == D_FIELD) {
    Decl *r = real_decl(d);
    CxxClass *c = r->scope->cls;
    if (this_is(c))
      return member_expr(deref(this_expr(tok), tok), d, nc ? nc : cx.this_cls, tok);
    if (!cx.uneval)
      error_tok(tok, "'%s' is a member of '%s' and needs an object", d->name->s, cxx_type_str(c->ty));
    return member_expr(deref(num(0, pointer_to(c->ty), tok), tok), d, nc, tok);
  }
  check_access(d, nc, tok);
  warn_if_deprecated(d, tok);
  return decl_expr(d, tok);
}

// T{...} for an array type, whose length the list may give: a temporary.
static Node *array_temp(Type *ty, Node *list, Token *tok) {
  Obj *o = new_lvar("", uncv(ty), tok);
  Node *init = init_array_list(var_node(o, tok), &ty, list, tok);
  o->ty = uncv(ty);
  return set_cat(new_temp(o, ty, init, tok), CAT_XVALUE);
}

// T(...) or T{...} for a simple type.
static Node *c_style_cast(Node *e, Type *ty, Token *tok);

static Node *functional_cast(Token **rest, Token *tok, Type *ty) {
  Token *start = tok;
  Node **args;
  if (is(tok, T_LBRACE)) {
    Node *list = braced_list(rest, tok);
    if (placeholder_template(ty))
      ty = deduce_class(ty, &list, 1, false, start);
    if (uses_auto(ty))
      error_tok(start, "'auto' is not allowed here");
    CxxInfo *x = list->cxx;
    if (ty->kind == TY_ENUM && tx(ty)->is_enum_fixed && x->n == 1 && x->elems[0]->kind != ND_CXX_LIST) {
      Obj *t = plain_temp(uncv(ty), start);
      return comma(init_list(var_node(t, start), ty, list, false, start), load(var_node(t, start)));
    }
    if (ty->kind == TY_ARRAY)
      return array_temp(ty, list, start);
    if (is_ref(ty) || !is_class(ty))
      return is_ref(ty) ? convert(list, ty, NULL, start) : ty->kind == TY_VOID ? num_void(start) : convert(list, ty, NULL, start);
    require_complete(ty, start);
    Node *dest;
    Node *p = new_prvalue(uncv(ty), start, &dest);
    p->cxx->init = init_list(dest, uncv(ty), list, false, start);
    return p;
  }
  int n = parse_args(rest, tok, &args);
  if (placeholder_template(ty))
    ty = deduce_class(ty, args, n, false, start);
  if (n == 1 && !(args[0]->kind == ND_CXX_LIST && is_class(ty)))
    return c_style_cast(args[0], ty, start);
  if (n == 0 && ty->kind == TY_VOID)
    return num_void(start);
  if (is_ref(ty) || (!is_class(ty) && n > 1))
    error_tok(start, "'%s' cannot be initialized with %d values", cxx_type_str(ty), n);
  require_complete(ty, start);
  if (!is_class(ty))
    return zero_value(uncv(ty), start);
  Node *dest;
  Node *p = new_prvalue(uncv(ty), start, &dest);
  p->cxx->init = n ? init_direct(dest, uncv(ty), args, n, start) : init_value(dest, uncv(ty), start);
  return p;
}

Node *num_void(Token *tok) {
  return typed(ND_CAST, num(0, ty_int, tok), NULL, ty_void, tok);
}

static Node *function_name_var(Token *tok, bool pretty) {
  char *s = !cx.fn ? "" : pretty ? pretty_function(cx.fn) : cx.fn->is_dtor ? format("~%s", cx.fn->name->s)
            : cx.fn->is_conversion ? format("operator %s", cxx_type_str(cx.fn->ty->return_ty)) : cx.fn->name->s;
  Obj **var = pretty ? &cx.pretty_str : &cx.func_str;
  if (!*var)
    *var = string_object(s, cv_type(ty_char, true, false), tok);
  return var_node(*var, tok);
}

// __builtin_LINE() and its kin. In a default argument they tell of the call.
static Node *call_site(Name *name, Token *tok) {
  char *what = name->s + strlen("__builtin_");
  Token *at = tok;
  for (DefaultArg *d = cx.defaults; d; d = d->up)
    at = d->call;
  if (!strcmp(what, "LINE"))
    return num(at->line_no, ty_int, tok);
  if (!strcmp(what, "COLUMN"))
    return num(token_column(at), ty_int, tok);
  if (!strcmp(what, "FILE"))
    return load(var_node(string_object(at->filename, cv_type(ty_char, true, false), tok), tok));
  if (!strcmp(what, "FUNCTION") || !strcmp(what, "PRETTY_FUNCTION"))
    return load(function_name_var(tok, *what == 'P'));
  return NULL;
}

static void explicit_args(Node *n, Token **rest, Token *lt);

// A type trait like __is_class(T).
static Node *trait(Token **rest, Token *tok) {
  Token *t = tok->next->next;
  Type **ty = NULL;
  int n = 0, cap = 0;
  bool no_gt = cx.no_gt;
  cx.no_gt = false;
  for (bool first = true; !is(t, T_RPAREN); first = false) {
    if (!first)
      t = skip_tok(t, T_COMMA);
    Expansion x;
    if (cx.scope->has_packs && begin_expansion(&x, t)) {
      Token *start = t;
      while (next_element(&x)) {
        Type *one = parse_type_id(&t, start);
        PUSH(ty, n, cap, one);
      }
      t = x.end;
      continue;
    }
    Type *one = parse_type_id(&t, t);
    PUSH(ty, n, cap, one);
  }
  cx.no_gt = no_gt;
  int64_t v = type_trait(name_of(tok)->trait, ty, n, tok);
  *rest = skip_tok(t, T_RPAREN);
  return num(v, ty_bool, tok);
}

static bool is_trivially_copyable(Type *ty) {
  return type_trait(TR_TRIVIALLY_COPYABLE, &ty, 1, NULL);
}

// __builtin_bit_cast(T, e): the bytes of e as a T.
static Node *bit_cast(Token **rest, Token *open) {
  Token *tok;
  Type *ty = parse_type_id(&tok, open->next);
  Node *e = parse_assign(&tok, skip_tok(tok, T_COMMA));
  *rest = skip_tok(tok, T_RPAREN);
  require_complete(ty, open);
  Node *from = materialize(is_class(e->ty) ? e : load(e));
  if (is_ref(ty) || ty->size != from->ty->size)
    error_tok(open, "__builtin_bit_cast from '%s' to '%s', which has another size", cxx_type_str(e->ty), cxx_type_str(ty));
  if (!is_trivially_copyable(ty) || !is_trivially_copyable(from->ty))
    error_tok(open, "__builtin_bit_cast needs types that are trivially copyable");
  ty = uncv(ty);
  Type *vp = pointer_to(ty_void);
  Node *dest = NULL, *p = NULL;
  Obj *t = NULL;
  if (is_class(ty))
    p = new_prvalue(ty, open, &dest);
  else
    dest = var_node(t = plain_temp(ty, open), open);
  Node *args[] = {retype(addr_of(dest), vp), retype(addr_of(from), vp), num(ty->size, ty_uintptr, open)};
  Node *copy = raw_call(fn_ref(runtime_fn("memcpy", vp, 3, vp, vp, ty_uintptr), open), vp, args, 3, open);
  copy->nothrow = true;
  if (p) {
    p->cxx->init = copy;
    return p;
  }
  return comma(copy, set_cat(var_node(t, open), CAT_PRVALUE));
}

static Node *offset_of(Token **rest, Token *tok) {
  Token *t = skip_tok(tok->next, T_LPAREN);
  Type *ty = parse_type_id(&t, t);
  t = skip_tok(t, T_COMMA);
  require_complete(ty, tok);
  cx.uneval++;
  Node *n = var_node(new_obj("", ty, tok), tok);      // an object to measure
  for (bool first = true; !is(t, T_RPAREN); first = false) {
    if (is(t, T_LBRACKET)) {
      Node *i = parse_expr(&t, t->next);
      t = skip_tok(t, T_RBRACKET);
      n = deref(arith(T_PLUS, load(n), i, t), t);
      continue;
    }
    if (!first)
      t = skip_tok(t, T_DOT);
    Decl *d = t->kind == TK_IDENT && is_class(n->ty) ? lookup_class(n->ty->cls, name_of(t), LK_ALL) : NULL;
    if (!d || real_decl(d)->kind != D_FIELD)
      error_tok(t, "no such member");
    n = member_expr(n, d, n->ty->cls, t);
    t = t->next;
  }
  cx.uneval--;
  *rest = t->next;
  Node *v;
  cx.uneval++;
  if (!const_value(addr_of(n), &v))
    error_tok(tok, "the offset is not a constant");
  cx.uneval--;
  return num(v->kind == ND_ADD ? v->rhs->val : 0, ty_uintptr, tok);
}

// name<arguments>, where the name at tok means the template d.
static Node *template_id(Token **rest, Token *at, Token *lt, Decl *d, Scope *sc) {
  if (d->kind == D_TEMPLATE && d->tmpl->kind == TM_CONCEPT)
    return num(concept_holds(d->tmpl, parse_template_args(rest, lt), at), ty_bool, at);
  if (d->kind == D_TEMPLATE && d->tmpl->kind == TM_VAR) {
    if (lookup_ambiguous)
      error_tok(at, "reference to '%s' is ambiguous", d->name->s);
    check_access(d, sc && sc->kind == SC_CLASS ? sc->cls : NULL, at);
    return decl_expr(variable_specialization(rest, at, d), at);
  }
  Node *n = named(d, sc, sc != NULL, at);
  explicit_args(n, rest, lt);
  return n;
}

// Gives the functions of the set n the template arguments at lt.
static void explicit_args(Node *n, Token **rest, Token *lt) {
  n->cxx->targs = parse_template_args(rest, lt);
  n->cxx->set = with_explicit_args(n->cxx->set, n->cxx->targs);
}

// __builtin_bit_cast(type, e): the bytes of e as an object of another type.
static Node *name_expr(Token **rest, Token *tok) {
  Token *start = tok;
  Scope *sc = NULL;
  if (is(tok, T_SCOPE) || is(tok, T_DECLTYPE) || is_qualified(tok)) {
    sc = nested_name(&tok, tok);
    if (is(tok, T_NEW) || is(tok, T_DELETE)) {
      if (sc != global_ns)
        error_tok(tok, "expected a name");
      return is(tok, T_NEW) ? new_expr(rest, tok, true) : delete_expr(rest, tok, true);
    }
  }
  Name *name;
  Type *conv = NULL;
  Token *at = tok;
  if (is(tok, T_OPERATOR)) {
    name = operator_id(&tok, tok->next, &conv);
  } else {
    if (tok->kind != TK_IDENT)
      error_tok(tok, "expected a name");
    name = name_of(tok);
    tok = tok->next;
  }
  *rest = tok;
  Decl *d = sc ? lookup_in(sc, name, LK_ALL) : lookup(name, LK_ALL);
  if (d && conv && d->kind == D_FUNC && d->fn->cls) {     // the one to that type
    Decl *to = find_conversion(d->fn->cls, conv);
    d = to ? to : d;
  }
  if (d && is(tok, T_LT) && names_template(d) && skip_angles(tok))
    return template_id(rest, at, tok, d, sc);
  if (d)
    return named(d, sc, sc != NULL, at);
  if (sc && !(sc == global_ns && startswith(name->s, "__builtin_")))
    error_tok(at, "'%s' is not a member of '%s'", name->s, sc->cls ? cxx_type_str(sc->cls->ty) : sc->name ? sc->name->s : "::");
  if (name->s[0] == '_' && name->s[1] == '_') {
    if (!strcmp(name->s, "__func__") || !strcmp(name->s, "__FUNCTION__") || !strcmp(name->s, "__PRETTY_FUNCTION__"))
      return function_name_var(at, name->s[2] == 'P');
    if (!strcmp(name->s, "__null"))
      return num(0, ty_intptr, at);
    if (is(tok, T_LPAREN)) {
      if (!strcmp(name->s, "__builtin_offsetof"))
        return offset_of(rest, at);
      if (!strcmp(name->s, "__builtin_addressof")) {
        Node **args;
        int n = parse_args(rest, tok, &args);
        if (n != 1 || !is_glvalue(args[0]))
          error_tok(at, "__builtin_addressof needs an lvalue");
        return addr_of(args[0]);
      }
      if (!strcmp(name->s, "__builtin_is_constant_evaluated")) {
        *rest = skip_tok(tok->next, T_RPAREN);
        return is_constant_evaluated(at);
      }
      if (is(tok->next, T_RPAREN) && startswith(name->s, "__builtin_")) {
        Node *r = call_site(name, at);
        if (r) {
          *rest = tok->next->next;
          return r;
        }
      }
      if (!strcmp(name->s, "__builtin_launder")) {
        Node *p = load(parse_assign(&tok, tok->next));
        *rest = skip_tok(tok, T_RPAREN);
        return p;
      }
      if (!strcmp(name->s, "__builtin_bit_cast"))
        return bit_cast(rest, tok);
      if (!strcmp(name->s, "__builtin_constant_p")) {
        cx.uneval++;
        Node *v, *e = load(parse_expr(&tok, tok->next));
        cx.uneval--;
        *rest = skip_tok(tok, T_RPAREN);
        return num(!is_class(e->ty) && const_value(e, &v), ty_int, at);
      }
      if (!strcmp(name->s, "__builtin_choose_expr") || !strcmp(name->s, "__builtin_types_compatible_p"))
        error_tok(at, "'%s' is not available in C++", name->s);
      if (name->trait)
        return trait(rest, at);
      Node *n = builtin_expr(rest, at);
      if (n) {
        add_type(n);
        if (n->kind != ND_DEREF || is_class(n->ty))
          n->cat = CAT_PRVALUE;
        return n;
      }
      *rest = tok;
      // Another function of the C library, if the program has declared it.
      Decl *f = startswith(name->s, "__builtin_") ? declared_here(global_ns, intern_name(name->s + 10, strlen(name->s) - 10)) : NULL;
      if (f && real_decl(f)->kind == D_FUNC && real_decl(f)->fn->is_extern_c)
        return named(f, NULL, false, at);
    }
  }
  if (is_requires(at))
    return requires_expr(rest, at);
  if (is(tok, T_LPAREN) && !conv) {        // may be found through the arguments
    Node *n = function_set(NULL, NULL, NULL, false, start);
    n->cxx->name = name;
    n->cxx->adl = true;
    return n;
  }
  error_tok(at, "'%s' was not declared in this scope", name->s);
}

static Node *statement_expr(Token **rest, Token *tok) {
  if (!cur_fn || !cx.fn)
    error_tok(tok, "a statement expression outside of a function");
  Token *start = tok;
  Node *n = new_node(ND_STMT_EXPR, start);
  Temp *temps = cx.temps;
  bool no_gt = cx.no_gt;
  cx.no_gt = false;
  cx.temps = NULL;
  Node *block = statement_expr_block(&tok, tok->next);
  cx.temps = temps;
  cx.no_gt = no_gt;
  *rest = skip_tok(tok, T_RPAREN);
  n->body = block;
  Node *last = block->body;
  while (last && last->next)
    last = last->next;
  n->ty = last && last->kind == ND_EXPR_STMT ? last->lhs->ty : ty_void;
  return n;
}

// The bracket that closes the one tok is in.
static Token *skip_to_close(Token *tok) {
  while (!is(tok, T_RPAREN) && tok->kind != TK_EOF)
    tok = is(tok, T_LPAREN) || is(tok, T_LBRACKET) || is(tok, T_LBRACE) ? skip_balanced(tok) : tok->next;
  return tok;
}

// The '...' of the fold expression that starts with the parenthesis tok, or NULL.
static Token *fold_dots(Token *tok) {
  Token *dots = NULL, *end = element_end(tok->next, &dots);
  return dots ? dots : is(end, T_COMMA) && is(end->next, T_ELLIPSIS) ? end->next : NULL;
}

// (pack op ...), (... op pack) and (a op ... op b), or NULL.
static Node *fold(Token **rest, Token *tok) {
  Token *start = tok->next, *dots = fold_dots(tok), *op = NULL;
  if (!dots)
    return NULL;
  for (Token *t = start; t != dots; t = t->next)
    op = t;
  Token *close = dots->next;
  Node *init = NULL;
  Token *pattern = start, *pattern_end = op;
  bool left = false;
  if (dots == start) {
    op = close;
    pattern = op->next;
    pattern_end = close = skip_to_close(pattern);
    left = true;
  } else if (!is(close, T_RPAREN)) {     // the pack is on either side
    Token *second = close->next;
    if (!is(close, op->val))
      error_tok(close, "a fold expression has one operator");
    close = skip_to_close(second);
    Expansion x;
    Token *t;
    left = !has_pack(&x, start, op);
    if (left) {
      init = parse_cast(&t, start);
      pattern = second;
      pattern_end = close;
    } else {
      init = parse_cast(&t, second);
    }
  }
  *rest = skip_tok(close, T_RPAREN);
  Expansion x;
  expand_range(&x, pattern, pattern_end);
  Node **e = xcalloc(x.n + 2, sizeof(Node *));
  int n = 0;
  if (init && left)
    e[n++] = init;
  bool lazy = is(op, T_ANDAND) || is(op, T_OROR);
  cx.cond += lazy;
  while (next_element(&x)) {
    Token *t;
    e[n++] = parse_cast(&t, pattern);
    if (t != pattern_end)
      error_tok(t, "the operand of a fold expression needs parentheses");
  }
  cx.cond -= lazy;
  if (init && !left)
    e[n++] = init;
  if (!n) {
    if (!lazy && !is(op, T_COMMA))
      error_tok(op, "a fold expression of an empty pack with '%s'", token_spelling(op->val));
    return lazy ? num(is(op, T_ANDAND), ty_bool, op) : num_void(op);
  }
  Node *r = e[left ? 0 : n - 1];
  for (int i = 1; i < n; i++)
    r = left ? binary_op(op->val, r, e[i], op) : binary_op(op->val, e[n - 1 - i], r, op);
  return r;
}

static Node *primary(Token **rest, Token *tok) {
  Token *start = tok;
  if (tok->kind == TK_NUM) {
    *rest = tok->next;
    if (tok->str)
      return user_literal(tok);
    Node *n = new_node(ND_NUM, tok);
    n->ty = tok->ty;
    SET_X(nx, n, wide, tok->wide);
    if (is_complex(tok->ty)) {
      Node *im = is_flonum(tok->ty->base) ? new_float_node(token_fval(tok), tok->ty->base, tok) : num(tok->val, tok->ty->base, tok);
      Node *re = is_flonum(tok->ty->base) ? new_float_node(0, tok->ty->base, tok) : num(0, tok->ty->base, tok);
      return typed(ND_COMPLEX, re, im, tok->ty, tok);
    }
    if (is_flonum(tok->ty))
      nxw(n)->fval = token_fval(tok);
    else
      n->val = tok->val;
    return n;
  }
  if (tok->kind == TK_STR)
    return string_literal(rest, tok);
  if (tok->kind == TK_IDENT) {
    if (starts_type(tok)) {
      Type *ty = parse_type_specifiers(&tok, tok);
      if (!is(tok, T_LPAREN) && !is(tok, T_LBRACE))
        error_tok(start, "expected an expression, not a type");
      return functional_cast(rest, tok, ty);
    }
    return name_expr(rest, tok);
  }
  switch (tok->val) {
  case T_LPAREN: {
    if (is(tok->next, T_LBRACE))
      return statement_expr(rest, tok);
    bool no_gt = cx.no_gt;
    cx.no_gt = false;
    Node *n = cx.scope->has_packs ? fold(&tok, tok) : NULL;
    if (n) {
      *rest = tok;
      cx.no_gt = no_gt;
      return n;
    }
    n = parse_expr(&tok, tok->next);
    cx.no_gt = no_gt;
    *rest = skip_tok(tok, T_RPAREN);
    if (n->kind == ND_CXX_SET)
      n->cxx->adl = false;
    return n;
  }
  case T_SCOPE:
  case T_OPERATOR:
    if (is(tok, T_SCOPE) && starts_type(tok)) {
      Type *ty = parse_type_specifiers(&tok, tok);
      return functional_cast(rest, tok, ty);
    }
    return name_expr(rest, tok);
  case T_THIS:
    *rest = tok->next;
    return this_expr(tok);
  case T_TRUE:
  case T_FALSE:
    *rest = tok->next;
    return num(is(tok, T_TRUE), ty_bool, tok);
  case T_NULLPTR:
    *rest = tok->next;
    return num(0, ty_nullptr, tok);
  case T_TYPEID:
    return typeid_expr(rest, tok);
  case T_STATIC_CAST:
  case T_DYNAMIC_CAST:
  case T_REINTERPRET_CAST:
  case T_CONST_CAST: {
    tok = skip_tok(tok->next, T_LT);
    bool no_gt = cx.no_gt;
    cx.no_gt = true;
    Type *ty = parse_type_id(&tok, tok);
    cx.no_gt = false;
    tok = skip_tok(split_gt(tok)->next, T_LPAREN);
    Node *e = parse_expr(&tok, tok);
    cx.no_gt = no_gt;
    *rest = skip_tok(tok, T_RPAREN);
    if (is(start, T_STATIC_CAST))
      return static_cast_to(e, ty, start);
    if (is(start, T_DYNAMIC_CAST))
      return dynamic_cast_expr(e, ty, start);
    Node *r = is(start, T_CONST_CAST) ? const_cast_to(e, ty, start) : reinterpret_cast_to(e, ty, start);
    if (!r)
      error_tok(start, "invalid cast from '%s' to '%s'", e->kind == ND_CXX_SET ? "<function>" : cxx_type_str(e->ty),
                cxx_type_str(ty));
    return r;
  }
  case T_LBRACKET:
    return lambda_expr(rest, tok);
  }
  if (is(tok, T_DECLTYPE) && !starts_type(tok))
    return name_expr(rest, tok);
  if (starts_type(tok)) {
    Type *ty = parse_type_specifiers(&tok, tok);
    if (!ty || (!is(tok, T_LPAREN) && !is(tok, T_LBRACE)))
      error_tok(tok, "expected '(' after the type");
    return functional_cast(rest, tok, ty);
  }
  error_tok(tok, "expected an expression");
}

//
// Postfix expressions
//

static Node *subscript(Node *a, Node *b, Token *tok) {
  if (a->kind != ND_CXX_SET && b->kind != ND_CXX_LIST && is_vector(a->ty))
    return vector_element(a, load(b), tok);
  if (b->kind == ND_CXX_LIST || (is_class(a->ty) && a->kind != ND_CXX_SET)) {
    Node *r = is_class(a->ty) ? call_member(materialize(a), operator_name(T_INDEX), &b, 1, tok) : NULL;
    if (r)
      return r;
    if (!is_class(a->ty) || !(a = to_builtin(a, WANT_POINTER, tok)))
      error_tok(tok, "no operator[] fits");
  }
  if (is_class(b->ty) && !(b = to_builtin(b, is_integer(a->ty) ? WANT_POINTER : WANT_INTEGER, tok)))
    error_tok(tok, "invalid subscript");
  int cat = a->ty->kind == TY_ARRAY && cat_of(a) != CAT_LVALUE ? CAT_XVALUE : CAT_LVALUE;
  a = load(a);
  b = load(b);
  if (is_integer(a->ty) && b->ty->kind == TY_PTR) {
    Node *t = a;
    a = b;
    b = t;
  }
  if (a->ty->kind != TY_PTR || !is_integer(b->ty) || a->ty->base->kind == TY_VOID)
    error_tok(tok, "invalid types '%s[%s]'", cxx_type_str(a->ty), cxx_type_str(b->ty));
  return set_cat(deref(arith(T_PLUS, a, b, tok), tok), cat);
}

// After '.' or '->': the member of obj.
static Node *member_access(Token **rest, Token *tok, Node *obj, bool arrow) {
  Token *op = tok;
  if (arrow) {
    for (int depth = 0; is_class(obj->ty); depth++) {
      if (obj->kind == ND_CXX_SET || depth > 100)
        error_tok(tok, "invalid use of '->'");
      Node *p = call_member(materialize(obj), operator_name(T_ARROW), NULL, 0, tok);
      if (!p)
        error_tok(tok, "'%s' has no operator->", cxx_type_str(obj->ty));
      obj = p;
    }
    obj = load(obj);
    if (obj->ty->kind != TY_PTR || obj->ty->is_nullptr)
      error_tok(tok, "'%s' is not a pointer", cxx_type_str(obj->ty));
    obj = deref(obj, tok);
  } else {
    if (obj->kind == ND_CXX_SET)
      error_tok(tok, "a function has no members");
  }
  tok = tok->next;
  bool is_template = is(tok, T_TEMPLATE);
  if (is_template)
    tok = tok->next;

  Token *t = tok;
  if (!is_class(obj->ty)) {          // p->~T() for a scalar
    t = skip_qualifiers(t);
    if (is(t, T_TILDE)) {
      Type *ty = parse_type_specifiers(&t, t->next);
      if (!ty || !same_type_nocv(ty, obj->ty))
        error_tok(tok, "'%s' is not the type of the object", ty ? cxx_type_str(ty) : "this");
      t = skip_tok(skip_tok(t, T_LPAREN), T_RPAREN);
      *rest = t;
      return comma(has_effects(obj) ? obj : NULL, num_void(op));
    }
    error_tok(op, "'%s' is not a class", cxx_type_str(obj->ty));
  }
  obj = materialize(obj);
  CxxClass *c = obj->ty->cls;
  require_complete(obj->ty, op);
  Scope *sc = NULL;
  Scope *saved = cx.scope;
  if (is_qualified(t)) {
    // The name before :: is looked up in the class, then here.
    Decl *d = lookup_class(c, name_of(t), is(t->next, T_LT) ? LK_ALL : LK_SCOPE);
    if (d)
      cx.scope = c->scope;
    sc = nested_name(&t, t);
    cx.scope = saved;
  } else if (is(t, T_SCOPE)) {
    sc = nested_name(&t, t);
  }
  Token *at = t;
  if (is(t, T_TILDE)) {
    if (is(t->next, T_DECLTYPE)) {
      t = skip_balanced(t->next->next);
    } else {
      Decl *d = lookup_class(c, name_of(t->next), LK_TYPE);
      if (!d)
        d = lookup(name_of(t->next), LK_TYPE);
      if (!d)
        d = lookup(name_of(t->next), LK_ALL);
      if (!d || !d->ty ? !d || !d->tmpl || d->tmpl != c->tmpl : !same_type_nocv(d->ty, obj->ty)) {
        if (!d || !sc || !d->ty || !is_class(d->ty) || !derived_from(c, d->ty->cls))
          error_tok(t, "'%s' is not the type of the object", name_of(t->next)->s);
      }
      t = t->next->next;
      if (is(t, T_LT) && skip_angles(t))
        t = skip_angles(t)->next;
    }
    *rest = skip_tok(skip_tok(t, T_LPAREN), T_RPAREN);
    if (sc && sc->cls && sc->cls != c)
      obj = upcast(obj, sc->cls, at, false);
    CxxFunc *fn = find_dtor(obj->ty->cls);
    check_access(fn->decl, NULL, at);
    if (fn->is_virtual && !sc)
      return call_function(fn, obj, NULL, 0, false, at);
    Node *n = destroy(obj, uncv(obj->ty), at);
    return n ? n : comma(has_effects(obj) ? obj : NULL, num_void(at));
  }
  Name *name;
  Type *conv = NULL;
  if (is(t, T_OPERATOR)) {
    name = operator_id(&t, t->next, &conv);
  } else {
    if (t->kind != TK_IDENT)
      error_tok(t, "expected a member's name");
    name = name_of(t);
    t = t->next;
  }
  *rest = t;
  CxxClass *naming = sc && sc->cls ? sc->cls : c;
  if (sc && sc->kind == SC_CLASS && !derived_from(c, sc->cls))
    error_tok(at, "'%s' is not a base of '%s'", cxx_type_str(sc->cls->ty), cxx_type_str(c->ty));
  Decl *d = conv ? find_conversion(naming, conv) : lookup_class(naming, name, LK_ALL);
  if (!d)
    error_tok(at, "'%s' has no member '%s'", cxx_type_str(naming->ty), name->s);
  if (lookup_ambiguous)
    error_tok(at, "member '%s' is ambiguous", name->s);
  if (d->kind == D_TYPE)
    error_tok(at, "'%s' is a type", name->s);
  if (d->kind == D_FUNC) {
    Node *n = function_set(d, obj, naming->scope, sc != NULL, at);
    if (is(t, T_LT) && names_template(d) && skip_angles(t))
      explicit_args(n, rest, t);
    return n;
  }
  if (d->kind == D_TEMPLATE && d->tmpl->kind == TM_VAR && is(t, T_LT)) {
    check_access(d, naming, at);
    return comma(has_effects(obj) ? obj : NULL, decl_expr(variable_specialization(rest, at, d), at));
  }
  if (d->kind == D_TEMPLATE)
    error_tok(at, "'%s' is a template", name->s);
  check_protected(d, c, at);
  if (sc)
    obj = upcast(obj, naming, at, false);
  return member_expr(obj, d, naming, at);
}

static Node *parse_postfix(Token **rest, Token *tok) {
  Node *n = primary(&tok, tok);
  for (;;) {
    Token *op = tok;
    if (tok->kind != TK_PUNCT || (is(tok, T_LBRACKET) && is(tok->next, T_LBRACKET)))   // "[[" starts attributes
      break;
    switch (tok->val) {
    case T_LBRACKET: {
      bool no_gt = cx.no_gt;
      cx.no_gt = false;
      Node *i = is(tok->next, T_LBRACE) ? braced_list(&tok, tok->next) : parse_expr(&tok, tok->next);
      cx.no_gt = no_gt;
      tok = skip_tok(tok, T_RBRACKET);
      n = subscript(n, i, op);
      continue;
    }
    case T_LPAREN: {
      Node **args;
      int c = parse_args(&tok, tok, &args);
      n = call_expr(n, args, c, op);
      continue;
    }
    case T_DOT:
      n = member_access(&tok, tok, n, false);
      continue;
    case T_ARROW:
      n = member_access(&tok, tok, n, true);
      continue;
    case T_INC:
    case T_DEC:
      n = unary_op(tok->val, n, true, op);
      tok = tok->next;
      continue;
    }
    break;
  }
  *rest = tok;
  return n;
}

// { .a = 1, .b{2} }
static bool is_designator(Token *tok) {
  if (is(tok, T_DOT))
    return tok->next->kind == TK_IDENT;
  if (!is(tok, T_LBRACKET) || is(tok->next, T_LBRACKET) || is(tok->next, T_RBRACKET))
    return false;
  Token *t = skip_balanced(tok);         // else a lambda
  return is(t, T_ASSIGN) || is(t, T_DOT) || is(t, T_LBRACKET);
}

// Adds the clause at tok, which has a designator or follows one that has, to the
// list. In .a.b = 1 the member a has the list { .b = 1 }, which .a.c = 2 after it
// goes on with.
static void designated_clause(Token **rest, Token *tok, CxxInfo *x) {
  Name *name = NULL;
  int64_t at = -1;
  Token *start = tok;
  if (is(tok, T_DOT)) {
    if (tok->next->kind != TK_IDENT)
      error_tok(tok->next, "expected a member's name");
    name = name_of(tok->next);
    tok = tok->next->next;
  } else if (is_designator(tok)) {
    at = parse_const_int(&tok, tok->next, NULL);
    if (at < 0)
      error_tok(start, "a negative array designator");
    tok = skip_tok(tok, T_RBRACKET);
  }
  bool designated = name || at >= 0;
  if (x->n && (x->names[0] != NULL) != (name != NULL))
    error_tok(start, "designated and other initializers cannot be mixed");
  Node *e = NULL;
  bool same = x->n && designated && x->names[x->n - 1] == name && x->at[x->n - 1] == at;
  if (designated && (is(tok, T_DOT) || is(tok, T_LBRACKET))) {
    Node *last = same ? x->elems[x->n - 1] : NULL;
    if (last && last->kind == ND_CXX_LIST && last->cxx->is_nested) {
      designated_clause(rest, tok, last->cxx);
      return;
    }
    e = new_node(ND_CXX_LIST, tok);
    e->ty = ty_void;
    e->cxx = xcalloc(1, sizeof(CxxInfo));
    e->cxx->is_nested = true;
    designated_clause(rest, tok, e->cxx);
  } else {
    e = parse_init_clause(rest, designated && is(tok, T_ASSIGN) ? tok->next : tok);
  }
  if (x->n % 8 == 0) {
    x->elems = realloc(x->elems, (x->n + 8) * sizeof(Node *));
    x->names = realloc(x->names, (x->n + 8) * sizeof(Name *));
    x->at = realloc(x->at, (x->n + 8) * sizeof(int64_t));
  }
  x->elems[x->n] = e;
  x->names[x->n] = name;
  x->at[x->n++] = at;
}

Node *braced_list(Token **rest, Token *tok) {
  Node *n = new_node(ND_CXX_LIST, tok);
  n->ty = ty_void;
  n->cxx = xcalloc(1, sizeof(CxxInfo));
  if (!is_designator(tok->next)) {
    n->cxx->n = parse_args(rest, tok, &n->cxx->elems);
    return n;
  }
  do {
    tok = tok->next;
    if (is(tok, T_RBRACE))
      break;
    designated_clause(&tok, tok, n->cxx);
  } while (is(tok, T_COMMA));
  *rest = skip_tok(tok, T_RBRACE);
  return n;
}

// The arguments between '(' or '{' at tok and its partner.
int parse_args(Token **rest, Token *tok, Node ***args) {
  int end = is(tok, T_LBRACE) ? T_RBRACE : T_RPAREN;
  int n = 0, cap = 0;
  Node **a = NULL;
  tok = tok->next;
  bool no_gt = cx.no_gt;
  cx.no_gt = false;
  for (bool first = true; !is(tok, end); first = false) {
    if (!first) {
      tok = skip_tok(tok, T_COMMA);
      if (end == T_RBRACE && is(tok, T_RBRACE))
        break;
    }
    if (end == T_RBRACE && is_designator(tok))
      error_tok(tok, "designated and other initializers cannot be mixed");
    Expansion x;
    if (cx.scope->has_packs && begin_expansion(&x, tok)) {
      while (next_element(&x)) {
        Token *t;
        Node *e = parse_init_clause(&t, tok);
        PUSH(a, n, cap, e);
      }
      tok = x.end;
      continue;
    }
    Node *e = parse_init_clause(&tok, tok);
    PUSH(a, n, cap, e);
  }
  *args = a;
  cx.no_gt = no_gt;
  *rest = tok->next;
  return n;
}

Node *parse_init_clause(Token **rest, Token *tok) {
  return is(tok, T_LBRACE) ? braced_list(rest, tok) : parse_assign(rest, tok);
}

//
// Calls
//

// Whether an object of the class is passed in memory that the caller made.
static bool by_address(Type *ty) {
  return is_class(ty) && ty->cls->by_address;
}

bool passes_nothing(Type *ty) {
  return is_class(ty) && ty->cls->is_empty && target.arch == ARCH_X86_64 && !ty->cls->by_address;
}

// Also a plain class, if the C calling convention has its result in memory anyway:
// the function can then make its variable there. (32 bytes aligned to 32 may be a
// vector register.)
bool returns_by_address(Type *ret) {
  if (!is_class(ret) || ret->cls->by_address)
    return is_class(ret);
  return ret->size > 16 && (target.arch == ARCH_ARM64 ? arm64_ret_indirect(ret) : ret->align <= 16);
}

// The C type of a function: with the address of a class result, `this` and
// the VTT as parameters.
Type *lowered_type(CxxFunc *fn, Type *fty, CxxClass *this_cls, bool vtt) {
  Type *ret = fty->return_ty;
  bool is_member = this_cls && !(fn && fn->is_static);
  bool sret = returns_by_address(ret);
  Type *f = func_type(sret ? pointer_to(uncv(ret)) : passes_nothing(ret) || uses_auto(ret) ? ty_void : uncv(ret));
  f->is_variadic = fty->is_variadic;
  f->is_sret = sret;
  Type **tail = &f->params;
  if (sret) {
    *tail = pointer_to(uncv(ret));
    tail = &(*tail)->next;
  }
  if (is_member) {
    *tail = pointer_to(this_cls->ty);
    tail = &(*tail)->next;
  }
  if (vtt && this_cls->nvbases) {
    *tail = pointer_to(pointer_to(ty_void));
    tail = &(*tail)->next;
  }
  for (Type *p = fty->params; p; p = p->next) {
    if (passes_nothing(p))
      continue;
    Type *t = by_address(p) ? pointer_to(p) : copy_type(p);
    t->next = NULL;
    *tail = t;
    tail = &t->next;
  }
  return f;
}

// A call with arguments that are lowered already. The callee has a lowered
// function type, or is a pointer to one.
Node *raw_call(Node *callee, Type *ret, Node **args, int n, Token *tok) {
  Node *c = new_node(ND_FUNCALL, tok);
  c->lhs = callee;
  c->func_ty = callee->ty->kind == TY_PTR ? callee->ty->base : callee->ty;
  c->ty = ret;
  Node **tail = &c->args;
  for (int i = 0; i < n; i++) {
    *tail = args[i];
    args[i]->next = NULL;
    tail = &args[i]->next;
  }
  if (is_struct_or_union(ret) || is_complex(ret))
    c->ret_buffer = new_lvar("", ret, tok);
  return c;
}

// An argument for a parameter `...`.
static Node *variadic_arg(Node *e, Token *tok) {
  if (e->kind != ND_CXX_SET && is_class(e->ty)) {
    if (e->ty->cls->by_address && cx.uneval)
      return num(0, ty_int, tok);
    if (e->ty->cls->by_address)
      error_tok(tok, "an object of type '%s' cannot be passed to '...'", cxx_type_str(e->ty));
    return class_value(e);
  }
  e = load(e);
  if (e->ty->is_nullptr)
    return num(0, pointer_to(ty_void), tok);
  if (e->ty->kind == TY_FLOAT || (e->ty->kind == TY_HALF && tx(e->ty)->half == HALF_FP16))
    return cast(e, ty_double);
  if (is_integer(e->ty) && !e->ty->mclass)
    return cast(e, e->ty->kind == TY_ENUM && e->ty->is_scoped ? uncv(tx(e->ty)->enum_base) : promote(value_type(e)));
  return e;
}

// The value of a class whose objects are passed in registers.
Node *class_value(Node *e) {
  if (e->kind != ND_CXX_PRV) {
    e = materialize(e);
    e->ty = uncv(e->ty);
    if (e->kind == ND_COMMA)
      e->is_literal = true;
    return e;
  }
  Node *init = e->cxx->init, *d = e->cxx->dests;
  if (init && init->kind == ND_ASSIGN && init->lhs == d && !d->next)
    return init->rhs;
  Node *g = materialize(e);
  g->is_literal = true;
  return g;
}

// The operator that a compound assignment applies, or 0.
static int assignment_operator(int op) {
  static const int ops[][2] = {{T_PLUS_EQ, T_PLUS}, {T_MINUS_EQ, T_MINUS}, {T_STAR_EQ, T_STAR}, {T_SLASH_EQ, T_SLASH},
                               {T_PERCENT_EQ, T_PERCENT}, {T_CARET_EQ, T_CARET}, {T_AND_EQ, T_AND}, {T_OR_EQ, T_OR},
                               {T_SHL_EQ, T_SHL}, {T_SHR_EQ, T_SHR}};
  for (size_t i = 0; i < sizeof(ops) / sizeof(*ops); i++)
    if (ops[i][0] == op)
      return ops[i][1];
  return 0;
}

// Calls a function of C++ type fty with converted arguments.
Node *make_call(Node *callee, Type *fty, CxxFunc *fn, Node *this_ptr, Node *vtt, Node **args, int n, Token *tok) {
  Type *ret = fty->return_ty;
  Node **low = xcalloc(n + 3, sizeof(Node *));
  int k = 0;
  Node *pre = NULL;
  Node *prv = NULL, *dest = NULL;
  if (is_class(ret)) {
    require_complete(ret, tok);
    if (fn && fn->obj)
      lower_again(fn);
    prv = new_prvalue(uncv(ret), tok, &dest);
    if (returns_by_address(ret))
      low[k++] = addr_of(dest);
  }
  if (this_ptr)
    low[k++] = this_ptr;
  if (vtt)
    low[k++] = vtt;
  Type *p = fty->params;
  for (int i = 0; i < n; i++, p = p ? p->next : NULL) {
    Node *a = args[i];
    if (!p) {
      a = variadic_arg(a, tok);
    } else if (is_ref(p)) {
      a = addr_of(a);
    } else if (passes_nothing(p)) {
      Node *g = materialize(a);
      if (has_effects(g))
        pre = comma(pre, g);
      continue;
    } else if (by_address(p)) {
      a = addr_of(materialize(a));
    } else if (is_class(p)) {
      a = class_value(a);
    }
    low[k++] = a;
  }
  // The right side of an assignment comes first.
  if (fn && k > 1 && (fn->name->op == T_ASSIGN || assignment_operator(fn->name->op)) && has_effects(low[k - 2]) &&
      has_effects(low[k - 1]))
    low[k - 1] = save_value(low[k - 1], &pre);
  Type *rt = callee->ty->kind == TY_PTR ? callee->ty->base->return_ty : callee->ty->return_ty;
  if (is_ref(ret))
    rt = ret;
  Node *c = raw_call(callee, rt, low, k, tok);
  c->nothrow = fty->is_noexcept;
  if (fn && fn_attr(fn)->is_noreturn)
    c->nothrow = false;
  if (prv) {
    if (returns_by_address(ret) || rt->kind == TY_VOID)
      prv->cxx->init = comma(pre, c);
    else
      prv->cxx->init = comma(pre, assign_node(dest, c));
    prv->ty = ret;                      // with const: only `auto &` and overloads tell
    return prv;
  }
  Node *r = comma(pre, c);
  if (is_ref(ret)) {
    r = typed(ND_DEREF, r, NULL, ret->base, tok);
    r->cat = ret->ref == 1 || ret->base->kind == TY_FUNC ? CAT_LVALUE : CAT_XVALUE;
  }
  return r;
}

// Parses the default argument for parameter i again.
static Node *default_argument(CxxFunc *fn, int i, Token *tok) {
  Param *p = &fn->params[i];
  for (DefaultArg *d = cx.defaults; d; d = d->up)
    if (d->param == p)
      error_tok(tok, "a default argument uses itself");
  Cx saved = cx;
  DefaultArg self = {cx.defaults, p, tok};
  cx.defaults = &self;
  cx.scope = p->def_scope;
  cx.seq_limit = complete_class_limit(p->def_scope, p->def_seq);
  cx.this_obj = NULL;
  cx.this_cls = NULL;
  cx.access_fn = fn;
  cx.context = lambda_context(NULL, fn, i);
  Token *end;
  Node *e = parse_init_clause(&end, p->def);
  Node *r = convert(e, p->ty, "a default argument", tok);
  Temp *temps = cx.temps;
  Obj *f = cx.func_str, *g = cx.pretty_str;
  cx = saved;
  cx.temps = temps;
  cx.func_str = f;
  cx.pretty_str = g;
  return r;
}

// The arguments converted to the parameters' types, and default arguments.
Node **convert_args(CxxFunc *fn, Node **args, int *n, Token *tok) {
  int total = MAX(*n, fn->nparams);
  Node **a = xcalloc(total + 1, sizeof(Node *));
  for (int i = 0; i < total; i++) {
    if (i >= *n)
      a[i] = default_argument(fn, i, tok);
    else if (i < fn->nparams)
      a[i] = convert_known(args[i], fn->params[i].ty, format("argument %d of '%s'", i + 1, fn->name->s), args[i]->tok);
    else
      a[i] = args[i];
  }
  *n = total;
  return a;
}

// Whether a call of the function has to be a constant expression here.
bool needs_constant_call(CxxFunc *fn) {
  return fn->is_consteval && !cx.uneval && !cx.immediate && !(cx.fn && cx.fn->is_consteval);
}

static Obj *constant_object(Type *ty, Token *tok) {
  Obj *o = new_anon_gvar(cv_type(ty, true, false), tok);
  o->is_definition = false;
  o->emit_on_use = true;
  return o;
}

// Runs the call of a consteval function and leaves its value. For a
// constructor's, dst is the object.
Node *constant_call(CxxFunc *fn, Node *call, Node *dst, Token *tok) {
  Obj *o = NULL;
  Node *v = NULL, *run = call, *dest = NULL, *p = NULL;
  bool ref = !dst && is_glvalue(call);
  if (dst) {
    o = constant_object(uncv(dst->ty), tok);
    run = init_from_prvalue(var_node(o, tok), call);
  } else if (is_class(call->ty) && !ref) {
    o = constant_object(uncv(call->ty), tok);
    run = init_from_prvalue(var_node(o, tok), as_prvalue(call));
    p = new_prvalue(uncv(call->ty), tok, &dest);
  } else if (ref) {
    run = addr_of(call);
  }
  if (run && !const_call(run, o, &v))
    error_tok(tok, "the call of the consteval function '%s' is not a constant expression%s", func_str(fn), const_failure(tok));
  if (dst)
    return copy_trivially(dst, var_node(o, tok), tok);
  if (p) {
    p->cxx->init = copy_trivially(dest, var_node(o, tok), tok);
    return p;
  }
  if (ref)
    return set_cat(deref(v, tok), cat_of(call));
  return v ? v : num_void(tok);
}

static Node *plain_call(CxxFunc *fn, Node *obj, Node **args, int n, bool direct, Token *tok);

Node *call_function(CxxFunc *fn, Node *obj, Node **args, int n, bool direct, Token *tok) {
  Node *c = plain_call(fn, obj, args, n, direct, tok);
  return needs_constant_call(fn) ? constant_call(fn, c, NULL, tok) : c;
}

static Node *plain_call(CxxFunc *fn, Node *obj, Node **args, int n, bool direct, Token *tok) {
  if (fn->is_deleted || !comparison_exists(fn))
    error_tok(tok, "use of the deleted function '%s'", func_str(fn));
  if (dx(fn->decl)->deprecated && !fn->decl->is_builtin)
    warn_if_deprecated(fn->decl, tok);
  need_type(fn, tok);
  need_noexcept(fn);
  if (fn->is_conversion && fn->cls->lambda) {     // known without a call
    Node *f = load(fn_expr(closure_invoker(fn), tok));
    return obj && has_effects(obj) ? comma(obj, f) : f;
  }
  if (fn->is_trivial && fn->name->op == T_ASSIGN && obj) {
    Node *pre = NULL;
    Node *src = materialize(convert_known(args[0], fn->params[0].ty, NULL, tok));
    if (has_effects(obj) && has_effects(src)) {
      Obj *t = plain_temp(pointer_to(src->ty), tok);
      pre = assign_node(var_node(t, tok), addr_of(src));
      src = deref(var_node(t, tok), tok);
    }
    Node *g = save_glvalue(upcast(obj, fn->cls, tok, true), &pre);
    return comma(comma(pre, copy_trivially(copy_glvalue(g), src, tok)), set_cat(g, CAT_LVALUE));
  }
  Node *this_ptr = NULL, *pre = NULL;
  if (fn->cls && !fn->is_static) {
    if (!obj)
      error_tok(tok, "'%s' needs an object", func_str(fn));
    this_ptr = addr_of(upcast(obj, fn->cls, tok, true));
  } else if (obj && has_effects(obj)) {
    pre = obj;
  }
  Node **a = convert_args(fn, args, &n, tok);
  // The right operand of an assignment comes first.
  if (fn->name->op >= T_ASSIGN && fn->name->op <= T_OR_EQ && this_ptr && n == 1 && has_effects(this_ptr) &&
      is_ref(fn->params[0].ty) && has_effects(a[0])) {
    Obj *t = plain_temp(pointer_to(a[0]->ty), tok);
    int cat = cat_of(a[0]);
    pre = comma(pre, assign_node(var_node(t, tok), addr_of(a[0])));
    a[0] = set_cat(typed(ND_DEREF, var_node(t, tok), NULL, a[0]->ty, tok), cat);
  }
  Node *callee;
  bool known = obj && obj->kind == ND_VAR && !is_hole(obj);
  if (is_class(fn->ty->return_ty))
    is_complete(fn->ty->return_ty, tok);         // says how the result comes back
  if (fn->is_virtual && !direct && !fn->is_final && !fn->cls->is_final && !known) {
    callee = virtual_callee(&this_ptr, fn, tok, 0);
  } else {
    use_function(fn);
    if (fn->is_pure && !fn->is_defined && !direct)
      error_tok(tok, "'%s' is pure virtual", func_str(fn));
    callee = fn_ref(fn->is_dtor ? dtor_obj(fn, 1) : func_obj(fn), tok);
  }
  return comma(pre, make_call(callee, fn->ty, fn, this_ptr, NULL, a, n, tok));
}

// Calls through a pointer to function, whose type says what the arguments are.
static Node *call_pointer(Node *callee, Type *fty, Node *this_ptr, CxxClass *this_cls, Node **args, int n, Token *tok) {
  int k = 0;
  Type *p = fty->params;
  for (; p && k < n; p = p->next, k++)
    args[k] = convert(args[k], p, format("argument %d", k + 1), args[k]->tok);
  if (p || (k < n && !fty->is_variadic))
    error_tok(tok, "too %s arguments to a function of type '%s'", p ? "few" : "many", cxx_type_str(fty));
  if (is_class(fty->return_ty))
    require_complete(fty->return_ty, tok);
  callee = retype(callee, pointer_to(lowered_type(NULL, fty, this_cls, false)));
  return make_call(callee, fty, NULL, this_ptr, NULL, args, n, tok);
}

static Node *call_member_ptr(Node *obj, Node *pmf, Node **args, int n, Token *tok) {
  Type *ty = pmf->ty, *fty = ty->base;
  if ((obj->ty->is_const && !fty->is_const) || (obj->ty->is_volatile && !fty->is_volatile))
    error_tok(tok, "a member function of type '%s' cannot be called on '%s'", cxx_type_str(fty), cxx_type_str(obj->ty));
  bool arm = target.arch == ARCH_ARM64;
  Node *pre = NULL;
  Node *f = save_glvalue(materialize(pmf), &pre);
  Member *m = ty->members;
  Node *adj = load(raw_member(copy_glvalue(f), m->next));
  Node *flag = arm ? load(raw_member(copy_glvalue(f), m->next)) : load(raw_member(copy_glvalue(f), m));
  if (arm)
    adj = arith(T_SHR, adj, num(1, ty_int, tok), tok);
  Type *bytes = pointer_to(ty_char);
  Obj *self = plain_temp(bytes, tok);
  pre = comma(pre, assign_node(var_node(self, tok), typed(ND_ADD, retype(addr_of(obj), bytes), adj, bytes, tok)));
  Node *vptr = load(deref(retype(set_cat(var_node(self, tok), CAT_PRVALUE), pointer_to(ty_intptr)), tok));
  Node *slot = arith(T_PLUS, vptr, load(raw_member(copy_glvalue(f), m)), tok);
  if (!arm)
    slot = arith(T_MINUS, slot, num(1, ty_intptr, tok), tok);
  Node *c = new_node(ND_COND, tok);
  nxw(c)->cond = arith(T_NE, arith(T_AND, flag, num(1, ty_intptr, tok), tok), num(0, ty_intptr, tok), tok);
  nxw(c)->then = load(deref(cast(slot, pointer_to(ty_intptr)), tok));
  nxw(c)->els = load(raw_member(copy_glvalue(f), m));
  c->ty = ty_intptr;
  Node *callee = cast(c, pointer_to(ty_void));
  Node *self_ptr = set_cat(var_node(self, tok), CAT_PRVALUE);
  self_ptr->ty = pointer_to(ty->mclass);
  return comma(pre, call_pointer(callee, fty, self_ptr, ty->mclass->cls, args, n, tok));
}

typedef struct {
  CxxClass *cls;
  bool args_done;
} AssociatedClass;

typedef struct {
  Scope **ns;
  int n, cap;
  AssociatedClass *classes;
  int nclasses, class_cap;
} Associated;

static void associate_scope(Associated *a, Scope *sc) {
  sc = enclosing_ns(sc);
  while (sc->is_inline && sc->parent)
    sc = sc->parent;
  for (int i = 0; i < a->n; i++)
    if (a->ns[i] == sc)
      return;
  PUSH(a->ns, a->n, a->cap, sc);
}

static void associate_args(Associated *a, TArgs *args);

// The index of c in the list, where it goes if it is not there yet.
static int add_associated(Associated *a, CxxClass *c, bool *is_new) {
  *is_new = false;
  for (int i = 0; i < a->nclasses; i++)
    if (a->classes[i].cls == c)
      return i;
  *is_new = true;
  AssociatedClass e = {c};
  PUSH(a->classes, a->nclasses, a->class_cap, e);
  return a->nclasses - 1;
}

// The template arguments of a base do not count.
static void associate_class(Associated *a, CxxClass *c, bool is_base) {
  bool is_new;
  int i = add_associated(a, c, &is_new);
  if (is_new) {
    associate_scope(a, c->decl->scope);
    if (c->in_template && !c->is_complete)
      complete_class(c, NULL);
    for (int k = 0; k < c->nbases; k++)
      associate_class(a, c->bases[k].cls, true);
    if (c->outer && !is_base)
      add_associated(a, c->outer, &is_new);
  }
  if (is_base || a->classes[i].args_done)
    return;
  a->classes[i].args_done = true;
  if (c->targs)
    associate_args(a, c->targs);
}

static void associate(Associated *a, Type *ty) {
  while (ty->kind == TY_PTR || ty->kind == TY_ARRAY)
    ty = ty->base;
  if (ty->mclass) {
    associate_class(a, ty->mclass->cls, false);
    associate(a, ty->base);
  } else if (is_class(ty)) {
    associate_class(a, ty->cls, false);
  } else if (ty->kind == TY_ENUM && ty->decl) {
    associate_scope(a, ty->decl->scope);
    bool is_new;
    if (ty->decl->scope->kind == SC_CLASS)
      add_associated(a, ty->decl->scope->cls, &is_new);
  } else if (ty->kind == TY_FUNC) {
    associate(a, ty->return_ty);
    for (Type *p = ty->params; p; p = p->next)
      associate(a, p);
  }
}

static void associate_args(Associated *a, TArgs *args) {
  for (int i = 0; i < args->n; i++) {
    TArg *t = &args->args[i];
    if (t->pack)
      associate_args(a, t->pack);
    else if (t->tmpl)
      associate_scope(a, t->tmpl->scope);
    else if (t->ty && !t->is_value)
      associate(a, t->ty);
  }
}

static Decl *append_functions(Decl *list, Decl *more, bool hidden_too) {
  for (Decl *d = more; d; d = d->next) {
    if (d->kind != D_FUNC || d->seq > cx.adl_limit || (d->is_hidden && !hidden_too))
      continue;
    bool dup = false;
    for (Decl *e = list; e && !dup; e = e->next)
      dup = e->fn == d->fn;
    if (dup)
      continue;
    Decl *c = xcalloc(1, sizeof(Decl));
    copy_decl(c, d);
    c->next = list;
    list = c;
  }
  return list;
}

static Decl *adl_in(Scope *ns, Name *name, Decl *list) {
  list = append_functions(list, declared_here(ns, name), true);
  for (int i = 0; i < ns->nusings; i++)
    if (ns->usings[i]->is_inline && ns->usings[i]->parent == ns)
      list = adl_in(ns->usings[i], name, list);
  return list;
}

// The functions called name in the namespaces of the arguments' types, with
// those already found.
Decl *adl_lookup(Name *name, Node **args, int n, Decl *found) {
  Associated a = {0};
  for (int i = 0; i < n; i++) {
    if (args[i]->kind == ND_CXX_LIST)
      continue;
    if (args[i]->kind == ND_CXX_SET) {
      for (Decl *d = args[i]->cxx->set; d; d = d->next)
        associate(&a, d->fn->ty);
      continue;
    }
    associate(&a, args[i]->ty);
  }
  if (!a.n) {
    free(a.classes);
    return found;
  }
  Decl *list = append_functions(NULL, found, false);
  for (int i = 0; i < a.n; i++)
    list = adl_in(a.ns[i], name, list);
  for (int i = 0; i < a.nclasses; i++)
    for (Decl *d = a.classes[i].cls->hidden; d; d = d->next)
      if (d->name == name) {
        Decl *c = xcalloc(1, sizeof(Decl));
        copy_decl(c, d);
        c->next = list;
        list = c;
      }
  free(a.ns);
  free(a.classes);
  return list;
}

Node *call_expr(Node *f, Node **args, int n, Token *tok) {
  if (f->kind == ND_CXX_SET) {
    CxxInfo *x = f->cxx;
    if (x->pmf)
      return call_member_ptr(x->object, x->pmf, args, n, tok);
    Decl *set = x->adl ? adl_lookup(x->name, args, n, x->set) : x->set;
    if (x->adl && x->targs)
      set = with_explicit_args(set, x->targs);
    if (!set)
      error_tok(f->tok, "'%s' was not declared in this scope", x->name->s);
    CxxFunc *fn = overload(set, NULL, x->object, args, n, false, f->tok, false);
    for (Decl *d = set; d; d = d->next)
      if (d->fn == fn || (d->fn->is_pattern && d->fn->tmpl == fn->tmpl)) {
        check_access(d, x->naming && x->naming->kind == SC_CLASS ? x->naming->cls : NULL, f->tok);
        if (x->object && is_class(x->object->ty))
          check_protected(d, x->object->ty->cls, f->tok);
        break;
      }
    if (fn->cls && !fn->is_static && !x->object)
      error_tok(f->tok, "'%s' needs an object", func_str(fn));
    if (x->object && x->object->cxx && x->object->cxx->is_this)
      x->object = fn->is_static ? NULL : deref(this_expr(f->tok), f->tok);
    return call_function(fn, x->object, args, n, x->qualified, f->tok);
  }
  if (is_class(f->ty)) {
    Node *obj = materialize(f);
    Node *r = call_member(obj, operator_name(T_CALL), args, n, tok);
    if (r)
      return r;
    f = to_builtin(obj, WANT_POINTER, tok);
    if (!f)
      error_tok(tok, "'%s' cannot be called", cxx_type_str(obj->ty));
  }
  f = load(f);
  if (f->ty->kind != TY_PTR || f->ty->base->kind != TY_FUNC)
    error_tok(tok, "'%s' cannot be called", cxx_type_str(f->ty));
  return call_pointer(f, f->ty->base, NULL, NULL, args, n, tok);
}

// obj.name(args), or NULL if there is no such member.
Node *call_member(Node *obj, Name *name, Node **args, int n, Token *tok) {
  require_complete(obj->ty, tok);
  Decl *d = lookup_class(obj->ty->cls, name, LK_ALL);
  if (!d || d->kind != D_FUNC)
    return NULL;
  return call_expr(function_set(d, obj, obj->ty->cls->scope, false, tok), args, n, tok);
}

// parse.c's call of a library function by a __builtin_ name.
Node *cxx_library_call(Token **rest, Token *open, Obj *fn) {
  Node **args;
  int n = parse_args(rest, open, &args);
  Type *p = fn->ty->params;
  for (int i = 0; i < n; i++, p = p ? p->next : NULL)
    args[i] = p ? std_convert(args[i], p, open) : variadic_arg(args[i], open);
  if (p)
    error_tok(open, "too few arguments");
  Node *c = raw_call(fn_ref(fn, open), fn->ty->return_ty, args, n, open);
  c->nothrow = true;
  return c;
}

//
// Built-in operators
//

static bool is_arith(Type *ty) {
  return is_numeric(ty) && !ty->mclass && !(ty->kind == TY_ENUM && ty->is_scoped);
}

static bool is_object_ptr(Type *ty) {
  return ty->kind == TY_PTR && !ty->is_nullptr;
}

static noreturn void bad_operands(int op, Node *a, Node *b, Token *tok) {
  char *ta = a->kind == ND_CXX_SET ? "<function>" : cxx_type_str(a->ty);
  if (!b)
    error_tok(tok, "invalid operand of '%s': '%s'", token_spelling(op), ta);
  error_tok(tok, "invalid operands of '%s': '%s' and '%s'", token_spelling(op), ta,
            b->kind == ND_CXX_SET ? "<function>" : cxx_type_str(b->ty));
}

// The type both pointers convert to, or NULL.
Type *composite_pointer(Node *a, Node *b) {
  Type *x = a->ty, *y = b->ty;
  if (is_null_constant(a))
    return y;
  if (is_null_constant(b))
    return x;
  if (!is_object_ptr(x) || !is_object_ptr(y))
    return NULL;
  bool c = x->base->is_const || y->base->is_const, v = x->base->is_volatile || y->base->is_volatile;
  if (x->base->kind == TY_FUNC || y->base->kind == TY_FUNC)
    return converts(a, y) ? y : converts(b, x) ? x : NULL;
  Type *t = same_type_nocv(x->base, y->base) ? x->base
            : x->base->kind == TY_VOID       ? x->base
            : y->base->kind == TY_VOID       ? y->base
            : is_class(x->base) && is_class(y->base) && derived_from(x->base->cls, y->base->cls) ? y->base
            : is_class(x->base) && is_class(y->base) && derived_from(y->base->cls, x->base->cls) ? x->base
                                                                                                : NULL;
  if (!t && x->base->kind == TY_PTR && y->base->kind == TY_PTR) {
    // T** and const T* const*
    if (converts(b, pointer_to(cv_type(y->base, true, false))) && converts(a, y))
      return y;
    if (converts(b, x))
      return x;
  }
  return t ? pointer_to(cv_type(t, c, v)) : NULL;
}

static Node *pointer_offset(Node *p, Node *i, bool minus, Token *tok) {
  Type *e = p->ty->base;
  Type *elem = elem_type(e);
  if (e->kind == TY_FUNC || (is_class(elem) && !is_complete(elem, tok)) || (e->kind == TY_ARRAY && e->size < 0))
    error_tok(tok, "arithmetic on a pointer to '%s'", cxx_type_str(e));
  int64_t size = MAX(e->size, 1);
  i = cast(i, ty_intptr);
  if (i->kind == ND_NUM)
    i = num(i->val * size, ty_intptr, tok);
  else if (size != 1)
    i = typed(ND_MUL, i, num(size, ty_intptr, tok), ty_intptr, tok);
  if (i->kind == ND_NUM && !i->val)
    return p;
  if (i->kind == ND_NUM && minus) {
    i->val = -i->val;
    minus = false;
  }
  return typed(minus ? ND_SUB : ND_ADD, p, i, p->ty, tok);
}

static Type *arith_type(Type *a, Type *b) {
  if (is_integer(a))
    a = promote(a);
  if (is_integer(b))
    b = promote(b);
  return uncv(usual_arith_type(a, b));
}

// An operator with a vector. vector_operator() in vector.c checks it.
static Node *vector_operation(int op, Node *a, Node *b, Token *tok) {
  a = load(a);
  b = load(b);
  if (op == T_GT || op == T_GE) {
    Node *t = a;
    a = b;
    b = t;
  }
  static struct { int op; NodeKind kind; } kinds[] = {
    {T_PLUS, ND_ADD}, {T_MINUS, ND_SUB}, {T_STAR, ND_MUL}, {T_SLASH, ND_DIV}, {T_PERCENT, ND_MOD}, {T_AND, ND_BITAND},
    {T_OR, ND_BITOR}, {T_CARET, ND_BITXOR}, {T_SHL, ND_SHL}, {T_SHR, ND_SHR}, {T_EQ, ND_EQ}, {T_NE, ND_NE},
    {T_LT, ND_LT}, {T_GT, ND_LT}, {T_LE, ND_LE}, {T_GE, ND_LE}, {T_ANDAND, ND_LOGAND}, {T_OROR, ND_LOGOR}};
  for (size_t i = 0; i < sizeof(kinds) / sizeof(*kinds); i++)
    if (kinds[i].op == op) {
      Node *n = typed(kinds[i].kind, a, b, NULL, tok);
      vector_operator(n);
      return n;
    }
  bad_operands(op, a, b, tok);
}

static bool has_vector_type(Node *n) { return n->kind != ND_CXX_SET && n->kind != ND_CXX_LIST && is_vector(n->ty); }

static Node *operate(int op, Node *a, Node *b, Token *tok) {
  if (has_vector_type(a) || has_vector_type(b))
    return vector_operation(op, a, b, tok);
  Node *oa = a, *ob = b;
  Type *va = a->kind == ND_MEMBER && a->member->is_bitfield ? value_type(a) : NULL;
  Type *vb = b->kind == ND_MEMBER && b->member->is_bitfield ? value_type(b) : NULL;
  if (op == T_ANDAND || op == T_OROR) {
    a = contextual_bool(a);              // first: it may make a temporary
    cx.cond++;
    b = contextual_bool(b);
    cx.cond--;
    return typed(op == T_ANDAND ? ND_LOGAND : ND_LOGOR, a, b, ty_bool, tok);
  }
  if ((op == T_EQ || op == T_NE) &&
      ((a->kind == ND_CXX_SET && b->ty->mclass) || (b->kind == ND_CXX_SET && a->ty->mclass) || a->ty->mclass || b->ty->mclass)) {
    if (a->kind == ND_CXX_SET)
      a = convert(a, uncv(b->ty), NULL, tok);
    if (b->kind == ND_CXX_SET)
      b = convert(b, uncv(a->ty), NULL, tok);
    if ((!a->ty->mclass && !is_null_constant(a)) || (!b->ty->mclass && !is_null_constant(b)))
      bad_operands(op, a, b, tok);
    return compare_member_ptrs(op, a, b, tok);
  }
  if (a->kind == ND_CXX_SET && b->kind != ND_CXX_SET && b->ty->kind == TY_PTR)
    a = convert(a, uncv(b->ty), NULL, tok);
  if (b->kind == ND_CXX_SET && a->kind != ND_CXX_SET && a->ty->kind == TY_PTR)
    b = convert(b, uncv(a->ty), NULL, tok);
  a = load(a);
  b = load(b);
  Type *x = a->ty, *y = b->ty;
  if (va)
    a = cast(a, va), x = a->ty;
  if (vb)
    b = cast(b, vb), y = b->ty;
  bool num2 = is_arith(x) && is_arith(y);

  NodeKind kind;
  switch (op) {
  case T_PLUS:
    if (is_object_ptr(x) && is_arith(y) && is_integer(y))
      return pointer_offset(a, b, false, tok);
    if (is_object_ptr(y) && is_arith(x) && is_integer(x))
      return pointer_offset(b, a, false, tok);
    kind = ND_ADD;
    break;
  case T_MINUS:
    if (is_object_ptr(x) && is_arith(y) && is_integer(y))
      return pointer_offset(a, b, true, tok);
    if (is_object_ptr(x) && is_object_ptr(y)) {
      if (!same_type_nocv(x->base, y->base) || x->base->kind == TY_FUNC)
        bad_operands(op, oa, ob, tok);
      if (x->base->kind != TY_VOID)
        require_complete(x->base, tok);
      Node *d = typed(ND_SUB, cast(a, ty_intptr), cast(b, ty_intptr), ty_intptr, tok);
      int64_t size = MAX(x->base->size, 1);
      if (size > 1) {
        d = typed(ND_DIV, d, num(size, ty_intptr, tok), ty_intptr, tok);
        d->exact = true;
      }
      return d;
    }
    kind = ND_SUB;
    break;
  case T_STAR: kind = ND_MUL; break;
  case T_SLASH: kind = ND_DIV; break;
  case T_PERCENT: kind = ND_MOD; break;
  case T_AND: kind = ND_BITAND; break;
  case T_OR: kind = ND_BITOR; break;
  case T_CARET: kind = ND_BITXOR; break;
  case T_SHL:
  case T_SHR: {
    if (!num2 || !is_integer(x) || !is_integer(y))
      bad_operands(op, oa, ob, tok);
    Type *t = promote(x);
    return typed(op == T_SHL ? ND_SHL : ND_SHR, cast(a, t), cast(b, promote(y)), t, tok);
  }
  case T_EQ:
  case T_NE:
  case T_LT:
  case T_GT:
  case T_LE:
  case T_GE: {
    bool eq = op == T_EQ || op == T_NE;
    if (num2) {
      if (!eq && (is_complex(x) || is_complex(y)))
        bad_operands(op, oa, ob, tok);
      Type *t = arith_type(x, y);
      a = cast(a, t);
      b = cast(b, t);
    } else if (x->kind == TY_ENUM && same_type_nocv(x, y)) {
      a = cast(a, uncv(tx(x)->enum_base));
      b = cast(b, uncv(tx(x)->enum_base));
    } else if (x->is_nullptr && y->is_nullptr) {
      return comma(comma(has_effects(a) ? a : NULL, has_effects(b) ? b : NULL), num(op == T_EQ || op == T_LE || op == T_GE, ty_bool, tok));
    } else {
      Type *t = (is_object_ptr(x) || is_object_ptr(y)) ? composite_pointer(a, b) : NULL;
      if (!t || (!eq && (is_null_constant(a) || is_null_constant(b)) ))
        bad_operands(op, oa, ob, tok);
      a = std_convert(a, t, tok);
      b = std_convert(b, t, tok);
    }
    if (op == T_GT || op == T_GE) {
      Node *t = a;
      a = b;
      b = t;
    }
    kind = op == T_EQ ? ND_EQ : op == T_NE ? ND_NE : op == T_LT || op == T_GT ? ND_LT : ND_LE;
    return typed(kind, a, b, ty_bool, tok);
  }
  case T_SPACESHIP:
    a = three_way(a, b, tok);
    if (a)
      return a;
    bad_operands(op, oa, ob, tok);
  default:
    bad_operands(op, oa, ob, tok);
  }
  if (!num2 || (kind >= ND_MOD && kind <= ND_BITXOR && !(is_integer(x) && is_integer(y))))
    bad_operands(op, oa, ob, tok);
  Type *t = arith_type(x, y);
  return typed(kind, cast(a, t), cast(b, t), t, tok);
}

// A builtin binary operator. The left operand is evaluated first: a rule for
// shifts, and what other compilers do for the rest.
Node *arith(int op, Node *a, Node *b, Token *tok) {
  if (op == T_ANDAND || op == T_OROR || a->kind == ND_CXX_SET || b->kind == ND_CXX_SET || !has_effects(b) ||
      a->ty->kind == TY_VOID || (is_class(a->ty) && !a->ty->mclass) || a->kind == ND_NUM ||
      !(op == T_SHL || op == T_SHR || has_effects(a)))
    return operate(op, a, b, tok);
  Node *pre = NULL;
  Type *v = a->kind == ND_MEMBER ? value_type(a) : NULL;
  a = load(a);
  a = save_value(v ? cast(a, v) : a, &pre);
  return comma(pre, operate(op, a, b, tok));
}

static void check_modifiable(Node *a, Token *tok) {
  if (cat_of(a) != CAT_LVALUE)
    error_tok(tok, "not an lvalue");
  if (a->ty->kind == TY_FUNC || a->ty->kind == TY_ARRAY || a->ty->kind == TY_VOID || a->kind == ND_CXX_SET)
    error_tok(tok, "cannot assign to a value of type '%s'", a->kind == ND_CXX_SET ? "<function>" : cxx_type_str(a->ty));
  if (a->ty->is_const && a->cxx && a->cxx->capture && a->cxx->capture->is_copy && !a->cxx->capture->member->ty->is_const)
    error_tok(tok, "a captured copy cannot be changed in a lambda that is not mutable");
  if (a->ty->is_const)
    error_tok(tok, "cannot assign to an object of the const type '%s'", cxx_type_str(a->ty));
}

static Node *assign_op(int op, Node *a, Node *b, Token *tok) {
  check_modifiable(a, tok);
  Type *ty = uncv(a->ty);
  if (op == T_ASSIGN) {
    if (b->kind == ND_CXX_LIST && b->cxx->n > 1)
      error_tok(tok, "a scalar cannot be assigned a list of %d values", b->cxx->n);
    b = convert(b, ty, "an assignment", tok);
    if (ty->kind == TY_STRUCT && ty->mclass)
      b = class_value(b);
    if (!is_simple(a) && has_effects(a) && has_effects(b)) {
      Node *pre = NULL;
      b = save_value(b, &pre);
      return comma(pre, assign_node(a, b));
    }
    return assign_node(a, b);
  }
  Node *pre = NULL;
  if (has_effects(b))
    b = save_value(load(b), &pre);
  Node *g = save_glvalue(a, &pre);
  Node *v = arith(op, copy_glvalue(g), b, tok);
  if (!is_arith(ty) && !is_object_ptr(ty) && !is_vector(ty))
    bad_operands(op, a, b, tok);
  if (is_vector(v->ty) != is_vector(ty) || ty->kind == TY_ENUM || (v->ty->kind == TY_PTR && ty->kind != TY_PTR))
    error_tok(tok, "cannot convert '%s' to '%s'", cxx_type_str(v->ty), cxx_type_str(ty));
  return comma(pre, assign_node(g, cast(v, ty)));
}

static bool overloadable(Node *n) {
  return n->kind != ND_CXX_SET && n->kind != ND_CXX_LIST && (is_class(n->ty) || n->ty->kind == TY_ENUM);
}

// The functions that an operator with n operands may call: members of the first
// one, and others.
void operator_functions(int op, Node **all, int n, Decl **members, Decl **others) {
  Name *name = operator_name(op);
  *members = *others = NULL;
  if (is_class(all[0]->ty) && all[0]->kind != ND_CXX_SET) {
    *members = lookup_class(all[0]->ty->cls, name, LK_ALL);
    if (*members && (*members)->kind != D_FUNC)
      *members = NULL;
  }
  if (op != T_ASSIGN && op != T_CALL && op != T_INDEX && op != T_ARROW)
    *others = adl_lookup(name, all, n, lookup_nonmember(name));
}

// Tries the operator functions for the operands; NULL if none fits.
static Node *user_operator(int op, Node **args, int n, bool postfix, Token *tok) {
  bool any = false;
  for (int i = 0; i < n; i++)
    any |= overloadable(args[i]);
  if (!any)
    return NULL;
  Node *zero = postfix ? num(0, ty_int, tok) : NULL;
  Node *all[3] = {args[0], n > 1 ? args[1] : zero, NULL};
  int total = n + postfix;

  bool incomplete = is_class(args[0]->ty) && args[0]->kind != ND_CXX_SET && !is_complete(args[0]->ty, tok);
  if (incomplete && op == T_AND && n == 1)           // the address needs no members
    return NULL;
  Decl *members, *others;
  operator_functions(op, all, n, &members, &others);
  if (incomplete && !others)
    require_complete(args[0]->ty, tok);
  if (!members && !others && !(n == 2 && is_rewritable(op)))
    return NULL;
  return pick_operator(members, others, all, total, op, tok);
}

static bool pairs_pointers(int op) {
  return op == T_EQ || op == T_NE || op == T_LT || op == T_GT || op == T_LE || op == T_GE || op == T_SPACESHIP;
}

Node *binary_op(int op, Node *a, Node *b, Token *tok) {
  if (op == T_DOT_STAR)
    return member_ptr_access(a, b, tok);
  if (op == T_ARROW_STAR && !(is_class(a->ty) && a->kind != ND_CXX_SET)) {
    a = load(a);
    if (a->ty->kind != TY_PTR)
      bad_operands(op, a, b, tok);
    return member_ptr_access(deref(a, tok), b, tok);
  }
  if (overloadable(a) || overloadable(b)) {
    Node *args[2] = {a, b};
    Node *r = user_operator(op, args, 2, false, tok);
    if (r)
      return r;
    a = args[0];
    b = args[1];
    if (op == T_COMMA)
      goto builtin;
    if (op == T_ANDAND || op == T_OROR)
      goto builtin;
    int asg = assignment_operator(op);
    if (is_class(a->ty) && a->kind != ND_CXX_SET) {
      if (op == T_ASSIGN)
        error_tok(tok, "no operator= of '%s' accepts '%s'", cxx_type_str(a->ty),
                  b->kind == ND_CXX_LIST ? "{...}" : b->kind == ND_CXX_SET ? "<function>" : cxx_type_str(b->ty));
      Node *c = to_operand(a, pairs_pointers(op) && !is_class(b->ty) ? b : NULL, WANT_SCALAR, tok);
      if (!c || (asg && cat_of(c) != CAT_LVALUE))
        bad_operands(op, a, b, tok);
      a = c;
    }
    if (is_class(b->ty) && b->kind != ND_CXX_SET && b->kind != ND_CXX_LIST) {
      if (op == T_ASSIGN)
        goto builtin;
      bool shift = op == T_SHL || op == T_SHR || op == T_PERCENT || op == T_SHL_EQ || op == T_SHR_EQ;
      Node *c = to_operand(b, pairs_pointers(op) ? a : NULL, shift ? WANT_INTEGER : WANT_SCALAR, tok);
      if (!c)
        bad_operands(op, a, b, tok);
      b = c;
    }
  }
builtin:
  if (op == T_COMMA) {
    if (b->kind == ND_CXX_SET)
      return b;
    return comma(discard(a), b);
  }
  if (b->kind == ND_CXX_LIST && op != T_ASSIGN)
    error_tok(b->tok, "a braced list is not allowed here");
  if (op == T_ASSIGN)
    return assign_op(op, a, b, tok);
  int asg = assignment_operator(op);
  return asg ? assign_op(asg, a, b, tok) : arith(op, a, b, tok);
}

// An expression whose value is not used.
Node *discard(Node *e) {
  if (e->kind == ND_CXX_SET) {
    Node *f = load(e);
    return e->cxx->object ? f : num(0, ty_int, e->tok);  // a function's name does nothing
  }
  if (e->kind == ND_CXX_LIST)
    error_tok(e->tok, "a braced list is not allowed here");
  if (e->kind == ND_CXX_PRV)
    return materialize(e);
  return e;
}

Node *unary_op(int op, Node *a, bool postfix, Token *tok) {
  if (op == T_AND && a->kind == ND_CXX_SET)
    error_tok(tok, "invalid use of '&'");
  if (overloadable(a)) {
    Node *r = user_operator(op, &a, 1, postfix, tok);
    if (r)
      return r;
    if (is_class(a->ty) && op != T_AND && op != T_NOT) {
      Node *c = to_builtin(a, op == T_STAR ? WANT_POINTER : op == T_TILDE ? WANT_INTEGER : WANT_SCALAR, tok);
      if (!c)
        bad_operands(op, a, NULL, tok);
      a = c;
    }
  }
  switch (op) {
  case T_AND:
    if (a->kind == ND_MEMBER && a->member->is_bitfield)
      error_tok(tok, "the address of a bit-field");
    if (cat_of(a) != CAT_LVALUE)
      error_tok(tok, "the address of a value that is not an lvalue");
    return addr_of(a);
  case T_STAR:
    a = load(a);
    if (!is_object_ptr(a->ty) || a->ty->base->kind == TY_VOID)
      bad_operands(op, a, NULL, tok);
    return deref(a, tok);
  case T_NOT:
    if (is_vector(a->ty))
      goto vector;
    return typed(ND_NOT, contextual_bool(a), NULL, ty_bool, tok);
  case T_PLUS:
  case T_MINUS:
  case T_TILDE: {
    Type *v = a->kind == ND_MEMBER ? value_type(a) : NULL;
    a = load(a);
    if (v && is_arith(a->ty))
      a = cast(a, v);
    if (op == T_PLUS && (is_object_ptr(a->ty) || is_vector(a->ty)))
      return a;
    if (is_vector(a->ty))
      goto vector;
    if (!is_arith(a->ty) || (op == T_TILDE && is_flonum(a->ty)))
      bad_operands(op, a, NULL, tok);
    if (is_integer(a->ty))
      a = cast(a, promote(a->ty));
    if (op == T_PLUS)
      return a;
    if (op == T_MINUS && a->kind == ND_NUM && !nx(a)->wide && is_integer(a->ty) && a->ty->size <= 8)
      return num(truncate_int((int64_t)(0 - (uint64_t)a->val), a->ty), a->ty, tok);
    if (op == T_MINUS && a->kind == ND_NUM && is_flonum(a->ty))
      return new_float_node(-nx(a)->fval, a->ty, tok);
    return typed(op == T_MINUS ? ND_NEG : ND_BITNOT, a, NULL, a->ty, tok);
  }
  case T_INC:
  case T_DEC: {
    check_modifiable(a, tok);
    Type *ty = uncv(a->ty);
    if ((!is_arith(ty) && !is_object_ptr(ty) && !is_vector(ty)) || ty->kind == TY_ENUM || (ty->kind == TY_BOOL && (op == T_DEC || opt_cxx_version >= 201703)))
      bad_operands(op, a, NULL, tok);
    Node *pre = NULL;
    Node *g = save_glvalue(a, &pre);
    int o = op == T_INC ? T_PLUS : T_MINUS;
    Node *one = num(1, ty_int, tok);
    if (!postfix)
      return comma(pre, assign_node(copy_glvalue(g), cast(arith(o, copy_glvalue(g), one, tok), ty)));
    Obj *t = plain_temp(ty, tok);
    Node *old = assign_node(var_node(t, tok), load(copy_glvalue(g)));
    Node *v = cast(arith(o, set_cat(var_node(t, tok), CAT_PRVALUE), one, tok), ty);
    return comma(comma(comma(pre, old), assign_node(g, v)), set_cat(var_node(t, tok), CAT_PRVALUE));
  }
  }
  bad_operands(op, a, NULL, tok);
vector:;
  Node *n = typed(op == T_NOT ? ND_NOT : op == T_MINUS ? ND_NEG : ND_BITNOT, load(a), NULL, NULL, tok);
  vector_operator(n);
  return n;
}

//
// Casts
//

// Whether the types differ only in const and volatile, at any level.
static bool similar(Type *a, Type *b) {
  while ((a->kind == TY_PTR && b->kind == TY_PTR && !a->mclass && !b->mclass && !a->is_nullptr && !b->is_nullptr) ||
         (a->kind == TY_ARRAY && b->kind == TY_ARRAY && a->array_len == b->array_len)) {
    a = a->base;
    b = b->base;
  }
  return same_type_nocv(a, b);
}

static Node *const_cast_to(Node *e, Type *ty, Token *tok) {
  if (e->kind == ND_CXX_SET || e->kind == ND_CXX_LIST)
    return NULL;
  if (is_ref(ty)) {
    if (!similar(e->ty, ty->base) || ty->base->kind == TY_FUNC || (ty->ref == 1 && cat_of(e) != CAT_LVALUE))
      return NULL;
    return set_cat(view_as(materialize(e), ty->base), ty->ref == 1 ? CAT_LVALUE : CAT_XVALUE);
  }
  if (ty->kind != TY_PTR && !ty->mclass)       // e is not used up yet
    return NULL;
  e = load(e);
  Type *a = e->ty, *b = ty;
  if (a->kind == TY_PTR && b->kind == TY_PTR && a->is_nullptr && b->is_nullptr)
    return e;
  if (a->kind != b->kind || (a->kind != TY_PTR && !a->mclass) || a->is_nullptr != b->is_nullptr)
    return NULL;
  if (a->base->kind == TY_FUNC)
    return NULL;
  while (a->kind == TY_PTR && b->kind == TY_PTR && !a->mclass && !b->mclass) {
    a = a->base;
    b = b->base;
  }
  if (!same_type_nocv(a, b))
    return NULL;
  (void)tok;
  return cast(e, uncv(ty));
}

static Node *reinterpret_cast_to(Node *e, Type *ty, Token *tok) {
  if (e->kind == ND_CXX_LIST)
    return NULL;
  if (e->kind == ND_CXX_SET) {
    bool ambiguous;
    if (!resolve_address(e, ty, &ambiguous) && !single_function(e))
      return NULL;
    if (is_ref(ty))
      e = fn_expr(single_function(e), tok);
    else if (!resolve_address(e, ty, &ambiguous) && single_function(e)->cls && !single_function(e)->is_static)
      return NULL;
    else
      e = resolve_address(e, ty, &ambiguous) ? std_convert(e, ty, tok) : load(e);
  }
  if (is_ref(ty)) {
    if (!is_glvalue(e) || (ty->ref == 1 && cat_of(e) != CAT_LVALUE))
      return NULL;
    Node *p = cast(addr_of(e), pointer_to(ty->base));
    return set_cat(typed(ND_DEREF, p, NULL, ty->base, tok), ty->ref == 1 ? CAT_LVALUE : CAT_XVALUE);
  }
  if (is_class(e->ty) || is_class(ty))
    return NULL;
  e = load(e);
  ty = uncv(ty);
  Type *from = e->ty;
  if (from->mclass || ty->mclass)
    return from->mclass && ty->mclass && from->kind == ty->kind ? retype(e, ty) : NULL;
  if (same_type(from, ty))
    return e;
  if (is_vector(from) || is_vector(ty)) {   // the bits stay
    bool fits = from->size == ty->size && (is_vector(from) || is_integer(from)) && (is_vector(ty) || is_integer(ty));
    return fits ? cast(e, ty) : NULL;
  }
  bool fp = is_object_ptr(from), tp = is_object_ptr(ty);
  if ((fp && tp) || (tp && is_integer(from)))
    return cast(tp && is_integer(from) && from->size < ty->size ? cast(e, from->is_unsigned ? ty_uintptr : ty_intptr) : e, ty);
  if ((fp || from->is_nullptr) && is_integer(ty) && ty->kind != TY_BOOL && ty->size >= from->size)
    return cast(e, ty);
  return NULL;
}

// static_cast<const T &>(e) through a temporary that only an explicit
// conversion makes.
static Node *explicit_ref(Node *e, Type *ty, Token *tok) {
  Type *t = ty->base;
  if (ty->ref == 1 && !(t->is_const && !t->is_volatile))
    return NULL;
  Node *v = try_static_cast(e, uncv(t), false, tok);
  if (!v)
    return NULL;
  v = materialize(v);
  v = view_as(v, t);
  return set_cat(v, ty->ref == 1 ? CAT_LVALUE : CAT_XVALUE);
}

// static_cast without what only a C-style cast may do; NULL if it is invalid.
static Node *try_static_cast(Node *e, Type *ty, bool unchecked, Token *tok) {
  if (ty->kind == TY_VOID) {
    e = discard(e);
    return typed(ND_CAST, is_class(e->ty) ? addr_of(e) : e, NULL, ty_void, tok);
  }
  bool plain = e->kind != ND_CXX_SET && e->kind != ND_CXX_LIST;
  if (is_ref(ty)) {
    Type *t = ty->base;
    if (plain && is_class(t) && is_class(e->ty) && t->cls != e->ty->cls && is_glvalue(e) && derived_from(t->cls, e->ty->cls)) {
      if (!t->is_const && e->ty->is_const)
        return NULL;
      if (!unchecked && !base_access_ok(t->cls, e->ty->cls))
        error_tok(tok, "'%s' is an inaccessible base of '%s'", cxx_type_str(e->ty), cxx_type_str(t));
      int64_t off = base_offset(t->cls, e->ty->cls, tok);
      Node *p = downcast(addr_of(e), off, pointer_to(t), tok);
      return set_cat(typed(ND_DEREF, p, NULL, t, tok), ty->ref == 1 ? CAT_LVALUE : CAT_XVALUE);
    }
    if (plain && ty->ref == 2 && is_glvalue(e) && (same_type_nocv(e->ty, t) || (is_class(e->ty) && is_class(t) && derived_from(e->ty->cls, t->cls)))) {
      if ((e->ty->is_const && !t->is_const) || (e->ty->is_volatile && !t->is_volatile))
        return NULL;
      if (e->kind == ND_MEMBER && e->member->is_bitfield)
        return NULL;
      Node *g = is_class(t) ? upcast(e, t->cls, tok, unchecked) : e;
      return set_cat(view_as(g, t), t->kind == TY_FUNC ? CAT_LVALUE : CAT_XVALUE);
    }
    return converts(e, ty) ? convert_known(e, ty, NULL, tok) : explicit_ref(e, ty, tok);
  }
  if (is_class(ty)) {
    require_complete(ty, tok);
    if (plain && is_class(e->ty) && e->ty->cls == ty->cls && cat_of(e) == CAT_PRVALUE)
      return as_prvalue(e);
    if (e->kind == ND_CXX_LIST)
      return convert_known(e, uncv(ty), NULL, tok);
    Node *dest;
    Node *p = new_prvalue(uncv(ty), tok, &dest);
    p->cxx->init = init_direct(dest, uncv(ty), &e, 1, tok);
    return p;
  }
  Node *r = convert_direct(e, ty, tok);
  if (r)
    return r;
  if (!plain || is_class(e->ty))
    return NULL;
  Type *from = e->ty;
  ty = uncv(ty);
  if (is_numeric(ty) && !ty->mclass && is_numeric(from) && !from->mclass) {
    e = load(e);
    if (from->kind == TY_ENUM && tx(from)->enum_base)
      e = cast(e, uncv(tx(from)->enum_base));
    return cast(e, ty);
  }
  if (is_object_ptr(ty)) {
    e = load(e);
    from = e->ty;
    if (!is_object_ptr(from))
      return NULL;
    Type *a = from->base, *b = ty->base;
    if ((a->is_const && !b->is_const) || (a->is_volatile && !b->is_volatile))
      return NULL;
    if (a->kind == TY_VOID && b->kind != TY_FUNC)
      return cast(e, ty);
    if (is_class(a) && is_class(b) && derived_from(b->cls, a->cls)) {
      if (!unchecked && !base_access_ok(b->cls, a->cls))
        error_tok(tok, "'%s' is an inaccessible base of '%s'", cxx_type_str(a), cxx_type_str(b));
      return downcast(e, base_offset(b->cls, a->cls, tok), ty, tok);
    }
    return NULL;
  }
  if (ty->mclass && from->mclass && ty->kind == from->kind && derived_from(from->mclass->cls, ty->mclass->cls))
    return std_convert(e, ty, tok);
  return NULL;
}

// The pointer p to a base moved back to the object of the class it is in.
static Node *downcast(Node *p, int64_t off, Type *ty, Token *tok) {
  if (!off)
    return cast(p, ty);
  bool nonnull = p->kind == ND_ADDR;
  Node *pre = NULL;
  Node *v = nonnull ? p : save_value(p, &pre);
  Node *moved = cast(typed(ND_ADD, v, num(-off, ty_intptr, tok), p->ty, tok), ty);
  if (nonnull)
    return moved;
  Node *c = new_node(ND_COND, tok);
  nxw(c)->cond = arith(T_NE, copy_glvalue(v), num(0, v->ty, tok), tok);
  nxw(c)->then = moved;
  nxw(c)->els = num(0, ty, tok);
  c->ty = ty;
  return comma(pre, c);
}

static Node *static_cast_to(Node *e, Type *ty, Token *tok) {
  Node *r = try_static_cast(e, ty, false, tok);
  if (!r)
    error_tok(tok, "invalid cast from '%s' to '%s'", e->kind == ND_CXX_SET ? "<function>" : cxx_type_str(e->ty),
              cxx_type_str(ty));
  return r;
}

static Node *try_c_style_cast(Node *e, Type *ty, Token *tok) {
  Node *r = const_cast_to(e, ty, tok);
  if (r)
    return r;
  // A static_cast may be followed by a const_cast: cast to the type with the
  // source's qualifiers.
  Type *t = ty;
  bool plain = e->kind != ND_CXX_SET && e->kind != ND_CXX_LIST;
  if (plain && ty->kind == TY_PTR && ty->base->kind != TY_FUNC) {
    Type *from = e->ty->kind == TY_ARRAY || is_ref(ty) ? NULL : e->ty->kind == TY_PTR ? e->ty->base : NULL;
    if (e->ty->kind == TY_ARRAY && !is_ref(ty))
      from = e->ty->base;
    if (is_ref(ty) )
      from = e->ty;
    if (from && (from->is_const || from->is_volatile)) {
      Type *b = cv_type(ty->base, elem_type(from)->is_const, elem_type(from)->is_volatile);
      t = is_ref(ty) ? ref_to(b, ty->ref) : pointer_to(b);
    }
  }
  // To a base: access does not count.
  bool is_lval = plain && is_ref(t) && t->ref == 1 && cat_of(e) == CAT_LVALUE;
  Type *from = !plain ? NULL : is_lval ? e->ty : is_object_ptr(t) && is_object_ptr(e->ty) ? e->ty->base : NULL;
  Type *to = t->base;
  if (from && is_class(from) && is_class(to) && from->cls != to->cls && derived_from(from->cls, to->cls) &&
      (to->is_const || !from->is_const) && (to->is_volatile || !from->is_volatile))
    r = is_lval ? set_cat(view_as(upcast(e, to->cls, tok, true), to), CAT_LVALUE) : cast(upcast_ptr(load(e), to->cls, tok, true), t);
  else if (!(plain && is_object_ptr(ty) && !is_class(e->ty) && !static_cast_fits(e, t)))
    r = try_static_cast(e, t, true, tok);
  if (r)
    return t == ty ? r : is_ref(ty) ? view_as(r, ty->base) : cast(r, ty);
  if (plain && is_object_ptr(ty)) {
    Type *from = e->ty;
    if (from->kind == TY_ARRAY || from->kind == TY_FUNC)
      e = load(e);
  }
  return reinterpret_cast_to(e, ty, tok);
}

static Node *c_style_cast(Node *e, Type *ty, Token *tok) {
  Node *r = try_c_style_cast(e, ty, tok);
  if (!r)
    error_tok(tok, "invalid cast from '%s' to '%s'", e->kind == ND_CXX_SET ? "<function>" : cxx_type_str(e->ty),
              cxx_type_str(ty));
  return r;
}


// Whether try_static_cast can make the pointer type t of e, without errors for
// what a reinterpret_cast can do.
bool static_cast_fits(Node *e, Type *t) {
  if (e->ty->kind != TY_PTR || e->ty->is_nullptr)
    return true;
  Type *a = e->ty->base, *b = t->base;
  if (!is_class(a) || !is_class(b))
    return true;
  return derived_from(a->cls, b->cls) || derived_from(b->cls, a->cls);
}

//
// Unary expressions and above
//

typedef struct {
  Token *tok, *end;
  Type *ty;
} TryTypeId;

static void try_type_id(void *arg) {
  TryTypeId *t = arg;
  t->ty = parse_type_id(&t->end, t->tok);
  t->end = skip_tok(t->end, T_RPAREN);
  if (t->ty->kind == TY_FUNC)
    error_tok(t->tok, "not a cast");
}

// (T) in front of an expression: returns the type and the token after ')'.
static Type *cast_type(Token **rest, Token *tok) {
  TryTypeId t = {tok->next};
  if ((cx.scope->has_packs && fold_dots(tok)) || !starts_type(tok->next))
    return NULL;
  bool no_gt = cx.no_gt;
  cx.no_gt = false;
  bool ok = cxx_try(try_type_id, &t);
  cx.no_gt = no_gt;
  if (!ok)
    return NULL;
  *rest = t.end;
  return t.ty;
}

static Node *sizeof_expr(Token **rest, Token *tok) {
  Token *start = tok;
  bool is_align = is(tok, T_ALIGNOF);
  tok = tok->next;
  if (is(tok, T_ELLIPSIS)) {
    Token *name = skip_tok(tok->next, T_LPAREN);
    int n = pack_size(name);
    *rest = skip_tok(name->next, T_RPAREN);
    return num(n, ty_uintptr, start);
  }
  Type *ty = is(tok, T_LPAREN) ? cast_type(&tok, tok) : NULL;
  Node *e = NULL;
  if (ty && is(tok, T_LBRACE)) {
    cx.uneval++;
    functional_cast(&tok, tok, ty);
    cx.uneval--;
  }
  if (!ty) {
    cx.uneval++;
    e = parse_unary(&tok, tok);
    cx.uneval--;
    if (e->kind == ND_MEMBER && e->member->is_bitfield)
      error_tok(start, "sizeof of a bit-field");
    if (e->kind == ND_CXX_SET)
      error_tok(start, "sizeof of a function");
    ty = e->ty;
  }
  *rest = tok;
  ty = nonref(ty);
  if (ty->kind == TY_FUNC || ty->kind == TY_VOID)
    return num(1, ty_uintptr, start);
  require_complete(ty, start);
  if (is_align && e && e->kind == ND_VAR)
    return num(e->var->align, ty_uintptr, start);
  return num(is_align ? MAX(ty->align, elem_type(ty)->align) : ty->size, ty_uintptr, start);
}

// Whether evaluating n calls a function.
bool calls_function(Node *n) {
  if (!n)
    return false;
  if (n->kind == ND_FUNCALL)
    return true;
  if (n->kind == ND_CXX_PRV)
    return calls_function(n->cxx->init);
  for (int i = 0; n->kind == ND_CXX_LIST && i < n->cxx->n; i++)
    if (calls_function(n->cxx->elems[i]))
      return true;
  for (Node *a = n->kind == ND_FUNCALL ? n->args : n->kind == ND_STMT_EXPR || n->kind == ND_BLOCK ? n->body : NULL; a; a = a->next)
    if (calls_function(a))
      return true;
  return calls_function(n->lhs) || calls_function(n->rhs) ||
         calls_function(nx(n)->cond) || calls_function(nx(n)->then) ||
         calls_function(nx(n)->els);
}

static bool is_postfix(Token *tok) {
  return is(tok, T_LPAREN) || is(tok, T_LBRACKET) || is(tok, T_DOT) || is(tok, T_ARROW) || is(tok, T_INC) || is(tok, T_DEC);
}

static Node *address_of(Token **rest, Token *tok) {
  Token *start = tok;
  tok = tok->next;
  // &C::member makes a pointer to a member.
  Token *t = tok;
  if (is(tok, T_SCOPE) || is_qualified(tok)) {
    Scope *sc = nested_name(&t, tok);
    if (sc->kind == SC_CLASS && (t->kind == TK_IDENT || is(t, T_OPERATOR))) {
      Type *conv = NULL;
      Token *at = t;
      Name *name = is(t, T_OPERATOR) ? operator_id(&t, t->next, &conv) : name_of(t);
      if (at == t)
        t = t->next;
      Decl *d = lookup_in(sc, name, LK_ALL);
      Token *angle = d && is(t, T_LT) && names_template(d) ? skip_angles(t) : NULL;
      if (is_postfix(angle ? angle->next : t))
        d = NULL;                      // the address of what a call or access gives
      if (d && real_decl(d)->kind == D_FIELD) {
        *rest = t;
        check_access(d, sc->cls, at);
        Decl *r = real_decl(d);
        CxxClass *c = r->scope->cls;
        int64_t off = 0;
        bool early = !c->is_complete && !c->in_template && early_offset(c, r->member, &off);
        if (early)                     // in place of what is not known yet
          off -= r->member->offset;
        for (; dx(r)->inner; r = dx(r)->inner)
          off += r->member->offset;
        if (r->member->is_bitfield || is_ref(r->ty))
          error_tok(at, "a pointer to a %s", is_ref(r->ty) ? "reference member" : "bit-field");
        if (!early)
          require_complete(c->ty, at);
        return num(off + r->member->offset, member_ptr_to(r->ty, c), start);
      }
      if (d && d->kind == D_FUNC) {
        *rest = t;
        Node *n = function_set(d, NULL, sc, true, at);
        if (angle)
          explicit_args(n, rest, t);
        n->cxx->is_address = true;
        CxxFunc *fn = single_function(n);
        if (fn && fn->cls && !fn->is_static) {
          check_access(d, sc->cls, at);
          need_type(fn, at);
          need_noexcept(fn);
          if (cx.no_gt)                // as a template argument it is the function that matters
            return n;
          return member_function_ptr(fn, member_ptr_to(fn->ty, fn->cls), at);
        }
        return n;
      }
    }
  }
  Node *e = parse_cast(rest, tok);
  if (e->kind == ND_CXX_SET) {
    CxxFunc *fn = single_function(e);
    if (fn && (!fn->cls || fn->is_static))
      return load(e);
    e->cxx->object = NULL;
    e->cxx->is_address = true;
    return e;
  }
  return unary_op(T_AND, e, false, start);
}

static Node *parse_unary(Token **rest, Token *tok) {
  if (tok->kind == TK_PUNCT) {
    switch (tok->val) {
    case T_PLUS:
    case T_MINUS:
    case T_NOT:
    case T_TILDE:
    case T_STAR: {
      Node *e = parse_cast(rest, tok->next);
      if (is(tok, T_STAR) && e->kind == ND_CXX_SET)
        return e;
      return unary_op(tok->val, e, false, tok);
    }
    case T_AND:
      return address_of(rest, tok);
    case T_INC:
    case T_DEC:
      return unary_op(tok->val, parse_cast(rest, tok->next), false, tok);
    case T_ANDAND:
      if (tok->next->kind == TK_IDENT && cur_fn) {
        Node *n = new_node(ND_LABEL_VAL, tok);
        nxw(n)->label = xstrndup(tok->next->loc, tok->next->len);
        nxw(n)->goto_next = pending_gotos;
        pending_gotos = n;
        n->ty = pointer_to(ty_void);
        *rest = tok->next->next;
        return n;
      }
      break;
    }
  } else if (tok->kind == TK_KEYWORD) {
    switch (tok->val) {
    case T_SIZEOF:
    case T_ALIGNOF:
      return sizeof_expr(rest, tok);
    case T_NOEXCEPT: {
      Token *t = skip_tok(tok->next, T_LPAREN);
      bool no_gt = cx.no_gt;
      cx.no_gt = false;
      cx.uneval++;
      Node *e = parse_expr(&t, t);
      cx.uneval--;
      cx.no_gt = no_gt;
      *rest = skip_tok(t, T_RPAREN);
      return num(!may_throw(e), ty_bool, tok);
    }
    case T_NEW:
      return new_expr(rest, tok, false);
    case T_DELETE:
      return delete_expr(rest, tok, false);
    case T_EXTENSION:
      return parse_cast(rest, tok->next);
    case T_REAL:
    case T_IMAG: {
      Node *e = parse_cast(rest, tok->next);
      if (e->kind == ND_CXX_SET || e->kind == ND_CXX_LIST || !is_arith(e->ty))
        error_tok(tok, "'%s' needs a number", token_spelling(tok->val));
      if (!is_complex(e->ty))
        e = load(e);
      return complex_part(e, tok->val == T_IMAG);
    }
    }
  }
  return parse_postfix(rest, tok);
}

static Node *parse_cast(Token **rest, Token *tok) {
  if (is(tok, T_LPAREN) && !is(tok->next, T_LBRACE)) {
    Token *t;
    Type *ty = cast_type(&t, tok);
    if (ty && is(t, T_LBRACE)) {               // a compound literal
      if (ty->kind == TY_ARRAY) {
        Node *list = braced_list(rest, t);
        return set_cat(array_temp(ty, list, tok), CAT_LVALUE);
      }
      return functional_cast(rest, t, ty);
    }
    if (ty) {
      Node *e = parse_cast(rest, t);
      return c_style_cast(e, ty, tok);
    }
  }
  return parse_unary(rest, tok);
}

Node *parse_unary_operand(Token **rest, Token *tok) {
  return parse_cast(rest, tok);
}

static int precedence(Token *tok) {
  if (tok->kind != TK_PUNCT || (cx.no_gt && (tok->val == T_GT || tok->val == T_SHR)))
    return 0;
  switch (tok->val) {
  case T_DOT_STAR: case T_ARROW_STAR: return 12;
  case T_STAR: case T_SLASH: case T_PERCENT: return 11;
  case T_PLUS: case T_MINUS: return 10;
  case T_SHL: case T_SHR: return 9;
  case T_SPACESHIP: return 8;
  case T_LT: case T_GT: case T_LE: case T_GE: return 7;
  case T_EQ: case T_NE: return 6;
  case T_AND: return 5;
  case T_CARET: return 4;
  case T_OR: return 3;
  case T_ANDAND: return 2;
  case T_OROR: return 1;
  }
  return 0;
}

// The left operand's temporary is made before those of the right operand, `b_top`
// down to `a_top`, though it was not known before that it needs one.
static void order_temps(Node *left, Temp *b_top, Temp *a_top) {
  if (b_top == a_top)
    return;
  Temp **p = &cx.temps;
  while (*p && *p != b_top && (*p)->source != left)
    p = &(*p)->up;
  if (!*p || *p == b_top)
    return;
  Temp *t = *p;
  *p = t->up;
  while (b_top->up != a_top)
    b_top = b_top->up;
  b_top->up = t;
  t->up = a_top;
}

static Node *parse_binary(Token **rest, Token *tok, int min) {
  Node *a = parse_cast(&tok, tok);
  for (;;) {
    int p = precedence(tok);
    if (!p || p < min)
      break;
    Token *op = tok;
    bool lazy = is(op, T_ANDAND) || is(op, T_OROR);
    Temp *a_top = cx.temps;
    cx.cond += lazy;
    Node *b = parse_binary(&tok, tok->next, p + 1);
    cx.cond -= lazy;
    Temp *b_top = cx.temps;
    Node *left = a;
    a = binary_op(op->val, a, b, op);
    order_temps(left, b_top, a_top);
  }
  *rest = tok;
  return a;
}

// n, which may be NULL, as an operand of ?: without a value.
Node *as_void(Node *n, Token *tok) {
  if (!n)
    return num_void(tok);
  return n->ty->kind == TY_VOID ? n : typed(ND_CAST, n, NULL, ty_void, tok);
}

static Node *cond_node(Node *c, Node *a, Node *b, Type *ty, Token *tok) {
  Node *n = new_node(ND_COND, tok);
  nxw(n)->cond = c;
  nxw(n)->then = a;
  nxw(n)->els = b;
  n->ty = ty;
  return n;
}

// c ? a : b
Node *conditional(Node *c, Node *a, Node *b, Token *tok) {
  if (a->kind == ND_CXX_SET && b->kind != ND_CXX_SET && is_null_constant(b))
    a = load(a);
  else if (b->kind == ND_CXX_SET && a->kind != ND_CXX_SET && is_null_constant(a))
    b = load(b);
  if (a->kind == ND_CXX_SET && b->kind != ND_CXX_SET)
    a = convert(a, uncv(b->ty), NULL, tok);
  else if (b->kind == ND_CXX_SET && a->kind != ND_CXX_SET)
    b = convert(b, uncv(a->ty), NULL, tok);
  else if (a->kind == ND_CXX_SET)
    a = load(a), b = load(b);
  if (is_throw(a) != is_throw(b) && (is_throw(a) ? b : a)->ty->kind != TY_VOID) {
    // The value, and its category, are those of the other operand.
    bool first = is_throw(a);
    Node *t = first ? cond_node(c, a, num_void(tok), ty_void, tok) : cond_node(c, num_void(tok), b, ty_void, tok);
    return comma(t, first ? b : a);
  }
  if (a->ty->kind == TY_VOID || b->ty->kind == TY_VOID) {
    if (a->ty->kind != b->ty->kind)
      bad_operands(T_QUESTION, a, b, tok);
    return cond_node(c, a, b, ty_void, tok);
  }
  bool ca = is_class(a->ty), cb = is_class(b->ty);
  if ((ca || cb) && !same_type(a->ty, b->ty)) {
    // Each operand is converted to the other's type if only one way works.
    Type *ta = cat_of(b) == CAT_LVALUE ? ref_to(b->ty, 1) : is_glvalue(b) ? ref_to(b->ty, 2) : uncv(b->ty);
    Type *tb = cat_of(a) == CAT_LVALUE ? ref_to(a->ty, 1) : is_glvalue(a) ? ref_to(a->ty, 2) : uncv(a->ty);
    if (!conditional_target(a, &ta))
      ta = NULL;
    if (!conditional_target(b, &tb))
      tb = NULL;
    if (ta && tb)
      error_tok(tok, "the operands of '?:' convert to each other's type");
    if (ta)
      a = convert_known(a, ta, NULL, tok);
    else if (tb)
      b = convert_known(b, tb, NULL, tok);
    else if (ca && cb)
      bad_operands(T_QUESTION, a, b, tok);
    ca = is_class(a->ty);
    cb = is_class(b->ty);
    if (ca != cb || (ca && a->ty->cls != b->ty->cls)) {
      if (ca)
        a = to_builtin(a, WANT_SCALAR, tok);
      if (cb)
        b = to_builtin(b, WANT_SCALAR, tok);
      if (!a || !b)
        error_tok(tok, "incompatible operands of '?:'");
      ca = cb = false;
    }
  }
  bool fa = a->kind == ND_MEMBER && a->member->is_bitfield, fb = b->kind == ND_MEMBER && b->member->is_bitfield;
  int cat = cat_of(a);
  if (is_glvalue(a) && cat == cat_of(b) && same_type_nocv(a->ty, b->ty) && !fa && !fb) {
    Type *t = cv_type(a->ty, elem_type(b->ty)->is_const, elem_type(b->ty)->is_volatile);
    if (same_type(t, a->ty) || same_type(t, b->ty)) {
      Type *p = pointer_to(t);
      Node *n = cond_node(c, retype(addr_of(a), p), retype(addr_of(b), p), p, tok);
      return set_cat(typed(ND_DEREF, n, NULL, t, tok), cat);
    }
  }
  if (ca) {
    Type *t = uncv(a->ty);
    a = as_prvalue(convert(a, t, NULL, tok));
    b = as_prvalue(convert(b, t, NULL, tok));
    Node *dest;
    Node *p = new_prvalue(t, tok, &dest);
    Node *d2 = copy_glvalue(dest);
    p->cxx->init = cond_node(c, as_void(init_from_prvalue(dest, a), tok), as_void(init_from_prvalue(d2, b), tok), ty_void, tok);
    return p;
  }
  Type *va = fa ? value_type(a) : NULL, *vb = fb ? value_type(b) : NULL;
  a = load(a);
  b = load(b);
  Type *t;
  if (same_type(a->ty, b->ty)) {
    t = a->ty;
    if (t->kind == TY_STRUCT) {            // pointers to member functions
      Node *g = conditional(c, materialize(a), materialize(b), tok);
      return g;
    }
  } else if (is_vector(a->ty) && is_vector(b->ty) && vector_convertible(a->ty, b->ty)) {
    t = a->ty;
  } else if (is_arith(a->ty) && is_arith(b->ty)) {
    t = arith_type(va ? va : a->ty, vb ? vb : b->ty);
  } else if (a->ty->mclass || b->ty->mclass) {
    t = is_null_constant(a) ? b->ty : is_null_constant(b) ? a->ty
        : derived_from(a->ty->mclass->cls, b->ty->mclass->cls) ? a->ty : b->ty;
    a = convert(a, t, NULL, tok);
    b = convert(b, t, NULL, tok);
    if (t->kind == TY_STRUCT)
      return conditional(c, materialize(a), materialize(b), tok);
  } else {
    t = composite_pointer(a, b);
    if (!t)
      bad_operands(T_QUESTION, a, b, tok);
    a = std_convert(a, t, tok);
    b = std_convert(b, t, tok);
  }
  return cond_node(c, cast(a, t), cast(b, t), t, tok);
}

// Whether e converts to *ty, what the other operand of ?: is; a class target
// that no reference can bind to is tried as a value.
static bool conditional_target(Node *e, Type **ty) {
  Type *t = nonref(*ty);
  bool related = is_class(e->ty) && is_class(t) && (derived_from(e->ty->cls, t->cls) || derived_from(t->cls, e->ty->cls));
  if (related && !derived_from(e->ty->cls, t->cls))
    return false;
  if (related && ((e->ty->is_const && !t->is_const) || (e->ty->is_volatile && !t->is_volatile)))
    return false;
  if (is_ref(*ty)) {
    Ics r = implicit_conversion(e, *ty, false);
    if (r.kind != ICS_BAD && !r.ambiguous && ((*ty)->ref == 1 ? cat_of(e) == CAT_LVALUE || r.conv : true) &&
        (related || (r.conv && !r.conv->is_ctor)))
      return true;
  }
  if (related && !is_class(t))
    return false;
  *ty = uncv(t);
  return converts(e, *ty);
}

Node *parse_conditional(Token **rest, Token *tok) {
  Node *c = parse_binary(&tok, tok, 1);
  if (!is(tok, T_QUESTION)) {
    *rest = tok;
    return c;
  }
  Token *op = tok;
  Node *a = NULL, *pre = NULL;
  if (is(tok->next, T_COLON)) {            // c ?: b is c ? c : b, with c evaluated once
    bool bits = c->kind == ND_MEMBER && c->member->is_bitfield;
    if (c->kind == ND_CXX_SET || c->kind == ND_CXX_LIST)
      c = load(c);
    if (is_class(c->ty) || (is_glvalue(c) && !bits)) {
      c = save_glvalue(materialize(c), &pre);
      a = copy_glvalue(c);
    } else {
      Type *ty = bits ? value_type(c) : NULL;
      c = load(c);
      c = save_value(ty ? cast(c, ty) : c, &pre);
      a = c->kind == ND_VAR ? set_cat(copy_glvalue(c), CAT_PRVALUE) : c;
    }
    tok = tok->next;
  }
  bool select = has_vector_type(c);
  c = select ? load(c) : contextual_bool(c);
  cx.cond++;
  if (!a)
    a = parse_expr(&tok, tok->next);
  tok = skip_tok(tok, T_COLON);
  Node *b = parse_assign(rest, tok);
  Node *n = comma(pre, select ? cond_node(c, load(a), load(b), NULL, op) : conditional(c, a, b, op));
  if (select)
    vector_operator(n->kind == ND_COMMA ? n->rhs : n);
  if (select && n->kind == ND_COMMA)
    n->ty = n->rhs->ty;
  cx.cond--;
  return n;
}

Node *parse_assign(Token **rest, Token *tok) {
  if (is(tok, T_THROW))
    return throw_expr(rest, tok);
  Node *a = parse_conditional(&tok, tok);
  if (tok->kind == TK_PUNCT && tok->val >= T_ASSIGN && (tok->val <= T_OR_EQ || is(tok, T_SHL_EQ) || is(tok, T_SHR_EQ))) {
    Token *op = tok;
    Node *b = is(op, T_ASSIGN) && is(tok->next, T_LBRACE) ? braced_list(rest, tok->next) : parse_assign(rest, tok->next);
    if (b->kind == ND_CXX_LIST && !is_class(a->ty) && b->cxx->n == 1)
      check_narrowing(b->cxx->elems[0], uncv(a->ty), op);
    return binary_op(op->val, a, b, op);
  }
  *rest = tok;
  return a;
}

Node *parse_expr(Token **rest, Token *tok) {
  Node *a = parse_assign(&tok, tok);
  while (is(tok, T_COMMA)) {
    Token *op = tok;
    a = binary_op(T_COMMA, a, parse_assign(&tok, tok->next), op);
  }
  *rest = tok;
  return a;
}

int64_t parse_const_int(Token **rest, Token *tok, Type **ty) {
  Token *start = tok;
  cx.const_ctx++;
  Node *e = parse_conditional(rest, tok);
  if (e->kind != ND_CXX_SET && e->kind != ND_CXX_LIST && is_class(e->ty)) {
    Node *c = to_builtin(e, WANT_INTEGER, start);
    if (!c)
      error_tok(start, "'%s' is not an integer", cxx_type_str(e->ty));
    e = c;
  }
  e = load(e);
  if (!is_integer(e->ty) || e->ty->mclass)
    error_tok(start, "'%s' is not an integer", cxx_type_str(e->ty));
  int64_t v = const_int(e, "expression");
  cx.const_ctx--;
  if (ty)
    *ty = e->ty->kind == TY_ENUM ? tx(e->ty)->enum_base : e->ty;
  return v;
}

// The value of the atomic constraint from tok to end. It has no && or ||, or
// is a whole expression.
bool parse_atom(Token *tok, Token *end) {
  Token *rest;
  cx.const_ctx++;
  Node *e = parse_binary(&rest, tok, 3);
  if (rest != end)
    e = parse_expr(&rest, tok);
  if (e->kind == ND_CXX_SET || e->kind == ND_CXX_LIST || uncv(e->ty)->kind != TY_BOOL)
    error_tok(tok, "a constraint must be of type bool");
  bool v = const_int(load(e), "constraint");
  cx.const_ctx--;
  return v;
}

Type *decltype_of(Node *e, bool paren) {
  if (e->kind == ND_CXX_SET) {
    CxxFunc *fn = single_function(e);
    if (!fn)
      error_tok(e->tok, "decltype of an overloaded function");
    need_type(fn, e->tok);
    need_noexcept(fn);
    return paren ? ref_to(fn->ty, 1) : fn->ty;
  }
  if (!paren) {
    if (e->kind == ND_VAR && e->var && e->var->tok && e->var->tok->kind != TK_STR && !e->cat)
      return e->ty;
    if (e->kind == ND_DEREF && (e->lhs->kind == ND_VAR || e->lhs->kind == ND_MEMBER)) {
      Type *t = e->lhs->kind == ND_VAR ? e->lhs->var->ty : e->lhs->member->ty;
      if (is_ref(t))
        return t;
      if (e->lhs->kind == ND_VAR && e->lhs->var->is_by_ptr)
        return e->ty;
    }
    if (e->kind == ND_MEMBER)
      return e->member->ty;
  }
  switch (cat_of(e)) {
  case CAT_LVALUE: return ref_to(e->ty, 1);
  case CAT_XVALUE: return ref_to(e->ty, 2);
  }
  return is_class(e->ty) ? e->ty : uncv(e->ty);
}

//
// Classes: conversions along the hierarchy
//

// The base class subobject `to` of the class glvalue.
Node *upcast(Node *g, CxxClass *to, Token *tok, bool unchecked) {
  CxxClass *c = g->ty->cls;
  if (c == to)
    return g;
  Base *path[32];
  bool ambiguous;
  int n = base_path(c, to, path, 32, &ambiguous);
  if (n < 0)
    error_tok(tok, "'%s' is not a base of '%s'", cxx_type_str(to->ty), cxx_type_str(c->ty));
  if (ambiguous)
    error_tok(tok, "'%s' is an ambiguous base of '%s'", cxx_type_str(to->ty), cxx_type_str(c->ty));
  if (!unchecked && !base_access_ok(c, to))
    error_tok(tok, "'%s' is an inaccessible base of '%s'", cxx_type_str(to->ty), cxx_type_str(c->ty));
  bool k = g->ty->is_const, v = g->ty->is_volatile;
  int cat = cat_of(g);
  if (g->kind == ND_ASSIGN || g->kind == ND_COMMA) {
    Node *pre = NULL;
    g = save_glvalue(g, &pre);
    return comma(pre, upcast(set_cat(g, cat), to, tok, true));
  }
  int start = 0;
  for (int i = 0; i < n; i++)
    if (path[i]->is_virtual)
      start = i + 1;
  if (start)
    g = vbase_glvalue(g, path[start - 1]->cls, tok);
  for (int i = start; i < n; i++) {
    Type *ty = cv_type(path[i]->ty, k, v);
    if (path[i]->member) {
      g = typed(ND_MEMBER, g, NULL, ty, tok);
      g->member = path[i]->member;
    } else {
      Node *p = retype(addr_of(g), pointer_to(ty));
      if (path[i]->offset)
        p = typed(ND_ADD, p, num(path[i]->offset, ty_intptr, tok), p->ty, tok);
      g = typed(ND_DEREF, p, NULL, ty, tok);
    }
  }
  g->ty = cv_type(to->ty, k, v);
  return set_cat(g, cat);
}

// The same for a pointer, which may be null.
Node *upcast_ptr(Node *p, CxxClass *to, Token *tok, bool unchecked) {
  Type *from = p->ty->base;
  CxxClass *c = from->cls;
  Type *ty = pointer_to(cv_type(to->ty, from->is_const, from->is_volatile));
  Base *path[32];
  bool ambiguous;
  int n = base_path(c, to, path, 32, &ambiguous);
  int64_t off = 0;
  for (int i = 0; i < n; i++)
    off += path[i]->is_virtual ? 1 : path[i]->offset;
  bool nonnull = p->kind == ND_ADDR || (p->kind == ND_VAR && p->var == cx.this_obj && p->var);
  if (n >= 0 && !ambiguous && !off && (unchecked || base_access_ok(c, to)))
    return cast(p, ty);
  if (nonnull || ambiguous || n < 0)
    return addr_of(upcast(deref(p, tok), to, tok, unchecked));
  Node *pre = NULL;
  Node *v = save_value(p, &pre);
  Node *moved = addr_of(upcast(typed(ND_DEREF, copy_glvalue(v), NULL, from, tok), to, tok, unchecked));
  return comma(pre, cond_node(arith(T_NE, v, num(0, v->ty, tok), tok), moved, num(0, ty, tok), ty, tok));
}

//
// Operands for parse.c
//

Node *cxx_operand(Token **rest, Token *tok) {
  Node *n = parse_assign(rest, tok);
  if (n->kind == ND_CXX_SET)
    return load(n);
  if (n->kind == ND_CXX_PRV) {
    n = materialize(n);
    n->is_literal = true;
  }
  return n;
}

// The value of n if it is a constant expression, else n.
Node *cxx_constant(Node *n) {
  Node *v;
  return n->kind != ND_ADDR && const_value(n, &v) ? v : n;
}

Node *cxx_const_operand(Token **rest, Token *tok) {
  Type *ty;
  int64_t v = parse_const_int(rest, tok, &ty);
  return num(v, uncv(ty), tok);
}

Type *cxx_type_name(Token **rest, Token *tok) {
  return parse_type_id(rest, tok);
}
