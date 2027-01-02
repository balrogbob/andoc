// cxx_bind.c - structured bindings: `auto [a, b] = e;` declares a variable
// without a name of its own, and names for its elements or members.
#include "cxx.h"
#include "cxx_parse.h"

struct Binding {
  Decl *object;            // the variable; NULL until its type is known
  Decl *field;             // the member; NULL for an element of an array
  int index;
  Decl *ref;               // for a type with std::tuple_size: refers to what get<index>() returned
  bool is_got;             // so, but a variable that is not automatic: calls get at each use
};

// The `auto` of a variable that may be a copy of an array.
static Type *ty_binding;

bool starts_binding(Token *tok) {
  if (is(tok, T_AND) || is(tok, T_ANDAND))
    tok = tok->next;
  return is(tok, T_LBRACKET) && !is(tok->next, T_LBRACKET);
}

// Parses `& [a, b]` at tok into *d, the declarator of the variable, and
// declares the names, which cannot be used before bind_names().
Decl **parse_binding(Token **rest, Token *tok, Spec *s, Declarator *d) {
  Token *start = tok;
  if (!ty_binding)
    ty_binding = copy_type(ty_auto);
  if (!s->ty || !is_plain_auto(s->ty) || s->is_typedef || s->is_extern || s->is_inline || s->is_constexpr)
    error_tok(tok, s->is_constexpr || s->is_inline || s->is_extern ? "invalid specifier of a structured binding"
                                                                    : "a structured binding needs 'auto'");
  *d = (Declarator){.typed = true, .scope = cx.scope};
  init_attr(&d->attr);
  d->ty = cv_type(ty_binding, s->ty->is_const, s->ty->is_volatile);
  if (!is(tok, T_LBRACKET)) {
    d->ty = ref_to(s->ty, is(tok, T_AND) ? 1 : 2);
    tok = tok->next;
  }
  d->tok = tok;
  Decl **names = NULL;
  int n = 0, cap = 0;
  char *all = "";
  do {
    tok = tok->next;
    if (tok->kind != TK_IDENT)
      error_tok(tok, "expected a name");
    Name *name = name_of(tok);
    check_redeclared(name, tok);
    Decl *v = new_decl(D_VAR, name, tok, cx.scope);
    v->ty = ty_auto;
    v->is_tentative_auto = true;
    bind_decl(cx.scope, name, v);
    PUSH(names, n, cap, v);
    all = format("%s%s%s", all, n > 1 ? ", " : "", name->s);
    tok = skip_attributes(tok->next);
  } while (is(tok, T_COMMA));
  *rest = tok = skip_attributes(skip_tok(tok, T_RBRACKET));
  Decl *none = NULL;
  PUSH(names, n, cap, none);
  d->bindings = names;
  all = format("[%s]", all);
  d->name = intern_name(all, strlen(all));
  if (!is(tok, T_ASSIGN) && !is(tok, T_LPAREN) && !is(tok, T_LBRACE) && !is(tok, T_COLON))
    error_tok(start, "a structured binding needs an initializer");
  return names;
}

// Initializes dst, the variable of a binding, as a copy of the array e: NULL if
// it is another variable, or e is no array.
Node *copy_bound_array(Node *dst, Type **ty, Node *e, Token *tok) {
  Type *t = *ty;
  while (t && t != ty_binding)
    t = t->origin;
  if (!t || !ty_binding || e->kind == ND_CXX_SET || e->kind == ND_CXX_LIST || e->ty->kind != TY_ARRAY)
    return NULL;
  *ty = cv_type(uncv(e->ty), (*ty)->is_const, (*ty)->is_volatile);
  dst->ty = *ty;
  return copy_array(dst, materialize(e), *ty, false, cat_of(e) != CAT_LVALUE, tok);
}

static bool is_named(Field *f) {
  return f->decl && f->decl->name;
}

// The class whose members the names stand for: c, or its only base with members.
static CxxClass *class_of_members(CxxClass *c, Token *tok) {
  CxxClass *found = NULL;
  for (int i = 0; i < c->nfields; i++)
    if (is_named(&c->fields[i]) || !c->fields[i].member->is_bitfield)
      found = c;
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = class_of_members(c->bases[i].cls, tok);
    if (b && found && b != found)
      error_tok(tok, "'%s' and its base classes have members", cxx_type_str(c->ty));
    found = b ? b : found;
  }
  return found;
}

static Type *std_specialization(char *name, TArgs *args, Token *tok) {
  Decl *d = std_ns ? lookup_in(std_ns, intern_name(name, strlen(name)), LK_ALL) : NULL;
  if (!d || d->kind != D_TEMPLATE || d->tmpl->kind != TM_CLASS)
    return NULL;
  Type *ty = class_specialization(d->tmpl, args, tok);
  return complete_class(ty->cls, tok) ? ty : NULL;
}

// Whether std::tuple_size<ty> is complete and has a value: the names stand for what get<i>()
// returns then. *n is its value.
static bool is_tuple_like(Type *ty, int *n, Token *tok) {
  if (!is_class(ty))
    return false;
  TArgs *args = new_args(1);
  args->args[0].ty = ty;
  Type *size = std_specialization("tuple_size", args, tok);
  if (!size)
    return false;
  Decl *d = lookup_class(size->cls, intern_name("value", 5), LK_ALL);
  if (!d)                              // as of a const class that is no tuple
    return false;
  Node *v;
  if (real_decl(d)->kind != D_VAR || !const_value(load(decl_expr(d, tok)), &v) || v->kind != ND_NUM)
    error_tok(tok, "'%s::value' is not a constant", cxx_type_str(size));
  *n = v->val;
  return true;
}

static Type *tuple_element(Type *ty, int i, Token *tok) {
  TArgs *args = new_args(2);
  args->args[0] = (TArg){.is_value = true, .val = i, .ty = ty_uintptr};
  args->args[1].ty = ty;
  Type *e = std_specialization("tuple_element", args, tok);
  Decl *d = e ? lookup_class(e->cls, intern_name("type", 4), LK_ALL) : NULL;
  if (!d || real_decl(d)->kind != D_TYPE)
    error_tok(tok, "std::tuple_element has no type for part %d of '%s'", i, cxx_type_str(ty));
  return real_decl(d)->ty;
}

// v.get<i>(), or get<i>(v).
static Node *get_part(Decl *v, int i, Token *tok) {
  Name *name = intern_name("get", 3);
  Node *e = decl_expr(v, tok);
  if (!is_ref(v->ty) || v->ty->ref == 2)
    e = set_cat(e, CAT_XVALUE);
  TArgs *args = new_args(1);
  args->args[0] = (TArg){.is_value = true, .val = i, .ty = ty_uintptr};
  Decl *member = lookup_class(e->ty->cls, name, LK_ALL);
  for (Decl *d = member; d; d = d->next) {
    CxxFunc *fn = d->kind == D_FUNC ? d->fn : NULL;
    if (fn && fn->is_pattern && fn->tmpl->params->n && fn->tmpl->params->p[0].kind == TP_VALUE) {
      Decl *set = with_explicit_args(member, args);
      return call_function(overload(set, NULL, e, NULL, 0, false, tok, false), e, NULL, 0, false, tok);
    }
  }
  Decl *set = with_explicit_args(adl_lookup(name, &e, 1, NULL), args);
  if (!set)
    error_tok(tok, "'%s' has no 'get'", cxx_type_str(e->ty));
  return call_function(overload(set, NULL, NULL, &e, 1, false, tok, false), NULL, &e, 1, false, tok);
}

// Makes the names stand for the n parts of v, a variable with std::tuple_size.
static void bind_parts(Decl **names, int n, Decl *v) {
  Type *ty = nonref(v->ty);
  Binding *b = xcalloc(n, sizeof(Binding));
  for (int i = 0; i < n; i++) {
    b[i].object = v;
    b[i].index = i;
    Type *t = tuple_element(ty, i, names[i]->tok);
    if (v->var->is_local) {
      Node *e = get_part(v, i, names[i]->tok);
      b[i].ref = hidden_variable(ref_to(t, cat_of(e) == CAT_LVALUE ? 1 : 2), e, names[i]->tok);
    } else {
      b[i].is_got = true;
    }
    names[i]->ty = t;
    dxw(names[i])->binding = &b[i];
    names[i]->is_tentative_auto = false;
  }
}

static noreturn void wrong_count(int n, int want, Type *ty, Token *tok) {
  error_tok(tok, "%d name%s for the %d part%s of '%s'", n, n == 1 ? "" : "s", want, want == 1 ? "" : "s", cxx_type_str(ty));
}

// Makes the names stand for the parts of v, whose type is known now.
void bind_names(Decl **names, Decl *v) {
  int n = 0, want = 0;
  while (names[n])
    n++;
  Type *ty = nonref(v->ty);
  Token *tok = v->tok;
  if (is_tuple_like(ty, &want, tok)) {
    if (n != want)
      wrong_count(n, want, ty, tok);
    bind_parts(names, n, v);
    return;
  }
  Binding *b = xcalloc(n, sizeof(Binding));
  if (ty->kind == TY_ARRAY) {
    want = ty->array_len;
    for (int i = 0; i < n; i++) {
      b[i].index = i;
      names[i]->ty = ty->base;
    }
  } else if (is_class(ty)) {
    require_complete(ty, tok);
    if (ty->cls->is_union)
      error_tok(tok, "the union '%s' cannot be decomposed", cxx_type_str(ty));
    if (ty->cls->lambda)
      error_tok(tok, "a closure cannot be decomposed");
    CxxClass *c = class_of_members(ty->cls, tok);
    for (int i = 0; c && i < c->nfields; i++) {
      Field *f = &c->fields[i];
      if (!is_named(f) && f->member->is_bitfield)
        continue;
      if (!is_named(f))
        error_tok(tok, "'%s' has an anonymous union and cannot be decomposed", cxx_type_str(ty));
      if (want < n) {
        check_access(f->decl, c, tok);
        b[want].field = f->decl;
        Type *t = f->member->ty;
        names[want]->ty = is_ref(t) ? t : cv_type(t, ty->is_const && !f->decl->is_mutable, ty->is_volatile);
      }
      want++;
    }
  } else {
    error_tok(tok, "a value of type '%s' cannot be decomposed", cxx_type_str(ty));
  }
  if (n != want)
    wrong_count(n, want, ty, tok);
  for (int i = 0; i < n; i++) {
    b[i].object = v;
    dxw(names[i])->binding = &b[i];
    names[i]->is_tentative_auto = false;
  }
}

// What the name d stands for.
Node *binding_expr(Decl *d, Token *tok) {
  Binding *b = dx(d)->binding;
  if (b->ref)
    return decl_expr(b->ref, tok);
  if (b->is_got)
    return get_part(b->object, b->index, tok);
  Node *obj = decl_expr(b->object, tok);
  if (!b->field)
    return deref(arith(T_PLUS, load(obj), num(b->index, ty_intptr, tok), tok), tok);
  return field_node(upcast(obj, b->field->scope->cls, tok, true), b->field->member, b->field->is_mutable, tok);
}

// Whether the name's variable is an automatic one.
bool is_automatic_binding(Decl *d) {
  Obj *o = dx(d)->binding ? dx(d)->binding->object->var : NULL;
  return o && o->is_local;
}
