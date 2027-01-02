// cxx_conv.c - types, implicit conversion sequences, overload resolution and
// the conversions themselves.
#include "cxx.h"

//
// Types
//

Type *elem_type(Type *ty) {
  while (ty->kind == TY_ARRAY)
    ty = ty->base;
  return ty;
}

bool is_const_type(Type *ty) {
  return elem_type(ty)->is_const;
}

static Type *root_type(Type *ty) {
  while (ty->origin)
    ty = ty->origin;
  return ty;
}

Type *cv_type(Type *ty, bool c, bool v) {
  c &= !ty->is_const;
  v &= !ty->is_volatile;
  if ((!c && !v) || ty->kind == TY_FUNC || is_ref(ty))
    return ty;
  if (is_class(ty)) {
    int q = (ty->is_const || c) + 2 * (ty->is_volatile || v);
    if (!ty->cls->cv[q])
      ty->cls->cv[q] = with_quals(ty->cls->ty, q & 1, q & 2, false);
    return ty->cls->cv[q];
  }
  if (ty->kind == TY_ARRAY) {
    Type *e = cv_type(ty->base, c, v);
    if (e == ty->base)
      return ty;
    Type *t = copy_type(ty);
    t->base = e;
    return t;
  }
  return with_quals(ty, c, v, false);
}

Type *uncv(Type *ty) {
  if (is_class(ty))
    return ty->cls->ty;
  if (ty->kind == TY_FUNC)
    return ty;
  return unqualified(ty);
}

Type *ref_to(Type *ty, int ref) {
  if (is_ref(ty)) {
    if (ty->ref <= ref)
      return ty;
    ty = ty->base;
  }
  Type *t = pointer_to(ty);
  t->ref = ref;
  return t;
}

// A pointer to data member is its offset, or -1. One to a member function is
// a pointer (or, for a virtual function, a place in the vtable) and what to
// add to `this`.
Type *member_ptr_type(Type *ty, Type *cls) {
  Type *t;
  if (ty->kind == TY_FUNC) {
    static Type *pair;
    if (!pair) {
      pair = struct_type();
      Member *m = xcalloc(2, sizeof(Member));
      m[0].ty = ty_intptr;
      m[1].ty = ty_intptr;
      m[0].next = &m[1];
      m[1].idx = 1;
      m[1].offset = ty_intptr->size;
      m[0].align = m[1].align = ty_intptr->align;
      pair->members = m;
      pair->size = 2 * ty_intptr->size;
      pair->align = ty_intptr->align;
    }
    t = copy_type(pair);
    t->origin = NULL;
  } else {
    t = copy_type(ty_intptr);
    t->origin = NULL;
  }
  t->base = ty;
  t->mclass = uncv(cls);
  return t;
}

Type *member_ptr_to(Type *ty, CxxClass *c) {
  return member_ptr_type(ty, c->ty);
}

static bool same(Type *a, Type *b, bool cv);

static bool same_dep_of(Type *a, Type *b) {
  return a->dep == b->dep || (a->dep && b->dep && same_dep(a->dep, b->dep));
}

// Whether two function types are the same but for `noexcept`.
static bool same_function(Type *a, Type *b) {
  return same(a->return_ty, b->return_ty, true) && same_params(a, b) && a->is_const == b->is_const &&
         a->is_volatile == b->is_volatile && a->ref == b->ref && same_dep_of(a, b);
}

// Whether a function of type `from` can be used as one of type `to`, without
// its noexcept.
static bool drops_noexcept(Type *from, Type *to) {
  return from->kind == TY_FUNC && to->kind == TY_FUNC && !to->is_noexcept && same_function(from, to);
}

static bool same(Type *a, Type *b, bool cv) {
  if (a == b)
    return true;
  if (a->kind != b->kind)
    return false;
  if (cv && a->kind != TY_FUNC && a->kind != TY_ARRAY && (a->is_const != b->is_const || a->is_volatile != b->is_volatile))
    return false;
  if (a->mclass || b->mclass)
    return a->mclass && b->mclass && same(a->mclass, b->mclass, false) && same(a->base, b->base, true);
  switch (a->kind) {
  case TY_STRUCT:
  case TY_UNION:
    return a->cls || b->cls ? a->cls == b->cls : root_type(a) == root_type(b);
  case TY_ENUM:
    return a->decl == b->decl;
  case TY_PTR:
    return a->is_nullptr == b->is_nullptr && a->ref == b->ref && same(a->base, b->base, true);
  case TY_ARRAY:
    return a->array_len == b->array_len && same_dep_of(a, b) && same(a->base, b->base, cv);
  case TY_DEPENDENT:
    return same_dep(a->dep, b->dep);
  case TY_FUNC:
    return same_function(a, b) && (a->is_noexcept == b->is_noexcept || opt_cxx_version < 201703);
  case TY_CHAR:
    return root_type(a) == root_type(b);
  case TY_COMPLEX:
    return same(a->base, b->base, false);
  case TY_VECTOR:
    return a->array_len == b->array_len && same(a->base, b->base, false) &&
           (tx(a)->vec_name && tx(b)->vec_name ? !strcmp(tx(a)->vec_name, tx(b)->vec_name) : tx(a)->vec_name == tx(b)->vec_name);
  case TY_BITINT:
    return a->bit_width == b->bit_width && a->is_unsigned == b->is_unsigned;
  case TY_VOID:
    return root_type(a) == root_type(b) && placeholder_template(a) == placeholder_template(b);
  default:
    return a->is_unsigned == b->is_unsigned && a->chr == b->chr;
  }
}

bool same_type(Type *a, Type *b) {
  return same(a, b, true);
}

bool same_type_nocv(Type *a, Type *b) {
  return same(a, b, false);
}

bool same_params(Type *a, Type *b) {
  if (a->is_variadic != b->is_variadic)
    return false;
  Type *p = a->params, *q = b->params;
  for (; p && q; p = p->next, q = q->next)
    if (p->is_pack != q->is_pack || !same(p, q, true))
      return false;
  return !p && !q;
}

static char *qualified(Scope *sc, char *s);

static char *class_name(CxxClass *c) {
  char *s = c->name ? c->name->s : c->lambda ? "<lambda>" : c->is_union ? "<unnamed union>" : "<unnamed class>";
  if (c->tmpl)
    s = format("%s<%s>", s, args_str(c->targs));
  return qualified(c->decl->scope, s);
}

// s with the names of the scopes around it.
static char *qualified(Scope *sc, char *s) {
  for (; sc && (sc->kind == SC_NAMESPACE || sc->kind == SC_CLASS || sc->kind == SC_TEMPLATE); sc = sc->parent) {
    if (sc->kind == SC_CLASS)
      return format("%s::%s", class_name(sc->cls), s);
    if (sc->name && !sc->is_inline)
      s = format("%s::%s", sc->name->s, s);
  }
  return s;
}

static char *dep_str(Dep *d) {
  if (d->kind == DEP_ID)
    return format("%s<%s>", d->tmpl->name->s, args_str(d->args));
  if (d->kind == DEP_EXPANSION)
    return format("%s...", cxx_type_str(d->base));
  if (!d->tok)
    return "<parameter>";
  if (d->kind == DEP_PARAM)
    return format("%.*s", d->tok->len, d->tok->loc);
  char *s = "";
  for (Token *t = d->tok; t != d->end; t = t->next)
    s = format("%s%s%.*s", s, t->has_space && *s ? " " : "", t->len, t->loc);
  return s;
}

static bool is_gnu_style;      // "char*" rather than "char *"

// The type's spelling around the declarator `in`.
static char *type_around(Type *ty, char *in) {
  char *cv = ty->is_const ? ty->is_volatile ? "const volatile" : "const" : ty->is_volatile ? "volatile" : "";
  if (ty->mclass || (ty->kind == TY_PTR && !ty->is_nullptr)) {
    char *op = ty->mclass ? format("%s::*", cxx_type_str(ty->mclass)) : ty->ref == 1 ? "&" : ty->ref == 2 ? "&&" : "*";
    bool paren = ty->base->kind == TY_ARRAY || ty->base->kind == TY_FUNC;
    char *s = format("%s%s%s%s", op, cv, *cv && *in ? " " : "", in);
    return type_around(ty->base, paren ? format("(%s)", s) : s);
  }
  if (ty->kind == TY_ARRAY)
    return type_around(ty->base, ty->array_len < 0 ? format("%s[]", in) : format("%s[%d]", in, ty->array_len));
  if (ty->kind == TY_FUNC) {
    char *s = format("%s(", in);
    for (Type *p = ty->params; p; p = p->next)
      s = format("%s%s%s", s, p == ty->params ? "" : ", ", cxx_type_str(p));
    s = format("%s%s)%s%s%s", s, ty->is_variadic ? ty->params ? ", ..." : "..." : "", *cv ? " " : "", cv,
               ty->ref == 1 ? " &" : ty->ref == 2 ? " &&" : "");
    return type_around(ty->return_ty, s);
  }
  char *name;
  if (is_class(ty)) {
    name = class_name(ty->cls);
  } else if (ty->kind == TY_ENUM) {
    Decl *d = ty->decl;
    name = d->name ? d->name->s : "<unnamed enum>";
    name = qualified(d->scope, name);
  } else if (ty->kind == TY_DEPENDENT) {
    name = dep_str(ty->dep);
  } else if (ty->is_nullptr) {
    name = "std::nullptr_t";
  } else if (ty->chr) {
    name = ty->chr == 1 ? "wchar_t" : ty->chr == 2 ? "char8_t" : ty->chr == 3 ? "char16_t" : "char32_t";
  } else if (root_type(ty) == ty_auto) {
    name = ty->dep ? ty->dep->tmpl->name->s : "auto";
  } else if (ty->kind == TY_BOOL) {
    name = "bool";
  } else {
    name = type_str(uncv(ty));
  }
  bool space = *in && *in != '*' && *in != '&' && *in != '[';
  return format("%s%s%s%s%s", cv, *cv ? " " : "", name, space || (!is_gnu_style && (*in == '*' || *in == '&')) ? " " : "", in);
}

char *cxx_type_str(Type *ty) {
  return type_around(ty, "");
}

char *func_str(CxxFunc *fn) {
  char *s = fn->name->len || !fn->cls ? fn->name->s : fn->cls->lambda ? "<lambda>" : "<unnamed class>";
  if (fn->is_conversion)
    s = format("operator %s", cxx_type_str(fn->ty->return_ty));
  if (fn->is_dtor)
    s = format("~%s", s);
  if (fn->tmpl && fn->targs)
    s = format("%s<%s>", s, args_str(fn->targs));
  s = qualified(fn->scope, s);
  if (fn->is_pattern)
    return s;
  s = format("%s(", s);
  for (Type *p = fn->ty->params; p; p = p->next)
    s = format("%s%s%s", s, p == fn->ty->params ? "" : ", ", cxx_type_str(p));
  return format("%s%s)%s", s, fn->ty->is_variadic ? fn->ty->params ? ", ..." : "..." : "",
                fn->ty->is_const ? " const" : "");
}

// The enumerator of ty with the value val, or the value cast to ty.
char *enumerator_str(Type *ty, int64_t val) {
  Decl *d = ty->decl;
  for (Decl *e = d && dx(d)->ns ? dx(d)->ns->decls : NULL; e; e = e->scope_next)
    if (e->kind == D_ENUMERATOR && e->val == val)
      return ty->is_scoped ? format("%s::%s", cxx_type_str(uncv(ty)), e->name->s) : qualified(d->scope, e->name->s);
  return format("(%s)%lld", cxx_type_str(uncv(ty)), (long long)val);
}

// "T = int; N = 3": the template arguments of ps.
static char *with_args(char *s, TParams *ps, TArgs *args) {
  for (int i = 0; i < ps->n && i < args->n; i++)
    if (ps->p[i].name)
      s = format("%s%s%s%s%s = %s", s, *s ? "; " : "",
                 args->args[i].is_value && args->args[i].ty ? cxx_type_str(uncv(args->args[i].ty)) : "",
                 args->args[i].is_value ? " " : "", ps->p[i].name->s,
                 args->args[i].pack ? format("{%s}", args_str(args->args[i].pack)) : arg_str(&args->args[i]));
  return s;
}

// The value of __PRETTY_FUNCTION__. Programs take the names of types and
// enumerators from it, in the form that GCC gives it.
char *pretty_function(CxxFunc *fn) {
  CxxFunc plain = *fn;
  plain.targs = NULL;
  is_gnu_style = true;
  char *s = func_str(&plain), *with = "";
  if (!fn->is_ctor && !fn->is_dtor && !fn->is_conversion)
    s = format("%s %s", cxx_type_str(fn->ty->return_ty), s);
  s = format("%s%s%s", fn->is_constexpr ? "constexpr " : "", fn->cls && fn->is_static ? "static " : "", s);
  if (fn->tmpl && fn->targs && fn->tmpl->params)
    with = with_args(with, fn->tmpl->params, fn->targs);
  for (CxxClass *c = fn->cls; c; c = c->outer)
    if (c->tmpl && c->targs && c->tmpl->params)
      with = with_args(with, c->tmpl->params, c->targs);
  is_gnu_style = false;
  return *with ? format("%s [with %s]", s, with) : s;
}

//
// Implicit conversion sequences
//

static bool is_ptr(Type *ty) {
  return ty->kind == TY_PTR && !ty->ref && !ty->is_nullptr;
}

static bool is_scoped_enum(Type *ty) {
  return ty->kind == TY_ENUM && ty->is_scoped;
}

// Integral promotion.
Type *promote(Type *ty) {
  if (ty->kind == TY_ENUM && tx(ty)->enum_base) {
    if (ty->is_scoped)
      return ty;
    if (ty->is_small)
      return ty->size <= 4 ? ty_int : target.long_size == 8 ? ty_long : ty_llong;
    ty = tx(ty)->enum_base;
  }
  if (ty->chr)
    return ty->size == 4 && ty->is_unsigned ? ty_uint : ty_int;
  return uncv(promoted_type(ty));
}

bool is_null_constant(Node *e) {
  if (e->ty->is_nullptr)
    return true;
  return e->kind == ND_NUM && e->val == 0 && is_integer(e->ty) && !e->ty->mclass && e->ty->kind != TY_ENUM && e->ty->kind != TY_BOOL &&
         cat_of(e) == CAT_PRVALUE && !nx(e)->wide;
}

// Whether a pointer to `from` converts to a pointer to `to` by adding
// qualifiers (at every level, with const above).
static bool qual_convertible(Type *from, Type *to) {
  bool all_const = true;
  for (int level = 0;; level++) {
    if ((from->is_const && !to->is_const && from->kind != TY_FUNC) ||
        (from->is_volatile && !to->is_volatile && from->kind != TY_FUNC))
      return false;
    bool differs = from->is_const != to->is_const || from->is_volatile != to->is_volatile;
    if (differs && level && !all_const)
      return false;
    all_const &= to->is_const;
    if (from->kind == TY_ARRAY && to->kind == TY_ARRAY && (from->array_len == to->array_len || to->array_len < 0)) {
      from = from->base;
      to = to->base;
      level--;
      all_const = true;
      continue;
    }
    bool ptrs = is_ptr(from) && is_ptr(to);
    if (!ptrs && !(from->mclass && to->mclass && from->mclass->cls == to->mclass->cls && from->kind == to->kind))
      return same(from, to, false) || (!level && drops_noexcept(from, to));
    from = from->base;
    to = to->base;
  }
}

bool cv_covers(Type *to, Type *from) {
  to = elem_type(to);
  from = elem_type(from);
  return (to->is_const || !from->is_const) && (to->is_volatile || !from->is_volatile);
}

static int class_depth(CxxClass *c, CxxClass *base) {
  if (c == base)
    return 0;
  int best = 0;
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (derived_from(b, base)) {
      int d = 1 + class_depth(b, base);
      if (!best || d < best)
        best = d;
    }
  }
  return best;
}

static bool is_derived(Type *from, Type *to) {
  return is_class(from) && is_class(to) && from->cls != to->cls && derived_from(from->cls, to->cls);
}

// A string literal still converts to `char *`, with a warning.
static bool is_literal_to_char_ptr(Node *e, Type *to) {
  return e && e->kind == ND_VAR && e->var && e->var->tok && e->var->tok->kind == TK_STR && e->ty->kind == TY_ARRAY &&
         is_ptr(to) && !to->base->is_const && same(e->ty->base, to->base, false);
}

// The standard conversion from the value e of type `from` (decayed) to the
// scalar type `to`.
static Ics standard(Node *e, Type *from, Type *to) {
  Ics r = {.kind = ICS_STD, .rank = RANK_EXACT, .from = from, .to = to};
  Ics bad = {0};
  if (same(from, to, false))
    return r;
  if (to->kind == TY_FUNC || to->kind == TY_ARRAY || to->kind == TY_VOID)
    return bad;
  if (is_vector(from) || is_vector(to)) {
    r.rank = RANK_CONVERSION;
    return is_vector(from) && is_vector(to) && vector_convertible(to, from) ? r : bad;
  }
  bool arith_from = is_numeric(from) && !is_scoped_enum(from) && !from->mclass;
  if (to->kind == TY_BOOL) {
    if (arith_from || is_ptr(from) || from->mclass) {
      r.rank = RANK_CONVERSION;
      r.bool_conv = !arith_from;
      return r;
    }
    return bad;
  }
  if (is_numeric(to) && to->kind != TY_ENUM && !to->mclass) {
    if (!arith_from)
      return bad;
    if (is_complex(from) && !is_complex(to))
      return bad;
    r.rank = RANK_CONVERSION;
    if ((from->kind == TY_FLOAT && to->kind == TY_DOUBLE) ||
        (from->kind == TY_HALF && tx(from)->half == HALF_FP16 && to->kind == TY_FLOAT))
      r.rank = RANK_PROMOTION;
    else if (is_integer(from) && is_integer(to)) {
      Node *m = e && e->kind == ND_MEMBER && e->member->is_bitfield ? e : NULL;
      if (same(promote(m ? value_type(m) : from), to, false) && !same(from, to, false) && from->size <= to->size)
        r.rank = RANK_PROMOTION;
      else if (from->kind == TY_ENUM && tx(from)->is_enum_fixed && same(tx(from)->enum_base, to, false))
        r.rank = RANK_PROMOTION;
    }
    return r;
  }
  if (e && is_null_constant(e) && (is_ptr(to) || to->mclass || to->is_nullptr)) {
    r.rank = RANK_CONVERSION;
    r.to_void = to->kind == TY_PTR && to->base->kind == TY_VOID;
    return r;
  }
  if (from->mclass && to->mclass && from->kind == to->kind) {
    CxxClass *b = from->mclass->cls, *d = to->mclass->cls;
    if (!qual_convertible(from->base, to->base))
      return bad;
    if (b == d)
      return r;
    if (!derived_from(d, b))
      return bad;
    r.rank = RANK_CONVERSION;
    r.depth = class_depth(d, b);
    return r;
  }
  if (is_ptr(from) && is_ptr(to)) {
    if (qual_convertible(from->base, to->base))
      return r;
    if (is_literal_to_char_ptr(e, to))
      return (Ics){.kind = ICS_ELLIPSIS};
    if (!cv_covers(to->base, from->base))
      return bad;
    if (to->base->kind == TY_VOID && from->base->kind != TY_FUNC) {
      r.rank = RANK_CONVERSION;
      r.to_void = true;
      return r;
    }
    if (is_derived(from->base, to->base)) {
      r.rank = RANK_CONVERSION;
      r.depth = class_depth(from->base->cls, to->base->cls);
      return r;
    }
  }
  return bad;
}

// The function in the set that has the type wanted by `ty` (a function type, a
// pointer or reference to one, or a pointer to member function).
CxxFunc *resolve_address(Node *set, Type *ty, bool *ambiguous) {
  *ambiguous = false;
  Type *f = nonref(ty);
  bool member = f->mclass != NULL;
  if (f->kind == TY_PTR || f->mclass)
    f = f->base;
  if (f->kind != TY_FUNC)
    return NULL;
  CxxFunc *found = NULL;
  for (Decl *d = set->cxx->set; d; d = d->next) {
    CxxFunc *fn = d->fn;
    if (fn->is_pattern) {
      if (found && !found->tmpl)
        continue;
      if ((fn->cls && !fn->is_static) != member || !(fn = deduce_address(d, f, set->tok)) || fn == found)
        continue;
      int c = found ? compare_templates(fn->tmpl, found->tmpl, -1) : -1;
      if (c > 0)
        continue;
      *ambiguous = c == 0;
      found = fn;
      continue;
    }
    if ((fn->cls && !fn->is_static) != member || !same_params(fn->ty, f))
      continue;
    if (fn->is_auto)
      need_type(fn, set->tok);
    need_noexcept(fn);
    if (!same(fn->ty, f, true) && !drops_noexcept(fn->ty, f))
      continue;
    *ambiguous = found && found != fn && !found->tmpl;
    found = fn;
  }
  return found;
}

// The only function of the set, or NULL.
CxxFunc *single_function(Node *set) {
  Decl *d = set->cxx->set;
  if (d && d->fn->is_pattern) {
    CxxFunc *found = NULL;
    for (; d; d = d->next) {
      CxxFunc *f = d->targs ? explicit_function_of(d, set->tok) : NULL;
      if (f && found && f != found)
        return NULL;
      found = f ? f : found;
    }
    return found;
  }
  return d && !d->next ? d->fn : NULL;
}

static Type *value_of(Node *e) {
  Type *ty = e->ty;
  if (ty->kind == TY_ARRAY)
    return pointer_to(ty->base);
  if (ty->kind == TY_FUNC)
    return pointer_to(ty);
  return ty;
}

typedef struct {
  CxxFunc *fn;
  Ics *ics;       // [0] is the object's for a member function
  Ics *room;      // what was allocated for them
  signed char rewrite;  // 1: another operator stands for the one written, 2: with exchanged operands
} Cand;

typedef struct {
  Cand *c;
  int n, cap;
  int nargs;      // with the object
  int npassed;    // without it
  bool no_explicit;
  Token *tok;
} Cands;

static void free_candidates(Cands *cs) {
  for (int i = 0; i < cs->n; i++)
    free(cs->c[i].room);
  free(cs->c);
}

static bool viable(CxxFunc *fn, int n) {
  if (fn_attr(fn)->enable_if_fails)
    return false;
  if (fn->requires_tok && !function_satisfied(fn))
    return false;
  if (n > fn->nparams)
    return fn->ty->is_variadic;
  if (n != fn->nparams && !fn->params[n].def)
    return false;
  // A constructor template does not make a constructor that takes its class by value.
  return !(fn->tmpl && fn->is_ctor && n == 1 && is_class(fn->params[0].ty) && fn->params[0].ty->cls == fn->cls);
}

static Ics object_ics(CxxFunc *fn, Node *obj, CxxClass *via) {
  Ics r = {.kind = ICS_STD, .rank = RANK_EXACT};
  if (!fn->cls || fn->is_static || fn->is_ctor || !obj || fn->is_pattern)
    return r;
  Type *from = obj->ty;
  // A function that a using-declaration brought in counts as a member of the
  // class it is declared in.
  CxxClass *cls = via == from->cls ? via : fn->cls;
  Type *ty = cv_type(cls->ty, fn->ty->is_const, fn->ty->is_volatile);
  Ics bad = {0};
  if (!cv_covers(ty, from))
    return bad;
  if (fn->ty->ref == 1 && cat_of(obj) != CAT_LVALUE && !(ty->is_const && !ty->is_volatile))
    return bad;
  if (fn->ty->ref == 2 && cat_of(obj) == CAT_LVALUE)
    return bad;
  r.from = from;
  r.to = ref_to(ty, fn->ty->ref == 2 ? 2 : 1);
  r.ref_bind = true;
  r.binds_rvalue = fn->ty->ref == 2;
  r.no_rvalue_pref = fn->ty->ref == 0;
  r.ref_cv = ty->is_const + 2 * ty->is_volatile;
  if (from->cls != cls) {
    r.rank = RANK_CONVERSION;
    r.depth = class_depth(from->cls, cls);
  }
  return r;
}

// Adds fn to the candidates if the arguments convert to its parameters.
static void add_candidate(Cands *cs, Decl *d, Node *obj, CxxClass *via, Node **args, int n, bool no_user) {
  CxxFunc *fn = d->fn;
  cs->npassed = n;
  if (fn->is_pattern) {
    fn = deduce_call(d, args, n, cs->tok);
    if (!fn)
      return;
  }
  if ((cs->no_explicit && fn->is_explicit) || !viable(fn, n))
    return;
  Ics small[8];
  Ics *ics = n + 1 <= 8 ? small : xcalloc(n + 1, sizeof(Ics));
  ics[0] = object_ics(fn, obj, via);
  if (ics[0].kind == ICS_BAD)
    return;
  for (int i = 0; i < n; i++) {
    if (i >= fn->nparams) {
      ics[i + 1] = (Ics){.kind = ICS_ELLIPSIS};
      continue;
    }
    ics[i + 1] = implicit_conversion(args[i], fn->params[i].ty, no_user);
    if (ics[i + 1].kind == ICS_BAD)
      return;
  }
  if (cs->n == cs->cap) {
    cs->cap = cs->cap ? cs->cap * 2 : 8;
    cs->c = realloc(cs->c, cs->cap * sizeof(Cand));
  }
  Ics *keep = xcalloc(n + 1, sizeof(Ics));
  memcpy(keep, ics, (n + 1) * sizeof(Ics));
  cs->c[cs->n++] = (Cand){.fn = fn, .ics = keep, .room = keep};
  cs->nargs = n + 1;
}

// Which of two pointer or reference targets is closer, for conversions along
// the class hierarchy.
static int compare_hierarchy(Ics *a, Ics *b) {
  if (a->to_void != b->to_void)
    return a->to_void ? 1 : -1;
  if (a->depth != b->depth && a->depth && b->depth) {
    // B->A is better than C->A, and C->B better than C->A.
    Type *ta = a->to ? nonref(a->to) : NULL, *tb = b->to ? nonref(b->to) : NULL;
    Type *ca = ta && ta->kind == TY_PTR ? ta->base : ta && ta->mclass ? ta->mclass : ta;
    Type *cb = tb && tb->kind == TY_PTR ? tb->base : tb && tb->mclass ? tb->mclass : tb;
    if (ca && cb && is_class(ca) && is_class(cb) &&
        (derived_from(ca->cls, cb->cls) || derived_from(cb->cls, ca->cls)))
      return a->depth < b->depth ? -1 : 1;
  }
  return 0;
}

// -1 if the more qualified type is b's, 1 if it is a's, 0 if neither or both.
static int compare_quals(Type *a, Type *b) {
  if (!same(uncv(a), uncv(b), false) && !(is_ptr(a) && is_ptr(b)) && !(a->mclass && b->mclass))
    return 0;
  a = a->base;
  b = b->base;
  if (qual_convertible(a, b))
    return qual_convertible(b, a) ? 0 : -1;
  return qual_convertible(b, a) ? 1 : 0;
}

static int compare_std(Ics *a, Ics *b) {
  if (a->rank != b->rank)
    return a->rank < b->rank ? -1 : 1;
  if (a->bool_conv != b->bool_conv)
    return a->bool_conv ? 1 : -1;
  int r = compare_hierarchy(a, b);
  if (r)
    return r;
  if (a->ref_bind && b->ref_bind && !a->no_rvalue_pref && !b->no_rvalue_pref && a->binds_rvalue != b->binds_rvalue)
    return a->binds_rvalue ? -1 : 1;
  if (a->to && b->to) {
    if (a->ref_bind && b->ref_bind) {
      Type *ta = a->to->base, *tb = b->to->base;
      if (same(ta, tb, false) && !same(ta, tb, true)) {
        bool ab = cv_covers(tb, ta), ba = cv_covers(ta, tb);
        return ab == ba ? 0 : ab ? -1 : 1;
      }
    }
    Type *ta = uncv(nonref(a->to)), *tb = uncv(nonref(b->to));
    if ((is_ptr(ta) && is_ptr(tb)) || (ta->mclass && tb->mclass))
      return compare_quals(ta, tb);
  }
  return 0;
}

// Negative if a is the better conversion, positive if b is, else 0.
int compare_ics(Ics *a, Ics *b) {
  if (a->kind != b->kind)
    return a->kind < b->kind ? -1 : 1;
  if (a->kind == ICS_ELLIPSIS)
    return 0;
  if (a->list && b->list && a->list != b->list)
    return a->list < b->list ? -1 : 1;
  if (a->kind == ICS_USER) {
    if (a->ambiguous || b->ambiguous || a->conv != b->conv)
      return 0;
    // Without a function a braced list initializes an aggregate or an array.
    if (!a->conv && !(a->to && b->to && same(uncv(nonref(a->to)), uncv(nonref(b->to)), false)))
      return 0;
  }
  return compare_std(a, b);
}

static bool hidden_by(CxxFunc *fn, Decl *set) {
  // A member that a using-declaration names is hidden by the class's own one
  // with the same parameters.
  for (Decl *d = set; d; d = d->next)
    if (!d->target && d->fn != fn && !d->fn->is_pattern && !fn->is_pattern && same_params(d->fn->ty, fn->ty) && d->fn->ty->is_const == fn->ty->is_const &&
        d->fn->ty->ref == fn->ty->ref)
      return true;
  return false;
}

// Between functions with equal conversions: a class's own constructor goes
// before an inherited one.
// Then a function that is no specialization of a template, then the more
// specialized template.
static bool preferred(CxxFunc *a, CxxFunc *b, int nargs) {
  if (a->is_ctor && b->is_ctor && !a->inherited_from != !b->inherited_from)
    return !a->inherited_from;
  if (fn_attr(a)->enable_if != fn_attr(b)->enable_if && !a->tmpl == !b->tmpl)
    return fn_attr(a)->enable_if > fn_attr(b)->enable_if;
  if (!a->tmpl || !b->tmpl)
    return !a->tmpl && (b->tmpl || compare_function_constraints(a, b) < 0);
  int c = a->tmpl != b->tmpl ? compare_templates(a->tmpl, b->tmpl, nargs) : 0;
  if (!c && a->tmpl != b->tmpl)
    c = compare_constraints(a->tmpl, b->tmpl);
  if (c || !a->tmpl->is_guide)
    return c < 0;
  if (a->is_guide != b->is_guide)
    return a->is_guide;
  return a->tmpl->nclass_params == a->tmpl->params->n && b->tmpl->nclass_params < b->tmpl->params->n;
}

// Between equal ones the operator that was written goes first, then one with the
// operands in their order.
static bool less_rewritten(Cand *a, Cand *b, int nargs) {
  return a->rewrite < b->rewrite && !preferred(b->fn, a->fn, nargs);
}

static Cand *best_candidate(Cands *cs, bool *ambiguous) {
  *ambiguous = false;
  if (!cs->n)
    return NULL;
  int best = 0;
  for (int k = 1; k < cs->n; k++) {
    bool better = false, worse = false;
    for (int i = 0; i < cs->nargs; i++) {
      int c = compare_ics(&cs->c[k].ics[i], &cs->c[best].ics[i]);
      better |= c < 0;
      worse |= c > 0;
    }
    if (better ? !worse : !worse && (preferred(cs->c[k].fn, cs->c[best].fn, cs->npassed) || less_rewritten(&cs->c[k], &cs->c[best], cs->npassed)))
      best = k;
  }
  for (int k = 0; k < cs->n; k++) {
    if (k == best || cs->c[k].fn == cs->c[best].fn)
      continue;
    bool better = false, worse = false;
    for (int i = 0; i < cs->nargs; i++) {
      int c = compare_ics(&cs->c[best].ics[i], &cs->c[k].ics[i]);
      better |= c < 0;
      worse |= c > 0;
    }
    if (worse || (!better && !preferred(cs->c[best].fn, cs->c[k].fn, cs->npassed) && !less_rewritten(&cs->c[best], &cs->c[k], cs->npassed)))
      *ambiguous = true;
  }
  return &cs->c[best];
}

static char *arg_types(Node **args, int n) {
  char *s = "";
  for (int i = 0; i < n; i++) {
    char *t = args[i]->kind == ND_CXX_LIST ? "{...}" : args[i]->kind == ND_CXX_SET ? "<function>" : cxx_type_str(args[i]->ty);
    s = format("%s%s%s", s, i ? ", " : "", t);
  }
  return s;
}

static noreturn void report_overload(Decl *set, Cands *cs, bool ambiguous, Node **args, int n, Token *tok) {
  char *name = set->fn->is_ctor ? set->fn->cls->name ? set->fn->cls->name->s : "<unnamed>" : set->fn->name->s;
  if (ambiguous)
    error_tok(tok, "the call of '%s(%s)' is ambiguous: '%s' and '%s'", name, arg_types(args, n), func_str(cs->c[0].fn),
              func_str(cs->c[1].fn));
  if (!set->next)
    error_tok(tok, "'%s' cannot be called with (%s)", func_str(set->fn), arg_types(args, n));
  error_tok(tok, "no function '%s' can be called with (%s)", name, arg_types(args, n));
}

// The best function of the sets for the call, or NULL (with quiet) if there
// is none or no single one.
CxxFunc *overload(Decl *set, Decl *set2, Node *obj, Node **args, int n, bool no_explicit, Token *tok, bool quiet) {
  Cands cs = {.tok = tok, .no_explicit = no_explicit};
  for (int k = 0; k < 2; k++)
    for (Decl *d = k ? set2 : set; d; d = d->next) {
      if (d->target && d->scope->kind == SC_CLASS && hidden_by(d->fn, k ? set2 : set))
        continue;
      add_candidate(&cs, d, obj, d->target && d->scope->kind == SC_CLASS ? d->scope->cls : NULL, args, n, false);
    }
  bool ambiguous;
  Cand *c = best_candidate(&cs, &ambiguous);
  if ((!c || ambiguous) && !quiet)
    report_overload(set ? set : set2, &cs, ambiguous, args, n, tok);
  CxxFunc *fn = ambiguous || !c ? NULL : c->fn;
  free_candidates(&cs);
  return fn;
}

// Adds the operator functions for the operands `all`, of which the first is also
// the object of the member functions.
static void add_operators(Cands *cs, Decl *members, Decl *others, Node **all, int total, int rewrite) {
  int first = cs->n;
  for (Decl *d = members; d; d = d->next)
    if (!(d->target && hidden_by(d->fn, members)) && comparison_exists(d->fn))
      add_candidate(cs, d, all[0], d->target ? d->scope->cls : NULL, all + 1, total - 1, false);
  for (Decl *d = others; d; d = d->next) {
    if (!comparison_exists(d->fn))
      continue;
    int before = cs->n;
    add_candidate(cs, d, NULL, NULL, all, total, false);
    if (cs->n > before)
      cs->c[before].ics++;           // there is no object
  }
  if (!rewrite)
    return;
  int n = first;
  for (int i = first; i < cs->n; i++) {
    Cand c = cs->c[i];
    if (!is_rewrite_target(c.fn)) {
      free(c.room);
      continue;
    }
    c.rewrite = rewrite;
    if (rewrite == 2) {              // in the order of the operands as written
      Ics t = c.ics[0];
      c.ics[0] = c.ics[1];
      c.ics[1] = t;
    }
    cs->c[n++] = c;
  }
  cs->n = n;
}

// Finds the operator function for the operands, and those that may stand for it.
static Cand *find_operator(Cands *cs, Decl *members, Decl *others, Node **all, int total, int op, bool *ambiguous) {
  add_operators(cs, members, others, all, total, 0);
  if (total == 2 && is_rewritable(op)) {
    int other = op == T_EQ || op == T_NE ? T_EQ : T_SPACESHIP;
    Node *swapped[2] = {all[1], all[0]};
    for (int reversed = 0; reversed < 2; reversed++) {
      if (other == op && !reversed)
        continue;
      Node **args = reversed ? swapped : all;
      operator_functions(other, args, 2, &members, &others);
      add_operators(cs, members, others, args, 2, 1 + reversed);
    }
  }
  cs->nargs = total;
  return best_candidate(cs, ambiguous);
}

bool has_operator(int op, Node **args, Token *tok) {
  Decl *members, *others;
  Cands cs = {.tok = tok};
  bool ambiguous;
  operator_functions(op, args, 2, &members, &others);
  bool found = find_operator(&cs, members, others, args, 2, op, &ambiguous) && !ambiguous;
  free_candidates(&cs);
  return found;
}

// Calls the operator function for the operands. NULL if none fits, or the
// built-in operator is better: that needs an operand of class type if the
// function takes a user-defined conversion.
Node *pick_operator(Decl *members, Decl *others, Node **all, int total, int op, Token *tok) {
  Cands cs = {.tok = tok};
  bool any_class = false;
  for (int i = 0; i < total; i++)
    any_class |= all[i]->kind != ND_CXX_SET && all[i]->kind != ND_CXX_LIST && is_class(all[i]->ty);
  bool ambiguous;
  Cand *c = find_operator(&cs, members, others, all, total, op, &ambiguous);
  bool converts = false;
  for (int i = 0; c && i < total; i++)
    converts |= c->ics[i].kind == ICS_USER;
  if (!c || (converts && !any_class)) {
    free_candidates(&cs);
    return NULL;
  }
  CxxFunc *fn = c->fn;
  if (ambiguous)
    report_overload(fn->decl, &cs, true, all, total, tok);
  int rewrite = c->rewrite;
  free_candidates(&cs);
  Node *swapped[3] = {all[1], all[0]};
  if (rewrite == 2)
    all = swapped;
  Node *r;
  if (fn->cls) {
    check_access(fn->decl, NULL, tok);
    r = call_function(fn, materialize(all[0]), all + 1, total - 1, false, tok);
  } else {
    r = call_function(fn, NULL, all, total, true, tok);
  }
  return rewrite ? rewritten(op, r, rewrite == 2, tok) : r;
}

// Calls f for each conversion function of c that is not hidden.
static void each_conversion(CxxClass *c, void (*f)(CxxFunc *, void *), void *arg, CxxFunc **seen, int *nseen) {
  if (c->in_template && !c->is_complete)
    complete_class(c, NULL);
  for (Decl *d = declared_here(c->scope, operator_name(T_CONVERSION)); d; d = d->next) {
    bool hidden = false;
    for (int i = 0; i < *nseen && !hidden && !d->fn->is_pattern; i++)
      hidden = !seen[i]->is_pattern && same(seen[i]->ty->return_ty, d->fn->ty->return_ty, true) &&
               (seen[i]->cls != c || seen[i] == d->fn);
    if (hidden || *nseen == 64)
      continue;
    seen[(*nseen)++] = d->fn;
    f(d->fn, arg);
  }
  for (int i = 0; i < c->nbases; i++)
    each_conversion(c->bases[i].cls, f, arg, seen, nseen);
}

typedef struct {
  Type *ty;
  Decl *found;
} ConvByType;

static void match_conversion(CxxFunc *fn, void *arg) {
  ConvByType *s = arg;
  if (fn->is_pattern && !s->found)
    fn = deduce_conversion(fn, s->ty, fn->tok);
  if (!fn || (s->found && (fn->is_pattern || fn->cls != s->found->fn->cls)) || !same_type(fn->ty->return_ty, s->ty))
    return;
  Decl *d = xcalloc(1, sizeof(Decl));
  copy_decl(d, fn->decl);
  d->next = s->found;
  s->found = d;
}

// The functions that convert c to exactly ty.
Decl *find_conversion(CxxClass *c, Type *ty) {
  ConvByType s = {ty, NULL};
  CxxFunc *seen[64];
  int nseen = 0;
  each_conversion(c, match_conversion, &s, seen, &nseen);
  return s.found;
}

typedef struct {
  Node *e;
  Type *to;
  bool allow_explicit;
  Cands cs;
  Ics second[64];     // of conversion functions: from the result to `to`
} ConvSearch;

static Ics bind_reference(Type *from, int cat, bool is_bitfield, Type *to);
static bool binds_better(Type *to);

static void try_conversion(CxxFunc *fn, void *arg) {
  ConvSearch *s = arg;
  Type *to = s->to;
  if (fn->is_pattern && !(fn = deduce_conversion(fn, to, s->e->tok)))
    return;
  if (fn->is_explicit && !s->allow_explicit)
    return;
  if (fn->is_auto)
    need_type(fn, s->e->tok);
  Type *ret = fn->ty->return_ty;
  if (fn->is_explicit && !same(nonref(ret), nonref(to), false))
    return;
  int cat = ret->ref == 1 && is_ref(ret) ? CAT_LVALUE : is_ref(ret) ? CAT_XVALUE : CAT_PRVALUE;
  Type *from = nonref(ret);
  Ics second = {0};
  if (is_ref(to)) {
    second = bind_reference(from, cat, false, to);
    if (second.kind == ICS_BAD && (to->ref == 2 || (to->base->is_const && !to->base->is_volatile)) && !is_class(to->base) &&
        !is_class(from) && !same(from, to->base, false)) {
      second = standard(NULL, from, uncv(to->base));
      second.ref_bind = true;
      second.binds_rvalue = binds_better(to);
      second.ref_cv = to->base->is_const + 2 * to->base->is_volatile;
      second.to = to;
    }
  } else if (is_class(to)) {
    if (is_class(from) && derived_from(from->cls, to->cls)) {
      second = (Ics){.kind = ICS_STD, .rank = from->cls == to->cls ? RANK_EXACT : RANK_CONVERSION, .from = from, .to = to,
                     .depth = class_depth(from->cls, to->cls)};
    }
  } else if (!is_class(from)) {
    Type *v = from->kind == TY_ARRAY ? pointer_to(from->base) : from->kind == TY_FUNC ? pointer_to(from) : uncv(from);
    second = standard(NULL, v, uncv(to));
  }
  if (second.kind == ICS_BAD)
    return;
  int before = s->cs.n;
  // A conversion function counts as a member of the object's class.
  add_candidate(&s->cs, fn->decl, s->e, s->e->ty->cls, NULL, 0, true);
  if (s->cs.n > before && before < 64)
    s->second[before] = second;
}

// The user-defined conversion of e to `to`: a constructor or a conversion
// function. The second standard conversion goes to *second.
static CxxFunc *user_conversion(Node *e, Type *to, bool allow_explicit, bool *ambiguous, Ics *second) {
  *ambiguous = false;
  ConvSearch s = {.e = e, .to = to, .allow_explicit = allow_explicit, .cs = {.tok = e->tok, .no_explicit = !allow_explicit}};
  Type *target = nonref(to);
  if (cx.conv_depth > 8)
    return NULL;
  cx.conv_depth++;
  if (is_class(target) && !is_ref(to) && is_complete(target, e->tok)) {
    for (Decl *d = target->cls->ctors; d; d = d->next)
      if (s.cs.n < 64) {
        int before = s.cs.n;
        add_candidate(&s.cs, d, NULL, NULL, &e, 1, true);
        if (s.cs.n > before) {
          // Put it where a conversion function has the object's conversion.
          s.cs.c[before].ics[0] = s.cs.c[before].ics[1];
          s.second[before] = (Ics){.kind = ICS_STD, .rank = RANK_EXACT, .from = target, .to = target};
        }
      }
  }
  s.cs.no_explicit = false;            // tried by try_conversion
  if (e->kind != ND_CXX_SET && e->kind != ND_CXX_LIST && is_class(e->ty) && is_complete(e->ty, e->tok)) {
    CxxFunc *seen[64];
    int nseen = 0;
    generic_conversion(e->ty->cls, to, e->tok);
    each_conversion(e->ty->cls, try_conversion, &s, seen, &nseen);
  }
  cx.conv_depth--;
  s.cs.nargs = 1;
  if (!s.cs.n)
    return NULL;
  // Best by the first conversion, then by the second.
  int best = 0;
  for (int pass = 0; pass < 2; pass++)
    for (int k = 0; k < s.cs.n; k++) {
      if (k == best)
        continue;
      int c = compare_ics(&s.cs.c[k].ics[0], &s.cs.c[best].ics[0]);
      if (!c)
        c = compare_ics(&s.second[k], &s.second[best]);
      if (!c && s.cs.c[k].fn->is_ctor != s.cs.c[best].fn->is_ctor)
        c = !!s.cs.c[k].fn->tmpl - !!s.cs.c[best].fn->tmpl;
      else if (!c)
        c = preferred(s.cs.c[k].fn, s.cs.c[best].fn, 1) ? -1 : preferred(s.cs.c[best].fn, s.cs.c[k].fn, 1);
      if (!pass && c < 0)
        best = k;
      else if (pass && c <= 0 && s.cs.c[k].fn != s.cs.c[best].fn)
        *ambiguous = true;
    }
  *second = s.second[best];
  CxxFunc *fn = s.cs.c[best].fn;
  free_candidates(&s.cs);
  return fn;
}

// Binding a reference of type `to` directly to a glvalue or class prvalue.
// Whether a reference is one that a tie is decided for: to an rvalue, but to a
// function the other kind.
static bool binds_better(Type *to) {
  return (to->ref == 2) != (to->base->kind == TY_FUNC);
}

static Ics bind_reference(Type *from, int cat, bool is_bitfield, Type *to) {
  Type *t = to->base;
  Ics r = {.kind = ICS_STD, .rank = RANK_EXACT, .from = from, .to = to, .ref_bind = true,
           .ref_cv = t->is_const + 2 * t->is_volatile};
  Ics bad = {0};
  bool derived = is_derived(from, t);
  bool array_of_unknown = from->kind == TY_ARRAY && t->kind == TY_ARRAY && t->array_len < 0 && same(from->base, t->base, false);
  if (!same(from, t, false) && !derived && !array_of_unknown && !drops_noexcept(from, t))
    return bad;
  if (from->kind == TY_FUNC) {
    r.binds_rvalue = binds_better(to);
    return r;
  }
  if (!cv_covers(t, from))
    return bad;
  if (is_bitfield)
    return bad;
  bool const_ref = elem_type(t)->is_const && !elem_type(t)->is_volatile;
  if (to->ref == 1 ? cat != CAT_LVALUE && !const_ref : cat == CAT_LVALUE)
    return bad;
  if (cat == CAT_PRVALUE && !is_class(from) && from->kind != TY_ARRAY)
    return bad;
  r.binds_rvalue = binds_better(to);
  if (derived) {
    r.rank = RANK_CONVERSION;
    r.depth = class_depth(from->cls, t->cls);
  }
  return r;
}

static Ics list_conversion(Node *list, Type *to, bool no_user);

Ics implicit_conversion(Node *e, Type *to, bool no_user) {
  Ics bad = {0};
  if (e->kind == ND_CXX_LIST)
    return list_conversion(e, to, no_user);
  if (e->kind == ND_CXX_SET) {
    bool ambiguous;
    CxxFunc *fn = resolve_address(e, to, &ambiguous);
    if (fn && !ambiguous)
      return (Ics){.kind = ICS_STD, .rank = RANK_EXACT, .from = to, .to = to, .ref_bind = is_ref(to),
                   .binds_rvalue = is_ref(to) && binds_better(to)};
    if (!(fn = single_function(e)) || (fn->cls && !fn->is_static))
      return bad;
    need_type(fn, e->tok);
    need_noexcept(fn);
    if (is_ref(to)) {                     // a temporary that is made of the function
      Type *t = to->base;
      if ((to->ref == 1 && !(t->is_const && !t->is_volatile)) || t->kind == TY_FUNC || t->kind == TY_ARRAY)
        return bad;
      Ics r = implicit_conversion(e, uncv(t), no_user);
      r.ref_bind = true;
      r.binds_rvalue = binds_better(to);
      r.ref_cv = t->is_const + 2 * t->is_volatile;
      if (r.kind == ICS_STD)
        r.to = to;
      return r;
    }
    if (!is_class(to))
      return standard(NULL, pointer_to(fn->ty), to);
    e = fn_expr(fn, e->tok);
  }
  Type *from = e->ty;
  int cat = cat_of(e);
  if (is_class(from) && !from->cls->is_complete && !from->cls->is_defined && !same(nonref(to), from, false))
    is_complete(from, e->tok);

  if (is_ref(to)) {
    Type *t = to->base;
    bool bitfield = e->kind == ND_MEMBER && e->member->is_bitfield;
    Ics r = bind_reference(from, cat, bitfield, to);
    if (r.kind != ICS_BAD)
      return r;
    bool related = same(from, t, false) || is_derived(from, t);
    bool user_ok = !no_user && !related;
    if (is_class(from) && user_ok) {        // a conversion function whose result the reference binds to
      bool ambiguous;
      Ics second = {0};
      CxxFunc *fn = user_conversion(e, to, false, &ambiguous, &second);
      if (fn) {
        second.kind = ICS_USER;
        second.conv = fn;
        second.ambiguous = ambiguous;
        return second;
      }
    }
    // Otherwise a temporary.
    bool const_ref = t->is_const && !t->is_volatile;
    if ((to->ref == 1 && !const_ref) || t->kind == TY_FUNC || t->kind == TY_ARRAY)
      return bad;
    if (related && (!cv_covers(t, from) || (to->ref == 2 && cat == CAT_LVALUE)))
      return bad;
    r = implicit_conversion(e, uncv(t), no_user);
    if (r.kind == ICS_BAD)
      return r;
    if (to->ref == 2 && r.kind == ICS_USER && r.conv && !r.conv->is_ctor) {
      // What an lvalue came from does not bind to T&& through a copy.
      Type *ret = r.conv->ty->return_ty;
      if (is_ref(ret) && ret->ref == 1 && (same(ret->base, t, false) || is_derived(ret->base, t)))
        return bad;
    }
    r.ref_bind = true;
    r.binds_rvalue = binds_better(to);
    r.ref_cv = t->is_const + 2 * t->is_volatile;
    if (r.kind == ICS_STD)
      r.to = to;
    return r;
  }

  if (is_class(to)) {
    if (is_class(from) && derived_from(from->cls, to->cls))
      return (Ics){.kind = ICS_STD, .rank = from->cls == to->cls ? RANK_EXACT : RANK_CONVERSION, .from = from, .to = to,
                   .depth = class_depth(from->cls, to->cls)};
  } else if (!is_class(from)) {
    return standard(e, uncv(value_of(e)), uncv(to));
  }
  if (no_user)
    return bad;
  bool ambiguous;
  Ics second = {0};
  CxxFunc *fn = user_conversion(e, uncv(to), false, &ambiguous, &second);
  if (!fn)
    return bad;
  second.kind = ICS_USER;
  second.conv = fn;
  second.ambiguous = ambiguous;
  return second;
}

// Whether the elements from el[*k] on initialize an object of type ty, which has
// no braces of its own if it is an aggregate. *k is set to the first that is
// left.
static bool elements_fit(Type *ty, Node **el, int n, int *k) {
  Node *e = el[*k];
  bool is_array = ty->kind == TY_ARRAY;
  if (!is_array && !is_class(ty))
    return converts(e, ty) && ++*k;
  if (e->kind == ND_CXX_LIST || (is_class(ty) && (require_complete(ty, e->tok), !ty->cls->is_aggregate || converts(e, ty))))
    return converts(e, ty) && ++*k;
  if (is_array) {
    if (e->kind != ND_CXX_SET && e->ty->kind == TY_ARRAY && same(uncv(e->ty->base), uncv(ty->base), false))
      return ++*k;                         // a string
    for (int i = 0; i < ty->array_len && *k < n; i++)
      if (!elements_fit(ty->base, el, n, k))
        return false;
    return true;
  }
  CxxClass *c = ty->cls;
  for (int i = 0; i < c->nbases && *k < n; i++)
    if (!elements_fit(c->bases[i].ty, el, n, k))
      return false;
  for (int i = 0; i < c->nfields && *k < n; i++) {
    Field *f = &c->fields[i];
    if (!f->decl && !f->anon)
      continue;
    if (f->anon)
      ++*k;
    else if (!elements_fit(f->member->ty, el, n, k))
      return false;
    if (c->is_union)
      break;
  }
  return true;
}

// Whether the braced list initializes the members of aggregate c.
static bool aggregate_fits(CxxClass *c, Node *list) {
  int n = list->cxx->n, k = 0;
  Name **names = list->cxx->names;
  if (names && !names[0])              // array designators
    return false;
  for (int i = 0; i < c->nbases && k < n && !names; i++, k++)
    if (implicit_conversion(list->cxx->elems[k], c->bases[i].ty, false).kind == ICS_BAD)
      return false;
  for (int i = 0; i < c->nfields && k < n; i++) {
    Field *f = &c->fields[i];
    if (!f->decl && !f->anon)
      continue;
    if (names && !(f->decl ? f->decl->name == names[k] : lookup_class(f->anon, names[k], LK_ALL) != NULL))
      continue;
    Type *ty = f->member->ty;
    if (f->anon)
      k++;
    else if (!elements_fit(ty, list->cxx->elems, names ? k + 1 : n, &k))
      return false;
    if (c->is_union)
      break;
  }
  return k == n;
}

// The X of std::initializer_list<X>, or NULL.
Type *initializer_list_elem(Type *ty) {
  if (!is_class(ty) || !ty->cls->tmpl || !is_initializer_list(ty->cls->tmpl))
    return NULL;
  return ty->cls->targs->args[0].ty;
}

// The constructor of c that takes a braced list as one std::initializer_list,
// or NULL.
CxxFunc *list_ctor(CxxClass *c, Node *list, bool no_explicit, Token *tok, bool quiet) {
  Decl head = {0}, *cur = &head;
  for (Decl *d = c->ctors; d; d = d->next) {
    Type *ty = NULL;
    bool rest = false;
    if (d->fn->is_pattern) {
      Template *t = d->fn->tmpl;
      parse_pattern(t);
      if (t->npparams) {
        ty = nonref(t->pparams[0].ty);
        rest = t->npparams == 1 || t->pparams[1].def || t->pparams[1].is_pack;
        if (ty->kind == TY_DEPENDENT && !(ty->dep->kind == DEP_ID && is_initializer_list(ty->dep->tmpl)))
          ty = NULL;
      }
    } else if (d->fn->nparams) {
      ty = nonref(d->fn->params[0].ty);
      rest = d->fn->nparams == 1 || d->fn->params[1].def;
    }
    if (!ty || !rest || !(ty->kind == TY_DEPENDENT || initializer_list_elem(ty)))
      continue;
    Decl *e = xcalloc(1, sizeof(Decl));
    copy_decl(e, d);
    e->next = NULL;
    cur = cur->next = e;
  }
  return head.next ? overload(head.next, NULL, NULL, &list, 1, no_explicit, tok, quiet) : NULL;
}

static Ics convert_list(Node *list, Type *to, bool no_user) {
  Ics bad = {0};
  int n = list->cxx->n;
  Node **el = list->cxx->elems;
  if (is_ref(to)) {
    Type *t = to->base, *e = t;
    while (e->kind == TY_ARRAY)            // whose elements are const
      e = e->base;
    if (to->ref == 1 && !(e->is_const && !e->is_volatile)) {
      if (n == 1 && el[0]->kind != ND_CXX_LIST)
        return implicit_conversion(el[0], to, no_user);
      return bad;
    }
    Ics r = convert_list(list, uncv(t), no_user);
    r.ref_bind = true;
    r.binds_rvalue = binds_better(to);
    r.to = to;
    return r;
  }
  Ics user = {.kind = ICS_USER, .from = to, .to = to};
  if (list->cxx->names && to->kind != TY_ARRAY && !(is_class(to) && (require_complete(to, list->tok), to->cls->is_aggregate)))
    return bad;
  Type *elem = initializer_list_elem(to);
  if (elem && !(n == 1 && el[0]->kind != ND_CXX_LIST && el[0]->kind != ND_CXX_SET && is_class(el[0]->ty) &&
                initializer_list_elem(el[0]->ty))) {
    Ics worst = {.kind = ICS_STD, .rank = RANK_EXACT, .from = to, .to = to};
    for (int i = 0; i < n; i++) {
      Ics x = implicit_conversion(el[i], elem, no_user);
      if (x.kind == ICS_BAD)
        return bad;
      if (x.kind > worst.kind || (x.kind == worst.kind && x.rank > worst.rank))
        worst = x;
    }
    return worst;
  }
  if (to->kind == TY_ARRAY) {
    for (int i = 0; i < n; i++)
      if (implicit_conversion(el[i], to->base, no_user).kind == ICS_BAD)
        return bad;
    return to->array_len < 0 || n <= to->array_len ? user : bad;
  }
  if (!is_class(to)) {
    if (n == 0)
      return (Ics){.kind = ICS_STD, .rank = RANK_EXACT, .from = to, .to = to};
    if (lists_lanes(to, list)) {
      for (int i = 0; i < n; i++)
        if (n > to->array_len || implicit_conversion(el[i], to->base, no_user).kind == ICS_BAD)
          return bad;
      return (Ics){.kind = ICS_STD, .rank = RANK_CONVERSION, .from = to, .to = to};
    }
    return n == 1 && el[0]->kind != ND_CXX_LIST ? implicit_conversion(el[0], to, no_user) : bad;
  }
  require_complete(to, list->tok);
  CxxClass *c = to->cls;
  if (n == 1 && el[0]->kind != ND_CXX_LIST && el[0]->kind != ND_CXX_SET && is_class(el[0]->ty) &&
      derived_from(el[0]->ty->cls, c))
    return implicit_conversion(el[0], to, no_user);
  if (no_user)
    return bad;
  if (c->is_aggregate)
    return aggregate_fits(c, list) ? user : bad;
  if (n == 0 && constructs_empty(c, list->tok))
    return user;
  user.conv = list_ctor(c, list, false, list->tok, true);
  if (user.conv)
    return user;
  user.conv = overload(c->ctors, NULL, NULL, el, n, false, list->tok, true);
  return user.conv ? user : bad;
}

static Ics list_conversion(Node *list, Type *to, bool no_user) {
  Ics r = convert_list(list, to, no_user);
  r.list = initializer_list_elem(uncv(nonref(to))) ? 1 : 2;
  return r;
}

bool converts(Node *e, Type *ty) {
  Ics r = implicit_conversion(e, ty, false);
  return r.kind != ICS_BAD && !r.ambiguous;
}

//
// Doing the conversions
//

static Node *member_ptr_convert(Node *e, Type *ty, Token *tok) {
  if (is_null_constant(e)) {
    if (ty->kind != TY_STRUCT)
      return num(-1, ty, tok);
    return pmf_value(num(0, ty_intptr, tok), 0, ty, tok);
  }
  CxxClass *b = e->ty->mclass->cls, *d = ty->mclass->cls;
  bool down = !derived_from(d, b);        // static_cast to a pointer to a base's member
  int64_t off = b == d ? 0 : base_offset(down ? b : d, down ? d : b, tok);
  if (down)
    off = -off;
  if (ty->kind == TY_STRUCT) {
    if (!off)
      return retype(e, ty);
    Node *pre = NULL;
    Node *p = save_glvalue(materialize(e), &pre);
    Obj *t = plain_temp(ty, tok);
    Node *v = assign_node(var_node(t, tok), p);
    Node *adj = raw_member(var_node(t, tok), ty->members->next);
    int64_t scale = target.arch == ARCH_ARM64 ? 2 : 1;
    Node *add = assign_node(adj, arith(T_PLUS, load(raw_member(var_node(t, tok), ty->members->next)),
                                       num(off * scale, ty_intptr, tok), tok));
    Node *r = var_node(t, tok);
    r->cat = CAT_PRVALUE;
    return comma(comma(comma(pre, v), add), r);
  }
  e = load(e);
  if (!off)
    return retype(e, ty);
  if (e->kind == ND_NUM)
    return num(e->val == -1 ? -1 : e->val + off, ty, tok);
  Node *pre = NULL;
  Node *v = save_value(e, &pre);
  Node *plain = retype(v, ty_intptr), *again = retype(copy_glvalue(v), ty_intptr);
  Node *r = new_node(ND_COND, tok);
  nxw(r)->cond = arith(T_EQ, plain, num(-1, ty_intptr, tok), tok);
  nxw(r)->then = num(-1, ty_intptr, tok);
  nxw(r)->els = arith(T_PLUS, again, num(off, ty_intptr, tok), tok);
  r->ty = ty;
  return comma(pre, r);
}

// The standard conversion of e to the scalar type ty, which must exist.
Node *std_convert(Node *e, Type *ty, Token *tok) {
  ty = uncv(ty);
  if (e->kind == ND_CXX_SET) {
    bool ambiguous;
    CxxFunc *fn = resolve_address(e, ty, &ambiguous);
    if (!fn)
      fn = single_function(e);
    Decl *d = e->cxx->set;               // a using declaration has an access of its own
    while (d && d->fn != fn && !(fn->tmpl && d->fn->tmpl == fn->tmpl))
      d = d->next;
    check_access(d ? d : fn->decl, e->cxx->naming && e->cxx->naming->kind == SC_CLASS ? e->cxx->naming->cls : NULL, e->tok);
    if (ty->mclass)
      return member_function_ptr(fn, ty, tok);
    Node *object = e->cxx->object;
    e = fn_expr(fn, e->tok);
    if (object && has_effects(object))
      e = comma(object, std_convert(e, ty, tok));
  }
  if (ty->mclass && (is_null_constant(e) || e->ty->mclass))
    return member_ptr_convert(e, ty, tok);
  if (e->ty->mclass && ty->kind == TY_BOOL)
    return member_ptr_truth(e, tok);
  if (is_literal_to_char_ptr(e, ty))
    diag_tok(tok, DG_WARN, "write-strings", "a string literal is converted to '%s'", cxx_type_str(ty));
  e = load(e);
  if (same(e->ty, ty, true))
    return e;
  if (is_ptr(ty)) {
    if (is_integer(e->ty) || e->ty->is_nullptr)
      return has_effects(e) ? comma(e, num(0, ty, tok)) : num(0, ty, tok);
    if (is_ptr(e->ty) && is_derived(e->ty->base, ty->base))
      return cast(upcast_ptr(e, ty->base->cls, tok, false), ty);
  }
  return cast(e, ty);
}

// Converts with the constructor or conversion function fn.
static Node *apply_user(Node *e, CxxFunc *fn, Type *to, char *what, Token *tok) {
  if (fn->is_ctor) {
    Node *dest;
    Type *ty = uncv(nonref(to));
    Node *p = new_prvalue(ty, tok, &dest);
    p->cxx->init = construct(dest, fn, &e, 1, false, tok);
    return p;
  }
  check_access(fn->decl, NULL, tok);
  Node *r = call_function(fn, materialize(e), NULL, 0, false, tok);
  if (is_ref(to) || is_class(nonref(to)))
    return convert_known(r, to, what, tok);
  return std_convert(r, to, tok);
}

static noreturn void bad_conversion(Node *e, Type *ty, char *what, Token *tok) {
  char *from = e->kind == ND_CXX_LIST ? "a braced list" : e->kind == ND_CXX_SET ? "a function name"
                                                        : format("'%s'", cxx_type_str(e->ty));
  error_tok(tok, "cannot convert %s to '%s'%s%s", from, cxx_type_str(ty), what ? " in " : "", what ? what : "");
}

static bool is_same_class(Node *e, Type *ty) {
  return e->kind != ND_CXX_LIST && e->kind != ND_CXX_SET && is_class(e->ty) && e->ty->cls == ty->cls;
}

// After overload resolution: e converts to ty without another search.
Node *convert_known(Node *e, Type *ty, char *what, Token *tok) {
  if (is_ref(ty)) {
    Type *t = ty->base;
    if (e->kind == ND_CXX_LIST) {
      Ics r = implicit_conversion(e, ty, false);
      if (r.kind == ICS_BAD)
        bad_conversion(e, ty, what, tok);
      if (e->cxx->n == 1 && e->cxx->elems[0]->kind != ND_CXX_LIST && e->cxx->elems[0]->kind != ND_CXX_SET &&
          bind_reference(e->cxx->elems[0]->ty, cat_of(e->cxx->elems[0]), false, ty).kind != ICS_BAD)
        return convert_known(e->cxx->elems[0], ty, what, tok);
      Node *dest;
      Node *p = new_prvalue(uncv(t), tok, &dest);
      p->cxx->init = init_list(dest, uncv(t), e, true, tok);
      return materialize(p);
    }
    if (e->kind == ND_CXX_SET) {
      bool ambiguous;
      CxxFunc *fn = resolve_address(e, ty, &ambiguous);
      if (fn && t->kind == TY_FUNC)
        return fn_expr(fn, tok);
      bool resolved = fn != NULL;
      if (!fn && !(fn = single_function(e)))
        bad_conversion(e, ty, what, tok);
      if (is_class(t))
        return set_cat(view_as(materialize(convert(e, uncv(t), what, tok)), t), CAT_XVALUE);
      e = std_convert(e, resolved ? uncv(t) : pointer_to(fn->ty), tok);
    }
    bool bitfield = e->kind == ND_MEMBER && e->member->is_bitfield;
    if (bind_reference(e->ty, cat_of(e), bitfield, ty).kind != ICS_BAD) {
      Node *g = materialize(e);
      if (is_derived(g->ty, t))
        g = upcast(g, t->cls, tok, false);
      int cat = t->kind == TY_FUNC || ty->ref == 1 ? CAT_LVALUE : CAT_XVALUE;
      if (g->ty == t)
        return set_cat(g, cat);
      Node *r = view_as(g, t);
      return set_cat(r, cat);
    }
    if (is_class(e->ty) && !same(e->ty, t, false) && !is_derived(e->ty, t)) {
      bool ambiguous;
      Ics second;
      CxxFunc *fn = user_conversion(e, ty, false, &ambiguous, &second);
      if (fn && ambiguous)
        error_tok(tok, "the conversion of '%s' to '%s' is ambiguous", cxx_type_str(e->ty), cxx_type_str(ty));
      if (fn)
        return apply_user(e, fn, ty, what, tok);
    }
    Node *g = materialize(convert(e, uncv(t), what, tok));
    return t == g->ty ? g : set_cat(view_as(g, t), CAT_XVALUE);
  }

  if (is_class(ty)) {
    Type *u = uncv(ty);
    if (e->kind == ND_CXX_LIST) {
      if (initializer_list_elem(u) && !(e->cxx->n == 1 && is_same_class(e->cxx->elems[0], u)))
        return list_object(u, e, tok);
      Node *dest;
      Node *p = new_prvalue(u, tok, &dest);
      p->cxx->init = init_list(dest, u, e, true, tok);
      return p;
    }
    if (e->kind != ND_CXX_SET && is_class(e->ty) && e->ty->cls == u->cls && cat_of(e) == CAT_PRVALUE)
      return as_prvalue(e);
    if (e->kind != ND_CXX_SET && is_class(e->ty) && derived_from(e->ty->cls, u->cls)) {
      Node *dest;
      Node *p = new_prvalue(u, tok, &dest);
      require_complete(u, tok);
      check_abstract(u, tok);
      p->cxx->init = construct(dest, overload(u->cls->ctors, NULL, NULL, &e, 1, true, tok, false), &e, 1, false, tok);
      return p;
    }
    bool ambiguous;
    Ics second;
    CxxFunc *fn = user_conversion(e, u, false, &ambiguous, &second);
    if (!fn)
      bad_conversion(e, ty, what, tok);
    if (ambiguous)
      error_tok(tok, "the conversion of '%s' to '%s' is ambiguous", cxx_type_str(e->ty), cxx_type_str(ty));
    return apply_user(e, fn, u, what, tok);
  }

  if (e->kind == ND_CXX_LIST) {
    if (e->cxx->n == 0)
      return zero_value(ty, tok);
    if (lists_lanes(ty, e))
      return vector_list(ty, e, tok);
    check_narrowing(e->cxx->elems[0], ty, tok);
    return convert_known(e->cxx->elems[0], ty, what, tok);
  }
  if (e->kind != ND_CXX_SET && is_class(e->ty)) {
    bool ambiguous;
    Ics second;
    CxxFunc *fn = user_conversion(e, uncv(ty), false, &ambiguous, &second);
    if (!fn)
      bad_conversion(e, ty, what, tok);
    if (ambiguous)
      error_tok(tok, "the conversion of '%s' to '%s' is ambiguous", cxx_type_str(e->ty), cxx_type_str(ty));
    return apply_user(e, fn, uncv(ty), what, tok);
  }
  return std_convert(e, ty, tok);
}

Node *convert(Node *e, Type *ty, char *what, Token *tok) {
  if (e->kind != ND_CXX_SET && e->kind != ND_CXX_LIST && !is_ref(ty) && !is_class(ty) && same(e->ty, ty, false) &&
      e->ty->kind != TY_ARRAY)
    return load(e);
  Ics r = implicit_conversion(e, ty, false);
  if (r.kind == ICS_BAD)
    bad_conversion(e, ty, what, tok);
  if (r.ambiguous)
    error_tok(tok, "the conversion of '%s' to '%s' is ambiguous", cxx_type_str(e->ty), cxx_type_str(ty));
  return convert_known(e, ty, what, tok);
}

// A user conversion for direct initialization, where explicit ones count.
CxxFunc *explicit_conversion(Node *e, Type *ty, Token *tok) {
  bool ambiguous;
  Ics second;
  CxxFunc *fn = user_conversion(e, ty, true, &ambiguous, &second);
  if (fn && ambiguous)
    error_tok(tok, "the conversion of '%s' to '%s' is ambiguous", cxx_type_str(e->ty), cxx_type_str(ty));
  return fn;
}

// e as the scalar type ty, or NULL: direct initialization.
Node *convert_direct(Node *e, Type *ty, Token *tok) {
  if (e->kind != ND_CXX_SET && e->kind != ND_CXX_LIST && is_class(e->ty)) {
    CxxFunc *fn = explicit_conversion(e, ty, tok);
    return fn ? apply_user(e, fn, ty, NULL, tok) : NULL;
  }
  if (ty->kind == TY_BOOL && e->ty && e->ty->is_nullptr)
    return comma(load(e), num(0, ty_bool, tok));
  if (implicit_conversion(e, ty, false).kind == ICS_BAD)
    return NULL;
  return convert_known(e, ty, NULL, tok);
}

Node *contextual_bool(Node *e) {
  if (e->kind == ND_CXX_LIST || (e->kind == ND_CXX_SET && !single_function(e)))
    error_tok(e->tok, "expected a condition");
  Node *r = convert_direct(e, ty_bool, e->tok);
  if (!r)
    error_tok(e->tok, "'%s' does not convert to bool", cxx_type_str(e->ty));
  return r;
}

// Class operand of a built-in operator: converted to the one scalar type that
// a conversion function gives, or NULL.
typedef struct {
  Node *e;
  int want;
  CxxFunc *found[64];
  int n;
} BuiltinSearch;

static void try_builtin(CxxFunc *fn, void *arg) {
  BuiltinSearch *s = arg;
  if (fn->is_explicit || fn->is_pattern)
    return;
  Type *t = nonref(fn->ty->return_ty);
  bool ok = s->want == WANT_INTEGER ? is_integer(t) && !t->mclass && !is_scoped_enum(t)
            : s->want == WANT_SWITCH ? is_integer(t) && !t->mclass
            : s->want == WANT_POINTER ? is_ptr(t) || t->kind == TY_ARRAY
            : s->want == WANT_ARITH ? is_numeric(t) && !t->mclass && !is_scoped_enum(t)
                                    : !is_class(t) && t->kind != TY_VOID;
  if (ok && object_ics(fn, s->e, NULL).kind != ICS_BAD)
    s->found[s->n++] = fn;
}

// How well an operand of the type t goes with a pointer of the type p: a
// built-in operator for two pointers takes a type that both convert to.
static int pair_rank(Type *t, Type *p) {
  t = uncv(nonref(t));
  if (t->kind == TY_ARRAY)
    t = pointer_to(t->base);
  if (p->is_nullptr)
    return t->is_nullptr ? RANK_EXACT : is_ptr(t) ? RANK_CONVERSION : RANK_CONVERSION + 1;
  if (!is_ptr(t))                      // bool, which pointers convert to, does not go with them
    return RANK_CONVERSION + 1;
  Ics a = standard(NULL, t, p), b = standard(NULL, p, t);
  int ra = a.kind == ICS_STD ? a.rank : RANK_CONVERSION + 1, rb = b.kind == ICS_STD ? b.rank : RANK_CONVERSION + 1;
  return ra < rb ? ra : rb;
}

Node *to_builtin(Node *e, int want, Token *tok) {
  return to_operand(e, NULL, want, tok);
}

// The other operand, if it is a pointer, narrows the choice.
Node *to_operand(Node *e, Node *other, int want, Token *tok) {
  BuiltinSearch s = {.e = e, .want = want};
  CxxFunc *seen[64];
  int nseen = 0;
  each_conversion(e->ty->cls, try_builtin, &s, seen, &nseen);
  if (!s.n)
    return NULL;
  if (s.n > 1 && other && other->kind != ND_CXX_SET && other->kind != ND_CXX_LIST &&
      (is_ptr(other->ty) || other->ty->is_nullptr || other->ty->kind == TY_ARRAY)) {
    Type *p = other->ty->kind == TY_ARRAY ? pointer_to(other->ty->base) : uncv(other->ty);
    int best = RANK_CONVERSION, n = 0;
    for (int i = 0; i < s.n; i++) {
      int r = pair_rank(s.found[i]->ty->return_ty, p);
      if (r < best) {
        best = r;
        n = 0;
      }
      if (r == best)
        s.found[n++] = s.found[i];
    }
    s.n = n ? n : s.n;
  }
  CxxFunc *fn = s.found[0];
  for (int i = 1; i < s.n; i++) {
    // const and non-const versions of one conversion
    Ics a = object_ics(s.found[i], e, NULL), b = object_ics(fn, e, NULL);
    int c = compare_ics(&a, &b);
    if (c < 0)
      fn = s.found[i];
    else if (!c)
      error_tok(tok, "the conversion of '%s' to an operand is ambiguous", cxx_type_str(e->ty));
  }
  check_access(fn->decl, NULL, tok);
  return call_function(fn, materialize(e), NULL, 0, false, tok);
}
