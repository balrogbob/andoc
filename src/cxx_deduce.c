// cxx_deduce.c - what depends on template parameters: the types in the
// declaration of a template, where placeholders stand for the parameters,
// deduction of arguments from them, and which of two templates is more
// specialized.
#include "cxx.h"
#include "cxx_parse.h"

//
// Dependent types
//

Dep *new_dep(DepKind kind) {
  Dep *d = xcalloc(1, sizeof(Dep));
  d->kind = kind;
  return d;
}

Type *dep_type(Dep *d) {
  Type *ty = xcalloc(1, sizeof(Type));
  ty->kind = TY_DEPENDENT;
  ty->size = ty->align = 1;
  ty->dep = d;
  return ty;
}

Type *dep_tokens(Token *tok, Token *end) {
  Dep *d = new_dep(DEP_TOKENS);
  d->tok = tok;
  d->end = end;
  d->scope = cx.scope;
  return dep_type(d);
}

bool is_dependent(Type *ty) {
  for (; ty; ty = ty->base) {
    if (ty->kind == TY_DEPENDENT || ty->dep)
      return true;
    if (ty->mclass && is_dependent(ty->mclass))
      return true;
    if (ty->kind == TY_FUNC) {
      for (Type *p = ty->params; p; p = p->next)
        if (is_dependent(p))
          return true;
      return is_dependent(ty->return_ty);
    }
    if (!ty->mclass && ty->kind != TY_PTR && ty->kind != TY_ARRAY)
      return false;
  }
  return false;
}

bool arg_depends(TArg *a) {
  if (a->pack) {
    for (int i = 0; i < a->pack->n; i++)
      if (arg_depends(&a->pack->args[i]))
        return true;
    return false;
  }
  return a->dep || a->is_expansion || (a->ty && is_dependent(a->ty));
}

static bool name_depends(Token *tok) {
  Decl *d = lookup(name_of(tok), LK_ALL);
  if (!d)
    return false;
  if (d->kind == D_PACK) {
    for (int i = 0; i < dx(d)->nelems; i++)
      if ((dx(d)->elems[i]->targ && arg_depends(dx(d)->elems[i]->targ)) || (dx(d)->elems[i]->ty && is_dependent(dx(d)->elems[i]->ty)))
        return true;
    return false;
  }
  return (d->targ && arg_depends(d->targ)) || (d->is_param && d->ty && is_dependent(d->ty));
}

bool range_depends(Token *tok, Token *end) {
  Token *prev = NULL;
  bool ambiguous = lookup_ambiguous;
  bool r = false;
  for (; tok != end && !r; prev = tok, tok = tok->next)
    if (tok->kind == TK_IDENT && !(prev && (is(prev, T_SCOPE) || is(prev, T_DOT) || is(prev, T_ARROW))))
      r = name_depends(tok);
  lookup_ambiguous = ambiguous;
  return r;
}

static Decl *name_in(Token *tok, Scope *sc) {
  Scope *saved = cx.scope;
  cx.scope = sc;
  Decl *d = lookup(name_of(tok), LK_ALL);
  cx.scope = saved;
  return d;
}

static char *mangled_dep(Dep *d) {
  if (!d->mangled)
    d->mangled = mangle_type(dep_type(d));
  return d->mangled;
}

static bool same_tokens(Dep *a, Dep *b) {
  if (a->tok == b->tok && a->scope == b->scope)
    return true;
  Token *x = a->tok, *y = b->tok;
  int limit = cx.seq_limit;
  bool ambiguous = lookup_ambiguous;
  cx.seq_limit = INT32_MAX;
  bool same = true;
  for (; same && x != a->end && y != b->end; x = x->next, y = y->next) {
    if (x->kind != TK_IDENT || y->kind != TK_IDENT) {
      same = x->kind == y->kind && (x->kind == TK_PUNCT || x->kind == TK_KEYWORD ? x->val == y->val
                                                          : x->len == y->len && !memcmp(x->loc, y->loc, x->len));
      continue;
    }
    Decl *p = name_in(x, a->scope), *q = name_in(y, b->scope);
    if (p && q && p->kind == D_PACK && q->kind == D_PACK) {
      same = dx(p)->nelems == dx(q)->nelems;
      for (int i = 0; i < dx(p)->nelems && same; i++)
        same = dx(p)->elems[i]->targ && dx(q)->elems[i]->targ ? same_arg(dx(p)->elems[i]->targ, dx(q)->elems[i]->targ)
                                                      : same_type(dx(p)->elems[i]->ty, dx(q)->elems[i]->ty);
    } else if (p && q && p->targ && q->targ) {
      same = same_arg(p->targ, q->targ);
    } else if (p && q && p->is_param && q->is_param) {
      same = p->ty && q->ty && same_type(p->ty, q->ty);
    } else {
      same = name_of(x) == name_of(y) && !(p && p->targ) && !(q && q->targ);
    }
  }
  cx.seq_limit = limit;
  lookup_ambiguous = ambiguous;
  if (same && x == a->end && y == b->end)
    return true;
  // An alias and what it stands for are the same; mangled names have no aliases.
  return !strcmp(mangled_dep(a), mangled_dep(b));
}

bool same_dep(Dep *a, Dep *b) {
  if (a == b)
    return true;
  if (a->kind != b->kind)
    return false;
  switch (a->kind) {
  case DEP_PARAM: return a->index == b->index && a->is_pack == b->is_pack;
  case DEP_ID: return a->tmpl == b->tmpl && same_args(a->args, b->args);
  case DEP_TOKENS: return same_tokens(a, b);
  case DEP_EXPANSION: return same_type(a->base, b->base);
  }
  return false;
}

//
// Patterns
//

// The parameters standing for themselves.
TArgs *generic_args(TParams *ps) {
  TArgs *a = new_args(ps->n);
  for (int i = 0; i < ps->n; i++)
    a->args[i] = *generic_arg(&ps->p[i], i);
  return a;
}

TArg *generic_arg(TParam *p, int index) {
  TArg *a = xcalloc(1, sizeof(TArg));
  Dep *d = new_dep(DEP_PARAM);
  d->index = index;
  d->is_pack = p->is_pack;
  d->tok = p->tok;
  if (p->kind == TP_TYPE) {
    a->ty = dep_type(d);
  } else if (p->kind == TP_VALUE) {
    a->is_value = true;
    a->dep = d;
  } else {
    Template *t = xcalloc(1, sizeof(Template));
    t->kind = TM_PARAM;
    t->name = p->name ? p->name : intern_name("", 0);
    t->tok = p->tok;
    t->params = p->inner;
    t->index = index;
    t->first.scope = p->def_scope;
    a->tmpl = t;
    a->dep = d;
  }
  if (!p->is_pack)
    return a;
  a->is_expansion = true;
  TArg *pack = xcalloc(1, sizeof(TArg));
  pack->pack = new_args(1);
  pack->pack->args[0] = *a;
  return pack;
}

// Parses the declaration of a function template with its parameters standing
// for themselves.
void parse_pattern(Template *t) {
  if (t->has_pattern)
    return;
  if (t->is_parsing_pattern)
    error_tok(t->tok, "the declaration of '%s' depends on itself", t->name->s);
  if (t->inherited) {
    parse_pattern(t->inherited);
    t->pattern = t->inherited->pattern;
    t->pparams = t->inherited->pparams;
    t->npparams = t->inherited->npparams;
    t->nrequired = t->inherited->nrequired;
    t->has_pack_param = t->inherited->has_pack_param;
    t->has_pattern = true;
    return;
  }
  t->is_parsing_pattern = true;
  SavedState saved;
  save_state(&saved);
  jmp_buf *trap = error_trap;
  if (!t->guide_for)                   // a constructor that no guide can be made of is left out
    error_trap = NULL;
  Instantiation in = {.tmpl = t};
  enter_template(&in, t->first.params->scope, t->first.seq, t->tok);
  cx.pattern = true;
  Token *tok;
  Declarator d;
  AccessDelay delay = delay_access();  // checked when it is replayed
  if (t->is_guide) {
    guide_declarator(&tok, t->first.tok, &d);
    if (t->guide_for)
      d.ty->return_ty = ty_void;
  } else {
    Spec s;
    parse_specifiers(&tok, t->first.tok, &s, skip_template_scopes(cx.scope)->kind == SC_CLASS ? IN_CLASS : IN_NAMESPACE);
    parse_declarator(&tok, tok, &d, s.ty, NAMED);
  }
  check_delayed_access(delay, NULL);
  error_trap = trap;
  restore_state(&saved);
  t->pattern = d.ty;
  t->trailing = d.requires_tok;
  t->trailing_scope = d.requires_scope;
  t->pparams = d.params;
  t->npparams = d.nparams;
  t->nrequired = 0;
  for (int i = 0; i < d.nparams; i++) {
    if (d.params[i].is_pack)
      t->has_pack_param = true;
    else if (!d.params[i].def)
      t->nrequired = i + 1 - t->has_pack_param;
  }
  t->has_pattern = true;
  t->is_parsing_pattern = false;
}

//
// Deduction
//

typedef struct {
  TParams *params;
  TArgs *args;           // found so far; a parameter pack has `pack`
  int *fixed;            // given explicitly; for a pack how many elements
  int *length;           // of a pack whose expansion was matched, or -1
  int pos;               // element of the packs in the expansion being matched
  bool relaxed;          // a call: conversions are checked later
} Deduction;

static void init_deduction(Deduction *d, Template *t, TArgs *given) {
  int n = t->params->n;
  *d = (Deduction){.params = t->params, .args = new_args(n), .pos = -1};
  d->fixed = xcalloc(n + 1, sizeof(int));
  d->length = xcalloc(n + 1, sizeof(int));
  int k = 0;
  for (int i = 0; i < n; i++) {
    TArg *a = &d->args->args[i];
    d->length[i] = -1;
    if (t->params->p[i].is_pack) {
      a->pack = new_args(0);
      while (given && k < given->n) {
        int cap = a->pack->n;
        PUSH(a->pack->args, a->pack->n, cap, given->args[k]);
        k++;
      }
      d->fixed[i] = a->pack->n;
    } else if (given && k < given->n) {
      *a = given->args[k++];
      d->fixed[i] = 1;
    }
  }
}

static bool same_found(TArg *a, TArg *b) {
  if (a->is_value != b->is_value)
    return false;
  if (a->is_value)
    return a->dep || b->dep ? a->dep && b->dep && same_dep(a->dep, b->dep) : a->val == b->val && a->obj == b->obj;
  if (a->ty && b->ty)
    return same_type(a->ty, b->ty);
  return a->tmpl == b->tmpl;
}

static bool found(Deduction *d, Dep *p, TArg *v) {
  if (p->index >= d->args->n)
    return false;
  TArg *a = &d->args->args[p->index];
  if (!p->is_pack) {
    if (d->fixed[p->index])
      return d->relaxed || same_found(a, v);
  } else {
    if (d->pos < 0)
      return false;
    if (d->pos < d->fixed[p->index])
      return d->relaxed || same_found(&a->pack->args[d->pos], v);
    TArgs *pk = a->pack;
    if (d->pos >= pk->n) {
      // Only this deduction has the pack, which can be long.
      if (d->pos >= pk->cap) {
        pk->cap = MAX(4, 2 * (d->pos + 1));
        TArg *args = xcalloc(pk->cap + 1, sizeof(TArg));
        memcpy(args, pk->args, pk->n * sizeof(TArg));
        free(pk->args);
        pk->args = args;
      }
      pk->n = d->pos + 1;
    }
    a = &pk->args[d->pos];
  }
  if (a->ty || a->tmpl || a->dep || a->is_value)
    return same_found(a, v);
  *a = *v;
  a->is_expansion = false;
  return true;
}

static bool match(Deduction *d, Type *p, Type *a);
static bool match_args(Deduction *d, TArgs *p, TArgs *a);

static void close_type(Deduction *d, Type *p, int n, bool *ok);

// The packs in an expansion have got n elements.
static void close_dep(Deduction *d, Dep *p, int n, bool *ok) {
  if (p->kind == DEP_PARAM && p->is_pack && p->index < d->args->n) {
    if (d->length[p->index] >= 0 && d->length[p->index] != n)
      *ok = false;
    if (d->args->args[p->index].pack->n > n)
      *ok = false;
    d->length[p->index] = n;
  } else if (p->kind == DEP_ID) {
    for (int i = 0; i < p->args->n; i++) {
      TArg *a = &p->args->args[i];
      if (a->is_expansion || a->pack)
        continue;
      if (a->ty && !a->is_value)
        close_type(d, a->ty, n, ok);
      else if (a->dep)
        close_dep(d, a->dep, n, ok);
    }
    if (p->tmpl->kind == TM_PARAM) {
      Dep t = {.kind = DEP_PARAM, .index = p->tmpl->index};
      close_dep(d, &t, n, ok);
    }
  }
}

static void close_type(Deduction *d, Type *p, int n, bool *ok) {
  for (; p; p = p->base) {
    if (p->mclass)
      close_type(d, p->mclass, n, ok);
    if (p->dep)
      close_dep(d, p->dep, n, ok);
    if (p->kind == TY_FUNC) {
      for (Type *q = p->params; q; q = q->next)
        if (!q->is_pack)
          close_type(d, q, n, ok);
      close_type(d, p->return_ty, n, ok);
      return;
    }
    if (!p->mclass && p->kind != TY_PTR && p->kind != TY_ARRAY)
      return;
  }
}

static bool match_arg(Deduction *d, TArg *p, TArg *a) {
  if (!p->is_value && p->ty)
    return a->ty && !a->is_value && match(d, p->ty, a->ty);
  if (p->dep) {
    if (p->dep->kind == DEP_PARAM) {
      if (p->is_value != a->is_value || (!p->is_value && !a->tmpl))
        return false;
      TArg v = *a;
      v.ty = p->is_value ? a->ty : NULL;
      return found(d, p->dep, &v);
    }
    return true;
  }
  if (p->is_value)
    return a->is_value && !a->dep && p->val == a->val && p->obj == a->obj;
  return p->tmpl == a->tmpl && !a->dep;
}

static bool match_args(Deduction *d, TArgs *p, TArgs *a) {
  // Completed lists have a pack for a pack parameter; compare flat.
  int i = 0, j = 0;
  for (; i < p->n; i++) {
    TArg *q = &p->args[i];
    if (q->pack) {
      TArgs *rest;
      if (j < a->n && a->args[j].pack) {
        rest = a->args[j++].pack;
      } else {
        rest = new_args(a->n - j);
        memcpy(rest->args, a->args + j, rest->n * sizeof(TArg));
        j = a->n;
      }
      if (!match_args(d, q->pack, rest))
        return false;
      continue;
    }
    if (q->is_expansion) {
      if (i + 1 < p->n)                // not at the end: nothing is deduced
        return true;
      int pos = d->pos;
      bool ok = true;
      TArgs *rest = a;
      int k = j;
      if (j < a->n && a->args[j].pack) {
        rest = a->args[j].pack;
        k = 0;
      }
      int n = rest->n - k;
      for (d->pos = 0; d->pos < n && ok; d->pos++) {
        TArg one = *q, v = rest->args[k + d->pos];
        one.is_expansion = false;
        ok = match_arg(d, &one, &v);
      }
      d->pos = pos;
      if (ok && q->ty && !q->is_value)
        close_type(d, q->ty, n, &ok);
      else if (ok && q->dep)
        close_dep(d, q->dep, n, &ok);
      return ok;
    }
    if (j >= a->n)
      return false;
    if (a->args[j].pack) {             // arguments for a template parameter whose list has another shape
      TArgs *flat = new_args(j + a->args[j].pack->n + a->n - j - 1);
      memcpy(flat->args, a->args, j * sizeof(TArg));
      memcpy(flat->args + j, a->args[j].pack->args, a->args[j].pack->n * sizeof(TArg));
      memcpy(flat->args + j + a->args[j].pack->n, a->args + j + 1, (a->n - j - 1) * sizeof(TArg));
      a = flat;
      i--;
      continue;
    }
    if (a->args[j].is_expansion || !match_arg(d, q, &a->args[j]))
      return false;
    j++;
  }
  while (j < a->n && a->args[j].pack && !a->args[j].pack->n)
    j++;
  return j == a->n;
}

// Whether a template with the parameters a can be the argument of a template
// parameter that has p.
static bool params_fit(TParams *p, TParams *a) {
  int i = 0;
  for (int k = 0; k < a->n; k++) {
    if (i == p->n) {
      if (!a->p[k].def && !a->p[k].is_pack)
        return false;
      continue;
    }
    if (p->p[i].kind != a->p[k].kind)
      return false;
    if (a->p[k].is_pack) {
      while (i < p->n && p->p[i].kind == a->p[k].kind)
        i++;
      return i == p->n;
    }
    i += !p->p[i].is_pack;
  }
  return i == p->n || p->p[i].is_pack;
}

// Whether the type a is a specialization that p can be.
static bool match_id(Deduction *d, Dep *p, Type *a) {
  Template *t = NULL;
  TArgs *args = NULL;
  if (is_class(a)) {
    t = a->cls->tmpl;
    args = a->cls->targs;
  } else if (a->kind == TY_DEPENDENT && a->dep->kind == DEP_ID) {
    t = a->dep->tmpl;
    args = a->dep->args;
  }
  if (!t)
    return false;
  if (p->tmpl->kind == TM_PARAM) {
    Dep q = {.kind = DEP_PARAM, .index = p->tmpl->index, .is_pack = d->params->p[p->tmpl->index].is_pack};
    TArg v = {.tmpl = t};
    if ((p->tmpl->params && t->params && !params_fit(p->tmpl->params, t->params)) || !found(d, &q, &v))
      return false;
    // Trailing arguments that are the defaults may be left out.
    if (args->n > p->args->n && p->args->n && !p->args->args[p->args->n - 1].is_expansion && !p->args->args[p->args->n - 1].pack) {
      TArgs *head = new_args(p->args->n);
      memcpy(head->args, args->args, head->n * sizeof(TArg));
      for (int i = head->n; i < args->n; i++)
        if (!t->params->p[i].def)
          return false;
      args = head;
    }
  } else if (p->tmpl != t) {
    return false;
  }
  bool relaxed = d->relaxed;
  d->relaxed = false;
  bool ok = match_args(d, p->args, args);
  d->relaxed = relaxed;
  return ok;
}

static Deduction copy_deduction(Deduction *d) {
  Deduction c = *d;
  int n = d->args->n;
  c.args = new_args(n);
  memcpy(c.args->args, d->args->args, n * sizeof(TArg));
  c.length = xcalloc(n + 1, sizeof(int));
  memcpy(c.length, d->length, n * sizeof(int));
  for (int i = 0; i < n; i++)
    if (c.args->args[i].pack) {
      TArgs *p = new_args(c.args->args[i].pack->n);
      memcpy(p->args, c.args->args[i].pack->args, p->n * sizeof(TArg));
      c.args->args[i].pack = p;
    }
  return c;
}

// match_id with the bases of c; *seen is the base that fitted.
static bool match_base(Deduction *d, Dep *p, CxxClass *c, CxxClass **seen, Deduction *best) {
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (b == *seen)
      continue;
    Deduction copy = copy_deduction(d);
    if (b->tmpl && match_id(&copy, p, b->ty)) {
      if (*seen && *seen != b)
        return false;
      *seen = b;
      *best = copy;
    } else if (!match_base(d, p, b, seen, best)) {
      return false;
    }
  }
  return true;
}

static bool match_params(Deduction *d, Type *p, Type *a) {
  for (; p; p = p->next) {
    if (p->is_pack) {
      if (p->next)
        return true;
      int pos = d->pos;
      bool ok = true;
      Type q = *p;
      q.is_pack = false;
      for (d->pos = 0; a && ok; a = a->next, d->pos++) {
        Type one = *a;                 // a pack, when patterns are compared, is one that fits a pack
        one.is_pack = false;
        ok = match(d, &q, a->is_pack ? copy_type(&one) : a);
      }
      int n = d->pos;
      d->pos = pos;
      close_type(d, &q, n, &ok);
      return ok;
    }
    if (!a || a->is_pack || !match(d, p, a))
      return false;
    a = a->next;
  }
  return !a;
}

// Finds arguments that make p the type a.
static bool match(Deduction *d, Type *p, Type *a) {
  if (p->kind == TY_DEPENDENT) {
    if (p->dep->kind == DEP_TOKENS && p->dep->base)
      return match(d, cv_type(p->dep->base, p->is_const, p->is_volatile), a);
    bool relaxed = d->relaxed;
    if (!relaxed && ((p->is_const && (!is_const_type(a) || a->kind == TY_FUNC)) || (p->is_volatile && !elem_type(a)->is_volatile)))
      return false;
    switch (p->dep->kind) {
    case DEP_PARAM: {
      TArg v = {0};
      bool c = elem_type(a)->is_const && !p->is_const, vo = elem_type(a)->is_volatile && !p->is_volatile;
      if (a->kind == TY_FUNC)
        v.ty = a;
      else
        v.ty = p->is_const || p->is_volatile ? cv_type(uncv(a), c, vo) : a;
      if (v.ty->next) {
        v.ty = copy_type(v.ty);
        v.ty->next = NULL;
      }
      return found(d, p->dep, &v);
    }
    case DEP_ID:
      if (!relaxed && (a->is_const != p->is_const || a->is_volatile != p->is_volatile))
        return false;
      if (is_class(a) && relaxed) {
        Deduction copy = copy_deduction(d);
        if (match_id(&copy, p->dep, a)) {
          *d = copy;
          return true;
        }
        complete_class(a->cls, NULL);
        CxxClass *seen = NULL;
        if (!match_base(d, p->dep, a->cls, &seen, &copy) || !seen)
          return false;
        *d = copy;
        return true;
      }
      return match_id(d, p->dep, a);
    default:
      return true;
    }
  }
  if (!is_dependent(p))                // qualifiers may be added to an argument
    return same_type(p, a) || (d->relaxed && same_type(uncv(p), uncv(a)));
  if (!p->mclass != !a->mclass || (!p->mclass && p->kind != a->kind))
    return false;
  if (!d->relaxed && p->kind != TY_FUNC && (p->is_const != a->is_const || p->is_volatile != a->is_volatile))
    return false;
  if (p->mclass) {
    bool relaxed = d->relaxed;
    d->relaxed = false;
    bool ok = match(d, p->mclass, uncv(a->mclass));
    d->relaxed = relaxed && !(p->base->kind == TY_DEPENDENT && p->base->dep->kind == DEP_ID);
    ok = ok && match(d, p->base, a->base);
    d->relaxed = relaxed;
    return ok;
  }
  switch (p->kind) {
  case TY_PTR: {
    if (p->ref != a->ref || a->is_nullptr)
      return false;
    // Only a class pointed to directly converts to a base.
    bool relaxed = d->relaxed;
    if (relaxed && p->base->kind == TY_DEPENDENT && p->base->dep->kind == DEP_ID && !is_class(a->base))
      d->relaxed = false;
    bool ok = match(d, p->base, a->base);
    d->relaxed = relaxed;
    return ok;
  }
  case TY_ARRAY:
    if (p->dep) {
      if (a->dep) {
        TArg v = {.is_value = true, .dep = a->dep};
        if (p->dep->kind == DEP_PARAM && !found(d, p->dep, &v))
          return false;
      } else {
        if (a->array_len < 0)
          return false;
        TArg v = {.is_value = true, .val = a->array_len, .ty = ty_uintptr};
        if (p->dep->kind == DEP_PARAM && !found(d, p->dep, &v))
          return false;
      }
    } else if (p->array_len != a->array_len || a->dep) {
      return false;
    }
    return match(d, p->base, a->base);
  case TY_FUNC: {
    if (p->is_const != a->is_const || p->is_volatile != a->is_volatile || p->ref != a->ref ||
        p->is_variadic != a->is_variadic)
      return false;
    if (p->dep) {
      TArg v = {.is_value = true, .val = a->is_noexcept, .ty = ty_bool};
      if (a->dep) {
        v.dep = a->dep;
        v.ty = NULL;
      }
      if (!found(d, p->dep, &v))
        return false;
    } else if ((p->is_noexcept && !a->is_noexcept) || (!d->relaxed && a->is_noexcept != p->is_noexcept) || a->dep) {
      return false;
    }
    bool relaxed = d->relaxed;
    d->relaxed = false;
    bool ok = match(d, p->return_ty, a->return_ty) && match_params(d, p->params, a->params);
    d->relaxed = relaxed;
    return ok;
  }
  default:
    return false;
  }
}

// Whether each parameter without a default argument has a value. *out gets the
// arguments.
static bool finish(Deduction *d, TArgs **out) {
  for (int i = 0; i < d->args->n; i++) {
    TArg *a = &d->args->args[i];
    if (a->pack) {
      for (int j = 0; j < a->pack->n; j++) {
        TArg *e = &a->pack->args[j];
        if (!e->ty && !e->tmpl && !e->is_value)
          return false;
      }
    } else if (!a->ty && !a->tmpl && !a->is_value && !d->params->p[i].def) {
      return false;
    }
  }
  *out = d->args;
  return true;
}

// P in P&& that makes it a forwarding reference.
static bool is_param_type(Type *ty) {
  return ty->kind == TY_DEPENDENT && ty->dep->kind == DEP_PARAM && !ty->is_const && !ty->is_volatile &&
         !ty->dep->is_class_param;
}

// Deduces from one argument of a call for a parameter of type p.
static bool match_call_arg(Deduction *d, Type *p, Node *e, Token *tok);

static bool match_set(Deduction *d, Type *p, Node *e, Token *tok) {
  if (!is_dependent(p))
    return true;
  CxxFunc *one = single_function(e);
  int fits = 0;
  Deduction best;
  for (Decl *s = e->cxx->set; s; s = s->next) {
    CxxFunc *fn = one ? one : s->fn;
    if (fn->is_pattern && s->targs)
      fn = explicit_function_of(s, e->tok);
    if (!fn || fn->is_pattern)
      return true;                     // nothing is deduced from a set with templates
    Type *a = fn->cls && !fn->is_static ? member_ptr_to(fn->ty, fn->cls) : pointer_to(fn->ty);
    Type *q = nonref(p);
    if (is_ref(p) && !e->cxx->is_address)
      a = p->ref == 2 && is_param_type(q) ? ref_to(fn->ty, 1) : fn->ty;
    Deduction copy = copy_deduction(d);
    if (match(&copy, uncv(q), a)) {
      fits++;
      best = copy;
    }
    if (one)
      break;
  }
  if (fits != 1)
    return false;
  *d = best;
  return true;
}

static bool match_list(Deduction *d, Type *p, Node *e, Token *tok) {
  Type *q = uncv(nonref(p));
  CxxInfo *l = e->cxx;
  Type *elem = NULL;
  if (q->kind == TY_DEPENDENT && q->dep->kind == DEP_ID && is_initializer_list(q->dep->tmpl))
    elem = q->dep->args->args[0].ty;
  else if (q->kind == TY_ARRAY)          // of a reference, or an element of one
    elem = q->base;
  if (!elem)
    return true;
  for (int i = 0; i < l->n; i++)
    if (!match_call_arg(d, elem, l->elems[i], tok))
      return false;
  if (q->kind == TY_ARRAY && q->dep && q->dep->kind == DEP_PARAM) {
    TArg v = {.is_value = true, .val = l->n, .ty = ty_uintptr};
    return found(d, q->dep, &v);
  }
  return true;
}

// Whether nothing is to be deduced from the type p, because its parameters were
// given explicitly or stand where they cannot be deduced: any argument that
// converts to it will do.
static bool is_given_type(Deduction *d, Type *p);

static bool is_given_dep(Deduction *d, Dep *p);

static bool are_given(Deduction *d, TArgs *args) {
  for (int i = 0; i < args->n; i++) {
    TArg *a = &args->args[i];
    if ((a->pack && !are_given(d, a->pack)) || (a->dep && !is_given_dep(d, a->dep)) ||
        (a->ty && !a->is_value && !is_given_type(d, a->ty)))
      return false;
  }
  return true;
}

static bool is_given_dep(Deduction *d, Dep *p) {
  if (p->kind == DEP_PARAM) {
    int n = p->index < d->args->n ? d->fixed[p->index] : 0;
    return p->is_pack ? d->pos >= 0 && d->pos < n : n;
  }
  if (p->kind == DEP_TOKENS)
    return !p->base || is_given_type(d, p->base);
  if (p->kind == DEP_EXPANSION)
    return is_given_type(d, p->base);
  if (p->kind != DEP_ID ||
      (p->tmpl->kind == TM_PARAM && !(p->tmpl->index < d->args->n && d->fixed[p->tmpl->index])))
    return false;
  return are_given(d, p->args);
}

static bool is_given_type(Deduction *d, Type *p) {
  for (; p; p = p->base) {
    if ((p->mclass && !is_given_type(d, p->mclass)) || (p->dep && !is_given_dep(d, p->dep)))
      return false;
    if (p->kind == TY_FUNC) {
      for (Type *q = p->params; q; q = q->next)
        if (q->is_pack || !is_given_type(d, q))
          return false;
      return is_given_type(d, p->return_ty);
    }
  }
  return true;
}

static bool match_call_arg(Deduction *d, Type *p, Node *e, Token *tok) {
  if (!is_dependent(p) || is_given_type(d, p))
    return true;
  if (e->kind == ND_CXX_LIST)
    return match_list(d, p, e, tok);
  if (e->kind == ND_CXX_SET)
    return match_set(d, p, e, tok);
  Type *a = e->ty;
  if (is_ref(p)) {
    Type *q = p->base;
    if (p->ref == 2 && is_param_type(q) && cat_of(e) == CAT_LVALUE) {
      TArg v = {.ty = ref_to(a, 1)};
      return found(d, q->dep, &v);
    }
    // The type referred to may have qualifiers that the argument has not.
    return match(d, q, a);
  }
  if (a->kind == TY_ARRAY)
    a = pointer_to(a->base);
  else if (a->kind == TY_FUNC)
    a = pointer_to(a);
  a = uncv(a);
  return match(d, uncv(p), a);
}

static bool takes_any_number(TParams *ps) {
  for (int i = 0; i < ps->n; i++)
    if (ps->p[i].is_pack)
      return true;
  return false;
}

static bool too_many_given(Template *t, TArgs *given) {
  return given && given->n > t->params->n && !takes_any_number(t->params);
}

// The specialization of the function template d for a call, or NULL.
CxxFunc *deduce_call(Decl *dl, Node **args, int n, Token *tok) {
  Template *t = dl->fn->tmpl;
  parse_pattern(t);
  if (n < t->nrequired || (n > t->npparams && !t->has_pack_param && !t->pattern->is_variadic))
    return NULL;
  if (too_many_given(t, dl->targs))
    return NULL;
  Deduction d;
  init_deduction(&d, t, dl->targs);
  d.relaxed = true;
  int k = 0;
  for (int i = 0; i < t->npparams && k <= n; i++) {
    Param *p = &t->pparams[i];
    if (p->is_pack) {
      if (i + 1 < t->npparams)
        break;
      int first = k;
      for (; k < n; k++) {
        d.pos = k - first;
        if (!match_call_arg(&d, p->ty, args[k], tok))
          return NULL;
      }
      d.pos = -1;
      bool ok = true;
      close_type(&d, p->ty, n - first, &ok);
      if (!ok)
        return NULL;
    } else if (k < n) {
      if (!match_call_arg(&d, p->ty, args[k++], tok))
        return NULL;
    }
  }
  TArgs *found;
  if (!finish(&d, &found))
    return NULL;
  return function_specialization(t, found, tok);
}

static CxxFunc *deduce_type(Template *t, TArgs *given, Type *p, Type *a, bool relaxed, Token *tok) {
  if (too_many_given(t, given))
    return NULL;
  Deduction d;
  init_deduction(&d, t, given);
  d.relaxed = relaxed;
  if (p && is_dependent(p) && !match(&d, p, a))
    return NULL;
  TArgs *found;
  if (!finish(&d, &found))
    return NULL;
  return function_specialization(t, found, tok);
}

CxxFunc *explicit_function_of(Decl *dl, Token *tok) {
  return deduce_type(dl->fn->tmpl, dl->targs, NULL, NULL, false, tok);
}

static Type *without_noexcept(Type *f) {
  if (!f->is_noexcept)
    return f;
  f = copy_type(f);
  f->is_noexcept = false;
  return f;
}

// The specialization that has the function type fty.
CxxFunc *deduce_address(Decl *dl, Type *fty, Token *tok) {
  Template *t = dl->fn->tmpl;
  parse_pattern(t);
  Type *p = t->pattern;
  if (uses_auto(p->return_ty)) {
    p = copy_type(p);
    p->return_ty = fty->return_ty;
  }
  // T&& with an lvalue reference: T is that reference.
  for (Type *x = p->params, *y = fty->params; x && y; x = x->next, y = y->next)
    if (x->ref == 2 && y->ref == 1 && x->base->kind == TY_DEPENDENT && x->base->dep->kind == DEP_PARAM &&
        !x->base->is_const && !x->base->is_volatile) {
      p = copy_type(p);
      Type **tail = &p->params;
      for (x = p->params, y = fty->params; x; x = x->next, y = y ? y->next : NULL) {
        bool lval = y && x->ref == 2 && y->ref == 1 && x->base->kind == TY_DEPENDENT && x->base->dep->kind == DEP_PARAM &&
                    !x->base->is_const && !x->base->is_volatile;
        Type *c = copy_type(lval ? x->base : x);
        c->is_pack = x->is_pack;
        c->next = NULL;
        *tail = c;
        tail = &c->next;
      }
      *tail = NULL;
      break;
    }
  CxxFunc *fn = deduce_type(t, dl->targs, without_noexcept(p), without_noexcept(fty), false, tok);
  if (!fn)
    return NULL;
  need_type(fn, tok);
  return same_params(fn->ty, fty) && same_type(fn->ty->return_ty, fty->return_ty) && fn->ty->is_const == fty->is_const &&
                 fn->ty->is_volatile == fty->is_volatile && fn->ty->ref == fty->ref ? fn : NULL;
}

// The specialization of a conversion function template that converts to `to`.
CxxFunc *deduce_conversion(CxxFunc *pattern, Type *to, Token *tok) {
  Template *t = pattern->tmpl;
  parse_pattern(t);
  Type *p = t->pattern->return_ty, *a = to;
  if (is_ref(p))
    p = p->base;
  if (is_ref(a))
    a = a->base;
  else if (p->kind == TY_ARRAY || p->kind == TY_FUNC)
    p = pointer_to(p->kind == TY_ARRAY ? p->base : p);
  if (!is_ref(to))
    a = uncv(a);
  if (p->kind == TY_DEPENDENT)
    a = cv_type(uncv(a), a->is_const && !is_ref(t->pattern->return_ty) ? false : a->is_const, a->is_volatile);
  return deduce_type(t, NULL, uncv(p), a, true, tok);
}

// The specialization that a declaration with the type fty means.
CxxFunc *deduce_declaration(Decl *dl, Type *fty, TArgs *given, Token *tok) {
  Decl d = *dl;
  d.targs = given;
  return deduce_address(&d, fty, tok);
}

//
// Partial specializations and partial ordering
//

// Whether args, of the primary template, fit the partial specialization p;
// *out gets its arguments.
bool match_partial(Template *p, TArgs *args, TArgs **out, Token *tok) {
  Deduction d;
  init_deduction(&d, p, NULL);
  if (!match_args(&d, p->pattern_args, args) || !finish(&d, out))
    return false;
  if (p->must_check && !partial_fits(p, *out, args, tok))
    return false;
  return !p->params->constrained || args_satisfy(p, &p->def, *out, bind_params(p->params, *out, p->def.scope), tok);
}

// Whether a's arguments can be what b's parameters stand for: a is at least as
// specialized as b.
static bool fits_partial(Template *a, Template *b) {
  Deduction d;
  init_deduction(&d, b, NULL);
  TArgs *out;
  return match_args(&d, b->pattern_args, a->pattern_args) && finish(&d, &out);
}

bool more_specialized_class(Template *a, Template *b) {
  if (!fits_partial(a, b))
    return false;
  return !fits_partial(b, a) || compare_constraints(a, b) < 0;
}

// Whether the parameters of b can be deduced from the types of a's.
static bool at_least_as_special(Template *a, Template *b, int nargs, bool whole) {
  Deduction d;
  init_deduction(&d, b, NULL);
  if (whole) {
    if (!match(&d, b->pattern->return_ty, a->pattern->return_ty))
      return false;
  }
  int i = 0, j = 0;
  for (int k = 0; k < nargs; k++) {
    if (i >= b->npparams || j >= a->npparams)
      return i >= b->npparams || j < a->npparams ? j >= a->npparams : a->pattern->is_variadic <= b->pattern->is_variadic;
    Param *p = &b->pparams[i], *q = &a->pparams[j];
    if (q->is_pack && !p->is_pack)
      return false;
    Type *x = uncv(nonref(p->ty)), *y = uncv(nonref(q->ty));
    if (whole)
      x = p->ty, y = q->ty;
    if (p->is_pack) {
      d.pos = k - i;
      if (d.pos < 0)
        d.pos = 0;
    }
    if (is_dependent(x) ? !match(&d, x, y) : !same_type(x, y))
      return false;
    d.pos = -1;
    if (!p->is_pack)
      i++;
    if (!q->is_pack)
      j++;
    else if (p->is_pack)
      break;
  }
  return true;
}

static int cv_count(Type *ty) {
  return is_ref(ty) ? ty->base->is_const + ty->base->is_volatile : 0;
}

// For a call with nargs arguments. The implicit object of a member function is
// not among them.
int compare_templates(Template *a, Template *b, int nargs) {
  parse_pattern(a);
  parse_pattern(b);
  bool whole = nargs < 0;
  if (whole)
    nargs = MAX(a->npparams, b->npparams);
  nargs = MIN(nargs, MAX(a->npparams, b->npparams));
  bool ab = at_least_as_special(a, b, nargs, whole), ba = at_least_as_special(b, a, nargs, whole);
  if (ab != ba)
    return ab ? -1 : 1;
  if (!ab)
    return 0;
  // Equal so far: T& is more special than T&&, const T& more than T&.
  int better = 0;
  for (int i = 0; i < nargs && i < a->npparams && i < b->npparams; i++) {
    Type *x = a->pparams[i].ty, *y = b->pparams[i].ty;
    if (is_ref(x) && is_ref(y)) {
      int r = x->ref != y->ref ? (x->ref == 1 ? -1 : 1) : cv_count(y) - cv_count(x);
      if (r && better && (r < 0) != (better < 0))
        return 0;
      if (r)
        better = r;
    }
  }
  if (better)
    return better;
  // The one without a parameter pack.
  if (a->has_pack_param != b->has_pack_param)
    return a->has_pack_param ? 1 : -1;
  if (a->has_pack_param && a->npparams != b->npparams)
    return b->npparams - a->npparams;
  return 0;
}

// Whether two declarations of function templates mean the same one.
bool same_template(Template *a, Template *b) {
  if (a->params->n != b->params->n || !same_constraints(a->params, b->params))
    return false;
  for (int i = 0; i < a->params->n; i++) {
    TParam *p = &a->params->p[i], *q = &b->params->p[i];
    if (p->kind != q->kind || p->is_pack != q->is_pack)
      return false;
  }
  parse_pattern(a);
  parse_pattern(b);
  Type *p = a->pattern, *q = b->pattern;
  if (!same_clause(a->trailing, a->trailing_scope, b->trailing, b->trailing_scope))
    return false;
  if (a->npparams != b->npparams || p->is_const != q->is_const || p->is_volatile != q->is_volatile || p->ref != q->ref ||
      p->is_variadic != q->is_variadic)
    return false;
  for (int i = 0; i < a->npparams; i++)
    if (a->pparams[i].is_pack != b->pparams[i].is_pack || !same_type_nocv(a->pparams[i].ty, b->pparams[i].ty))
      return false;
  if (!same_type(p->return_ty, q->return_ty))
    return false;
  // enable_if in the type of a value parameter tells templates apart.
  for (int i = 0; i < a->params->n; i++) {
    TParam *x = &a->params->p[i], *y = &b->params->p[i];
    if (x->kind != TP_VALUE)
      continue;
    Dep s = {.kind = DEP_TOKENS, .tok = x->type, .end = x->name ? x->tok : x->type_end, .scope = a->params->scope};
    Dep t = {.kind = DEP_TOKENS, .tok = y->type, .end = y->name ? y->tok : y->type_end, .scope = b->params->scope};
    if (!same_dep(&s, &t))
      return false;
  }
  return true;
}
