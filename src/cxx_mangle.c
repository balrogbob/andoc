// cxx_mangle.c - external names of the Itanium C++ ABI.
#include "cxx.h"

bool abi_tags_used;            // the attribute is somewhere in the file

// What a substitution (S_, S0_, ...) can stand for: a class, enumeration,
// namespace or template by its scope, or another type.
typedef struct {
  Scope *scope;
  Type *ty;
  Type *mclass;              // ty is the function type of a pointer to a member of this
  bool is_template;          // the template's name without its arguments
  Decl *var;                 // the prefix of the closures in its initializer
} Sub;

typedef struct {
  char *buf;
  int len, cap;
  Sub *subs;
  int nsubs, cap_subs;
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

static bool write_sub(Mangler *m, Scope *sc, bool is_template) {
  for (int i = 0; i < m->nsubs; i++) {
    Sub *s = &m->subs[i];
    if (s->scope == sc && s->is_template == is_template) {
      puts_(m, "S");
      put_seq(m, i, 36);
      return true;
    }
  }
  return false;
}

static void add_sub(Mangler *m, Scope *sc, bool is_template) {
  Sub s = {.scope = sc, .is_template = is_template};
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
    add_tags(t, sc->kind == SC_CLASS ? sc->cls->decl->abi_tags : sc->abi_tags);
}

static void type_tags(Tags *t, Type *ty) {
  for (; ty; ty = ty->base) {
    if (ty->mclass)
      type_tags(t, ty->mclass);
    if (is_class(ty) || (ty->kind == TY_ENUM && ty->decl)) {
      TArgs *args = is_class(ty) ? ty->cls->targs : NULL;
      scope_tags(t, is_class(ty) ? ty->cls->scope : ty->decl->scope);
      if (!is_class(ty))
        add_tags(t, ty->decl->abi_tags);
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
  entity_tags(m, d->abi_tags, d->is_internal || is_local_name(d->scope) ? NULL : d->ty, &seen);
}

static void function_tags(Mangler *m, CxxFunc *fn) {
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

static void template_arg(Mangler *m, struct TArg *t) {
  if (t->pack) {
    puts_(m, "J");
    for (int i = 0; i < t->pack->n; i++)
      template_arg(m, &t->pack->args[i]);
    puts_(m, "E");
  } else if (t->is_value) {
    puts_(m, "L");
    type(m, t->ty);
    put_int(m, t->val);
    puts_(m, "E");
  } else {
    type(m, t->ty);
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
    put_seq(m, d->discriminator, 10);
    return;
  }
  source_name(m, d->name);
  own_tags(m, d->abi_tags);
}

static Decl *scope_decl(Scope *sc) {
  return sc->kind == SC_CLASS ? sc->cls->decl : NULL;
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
  prefix(m, d->scope);
  if (internal_mark(d->is_internal, d->scope))
    puts_(m, "L");
  source_name(m, d->name);
  puts_(m, "M");
  Sub s = {.var = d};
  PUSH(m->subs, m->nsubs, m->cap_subs, s);
}

// <prefix> for the scope sc.
static void prefix(Mangler *m, Scope *sc) {
  if (is_root(sc))
    return;
  if (is_std(sc)) {
    puts_(m, "St");
    return;
  }
  if (write_sub(m, sc, false))
    return;
  TArgs *args = sc->kind == SC_CLASS ? sc->cls->targs : NULL;
  if (args && write_sub(m, sc, true)) {
    template_args(m, args);
    add_sub(m, sc, false);
    return;
  }
  LambdaContext *context = closure_context(sc);
  if (context && context->var)
    variable_prefix(m, context->var);
  else if (!context)                     // the names in functions start there
    prefix(m, sc->parent);
  if (sc->kind == SC_NAMESPACE && !sc->name) {
    puts_(m, "12_GLOBAL__N_1");
  } else if (sc->kind == SC_CLASS) {
    Decl *d = scope_decl(sc);
    if (sc->cls->name && !d->name) {     // named by its typedef
      source_name(m, sc->cls->name);
      own_tags(m, d->abi_tags);
    } else {
      unqualified_type(m, d);
    }
  } else {
    source_name(m, sc->name);
  }
  if (args) {
    add_sub(m, sc, true);
    template_args(m, args);
  }
  add_sub(m, sc, false);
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
  return d && d->name ? d->discriminator : 0;
}

// The name of a class or enumeration.
static void type_name(Mangler *m, Decl *d, Scope *own) {
  if (write_sub(m, own, false))
    return;
  Scope *up = d->scope;
  while (up->kind == SC_ENUM)
    up = up->parent;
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
  if (function_around(up)) {
    int disc = local_prefix(m, up, d);
    bool nested = !is_root(up);
    if (nested) {
      puts_(m, "N");
      prefix(m, up);
    }
    unqualified_type(m, d);
    if (nested)
      puts_(m, "E");
    discriminator(m, disc);
    add_sub(m, own, false);
    return;
  }
  bool nested = !is_root(up) && !is_std(up);
  if (nested)
    puts_(m, "N");
  Name *name = d->name;
  if (own->kind == SC_CLASS && own->cls->name)
    name = own->cls->name;
  TArgs *args = own->kind == SC_CLASS ? own->cls->targs : NULL;
  if (!args || !write_sub(m, own, true)) {
    prefix(m, up);
    if (name) {
      source_name(m, name);
      own_tags(m, d->abi_tags);
    } else {
      unqualified_type(m, d);
    }
    if (args)
      add_sub(m, own, true);
  }
  if (args)
    template_args(m, args);
  add_sub(m, own, false);
  if (nested)
    puts_(m, "E");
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
  case TY_FLOAT: return "f";
  case TY_DOUBLE: return "d";
  case TY_LDOUBLE: return "e";
  default: return NULL;
  }
}

static void params(Mangler *m, Type *fty) {
  for (Type *p = fty->params; p; p = p->next)
    type(m, uncv(p));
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

// mclass: the class of a pointer to a member function of type ty.
static void type_in(Mangler *m, Type *ty, Type *mclass);

static void type(Mangler *m, Type *ty) {
  type_in(m, ty, NULL);
}

static void type_in(Mangler *m, Type *ty, Type *mclass) {
  bool qualified = (ty->is_const || ty->is_volatile) && ty->kind != TY_ARRAY && ty->kind != TY_FUNC;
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
    type_name(m, ty->decl, ty->decl->ns);
    return;
  }
  if (write_type_sub(m, ty, mclass))
    return;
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
    if (ty->array_len >= 0)
      put_int(m, ty->array_len);
    puts_(m, "_");
    type(m, ty->base);
  } else if (ty->kind == TY_FUNC) {
    cv(m, ty->is_const, ty->is_volatile);
    if (ty->is_noexcept && opt_cxx_version >= 201703)
      puts_(m, "Do");
    puts_(m, "F");
    type(m, ty->return_ty);
    params(m, ty);
    if (ty->ref)
      puts_(m, ty->ref == 1 ? "R" : "O");
    puts_(m, "E");
  } else if (ty->kind == TY_COMPLEX) {
    puts_(m, "C");
    type(m, ty->base);
  } else {
    puts_(m, "u5other");
  }
  Sub s = {.ty = ty, .mclass = mclass};
  PUSH(m->subs, m->nsubs, m->cap_subs, s);
}

static void operator_code(Mangler *m, CxxFunc *fn) {
  bool unary = fn->nparams + (fn->cls && !fn->is_static) == 1;
  static char *codes[T_CONVERSION + 1] = {
      [T_NEW] = "nw", [T_NEW_ARRAY] = "na", [T_DELETE] = "dl", [T_DELETE_ARRAY] = "da", [T_TILDE] = "co",
      [T_SLASH] = "dv", [T_PERCENT] = "rm", [T_OR] = "or", [T_CARET] = "eo", [T_ASSIGN] = "aS", [T_PLUS_EQ] = "pL",
      [T_MINUS_EQ] = "mI", [T_STAR_EQ] = "mL", [T_SLASH_EQ] = "dV", [T_PERCENT_EQ] = "rM", [T_AND_EQ] = "aN",
      [T_OR_EQ] = "oR", [T_CARET_EQ] = "eO", [T_SHL] = "ls", [T_SHR] = "rs", [T_SHL_EQ] = "lS", [T_SHR_EQ] = "rS",
      [T_EQ] = "eq", [T_NE] = "ne", [T_LT] = "lt", [T_GT] = "gt", [T_LE] = "le", [T_GE] = "ge", [T_SPACESHIP] = "ss",
      [T_NOT] = "nt", [T_ANDAND] = "aa", [T_OROR] = "oo", [T_INC] = "pp", [T_DEC] = "mm", [T_COMMA] = "cm",
      [T_ARROW_STAR] = "pm", [T_ARROW] = "pt", [T_CALL] = "cl", [T_INDEX] = "ix",
  };
  switch (fn->name->op) {
  case T_PLUS: puts_(m, unary ? "ps" : "pl"); return;
  case T_MINUS: puts_(m, unary ? "ng" : "mi"); return;
  case T_STAR: puts_(m, unary ? "de" : "ml"); return;
  case T_AND: puts_(m, unary ? "ad" : "an"); return;
  }
  puts_(m, codes[fn->name->op]);
}

static void function_name(Mangler *m, CxxFunc *fn, char *special) {
  if (special) {
    puts_(m, special);
  } else if (fn->is_conversion) {
    puts_(m, "cv");
    type(m, fn->ty->return_ty);
  } else if (startswith(fn->name->s, "operator\"\"")) {
    puts_(m, "li");
    char *s = fn->name->s + 10;
    put_int(m, strlen(s));
    puts_(m, s);
  } else if (fn->name->op) {
    operator_code(m, fn);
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

// A function's name and parameter types, without the _Z.
static void encoding(Mangler *m, CxxFunc *fn, char *special) {
  if (fn->is_extern_c) {
    source_name(m, fn->name);
    return;
  }
  Scope *sc = fn->scope;
  int disc = 0;
  if (function_around(sc))
    disc = local_prefix(m, sc, NULL);
  bool nested = !is_root(sc) && !is_std(sc);
  if (nested) {
    puts_(m, "N");
    cv(m, fn->ty->is_const, fn->ty->is_volatile);
    if (fn->ty->ref)
      puts_(m, fn->ty->ref == 1 ? "R" : "O");
  }
  prefix(m, sc);
  if (internal_mark(fn->is_internal, sc))
    puts_(m, "L");
  function_name(m, fn, special);
  function_tags(m, fn);
  if (fn->targs)
    template_args(m, fn->targs);
  if (nested)
    puts_(m, "E");
  discriminator(m, disc);
  if (fn->targs && !fn->is_ctor && !fn->is_dtor && !fn->is_conversion)
    type(m, fn->ty->return_ty);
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
  bool nested = !is_root(sc) && !is_std(sc);
  if (nested)
    puts_(m, "N");
  prefix(m, sc);
  if (internal_mark(d->is_internal, sc) && !d->bindings)
    puts_(m, "L");
  if (d->bindings) {
    puts_(m, "DC");
    for (Decl **b = d->bindings; *b; b++)
      source_name(m, (*b)->name);
    puts_(m, "E");
  } else {
    source_name(m, d->name);
    variable_tags(m, d);
  }
  if (nested)
    puts_(m, "E");
  discriminator(m, disc);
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
  if (d->scope == global_ns && !d->is_internal && !d->bindings) {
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
