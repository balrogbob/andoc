// cxx_template.c - templates: their parameters and arguments, specializations,
// instantiation and pack expansion. A template is kept as its tokens, which
// are parsed again for each specialization in a scope where the names of the
// parameters are bound to the arguments.
#include "cxx.h"
#include "cxx_parse.h"

// Out-of-line definitions of members called name that a class has taken.
typedef struct PulledName {
  struct PulledName *next;
  Name *name;
  OutOfLine *last;
} PulledName;

enum { MAX_DEPTH = 1024 };

//
// Finding the ends of names and arguments among the tokens
//

static Template *injected_template(Decl *d) {
  return d->ty->cls ? d->ty->cls->tmpl : d->ty->dep ? d->ty->dep->tmpl : NULL;
}

bool names_template(Decl *d) {
  if (!d)
    return false;
  if (d->kind == D_TEMPLATE || (d->kind == D_PACK && d->is_template_pack))
    return true;
  if (d->kind == D_TYPE)
    return d->is_injected && injected_template(d);
  for (; d && d->kind == D_FUNC; d = d->next)
    if (d->fn->is_pattern)
      return true;
  return false;
}

// Makes '>' and '>' of the '>>' at tok.
static void split_shift(Token *tok) {
  Token *t = xcalloc(1, sizeof(Token));
  *t = *tok;
  t->loc++;
  t->len = tok->len = 1;
  t->val = tok->val = T_GT;
  tok->next = t;
}

Token *split_gt(Token *tok) {
  if (is(tok, T_SHR))
    split_shift(tok);
  if (!is(tok, T_GT))
    error_tok(tok, "expected '>' after the template arguments");
  return tok;
}

// What is known of the name around a token while tokens are skipped.
typedef struct {
  Token *prev;
  Scope *qual;           // what comes before the '::' at prev, or NULL if that is not known
} Walk;

// Whether a member of an unknown class that is followed by '<' looks like a
// template.
static bool looks_like_args(Token *lt) {
  int depth = 0;
  for (Token *t = lt->next;; t = is(t, T_LPAREN) || is(t, T_LBRACKET) || is(t, T_LBRACE) ? skip_balanced(t) : t->next) {
    if (t->kind == TK_EOF || is(t, T_SEMI) || is(t, T_RPAREN) || is(t, T_RBRACE) || is(t, T_RBRACKET) ||
        is(t, T_ANDAND) || is(t, T_OROR))
      return false;
    if (is(t, T_LT))
      depth++;
    else if (is(t, T_GT) && !depth--)
      return true;
    else if (is(t, T_SHR) && (depth -= 2) < 0)
      return true;
  }
}

static bool starts_args(Walk *w, Token *tok) {
  Token *lt = tok->next;
  if (lt->str)                        // decided before
    return lt->str != (char *)lt;
  if (w->prev && is(w->prev, T_TEMPLATE))
    return true;
  bool saved = lookup_ambiguous;
  bool r;
  if (w->prev && (is(w->prev, T_DOT) || is(w->prev, T_ARROW))) {
    r = looks_like_args(lt) && is(skip_angles(lt)->next, T_LPAREN);
  } else if (w->prev && is(w->prev, T_SCOPE)) {
    r = w->qual ? names_template(lookup_in(w->qual, name_of(tok), LK_ALL)) : looks_like_args(lt);
  } else {
    Decl *d = lookup(name_of(tok), LK_ALL);
    r = d ? names_template(d) : looks_like_args(lt);
  }
  lookup_ambiguous = saved;
  return r;
}

// Notes that the name at tok is followed by '::'.
static void enter_qualifier(Walk *w, Token *tok, bool has_args) {
  bool saved = lookup_ambiguous;
  Decl *d = NULL;
  if (!has_args && !(w->prev && is(w->prev, T_SCOPE)))
    d = lookup(name_of(tok), LK_SCOPE);
  else if (!has_args && w->qual)
    d = lookup_in(w->qual, name_of(tok), LK_SCOPE);
  lookup_ambiguous = saved;
  w->qual = !d ? NULL : d->kind == D_NAMESPACE ? dx(d)->ns
            : d->kind == D_TYPE && is_class(d->ty) && (d->ty->cls->is_complete || d->ty->cls->is_parsing) ? d->ty->cls->scope
                                                                                                        : NULL;
}

enum { GT_ENDS = 1, BRACE_ENDS = 2, LOGIC_ENDS = 4 };

// The ',' or closing token that ends the list element at tok. *ellipsis is set
// to a '...' that is not inside brackets, where the search stops.
static Token *scan_element(Token *tok, int flags, Token **ellipsis) {
  Walk w = {0};
  for (;;) {
    if (tok->kind == TK_IDENT) {
      Token *t = tok->next;
      bool args = is(t, T_LT) && starts_args(&w, tok);
      if (args) {
        Token *gt = skip_angles(t);
        args = gt != NULL;
        if (gt)
          t = gt->next;
      }
      if (is(t, T_SCOPE))
        enter_qualifier(&w, tok, args);
      w.prev = tok;
      tok = t;
      continue;
    }
    if (tok->kind == TK_EOF)
      return tok;
    if (is(tok, T_SIZEOF) && is(tok->next, T_ELLIPSIS))
      tok = tok->next->next;
    Token *next = tok->next;
    if (tok->kind == TK_PUNCT) {
      switch (tok->val) {
      case T_COMMA: case T_RPAREN: case T_RBRACKET: case T_RBRACE: case T_SEMI:
        return tok;
      case T_GT: case T_SHR:
        if (flags & GT_ENDS)
          return tok;
        break;
      case T_LBRACE:
        if (flags & BRACE_ENDS)
          return tok;
        next = skip_balanced(tok);
        break;
      case T_LPAREN: case T_LBRACKET:
        next = skip_balanced(tok);
        break;
      case T_ANDAND: case T_OROR: case T_QUESTION:
        if (flags & LOGIC_ENDS)
          return tok;
        break;
      case T_ELLIPSIS:
        if (ellipsis) {
          *ellipsis = tok;
          return tok;
        }
        break;
      case T_SCOPE:
        if (!w.prev || w.prev->kind != TK_IDENT)
          w.qual = w.prev && is(w.prev, T_GT) ? NULL : global_ns;
        break;
      }
    } else if (is(tok, T_STATIC_CAST) || is(tok, T_CONST_CAST) || is(tok, T_REINTERPRET_CAST) || is(tok, T_DYNAMIC_CAST)) {
      Token *gt = is(next, T_LT) ? skip_angles(next) : NULL;
      if (gt)
        next = gt->next;
    }
    w.prev = tok;
    tok = next;
  }
}

Token *element_end(Token *tok, Token **ellipsis) {
  return scan_element(tok, cx.no_gt ? GT_ENDS : 0, ellipsis);
}

// The end of the operand of && or || at tok.
Token *logic_end(Token *tok) {
  return scan_element(tok, LOGIC_ENDS, NULL);
}

// The answer is kept in the token.
Token *skip_angles(Token *lt) {
  if (lt->str)
    return lt->str == (char *)lt ? NULL : (Token *)lt->str;
  for (Token *t = lt->next;; t = t->next) {
    t = scan_element(t, GT_ENDS, NULL);
    if (is(t, T_COMMA))
      continue;
    if (is(t, T_SHR))
      split_shift(t);
    if (is(t, T_GT)) {
      lt->str = (char *)t;
      return t;
    }
    lt->str = (char *)lt;
    return NULL;
  }
}

// Goes from the start of a name to its last part; *after is the token after
// that and its arguments.
Token *walk_name(Token *tok, Token **after) {
  Walk w = {0};
  if (is(tok, T_SCOPE)) {
    w = (Walk){tok, global_ns};
    tok = tok->next;
  }
  for (;;) {
    if (is(tok, T_TEMPLATE)) {
      w.prev = tok;
      tok = tok->next;
    }
    *after = tok;
    if (tok->kind != TK_IDENT)
      return tok;
    Token *t = tok->next;
    bool args = is(t, T_LT) && starts_args(&w, tok);
    if (args) {
      Token *gt = skip_angles(t);
      args = gt != NULL;
      if (gt)
        t = gt->next;
    }
    *after = t;
    if (!is(t, T_SCOPE))
      return tok;
    if (w.prev && is(w.prev, T_TEMPLATE))
      w.qual = NULL;
    enter_qualifier(&w, tok, args);
    w.prev = t;
    tok = t->next;
  }
}

Token *skip_qualifiers(Token *tok) {
  Token *after;
  return walk_name(tok, &after);
}

Token *after_name(Token *tok) {
  Token *after;
  walk_name(tok, &after);
  return after;
}

bool is_qualified(Token *tok) {
  if (tok->kind != TK_IDENT)
    return false;
  if (is(tok->next, T_SCOPE))
    return true;
  if (!is(tok->next, T_LT))
    return false;
  Walk w = {0};
  if (!starts_args(&w, tok))
    return false;
  Token *gt = skip_angles(tok->next);
  return gt && is(gt->next, T_SCOPE);
}

bool template_name(Token *tok, Decl *d) {
  return is(tok->next, T_LT) && names_template(d) && skip_angles(tok->next);
}

//
// Arguments
//

TArgs *new_args(int n) {
  TArgs *a = arena_alloc(sizeof(TArgs));
  a->n = n;
  a->args = xcalloc(n + 1, sizeof(TArg));
  return a;
}

static bool is_given(TArg *a) {
  return a->ty || a->tmpl || a->pack || a->dep || a->node;
}

bool same_arg(TArg *a, TArg *b) {
  if (a->is_expansion != b->is_expansion || !a->pack != !b->pack)
    return false;
  if (a->pack)
    return same_args(a->pack, b->pack);
  if (a->dep || b->dep)
    return a->dep && b->dep && same_dep(a->dep, b->dep);
  if (a->is_value != b->is_value)
    return false;
  if (a->is_value)
    return a->val == b->val && a->obj == b->obj && (a->node == b->node) && same_type_nocv(a->ty, b->ty);
  if (a->ty && b->ty)
    return same_type(a->ty, b->ty);
  return a->tmpl == b->tmpl && !a->ty == !b->ty;
}

bool same_args(TArgs *a, TArgs *b) {
  if (a->n != b->n)
    return false;
  for (int i = 0; i < a->n; i++)
    if (!same_arg(&a->args[i], &b->args[i]))
      return false;
  return true;
}

static uint64_t mix(uint64_t h, uint64_t v) {
  h = (h ^ v) * 0x9E3779B97F4A7C15ull;
  return h ^ h >> 29;
}

static uint64_t hash_type(uint64_t h, Type *ty) {
  h = mix(h, ty->kind << 4 | ty->is_const << 1 | ty->is_volatile);
  if (ty->mclass)
    return hash_type(hash_type(h, ty->mclass), ty->base);
  switch (ty->kind) {
  case TY_STRUCT:
  case TY_UNION:
    return mix(h, (uintptr_t)ty->cls);
  case TY_ENUM:
    return mix(h, (uintptr_t)ty->decl);
  case TY_PTR:
    return hash_type(mix(h, ty->ref), ty->base);
  case TY_ARRAY:
    return hash_type(mix(h, ty->array_len), ty->base);
  case TY_FUNC:
    for (Type *p = ty->params; p; p = p->next)
      h = hash_type(h, p);
    return hash_type(h, ty->return_ty);
  case TY_DEPENDENT:
    return mix(h, ty->dep->kind << 8 | ty->dep->index);
  default:
    return mix(h, ty->is_unsigned << 4 | ty->chr);
  }
}

uint64_t hash_args(TArgs *a) {
  uint64_t h = a->n;
  for (int i = 0; i < a->n; i++) {
    TArg *t = &a->args[i];
    if (t->pack)
      h = mix(h, hash_args(t->pack));
    else if (t->dep)
      h = mix(h, t->dep->kind);
    else if (t->is_value)
      h = mix(mix(h, t->val), (uintptr_t)t->obj);
    else if (t->ty)
      h = hash_type(h, t->ty);
    else
      h = mix(h, (uintptr_t)t->tmpl);
  }
  return h;
}

Specialization *find_specialization(Template *t, TArgs *args, uint64_t hash) {
  if (!t->table_size)
    return NULL;
  for (Specialization *s = t->table[hash & (t->table_size - 1)]; s; s = s->next)
    if (s->hash == hash && same_args(s->args, args))
      return s;
  return NULL;
}

void add_specialization(Template *t, TArgs *args, uint64_t hash, void *p) {
  if (t->ntable >= t->table_size) {
    int n = t->table_size;
    Specialization **old = t->table;
    t->table_size = n ? n * 2 : 8;
    t->table = xcalloc(t->table_size, sizeof(*t->table));
    for (int i = 0; i < n; i++)
      for (Specialization *s = old[i], *next; s; s = next) {
        next = s->next;
        Specialization **slot = &t->table[s->hash & (t->table_size - 1)];
        s->next = *slot;
        *slot = s;
      }
    free(old);
  }
  Specialization *s = xcalloc(1, sizeof(Specialization));
  s->args = args;
  s->hash = hash;
  s->p = p;
  Specialization **slot = &t->table[hash & (t->table_size - 1)];
  s->next = *slot;
  *slot = s;
  t->ntable++;
}

char *arg_str(TArg *a) {
  if (a->pack)
    return args_str(a->pack);
  char *s;
  if (a->is_value && a->dep)
    s = a->dep->tok ? format("%.*s", a->dep->tok->len, a->dep->tok->loc) : "<value>";
  else if (a->is_value && a->obj)
    s = format("&%s", a->obj->name->s);
  else if (a->is_value && a->ty && a->ty->kind == TY_BOOL)
    s = a->val ? "true" : "false";
  else if (a->is_value && a->ty && a->ty->kind == TY_ENUM)
    s = enumerator_str(a->ty, a->val);
  else if (a->is_value)
    s = a->ty && a->ty->kind == TY_CHAR && a->val >= 32 && a->val < 127 ? format("'%c'", (int)a->val)
                                                                        : format("%lld", (long long)a->val);
  else
    s = a->ty ? cxx_type_str(a->ty) : a->tmpl ? a->tmpl->name->s : "?";
  return a->is_expansion ? format("%s...", s) : s;
}

char *args_str(TArgs *a) {
  char *s = "";
  for (int i = 0; i < a->n; i++) {
    char *t = arg_str(&a->args[i]);
    s = *s && *t ? format("%s, %s", s, t) : format("%s%s", s, t);
  }
  return s;
}

// The value of a parameter as an expression.
Node *arg_value(TArg *a, Token *tok) {
  Type *ty = a->ty;
  if (!a->obj)
    return ty->mclass && ty->kind == TY_STRUCT ? zero_value(ty, tok) : num(a->val, uncv(ty), tok);
  if (ty->mclass) {
    if (a->obj->kind == D_FUNC)
      return member_function_ptr(a->obj->fn, uncv(ty), tok);
    return num(a->val, uncv(ty), tok);
  }
  Node *n = a->obj->kind == D_FUNC ? fn_expr(a->obj->fn, tok) : decl_expr(a->obj, tok);
  if (is_ref(ty) && !a->val)
    return view_as(n, ty->base);
  Node *p = n->ty->kind == TY_ARRAY ? load(n) : addr_of(n);
  if (a->val) {
    p = cast(p, pointer_to(ty_char));
    p = arith(T_PLUS, p, num(a->val, ty_intptr, tok), tok);
  }
  if (is_ref(ty))
    return deref(cast(p, pointer_to(ty->base)), tok);
  return set_cat(cast(p, uncv(ty)), CAT_PRVALUE);
}

// Evaluates the constant e into *a, whose type is that of e.
static void evaluate(TArg *a, Node *e, Token *tok) {
  a->is_value = true;
  a->ty = e->ty;
  if (a->ty->mclass && a->ty->kind == TY_STRUCT) {     // {function, 0}: the function is what matters
    error_tok(tok, "the template argument is not a constant expression");
  }
  Node *v;
  if (is_ref(a->ty) || !const_value(e, &v))
    error_tok(tok, "the template argument is not a constant expression");
  if (v->kind == ND_NUM) {
    if (is_flonum(v->ty))
      error_tok(tok, "a floating-point number cannot be a template argument");
    a->val = v->val;
    return;
  }
  while (v->kind == ND_CAST)
    v = v->lhs;
  if (v->kind == ND_ADD && v->rhs->kind == ND_NUM) {
    a->val = v->rhs->val;
    v = v->lhs;
    while (v->kind == ND_CAST)
      v = v->lhs;
  }
  if (v->kind == ND_ADDR)
    v = v->lhs;
  if (v->kind != ND_VAR || (!v->var->fn && !v->var->cxx_decl))
    error_tok(tok, "the template argument is not the address of an object with linkage");
  a->obj = v->var->fn ? v->var->fn->decl : v->var->cxx_decl;
}

//
// Contexts
//

static void parse_arg(Token **rest, Token *tok, TArg *a);
static void parse_value_arg(Token **rest, Token *tok, TArg *a);

static char *stack_base;

static void check_depth(Instantiation *in, Token *tok) {
  char *here = __builtin_frame_address(0);
  if (!stack_base)
    stack_base = here;
  if (in->depth > MAX_DEPTH || stack_base - here > 100 * 1024 * 1024) {
    error_trap = NULL;
    error_tok(tok, "templates are instantiated more than %d levels deep", in->depth - 1);
  }
}

void push_instantiation(Instantiation *in, Token *tok) {
  in->up = cx.inst;
  in->tok = tok;
  in->depth = in->up ? in->up->depth + 1 : 1;
  check_depth(in, tok);
  cx.inst = in;
}

// Makes the parser's state that of the namespace-like scope, for something
// that can see what was declared up to seq. The caller saves the old state.
void enter_template(Instantiation *in, Scope *scope, int seq, Token *tok) {
  push_instantiation(in, tok);
  int conv_depth = cx.conv_depth, uneval = cx.uneval;
  bool pattern = cx.pattern;
  Instantiation *inst = cx.inst;
  memset(&cx, 0, sizeof(cx));
  cx.scope = scope;
  cx.seq_limit = seq;
  cx.adl_limit = INT32_MAX;
  cx.inst = inst;
  cx.conv_depth = conv_depth;
  cx.uneval = uneval;
  cx.pattern = pattern;
  cur_fn = cur_ref_owner = NULL;
  vis_cur = in->cls ? in->cls->visibility : in->fn ? in->fn->decl->visibility : in->var ? in->var->visibility
            : in->tmpl && in->tmpl->decl ? in->tmpl->decl->visibility : vis_cur;
  // #pragma GCC target counts where a template is defined, not where it is used.
  if (in->cls)
    opt_isa = in->cls->isa;
  else if (in->fn && in->fn->isa)
    opt_isa = in->fn->isa & ~ISA_KNOWN;
  else if (in->tmpl)
    opt_isa = in->tmpl->isa;
}

static char *instantiation_name(Instantiation *in) {
  if (in->cls)
    return cxx_type_str(in->cls->ty);
  if (in->fn)
    return func_str(in->fn);
  if (in->args)
    return format("%s<%s>", in->tmpl->name->s, args_str(in->args));
  return in->tmpl ? in->tmpl->name->s : in->var->name->s;
}

// After an error message: what was being instantiated.
void print_instantiations(void) {
  int n = 0;
  for (Instantiation *in = cx.inst; in; in = in->up) {
    if (++n > 10 && in->up && in->up->up && in->up->up->up)
      continue;
    if (in->tok)
      note_tok(in->tok, "in instantiation of '%s'", instantiation_name(in));
  }
}

Scope *skip_template_scopes(Scope *sc) {
  while (sc && sc->kind == SC_TEMPLATE)
    sc = sc->parent;
  return sc;
}

//
// Parameters
//

// The name in a parameter's declaration, or NULL; *pack is whether there is a
// '...' before it.
static Token *value_param_name(Token *tok, bool *pack) {
  bool type = false;
  for (;; tok = tok->next) {
    if (tok->kind == TK_IDENT || is(tok, T_SCOPE)) {
      if (type)
        break;
      type = true;
      Token *t = after_name(tok);
      while (tok->next != t)
        tok = tok->next;
    } else if (is(tok, T_DECLTYPE)) {
      type = true;
      Token *t = skip_balanced(tok->next);
      while (tok->next != t)
        tok = tok->next;
    } else if (tok->kind == TK_KEYWORD) {
      type |= !is(tok, T_CONST) && !is(tok, T_VOLATILE) && !is(tok, T_TYPENAME) && !is(tok, T_ENUM) && !is(tok, T_STRUCT) &&
              !is(tok, T_CLASS);
    } else {
      break;
    }
  }
  bool inner = false;
  for (;; tok = tok->next) {
    if (is(tok, T_ELLIPSIS))
      *pack = true;
    else if (is(tok, T_LPAREN) && !inner)
      inner = true;
    else if (tok->kind == TK_IDENT && is(tok->next, T_SCOPE))
      tok = tok->next;
    else if (tok->kind == TK_IDENT)
      return tok;
    else if (!is(tok, T_STAR) && !is(tok, T_AND) && !is(tok, T_ANDAND) && !is(tok, T_CONST) && !is(tok, T_VOLATILE))
      return NULL;
  }
}

static Decl *arg_decl(Name *name, TArg *a, Scope *sc) {
  bool is_type = !a->is_value && a->ty && !(a->dep && !a->ty);
  Decl *d = arena_alloc(sizeof(Decl));
  d->kind = a->is_value ? D_ENUMERATOR : is_type ? D_TYPE : D_TEMPLATE;
  d->name = name;
  d->scope = sc;
  d->ty = a->ty;
  d->val = a->val;
  d->tmpl = a->tmpl;
  d->targ = a;
  return d;
}

static void bind_param(Scope *sc, TParam *p, TArg *a) {
  if (!p->name)
    return;
  Decl *d;
  if (a->pack) {
    d = xcalloc(1, sizeof(Decl));
    d->kind = D_PACK;
    d->name = p->name;
    d->scope = sc;
    d->is_type_pack = p->kind != TP_VALUE;
    d->is_template_pack = p->kind == TP_TEMPLATE;
    dxw(d)->nelems = a->pack->n;
    dxw(d)->elems = xcalloc(dx(d)->nelems + 1, sizeof(Decl *));
    for (int i = 0; i < dx(d)->nelems; i++) {
      dx(d)->elems[i] = arg_decl(p->name, &a->pack->args[i], sc);
      dx(d)->elems[i]->pack = d;
    }
    sc->has_packs = true;
  } else {
    d = arg_decl(p->name, a, sc);
  }
  d->tok = p->tok;
  bind_decl(sc, p->name, d);
}

static TParams *template_params(Token **rest, Token *tok) {
  TParams *ps = xcalloc(1, sizeof(TParams));
  int cap = 0;
  ps->tok = tok;
  Scope *outer = cx.scope;
  cx.scope = ps->scope = new_scope(SC_TEMPLATE, outer, NULL);
  cx.scope->has_packs = outer->has_packs;
  tok = skip_tok(tok, T_LT);
  while (!is(tok, T_GT) && !is(tok, T_SHR)) {
    if (ps->n)
      tok = skip_tok(tok, T_COMMA);
    TParam p = {.tok = tok, .def_names = ps, .def_scope = outer, .def_seq = decl_seq};
    bool type = is(tok, T_CLASS) || is(tok, T_TYPENAME);
    if (type) {
      Token *t = tok->next;
      if (t->kind == TK_IDENT)
        t = t->next;
      type = is(t, T_COMMA) || is(t, T_GT) || is(t, T_SHR) || is(t, T_ASSIGN) || is(t, T_ELLIPSIS);
    }
    if (is(tok, T_TEMPLATE)) {
      p.kind = TP_TEMPLATE;
      p.inner = template_params(&tok, tok->next);
      if (!is(tok, T_CLASS) && !is(tok, T_TYPENAME))
        error_tok(tok, "expected 'class' after the parameters of a template parameter");
      type = true;
    }
    Token *constraint = type ? NULL : skip_type_constraint(tok);
    if (constraint) {
      p.concept = tok;
      ps->constrained = true;
      type = !is(constraint, T_AUTO) && !is(constraint, T_DECLTYPE);
      tok = constraint;
    }
    if (type) {
      if (!constraint)
        tok = tok->next;
      if (is(tok, T_ELLIPSIS)) {
        p.is_pack = true;
        tok = tok->next;
      }
      if (tok->kind == TK_IDENT) {
        p.name = name_of(tok);
        p.tok = tok;
        tok = tok->next;
      }
    } else {
      p.kind = TP_VALUE;
      p.type = tok;
      Token *name = value_param_name(tok, &p.is_pack);
      if (name) {
        p.name = name_of(name);
        p.tok = name;
      }
      // To the '=' or the end of the parameter.
      Token *end = p.type_end = scan_element(tok, GT_ENDS, NULL);
      while (tok != end && !is(tok, T_ASSIGN))
        tok = tok->kind == TK_IDENT && is(tok->next, T_LT) && tok->next->str && skip_angles(tok->next) ? skip_angles(tok->next)->next
              : is(tok, T_LPAREN) || is(tok, T_LBRACKET) ? skip_balanced(tok) : tok->next;
    }
    if (is(tok, T_ASSIGN)) {
      p.type_end = tok;
      p.def = tok->next;
      tok = scan_element(tok->next, GT_ENDS, NULL);
    }
    if (tok->kind == TK_EOF || (!is(tok, T_COMMA) && !is(tok, T_GT) && !is(tok, T_SHR)))
      error_tok(tok, "expected ',' or '>' in the template parameters");
    PUSH(ps->p, ps->n, cap, p);
    bind_param(ps->scope, &ps->p[ps->n - 1], generic_arg(&p, ps->n - 1));
  }
  tok = split_gt(tok)->next;
  if (is_requires(tok)) {
    ps->constrained = true;
    ps->requires_tok = tok->next;
    tok = skip_requires_clause(tok->next);
  }
  cx.scope = outer;
  *rest = tok;
  return ps;
}

Scope *bind_params(TParams *ps, TArgs *args, Scope *parent) {
  Scope *sc = new_scope(SC_TEMPLATE, parent, NULL);
  sc->has_packs = parent->has_packs;
  for (int i = 0; i < ps->n && i < args->n; i++)
    bind_param(sc, &ps->p[i], &args->args[i]);
  return sc;
}

// The parameters bound in sc and the template scopes around it, for something
// in the class or namespace cls.
Scope *rewrap(Scope *sc, Scope *cls) {
  if (sc->kind != SC_TEMPLATE)
    return cls;
  Scope *n = new_scope(SC_TEMPLATE, rewrap(sc->parent, cls), NULL);
  n->has_packs = sc->has_packs || cls->has_packs;
  for (Decl *d = sc->decls; d; d = d->scope_next) {
    Decl *c = xcalloc(1, sizeof(Decl));
    copy_decl(c, d);
    c->scope_next = NULL;
    bind_decl(n, d->name, c);
  }
  return n;
}

// The type of the value parameter p.
static Type *value_param_type(TParam *p, Scope *sc) {
  if (p->ty)
    return p->ty;
  Scope *saved = cx.scope;
  bool no_gt = cx.no_gt;
  cx.no_gt = false;
  cx.scope = sc;
  Token *t;
  Spec s;
  parse_specifiers(&t, p->type, &s, IN_PARAM);
  if (!s.ty)
    error_tok(p->type, "expected a template parameter");
  Declarator d;
  cx.expanding |= p->is_pack;
  bool expanding = cx.expanding;
  parse_declarator(&t, t, &d, s.ty, NAMED | ABSTRACT);
  cx.expanding = expanding && !p->is_pack;
  cx.scope = saved;
  cx.no_gt = no_gt;
  Type *ty = d.ty;
  if (ty->kind == TY_ARRAY)
    ty = pointer_to(ty->base);
  else if (ty->kind == TY_FUNC)
    ty = pointer_to(ty);
  Token *end = p->type;
  while (end != t)
    end = end->next;
  bool saved_pattern = cx.pattern;
  cx.scope = sc;
  // Nothing of the template in it: the same for every specialization.
  bool simple = true;
  for (Token *k = p->type; k != end && simple; k = k->next)
    if (k->kind == TK_IDENT) {
      Decl *dl = lookup(name_of(k), LK_ALL);
      simple = !dl || dl->scope->kind == SC_NAMESPACE;
    }
  cx.scope = saved;
  cx.pattern = saved_pattern;
  if (simple)
    p->ty = uncv(ty);
  return uncv(ty);
}

static void convert_arg(TArg *r, TParam *p, TArg *a, Scope *sc, Token *tok) {
  *r = *a;
  switch (p->kind) {
  case TP_TYPE:
    if (a->is_value || !a->ty)
      error_tok(tok, "expected a type as argument for the template parameter '%s'", p->name ? p->name->s : "");
    r->tmpl = NULL;
    return;
  case TP_TEMPLATE:
    if (!a->tmpl)
      error_tok(tok, "expected a template as argument for the template parameter '%s'", p->name ? p->name->s : "");
    r->ty = NULL;
    return;
  case TP_VALUE:
    break;
  }
  if (!a->is_value)
    error_tok(tok, "expected a value as argument for the template parameter '%s'", p->name ? p->name->s : "");
  Type *ty = value_param_type(p, sc);
  if (a->dep || is_dependent(ty)) {
    if (a->ty == NULL)
      r->ty = ty;
    return;
  }
  if (uses_auto(ty)) {
    CxxFunc *fn = a->node && a->node->kind == ND_CXX_SET ? single_function(a->node) : NULL;
    if (fn && fn->cls && !fn->is_static) {
      *r = (TArg){.is_value = true, .obj = fn->decl, .ty = member_ptr_to(fn->ty, fn->cls)};
    } else if (a->node) {
      Type *t = deduce_auto(ty, a->node, tok);
      *r = (TArg){0};
      evaluate(r, convert(a->node, t, NULL, tok), tok);
      r->ty = uncv(t);
    }
    return;
  }
  if (!a->node && same_type_nocv(a->ty, ty)) {
    r->ty = ty;
    return;
  }
  if (!a->node && !a->obj && is_integer(a->ty) && is_integer(ty) && !a->ty->mclass && !ty->mclass) {
    if (ty->kind == TY_ENUM || (a->ty->kind == TY_ENUM && a->ty->is_scoped))
      error_tok(tok, "the template argument of type '%s' does not convert to '%s'", cxx_type_str(a->ty), cxx_type_str(ty));
    r->val = ty->kind == TY_BOOL ? a->val != 0 : truncate_int(a->val, ty);
    if (r->val != a->val || (a->val < 0 && a->ty->is_unsigned != ty->is_unsigned && ty->kind != TY_BOOL))
      error_tok(tok, "the template argument does not fit in '%s'", cxx_type_str(ty));
    r->ty = ty;
    return;
  }
  Node *e = a->node ? a->node : arg_value(a, tok);
  *r = (TArg){.is_value = true, .ty = ty};
  if (ty->mclass || (is_ref(ty) && ty->base->kind == TY_FUNC) || (ty->kind == TY_PTR && ty->base->kind == TY_FUNC)) {
    if (e->kind == ND_CXX_SET) {
      bool ambiguous;
      CxxFunc *fn = resolve_address(e, ty, &ambiguous);
      if (!fn || ambiguous)
        error_tok(tok, "no function fits the template parameter of type '%s'", cxx_type_str(ty));
      r->obj = fn->decl;
      return;
    }
    if (a->obj && a->obj->kind != D_VAR) {
      if (!converts(e, ty))
        error_tok(tok, "the template argument does not convert to '%s'", cxx_type_str(ty));
      r->obj = a->obj;
      r->val = a->val;
      return;
    }
    if (is_null_constant(e)) {
      r->val = ty->mclass && ty->kind != TY_STRUCT ? -1 : 0;
      return;
    }
  }
  cx.const_ctx++;
  if (is_ref(ty)) {
    if (e->kind == ND_CXX_SET || !converts(e, ty))
      error_tok(tok, "the template argument does not convert to '%s'", cxx_type_str(ty));
    evaluate(r, addr_of(convert_known(e, ty, NULL, tok)), tok);
  } else {
    evaluate(r, convert(e, ty, "a template argument", tok), tok);
  }
  cx.const_ctx--;
  r->ty = ty;
}

// The pack of pattern p...  whose elements the arguments from k on are.
static TArgs *rest_args(TArgs *given, int k) {
  TArgs *a = new_args(MAX(given->n - k, 0));
  for (int i = 0; i < a->n; i++)
    a->args[i] = given->args[k + i];
  return a;
}

// An argument for each parameter of t: those given, converted, and default
// arguments. *scope gets the scope where the parameters are bound to them.
TArgs *complete_args(Template *t, TArgs *given, Scope **scope, Token *tok) {
  TParams *ps = t->params;
  TArgs *a = new_args(ps->n);
  Scope *sc = new_scope(SC_TEMPLATE, t->first.scope, NULL);
  sc->has_packs = t->first.scope->has_packs;
  SavedState saved;
  Instantiation in = {.tmpl = t, .args = given};
  bool entered = false;
  int k = 0;
  for (int i = 0; i < ps->n; i++) {
    TParam *p = &ps->p[i];
    TArg *r = &a->args[i];
    TArg *g = k < given->n && is_given(&given->args[k]) ? &given->args[k] : NULL;
    if ((p->kind == TP_VALUE && (!p->ty || !g)) || (!g && p->def))
      if (!entered) {
        save_state(&saved);
        enter_template(&in, sc, t->first.seq, tok);
        entered = true;
      }
    if (p->is_pack) {
      TArgs *pk = g && g->pack ? g->pack : i == ps->n - 1 || t->kind != TM_FUNC || g ? rest_args(given, k) : new_args(0);
      k = g && g->pack ? k + 1 : given->n;
      r->pack = new_args(pk->n);
      for (int j = 0; j < pk->n; j++)
        convert_arg(&r->pack->args[j], p, &pk->args[j], sc, tok);
    } else if (g) {
      if (g->is_expansion)
        error_tok(tok, "a pack expansion for the parameter '%s', which is no pack", p->name ? p->name->s : "");
      convert_arg(r, p, g, sc, tok);
      k++;
    } else if (p->def) {
      k++;
      Scope *at = sc;
      if (p->def_names != ps) {
        TArgs *so_far = new_args(i);
        memcpy(so_far->args, a->args, i * sizeof(TArg));
        at = bind_params(p->def_names, so_far, p->def_scope);
      }
      cx.scope = at;
      cx.seq_limit = p->def_seq;
      TArg d = {0};
      Token *end;
      cx.no_gt = true;
      if (p->kind == TP_TYPE) {
        d.ty = parse_type_id(&end, p->def);
      } else if (p->kind == TP_VALUE) {  // `int()` is no function type here
        parse_value_arg(&end, p->def, &d);
      } else {
        parse_arg(&end, p->def, &d);
      }
      cx.no_gt = false;
      convert_arg(r, p, &d, sc, p->def);
      cx.scope = sc;
    } else {
      if (entered)
        restore_state(&saved);
      error_tok(tok, "no argument for the parameter '%s' of the template '%s'", p->name ? p->name->s : "", t->name->s);
    }
    bind_param(sc, p, r);
    if (t->guide_for && i + 1 == t->nclass_params) {
      if (!entered) {
        save_state(&saved);
        enter_template(&in, sc, t->first.seq, tok);
        entered = true;
      }
      cx.pattern = false;
      member_types(t, sc, a);
    }
  }
  if (entered)
    restore_state(&saved);
  if (k < given->n)
    error_tok(tok, "too many arguments for the template '%s'", t->name->s);
  if (scope)
    *scope = sc;
  return a;
}

//
// Pack expansion
//

static void collect_packs(Expansion *x, Token *tok, Token *end);

static void add_pack(Expansion *x, Decl *d, Token *tok) {
  for (int i = 0; i < x->npacks; i++)
    if (x->packs[i] == d)
      return;
  if (x->npacks == 16)
    error_tok(tok, "too many parameter packs in one expansion");
  if (x->npacks && dx(d)->nelems != x->n)
    error_tok(tok, "parameter packs of different sizes are expanded together");
  x->n = dx(d)->nelems;
  x->packs[x->npacks++] = d;
}

// The packs in the elements between tok and the closing token end; those in
// an expansion of their own do not count.
static void collect_list(Expansion *x, Token *tok, Token *end, int flags) {
  while (tok != end && tok->kind != TK_EOF) {
    Token *dots = NULL;
    Token *e = scan_element(tok, flags, &dots);
    if (!dots)
      collect_packs(x, tok, e);
    else if (dots != tok) {              // (init op ... op pack) or pack...
      e = dots->next;
      Token *last = scan_element(e, flags, NULL);
      if (last != e)
        collect_packs(x, e, last);
      e = last;
    } else {
      e = scan_element(tok->next, flags, NULL);
    }
    tok = e == end ? e : e->next;
  }
}

static void collect_packs(Expansion *x, Token *tok, Token *end) {
  Walk w = {0};
  while (tok != end && tok->kind != TK_EOF) {
    Token *next = tok->next;
    if (tok->kind == TK_IDENT) {
      bool member = w.prev && (is(w.prev, T_SCOPE) || is(w.prev, T_DOT) || is(w.prev, T_ARROW) || is(w.prev, T_TEMPLATE));
      Decl *d = member ? NULL : lookup(name_of(tok), LK_ALL);
      if (d && (d->kind == D_PACK || (!x->n && !x->npacks && d->pack)))
        add_pack(x, d->kind == D_PACK ? d : d->pack, tok);
      bool args = is(next, T_LT) && starts_args(&w, tok);
      if (args) {
        Token *gt = skip_angles(next);
        args = gt != NULL;
        if (gt) {
          collect_list(x, next->next, gt, GT_ENDS);
          next = gt->next;
        }
      }
      if (is(next, T_SCOPE))
        enter_qualifier(&w, tok, args);
    } else if (is(tok, T_SIZEOF) && is(next, T_ELLIPSIS)) {
      next = skip_balanced(next->next);
    } else if (is(tok, T_LPAREN) || is(tok, T_LBRACKET) || is(tok, T_LBRACE)) {
      Token *close = next;
      next = skip_balanced(tok);
      while (close->next != next)
        close = close->next;
      collect_list(x, tok->next, close, 0);
    } else if (is(tok, T_STATIC_CAST) || is(tok, T_CONST_CAST) || is(tok, T_REINTERPRET_CAST) || is(tok, T_DYNAMIC_CAST)) {
      Token *gt = is(next, T_LT) ? skip_angles(next) : NULL;
      if (gt) {
        collect_list(x, next->next, gt, GT_ENDS);
        next = gt->next;
      }
    } else if (is(tok, T_SCOPE) && (!w.prev || w.prev->kind != TK_IDENT)) {
      w.qual = w.prev && is(w.prev, T_GT) ? NULL : global_ns;
    }
    w.prev = tok;
    tok = next;
  }
}

bool has_pack(Expansion *x, Token *tok, Token *end) {
  x->npacks = x->n = x->i = 0;
  x->saved = NULL;
  bool ambiguous = lookup_ambiguous;
  collect_packs(x, tok, end);
  lookup_ambiguous = ambiguous;
  return x->npacks > 0;
}

void expand_range(Expansion *x, Token *tok, Token *end) {
  if (!has_pack(x, tok, end))
    error_tok(tok, "the expansion has no parameter pack in it");
}

bool find_expansion(Expansion *x, Token *tok) {
  Token *dots = NULL;
  element_end(tok, &dots);
  x->end = dots ? dots->next : NULL;
  return dots && has_pack(x, tok, dots);
}

bool begin_expansion(Expansion *x, Token *tok) {
  if (find_expansion(x, tok))
    return true;
  if (x->end && !cx.pattern)
    error_tok(x->end, "the expansion has no parameter pack in it");
  return false;
}

bool next_element(Expansion *x) {
  if (!x->saved) {
    x->saved = cx.scope;
    x->saved_expanding = cx.expanding;
  }
  cx.scope = x->saved;
  if (x->i == x->n) {
    cx.expanding = x->saved_expanding;
    return false;
  }
  cx.expanding = true;
  x->is_expansion = false;
  Scope *sc = new_scope(SC_TEMPLATE, cx.scope, NULL);
  sc->has_packs = true;
  for (int i = 0; i < x->npacks; i++) {
    Decl *e = dx(x->packs[i])->elems[x->i];
    Decl *d = arena_alloc(sizeof(Decl));
    copy_decl(d, e);
    d->target = e;
    d->pack = x->packs[i];
    d->next = d->scope_next = NULL;
    x->is_expansion |= e->targ && e->targ->is_expansion;
    bind_decl(sc, x->packs[i]->name, d);
  }
  cx.scope = sc;
  x->i++;
  return true;
}

int pack_size(Token *tok) {
  Decl *d = tok->kind == TK_IDENT ? lookup(name_of(tok), LK_ALL) : NULL;
  if (d && d->kind != D_PACK)
    d = d->pack;
  if (!d)
    error_tok(tok, "'%.*s' is not a parameter pack", tok->len, tok->loc);
  return dx(d)->nelems;
}

//
// Template-ids
//

typedef struct {
  Token *tok, *end;
  Type *ty;
} TryTypeArg;

static bool ends_arg(Token *tok) {
  return is(tok, T_COMMA) || is(tok, T_GT) || is(tok, T_SHR) || is(tok, T_ELLIPSIS);
}

static void try_type_arg(void *arg) {
  TryTypeArg *t = arg;
  t->ty = parse_type_id(&t->end, t->tok);
  if (!ends_arg(t->end))
    error_tok(t->end, "not a type");
}

static bool arg_is_template(Token **rest, Token *tok, TArg *a) {
  if (tok->kind != TK_IDENT && !is(tok, T_SCOPE) && !is(tok, T_TYPENAME))
    return false;
  Token *after;
  Token *last = walk_name(is(tok, T_TYPENAME) ? tok->next : tok, &after);
  if (last->kind != TK_IDENT || after != last->next || !ends_arg(after))
    return false;
  Decl *d;
  if (last == tok) {
    d = lookup(name_of(tok), LK_ALL);
  } else {
    Token *t = is(tok, T_TYPENAME) ? tok->next : tok;
    Scope *sc = nested_name(&t, t);
    if (sc == dependent_scope && is(token_before(tok, last), T_TEMPLATE)) {
      a->tmpl = new_template(TM_PARAM, name_of(last), last, xcalloc(1, sizeof(TParams)), cx.scope);
      a->dep = dep_tokens(tok, after)->dep;
      *rest = after;
      return true;
    }
    d = sc && sc != dependent_scope ? lookup_in(sc, name_of(last), LK_ALL) : NULL;
  }
  if (!d || (d->kind != D_TEMPLATE && !(d->kind == D_TYPE && d->is_injected && injected_template(d))))
    return false;
  if (d->kind == D_TYPE)
    a->ty = d->ty;
  a->tmpl = d->kind == D_TYPE ? injected_template(d) : d->tmpl;
  if (d->targ)
    a->dep = d->targ->dep;
  *rest = after;
  return true;
}

// The template argument at tok: a type if it can be one.
static void parse_arg(Token **rest, Token *tok, TArg *a) {
  *a = (TArg){0};
  if (arg_is_template(rest, tok, a))
    return;
  if (starts_type(tok)) {
    Token *t = skip_type(tok);
    if (!is(t, T_LPAREN) && !is(t, T_LBRACE) && !is(t, T_SCOPE)) {
      a->ty = parse_type_id(rest, tok);
      return;
    }
    TryTypeArg arg = {tok};
    if (cxx_try(try_type_arg, &arg)) {
      a->ty = arg.ty;
      *rest = arg.end;
      return;
    }
  }
  parse_value_arg(rest, tok, a);
}

static void parse_value_arg(Token **rest, Token *tok, TArg *a) {
  *a = (TArg){.is_value = true};
  if (cx.pattern) {
    Token *end, *dots = NULL;
    end = element_end(tok, &dots);
    if (range_depends(tok, end)) {
      Decl *d = tok->kind == TK_IDENT && tok->next == end ? lookup(name_of(tok), LK_ALL) : NULL;
      if (d && d->targ && d->targ->dep) {
        a->dep = d->targ->dep;
        a->ty = d->ty;
      } else {
        a->dep = new_dep(DEP_TOKENS);
        a->dep->tok = tok;
        a->dep->end = end;
        a->dep->scope = cx.scope;
      }
      *rest = end;
      return;
    }
  }
  cx.const_ctx++;
  Node *e = parse_conditional(rest, tok);
  a->ty = e->ty;
  bool scalar = e->kind != ND_CXX_SET && e->kind != ND_CXX_LIST && !is_class(e->ty) && e->ty->kind != TY_ARRAY && e->ty->kind != TY_FUNC;
  if (scalar && (is_integer(e->ty) || !is_glvalue(e)) && !(e->ty->mclass && e->ty->kind == TY_STRUCT)) {
    Node copy = *e;
    Node *v;
    if (const_value(load(&copy), &v))
      evaluate(a, v, tok);
    else
      a->node = e;
  } else {
    a->node = e;
  }
  cx.const_ctx--;
}

// Most lists have one argument, and there are many.
static void add_arg(TArgs *a, int *cap, TArg *arg) {
  if (a->n == *cap) {
    *cap = *cap ? *cap * 2 : 1;
    a->args = realloc(a->args, *cap * sizeof(TArg));
  }
  a->args[a->n++] = *arg;
}

TArgs *parse_template_args(Token **rest, Token *lt) {
  Token *tok = lt->next;
  TArgs *a = xcalloc(1, sizeof(TArgs));
  int cap = 0;
  bool no_gt = cx.no_gt, expanding = cx.expanding;
  cx.no_gt = true;
  while (!is(tok, T_GT) && !is(tok, T_SHR)) {
    if (tok != lt->next)
      tok = skip_tok(tok, T_COMMA);
    TArg one;
    Expansion x;
    if (cx.scope->has_packs && begin_expansion(&x, tok)) {
      while (next_element(&x)) {
        Token *t;
        parse_arg(&t, tok, &one);
        one.is_expansion = x.is_expansion;
        add_arg(a, &cap, &one);
      }
      tok = x.end;
      continue;
    }
    cx.expanding = false;
    parse_arg(&tok, tok, &one);
    cx.expanding = expanding;
    if (is(tok, T_ELLIPSIS)) {
      one.is_expansion = true;
      tok = tok->next;
    }
    add_arg(a, &cap, &one);
  }
  cx.no_gt = no_gt;
  *rest = split_gt(tok)->next;
  return a;
}

// Template-ids are often read more than once: to see whether they start a
// type, then for the type. The result depends on the token and the scope.
typedef struct Known {
  struct Known *next;
  Token *tok, *end;
  Scope *scope;
  bool pattern;
  void *p;
} Known;

static Known **known;
static int nknown, known_size;

static Known **known_slot(Token *tok, Scope *sc) {
  return &known[mix(mix(0, (uintptr_t)tok), (uintptr_t)sc) & (known_size - 1)];
}

static Known *find_known(Token *tok) {
  if (!known_size)
    return NULL;
  for (Known *k = *known_slot(tok, cx.scope); k; k = k->next)
    if (k->tok == tok && k->scope == cx.scope && k->pattern == cx.pattern)
      return k;
  return NULL;
}

static void add_known(Token *tok, Token *end, void *p) {
  if (nknown >= known_size) {
    int n = known_size;
    Known **old = known;
    known_size = n ? n * 2 : 4096;
    known = xcalloc(known_size, sizeof(Known *));
    for (int i = 0; i < n; i++)
      for (Known *k = old[i], *next; k; k = next) {
        next = k->next;
        Known **slot = known_slot(k->tok, k->scope);
        k->next = *slot;
        *slot = k;
      }
    free(old);
  }
  Known *k = arena_alloc(sizeof(Known));
  *k = (Known){NULL, tok, end, cx.scope, cx.pattern, p};
  Known **slot = known_slot(tok, cx.scope);
  k->next = *slot;
  *slot = k;
  nknown++;
}

static bool args_depend(TArgs *a) {
  for (int i = 0; i < a->n; i++)
    if (arg_depends(&a->args[i]))
      return true;
  return false;
}

// The type that the name at tok, which means the template d, stands for with
// its arguments. A class template alone is a placeholder: its arguments are
// deduced from the initializer.
Type *template_type(Token **rest, Token *tok, Decl *d) {
  Template *t = d->kind == D_TEMPLATE ? d->tmpl : injected_template(d);
  if (!template_name(tok, d)) {
    *rest = tok->next;
    if (d->kind == D_TYPE)
      return d->ty;
    return class_placeholder(t);
  }
  Known *k = find_known(tok);
  if (k) {
    *rest = k->end;
    return k->p;
  }
  Token *end;
  TArgs *a = parse_template_args(&end, tok->next);
  Type *ty;
  if (t->kind != TM_ALIAS)
    ty = class_specialization(t, a, tok);
  else if (cx.pattern && !t->uses_all && args_depend(a)) {
    ty = dep_tokens(tok, end);          // what does not occur in the type can still make it invalid
    ty->dep->base = alias_specialization(t, a, tok);
  } else
    ty = alias_specialization(t, a, tok);
  add_known(tok, end, ty);
  *rest = end;
  return ty;
}

Type *pack_element(Token **rest, Token *tok) {
  TArgs *a = parse_template_args(rest, tok->next);
  if (cx.pattern && args_depend(a))
    return dep_tokens(tok, *rest);
  if (equal(tok, "__make_integer_seq")) {
    if (a->n != 3 || !a->args[0].tmpl || !a->args[1].ty || !a->args[2].is_value || a->args[2].obj)
      error_tok(tok, "invalid arguments for __make_integer_seq");
    int64_t n = a->args[2].val;
    if (n < 0 || n > 1 << 20)
      error_tok(tok, "the length of an integer sequence is negative or too large");
    TArgs *seq = new_args(n + 1);
    seq->args[0] = a->args[1];
    for (int64_t i = 0; i < n; i++)
      seq->args[i + 1] = (TArg){.is_value = true, .val = i, .ty = uncv(a->args[1].ty)};
    Template *t = a->args[0].tmpl;
    return t->kind == TM_ALIAS ? alias_specialization(t, seq, tok) : class_specialization(t, seq, tok);
  }
  if (!a->n || !a->args[0].is_value || a->args[0].obj || a->args[0].val < 0 || a->args[0].val + 1 >= a->n ||
      !a->args[a->args[0].val + 1].ty)
    error_tok(tok, "invalid arguments for __type_pack_element");
  return a->args[a->args[0].val + 1].ty;
}

Type *alias_specialization(Template *t, TArgs *args, Token *tok) {
  uint64_t hash = hash_args(args);
  Specialization *s = find_specialization(t, args, hash);
  if (s)
    return s->p;
  Scope *sc;
  TArgs *full = complete_args(t, args, &sc, tok);
  if (t->params->constrained && !args_depend(full))
    check_args(t, full, sc, tok);
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.tmpl = t, .args = args};
  enter_template(&in, sc, t->first.seq, tok);
  cx.pattern = cx.pattern && args_depend(args);
  Token *end;
  Type *ty = parse_type_id(&end, t->first.tok);
  restore_state(&saved);
  add_specialization(t, args, hash, ty);
  return ty;
}

static bool arg_is_internal(TArg *a) {
  if (a->pack) {
    for (int i = 0; i < a->pack->n; i++)
      if (arg_is_internal(&a->pack->args[i]))
        return true;
    return false;
  }
  if (a->obj && (a->obj->is_internal || (a->obj->fn && a->obj->fn->is_internal)))
    return true;
  return a->ty && type_is_internal(a->ty);
}

static bool in_std(CxxClass *c) {
  Scope *sc = c->scope;
  while (sc && sc != std_ns)
    sc = sc->parent;
  return sc != NULL;
}

// The visibility of a specialization: hidden also with a hidden class or
// enumeration among the arguments.
static int visibility_of(int vis, TArgs *a) {
  for (int i = 0; i < a->n && vis != 2; i++) {
    TArg *g = &a->args[i];
    if (g->pack) {
      vis = visibility_of(vis, g->pack);
      continue;
    }
    Type *ty = g->ty;
    while (ty && ty->base && ty->kind != TY_ENUM)
      ty = ty->base;
    if (ty && is_class(ty) && in_std(ty->cls)) {
      // The library's own classes are hidden, which says nothing about the
      // user's templates: what they are made of does.
      if (ty->cls->targs)
        vis = visibility_of(vis, ty->cls->targs);
      continue;
    }
    int own = g->obj ? g->obj->visibility : !ty ? 0 : is_class(ty) ? ty->cls->visibility : ty->decl ? ty->decl->visibility : 0;
    if (own == 2)
      vis = 2;
  }
  return vis;
}

static bool args_are_internal(TArgs *a) {
  for (int i = 0; i < a->n; i++)
    if (arg_is_internal(&a->args[i]))
      return true;
  return false;
}

// Whether a pack expansion gives the argument of a parameter that is no pack.
static bool expands_to_single(TParams *ps, TArgs *args) {
  for (int i = 0; i < args->n && i < ps->n && !ps->p[i].is_pack; i++)
    if (args->args[i].is_expansion)
      return true;
  return false;
}

Type *class_specialization(Template *t, TArgs *args, Token *tok) {
  if (t->kind == TM_PARAM) {
    Dep *d = new_dep(DEP_ID);
    d->tmpl = t;
    int k = t->params->n - 1;          // before the pack
    if (k >= 0 && t->params->p[k].is_pack && args->n >= k) {
      TArgs *a = new_args(k + 1);
      memcpy(a->args, args->args, k * sizeof(TArg));
      a->args[k].pack = rest_args(args, k);
      args = a;
    }
    d->args = args;
    return dep_type(d);
  }
  if (t->kind != TM_CLASS)
    error_tok(tok, "'%s' is not a class template", t->name->s);
  if (cx.pattern && expands_to_single(t->params, args)) {
    Dep *d = new_dep(DEP_ID);
    d->tmpl = t;
    d->args = args;
    return dep_type(d);
  }
  uint64_t hash = hash_args(args);
  Specialization *s = find_specialization(t, args, hash);
  if (s)
    return s->p;
  Scope *sc;
  TArgs *full = complete_args(t, args, &sc, tok);
  uint64_t full_hash = hash_args(full);
  s = find_specialization(t, full, full_hash);
  Type *ty;
  if (s) {
    ty = s->p;
  } else {
    if (cx.pattern && args_depend(full)) {
      Dep *d = new_dep(DEP_ID);
      d->tmpl = t;
      d->args = full;
      ty = dep_type(d);
    } else {
      if (t->params->constrained)
        check_args(t, full, sc, tok);
      CxxClass *c = new_class(t->name, tok, t->scope, is(t->first.tok, T_UNION) ? TY_UNION : TY_STRUCT, sc);
      c->decl->access = t->decl->access;
      c->tmpl = t;
      c->targs = full;
      c->in_template = true;
      c->is_internal = is_internal_scope(t->scope) || args_are_internal(full);
      c->visibility = c->decl->visibility = visibility_of(t->decl->visibility, full);
      c->inst_seq = t->first.seq;
      ty = c->ty;
    }
    add_specialization(t, full, full_hash, ty);
  }
  if (!same_args(args, full))
    add_specialization(t, args, hash, ty);
  return ty;
}

//
// Instantiation
//

// Picks the partial specialization for the arguments, or returns NULL for the
// primary template. *out gets its arguments.
static Template *choose_partial(Template *t, TArgs *args, TArgs **out, Token *tok) {
  Template *best = NULL;
  TArgs *best_args = NULL;
  bool ambiguous = false;
  for (int i = 0; i < t->npartials; i++) {
    Template *p = t->partials[i];
    TArgs *a;
    if (!match_partial(p, args, &a, tok))
      continue;
    if (!best || more_specialized_class(p, best)) {
      ambiguous = false;
      best = p;
      best_args = a;
    } else if (!more_specialized_class(best, p)) {
      ambiguous = true;
    }
  }
  if (ambiguous)
    error_tok(tok, "more than one partial specialization fits '%s<%s>'", t->name->s, args_str(args));
  *out = best_args;
  return best;
}

// Parses the definitions of the members called name that are outside of c's
// template, for c.
static void pull(CxxClass *c, Name *name) {
  if (c->outer && c->outer->in_template)
    pull(c->outer, name);
  Template *t = c->partial ? c->partial : c->tmpl;
  if (!t || c->is_explicit || !t->members)
    return;
  PulledName *p = c->pulled;
  while (p && p->name != name)
    p = p->next;
  if (!p) {
    p = xcalloc(1, sizeof(PulledName));
    p->name = name;
    p->next = c->pulled;
    c->pulled = p;
  }
  TArgs *args = c->partial ? c->partial_args : c->targs;
  for (;;) {
    OutOfLine *o = p->last ? p->last->next : t->members;
    while (o && o->name != name)
      o = o->next;
    if (!o)
      return;
    p->last = o;
    SavedState saved;
    save_state(&saved);
    jmp_buf *trap = error_trap;
    error_trap = NULL;
    Instantiation in = {.cls = c};
    enter_template(&in, bind_params(o->params, args, o->scope), o->seq, o->tok);
    cx.pattern = false;
    cx.uneval = 0;
    replay_declaration(o->tok);
    error_trap = trap;
    restore_state(&saved);
  }
}

bool complete_class(CxxClass *c, Token *tok) {
  if (c->is_complete || !c->in_template || c->is_instantiating || c->is_parsing)
    return c->is_complete;
  if (c->is_explicit)
    return false;
  if (!c->def && !c->tmpl) {         // member class that is defined outside
    pull(c, c->name);
    if (c->is_complete || !c->def)
      return c->is_complete;
  }
  if (!tok)
    tok = c->tok;
  SavedState saved;
  Token *key = c->def_key, *def = c->def;
  if (c->tmpl) {
    Template *t = c->tmpl;
    if (!t->def.tok && t->scope->cls && t->scope->cls->in_template)
      pull(t->scope->cls, t->name);
    TArgs *args = c->targs;
    Template *p = t->npartials ? choose_partial(t, c->targs, &args, tok) : NULL;
    if (c->is_complete || c->is_instantiating)
      return c->is_complete;
    if (p) {
      c->partial = p;
      c->partial_args = args;
      t = p;
    } else {
      args = c->targs;
    }
    if (!t->def.tok)
      return false;
    c->scope->parent = bind_params(t->def.params, args, t->def.scope);
    c->scope->has_packs = c->scope->parent->has_packs;
    c->inst_seq = t->def.seq;
    c->pack = t->pack;
    c->isa = t->isa;
    key = t->def.tok;
    def = t->def_name;
  }
  save_state(&saved);
  jmp_buf *trap = error_trap;
  error_trap = NULL;
  Instantiation in = {.cls = c};
  enter_template(&in, c->scope->parent, c->inst_seq, tok);
  cx.pattern = false;
  cx.uneval = 0;
  c->is_instantiating = true;
  define_class(&def, def, c, key);
  c->is_instantiating = false;
  error_trap = trap;
  restore_state(&saved);
  return c->is_complete;
}

// Replays the declaration of a function template in the scope sc.
static void replay_function(TDecl *decl, bool is_guide, Scope *sc, Spec *s, Declarator *d, Token **rest) {
  cx.scope = sc;
  Scope *up = skip_template_scopes(sc);
  Token *tok;
  if (is_guide) {
    *s = (Spec){0};
    guide_declarator(rest, decl->tok, d);
    return;
  }
  AccessDelay delay = delay_access();  // the return type of a member that is defined outside
  parse_specifiers(&tok, decl->tok, s, up->kind == SC_CLASS ? IN_CLASS : IN_NAMESPACE);
  parse_declarator(&tok, tok, d, s->ty, NAMED);
  check_delayed_access(delay, d->scope);
  *rest = declarator_end(tok, d);
}

typedef struct {
  Template *t;
  TArgs *given;
  Token *tok;
  CxxFunc *fn;
} Substitution;

static void substitute(void *arg) {
  Substitution *s = arg;
  Template *t = s->t;
  Scope *sc;
  TArgs *args = complete_args(t, s->given, &sc, s->tok);
  uint64_t hash = hash_args(args);
  Specialization *known = find_specialization(t, args, hash);
  if (known) {
    s->fn = known->p;
    return;
  }
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.tmpl = t, .args = args};
  enter_template(&in, sc, t->first.seq, s->tok);
  cx.pattern = false;
  Spec sp;
  Declarator d;
  Token *tok;
  if (t->params->constrained && !params_satisfied(t->params, args))
    error_tok(s->tok, "the constraints of '%s' are not satisfied", t->name->s);
  replay_function(&t->first, t->is_guide, sc, &sp, &d, &tok);
  if (d.requires_tok && !clause_holds(d.requires_tok, d.requires_scope))
    error_tok(s->tok, "the constraints of '%s' are not satisfied", t->name->s);
  known = find_specialization(t, args, hash);      // the declaration may have asked for itself
  if (known) {
    s->fn = known->p;
    restore_state(&saved);
    return;
  }
  if (t->guide_for) {
    TArgs *own = new_args(t->nclass_params);
    memcpy(own->args, args->args, own->n * sizeof(TArg));
    d.ty = copy_type(d.ty);
    d.ty->return_ty = class_specialization(t->guide_for, own, s->tok);
  }
  CxxFunc *fn = new_function(t->name, d.tok, t->is_guide ? enclosing_ns(t->scope) : t->scope, d.ty);
  fn->is_guide = t->is_guide && !t->guide_for;
  fn->params = d.params;
  fn->nparams = d.nparams;
  fn->packs = d.packs;
  fn->is_ctor = d.is_ctor;
  fn->is_conversion = d.conversion != NULL;
  fn->is_static = fn->cls && (sp.is_static || t->name->op == T_NEW || t->name->op == T_DELETE ||
                              t->name->op == T_NEW_ARRAY || t->name->op == T_DELETE_ARRAY);
  fn->is_explicit = sp.is_explicit;
  fn->is_constexpr = sp.is_constexpr;
  fn->is_consteval = sp.is_consteval;
  fn->is_inline = true;
  fn->is_user_provided = true;
  fn->is_auto = uses_auto(d.ty->return_ty);
  fn->is_internal = is_internal_scope(t->scope) || (!fn->cls && sp.is_static) || args_are_internal(args);
  fn->is_local = fn->cls && fn->cls->fn;
  fn->has_noexcept_spec = d.has_noexcept;
  fn->noexcept_tok = d.noexcept_tok;
  fn->noexcept_scope = d.noexcept_scope;
  add_fn_attr(fn, &sp.attr);
  add_fn_attr(fn, &d.attr);
  fn->tmpl = t;
  fn->targs = args;
  fn->in_template = true;
  fn->used_at = s->tok;
  fn->seq = t->first.seq;
  fn->body_scope = d.scope;
  Decl *dl = new_decl(D_FUNC, t->name, d.tok, t->decl->scope);
  dl->visibility = visibility_of(t->decl->visibility, args);
  dl->fn = fn;
  dl->ty = fn->ty;
  dl->access = t->decl->access;
  dl->is_static_member = fn->is_static;
  SET_X(dx, dl, deprecated, sp.attr.deprecated ? sp.attr.deprecated : d.attr.deprecated);
  fn->decl = dl;
  if (t->def.tok == t->first.tok && t->def_body) {
    fn->is_defined = true;
    fn->body = t->def_body;
    if (is(fn->body, T_ASSIGN)) {
      fn->body = NULL;
      fn->is_defined = false;
      fn->is_deleted = true;
    }
  }
  restore_state(&saved);
  add_specialization(t, args, hash, fn);
  s->fn = fn;
}

static CxxFunc *inherited_specialization(Template *t, TArgs *args, uint64_t hash, Token *tok) {
  CxxFunc *f = function_specialization(t->inherited, args, tok);
  CxxFunc *g = NULL;
  if (f) {
    g = inherited_ctor(t->scope->cls, f, tok);
    g->tmpl = t;
    g->targs = f->targs;
    g->in_template = true;
    Decl *d = new_decl(D_FUNC, g->name, tok, t->scope);
    d->fn = g;
    d->ty = g->ty;
    d->access = f->decl->access;
    g->decl = d;
  }
  add_specialization(t, args, hash, g);
  return g;
}

CxxFunc *function_specialization(Template *t, TArgs *args, Token *tok) {
  uint64_t hash = hash_args(args);
  Specialization *known = find_specialization(t, args, hash);
  if (known)
    return known->p;
  if (t->inherited)
    return inherited_specialization(t, args, hash, tok);
  Substitution s = {t, args, tok, NULL};
  if (!cxx_try(substitute, &s))
    s.fn = NULL;
  if (!find_specialization(t, args, hash))
    add_specialization(t, args, hash, s.fn);
  return s.fn;
}

// Finds the body of a function that comes from a template.
void complete_function(CxxFunc *fn) {
  Template *t = fn->tmpl;
  if (!t) {
    if (fn->cls && fn->cls->in_template)
      pull(fn->cls, fn->name);
    return;
  }
  if (t->inherited || fn->is_defined)
    return;
  if (!t->def.tok && t->scope->cls && t->scope->cls->in_template)
    pull(t->scope->cls, t->name);
  if (!t->def.tok || !t->def_body)
    return;
  SavedState saved;
  save_state(&saved);
  jmp_buf *trap = error_trap;
  error_trap = NULL;
  Instantiation in = {.fn = fn};
  enter_template(&in, NULL, t->def.seq, fn->used_at);
  cx.pattern = false;
  cx.uneval = 0;
  Spec sp;
  Declarator d;
  Token *tok;
  replay_function(&t->def, false, bind_params(t->def.params, fn->targs, t->def.scope), &sp, &d, &tok);
  // The names in the definition are those the body uses.
  for (int i = 0; i < fn->nparams && i < d.nparams; i++) {
    fn->params[i].name = d.params[i].name;
    fn->params[i].tok = d.params[i].tok;
    fn->params[i].ty = d.params[i].ty;
  }
  fn->packs = d.packs;
  fn->tok = d.tok;
  fn->body = t->def_body;
  fn->body_scope = d.scope;
  fn->seq = t->def.seq;
  fn->is_defined = true;
  defined_with(fn, t->isa);
  error_trap = trap;
  restore_state(&saved);
}

void complete_static_member(Decl *v) {
  if (v->scope->kind == SC_CLASS)
    pull(v->scope->cls, v->name);
}

//
// Variable templates
//

static Decl *variable_of(Template *t, TArgs *args, Token *tok) {
  uint64_t hash = hash_args(args);
  Specialization *s = find_specialization(t, args, hash);
  if (s)
    return s->p;
  Scope *sc;
  TArgs *full = complete_args(t, args, &sc, tok);
  uint64_t full_hash = hash_args(full);
  s = find_specialization(t, full, full_hash);
  if (s) {
    add_specialization(t, args, hash, s->p);
    return s->p;
  }
  if (!t->def.tok && t->scope->cls && t->scope->cls->in_template)
    pull(t->scope->cls, t->name);
  if (t->params->constrained)
    check_args(t, full, sc, tok);
  Template *from = t;
  TArgs *pargs = full;
  if (t->npartials) {
    Template *p = choose_partial(t, full, &pargs, tok);
    if (p)
      from = p;
    else
      pargs = full;
  }
  TDecl *decl = from->def.tok ? &from->def : &from->first;
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.tmpl = t, .args = full};
  sc = bind_params(decl->params, pargs, decl->scope);
  enter_template(&in, sc, decl->seq, tok);
  cx.pattern = false;
  cx.uneval = 0;
  Spec sp;
  Declarator d;
  Token *rest;
  parse_specifiers(&rest, decl->tok, &sp, IN_NAMESPACE);
  parse_declarator(&rest, rest, &d, sp.ty, NAMED | MAY_INIT);
  rest = declarator_end(rest, &d);
  restore_state(&saved);
  Decl *v = new_decl(D_VAR, t->name, d.tok, t->scope);
  v->visibility = visibility_of(t->decl->visibility, full);
  v->ty = sp.is_constexpr ? cv_type(d.ty, !is_ref(d.ty), false) : d.ty;
  v->access = t->decl->access;
  v->is_static_member = t->scope->kind == SC_CLASS;
  v->is_inline = true;
  v->is_constexpr = sp.is_constexpr;
  v->is_internal = is_internal_scope(t->scope) || args_are_internal(full) || (sp.is_static && !v->is_static_member);
  v->is_tls = sp.is_tls;
  v->tmpl = t;
  v->targs = full;
  v->in_template = true;
  dxw(v)->init_scope = d.scope;
  dxw(v)->init_seq = decl->seq;
  SET_X(dx, v, init_tok, rest);
  if (sp.is_extern && is(rest, T_SEMI))
    SET_X(dx, v, init_tok, NULL);
  add_specialization(t, full, full_hash, v);
  if (!same_args(args, full))
    add_specialization(t, args, hash, v);
  return v;
}

Decl *variable_specialization_of(Decl *d, TArgs *args, Token *tok) {
  return variable_of(d->tmpl, args, tok);
}

Decl *variable_specialization(Token **rest, Token *tok, Decl *d) {
  Known *k = find_known(tok);
  if (k) {
    *rest = k->end;
    return k->p;
  }
  Token *end;
  TArgs *a = parse_template_args(&end, tok->next);
  Decl *v = variable_of(d->tmpl, a, tok);
  add_known(tok, end, v);
  *rest = end;
  return v;
}

// The templates of an overload set, to be called with explicit arguments.
Decl *with_explicit_args(Decl *set, TArgs *args) {
  Decl head = {0}, *cur = &head;
  for (Decl *d = set; d; d = d->next) {
    if (!d->fn->is_pattern)
      continue;
    Decl *c = xcalloc(1, sizeof(Decl));
    copy_decl(c, d);
    c->next = NULL;
    c->targs = args;
    cur = cur->next = c;
  }
  return head.next;
}

//
// Declarations of templates
//

Scope *dependent_scope;

bool is_initializer_list(Template *t) {
  static Name *name;
  if (!name)
    name = intern_name("initializer_list", 16);
  if (t->name != name)
    return false;
  Scope *sc = t->scope;
  while (sc != std_ns && sc->is_inline)
    sc = sc->parent;
  return sc == std_ns;
}

Type *initializer_list_of(Type *elem, Token *tok) {
  Decl *d = lookup_in(std_ns, intern_name("initializer_list", 16), LK_ALL);
  if (!d || d->kind != D_TEMPLATE)
    error_tok(tok, "a braced list needs std::initializer_list, which is not declared");
  TArgs *a = new_args(1);
  a->args[0].ty = elem;
  return class_specialization(d->tmpl, a, tok);
}

Type *class_placeholder(Template *t) {
  Type *ty = copy_type(ty_auto);
  ty->origin = ty_auto;
  ty->dep = new_dep(DEP_ID);
  ty->dep->tmpl = t;
  return ty;
}

Template *placeholder_template(Type *ty) {
  return ty->kind == TY_VOID && ty->dep ? ty->dep->tmpl : NULL;
}

// Whether the arguments of the partial specialization p, whose own are `own`,
// are args. Finding that out may be impossible, which means no.
typedef struct {
  Template *p;
  TArgs *own, *args;
  Token *tok;
  bool same;
} TryPartial;

static void try_partial(void *arg) {
  TryPartial *t = arg;
  Scope *sc;
  TArgs *own = complete_args(t->p, t->own, &sc, t->tok);
  (void)own;
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.tmpl = t->p->primary, .args = t->args};
  enter_template(&in, sc, t->p->def.seq, t->tok);
  cx.pattern = false;
  Token *end;
  TArgs *given = parse_template_args(&end, t->p->args_tok);
  restore_state(&saved);
  t->same = same_args(complete_args(t->p->primary, given, NULL, t->tok), t->args);
}

bool partial_fits(Template *p, TArgs *own, TArgs *args, Token *tok) {
  TryPartial t = {p, own, args, tok};
  return cxx_try(try_partial, &t) && t.same;
}

Template *new_template(TemplateKind kind, Name *name, Token *tok, TParams *ps, Scope *sc) {
  Template *t = xcalloc(1, sizeof(Template));
  t->kind = kind;
  t->name = name;
  t->tok = tok;
  t->params = ps;
  t->scope = sc;
  t->members_tail = &t->members;
  t->isa = opt_isa;
  return t;
}

Decl *declare_template(Template *t) {
  Decl *d = new_decl(D_TEMPLATE, t->name, t->tok, t->scope);
  d->tmpl = t;
  d->access = cx.access;
  t->decl = d;
  bind_decl(t->scope, t->name, d);
  return d;
}

// Default arguments may be given by any declaration.
static void merge_defaults(Template *t, TParams *ps, Token *tok) {
  if (ps == t->params)
    return;
  if (ps->n != t->params->n)
    error_tok(tok, "'%s' is redeclared with %d template parameters instead of %d", t->name->s, ps->n, t->params->n);
  for (int i = 0; i < ps->n; i++) {
    TParam *p = &t->params->p[i], *q = &ps->p[i];
    if (p->kind != q->kind || p->is_pack != q->is_pack)
      error_tok(q->tok, "'%s' is redeclared with other template parameters", t->name->s);
    if (!q->def)
      continue;
    p->def = q->def;
    p->def_names = q->def_names;
    p->def_scope = q->def_scope;
    p->def_seq = q->def_seq;
  }
}

static Token *skip_to(Token *tok, int id) {
  while (!is(tok, id)) {
    if (tok->kind == TK_EOF || is(tok, T_RBRACE))
      error_tok(tok, "expected '%s'", token_spelling(id));
    tok = is(tok, T_LPAREN) || is(tok, T_LBRACE) || is(tok, T_LBRACKET) ? skip_balanced(tok) : tok->next;
  }
  return tok;
}

// Whether every parameter occurs between tok and end.
static bool uses_all(TParams *ps, Token *tok, Token *end) {
  for (int i = 0; i < ps->n; i++) {
    bool seen = !ps->p[i].name;
    for (Token *t = tok; t != end && !seen; t = t->next)
      seen = t->kind == TK_IDENT && name_of(t) == ps->p[i].name;
    if (!seen || !ps->p[i].name)
      return false;
  }
  return true;
}

static Token *alias_template(Token *tok, TParams *ps) {
  Token *name = tok->next;
  if (name->kind != TK_IDENT)
    error_tok(name, "expected a name");
  Scope *sc = cx.scope;
  Attr attr;
  init_attr(&attr);
  tok = skip_tok(skip_attributes(name->next), T_ASSIGN);
  Token *end = skip_to(tok, T_SEMI);
  Decl *old = declared_here(sc, name_of(name));
  if (old && old->kind == D_TEMPLATE && old->tmpl->kind == TM_ALIAS)
    return end->next;
  if (old && !old->is_tag)
    error_tok(name, "redeclaration of '%s'", name_of(name)->s);
  Template *t = new_template(TM_ALIAS, name_of(name), name, ps, sc);
  t->uses_all = uses_all(ps, tok, end);
  declare_template(t);
  t->first = t->def = (TDecl){ps, tok, sc, decl_seq + 1};
  return end->next;
}

// The name that a declaration declares, found without parsing it.
typedef struct {
  Token *start;          // of the qualified name
  Token *name;           // its last part: an identifier, `operator` or '~'
  Token *after;          // what follows it and its arguments
  bool is_func, is_guide, is_friend, is_static;
  bool typed;            // there is a type before it
} DeclName;

static void find_name(Token *tok, DeclName *n) {
  Token *first = tok;
  bool typed = false;
  *n = (DeclName){0};
  for (;;) {
    if (tok->kind == TK_EOF || is(tok, T_SEMI) || is(tok, T_LBRACE) || is(tok, T_RPAREN))
      error_tok(first, "expected the declaration of a template");
    if (is_attr_list(tok)) {
      tok = skip_balanced(tok);
      continue;
    }
    if (is(tok, T_OPERATOR) || is(tok, T_TILDE) || tok->kind == TK_IDENT || is(tok, T_SCOPE)) {
      Token *after, *last = walk_name(tok, &after);
      if (is(last, T_STAR)) {          // C::*
        tok = last;
        continue;
      }
      if (is(last, T_OPERATOR)) {
        Type *conv = NULL;
        Scope *saved = cx.scope;
        bool pattern = cx.pattern;
        cx.pattern = true;
        operator_id(&after, last->next, &conv);
        cx.pattern = pattern;
        cx.scope = saved;
        if (is(after, T_LT) && skip_angles(after))
          after = skip_angles(after)->next;
        *n = (DeclName){tok, last, after, .is_func = true, .is_friend = n->is_friend, .is_static = n->is_static};
        return;
      }
      if (is(last, T_TILDE)) {
        *n = (DeclName){tok, last, last->next->next, .is_func = true};
        return;
      }
      if (last->kind != TK_IDENT)
        error_tok(last, "expected a name");
      after = skip_attributes(after);
      if (is(after, T_LPAREN)) {
        Token *t = after->next;
        while (t->kind == TK_IDENT && is(t->next, T_SCOPE))
          t = t->next->next;
        if (!typed && (is(t, T_STAR) || is(t, T_AND) || is(t, T_ANDAND))) {
          typed = true;
          tok = after->next;
          continue;
        }
        n->start = tok;
        n->name = last;
        n->after = after;
        n->is_func = true;
        n->typed = typed;
        n->is_guide = !typed && is(skip_balanced(after), T_ARROW);
        return;
      }
      if (typed && !is(after, T_SCOPE) && after->kind != TK_IDENT) {
        n->start = tok;
        n->name = last;
        n->after = after;
        return;
      }
      typed = true;
      tok = after;
      continue;
    }
    if (tok->kind == TK_KEYWORD) {
      switch (tok->val) {
      case T_FRIEND: n->is_friend = true; break;
      case T_STATIC: n->is_static = true; break;
      case T_DECLTYPE: case T_TYPEOF:
        typed = true;
        tok = skip_balanced(tok->next);
        continue;
      case T_ATTRIBUTE: case T_ALIGNAS: case T_EXPLICIT:
        tok = is(tok->next, T_LPAREN) ? skip_balanced(tok->next) : tok->next;
        continue;
      case T_EXTERN: case T_INLINE: case T_CONSTEXPR: case T_CONSTEVAL: case T_CONSTINIT: case T_THREAD_LOCAL:
      case T_VIRTUAL: case T_CONST: case T_VOLATILE: case T_TYPENAME: case T_EXTENSION: case T_STRUCT: case T_CLASS:
      case T_UNION: case T_ENUM: case T_REGISTER: case T_RESTRICT:
        break;
      default:
        typed = true;
      }
    }
    tok = tok->next;
  }
}

// Whether a class template's arguments are its parameters, in order.
static bool are_own_params(TArgs *a, TParams *ps) {
  if (a->n != ps->n)
    return false;
  for (int i = 0; i < a->n; i++) {
    TArg *x = &a->args[i];
    Dep *d = x->dep ? x->dep : x->ty ? x->ty->dep : NULL;
    if (!d || d->kind != DEP_PARAM || d->index != i || (x->ty && !x->is_value && (x->ty->is_const || x->ty->is_volatile)))
      return false;
  }
  return true;
}

// If the qualified name at tok goes through a class template whose arguments
// depend on the parameters: that template, or the partial specialization of it
// that the arguments mean.
static Template *dependent_owner(Token *tok, Token *name, TParams *ps) {
  Scope *sc = NULL;
  if (is(tok, T_SCOPE)) {
    sc = global_ns;
    tok = tok->next;
  }
  while (tok != name && tok->kind == TK_IDENT) {
    Decl *d = sc ? lookup_in(sc, name_of(tok), LK_ALL) : lookup(name_of(tok), LK_ALL);
    Token *gt = is(tok->next, T_LT) ? skip_angles(tok->next) : NULL;
    if (!gt) {
      Decl *e = sc ? lookup_in(sc, name_of(tok), LK_SCOPE) : lookup(name_of(tok), LK_SCOPE);
      if (!e || (e->kind == D_TYPE && !is_class(e->ty)))
        return NULL;
      sc = e->kind == D_NAMESPACE ? dx(e)->ns : e->ty->cls->scope;
      tok = tok->next->next;
      continue;
    }
    Scope *saved = cx.scope;
    cx.scope = ps->scope;
    bool depends = range_depends(tok->next->next, gt);
    cx.scope = saved;
    if (!depends || !d || d->kind != D_TEMPLATE)
      return NULL;
    Template *t = d->tmpl;
    SavedState state;
    save_state(&state);
    Instantiation in = {.tmpl = t};
    enter_template(&in, ps->scope, INT32_MAX, tok);
    cx.pattern = true;
    Token *end;
    TArgs *a = parse_template_args(&end, tok->next);
    if (!are_own_params(a, ps)) {
      a = complete_args(t, a, NULL, tok);
      Template *p = NULL;
      for (int i = 0; i < t->npartials && !p; i++)
        if (same_args(t->partials[i]->pattern_args, a) && same_constraints(t->partials[i]->params, ps))
          p = t->partials[i];
      if (!p)
        error_tok(tok, "'%s' has no partial specialization with these arguments", t->name->s);
      t = p;
    }
    restore_state(&state);
    return t;
  }
  return NULL;
}

static Token *store_member(Template *owner, Name *name, TParams *ps, Token *tok, Token *end) {
  OutOfLine *o = xcalloc(1, sizeof(OutOfLine));
  *o = (OutOfLine){NULL, name, ps, tok, cx.scope, decl_seq};
  *owner->members_tail = o;
  owner->members_tail = &o->next;
  return end;
}

// Where the name after the qualifier belongs. The class is a real one.
static Scope *qualifier_scope(DeclName *n) {
  if (n->start == n->name)
    return NULL;
  Token *t;
  AccessDelay delay = delay_access();  // a member may be named by private names
  Scope *sc = nested_name(&t, n->start);
  check_delayed_access(delay, sc == dependent_scope ? NULL : sc);
  if (t != n->name && !(is(t, T_TEMPLATE) && t->next == n->name))
    error_tok(n->name, "expected a name");
  if (sc != dependent_scope && !is(n->name, T_OPERATOR))
    sc = declaring_scope(sc, name_of(n->name));
  return sc;
}

static Token *class_end(Token *tok) {
  while (!is(tok, T_LBRACE)) {
    if (tok->kind == TK_EOF || is(tok, T_SEMI))
      error_tok(tok, "expected '{'");
    tok = is(tok, T_LPAREN) ? skip_balanced(tok) : tok->next;
  }
  return skip_tok(skip_attributes(skip_balanced(tok)), T_SEMI);
}

static bool nondeduced_arg(TArg *a);

static bool nondeduced_type(Type *ty) {
  for (; ty; ty = ty->base) {
    if (ty->mclass && nondeduced_type(ty->mclass))
      return true;
    if (ty->dep && (ty->dep->kind == DEP_TOKENS || ty->dep->kind == DEP_EXPANSION))
      return true;
    if (ty->dep && ty->dep->kind == DEP_ID)
      for (int i = 0; i < ty->dep->args->n; i++)
        if (nondeduced_arg(&ty->dep->args->args[i]))
          return true;
    if (ty->kind == TY_FUNC) {
      for (Type *p = ty->params; p; p = p->next)
        if (nondeduced_type(p))
          return true;
      return nondeduced_type(ty->return_ty);
    }
  }
  return false;
}

static bool nondeduced_arg(TArg *a) {
  if (a->pack) {
    for (int i = 0; i < a->pack->n; i++)
      if (nondeduced_arg(&a->pack->args[i]))
        return true;
    return false;
  }
  return (a->ty && !a->is_value && nondeduced_type(a->ty)) || (a->dep && a->dep->kind != DEP_PARAM);
}

static Template *partial_specialization(Template *t, Token *lt, TParams *ps) {
  SavedState state;
  save_state(&state);
  Instantiation in = {.tmpl = t};
  enter_template(&in, ps->scope, INT32_MAX, lt);
  cx.pattern = true;
  Token *end;
  TArgs *a = complete_args(t, parse_template_args(&end, lt), NULL, lt);
  restore_state(&state);
  for (int i = 0; i < t->npartials; i++)
    if (same_args(t->partials[i]->pattern_args, a) && t->partials[i]->params->n == ps->n &&
        same_constraints(t->partials[i]->params, ps))
      return t->partials[i];
  Template *p = new_template(t->kind, t->name, lt, ps, t->scope);
  p->primary = t;
  p->decl = t->decl;
  p->pattern_args = a;
  p->args_tok = lt;
  for (int i = 0; i < a->n && !p->must_check; i++)
    p->must_check = nondeduced_arg(&a->args[i]);
  for (int i = 0; i < ps->n; i++)        // the type of the value can say more than the value
    if (ps->p[i].kind == TP_VALUE) {
      Scope *saved = cx.scope;
      cx.scope = ps->scope;
      p->must_check |= range_depends(ps->p[i].type, ps->p[i].type_end);
      cx.scope = saved;
    }
  PUSH(t->partials, t->npartials, t->cap_partials, p);
  return p;
}

static Token *class_template(Token *key, TParams *ps, DeclName *n, Token *start) {
  Token *tok = n->after;
  bool defines = !is(tok, T_SEMI);
  Token *end = defines ? class_end(tok) : tok->next;
  Scope *sc = skip_template_scopes(cx.scope), *qual = NULL;
  bool has_args = is(n->name->next, T_LT) && n->name->next != tok;
  if (n->start != n->name) {
    Template *owner = dependent_owner(n->start, n->name, ps);
    if (owner)
      return store_member(owner, name_of(n->name), ps, start, end);
    sc = qual = qualifier_scope(n);
  } else if (n->is_friend) {
    sc = enclosing_ns(sc);
  }
  Name *name = name_of(n->name);
  Decl *d = declared_here(sc, name);
  if ((!d || d->kind != D_TEMPLATE) && (qual || has_args || n->is_friend))
    d = lookup_in(sc, name, LK_ALL);
  if (d && d->kind != D_TEMPLATE && !(d->is_tag && !d->is_injected))
    error_tok(n->name, "redeclaration of '%s' as a different kind of entity", name->s);
  Template *t = d && d->kind == D_TEMPLATE ? real_decl(d)->tmpl : NULL;
  if (!t) {
    if (qual || has_args)
      error_tok(n->name, "no class template '%s' was declared", name->s);
    t = new_template(TM_CLASS, name, n->name, ps, sc);
    declare_template(t);
    if (n->is_friend)
      t->decl->is_hidden = true;
  } else {
    if (t->kind != TM_CLASS)
      error_tok(n->name, "'%s' is not a class template", name->s);
    if (!n->is_friend)
      t->decl->is_hidden = false;
  }
  if (n->is_friend) {
    CxxClass *c = current_class();
    PUSH(c->friend_tmpls, c->nfriend_tmpls, c->cap_friend_tmpls, t);
    if (!t->first.tok)
      t->first = (TDecl){ps, key, cx.scope, decl_seq};
    return end;
  }
  if (has_args)
    t = partial_specialization(t, n->name->next, ps);
  else
    merge_defaults(t, ps, n->name);
  TDecl decl = {ps, key, qual ? rewrap(cx.scope, qual) : cx.scope, decl_seq};
  if (!t->first.tok)
    t->first = decl;
  if (!defines)
    return end;
  if (t->def.tok)
    error_tok(n->name, "redefinition of '%s'", name->s);
  t->def = decl;
  t->def_name = tok;
  t->pack = pack_cur;
  t->isa = opt_isa;
  return end;
}

static Token *variable_template(Token *tok, TParams *ps, DeclName *n, Token *start) {
  Token *end = skip_to(n->after, T_SEMI)->next;
  Scope *sc = skip_template_scopes(cx.scope), *qual = NULL;
  if (n->start != n->name) {
    Template *owner = dependent_owner(n->start, n->name, ps);
    if (owner)
      return store_member(owner, name_of(n->name), ps, start, end);
    sc = qual = qualifier_scope(n);
  }
  bool has_args = is(n->name->next, T_LT) && n->name->next != n->after;
  Name *name = name_of(n->name);
  Decl *d = declared_here(sc, name);
  if (d && (d->kind != D_TEMPLATE || d->tmpl->kind != TM_VAR))
    error_tok(n->name, "redeclaration of '%s' as a different kind of entity", name->s);
  Template *t = d ? d->tmpl : NULL;
  if (!t) {
    if (qual || has_args)
      error_tok(n->name, "no variable template '%s' was declared", name->s);
    t = new_template(TM_VAR, name, n->name, ps, sc);
    declare_template(t);
  }
  if (has_args)
    t = partial_specialization(t, n->name->next, ps);
  else
    merge_defaults(t, ps, n->name);
  TDecl decl = {ps, tok, cx.scope, decl_seq};
  if (!t->first.tok)
    t->first = decl;
  bool in_class = !qual && sc->kind == SC_CLASS;
  if (is(n->after, T_SEMI) ? (is(tok, T_EXTERN) || (in_class && n->is_static)) : t->def.tok != NULL) {
    if (!is(n->after, T_SEMI))
      error_tok(n->name, "redefinition of '%s'", name->s);
    return end;
  }
  t->def = decl;
  return end;
}

// The function template among those in the set that decl declares again.
static Decl *find_redeclaration(Decl *set, Template *t, bool has_body, bool only) {
  Decl *one = NULL;
  int n = 0;
  if (only) {
    // Outside of its class: if just one is not defined, it is that.
    for (Decl *d = set; d; d = d->next)
      if (d->fn->is_pattern && !d->target && d->fn->tmpl->params->n == t->params->n) {
        n++;
        if (!d->fn->tmpl->def.tok)
          one = d;
      }
    if (n == 1 && one)
      return one;
  }
  for (Decl *d = set; d; d = d->next)
    if (d->fn->is_pattern && !d->target && !(has_body && d->fn->tmpl->def.tok && !cx.explicit_spec) && !d->fn->tmpl->inherited &&
        same_template(d->fn->tmpl, t))
      return d;
  return NULL;
}

static void add_guide(Template *cls, Template *t, bool is_explicit) {
  CxxFunc *fn = new_function(t->name, t->tok, enclosing_ns(t->scope), func_type(ty_void));
  fn->is_pattern = true;
  fn->is_guide = !t->guide_for;
  fn->tmpl = t;
  fn->is_explicit = is_explicit;
  t->fn = fn;
  Decl *d = new_decl(D_FUNC, t->name, t->tok, t->scope);
  d->fn = fn;
  d->ty = fn->ty;
  fn->decl = t->decl = d;
  Decl **p = t->guide_for ? &cls->ctor_guides : &cls->guides;
  while (*p)
    p = &(*p)->next;
  *p = d;
}

static void declare_guide(Template *cls, Token *name, Token *tok, TParams *ps, Scope *sc) {
  Template *t = new_template(TM_FUNC, cls->name, name, ps, sc);
  t->first = (TDecl){ps, tok, cx.scope, decl_seq};
  t->is_guide = true;
  add_guide(cls, t, is(tok, T_EXPLICIT));
}

// A deduction guide without template parameters at tok. Returns NULL if
// there is none.
Token *plain_guide(Token *tok) {
  Token *name = tok;
  if (is(name, T_EXPLICIT))
    name = is(name->next, T_LPAREN) ? skip_balanced(name->next) : name->next;
  if (name->kind != TK_IDENT || !is(name->next, T_LPAREN))
    return NULL;
  Token *arrow = skip_balanced(name->next);
  if (!is(arrow, T_ARROW))
    return NULL;
  Decl *d = lookup_in(cx.scope, name_of(name), LK_ALL);
  if (!d || d->kind != D_TEMPLATE || d->tmpl->kind != TM_CLASS)
    return NULL;
  TParams *ps = xcalloc(1, sizeof(TParams));
  ps->p = xcalloc(1, sizeof(TParam));
  ps->tok = tok;
  ps->scope = new_scope(SC_TEMPLATE, cx.scope, NULL);
  Scope *saved = cx.scope;
  cx.scope = ps->scope;
  declare_guide(d->tmpl, name, tok, ps, saved);
  cx.scope = saved;
  return skip_to(arrow, T_SEMI)->next;
}

static Token *function_template(Token *tok, TParams *ps, DeclName *n, Token *start) {
  Token *t = skip_attributes(n->after);
  skip_tok(t, T_LPAREN);
  t = skip_balanced(t);                        // to the body
  while (!is(t, T_SEMI) && !is(t, T_LBRACE) && !is(t, T_COLON) && !is(t, T_TRY) && !is(t, T_ASSIGN)) {
    if (t->kind == TK_EOF)
      error_tok(t, "expected ';'");
    Token *gt = t->kind == TK_IDENT && is(t->next, T_LT) ? skip_angles(t->next) : NULL;
    t = gt ? gt->next : is(t, T_LPAREN) || is(t, T_LBRACKET) ? skip_balanced(t)
        : is_requires(t) ? skip_requires_clause(t->next) : t->next;
  }
  Token *body = is(t, T_SEMI) ? NULL : t;
  Token *end = !body ? t->next : is(t, T_ASSIGN) ? skip_to(t, T_SEMI)->next : skip_body(t);
  if (body && is(body, T_ASSIGN) && !is(body->next, T_DELETE) && !is(body->next, T_DEFAULT))
    error_tok(body, "a member function template cannot be virtual");

  Scope *sc = skip_template_scopes(cx.scope), *qual = NULL;
  Type *conv = NULL;
  Name *name;
  if (is(n->name, T_OPERATOR)) {
    Token *u;
    Scope *saved = cx.scope;
    cx.scope = ps->scope;
    bool pattern = cx.pattern;
    cx.pattern = true;
    name = operator_id(&u, n->name->next, &conv);
    cx.pattern = pattern;
    cx.scope = saved;
  } else {
    name = is(n->name, T_TILDE) ? name_of(n->name->next) : name_of(n->name);
  }
  if (n->start != n->name) {
    Template *owner = dependent_owner(n->start, n->name, ps);
    if (owner && !n->is_friend)
      return store_member(owner, name, ps, start, end);
    if (owner)
      return end;                      // friend member of every specialization: access is not checked that far
    sc = qual = qualifier_scope(n);
  } else if (n->is_friend) {
    sc = enclosing_ns(sc);
  }
  CxxClass *c = sc->kind == SC_CLASS ? sc->cls : NULL;
  if (c && qual && cx.explicit_spec)   // a member of a specialization
    complete_class(c, n->name);
  if (n->is_guide) {
    Decl *d = lookup_in(sc, name, LK_ALL);
    if (!d || d->kind != D_TEMPLATE || d->tmpl->kind != TM_CLASS)
      error_tok(n->name, "a deduction guide needs a class template");
    declare_guide(d->tmpl, n->name, tok, ps, sc);
    return end;
  }
  Template *nt = new_template(TM_FUNC, name, n->name, ps, sc);
  TDecl decl = {ps, tok, cx.scope, decl_seq};
  nt->first = decl;
  bool is_ctor = c && !n->typed && name == c->name && n->name->kind == TK_IDENT;
  Decl *set = is_ctor ? c->ctors : declared_here(sc, name);
  if (set && set->kind != D_FUNC) {
    if (!set->is_tag)
      error_tok(n->name, "redeclaration of '%s' as a different kind of entity", name->s);
    set = NULL;
  }
  bool in_class = c && !qual;
  Decl *d = in_class ? NULL : find_redeclaration(set, nt, body != NULL, qual != NULL);
  if (qual && !d)
    error_tok(n->name, "no function template '%s' matches this declaration", name->s);
  CxxClass *here = n->is_friend ? current_class() : NULL;
  if (!d) {
    CxxFunc *fn = new_function(name, n->name, sc, func_type(ty_void));
    fn->ty->is_variadic = true;
    fn->is_pattern = true;
    fn->tmpl = nt;
    fn->is_ctor = is_ctor;
    fn->is_conversion = conv != NULL;
    fn->is_static = c && n->is_static;
    nt->fn = fn;
    d = new_decl(D_FUNC, name, n->name, sc);
    d->fn = fn;
    d->ty = fn->ty;
    d->access = n->is_friend ? AC_PUBLIC : cx.access;
    d->is_static_member = fn->is_static;
    fn->decl = nt->decl = d;
    decl.seq = nt->first.seq = decl_seq;
    if (is_ctor) {
      Decl **p = &c->ctors;
      while (*p)
        p = &(*p)->next;
      *p = d;
    } else if (here && here->in_template && body) {
      d->next = here->hidden;
      here->hidden = d;
    } else {
      d->is_hidden = n->is_friend;
      bind_decl(sc, name, d);
    }
  } else {
    Template *old = d->fn->tmpl;
    if (body && old->def.tok && !cx.explicit_spec)
      error_tok(n->name, "redefinition of '%s'", name->s);
    if (!n->is_friend) {
      d->is_hidden = false;
      merge_defaults(old, ps, n->name);
    }
    nt = old;
  }
  if (here)
    PUSH(here->friend_tmpls, here->nfriend_tmpls, here->cap_friend_tmpls, nt);
  if (body) {
    nt->def = decl;
    nt->def_body = body;
    nt->isa = opt_isa;
  }
  return end;
}

// A deduction guide: name(parameters) -> type. The declarator is that of a
// function that returns the type.
void guide_declarator(Token **rest, Token *tok, Declarator *d) {
  while (is(tok, T_EXPLICIT) || is(tok, T_INLINE) || is(tok, T_CONSTEXPR))
    tok = is(tok, T_EXPLICIT) && is(tok->next, T_LPAREN) ? skip_balanced(tok->next) : tok->next;
  parse_declarator(rest, tok, d, ty_auto, NAMED);
}

//
// Class template argument deduction
//

static bool is_member_type(Token *tok, Name **name) {
  *name = NULL;
  if (is(tok, T_USING) && is(tok->next, T_TYPENAME)) {
    Token *after, *last = walk_name(tok->next->next, &after);
    if (last->kind == TK_IDENT && is(after, T_SEMI))
      *name = name_of(last);
  } else if (is(tok, T_USING)) {
    if (tok->next->kind == TK_IDENT && is(skip_attributes(tok->next->next), T_ASSIGN))
      *name = name_of(tok->next);
  } else if (is(tok, T_TYPEDEF)) {
    DeclName n;
    find_name(tok->next, &n);
    if (n.name->kind == TK_IDENT)
      *name = name_of(n.name);
  }
  return *name != NULL;
}

typedef struct {
  Token *start;          // of a type declaration, or a constructor's name
  Token *tmpl;           // constructor template: the '<'
  Name *type;
  bool is_explicit, is_used;
} ClassPart;

static void parse_member_type(void *arg) {
  Token *tok = arg;
  if (is(tok, T_USING) && is(tok->next, T_TYPENAME)) {
    Token *t, *last = walk_name(tok->next->next, &t);
    Decl *d = new_decl(D_TYPE, name_of(last), last, cx.scope);
    d->ty = parse_type_id(&t, tok->next);
    bind_decl(cx.scope, d->name, d);
    return;
  }
  if (is(tok, T_USING)) {
    Token *t = skip_attributes(tok->next->next)->next;
    Decl *d = new_decl(D_TYPE, name_of(tok->next), tok->next, cx.scope);
    d->ty = parse_type_id(&t, t);
    bind_decl(cx.scope, d->name, d);
    return;
  }
  Spec s;
  Declarator d;
  parse_specifiers(&tok, tok, &s, IN_NAMESPACE);
  parse_declarator(&tok, tok, &d, s.ty, NAMED);
  Decl *t = new_decl(D_TYPE, d.name, d.tok, cx.scope);
  t->ty = d.ty;
  bind_decl(cx.scope, d.name, t);
}

// The names of the class and its types, as a constructor's parameters use them.
void member_types(Template *guide, Scope *sc, TArgs *args) {
  Scope *saved = cx.scope;
  cx.scope = sc;
  TArgs *own = new_args(guide->nclass_params);
  memcpy(own->args, args->args, own->n * sizeof(TArg));
  Decl *d = new_decl(D_TYPE, guide->guide_for->name, guide->tok, sc);
  d->ty = class_specialization(guide->guide_for, own, guide->tok);
  d->is_injected = true;
  bind_decl(sc, d->name, d);
  for (int i = 0; i < guide->ntypes; i++)
    parse_member_type(guide->types[i]);
  cx.scope = saved;
}

static void use_types(ClassPart *parts, int n, Token *tok, Token *end) {
  for (; tok != end && tok->kind != TK_EOF; tok = tok->next)
    for (int i = 0; tok->kind == TK_IDENT && i < n; i++) {
      ClassPart *p = &parts[i];
      if (p->type != name_of(tok) || p->is_used)
        continue;
      p->is_used = true;
      Token *e = p->start;
      while (!is(e, T_SEMI))
        e = e->next;
      use_types(parts, n, p->start->next, e);
    }
}

typedef struct {
  Template *cls;
  ClassPart *parts, *ctor;
  int n;
} CtorGuide;

static void make_ctor_guide(void *arg) {
  CtorGuide *g = arg;
  Template *c = g->cls;
  Token *name = g->ctor->start, *end = skip_balanced(name->next);
  for (int i = 0; i < g->n; i++)
    g->parts[i].is_used = false;
  if (g->ctor->tmpl)
    use_types(g->parts, g->n, g->ctor->tmpl, name);
  use_types(g->parts, g->n, name->next, end);

  TParams *ps = xcalloc(1, sizeof(TParams));
  *ps = *c->params;
  ps->scope = new_scope(SC_TEMPLATE, c->def.scope, NULL);
  ps->scope->has_packs = c->def.scope->has_packs;
  Template *t = new_template(TM_FUNC, c->name, name, ps, c->scope);
  t->is_guide = true;
  t->guide_for = c;
  t->nclass_params = ps->n;
  for (int i = 0; i < g->n; i++)
    if (g->parts[i].is_used)
      PUSH(t->types, t->ntypes, t->cap_types, g->parts[i].start);
  Instantiation in = {.tmpl = c};
  enter_template(&in, ps->scope, c->def.seq, name);
  cx.pattern = true;
  TArgs *own = new_args(ps->n);
  for (int i = 0; i < ps->n; i++) {
    TArg *a = generic_arg(&ps->p[i], i);
    TArg *one = a->pack ? &a->pack->args[0] : a;
    (one->dep ? one->dep : one->ty->dep)->is_class_param = true;
    own->args[i] = *a;
    bind_param(ps->scope, &c->def.params->p[i], a);
  }
  member_types(t, ps->scope, own);
  if (g->ctor->tmpl) {
    Token *rest;
    TParams *more = template_params(&rest, g->ctor->tmpl);
    TParams *all = xcalloc(1, sizeof(TParams));
    // Constraints of the class are checked when it is named.
    *all = (TParams){.n = ps->n + more->n, .p = xcalloc(ps->n + more->n + 1, sizeof(TParam)), .tok = ps->tok, .scope = more->scope,
                     .constrained = ps->constrained || more->constrained, .requires_tok = more->requires_tok};
    memcpy(all->p, ps->p, ps->n * sizeof(TParam));
    memcpy(all->p + ps->n, more->p, more->n * sizeof(TParam));
    // The numbers of the constructor's own parameters follow the class's.
    more->scope = all->scope = new_scope(SC_TEMPLATE, ps->scope, NULL);
    all->scope->has_packs = ps->scope->has_packs;
    for (int i = 0; i < more->n; i++) {
      TParam *p = &all->p[ps->n + i];
      bind_param(all->scope, p, generic_arg(p, ps->n + i));
      p->def_names = all;
      p->def_scope = c->def.scope;
    }
    t->params = ps = all;
  }
  for (int i = 0; i < t->nclass_params; i++)       // the names used in the definition
    if (c->def.params->p[i].name && ps->p[i].name != c->def.params->p[i].name) {
      if (ps->p == c->params->p) {
        TParam *p = xcalloc(ps->n + 1, sizeof(TParam));
        memcpy(p, ps->p, ps->n * sizeof(TParam));
        ps->p = p;
      }
      ps->p[i].name = c->def.params->p[i].name;
    }
  t->first = (TDecl){ps, name, c->def.scope, c->def.seq};
  add_guide(c, t, g->ctor->is_explicit);
  parse_pattern(t);
  // Copies are handled apart.
  if (!g->ctor->tmpl && t->npparams == 1 && is_ref(t->pattern->params) && t->pattern->params->base->kind == TY_DEPENDENT &&
      t->pattern->params->base->dep->kind == DEP_ID && t->pattern->params->base->dep->tmpl == c &&
      same_args(t->pattern->params->base->dep->args, own))
    error_tok(name, "no guide");
}

// C++20: an aggregate's bases and members as the parameters of a constructor,
// which the class template does not have. Adds to sig those of the bases.
static void base_params(TokenList *sig, Token *tok, Token *brace) {
  while (tok != brace && !is(tok, T_COLON))
    tok = is(tok, T_LPAREN) ? skip_balanced(tok) : tok->next;
  while (tok != brace) {
    Token *t = tok->next;
    while (is(t, T_PUBLIC) || is(t, T_PRIVATE) || is(t, T_PROTECTED) || is(t, T_VIRTUAL))
      t = t->next;
    Token *end = t;
    int depth = 0;
    while (end != brace && (depth || !is(end, T_COMMA))) {
      depth += is(end, T_LT) - is(end, T_GT) - 2 * is(end, T_SHR);
      if (is(end, T_LPAREN)) {
        Token *after = skip_balanced(end);
        add_tokens(sig, t, after);
        t = end = after;
      } else {
        end = end->next;
      }
    }
    add_tokens(sig, t, end);
    add_id(sig, T_COMMA);
    tok = end;
  }
}

// That of the member at tok, if it is one that an initializer is for. Returns
// false if the class is not an aggregate that arguments can be deduced for.
static bool member_param(TokenList *sig, Token *tok, bool is_private) {
  static int skipped[] = {T_STATIC, T_USING, T_TYPEDEF, T_FRIEND, T_STATIC_ASSERT, T_TEMPLATE};
  for (size_t i = 0; i < sizeof(skipped) / sizeof(*skipped); i++)
    if (is(tok, skipped[i]))
      return true;
  if (is(tok, T_VIRTUAL))
    return false;
  if (is(tok, T_STRUCT) || is(tok, T_CLASS) || is(tok, T_UNION) || is(tok, T_ENUM)) {
    Token *t = tok;
    while (!is(t, T_SEMI) && !is(t, T_LBRACE) && t->kind != TK_EOF)
      t = t->next;
    if (is(t, T_LBRACE))                // a type, or an anonymous member
      return is(skip_balanced(t), T_SEMI) && (is(tok, T_ENUM) || tok->next->kind == TK_IDENT);
    if (t == tok->next->next)
      return true;
  }
  DeclName n;
  find_name(tok, &n);
  if (n.is_func)
    return true;
  if (is_private || !(is(n.after, T_SEMI) || is(n.after, T_ASSIGN) || is(n.after, T_LBRACE)))
    return false;                       // also arrays, bit-fields and lists of declarators
  add_tokens(sig, tok, n.after);
  add_id(sig, T_ASSIGN);
  add_id(sig, T_LBRACE);
  add_id(sig, T_RBRACE);
  add_id(sig, T_COMMA);
  return true;
}

// The end of the list: the last ',' goes.
static Token *finish_params(TokenList *sig, int id) {
  Token *last = sig->first;
  while (last->next && last->next->next)
    last = last->next;
  if (last->next && is(last->next, T_COMMA)) {
    last->next = NULL;
    sig->tail = &last->next;
  }
  add_id(sig, id);
  add_id(sig, T_SEMI);
  return sig->first;
}

// Finds the constructors in the tokens of the primary template.
static void find_ctors(Template *t) {
  t->has_ctor_guides = true;
  if (!t->def.tok && t->scope->cls && t->scope->cls->in_template)
    pull(t->scope->cls, t->name);
  if (!t->def.tok)
    return;
  Token *tok = t->def_name;
  while (!is(tok, T_LBRACE))
    tok = is(tok, T_LPAREN) ? skip_balanced(tok) : tok->next;
  Token *end = skip_balanced(tok);
  ClassPart *parts = NULL;
  int n = 0, cap = 0;
  TokenList sig = {.at = t->tok};
  sig.tail = &sig.first;
  bool aggregate = opt_cxx_version >= 202002, is_private = is(t->def.tok, T_CLASS);
  add_tokens(&sig, t->tok, t->tok->next);
  add_id(&sig, T_LPAREN);
  if (aggregate)
    base_params(&sig, t->def_name, tok);
  for (tok = tok->next; tok->next != end;) {
    if (is(tok, T_SEMI) || ((is(tok, T_PUBLIC) || is(tok, T_PRIVATE) || is(tok, T_PROTECTED)) && is(tok->next, T_COLON))) {
      if (!is(tok, T_SEMI))
        is_private = !is(tok, T_PUBLIC);
      tok = is(tok, T_SEMI) ? tok->next : tok->next->next;
      continue;
    }
    ClassPart p = {0};
    Token *m = skip_attributes(tok);
    if (is(m, T_TEMPLATE) && is(m->next, T_LT)) {
      p.tmpl = m->next;
      Token *gt = skip_angles(p.tmpl);
      if (!gt)
        error_tok(m, "expected '>'");
      m = is_requires(gt->next) ? skip_requires_clause(gt->next->next) : gt->next;
      m = skip_attributes(m);
    }
    while (is(m, T_EXPLICIT) || is(m, T_CONSTEXPR) || is(m, T_INLINE)) {
      p.is_explicit |= is(m, T_EXPLICIT) && !is(m->next, T_LPAREN);
      m = is(m->next, T_LPAREN) && is(m, T_EXPLICIT) ? skip_balanced(m->next) : m->next;
      m = skip_attributes(m);
    }
    p.start = m;
    if ((m->kind == TK_IDENT && name_of(m) == t->name && is(m->next, T_LPAREN)) || (!p.tmpl && is_member_type(m, &p.type)))
      PUSH(parts, n, cap, p);
    if (aggregate && !p.type)
      aggregate = !(m->kind == TK_IDENT && name_of(m) == t->name && is(m->next, T_LPAREN)) && (p.tmpl || member_param(&sig, m, is_private));
    // To the end of the member.
    bool has_value = false;
    tok = m;
    while (tok->next != end && !is(tok, T_SEMI)) {
      if (!has_value && is_requires(tok)) {
        tok = skip_requires_clause(tok->next);
        continue;
      }
      has_value |= is(tok, T_ASSIGN);
      if (is(tok, T_LBRACE)) {
        Token *after = skip_balanced(tok);
        if (!is(after, T_SEMI) && !is(after, T_COMMA) && !is(after, T_LBRACE) && !(after->kind == TK_IDENT && is(after->next, T_SEMI))) {
          tok = after;
          break;
        }
        tok = after;
      } else {
        tok = is(tok, T_LPAREN) || is(tok, T_LBRACKET) ? skip_balanced(tok) : tok->next;
      }
    }
  }
  if (aggregate) {
    ClassPart p = {.start = finish_params(&sig, T_RPAREN)};
    PUSH(parts, n, cap, p);
  }
  for (int i = 0; i < n; i++) {
    if (parts[i].type)
      continue;
    CtorGuide g = {t, parts, &parts[i], n};
    Decl *old = t->ctor_guides;
    Decl **last = &t->ctor_guides;
    while (*last)
      last = &(*last)->next;
    SavedState saved;
    save_state(&saved);
    bool ok = cxx_try(make_ctor_guide, &g);
    restore_state(&saved);
    if (!ok) {      // it uses something else of the class
      *last = NULL;
      t->ctor_guides = old;
    }
  }
}

static Decl *copy_guides(Decl *d, bool copy, Decl **tail_of) {
  Decl head = {0}, *cur = &head;
  for (; d; d = d->next) {
    if (copy && d->fn->is_explicit)
      continue;
    Decl *c = xcalloc(1, sizeof(Decl));
    copy_decl(c, d);
    c->next = NULL;
    cur = cur->next = c;
  }
  if (head.next)
    *tail_of = cur;
  return head.next;
}

// Guides with a first parameter that is a std::initializer_list.
static Decl *list_guides(Decl *d) {
  Decl head = {0}, *cur = &head;
  for (; d; d = d->next) {
    Template *t = d->fn->tmpl;
    parse_pattern(t);
    if (!t->npparams || !(t->npparams == 1 || t->pparams[1].def || t->pparams[1].is_pack))
      continue;
    Type *p = nonref(t->pparams[0].ty);
    if (p->kind != TY_DEPENDENT || p->dep->kind != DEP_ID || !is_initializer_list(p->dep->tmpl))
      continue;
    Decl *c = xcalloc(1, sizeof(Decl));
    copy_decl(c, d);
    c->next = NULL;
    cur = cur->next = c;
  }
  return head.next;
}

// The specialization of the class template that the placeholder ty stands for,
// from the initializers. copy: the form T x = e.
Type *deduce_class(Type *ty, Node **args, int n, bool copy, Token *tok) {
  Template *t = placeholder_template(nonref(ty));
  if (!t->has_ctor_guides)
    find_ctors(t);
  Node *list = NULL;
  if (n == 1 && args[0]->kind == ND_CXX_LIST) {
    list = args[0];
    args = list->cxx->elems;
    n = list->cxx->n;
  }
  Type *found = NULL;
  if (n == 1 && args[0]->kind != ND_CXX_LIST && args[0]->kind != ND_CXX_SET && is_class(args[0]->ty)) {
    CxxClass *c = args[0]->ty->cls;
    complete_class(c, tok);
    while (c && c->tmpl != t)
      c = c->nbases ? c->bases[0].cls : NULL;
    if (c)
      found = c->ty;
  }
  if (!found) {
    Decl *tail = NULL;
    Decl *set = copy_guides(t->guides, false, &tail);
    if (tail)
      tail->next = t->ctor_guides;
    else
      set = t->ctor_guides;
    CxxFunc *fn = NULL;
    Decl *lists = list && n ? list_guides(set) : NULL;
    if (lists)
      fn = overload(lists, NULL, NULL, &list, 1, copy, tok, true);
    if (!fn && set)
      fn = overload(set, NULL, NULL, args, n, copy, tok, n == 0);
    if (fn)
      found = fn->ty->return_ty;
    else if (!n)
      found = class_specialization(t, new_args(0), tok);
    else
      error_tok(tok, "cannot deduce the arguments of the class template '%s'", t->name->s);
  }
  if (is_ref(ty))
    error_tok(tok, "a reference to the class template '%s' without arguments", t->name->s);
  return cv_type(found, ty->is_const, ty->is_volatile);
}

// noexcept(...) of a function that comes from a template, when it matters.
void need_noexcept(CxxFunc *fn) {
  Token *tok = fn->noexcept_tok;
  if (!tok)
    return;
  fn->noexcept_tok = NULL;
  SavedState saved;
  save_state(&saved);
  jmp_buf *trap = error_trap;
  error_trap = NULL;
  Instantiation in = {.fn = fn};
  enter_template(&in, fn->noexcept_scope, fn->seq ? fn->seq : INT32_MAX, tok);
  cx.pattern = false;
  cx.uneval = 1;
  cx.const_ctx = 1;
  if (fn->cls && !fn->is_static) {
    cx.this_cls = fn->cls;
    cx.this_cv = fn->ty->is_const | fn->ty->is_volatile << 1;
  }
  Node *e = parse_conditional(&tok, tok->next);
  skip_tok(tok, T_RPAREN);
  if (const_int(contextual_bool(e), "the operand of noexcept")) {
    fn->ty = copy_type(fn->ty);
    fn->ty->is_noexcept = true;
    fn->decl->ty = fn->ty;
  }
  error_trap = trap;
  restore_state(&saved);
}

// The specialization that a declaration of type fty with these explicit
// arguments, or NULL, means.
CxxFunc *specialized_function(Decl *set, Type *fty, TArgs *args, Token *tok) {
  CxxFunc *best = NULL;
  bool ambiguous = false;
  for (Decl *d = set; d; d = d->next) {
    if (d->kind != D_FUNC || !d->fn->is_pattern)
      continue;
    CxxFunc *f = deduce_declaration(d, fty, args, tok);
    if (!f || f == best)
      continue;
    int c = best ? compare_templates(f->tmpl, best->tmpl, -1) : -1;
    if (c < 0) {
      best = f;
      ambiguous = false;
    } else if (!c) {
      ambiguous = true;
    }
  }
  if (ambiguous)
    error_tok(tok, "the specialization fits more than one function template");
  return best;
}

static void instantiate_function(CxxFunc *fn, bool is_extern) {
  if (fn->is_deleted || !fn->in_template)
    return;
  if (is_extern) {
    if (!fn->is_inline_decl && !fn->is_used)
      fn->is_extern_inst = true;
    return;
  }
  if (fn->is_extern_inst)
    fn->is_used = false;               // what was used so far counted on another file
  fn->is_extern_inst = false;
  if (!fn->is_defined)
    complete_function(fn);
  if (!fn->is_defined || (fn->is_defaulted && !fn->is_virtual && !fn->is_user_provided))
    return;
  fn->is_inline = false;
  if (fn->obj) {
    set_linkage(fn->obj, fn->decl, fn->is_internal, true);
    fn->obj->is_inline = false;
  }
  func_obj(fn);
  if (fn->is_ctor)
    ctor_obj(fn);
  later(fn);
}

static void instantiate_class(CxxClass *c, bool is_extern, Token *tok) {
  if (is_extern && c->is_extern_inst)
    return;
  if (!complete_class(c, tok))
    error_tok(tok, "'%s' is not defined", cxx_type_str(c->ty));
  c->is_extern_inst = is_extern;
  if (!is_extern && c->is_dynamic)
    vtable_of(c);
  for (int i = 0; i < c->nfuncs; i++)
    if (!c->funcs[i]->is_implicit && function_satisfied(c->funcs[i]))
      instantiate_function(c->funcs[i], is_extern);
  for (Decl *d = c->scope->decls; d; d = d->scope_next) {
    if (d->target)
      continue;
    if (d->kind == D_VAR && d->is_static_member) {
      if (is_extern) {
        d->is_extern_inst = !d->is_inline;
      } else {
        d->is_extern_inst = false;
        instantiate_variable(d);
      }
    } else if (d->kind == D_TYPE && d->is_tag && !d->is_injected && is_class(d->ty) && d->ty->cls->in_template &&
               !d->ty->cls->tmpl) {
      if (complete_class(d->ty->cls, tok))
        instantiate_class(d->ty->cls, is_extern, tok);
    }
  }
}

static Token *explicit_instantiation(Token *tok, bool is_extern) {
  Token *start = tok;
  if (is(tok, T_CLASS) || is(tok, T_STRUCT) || is(tok, T_UNION)) {
    Token *t = skip_attributes(tok->next), *after = after_name(t);
    if (is(after, T_SEMI)) {
      AccessDelay delay = delay_access();
      Type *ty = try_type_specifier(&t, t);
      check_delayed_access(delay, NULL);
      if (!ty || !is_class(ty) || !(ty->cls->in_template || ty->cls->tmpl))
        error_tok(start, "expected a specialization of a class template");
      if (ty->cls->in_template)        // it has no effect on an explicit specialization
        instantiate_class(ty->cls, is_extern, start);
      return after->next;
    }
  }
  Spec s;
  Declarator d;
  AccessDelay delay = delay_access(); // an explicit instantiation may name anything
  parse_specifiers(&tok, tok, &s, IN_NAMESPACE);
  parse_declarator(&tok, tok, &d, s.ty, NAMED);
  check_delayed_access(delay, NULL);
  tok = declarator_end(tok, &d);
  Scope *sc = d.qual ? d.qual : cx.scope;
  if (d.ty->kind == TY_FUNC) {
    Decl *set = d.is_ctor ? sc->cls->ctors : d.is_dtor ? find_dtor(sc->cls)->decl : lookup_in(sc, d.name, LK_ALL);
    CxxFunc *fn = NULL;
    for (Decl *e = set; e && !fn && !d.targs; e = e->next)
      if (e->kind == D_FUNC && e->fn->in_template && !e->fn->tmpl && same_params(e->fn->ty, d.ty) &&
          e->fn->ty->is_const == d.ty->is_const)
        fn = e->fn;
    if (!fn)
      fn = specialized_function(set, d.ty, d.targs, d.tok);
    if (!fn)
      error_tok(d.tok, "no function template '%s' fits this instantiation", d.name->s);
    instantiate_function(fn, is_extern);
  } else {
    Decl *v = lookup_in(sc, d.name, LK_ALL);
    if (v && v->kind == D_TEMPLATE && v->tmpl->kind == TM_VAR && d.targs)
      v = variable_of(v->tmpl, d.targs, d.tok);
    if (!v || v->kind != D_VAR)
      error_tok(d.tok, "no variable '%s' to instantiate", d.name->s);
    if (is_extern)
      v->is_extern_inst = true;
    else
      instantiate_variable(v);
  }
  return skip_tok(tok, T_SEMI);
}

// A declaration that starts with `template`. Returns the token after it.
Token *template_declaration(Token *tok, bool is_extern) {
  if (!is(tok->next, T_LT))
    return explicit_instantiation(tok->next, is_extern);
  int explicit_spec = cx.explicit_spec;
  while (is(tok, T_TEMPLATE) && is(tok->next, T_LT) && is(tok->next->next, T_GT)) {
    cx.explicit_spec++;
    tok = tok->next->next->next;
  }
  if (!is(tok, T_TEMPLATE)) {
    tok = replay_declaration(tok);
    cx.explicit_spec = explicit_spec;
    return tok;
  }
  Scope *saved = cx.scope;
  Token *own_head = tok;
  TParams *ps = template_params(&tok, tok->next), *own = ps;
  if (is_concept_definition(tok))
    return concept_definition(tok, ps);
  if (opt_cxx_version >= 202002 && !is(tok, T_TEMPLATE)) {
    cx.scope = ps->scope;
    Token *full = abbreviated_template(tok, own_head);
    cx.scope = saved;
    if (full)
      ps = own = template_params(&tok, full->next);
  }
  Token *start = tok;
  while (is(tok, T_TEMPLATE)) {
    cx.scope = own->scope;
    own = template_params(&tok, tok->next);
  }
  cx.scope = own->scope;
  if (is(tok, T_USING)) {
    cx.scope = saved;
    tok = alias_template(tok, ps);
    cx.explicit_spec = explicit_spec;
    return tok;
  }
  DeclName n = {0};
  Token *t = tok;
  if (is(t, T_FRIEND)) {
    n.is_friend = true;
    t = t->next;
  }
  bool is_class = false;
  if (is(t, T_CLASS) || is(t, T_STRUCT) || is(t, T_UNION)) {
    Token *key = t;
    t = skip_attributes(t->next);
    while (is(t, T_ALIGNAS))
      t = skip_attributes(skip_balanced(t->next));
    n.start = t;
    n.name = walk_name(t, &n.after);
    Token *after = n.after;
    if (after->kind == TK_IDENT && equal(after, "final"))
      after = after->next;
    if (n.name->kind == TK_IDENT && (is(after, T_SEMI) || is(after, T_COLON) || is(after, T_LBRACE))) {
      is_class = true;
      t = key;
    }
  }
  if (!is_class)
    find_name(tok, &n);
  cx.scope = saved;
  tok = is_class ? class_template(t, ps, &n, start)
        : n.is_func ? function_template(tok, ps, &n, start) : variable_template(tok, ps, &n, start);
  cx.explicit_spec = explicit_spec;
  return tok;
}
