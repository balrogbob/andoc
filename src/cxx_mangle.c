// cxx_mangle.c - external names of the Itanium C++ ABI.
#include "cxx.h"

bool abi_tags_used;            // the attribute is somewhere in the file

// What a substitution (S_, S0_, ...) can stand for: a namespace, class,
// enumeration or template, another type, or a member of a dependent type.
typedef struct {
  void *entity;              // Scope or Template
  Type *ty;
  Type *mclass;              // ty is the function type of a pointer to a member of this
  int parent;                // member: the number of what it is in
  Name *name;                // member
  char *args;                // member with template arguments
  Decl *var;                 // the prefix of the closures in its initializer
} Sub;

typedef struct {
  char *buf;
  int len, cap;
  Sub *subs;
  int nsubs, cap_subs;
  Template *tmpl;            // whose signature is written
} Mangler;

static void put(Mangler *m, char *s, int n) {
  if (m->len + n + 1 > m->cap) {
    m->cap = MAX(m->cap * 2, m->len + n + 64);
    m->buf = realloc(m->buf, m->cap);
  }
  memcpy(m->buf + m->len, s, n);
  m->len += n;
  m->buf[m->len] = '\0';
}

static void puts_(Mangler *m, char *s) {
  put(m, s, strlen(s));
}

static void put_int(Mangler *m, int64_t v) {
  char b[32];
  put(m, b, snprintf(b, sizeof(b), "%s%lld", v < 0 ? "n" : "", (long long)(v < 0 ? -v : v)));
}

static void source_name(Mangler *m, Name *name) {
  put_int(m, name->len);
  put(m, name->s, name->len);
}

// <seq-id> and '_': nothing for 0, then 0, 1, ... in base `base`.
static void put_seq(Mangler *m, int n, int base) {
  char b[32];
  int i = sizeof(b);
  b[--i] = '_';
  if (n > 0) {
    n--;
    do {
      b[--i] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[n % base];
      n /= base;
    } while (n);
  }
  put(m, b + i, sizeof(b) - i);
}

static bool write_type_sub(Mangler *m, Type *ty, Type *mclass) {
  for (int i = 0; i < m->nsubs; i++) {
    Sub *s = &m->subs[i];
    if (s->ty && s->mclass == mclass && same_type(s->ty, ty)) {
      puts_(m, "S");
      put_seq(m, i, 36);
      return true;
    }
  }
  return false;
}

static bool write_sub(Mangler *m, void *entity) {
  for (int i = 0; i < m->nsubs; i++)
    if (m->subs[i].entity == entity) {
      puts_(m, "S");
      put_seq(m, i, 36);
      return true;
    }
  return false;
}

static void add_sub(Mangler *m, void *entity) {
  Sub s = {.entity = entity};
  PUSH(m->subs, m->nsubs, m->cap_subs, s);
}

//
// abi_tag: B and a name after each entity's name that has the attribute. A
// function or variable whose type has tags that its name does not show gets
// them too.
//

typedef struct {
  char **v;
  int n, cap;
} Tags;

static bool has_tag(Tags *t, char *s) {
  for (int i = 0; i < t->n; i++)
    if (!strcmp(t->v[i], s))
      return true;
  return false;
}

static void add_tags(Tags *t, char **tags) {
  for (; tags && *tags; tags++)
    if (!has_tag(t, *tags))
      PUSH(t->v, t->n, t->cap, *tags);
}

static int compare_tags(const void *a, const void *b) {
  return strcmp(*(char **)a, *(char **)b);
}

static void write_tags(Mangler *m, Tags *t) {
  if (t->n)
    qsort(t->v, t->n, sizeof(char *), compare_tags);
  for (int i = 0; i < t->n; i++) {
    puts_(m, "B");
    put_int(m, strlen(t->v[i]));
    puts_(m, t->v[i]);
  }
  free(t->v);
}

static void own_tags(Mangler *m, char **tags) {
  Tags t = {0};
  add_tags(&t, tags);
  write_tags(m, &t);
}

static void scope_tags(Tags *t, Scope *sc) {
  for (; sc; sc = sc->parent)
    add_tags(t, sc->kind == SC_CLASS ? dx(sc->cls->decl)->abi_tags : sc->abi_tags);
}

static void type_tags(Tags *t, Type *ty) {
  for (; ty; ty = ty->base) {
    if (ty->mclass)
      type_tags(t, ty->mclass);
    if (is_class(ty) || (ty->kind == TY_ENUM && ty->decl)) {
      TArgs *args = is_class(ty) ? ty->cls->targs : NULL;
      scope_tags(t, is_class(ty) ? ty->cls->scope : ty->decl->scope);
      if (!is_class(ty))
        add_tags(t, dx(ty->decl)->abi_tags);
      for (int i = 0; args && i < args->n; i++)
        type_tags(t, args->args[i].ty);
      return;
    }
    if (ty->kind == TY_FUNC) {
      type_tags(t, ty->return_ty);
      for (Type *p = ty->params; p; p = p->next)
        type_tags(t, p);
      return;
    }
  }
}

// The tags of an entity whose name shows those in `seen`; ty is the type that
// it does not show.
static void entity_tags(Mangler *m, char **tags, Type *ty, Tags *seen) {
  Tags all = {0}, more = {0};
  add_tags(&all, tags);
  type_tags(&more, ty);
  for (int i = 0; i < more.n; i++)
    if (!has_tag(seen, more.v[i]))
      add_tags(&all, (char *[]){more.v[i], NULL});
  free(more.v);
  free(seen->v);
  write_tags(m, &all);
}

// What is in a function that no other file can have has only its own tags.
static bool is_local_name(Scope *sc) {
  CxxFunc *fn = function_around(sc);
  return fn && !fn->is_inline && !fn->targs;
}

static void variable_tags(Mangler *m, Decl *d) {
  if (!abi_tags_used)
    return;
  Tags seen = {0};
  scope_tags(&seen, d->scope);
  entity_tags(m, dx(d)->abi_tags, d->is_internal || is_local_name(d->scope) ? NULL : d->ty, &seen);
}

static void function_tags(Mangler *m, CxxFunc *fn) {
  if (fn_attr(fn)->enable_if) {
    puts_(m, "Ua9enable_ifI");
    for (int i = 0; i < fn_attr(fn)->enable_if; i++)
      puts_(m, "Lb1E");
    puts_(m, "E");
  }
  if (!abi_tags_used)
    return;
  Tags seen = {0};
  scope_tags(&seen, fn->scope);
  for (Type *p = fn->ty->params; p; p = p->next)
    type_tags(&seen, p);
  bool shown = fn->is_ctor || fn->is_dtor || fn->is_conversion || fn->is_internal || fn->targs || is_local_name(fn->scope);
  entity_tags(m, fn->abi_tags, shown ? NULL : fn->ty->return_ty, &seen);
}

static void type(Mangler *m, Type *ty);
static void prefix(Mangler *m, Scope *sc);
static void encoding(Mangler *m, CxxFunc *fn, char *special);
static void variable(Mangler *m, Decl *d);
static void template_name_(Mangler *m, Template *t);
static void dependent_tokens(Mangler *m, Dep *d, bool is_type);

static void param_ref(Mangler *m, int index) {
  puts_(m, "T");
  put_seq(m, index, 10);
}

// The value of a template argument that is the address of something.
static void address(Mangler *m, TArg *t) {
  bool whole = !is_ref(t->ty);
  puts_(m, whole ? "XadL_Z" : "L_Z");
  if (t->obj->kind == D_FUNC)
    encoding(m, t->obj->fn, NULL);
  else
    variable(m, t->obj);
  puts_(m, whole ? "EE" : "E");
}

// The field that a pointer to member means.
static Decl *field_at(TArg *t) {
  CxxClass *c = t->ty->mclass->cls;
  for (int i = 0; i < c->nfields; i++)
    if (c->fields[i].decl && c->fields[i].member->offset == t->val && same_type_nocv(c->fields[i].member->ty, t->ty->base))
      return c->fields[i].decl;
  return NULL;
}

static void template_arg(Mangler *m, TArg *t) {
  if (t->pack) {
    puts_(m, "J");
    for (int i = 0; i < t->pack->n; i++)
      template_arg(m, &t->pack->args[i]);
    puts_(m, "E");
    return;
  }
  if (t->is_value && t->dep) {
    puts_(m, "X");
    if (t->is_expansion)
      puts_(m, "sp");
    if (t->dep->kind == DEP_PARAM)
      param_ref(m, t->dep->index);
    else
      dependent_tokens(m, t->dep, false);
    puts_(m, "E");
  } else if (t->is_value && t->obj) {
    address(m, t);
  } else if (t->is_value && t->ty->mclass && t->ty->kind != TY_STRUCT && t->val >= 0 && field_at(t)) {
    TArg f = *t;
    f.obj = field_at(t);
    address(m, &f);
  } else if (t->is_value) {
    puts_(m, "L");
    type(m, uncv(t->ty));
    if (!t->ty->is_nullptr || t->val)
      put_int(m, t->ty->mclass ? t->val + (t->ty->kind != TY_STRUCT) : t->val);
    puts_(m, "E");
  } else {
    if (t->is_expansion)
      puts_(m, "Dp");
    if (t->ty)
      type(m, t->ty);
    else
      template_name_(m, t->tmpl);
  }
}

static void template_args(Mangler *m, TArgs *a) {
  puts_(m, "I");
  for (int i = 0; i < a->n; i++)
    template_arg(m, &a->args[i]);
  puts_(m, "E");
}

static bool is_std(Scope *sc) {
  return sc == std_ns;
}

// What a closure outside of a function body is named after: NULL for one that
// is named as any class.
LambdaContext *closure_context(Scope *sc) {
  Lambda *l = sc->kind == SC_CLASS ? sc->cls->lambda : NULL;
  LambdaContext *x = l ? l->context : NULL;
  if (!x || (x->fn && !x->fn->cls) || (x->var && x->var->kind == D_VAR && x->var->scope->kind == SC_CLASS))
    return NULL;
  return x;
}

// The function whose body or default argument a scope is in, directly or
// through classes.
CxxFunc *function_around(Scope *sc) {
  while (sc) {
    if (sc->kind == SC_BLOCK || sc->kind == SC_PARAMS)
      return sc->fn;
    LambdaContext *x = closure_context(sc);
    if (x && x->fn)
      return x->fn;
    sc = x ? x->var->scope : sc->parent;
  }
  return NULL;
}

static bool is_root(Scope *sc) {
  return !sc || sc == global_ns || sc->kind == SC_BLOCK || sc->kind == SC_PARAMS;
}

static void params(Mangler *m, Type *fty);

static void unqualified_type(Mangler *m, Decl *d) {
  if (d->ty && is_class(d->ty) && d->ty->cls->lambda) {
    Lambda *l = d->ty->cls->lambda;
    puts_(m, "Ul");
    params(m, l->op->ty);
    puts_(m, "E");
    put_seq(m, l->number, 10);
    return;
  }
  if (!d->name) {
    puts_(m, "Ut");
    put_seq(m, dx(d)->discriminator, 10);
    return;
  }
  source_name(m, d->name);
  own_tags(m, dx(d)->abi_tags);
}

static void prefix(Mangler *m, Scope *sc);

static bool is_nested(Scope *up) {
  return !is_root(up) && !is_std(up);
}

// The abbreviations for names in std.
static char *std_code(Template *t) {
  if (!is_std(t->scope))
    return NULL;
  return !strcmp(t->name->s, "allocator") ? "Sa" : !strcmp(t->name->s, "basic_string") ? "Sb" : NULL;
}

static bool is_std_class(Type *ty, char *name) {
  if (!ty || !is_class(ty) || !ty->cls->tmpl || !is_std(ty->cls->tmpl->scope) || strcmp(ty->cls->name->s, name))
    return false;
  Type *arg = ty->cls->targs->args[0].ty;
  return arg && same_type(arg, ty_char);
}

static char *std_class_code(CxxClass *c) {
  if (!c->tmpl || !is_std(c->tmpl->scope))
    return NULL;
  static char *codes[][2] = {{"basic_string", "Ss"}, {"basic_istream", "Si"}, {"basic_ostream", "So"}, {"basic_iostream", "Sd"}};
  for (int i = 0; i < 4; i++) {
    TArg *a = c->targs->args;
    if (!strcmp(c->name->s, codes[i][0]) && c->targs->n == (i ? 2 : 3) && is_std_class(c->ty, codes[i][0]) &&
        is_std_class(a[1].ty, "char_traits") && (i || is_std_class(a[2].ty, "allocator")))
      return codes[i][1];
  }
  return NULL;
}

// <template-prefix>
static void template_prefix(Mangler *m, Template *t) {
  char *code = std_code(t);
  if (code) {
    puts_(m, code);
    return;
  }
  if (write_sub(m, t))
    return;
  if (t->kind == TM_PARAM) {
    param_ref(m, t->index);
  } else {
    prefix(m, t->scope);
    source_name(m, t->name);
  }
  add_sub(m, t);
}

// A template as an argument.
static void template_name_(Mangler *m, Template *t) {
  bool nested = t->kind != TM_PARAM && is_nested(t->scope);
  if (nested && write_sub(m, t))
    return;
  if (nested)
    puts_(m, "N");
  template_prefix(m, t);
  if (nested)
    puts_(m, "E");
}

static bool internal_mark(bool is_internal, Scope *sc);

// The variable or member whose initializer closures are in, as a prefix.
static void variable_prefix(Mangler *m, Decl *d) {
  for (int i = 0; i < m->nsubs; i++)
    if (m->subs[i].var == d) {
      puts_(m, "S");
      put_seq(m, i, 36);
      return;
    }
  if (d->tmpl) {
    template_prefix(m, d->tmpl);
    template_args(m, d->targs);
  } else {
    prefix(m, d->scope);
    if (internal_mark(d->is_internal, d->scope))
      puts_(m, "L");
    source_name(m, d->name);
    puts_(m, "M");
  }
  Sub s = {.var = d};
  PUSH(m->subs, m->nsubs, m->cap_subs, s);
}

// <prefix> for the scope sc.
static void prefix(Mangler *m, Scope *sc) {
  while (sc && sc->kind == SC_TEMPLATE)
    sc = sc->parent;
  if (is_root(sc))
    return;
  if (is_std(sc)) {
    puts_(m, "St");
    return;
  }
  char *code = sc->kind == SC_CLASS ? std_class_code(sc->cls) : NULL;
  if (code) {
    puts_(m, code);
    return;
  }
  if (write_sub(m, sc))
    return;
  LambdaContext *context = closure_context(sc);
  if (sc->kind == SC_CLASS && sc->cls->targs) {
    template_prefix(m, sc->cls->tmpl);
    template_args(m, sc->cls->targs);
  } else {
    if (context && context->var)
      variable_prefix(m, context->var);
    else if (!context)                   // the names in functions start there
      prefix(m, sc->parent);
    if (sc->kind == SC_NAMESPACE && !sc->name) {
      puts_(m, "12_GLOBAL__N_1");
    } else if (sc->kind == SC_CLASS) {
      Decl *d = sc->cls->decl;
      if (sc->cls->name && !d->name) {     // named by its typedef
        source_name(m, sc->cls->name);
        own_tags(m, dx(d)->abi_tags);
      } else {
        unqualified_type(m, d);
      }
    } else {
      source_name(m, sc->name);
    }
  }
  add_sub(m, sc);
}

static void discriminator(Mangler *m, int n) {
  if (n <= 0)
    return;
  puts_(m, n - 1 < 10 ? "_" : "__");
  put_int(m, n - 1);
  if (n - 1 >= 10)
    puts_(m, "_");
}

// Z <encoding> E for something in a function; the discriminator of the
// outermost entity is returned, to be written last.
static int local_prefix(Mangler *m, Scope *sc, Decl *entity) {
  CxxFunc *fn = function_around(sc);
  if (!fn)
    return 0;
  puts_(m, "Z");
  encoding(m, fn, fn->is_ctor ? "C4" : fn->is_dtor ? "D4" : NULL);
  puts_(m, "E");
  Decl *d = entity;
  while (!is_root(sc)) {
    if (sc->kind == SC_CLASS)
      d = sc->cls->decl;
    LambdaContext *x = closure_context(sc);
    if (x && x->fn) {
      puts_(m, "d");
      put_seq(m, fn->nparams - 1 - x->arg, 10);
      break;
    }
    sc = x ? x->var->scope : sc->parent;
  }
  return d && d->name ? dx(d)->discriminator : 0;
}

static Scope *skip_enums(Scope *sc) {
  while (sc->kind == SC_ENUM || sc->kind == SC_TEMPLATE)
    sc = sc->parent;
  return sc;
}

// The name of a class or enumeration.
static void type_name(Mangler *m, Decl *d, Scope *own) {
  if (write_sub(m, own))
    return;
  LambdaContext *context = closure_context(own);
  if (context) {
    int disc = function_around(own) ? local_prefix(m, own, d) : 0;
    if (context->var)
      puts_(m, "N");
    prefix(m, own);
    if (context->var)
      puts_(m, "E");
    discriminator(m, disc);
    return;
  }
  Scope *up = skip_enums(d->scope);
  int disc = 0;
  bool local = function_around(up);
  if (local)
    disc = local_prefix(m, up, d);
  bool nested = is_nested(up) && !(own->kind == SC_CLASS && std_class_code(own->cls));
  if (nested)
    puts_(m, "N");
  if (own->kind == SC_CLASS && !(local && !nested)) {
    prefix(m, own);
  } else {
    prefix(m, up);
    unqualified_type(m, d);
    if (!nested)
      discriminator(m, disc);
    add_sub(m, own);
  }
  if (nested) {
    puts_(m, "E");
    discriminator(m, disc);
  }
}

static char *builtin_type(Type *ty) {
  if (ty->is_nullptr)
    return "Dn";
  switch (ty->chr) {
  case 1: return "w";
  case 2: return "Du";
  case 3: return "Ds";
  case 4: return "Di";
  }
  bool u = ty->is_unsigned;
  switch (ty->kind) {
  case TY_VOID: return "v";
  case TY_BOOL: return "b";
  case TY_CHAR: return same_type(ty, ty_char) ? "c" : u ? "h" : "a";
  case TY_SHORT: return u ? "t" : "s";
  case TY_INT: return u ? "j" : "i";
  case TY_LONG: return u ? "m" : "l";
  case TY_LLONG: return u ? "y" : "x";
  case TY_INT128: return u ? "o" : "n";
  case TY_HALF: return tx(ty)->half == HALF_FP16 ? "Dh" : tx(ty)->half == HALF_BF16 ? "u6__bf16" : "DF16_";
  case TY_FLOAT: return "f";
  case TY_DOUBLE: return "d";
  case TY_LDOUBLE: return "e";
  default: return NULL;
  }
}

static void params(Mangler *m, Type *fty) {
  for (Type *p = fty->params; p; p = p->next) {
    if (p->is_pack) {
      Dep d = {.kind = DEP_EXPANSION, .base = uncv(p)};
      type(m, dep_type(memcpy(xcalloc(1, sizeof(d)), &d, sizeof(d))));
    } else {
      type(m, uncv(p));
    }
  }
  if (fty->is_variadic)
    puts_(m, "z");
  else if (!fty->params)
    puts_(m, "v");
}

static void cv(Mangler *m, bool c, bool v) {
  if (v)
    puts_(m, "V");
  if (c)
    puts_(m, "K");
}

// decltype(...) is a type of its own; typename A::B is the name of a member.
static bool is_opaque(Dep *d) {
  return is(d->tok, T_DECLTYPE) || is(d->tok, T_TYPEOF) || (d->tok->kind == TK_IDENT && !is_qualified(d->tok));
}

// mclass: the class of a pointer to a member function of type ty.
static void type_in(Mangler *m, Type *ty, Type *mclass);

static void type(Mangler *m, Type *ty) {
  type_in(m, ty, NULL);
}

static void type_in(Mangler *m, Type *ty, Type *mclass) {
  bool qualified = (ty->is_const || ty->is_volatile) && ty->kind != TY_ARRAY && ty->kind != TY_FUNC;
  if (uses_auto(ty) && ty->kind == TY_VOID && !qualified) {
    Template *t = placeholder_template(ty);
    if (t)
      template_name_(m, t);
    else
      puts_(m, is_decltype_auto(ty) ? "Dc" : "Da");
    return;
  }
  if (!qualified && ty->kind != TY_ENUM && !ty->mclass) {
    char *b = builtin_type(ty);
    if (b) {
      puts_(m, b);
      return;
    }
  }
  if (!qualified && is_class(ty)) {
    type_name(m, ty->cls->decl, ty->cls->scope);
    return;
  }
  if (!qualified && ty->kind == TY_ENUM) {
    type_name(m, ty->decl, dx(ty->decl)->ns);
    return;
  }
  if (write_type_sub(m, ty, mclass))
    return;
  if (!qualified && ty->kind == TY_DEPENDENT && ty->dep->kind == DEP_TOKENS && !is_opaque(ty->dep)) {
    dependent_tokens(m, ty->dep, true);
    return;
  }
  if (qualified) {
    cv(m, ty->is_const, ty->is_volatile);
    type(m, uncv(ty));
  } else if (ty->mclass) {
    puts_(m, "M");
    type(m, ty->mclass);
    type_in(m, ty->base, ty->base->kind == TY_FUNC ? ty->mclass : NULL);
  } else if (ty->kind == TY_PTR) {
    puts_(m, ty->ref == 1 ? "R" : ty->ref == 2 ? "O" : "P");
    type(m, ty->base);
  } else if (ty->kind == TY_ARRAY) {
    puts_(m, "A");
    if (ty->dep && ty->dep->kind == DEP_PARAM)
      param_ref(m, ty->dep->index);
    else if (ty->dep)
      dependent_tokens(m, ty->dep, false);
    else if (ty->array_len >= 0)
      put_int(m, ty->array_len);
    puts_(m, "_");
    type(m, ty->base);
  } else if (ty->kind == TY_FUNC) {
    cv(m, ty->is_const, ty->is_volatile);
    if (ty->dep && ty->dep->kind == DEP_PARAM) {
      puts_(m, "DO");
      param_ref(m, ty->dep->index);
      puts_(m, "E");
    } else if (ty->is_noexcept && opt_cxx_version >= 201703)
      puts_(m, "Do");
    puts_(m, "F");
    type(m, ty->return_ty);
    params(m, ty);
    if (ty->ref)
      puts_(m, ty->ref == 1 ? "R" : "O");
    puts_(m, "E");
  } else if (ty->kind == TY_VECTOR && tx(ty)->vec_name) {
    puts_(m, format("%d%s", (int)strlen(tx(ty)->vec_name), tx(ty)->vec_name));
  } else if (ty->kind == TY_VECTOR) {
    puts_(m, format("Dv%d_", ty->array_len));
    type(m, ty->base);
  } else if (ty->kind == TY_COMPLEX) {
    puts_(m, "C");
    type(m, ty->base);
  } else if (ty->kind == TY_DEPENDENT) {
    Dep *d = ty->dep;
    if (d->kind == DEP_TOKENS && d->base) {
      type(m, d->base);
      return;
    }
    if (d->kind == DEP_PARAM) {
      param_ref(m, d->index);
    } else if (d->kind == DEP_EXPANSION) {
      puts_(m, "Dp");
      type(m, d->base);
    } else if (d->kind == DEP_ID) {
      bool nested = d->tmpl->kind != TM_PARAM && is_nested(d->tmpl->scope);
      if (nested)
        puts_(m, "N");
      template_prefix(m, d->tmpl);
      template_args(m, d->args);
      if (nested)
        puts_(m, "E");
    } else {
      dependent_tokens(m, d, true);
    }
  } else {
    puts_(m, "u5other");
  }
  Sub s = {.ty = ty, .mclass = mclass};
  PUSH(m->subs, m->nsubs, m->cap_subs, s);
}

static char *operator_code(int op, bool unary) {
  static char *codes[T_CONVERSION + 1] = {
      [T_NEW] = "nw", [T_NEW_ARRAY] = "na", [T_DELETE] = "dl", [T_DELETE_ARRAY] = "da", [T_TILDE] = "co",
      [T_SLASH] = "dv", [T_PERCENT] = "rm", [T_OR] = "or", [T_CARET] = "eo", [T_ASSIGN] = "aS", [T_PLUS_EQ] = "pL",
      [T_MINUS_EQ] = "mI", [T_STAR_EQ] = "mL", [T_SLASH_EQ] = "dV", [T_PERCENT_EQ] = "rM", [T_AND_EQ] = "aN",
      [T_OR_EQ] = "oR", [T_CARET_EQ] = "eO", [T_SHL] = "ls", [T_SHR] = "rs", [T_SHL_EQ] = "lS", [T_SHR_EQ] = "rS",
      [T_EQ] = "eq", [T_NE] = "ne", [T_LT] = "lt", [T_GT] = "gt", [T_LE] = "le", [T_GE] = "ge", [T_SPACESHIP] = "ss",
      [T_NOT] = "nt", [T_ANDAND] = "aa", [T_OROR] = "oo", [T_INC] = "pp", [T_DEC] = "mm", [T_COMMA] = "cm",
      [T_ARROW_STAR] = "pm", [T_ARROW] = "pt", [T_CALL] = "cl", [T_INDEX] = "ix",
  };
  switch (op) {
  case T_PLUS: return unary ? "ps" : "pl";
  case T_MINUS: return unary ? "ng" : "mi";
  case T_STAR: return unary ? "de" : "ml";
  case T_AND: return unary ? "ad" : "an";
  }
  return codes[op];
}

static void function_name(Mangler *m, CxxFunc *fn, char *special) {
  if (special) {
    puts_(m, special);
  } else if (fn->is_conversion) {
    puts_(m, "cv");
    type(m, fn->tmpl ? fn->tmpl->pattern->return_ty : fn->ty->return_ty);
  } else if (startswith(fn->name->s, "operator\"\"")) {
    puts_(m, "li");
    char *s = fn->name->s + 10;
    put_int(m, strlen(s));
    puts_(m, s);
  } else if (fn->name->op) {
    puts_(m, operator_code(fn->name->op, fn->nparams + (fn->cls && !fn->is_static) == 1));
  } else {
    source_name(m, fn->name);
  }
}

static bool in_unnamed_ns(Scope *sc) {
  for (; sc; sc = sc->parent)
    if (sc->kind == SC_NAMESPACE && !sc->name && sc->parent)
      return true;
  return false;
}

static bool internal_mark(bool is_internal, Scope *sc) {
  return is_internal && sc->kind == SC_NAMESPACE && !in_unnamed_ns(sc);
}

static bool is_static_template(Template *t) {
  return is(t->first.tok, T_STATIC) || (is(t->first.tok, T_INLINE) && is(t->first.tok->next, T_STATIC));
}

// A function's name and parameter types, without the _Z.
static void encoding(Mangler *m, CxxFunc *fn, char *special) {
  if (fn->is_extern_c) {
    source_name(m, fn->name);
    return;
  }
  Scope *sc = fn->scope;
  Template *outer = m->tmpl, *t = fn->is_guide ? NULL : fn->tmpl;
  if (t)
    parse_pattern(t);
  int disc = 0;
  if (function_around(sc))
    disc = local_prefix(m, sc, NULL);
  bool nested = is_nested(sc);
  if (nested) {
    puts_(m, "N");
    cv(m, fn->ty->is_const, fn->ty->is_volatile);
    if (fn->ty->ref)
      puts_(m, fn->ty->ref == 1 ? "R" : "O");
  }
  if (!t || !write_sub(m, t)) {
    prefix(m, sc);
    if (internal_mark(t ? is_static_template(t) : fn->is_internal, sc))
      puts_(m, "L");
    m->tmpl = t;
    function_name(m, fn, special);
    function_tags(m, fn);
    if (t)
      add_sub(m, t);
  }
  m->tmpl = outer;
  if (t)
    template_args(m, fn->targs);
  if (nested)
    puts_(m, "E");
  discriminator(m, disc);
  if (t) {
    m->tmpl = t;
    if (!fn->is_ctor && !fn->is_dtor && !fn->is_conversion)
      type(m, t->pattern->return_ty);
    params(m, t->pattern);
    m->tmpl = outer;
    return;
  }
  params(m, fn->ty);
}

static void variable(Mangler *m, Decl *d) {
  if (d->is_extern_c) {
    source_name(m, d->name);
    return;
  }
  Scope *sc = d->scope;
  int disc = 0;
  if (function_around(sc))
    disc = local_prefix(m, sc, d);
  bool nested = is_nested(sc);
  if (nested)
    puts_(m, "N");
  if (d->tmpl) {
    template_prefix(m, d->tmpl);
    template_args(m, d->targs);
  } else {
    prefix(m, sc);
    if (internal_mark(d->is_internal, sc) && !dx(d)->bindings)
      puts_(m, "L");
  }
  if (dx(d)->bindings) {
    puts_(m, "DC");
    for (Decl **b = dx(d)->bindings; *b; b++)
      source_name(m, (*b)->name);
    puts_(m, "E");
  } else if (!d->tmpl) {
    source_name(m, d->name);
    variable_tags(m, d);
  }
  if (nested)
    puts_(m, "E");
  discriminator(m, disc);
}

//
// Names and expressions that depend on template parameters, from their tokens
//

static void insert(Mangler *m, int at, char *s) {
  int n = strlen(s), len = m->len;
  puts_(m, s);
  memmove(m->buf + at + n, m->buf + at, len - at);
  memcpy(m->buf + at, s, n);
}

static void expression(Mangler *m, Token **rest, Token *tok);
static void full_expression(Mangler *m, Token **rest, Token *tok);
static void binary(Mangler *m, Token **rest, Token *tok, int min);

static void write_args(Mangler *m, Token **rest, Token *lt) {
  template_args(m, parse_template_args(rest, lt));
}

// What a template argument list is mangled as without substitutions.
static char *plain_args(Token *lt) {
  Mangler m = {0};
  Token *rest;
  write_args(&m, &rest, lt);
  free(m.subs);
  return m.buf;
}

static int last_type(Mangler *m, Type *ty) {
  for (int i = 0; i < m->nsubs; i++)
    if (m->subs[i].ty ? same_type(m->subs[i].ty, ty) : is_class(ty) && m->subs[i].entity == ty->cls->scope)
      return i;
  return -1;
}

static int member_sub(Mangler *m, int parent, Name *name, char *args) {
  for (int i = 0; i < m->nsubs; i++) {
    Sub *s = &m->subs[i];
    if (s->name == name && s->parent == parent && !s->args == !args && (!args || !strcmp(s->args, args)))
      return i;
  }
  return -1;
}

typedef struct {
  Name *name;
  Token *lt;                 // of its arguments, or NULL
} Part;

// Reads a name: a type, NULL if there is none before the members `parts`, or
// a declaration.
typedef struct {
  Type *ty;
  Scope *ns;                 // named explicitly, without a type
  Decl *decl;
  Token *lt;                 // decl's arguments
  Part parts[32];
  int nparts;
} DepName;

static void read_name(DepName *n, Token **rest, Token *tok) {
  Scope *sc = NULL;
  *n = (DepName){0};
  if (is(tok, T_TYPENAME))
    tok = tok->next;
  if (is(tok, T_SCOPE)) {
    sc = global_ns;
    tok = tok->next;
  }
  if (is(tok, T_DECLTYPE)) {
    Token *end = skip_balanced(tok->next);
    n->ty = dep_tokens(tok, end);
    tok = end;
  }
  while (tok->kind == TK_IDENT && !n->ty) {
    Decl *d = sc ? lookup_in(sc, name_of(tok), LK_ALL) : lookup(name_of(tok), LK_ALL);
    if (is(tok->next, T_SCOPE)) {
      Decl *s = sc ? lookup_in(sc, name_of(tok), LK_SCOPE) : lookup(name_of(tok), LK_SCOPE);
      if (s && s->kind == D_NAMESPACE) {
        sc = n->ns = dx(s)->ns;
        tok = tok->next->next;
        continue;
      }
      d = s;
    }
    if (d && d->kind == D_TYPE && !(is(tok->next, T_LT) && names_template(d))) {
      n->ty = d->ty;
      tok = tok->next;
    } else if (d && d->kind == D_TEMPLATE && d->tmpl->kind != TM_VAR && d->tmpl->kind != TM_CONCEPT) {
      n->ty = template_type(&tok, tok, d);
    } else {
      n->decl = d;
      n->parts[n->nparts++].name = name_of(tok);
      Token *lt = tok->next;
      tok = tok->next;
      if (is(lt, T_LT) && names_template(d)) {
        n->lt = lt;
        tok = skip_angles(lt)->next;
      }
      *rest = tok;
      return;
    }
    if (is(tok, T_SCOPE) && is_class(n->ty)) {
      sc = n->ty->cls->scope;
      require_complete(n->ty, tok);
      Decl *next = tok->next->kind == TK_IDENT ? lookup_in(sc, name_of(tok->next), LK_ALL) : NULL;
      if (next && next->kind == D_TYPE) {
        n->ty = NULL;
        tok = tok->next;
      }
    }
  }
  while (is(tok, T_SCOPE) && n->nparts < 32) {
    tok = tok->next;
    bool is_template = is(tok, T_TEMPLATE);
    if (is_template)
      tok = tok->next;
    if (tok->kind != TK_IDENT)
      break;
    Part *p = &n->parts[n->nparts++];
    p->name = name_of(tok);
    tok = tok->next;
    if (is(tok, T_LT) && (is_template || tok->str) && skip_angles(tok)) {
      p->lt = tok;
      tok = skip_angles(tok)->next;
    }
  }
  *rest = tok;
}

// The first n parts of the members of a type, as a prefix.
static int member_prefix(Mangler *m, DepName *d, int n) {
  if (!n) {
    Mangler sub = {0};
    type(&sub, d->ty);
    int at = m->len;
    type(m, d->ty);
    // Without the N and E of its own.
    if (sub.buf[0] == 'N' && m->buf[at] == 'N') {
      memmove(m->buf + at, m->buf + at + 1, m->len - at);
      m->len -= 2;
      m->buf[m->len] = '\0';
    }
    free(sub.buf);
    return last_type(m, d->ty);
  }
  Part *p = &d->parts[n - 1];
  char *args = p->lt ? plain_args(p->lt) : NULL;
  // Known already?
  int parent = d->ty ? last_type(m, d->ty) : -1;
  for (int i = 0; i < n && parent >= 0; i++)
    parent = member_sub(m, parent, d->parts[i].name, d->parts[i].lt ? plain_args(d->parts[i].lt) : NULL);
  if (parent >= 0) {
    puts_(m, "S");
    put_seq(m, parent, 36);
    return parent;
  }
  int up = member_prefix(m, d, n - 1);
  source_name(m, p->name);
  Sub s = {.parent = up, .name = p->name};
  if (p->lt) {
    PUSH(m->subs, m->nsubs, m->cap_subs, s);
    Token *rest;
    write_args(m, &rest, p->lt);
    s.args = args;
  }
  PUSH(m->subs, m->nsubs, m->cap_subs, s);
  return m->nsubs - 1;
}

static void member_type(Mangler *m, DepName *d) {
  if (!d->nparts) {
    type(m, d->ty);
    return;
  }
  int at = m->len;
  int subs = m->nsubs;
  member_prefix(m, d, d->nparts);
  if (m->nsubs != subs) {
    insert(m, at, "N");
    puts_(m, "E");
  }
}

static int param_index(Template *t, Name *name) {
  for (int i = 0; t && i < t->npparams; i++)
    if (t->pparams[i].name == name)
      return i;
  return -1;
}

static void argument_list(Mangler *m, Token **rest, Token *tok, int close) {
  tok = tok->next;
  while (!is(tok, close)) {
    Expansion x;
    if (begin_expansion(&x, tok)) {
      puts_(m, "sp");
      Token *end = tok;
      if (next_element(&x))
        expression(m, &end, tok);
      while (next_element(&x))
        ;
      tok = x.end;
    } else {
      expression(m, &tok, tok);
    }
    if (!is(tok, T_COMMA))
      break;
    tok = tok->next;
  }
  *rest = skip_tok(tok, close);
}

static void put_hex(Mangler *m, Token *tok) {
  for (int i = 0; i < tok->len; i++)
    puts_(m, format("%02x", (unsigned char)tok->loc[i]));
}

// T(args) and T{args}
static void construction(Mangler *m, Token **rest, Token *tok, Type *ty) {
  if (is(tok, T_LBRACE)) {
    puts_(m, "tl");
    type(m, ty);
    argument_list(m, rest, tok, T_RBRACE);
    puts_(m, "E");
    return;
  }
  puts_(m, "cv");
  type(m, ty);
  Token *end = element_end(tok->next, NULL);
  bool one = is(end, T_RPAREN) && end != tok->next;
  if (!one)
    puts_(m, "_");
  argument_list(m, rest, tok, T_RPAREN);
  if (!one)
    puts_(m, "E");
}

// operator+ as a name
static void operator_expression(Mangler *m, Token **rest, Token *tok) {
  Type *conv = NULL;
  Name *op = operator_id(rest, tok->next, &conv);
  puts_(m, "on");
  puts_(m, conv ? "cv" : operator_code(op->op, false));
}

static void name_expression(Mangler *m, Token **rest, Token *tok) {
  DepName n;
  read_name(&n, rest, tok);
  tok = *rest;
  if (is(tok, T_OPERATOR)) {           // the namespace is not told
    if (n.ty) {
      puts_(m, "sr");
      type(m, n.ty);
    }
    operator_expression(m, rest, tok);
    return;
  }
  if (n.ty && !n.nparts) {
    construction(m, rest, tok, n.ty);
    return;
  }
  if (n.ty && (is(tok, T_LBRACE))) {
    Token *t;
    construction(m, &t, tok, ty_int);
    *rest = t;
    return;
  }
  if (n.ty) {                          // A<T>::value
    puts_(m, "sr");
    DepName q = n;
    q.nparts--;
    int at = m->len;
    int subs = m->nsubs;
    if (q.nparts) {
      member_prefix(m, &q, q.nparts);
      if (m->nsubs != subs) {
        insert(m, at, "N");
        puts_(m, "E");
      }
    } else {
      type(m, q.ty);
    }
    Part *p = &n.parts[n.nparts - 1];
    source_name(m, p->name);
    Token *t;
    if (p->lt)
      write_args(m, &t, p->lt);
    return;
  }
  Decl *d = n.decl;
  if (d && d->kind == D_PACK && dx(d)->nelems)
    d = dx(d)->elems[0];
  if (d && d->targ && d->targ->dep && d->targ->dep->kind == DEP_PARAM) {
    param_ref(m, d->targ->dep->index);
    return;
  }
  if (d && d->targ && d->targ->is_value) {
    template_arg(m, d->targ);
    return;
  }
  int k = d && d->is_param ? param_index(m->tmpl, d->name) : -1;
  if (k >= 0) {
    puts_(m, "fp");
    put_seq(m, k, 10);
    return;
  }
  if (d && d->kind == D_ENUMERATOR) {
    puts_(m, "L");
    type(m, d->ty);
    put_int(m, d->val);
    puts_(m, "E");
    return;
  }
  if (d && d->kind == D_VAR && !n.lt) {
    puts_(m, "L_Z");
    variable(m, d);
    puts_(m, "E");
    return;
  }
  source_name(m, n.parts[0].name);
  Token *t;
  if (n.lt)
    write_args(m, &t, n.lt);
}

static void type_or_expression(Mangler *m, Token **rest, Token *tok, char *for_type, char *for_expr) {
  if (is(tok, T_LPAREN) && starts_type(tok->next)) {
    puts_(m, for_type);
    type(m, parse_type_id(&tok, tok->next));
    *rest = skip_tok(tok, T_RPAREN);
    return;
  }
  puts_(m, for_expr);
  binary(m, rest, tok, 100);
}

// A string is the list of its characters, without the zeros at its end.
static void string(Mangler *m, Token *tok) {
  Type *elem = cv_type(tok->ty->base, true, false);
  int size = elem->size, n = tok->ty->array_len;
  puts_(m, "tl");
  type(m, array_of(elem, n));
  int64_t v;
  for (; n; n--) {
    v = 0;
    memcpy(&v, tok->str + (n - 1) * size, size);
    if (v)
      break;
  }
  for (int i = 0; i < n; i++) {
    v = 0;
    memcpy(&v, tok->str + i * size, size);
    puts_(m, "L");
    type(m, elem);
    put_int(m, size == 1 && !elem->is_unsigned ? (int8_t)v : v);
    puts_(m, "E");
  }
  puts_(m, "E");
}

static void literal(Mangler *m, Token *tok) {
  puts_(m, "L");
  type(m, tok->ty);
  if (tok->ty->kind == TY_FLOAT || tok->ty->kind == TY_DOUBLE) {
    float f = token_fval(tok);
    double d = token_fval(tok);
    uint32_t w;
    uint64_t x;
    memcpy(&w, &f, 4);
    memcpy(&x, &d, 8);
    puts_(m, tok->ty->kind == TY_FLOAT ? format("%08x", w) : format("%016llx", (unsigned long long)x));
  } else if (tok->ty->kind == TY_HALF) {
    puts_(m, format("%04x", half_bits(token_fval(tok))));
  } else if (is_flonum(tok->ty)) {
    puts_(m, format("%La", token_fval(tok)));
  } else {
    put_int(m, tok->val);
  }
  puts_(m, "E");
}

// The elements x->i to x->n - 1 of the operand at pack, joined by op, with
// the operand at first in front or that at last behind if there is one.
static void folded(Mangler *m, Expansion *x, Token *pack, Token *first, Token *last, char *op, bool left) {
  Token *t;
  int ops = x->n + (first != NULL) - 1;
  if (left) {                          // ((e1 op e2) op e3)
    for (int i = 0; i < ops; i++)
      puts_(m, op);
    if (first)
      binary(m, &t, first, 100);
    while (next_element(x))
      binary(m, &t, pack, 100);
    return;
  }
  while (next_element(x)) {
    if (x->i < x->n || last)
      puts_(m, op);
    binary(m, &t, pack, 100);
  }
  if (last)
    binary(m, &t, last, 100);
}

static bool fold(Mangler *m, Token **rest, Token *tok) {
  Token *dots = NULL, *start = tok->next, *close = token_before(tok, skip_balanced(tok));
  element_end(start, &dots);
  if (!dots)
    return false;
  Expansion x;
  Token *op = dots == start ? dots->next : token_before(start, dots);
  Token *second = dots->next == close ? NULL : dots->next->next;     // the operand after "... op"
  bool left = dots == start || !has_pack(&x, start, op);
  Token *pack = left ? second : start;
  Token *other = dots == start ? NULL : left ? start : second;
  expand_range(&x, pack, left ? close : op);
  char *code = operator_code(op->val, false);
  *rest = close->next;
  bool any = next_element(&x);
  if (any && !x.is_expansion) {        // of known elements
    x.i = 0;
    folded(m, &x, pack, left ? other : NULL, left ? NULL : other, code, left);
    return true;
  }
  Token *t;
  if (!any) {
    if (other)
      binary(m, &t, other, 100);
    else
      puts_(m, is(op, T_ANDAND) ? "Lb1E" : is(op, T_OROR) ? "Lb0E" : "cvv_E");
    return true;
  }
  puts_(m, other ? left ? "fL" : "fR" : left ? "fl" : "fr");
  puts_(m, code);
  if (left && other)
    binary(m, &t, other, 100);
  binary(m, &t, pack, 100);
  if (!left && other)
    binary(m, &t, other, 100);
  while (next_element(&x))
    ;
  return true;
}

static void primary(Mangler *m, Token **rest, Token *tok) {
  if (tok->kind == TK_NUM) {
    literal(m, tok);
    *rest = tok->next;
  } else if (tok->kind == TK_STR) {
    string(m, tok);
    *rest = tok->next;
  } else if (is(tok, T_TRUE) || is(tok, T_FALSE)) {
    puts_(m, is(tok, T_TRUE) ? "Lb1E" : "Lb0E");
    *rest = tok->next;
  } else if (is(tok, T_NULLPTR)) {
    puts_(m, "LDnE");
    *rest = tok->next;
  } else if (is(tok, T_THIS)) {
    puts_(m, "fpT");
    *rest = tok->next;
  } else if (is(tok, T_LPAREN)) {
    if (fold(m, rest, tok))
      return;
    if (starts_type(tok->next)) {      // (T)e
      Type *ty = parse_type_id(&tok, tok->next);
      puts_(m, "cv");
      type(m, ty);
      binary(m, rest, skip_tok(tok, T_RPAREN), 100);
    } else {
      full_expression(m, &tok, tok->next);
      *rest = skip_tok(tok, T_RPAREN);
    }
  } else if (is(tok, T_STATIC_CAST) || is(tok, T_CONST_CAST) || is(tok, T_REINTERPRET_CAST) || is(tok, T_DYNAMIC_CAST)) {
    puts_(m, is(tok, T_STATIC_CAST) ? "sc" : is(tok, T_CONST_CAST) ? "cc" : is(tok, T_REINTERPRET_CAST) ? "rc" : "dc");
    bool no_gt = cx.no_gt;
    cx.no_gt = true;
    type(m, parse_type_id(&tok, tok->next->next));
    cx.no_gt = no_gt;
    expression(m, &tok, split_gt(tok)->next->next);
    *rest = skip_tok(tok, T_RPAREN);
  } else if (is(tok, T_SIZEOF)) {
    if (is(tok->next, T_ELLIPSIS)) {
      puts_(m, "sZ");
      name_expression(m, &tok, tok->next->next->next);
      *rest = skip_tok(tok, T_RPAREN);
    } else {
      type_or_expression(m, rest, tok->next, "st", "sz");
    }
  } else if (is(tok, T_ALIGNOF)) {
    type_or_expression(m, rest, tok->next, "at", "az");
  } else if (is(tok, T_NOEXCEPT)) {
    puts_(m, "nx");
    expression(m, &tok, tok->next->next);
    *rest = skip_tok(tok, T_RPAREN);
  } else if (is_requires(tok)) {    // its tokens tell it apart
    Token *end = is(tok->next, T_LPAREN) ? skip_balanced(tok->next) : tok->next;
    end = skip_balanced(end);
    Mangler sub = {0};
    for (; tok != end; tok = tok->next) {
      Decl *d = tok->kind == TK_IDENT ? lookup(name_of(tok), LK_ALL) : NULL;
      if (d && d->targ && d->targ->dep && d->targ->dep->kind == DEP_PARAM)
        param_ref(&sub, d->targ->dep->index);
      else
        put_hex(&sub, tok);
      puts_(&sub, "_");
    }
    puts_(m, "u");
    put_int(m, sub.len);
    put(m, sub.buf, sub.len);
    *rest = end;
  } else if (tok->kind == TK_IDENT && startswith(name_of(tok)->s, "__") && is(tok->next, T_LPAREN) &&
             !lookup(name_of(tok), LK_ALL)) {   // a trait
    puts_(m, "u");
    source_name(m, name_of(tok));
    puts_(m, "I");
    for (tok = tok->next->next; !is(tok, T_RPAREN); tok = is(tok, T_COMMA) ? tok->next : tok) {
      Expansion x;
      bool expands = begin_expansion(&x, tok), any = expands && next_element(&x);
      if (expands)
        puts_(m, "Dp");
      if (!expands || any)
        type(m, parse_type_id(&tok, tok));
      while (any && next_element(&x))
        ;
      if (expands)
        tok = x.end;
    }
    puts_(m, "E");
    *rest = tok->next;
  } else if (tok->kind == TK_IDENT || is(tok, T_SCOPE) || is(tok, T_TYPENAME) || is(tok, T_DECLTYPE) ||
             is(tok, T_OPERATOR)) {
    name_expression(m, rest, tok);
  } else if (starts_type(tok)) {
    Type *ty = parse_type_specifiers(&tok, tok);
    construction(m, rest, tok, ty);
  } else {                             // something rare: its spelling tells it apart
    puts_(m, "u");
    put_int(m, tok->len * 2);
    put_hex(m, tok);
    *rest = is(tok, T_LBRACKET) || is(tok, T_LBRACE) ? skip_balanced(tok) : tok->next;
  }
}

static void postfix(Mangler *m, Token **rest, Token *tok) {
  int at = m->len;
  primary(m, &tok, tok);
  for (;;) {
    if (is(tok, T_LPAREN)) {
      insert(m, at, "cl");
      argument_list(m, &tok, tok, T_RPAREN);
      puts_(m, "E");
    } else if (is(tok, T_LBRACKET)) {
      insert(m, at, "ix");
      expression(m, &tok, tok->next);
      tok = skip_tok(tok, T_RBRACKET);
    } else if (is(tok, T_DOT) || is(tok, T_ARROW)) {
      insert(m, at, is(tok, T_DOT) ? "dt" : "pt");
      tok = tok->next;
      bool is_template = is(tok, T_TEMPLATE);
      if (is_template)
        tok = tok->next;
      if (is(tok, T_TILDE)) {
        puts_(m, "dn");
        tok = tok->next;
      }
      if (is(tok, T_OPERATOR)) {
        operator_expression(m, &tok, tok);
        continue;
      }
      source_name(m, name_of(tok));
      tok = tok->next;
      if (is(tok, T_LT) && (is_template || (tok->str && skip_angles(tok))))
        write_args(m, &tok, tok);
    } else if (is(tok, T_INC) || is(tok, T_DEC)) {
      insert(m, at, is(tok, T_INC) ? "pp" : "mm");
      tok = tok->next;
    } else {
      break;
    }
  }
  *rest = tok;
}

static int level(Token *tok) {
  if (tok->kind != TK_PUNCT || (cx.no_gt && (is(tok, T_GT) || is(tok, T_SHR))))
    return 0;
  switch (tok->val) {
  case T_OROR: return 1;
  case T_ANDAND: return 2;
  case T_OR: return 3;
  case T_CARET: return 4;
  case T_AND: return 5;
  case T_EQ: case T_NE: return 6;
  case T_LT: case T_GT: case T_LE: case T_GE: return 7;
  case T_SPACESHIP: return 8;
  case T_SHL: case T_SHR: return 9;
  case T_PLUS: case T_MINUS: return 10;
  case T_STAR: case T_SLASH: case T_PERCENT: return 11;
  case T_DOT_STAR: case T_ARROW_STAR: return 12;
  }
  return 0;
}

// min 100: a cast-expression
static void binary(Mangler *m, Token **rest, Token *tok, int min) {
  int at = m->len;
  if (is(tok, T_SCOPE) && (is(tok->next, T_NEW) || is(tok->next, T_DELETE))) {
    puts_(m, "gs");
    tok = tok->next;
  }
  if (is(tok, T_NOT) || is(tok, T_TILDE) || is(tok, T_MINUS) || is(tok, T_PLUS) || is(tok, T_STAR) || is(tok, T_AND)) {
    puts_(m, operator_code(tok->val, true));
    binary(m, &tok, tok->next, 100);
  } else if (is(tok, T_INC) || is(tok, T_DEC)) {
    puts_(m, is(tok, T_INC) ? "pp_" : "mm_");
    binary(m, &tok, tok->next, 100);
  } else if (is(tok, T_DELETE)) {
    bool array = is(tok->next, T_LBRACKET);
    puts_(m, array ? "da" : "dl");
    binary(m, &tok, array ? tok->next->next->next : tok->next, 100);
  } else if (is(tok, T_NEW)) {
    puts_(m, "nw");
    tok = tok->next;
    if (is(tok, T_LPAREN))
      argument_list(m, &tok, tok, T_RPAREN);
    puts_(m, "_");
    Type *ty = parse_type_specifiers(&tok, tok);
    for (; is(tok, T_STAR); tok = tok->next)
      ty = pointer_to(ty);
    if (is(tok, T_LBRACKET))
      m->buf[at + (m->buf[at] == 'g' ? 3 : 1)] = 'a';
    while (is(tok, T_LBRACKET)) {
      puts_(m, "A");
      tok = tok->next;
      if (tok->kind == TK_NUM && is(tok->next, T_RBRACKET)) {
        put_int(m, tok->val);
        tok = tok->next;
      } else {
        expression(m, &tok, tok);
      }
      puts_(m, "_");
      tok = skip_tok(tok, T_RBRACKET);
    }
    type(m, ty);
    if (is(tok, T_LPAREN)) {
      puts_(m, "pi");
      argument_list(m, &tok, tok, T_RPAREN);
    }
    if (is(tok, T_LBRACE))
      expression(m, &tok, tok);
    else
      puts_(m, "E");
  } else {
    postfix(m, &tok, tok);
  }
  for (int l; (l = level(tok)) && l >= min;) {
    insert(m, at, is(tok, T_DOT_STAR) ? "ds" : operator_code(tok->val, false));
    binary(m, &tok, tok->next, l + 1);
  }
  *rest = tok;
}

static void expression(Mangler *m, Token **rest, Token *tok) {
  int at = m->len;
  if (is(tok, T_LBRACE)) {
    puts_(m, "il");
    argument_list(m, rest, tok, T_RBRACE);
    puts_(m, "E");
    return;
  }
  binary(m, &tok, tok, 1);
  if (is(tok, T_QUESTION)) {
    insert(m, at, "qu");
    expression(m, &tok, tok->next);
    expression(m, &tok, skip_tok(tok, T_COLON));
  } else if (tok->kind == TK_PUNCT && tok->val >= T_PLUS_EQ && tok->val <= T_OR_EQ) {
    insert(m, at, operator_code(tok->val, false));
    expression(m, &tok, tok->next);
  } else if (is(tok, T_ASSIGN)) {
    insert(m, at, "aS");
    expression(m, &tok, tok->next);
  }
  *rest = tok;
}

static void full_expression(Mangler *m, Token **rest, Token *tok) {
  int at = m->len;
  expression(m, &tok, tok);
  while (is(tok, T_COMMA)) {
    insert(m, at, "cm");
    expression(m, &tok, tok->next);
  }
  *rest = tok;
}

typedef struct {
  Mangler *m;
  Dep *dep;
  bool is_type;
} Tokens;

static void write_tokens(void *arg) {
  Mangler *m = ((Tokens *)arg)->m;
  Dep *d = ((Tokens *)arg)->dep;
  Token *end;
  if (!((Tokens *)arg)->is_type) {
    cx.no_gt = true;
    expression(m, &end, d->tok);
  } else if (is(d->tok, T_DECLTYPE) || is(d->tok, T_TYPEOF)) {
    Token *t = d->tok->next->next;
    bool simple = true;                // a name or member access
    for (Token *k = t; !is(k->next, T_RPAREN) || k->next->next != d->end; k = k->next)
      simple &= k->kind == TK_IDENT || is(k, T_SCOPE) || is(k, T_DOT) || is(k, T_ARROW);
    puts_(m, simple ? "Dt" : "DT");
    full_expression(m, &end, t);
    end = skip_tok(end, T_RPAREN);
    puts_(m, "E");
  } else {
    DepName n;
    read_name(&n, &end, d->tok);
    if (n.ty && end == d->end) {
      member_type(m, &n);
    } else {
      cx.no_gt = true;
      expression(m, &end, d->tok);
    }
  }
  if (end != d->end)
    error_tok(end, "unexpected");
}

static void dependent_tokens(Mangler *m, Dep *d, bool is_type) {
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.tmpl = m->tmpl};
  enter_template(&in, d->scope, INT32_MAX, d->tok);
  cx.pattern = true;
  int len = m->len, nsubs = m->nsubs;
  Tokens t = {m, d, is_type};
  if (!cxx_try(write_tokens, &t)) {    // something that write_tokens does not know: its own code
    m->len = len;
    m->nsubs = nsubs;
    uint64_t h = 0;
    for (Token *k = d->tok; k != d->end; k = k->next)
      for (int i = 0; i < k->len; i++)
        h = h * 31 + (unsigned char)k->loc[i];
    puts_(m, format("u16%016llx", (unsigned long long)h));
  }
  restore_state(&saved);
}

static char *finish(Mangler *m) {
  free(m->subs);
  return m->buf;
}

char *mangle_function(CxxFunc *fn, char *special) {
  Mangler m = {0};
  puts_(&m, "_Z");
  encoding(&m, fn, special);
  return finish(&m);
}

char *mangle_variable(Decl *d) {
  if (d->is_extern_c)
    return d->name->s;
  Mangler m = {0};
  puts_(&m, "_Z");
  if (d->scope == global_ns && !d->is_internal && !dx(d)->bindings && !d->tmpl) {
    variable_tags(&m, d);
    if (m.len == 2)
      return d->name->s;
    m.len = 2;
  }
  variable(&m, d);
  return finish(&m);
}

char *mangle_params(Type *fty) {
  Mangler m = {0};
  params(&m, fty);
  return finish(&m);
}

char *mangle_special(char *start, Type *ty) {
  Mangler m = {0};
  puts_(&m, start);
  type(&m, ty);
  return finish(&m);
}

char *mangle_type(Type *ty) {
  return mangle_special("", ty);
}

char *mangle_ctor_vtable(CxxClass *c, int64_t offset, CxxClass *base) {
  Mangler m = {0};
  puts_(&m, "_ZTC");
  type(&m, c->ty);
  put_int(&m, offset);
  puts_(&m, "_");
  type(&m, base->ty);
  return finish(&m);
}

static void call_offset(Mangler *m, int64_t adj, int64_t slot) {
  puts_(m, slot ? "v" : "h");
  put_int(m, adj);
  puts_(m, "_");
  if (slot) {
    put_int(m, slot);
    puts_(m, "_");
  }
}

// The thunk for the function named `target` (_Z...).
char *mangle_thunk(char *target, int64_t this_adj, int64_t vcall, bool covariant, int64_t ret_adj, int64_t ret_vbase) {
  Mangler m = {0};
  puts_(&m, "_ZT");
  if (covariant)
    puts_(&m, "c");
  call_offset(&m, this_adj, vcall);
  if (covariant)
    call_offset(&m, ret_adj, ret_vbase);
  puts_(&m, target + 2);
  return finish(&m);
}

char *mangle_tls(char *prefix, Decl *d) {
  Mangler m = {0};
  puts_(&m, prefix);
  variable(&m, d);
  return finish(&m);
}

char *mangle_guard(Decl *d) {
  Mangler m = {0};
  puts_(&m, "_ZGV");
  variable(&m, d);
  return finish(&m);
}

char *mangle_ref_temp(Decl *d, int n) {
  Mangler m = {0};
  puts_(&m, "_ZGR");
  variable(&m, d);
  put_seq(&m, n, 36);
  return finish(&m);
}
