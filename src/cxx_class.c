// cxx_class.c - classes: hierarchy, special member functions, layout, and what
// constructors and destructors do around their bodies. The layout is that of
// the Itanium C++ ABI.
#include "cxx.h"
#include "cxx_parse.h"

//
// Types
//

void number_unnamed(Decl *d, Scope *sc) {
  while (sc->kind == SC_PARAMS || sc->kind == SC_ENUM)
    sc = sc->parent;
  dxw(d)->discriminator = sc->nunnamed++;
}

CxxClass *new_class(Name *name, Token *tok, Scope *parent, TypeKind kind, Scope *inner) {
  while (parent->kind == SC_PARAMS || parent->kind == SC_ENUM || parent->kind == SC_TEMPLATE)
    parent = parent->parent;
  CxxClass *c = xcalloc(1, sizeof(CxxClass));
  Type *ty = struct_type();
  ty->kind = kind;
  ty->size = -1;
  ty->array_len = INCOMPLETE_TAG;
  ty->cls = c;
  c->ty = c->cv[0] = ty;
  c->name = name;
  c->tok = tok;
  c->is_union = kind == TY_UNION;
  c->isa = opt_isa;
  c->fn = parent->fn;
  c->outer = parent->kind == SC_CLASS ? parent->cls : NULL;
  c->scope = new_scope(SC_CLASS, inner ? inner : parent, name);
  c->scope->has_packs = c->scope->parent->has_packs;
  c->scope->cls = c;
  Decl *d = new_decl(D_TYPE, name, tok, parent);
  d->is_tag = true;
  d->ty = ty;
  c->decl = d;
  if (!name)
    number_unnamed(d, parent);
  else if (c->fn)
    dxw(d)->discriminator = local_discriminator(&c->fn->local_names, name);
  if (!inner)
    bind_decl(parent, name, d);
  if (name) {
    Decl *i = new_decl(D_TYPE, name, tok, c->scope);
    i->ty = ty;
    i->is_injected = true;
    bind_decl(c->scope, name, i);
  }
  return c;
}

// Whether the class ty is complete, after an instantiation if that is needed.
bool is_complete(Type *ty, Token *tok) {
  return ty->cls->is_complete || (ty->cls->in_template && complete_class(ty->cls, tok));
}

void require_complete(Type *ty, Token *tok) {
  Type *e = elem_type(ty);
  if (is_class(e) && e->cls->in_template && !e->cls->is_complete)
    complete_class(e->cls, tok);
  if (ty->kind == TY_VOID || (ty->kind == TY_ARRAY && ty->array_len < 0) || (is_class(e) && !e->cls->is_complete) ||
      (e->kind == TY_ENUM && !tx(e)->enum_base))
    error_tok(tok, "'%s' is an incomplete type", cxx_type_str(ty));
}

bool derived_from(CxxClass *c, CxxClass *base) {
  if (c == base)
    return true;
  if (c->in_template && !c->is_complete)
    complete_class(c, NULL);
  for (int i = 0; i < c->nbases; i++)
    if (derived_from(c->bases[i].cls, base))
      return true;
  return false;
}

typedef struct {
  Base *cur[32], *found[32];
  int n;                 // length of found, -1 none
  bool ambiguous;
} PathSearch;

// The last virtual base on the path decides which subobject it leads to.
static int subobject_start(Base **p, int n) {
  while (n > 0 && !p[n - 1]->is_virtual)
    n--;
  return n;
}

static void search_path(CxxClass *c, CxxClass *base, PathSearch *s, int depth) {
  if (c == base) {
    if (s->n < 0) {
      memcpy(s->found, s->cur, sizeof(s->cur));
      s->n = depth;
      return;
    }
    int a = subobject_start(s->found, s->n), b = subobject_start(s->cur, depth);
    bool same = a > 0 && b > 0 && s->n - a == depth - b && s->found[a - 1]->cls == s->cur[b - 1]->cls;
    for (int i = 0; same && i < depth - b; i++)
      same = s->found[a + i] == s->cur[b + i];
    if (!same)
      s->ambiguous = true;
    return;
  }
  if (depth == 32)
    return;
  for (int i = 0; i < c->nbases; i++) {
    s->cur[depth] = &c->bases[i];
    search_path(c->bases[i].cls, base, s, depth + 1);
  }
}

int base_path(CxxClass *c, CxxClass *base, Base **path, int max, bool *ambiguous) {
  PathSearch s;
  s.n = -1;
  s.ambiguous = false;
  search_path(c, base, &s, 0);
  *ambiguous = s.ambiguous;
  for (int i = 0; i < s.n && i < max; i++)
    path[i] = s.found[i];
  return s.n;
}

//
// Special member functions
//

bool is_copy_ctor(CxxFunc *fn, bool move) {
  if (!fn->is_ctor || !fn->nparams || (fn->nparams > 1 && !fn->params[1].def))
    return false;
  Type *p = fn->params[0].ty;
  return is_ref(p) && is_class(p->base) && p->base->cls == fn->cls && p->ref == (move ? 2 : 1);
}

static bool is_assignment(CxxFunc *fn, bool move) {
  if (fn->name->op != T_ASSIGN || fn->nparams != 1)
    return false;
  Type *p = fn->params[0].ty;
  if (is_class(p) && p->cls == fn->cls)
    return !move;
  return is_ref(p) && is_class(p->base) && p->base->cls == fn->cls && p->ref == (move ? 2 : 1);
}

bool is_defaultable(CxxFunc *fn) {
  if (compared_class(fn))
    return true;
  return fn->is_dtor || (fn->is_ctor && !fn->nparams) || is_copy_ctor(fn, false) || is_copy_ctor(fn, true) ||
         is_assignment(fn, false) || is_assignment(fn, true);
}

CxxFunc *find_dtor(CxxClass *c) {
  return c->dtor ? c->dtor->fn : NULL;
}

Decl *default_ctor(CxxClass *c) {
  Decl *inherited = NULL;
  for (Decl *d = c->ctors; d; d = d->next)
    if (!d->fn->is_pattern && (!d->fn->nparams || d->fn->params[0].def)) {
      if (!d->fn->inherited_from)
        return d;
      inherited = d;
    }
  return inherited;
}

static bool has_ctor_template(CxxClass *c) {
  for (Decl *d = c->ctors; d; d = d->next)
    if (d->fn->is_pattern)
      return true;
  return false;
}

// Whether a constructor, perhaps of a template, can be called without arguments.
bool constructs_empty(CxxClass *c, Token *tok) {
  return default_ctor(c) || (has_ctor_template(c) && overload(c->ctors, NULL, NULL, NULL, 0, false, tok, true));
}

// A value of the class for asking overload resolution what copies it.
static Node *sample(Type *ty, bool is_const, bool move, Token *tok) {
  Node *n = deref(num(0, pointer_to(cv_type(uncv(ty), is_const, false)), tok), tok);
  return set_cat(n, move ? CAT_XVALUE : CAT_LVALUE);
}

static Node *call_base_assign(CxxClass *b, Node *dst, Node *src, Token *tok);
static bool trivially_assignable(CxxClass *c);
static bool is_standard_layout(CxxClass *c);
static bool try_trait(int kind, Type **ty, int n, bool trivially, bool nothrow, Token *tok);

typedef enum { SM_DEFAULT, SM_COPY, SM_MOVE, SM_ASSIGN, SM_MOVE_ASSIGN, SM_DTOR } Special;

// The function that does `k` for a subobject of class b, or NULL.
static CxxFunc *chosen(CxxClass *b, Special k, bool is_const, Token *tok) {
  if (k == SM_DTOR)
    return find_dtor(b);
  if (k == SM_DEFAULT)
    return overload(b->ctors, NULL, NULL, NULL, 0, false, tok, true);
  Node *src = sample(b->ty, is_const, k == SM_MOVE || k == SM_MOVE_ASSIGN, tok);
  if (k == SM_COPY || k == SM_MOVE)
    return overload(b->ctors, NULL, NULL, &src, 1, false, tok, true);
  Decl *set = lookup_class(b, operator_name(T_ASSIGN), LK_ALL);
  return overload(set, NULL, sample(b->ty, false, false, tok), &src, 1, false, tok, true);
}

typedef struct {
  bool deleted, trivial, is_noexcept, is_constexpr;
} Verdict;

// What a defaulted special member of a class with this subobject is.
static void judge(Verdict *v, CxxClass *b, Special k, bool is_const, Token *tok) {
  bool trivial = k == SM_DEFAULT ? b->trivial_default : k == SM_COPY ? b->trivial_copy : k == SM_MOVE ? b->trivial_move
                 : k == SM_ASSIGN ? b->trivial_assign : k == SM_MOVE_ASSIGN ? b->trivial_move_assign : b->trivial_dtor;
  if (trivial && !b->has_odd_special)
    return;
  CxxFunc *f = chosen(b, k, is_const, tok);
  if (!f || f->is_deleted || !accessible(f->decl, NULL)) {
    v->deleted = true;
    return;
  }
  v->trivial &= f->is_trivial;
  v->is_noexcept &= f->ty->is_noexcept;
  v->is_constexpr &= f->is_constexpr;
}

// A reference or const member cannot be assigned.
static bool is_unassignable(Special k, Field *f) {
  Type *ty = f->member->ty;
  return (k == SM_ASSIGN || k == SM_MOVE_ASSIGN) && (is_ref(ty) || (is_const_type(ty) && !is_class(elem_type(ty))));
}

static void judge_fields(Verdict *v, CxxClass *c, Special k, bool is_const, Token *tok) {
  bool any_init = false;
  for (int i = 0; i < c->nfields; i++)
    any_init |= c->fields[i].init != NULL;
  for (int i = 0; i < c->nfields; i++) {
    Field *f = &c->fields[i];
    if (!f->decl && !f->anon)
      continue;
    Type *ty = f->member->ty;
    if (is_unassignable(k, f))
      v->deleted = true;
    if (k == SM_DEFAULT) {
      if (f->init) {
        v->trivial = false;
        v->is_noexcept = false;
        continue;
      }
      if (c->is_union && any_init)
        continue;
      if (is_ref(ty) || (is_const_type(ty) && !is_class(elem_type(ty)) && !c->is_union))
        v->deleted = true;
      else if (!is_class(elem_type(ty)))
        v->is_constexpr &= c->is_union || opt_cxx_version >= 202002;
    }
    if (k == SM_COPY && is_ref(ty) && ty->ref == 2)
      v->deleted = true;
    if (f->anon) {
      judge_fields(v, f->anon, k, is_const, tok);
      continue;
    }
    Type *e = elem_type(ty);
    if (!is_class(e))
      continue;
    Verdict one = {.trivial = true, .is_noexcept = true, .is_constexpr = true};
    judge(&one, e->cls, k, (is_const || e->is_const) && !f->is_mutable, tok);
    if (c->is_union && (!one.trivial || one.deleted)) {
      v->deleted = true;       // the class would have to know which member is there
      continue;
    }
    v->deleted |= one.deleted;
    v->trivial &= one.trivial;
    v->is_noexcept &= one.is_noexcept;
    v->is_constexpr &= one.is_constexpr;
  }
}

static Verdict judge_class(CxxClass *c, Special k, bool is_const, Token *tok) {
  Verdict v = {.trivial = true, .is_noexcept = true, .is_constexpr = true};
  Cx saved = cx;
  cx.scope = c->scope;
  cx.uneval++;
  for (int i = 0; i < c->nbases; i++)
    judge(&v, c->bases[i].cls, k, is_const, tok);
  for (int i = 0; i < c->nvbases; i++)
    judge(&v, c->vbases[i].cls, k, is_const, tok);
  judge_fields(&v, c, k, is_const, tok);
  if (k != SM_DTOR && k != SM_ASSIGN && k != SM_MOVE_ASSIGN)      // a constructor needs the destructors of the parts
    for (int i = 0; i < c->nbases; i++) {
      CxxFunc *d = find_dtor(c->bases[i].cls);
      v.deleted |= d && (d->is_deleted || !accessible(d->decl, NULL));
    }
  cx = saved;
  if (c->is_dynamic && k != SM_DTOR)
    v.trivial = false;
  if (k == SM_DTOR && find_dtor(c) && find_dtor(c)->is_virtual)
    v.trivial = false;
  if (c->nvbases)
    v.is_constexpr = false;
  return v;
}

static CxxFunc *implicit_member(CxxClass *c, Special k, bool is_const) {
  Name *name = k == SM_ASSIGN || k == SM_MOVE_ASSIGN ? operator_name(T_ASSIGN) : c->name;
  Type *ret = k == SM_ASSIGN || k == SM_MOVE_ASSIGN ? ref_to(c->ty, 1) : ty_void;
  Type *ty = func_type(ret);
  CxxFunc *fn = new_function(name, c->tok, c->scope, ty);
  if (k != SM_DEFAULT && k != SM_DTOR) {
    fn->params = arena_alloc(sizeof(Param));
    fn->nparams = 1;
    fn->params[0].ty = ref_to(cv_type(c->ty, is_const, false), k == SM_MOVE || k == SM_MOVE_ASSIGN ? 2 : 1);
    ty->params = copy_type(fn->params[0].ty);
  }
  fn->is_ctor = k == SM_DEFAULT || k == SM_COPY || k == SM_MOVE;
  fn->is_dtor = k == SM_DTOR;
  fn->is_implicit = fn->is_defaulted = fn->is_defined = fn->is_inline = true;
  fn->is_internal = c->is_internal;
  add_function(c->scope, fn);
  return fn;
}

static void apply_verdict(CxxFunc *fn, Verdict v) {
  fn->is_deleted |= v.deleted;
  if (fn->is_deleted)
    fn->is_defined = false;
  fn->is_trivial = v.trivial && !fn->is_user_provided;
  if (!fn->is_user_provided)
    fn->ty->is_noexcept |= v.is_noexcept;
  fn->is_constexpr |= v.is_constexpr && !fn->is_dtor;
}

// Whether the implicit copy operation can take a const object: every part's
// can.
static bool copies_const(CxxClass *c, Special k) {
  bool ok = true;
  Cx saved = cx;
  cx.uneval++;
  cx.scope = c->scope;
  for (int i = 0; i < c->nbases && ok; i++) {
    CxxClass *b = c->bases[i].cls;
    if (b->has_odd_special)
      ok = chosen(b, k, true, c->tok) || !chosen(b, k, false, c->tok);
  }
  for (int i = 0; i < c->nfields && ok; i++) {
    Type *e = elem_type(c->fields[i].member->ty);
    if (is_class(e) && e->cls->has_odd_special)
      ok = chosen(e->cls, k, true, c->tok) || !chosen(e->cls, k, false, c->tok);
  }
  cx = saved;
  return ok;
}

static void declare_special(CxxClass *c) {
  bool copy = false, move = false, assign = false, move_assign = false, dtor = c->dtor != NULL, any_ctor = c->ctors != NULL;
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *f = c->funcs[i];
    if (f->inherited_from)
      continue;
    c->has_direct_ctor |= f->is_ctor;
    copy |= is_copy_ctor(f, false);
    move |= is_copy_ctor(f, true);
    assign |= is_assignment(f, false);
    move_assign |= is_assignment(f, true);
  }
  for (Decl *d = c->ctors; d; d = d->next)
    c->has_direct_ctor |= d->fn->is_pattern && !d->fn->is_inherited;
  c->has_user_ctor = any_ctor;
  Token *tok = c->tok;
  if (!c->has_direct_ctor)
    implicit_member(c, SM_DEFAULT, false);
  if (!dtor)
    implicit_member(c, SM_DTOR, false);
  for (int i = 0; i < c->nfuncs; i++)
    if (c->funcs[i]->is_dtor) {
      CxxFunc *f = c->funcs[i];
      for (int b = 0; b < c->nbases; b++)
        f->is_virtual |= find_dtor(c->bases[b].cls)->is_virtual;
      if (!f->is_user_provided && !f->is_deleted && f->is_defined)
        apply_verdict(f, judge_class(c, SM_DTOR, false, tok));
      if (!f->has_noexcept_spec)
        f->ty->is_noexcept = judge_class(c, SM_DTOR, false, tok).is_noexcept;
    }
  if (!copy) {
    CxxFunc *f = implicit_member(c, SM_COPY, copies_const(c, SM_COPY));
    f->is_deleted = move || move_assign;
  }
  if (!assign) {
    CxxFunc *f = implicit_member(c, SM_ASSIGN, copies_const(c, SM_ASSIGN));
    f->is_deleted = move || move_assign;
  }
  if (!copy && !move && !assign && !move_assign && !dtor) {
    Verdict v = judge_class(c, SM_MOVE, false, tok);
    if (!v.deleted)
      implicit_member(c, SM_MOVE, false);
    v = judge_class(c, SM_MOVE_ASSIGN, false, tok);
    if (!v.deleted)
      implicit_member(c, SM_MOVE_ASSIGN, false);
  }
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *f = c->funcs[i];
    if (!f->is_defaulted || f->is_user_provided || f->is_dtor)
      continue;
    Special k = is_copy_ctor(f, false) ? SM_COPY : is_copy_ctor(f, true) ? SM_MOVE : is_assignment(f, false) ? SM_ASSIGN
                : is_assignment(f, true) ? SM_MOVE_ASSIGN : SM_DEFAULT;
    if (k == SM_DEFAULT && !f->is_ctor)
      continue;                        // a comparison: see comparison_exists
    bool is_const = f->nparams && nonref(f->params[0].ty)->is_const;
    Verdict v = judge_class(c, k, is_const, tok);
    apply_verdict(f, v);
  }

  c->trivial_default = c->trivial_copy = c->trivial_move = c->trivial_assign = c->trivial_move_assign = true;
  c->has_odd_special = false;
  bool ok_default = false, any_copy = false, bad_copy = false, bad_move = false;
  bool saw_move = false, saw_move_assign = false;
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *f = c->funcs[i];
    bool cc = is_copy_ctor(f, false), mc = is_copy_ctor(f, true), ca = is_assignment(f, false), ma = is_assignment(f, true);
    bool plain = f->is_trivial && !f->is_deleted && f->decl->access == AC_PUBLIC;
    if (f->is_ctor && !f->nparams) {
      ok_default = plain;
      c->has_odd_special |= !plain;
    }
    if (cc || mc) {
      bad_copy |= cc && !plain;
      bad_move |= mc && !plain;
      saw_move |= mc;
      any_copy |= !f->is_deleted;
      c->by_address |= !f->is_deleted && !f->is_trivial;
    }
    c->trivial_assign &= !ca || plain;
    c->trivial_move_assign &= !ma || plain;
    saw_move_assign |= ma;
    c->has_odd_special |= (cc || mc || ca || ma || f->is_dtor) && !plain;
  }
  c->trivial_default = ok_default;
  c->trivial_copy = !bad_copy;
  c->trivial_move = saw_move ? !bad_move : !bad_copy;
  if (!saw_move_assign)
    c->trivial_move_assign = c->trivial_assign;
  CxxFunc *d = find_dtor(c);
  c->trivial_dtor = d->is_trivial;
  c->by_address |= !c->trivial_dtor || !any_copy;
}

//
// Overriding
//

bool same_signature(CxxFunc *a, CxxFunc *b) {
  if (a->is_dtor || b->is_dtor)
    return a->is_dtor && b->is_dtor;
  if (a->is_conversion != b->is_conversion || a->name != b->name)
    return false;
  if (a->is_conversion && !same_type(a->ty->return_ty, b->ty->return_ty))
    return false;
  return same_params(a->ty, b->ty) && a->ty->is_const == b->ty->is_const && a->ty->is_volatile == b->ty->is_volatile &&
         a->ty->ref == b->ty->ref;
}

// Calls check for each virtual function of c's bases that fn overrides.
static bool find_overridden(CxxClass *c, CxxFunc *fn, bool (*check)(CxxFunc *, CxxFunc *)) {
  bool any = false;
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (!b->is_dynamic)
      continue;
    bool here = false;
    if (fn->is_dtor) {
      here = find_dtor(b)->is_virtual && check(find_dtor(b), fn);
    } else {
      for (Decl *d = declared_here(b->scope, fn->name); d && d->kind == D_FUNC; d = d->next)
        if (d->fn->cls == b && d->fn->is_virtual && same_signature(d->fn, fn))
          here |= check(d->fn, fn);
    }
    any |= here;
    if (!here)
      any |= find_overridden(b, fn, check);
  }
  return any;
}

// The class whose object the covariant return type points to.
static CxxClass *return_class(CxxFunc *fn) {
  Type *t = fn->ty->return_ty;
  return t->kind == TY_PTR && is_class(t->base) ? t->base->cls : NULL;
}

static bool check_override(CxxFunc *base, CxxFunc *fn) {
  if (base->is_final)
    error_tok(fn->tok, "'%s' overrides the final function '%s'", func_str(fn), func_str(base));
  if (!fn->is_dtor && !same_type(base->ty->return_ty, fn->ty->return_ty)) {
    CxxClass *a = return_class(base), *b = return_class(fn);
    bool ambiguous = false;
    Base *path[32];
    if (!a || !b || base->ty->return_ty->ref != fn->ty->return_ty->ref || !derived_from(b, a) ||
        base_path(b, a, path, 32, &ambiguous) < 0 || ambiguous)
      error_tok(fn->tok, "the return type of '%s' does not fit that of '%s'", func_str(fn), func_str(base));
  }
  return true;
}

static void find_virtuals(CxxClass *c) {
  for (int i = 0; i < c->nbases; i++)
    c->is_dynamic |= c->bases[i].is_virtual || c->bases[i].cls->is_dynamic;
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *fn = c->funcs[i];
    if (fn->is_ctor || fn->is_static)
      continue;
    bool overrides = c->is_dynamic && find_overridden(c, fn, check_override);
    if (fn->is_override && !overrides)
      error_tok(fn->tok, "'%s' is marked 'override' but overrides nothing", func_str(fn));
    fn->is_virtual |= overrides;
    if ((fn->is_final || fn->is_pure) && !fn->is_virtual)
      error_tok(fn->tok, "'%s' is not virtual", func_str(fn));
    if (fn->is_virtual && c->is_union)
      error_tok(fn->tok, "a union cannot have virtual functions");
    c->is_dynamic |= fn->is_virtual;
  }
}

//
// Layout
//

// Where the empty subobjects are: two of one type may not share an address.
typedef struct {
  CxxClass **cls;
  int64_t *off;
  int n, cap;
} Empties;

static void note_empty(Empties *e, CxxClass *c, int64_t off) {
  if (e->n == e->cap) {
    e->cap = e->cap ? e->cap * 2 : 8;
    e->cls = realloc(e->cls, e->cap * sizeof(CxxClass *));
    e->off = realloc(e->off, e->cap * sizeof(int64_t));
  }
  e->cls[e->n] = c;
  e->off[e->n++] = off;
}

typedef bool (*EmptyVisit)(Empties *, CxxClass *, int64_t);

static bool visit_empty_type(Empties *e, Type *ty, int64_t off, EmptyVisit f);

// Calls f for each empty subobject of c at off, until one call returns true.
static bool visit_empties(Empties *e, CxxClass *c, int64_t off, bool whole, EmptyVisit f) {
  if (!c->has_empty_part)
    return false;
  if (c->is_empty && f(e, c, off))
    return true;
  for (int i = 0; i < c->nbases; i++)
    if (!c->bases[i].is_virtual && visit_empties(e, c->bases[i].cls, off + c->bases[i].offset, false, f))
      return true;
  for (int i = 0; i < c->nvbases && whole; i++)
    if (visit_empties(e, c->vbases[i].cls, off + c->vbases[i].offset, false, f))
      return true;
  for (int i = 0; i < c->nfields; i++)
    if (visit_empty_type(e, c->fields[i].member->ty, off + c->fields[i].member->offset, f))
      return true;
  return false;
}

static bool visit_empty_type(Empties *e, Type *ty, int64_t off, EmptyVisit f) {
  Type *el = elem_type(ty);
  if (!is_class(el) || !el->cls->has_empty_part)
    return false;
  for (int64_t o = 0; o < ty->size; o += el->size)
    if (visit_empties(e, el->cls, off + o, true, f))
      return true;
  return false;
}

static bool conflicts(Empties *e, CxxClass *c, int64_t off) {
  for (int i = 0; i < e->n; i++)
    if (e->cls[i] == c && e->off[i] == off)
      return true;
  return false;
}

static bool record(Empties *e, CxxClass *c, int64_t off) {
  note_empty(e, c, off);
  return false;
}

typedef struct {
  CxxClass *c;
  Empties empties;
  int64_t size, dsize;      // bytes
  int64_t align;
  Member **tail;
  int idx;
  bool ms;                  // Microsoft's layout of bit-fields
  BitUnit unit;
} Layout;

// The alignment of the base b in c: #pragma pack limits it, `packed` does not.
static int64_t base_align(CxxClass *c, CxxClass *b) {
  return c->pack ? MIN(b->nvalign, c->pack) : b->nvalign;
}

static Member *base_member(Layout *l, CxxClass *b, int64_t off, Token *tok) {
  Member *m = xcalloc(1, sizeof(Member));
  m->ty = b->ty;
  m->tok = tok;
  m->align = base_align(l->c, b);
  m->offset = off;
  m->idx = l->idx++;
  *l->tail = m;
  l->tail = &m->next;
  return m;
}

static int64_t place_base(Layout *l, CxxClass *b, int64_t at) {
  int64_t off, align = base_align(l->c, b);
  if (b->is_empty) {
    off = 0;
    if (visit_empties(&l->empties, b, 0, false, conflicts)) {
      off = align_to(l->dsize, align);
      while (visit_empties(&l->empties, b, off, false, conflicts))
        off += align;
    }
    l->size = MAX(l->size, off + b->ty->size);
  } else {
    off = at >= 0 ? at : align_to(l->dsize, align);
    while (visit_empties(&l->empties, b, off, false, conflicts))
      off += align;
    l->dsize = off + b->nvsize;
    l->size = MAX(l->size, l->dsize);
  }
  l->align = MAX(l->align, align);
  visit_empties(&l->empties, b, off, false, record);
  return off;
}

static void add_vbase(CxxClass *c, CxxClass *b) {
  for (int i = 0; i < c->nvbases; i++)
    if (c->vbases[i].cls == b)
      return;
  c->vbases = realloc(c->vbases, sizeof(VBase) * (c->nvbases + 1));
  c->vbases[c->nvbases++] = (VBase){.cls = b};
}

// The virtual bases in the order of the inheritance graph.
static void collect_vbases(CxxClass *c, CxxClass *from) {
  for (int i = 0; i < from->nbases; i++) {
    if (from->bases[i].is_virtual)
      add_vbase(c, from->bases[i].cls);
    collect_vbases(c, from->bases[i].cls);
  }
}

// The order in which they are constructed: each after its own bases.
static void order_vbases(CxxClass *c, CxxClass *from, int *n) {
  for (int i = 0; i < from->nbases; i++) {
    CxxClass *b = from->bases[i].cls;
    if (b->nvbases)
      order_vbases(c, b, n);
    if (!from->bases[i].is_virtual)
      continue;
    int k = 0, j = 0;
    while (c->vbases[k].cls != b)
      k++;
    while (j < *n && c->vorder[j] != k)
      j++;
    if (j == *n)
      c->vorder[(*n)++] = k;
  }
}

static bool nearly_empty(CxxClass *c) {
  return c->is_dynamic && c->nvsize == ty_uintptr->size && c->is_nearly_empty;
}

static bool is_indirect_primary(CxxClass *c, CxxClass *vb) {
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if ((b->primary_virtual && b->primary == vb) || is_indirect_primary(b, vb))
      return true;
  }
  return false;
}

// Gives the virtual bases that are the primary base of a part of c, whose
// place is known, that part's place. Returns whether it found one.
static bool claim_primaries(CxxClass *c, CxxClass *part, int64_t off) {
  bool any = false;
  for (int i = 0; i < part->nbases; i++) {
    CxxClass *b = part->bases[i].cls;
    int64_t at = off + part->bases[i].offset;
    if (part->bases[i].is_virtual) {
      VBase *v = c->vbases;
      while (v->cls != b)
        v++;
      if (!v->is_placed)
        continue;
      at = v->offset;
    }
    if (b->primary_virtual)
      for (int k = 0; k < c->nvbases; k++)
        if (c->vbases[k].cls == b->primary && !c->vbases[k].is_placed) {
          c->vbases[k].offset = at;
          c->vbases[k].is_placed = any = true;
        }
    any |= claim_primaries(c, b, at);
  }
  return any;
}

static void choose_primary(CxxClass *c) {
  for (int i = 0; i < c->nbases; i++)
    if (!c->bases[i].is_virtual && c->bases[i].cls->is_dynamic) {
      c->primary = c->bases[i].cls;
      return;
    }
  CxxClass *first = NULL;
  for (int i = 0; i < c->nvbases; i++) {
    CxxClass *b = c->vbases[i].cls;
    if (!nearly_empty(b))
      continue;
    if (!first)
      first = b;
    if (!is_indirect_primary(c, b)) {
      first = b;
      break;
    }
  }
  if (first) {
    c->primary = first;
    c->primary_virtual = true;
  }
}

static void place_field(Layout *l, Field *f, int64_t *bits) {
  CxxClass *c = l->c;
  Member *m = f->member;
  Type *ty = m->ty;
  bool packed = c->packed || m->is_packed_member;
  int64_t align = MAX(ty->align, 1), want = m->align;
  if (packed)
    align = 1;
  align = MAX(align, want);
  if (c->pack && align > c->pack)
    align = c->pack;
  // (Like GCC, an empty member that takes no room does not end a unit.)
  if (!m->is_bitfield && !(f->is_overlapping && ty->cls->is_empty))
    l->unit.size = 0;
  if (m->is_bitfield) {
    int64_t unit = (int64_t)ty->size * 8, width = m->bit_width;
    bool ms = l->ms && !c->is_union;
    if (ms && !place_ms_bitfield(&l->unit, m, width, packed, c->pack, bits, &l->align)) {
      m->offset = *bits / 8;
      f->is_absent = true;
      return;
    }
    if (width == 0) {
      if (!c->is_union)
        *bits = align_to(*bits, l->ms ? unit : MAX(unit, want * 8));
      if (target.arch == ARCH_ARM64 && !l->ms)
        l->align = MAX(l->align, MAX(want, ty->align));
      m->offset = *bits / 8;
      f->is_absent = true;
      return;
    }
    int64_t extra = MAX(0, width - unit);     // wider than its type: the rest is padding
    int64_t at = c->is_union ? 0 : *bits;
    m->bit_width = MIN(width, ty->kind == TY_BOOL ? 1 : unit);
    if (want && !ms)
      at = align_to(at, (c->pack ? MIN(want, c->pack) : want) * 8);
    if (ms) {
      // it has its place
    } else if (packed || c->pack) {
      m->offset = at / 8;
      m->bit_offset = at % 8;
    } else {
      if (at % unit + MIN(width, unit) > unit)
        at = align_to(at, unit);
      m->offset = at / unit * (unit / 8);
      m->bit_offset = at % unit;
    }
    at += MIN(width, unit) + extra;
    if (!ms)
      *bits = c->is_union ? MAX(*bits, at) : at;
    m->align = l->ms ? align : bitfield_align(ty, want, packed, c->pack);
    if (l->ms ? !ms && !packed : f->decl || target.arch == ARCH_ARM64)
      l->align = MAX(l->align, m->align);
  } else if (f->is_overlapping) {
    CxxClass *e = ty->cls;
    int64_t used = e->is_empty && l->unit.size ? l->unit.next : *bits;
    int64_t end = (used + 7) / 8, off = e->is_empty ? 0 : align_to(end, align);
    if (e->is_empty && visit_empties(&l->empties, e, 0, true, conflicts))
      off = align_to(end, align);
    while (visit_empties(&l->empties, e, off, true, conflicts))
      off += align;
    visit_empties(&l->empties, e, off, true, record);
    m->offset = off;
    m->align = align;
    if (!e->is_empty)
      *bits = (off + e->dsize) * 8;
    l->size = MAX(l->size, off + ty->size);
    l->align = MAX(l->align, align);
  } else {
    int64_t off = c->is_union ? 0 : align_to((*bits + 7) / 8, align);
    while (!c->is_union && visit_empty_type(&l->empties, ty, off, conflicts))
      off += align;
    visit_empty_type(&l->empties, ty, off, record);
    m->offset = off;
    m->align = align;
    int64_t end = (off + MAX(ty->size, 0)) * 8;
    *bits = c->is_union ? MAX(*bits, end) : end;
    l->align = MAX(l->align, align);
  }
  m->idx = l->idx++;
  *l->tail = m;
  l->tail = &m->next;
}

// The ABI's "POD for the purposes of layout": what C++03 calls a POD.
static bool layout_pod(CxxClass *c) {
  if (c->nbases || c->is_dynamic || has_ctor_template(c))
    return false;
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *f = c->funcs[i];
    if (f->is_ctor && !f->is_implicit && (f->is_user_provided || f->is_explicit))
      return false;
    if (f->is_dtor && !f->is_trivial)
      return false;
    if (is_assignment(f, false) && f->is_user_provided)
      return false;
  }
  for (int i = 0; i < c->nfields; i++) {
    Field *f = &c->fields[i];
    Type *e = elem_type(f->member->ty);
    if ((f->decl && f->decl->access != AC_PUBLIC) || is_ref(f->member->ty) || (is_class(e) && !e->cls->is_pod))
      return false;
  }
  return true;
}

static void complete_type(CxxClass *c, Layout *l) {
  Type *ty = c->ty;
  ty->array_len = 0;
  ty->size = c->ty->size;
  ty->align = l->align;
  ty->is_packed = c->packed;
  for (Member *m = ty->members; m; m = m->next)
    if (m->is_bitfield)
      m->bf_unit = bitfield_unit(m, ty->size);
  complete_copies(ty);
}

// int a[0], an extension: a class with nothing else has the size 0.
static bool has_zero_array(CxxClass *c) {
  for (int i = 0; i < c->nfields; i++)
    if (c->fields[i].member->ty->kind == TY_ARRAY && !c->fields[i].member->ty->size)
      return true;
  return false;
}

// The offset of a member of a class whose definition is being read: what
// follows does not change it, unless that gives the class a vptr.
bool early_offset(CxxClass *c, Member *m, int64_t *off) {
  if (!c->is_parsing)
    return false;
  for (int i = 0; i < c->nbases; i++)
    if (c->bases[i].is_virtual || c->bases[i].cls->is_dynamic)
      return false;
  for (int i = 0; i < c->nfuncs; i++)
    if (c->funcs[i]->is_virtual)
      return false;
  CxxClass part = *c;
  Member *members = NULL;
  Layout l = {.c = &part, .align = 1, .ms = ms_bitfields(c->bit_layout), .tail = &members};
  for (int i = 0; i < c->nbases; i++)
    place_base(&l, c->bases[i].cls, -1);
  int64_t bits = l.dsize * 8;
  for (int i = 0; i < c->nfields; i++) {
    Field f = c->fields[i];
    Member copy = *f.member;
    f.member = &copy;
    place_field(&l, &f, &bits);
    l.tail = &members;
    if (c->fields[i].member == m) {
      *off = copy.offset;
      c->has_early_offset = true;
      return true;
    }
  }
  return false;
}

void layout_class(CxxClass *c) {
  Token *tok = c->tok;
  c->ty->is_packed = c->packed;
  Layout l = {.c = c, .align = 1, .ms = ms_bitfields(c->bit_layout)};
  l.tail = &c->ty->members;

  collect_vbases(c, c);
  int nordered = 0;
  c->vorder = xcalloc(c->nvbases + 1, sizeof(int));
  order_vbases(c, c, &nordered);
  find_virtuals(c);

  // Properties that depend only on the parts.
  bool empty = !c->is_dynamic;
  for (int i = 0; i < c->nbases; i++) {
    empty &= c->bases[i].cls->is_empty;
    c->has_empty_part |= c->bases[i].cls->has_empty_part;
    c->has_member_ptr |= c->bases[i].cls->has_member_ptr;
  }
  for (int i = 0; i < c->nfields; i++) {
    Field *f = &c->fields[i];
    Type *e = elem_type(f->member->ty);
    if (!(f->member->is_bitfield && f->member->bit_width == 0) && !(f->is_overlapping && e->cls->is_empty))
      empty = false;
    c->has_empty_part |= is_class(e) && e->cls->has_empty_part;
    c->has_member_ptr |= (e->mclass && e->base->kind != TY_FUNC) || (is_class(e) && e->cls->has_member_ptr);
    if (f->member->ty->kind == TY_ARRAY && f->member->ty->array_len < 0 && i != c->nfields - 1)
      error_tok(f->member->tok, "a flexible array member must be the last one");
  }
  c->is_empty = empty;
  c->has_empty_part |= empty;

  if (c->is_dynamic && c->has_early_offset)
    error_tok(tok, "a pointer to a member of '%s' was made before its virtual functions were known", cxx_type_str(c->ty));
  if (c->is_dynamic) {
    choose_primary(c);
    if (!c->primary) {
      c->has_vptr = true;
      Member *m = xcalloc(1, sizeof(Member));
      m->ty = pointer_to(ty_void);
      m->tok = tok;
      m->align = c->packed ? 1 : c->pack ? MIN(m->ty->align, c->pack) : m->ty->align;
      m->idx = l.idx++;
      *l.tail = m;
      l.tail = &m->next;
      l.size = l.dsize = m->ty->size;
      l.align = m->align;
    } else {
      int64_t off = place_base(&l, c->primary, 0);
      Member *m = base_member(&l, c->primary, off, tok);
      if (c->primary_virtual) {
        for (int i = 0; i < c->nvbases; i++)
          if (c->vbases[i].cls == c->primary)
            c->vbases[i].is_placed = true;
      } else {
        for (int i = 0; i < c->nbases; i++)
          if (c->bases[i].cls == c->primary) {
            c->bases[i].member = m;
            c->bases[i].offset = off;
          }
      }
    }
  }
  bool nearly = c->is_dynamic;
  for (int i = 0; i < c->nbases; i++) {
    Base *b = &c->bases[i];
    if (b->is_virtual || b->cls == c->primary) {
      if (!b->is_virtual && !b->cls->is_nearly_empty)
        nearly = false;
      continue;
    }
    b->offset = place_base(&l, b->cls, -1);
    if (!b->cls->is_empty) {
      b->member = base_member(&l, b->cls, b->offset, b->tok);
      nearly = false;
    }
  }
  int64_t bits = l.dsize * 8;
  for (int i = 0; i < c->nfields; i++) {
    place_field(&l, &c->fields[i], &bits);
    if (!c->fields[i].is_absent)
      nearly = false;
  }
  l.dsize = (bits + 7) / 8;
  l.size = MAX(l.size, l.dsize);
  l.align = MAX(l.align, c->align);
  c->is_nearly_empty = nearly;
  c->nvsize = l.dsize;
  c->nvalign = l.align;
  if (!c->nvbases)
    l.size = align_to(l.size, l.align);

  for (int i = 0; i < c->nvbases; i++) {
    VBase *v = &c->vbases[i];
    if (v->is_placed)
      continue;
    // One that is the primary base of another subobject lies there.
    if (is_indirect_primary(c, v->cls))
      continue;
    v->offset = place_base(&l, v->cls, -1);
    v->is_placed = true;
    if (!v->cls->is_empty)
      base_member(&l, v->cls, v->offset, tok);
  }
  while (claim_primaries(c, c, 0))
    ;
  l.size = align_to(MAX(l.size, l.dsize), l.align);
  if (l.size < 1 && !has_zero_array(c))
    l.size = l.align;
  c->ty->size = l.size;
  c->dsize = l.dsize;
  complete_type(c, &l);
  c->is_complete = true;

  assign_vtable_slots(c);
  declare_special(c);
  add_implicit_virtuals(c);
  c->is_pod = layout_pod(c);
  if (c->is_pod) {
    c->nvsize = c->dsize = l.size;
  } else if (!c->is_empty && MIN(c->dsize, c->nvsize) < l.size) {
    // What a copy may touch: the object could be a base.
    int64_t n = c->nvbases ? l.size : c->dsize;
    if (n < l.size) {
      Type *t = struct_type();
      Member *m = xcalloc(1, sizeof(Member));
      m->ty = array_of(ty_uchar, n);
      m->align = 1;
      t->members = m;
      t->size = n;
      t->align = l.align;
      c->base_ty = t;
    }
  }

  bool templates = has_ctor_template(c);
  c->is_aggregate = !templates && !c->has_user_ctor && !c->is_dynamic && !c->nvbases;
  for (int i = 0; i < c->nfuncs; i++)
    if (c->funcs[i]->inherited_from || (c->funcs[i]->is_ctor && !c->funcs[i]->is_implicit && opt_cxx_version >= 202002))
      c->is_aggregate = false;
  if (c->has_direct_ctor && opt_cxx_version < 202002) {
    bool provided = templates;
    for (int i = 0; i < c->nfuncs; i++)
      provided |= c->funcs[i]->is_ctor && !c->funcs[i]->is_implicit && (c->funcs[i]->is_user_provided || c->funcs[i]->is_explicit);
    c->is_aggregate = !provided && !c->is_dynamic;
  }
  for (int i = 0; i < c->nbases; i++)
    if (c->bases[i].access != AC_PUBLIC || opt_cxx_version < 201703 || c->bases[i].is_virtual)
      c->is_aggregate = false;
  for (int i = 0; i < c->nfields; i++) {
    Field *f = &c->fields[i];
    if ((f->decl && f->decl->access != AC_PUBLIC) || (f->init && opt_cxx_version < 201402))
      c->is_aggregate = false;
  }
  find_abstract(c);
}

//
// Constructors and destructors
//

// The function's object for a whole object: the one for bases does as well if
// there are no virtual bases.
Obj *ctor_obj(CxxFunc *fn) {
  fn->for_whole = true;
  return fn->cls->nvbases ? variant_obj(fn, "C1") : func_obj(fn);
}

// kind 0: D0, deleting; 1: D1, whole object; 2: D2, base.
Obj *dtor_obj(CxxFunc *fn, int kind) {
  if (!kind)
    return variant_obj(fn, "D0");
  fn->for_whole |= kind == 1;
  fn->for_base |= kind == 2;
  return kind == 1 && fn->cls->nvbases ? variant_obj(fn, "D1") : func_obj(fn);
}

static Node *self(Token *tok) {
  Node *n = var_node(cx.this_obj, tok);
  n->ty = pointer_to(cx.this_cls->ty);
  return deref(n, tok);
}

static void emit_expr(Node *e, Token *tok) {
  e = finish_expr(e);
  if (e)
    push(expr_stmt(e, tok));
}

typedef struct MemInit MemInit;
struct MemInit {
  MemInit *next;
  Scope *scope;            // element of an expansion: with its packs
  Token *tok;            // the name
  Token *args;           // '(' or '{'
  CxxClass *base;
  Decl *field;
  bool used;
};

static MemInit *parse_mem_init(Token **rest, Token *tok, CxxClass *c, MemInit *before) {
  MemInit *m = xcalloc(1, sizeof(MemInit));
  m->tok = tok;
  Decl *d = tok->kind == TK_IDENT && !is(tok->next, T_SCOPE) && !is(tok->next, T_LT) ?
            lookup_here(c->scope, name_of(tok), LK_ALL) : NULL;
  if (d && real_decl(d)->kind == D_FIELD) {
    m->field = d;
    tok = tok->next;
  } else {
    Type *ty = try_type_specifier(&tok, tok);
    if (!ty || !is_class(ty))
      error_tok(m->tok, "'%.*s' is not a member or base", m->tok->len, m->tok->loc);
    m->base = ty->cls;
  }
  if (!is(tok, T_LPAREN) && !is(tok, T_LBRACE))
    error_tok(tok, "expected '(' or '{'");
  m->args = tok;
  for (MemInit *o = before; o; o = o->next)
    if ((m->base && o->base == m->base) || (m->field && o->field == m->field))
      error_tok(m->tok, "more than one initializer for '%.*s'", m->tok->len, m->tok->loc);
  *rest = skip_balanced(tok);
  return m;
}

static MemInit *parse_mem_inits(Token **rest, Token *tok, CxxClass *c) {
  MemInit head = {0}, *cur = &head;
  if (!is(tok, T_COLON)) {
    *rest = tok;
    return NULL;
  }
  do {
    tok = tok->next;
    Token *end = NULL;                 // of an expansion
    if (cx.scope->has_packs) {
      end = after_name(tok);
      end = is(end, T_LPAREN) || is(end, T_LBRACE) ? skip_balanced(end) : NULL;
    }
    if (end && is(end, T_ELLIPSIS)) {
      Expansion x;
      expand_range(&x, tok, end);
      x.end = end->next;
      while (next_element(&x)) {
        cur = cur->next = parse_mem_init(&end, tok, c, head.next);
        cur->scope = cx.scope;
      }
      tok = x.end;
    } else {
      cur = cur->next = parse_mem_init(&tok, tok, c, head.next);
    }
  } while (is(tok, T_COMMA));
  for (MemInit *m = head.next; m; m = m->next)
    number_closures(m->args, skip_balanced(m->args));
  *rest = tok;
  return head.next;
}

// Whether a function returns the object that init makes: it could write to the
// padding at its end, where something else is if the object is a base.
static bool is_returned(Node *init) {
  while (init && init->kind == ND_COMMA)
    init = init->rhs;
  return init && (init->kind == ND_ASSIGN || (init->kind == ND_FUNCALL && init->lhs->ty->is_sret));
}

// Calls a constructor of base b for the subobject.
static Node *construct_base(CxxClass *b, Node *dst, Node **args, int n, bool braced, Token *tok) {
  Node *src = n == 1 ? args[0] : NULL;
  if (braced && b->is_aggregate) {
    Node *list = new_node(ND_CXX_LIST, tok);
    list->ty = ty_void;
    list->cxx = xcalloc(1, sizeof(CxxInfo));
    list->cxx->elems = args;
    list->cxx->n = n;
    return init_list(dst, b->ty, list, false, tok);
  }
  if (src && src->kind == ND_CXX_PRV && src->ty->cls == b && !b->nvbases &&
      (b->dsize == b->ty->size || !is_returned(src->cxx->init)))
    return init_from_prvalue(dst, src);
  if (!b->ctors)
    return NULL;
  CxxFunc *f = overload(b->ctors, NULL, NULL, args, n, false, tok, false);
  if (n == 0 && f->is_trivial && !f->is_deleted)
    return braced ? zero_object(dst, tok) : NULL;
  return construct(dst, f, args, n, true, tok);
}

static Node *init_base(CxxClass *b, Node *dst, MemInit *list, Token *tok) {
  MemInit *m = list;
  while (m && m->base != b)
    m = m->next;
  if (!m)
    return construct_base(b, dst, NULL, 0, false, tok);
  m->used = true;
  Node **args;
  Token *end;
  Scope *saved = cx.scope;
  if (m->scope)
    cx.scope = m->scope;
  int n = parse_args(&end, m->args, &args);
  cx.scope = saved;
  if (n == 0 && b->trivial_default)
    return zero_object(dst, m->tok);
  return construct_base(b, dst, args, n, is(m->args, T_LBRACE), m->tok);
}

static Node *run_mem_init(MemInit *m, Node *dst, Type *ty) {
  Node **args;
  Token *end;
  m->used = true;
  cx.in_ctor_init++;
  Node *r;
  if (is(m->args, T_LBRACE)) {
    r = init_list(dst, ty, braced_list(&end, m->args), false, m->tok);
  } else {
    int n = parse_args(&end, m->args, &args);
    r = init_direct(dst, ty, args, n, m->tok);
  }
  cx.in_ctor_init--;
  return r;
}

// Whether some initializer names a member inside the anonymous union a.
static MemInit *init_inside(MemInit *list, CxxClass *a) {
  for (MemInit *m = list; m; m = m->next)
    if (m->field)
      for (Decl *d = m->field; d; d = dx(d)->inner)
        if (d->scope->cls == a)
          return m;
  return NULL;
}

static bool names_field(MemInit *m, Decl *field) {
  Decl *d = m->field;
  while (d && dx(d)->inner)
    d = dx(d)->inner;
  return d == field;
}

// A base or member that a constructor has finished: from here on an exception
// destroys it.
static void built(Node *obj, Type *ty, CleanupKind kind, Token *tok) {
  if (needs_destroy(ty) && !is_ref(ty) && unwinding())
    push_cleanup(kind, obj, uncv(ty), NULL, tok)->only_unwind = true;
}

// Initializes the members of c, whose object is obj.
static void init_fields(CxxClass *c, Node *obj, MemInit *list, Token *tok) {
  bool done = false;
  if (c->is_union) {
    for (int i = 0; i < c->nfields && !done; i++)
      for (MemInit *m = list; m && !done; m = m->next)
        done = m->field && c->fields[i].decl && names_field(m, c->fields[i].decl);
  }
  bool named = done;
  for (int i = 0; i < c->nfields; i++) {
    Field *f = &c->fields[i];
    if (!f->decl && !f->anon)
      continue;
    Type *ty = f->member->ty;
    Node *dst = member_object(obj, f->member, tok);
    if (f->anon) {
      if (!c->is_union || init_inside(list, f->anon) || !named)
        init_fields(f->anon, dst, list, tok);
      continue;
    }
    MemInit *m = list;
    while (m && !(m->field && names_field(m, f->decl)))
      m = m->next;
    if (m) {
      emit_expr(run_mem_init(m, dst, ty), m->tok);
    } else if (f->init && !(c->is_union && done)) {
      cx.in_ctor_init++;
      emit_expr(default_member_init(cx.this_cls, f, dst, NULL), f->init);
      cx.in_ctor_init--;
      done = true;
    } else if (!c->is_union) {
      if (is_ref(ty) || (is_const_type(ty) && !is_class(elem_type(ty))))
        error_tok(tok, "the constructor does not initialize the %s member '%s'", is_ref(ty) ? "reference" : "const",
                  f->decl->name->s);
      emit_expr(init_default(dst, ty, tok), tok);
    }
    if (!c->is_union)
      built(member_object(obj, f->member, tok), ty, CL_OBJECT, tok);
  }
}

// What a constructor does before its body: *rest is the body's '{'.
void ctor_prologue(CxxFunc *fn, Token **rest, Token *tok, bool complete) {
  CxxClass *c = fn->cls;
  MemInit *list = tok ? parse_mem_inits(rest, tok, c) : NULL;
  Token *at = fn->tok;
  if (list && list->base == c) {                      // delegates to another constructor
    if (list->next)
      error_tok(list->next->tok, "a delegating constructor has no other initializers");
    Node **args;
    Token *end;
    int n = parse_args(&end, list->args, &args);
    CxxFunc *f = overload(c->ctors, NULL, NULL, args, n, false, list->tok, false);
    if (f == fn)
      error_tok(list->tok, "the constructor delegates to itself");
    emit_expr(construct(self(at), f, args, n, !complete, list->tok), list->tok);
    built(self(at), c->ty, complete ? CL_OBJECT : CL_BASE, at);
    return;
  }
  if (c->is_union) {
    init_fields(c, self(at), list, at);
    return;
  }
  Node **inherited = NULL;
  if (fn->inherited_from)
    inherited = pass_params(fn, at);
  if (complete)
    for (int i = 0; i < c->nvbases; i++) {
      VBase *v = &c->vbases[c->vorder[i]];
      CxxClass *b = v->cls;
      Node *dst = subobject(self(at), v->offset, b->ty, at);
      emit_expr(init_base(b, dst, list, at), at);
      built(subobject(self(at), v->offset, b->ty, at), b->ty, CL_BASE, at);
    }
  for (int i = 0; i < c->nbases; i++) {
    Base *b = &c->bases[i];
    if (b->is_virtual)
      continue;
    Node *dst = direct_base(self(at), b, at);
    if (inherited && fn->inherited_from->cls == b->cls) {
      CxxFunc *f = fn->inherited_from;
      use_function(f);
      f->for_base = true;
      Node *obj = retype(addr_of(dst), pointer_to(b->cls->ty));
      Node *vtt = b->cls->nvbases ? ctor_vtt_arg(b->cls, at) : NULL;
      emit_expr(make_call(fn_ref(func_obj(f), at), f->ty, f, obj, vtt, inherited, fn->nparams, at), at);
    } else {
      emit_expr(init_base(b->cls, dst, list, at), at);
    }
    built(direct_base(self(at), b, at), b->ty, CL_BASE, at);
  }
  for (MemInit *m = list; m; m = m->next)
    if (m->base && !m->used) {
      bool vb = false;
      for (int i = 0; i < c->nvbases; i++)
        vb |= c->vbases[i].cls == m->base;
      if (!vb)
        error_tok(m->tok, "'%s' is not a direct base of '%s'", cxx_type_str(m->base->ty), cxx_type_str(c->ty));
    }
  set_vptrs(c, complete, at);
  init_fields(c, self(at), list, at);
}

// What a destructor does before its body: from there on the members and bases
// are to be destroyed, last to first.
void dtor_prologue(CxxFunc *fn, bool complete) {
  CxxClass *c = fn->cls;
  Token *tok = fn->tok;
  set_vptrs(c, complete, tok);
  for (int i = 0; i < c->nvbases && complete; i++) {
    VBase *v = &c->vbases[c->vorder[i]];
    push_cleanup(CL_BASE, subobject(self(tok), v->offset, v->cls->ty, tok), v->cls->ty, NULL, tok);
  }
  for (int i = 0; i < c->nbases; i++)
    if (!c->bases[i].is_virtual)
      push_cleanup(CL_BASE, direct_base(self(tok), &c->bases[i], tok), c->bases[i].cls->ty, NULL, tok);
  for (int i = 0; i < c->nfields && !c->is_union; i++) {
    Field *f = &c->fields[i];
    if (f->decl && needs_destroy(f->member->ty))
      push_cleanup(CL_OBJECT, member_object(self(tok), f->member, tok), uncv(f->member->ty), NULL, tok);
  }
}

// Calls the destructor of a base for the subobject obj.
Node *destroy_base(Node *obj, CxxClass *b, Token *tok) {
  CxxFunc *d = find_dtor(b);
  Node *args[2] = {addr_of(obj)};
  int n = 1;
  if (b->nvbases)
    args[n++] = ctor_vtt_arg(b, tok);
  Node *c = raw_call(fn_ref(dtor_obj(d, 2), tok), ty_void, args, n, tok);
  c->nothrow = d->ty->is_noexcept;
  return c;
}

// The object of a direct base, whose name may be ambiguous.
Node *direct_base(Node *obj, Base *b, Token *tok) {
  if (b->is_virtual)
    return vbase_glvalue(obj, b->cls, tok);
  return subobject(obj, b->offset, b->ty, tok);
}

// The part of type ty at a fixed offset.
Node *subobject(Node *obj, int64_t off, Type *ty, Token *tok) {
  Node *p = retype(addr_of(obj), pointer_to(ty));
  if (off) {
    Node *a = new_node(ND_ADD, tok);
    a->lhs = p;
    a->rhs = num(off, ty_intptr, tok);
    a->ty = p->ty;
    p = a;
  }
  Node *d = new_node(ND_DEREF, tok);
  d->lhs = p;
  d->ty = ty;
  return d;
}

//
// Bodies of defaulted copy operations
//

typedef struct {
  Obj *from;               // the address of the next element of the source
  bool assign, move;
  Token *tok;
} CopyArg;

static Node *copy_part(Node *dst, Node *src, Type *ty, bool assign, Token *tok) {
  if (!is_class(ty)) {
    if (ty->kind == TY_STRUCT && src->kind == ND_COMMA)
      src->is_literal = true;
    return assign_node(dst, load(src));
  }
  if (assign)
    return binary_op(T_ASSIGN, dst, src, tok);
  return init_direct(dst, uncv(ty), &src, 1, tok);
}

static Node *copy_element(Node *elem, void *arg) {
  CopyArg *a = arg;
  Type *ty = elem->ty;
  Node *src = deref(set_cat(var_node(a->from, a->tok), CAT_PRVALUE), a->tok);
  set_cat(src, a->move ? CAT_XVALUE : CAT_LVALUE);
  Node *n = copy_part(elem, src, ty, a->assign, a->tok);
  return comma(finish_expr(n), unary_op(T_INC, var_node(a->from, a->tok), false, a->tok));
}

// Copies or moves each element of the array src.
Node *copy_array(Node *dst, Node *src, Type *ty, bool assign, bool move, Token *tok) {
  Type *e = elem_type(ty);
  if (!is_class(e) || (assign ? move ? e->cls->trivial_move_assign : e->cls->trivial_assign
                              : move ? e->cls->trivial_move : e->cls->trivial_copy)) {
    // As one object of the array's size.
    Type *t = struct_type();
    Member *m = xcalloc(1, sizeof(Member));
    m->ty = uncv(ty);
    m->align = ty->align;
    t->members = m;
    t->size = ty->size;
    t->align = ty->align;
    return assign_node(subobject(dst, 0, t, tok), subobject(src, 0, t, tok));
  }
  CopyArg a = {.assign = assign, .move = move, .tok = tok};
  a.from = plain_temp(pointer_to(e->is_const || !elem_type(src->ty)->is_const ? e : cv_type(e, true, false)), tok);
  Node *start = assign_node(var_node(a.from, tok), retype(addr_of(src), a.from->ty));
  Temp *temps = cx.temps;              // those of an element end with it
  cx.temps = NULL;
  Node *loop = array_loop(dst, num(ty->size / e->size, ty_intptr, tok), uncv(e), assign ? FORWARDS : CONSTRUCTS,
                          copy_element, &a, tok);
  cx.temps = temps;
  return comma(start, loop);
}

static void copy_member(Node *dst, Node *src, Type *ty, bool assign, bool move, Token *tok) {
  if (is_ref(ty)) {
    push(expr_stmt(assign_node(dst, set_cat(src, CAT_PRVALUE)), tok));
    return;
  }
  if (ty->kind == TY_ARRAY) {
    push(expr_stmt(copy_array(dst, src, ty, assign, move, tok), tok));
    return;
  }
  set_cat(src, move ? CAT_XVALUE : CAT_LVALUE);
  dst->ty = uncv(dst->ty);
  emit_expr(copy_part(dst, src, ty, assign, tok), tok);
}

// The body of a defaulted function; the parameters and `this` are there.
void defaulted_body(CxxFunc *fn, bool complete) {
  CxxClass *c = fn->cls;
  Token *tok = fn->tok;
  if (fn->is_dtor)
    return;
  if (c && c->lambda && !fn->is_implicit) {
    lambda_body(fn);
    return;
  }
  if (compared_class(fn)) {
    defaulted_comparison(fn);
    return;
  }
  if (fn->is_ctor && !fn->nparams) {
    ctor_prologue(fn, NULL, NULL, complete);
    return;
  }
  bool assign = !fn->is_ctor;
  Type *pt = fn->params[0].ty;
  bool move = pt->ref == 2;
  Decl *from = fn->param_decls[0];
  if (c->is_union) {
    push(expr_stmt(copy_trivially(self(tok), decl_expr(from, tok), tok), tok));
  } else {
    if (!assign && complete)
      for (int i = 0; i < c->nvbases; i++) {
        VBase *v = &c->vbases[c->vorder[i]];
        CxxClass *b = v->cls;
        Node *src = set_cat(vbase_glvalue(decl_expr(from, tok), b, tok), move ? CAT_XVALUE : CAT_LVALUE);
        emit_expr(construct_base(b, subobject(self(tok), v->offset, b->ty, tok), &src, 1, false, tok), tok);
        built(subobject(self(tok), v->offset, b->ty, tok), b->ty, CL_BASE, tok);
      }
    for (int i = 0; i < c->nbases; i++) {
      Base *b = &c->bases[i];
      if (b->is_virtual && !assign)
        continue;
      Node *src = set_cat(direct_base(decl_expr(from, tok), b, tok), move ? CAT_XVALUE : CAT_LVALUE);
      Node *dst = direct_base(self(tok), b, tok);
      if (assign)
        emit_expr(call_base_assign(b->cls, dst, src, tok), tok);
      else
        emit_expr(construct_base(b->cls, dst, &src, 1, false, tok), tok);
      if (!assign)
        built(direct_base(self(tok), b, tok), b->ty, CL_BASE, tok);
    }
    if (!assign)
      set_vptrs(c, complete, tok);
    for (int i = 0; i < c->nfields; i++) {
      Field *f = &c->fields[i];
      if (!f->decl && !f->anon)
        continue;
      Node *src = decl_expr(from, tok);
      Node *s = new_node(ND_MEMBER, tok);
      s->lhs = src;
      s->member = f->member;
      s->ty = is_ref(f->member->ty) ? f->member->ty : cv_type(f->member->ty, src->ty->is_const && !f->is_mutable, false);
      bool mv = move && !(is_ref(f->member->ty) && f->member->ty->ref == 1);
      copy_member(member_object(self(tok), f->member, tok), s, f->member->ty, assign, mv, tok);
      if (!assign)
        built(member_object(self(tok), f->member, tok), f->member->ty, CL_OBJECT, tok);
    }
  }
  if (assign) {
    Node *r = new_node(ND_RETURN, tok);
    r->lhs = retype(addr_of(self(tok)), ref_to(c->ty, 1));
    push(r);
  }
}

// The base's own assignment, never through the vtable.
static Node *call_base_assign(CxxClass *b, Node *dst, Node *src, Token *tok) {
  Decl *set = lookup_class(b, operator_name(T_ASSIGN), LK_ALL);
  CxxFunc *f = overload(set, NULL, dst, &src, 1, false, tok, false);
  return call_function(f, dst, &src, 1, true, tok);
}

//
// Type traits
//

static bool is_scalar(Type *ty) {
  return is_numeric(ty) || is_vector(ty) || (ty->kind == TY_PTR && !ty->ref) || ty->mclass;
}

static bool destructible(Type *ty, bool nothrow) {
  Type *e = elem_type(ty);
  if (is_ref(ty))
    return true;
  if (ty->kind == TY_VOID || ty->kind == TY_FUNC || (ty->kind == TY_ARRAY && ty->array_len < 0))
    return false;
  if (!is_class(e))
    return true;
  Decl *d = e->cls->dtor;
  if (!d || d->fn->is_deleted || d->access != AC_PUBLIC)
    return false;
  if (nothrow)
    need_noexcept(d->fn);
  return !nothrow || d->fn->ty->is_noexcept;
}

// The bytes of an object that hold its value, or -1 if equal values may have
// different bytes.
static int64_t value_bytes(Type *ty) {
  if (ty->kind == TY_ARRAY) {
    int64_t n = ty->size < 0 ? -1 : value_bytes(ty->base);
    return n < 0 ? -1 : n * ty->array_len;
  }
  if (!is_class(ty))
    return is_scalar(ty) && !is_flonum(ty) && ty->kind != TY_COMPLEX && ty->kind != TY_BITINT && !is_vector(ty) ? ty->size : -1;
  CxxClass *c = ty->cls;
  if (c->is_dynamic || c->nvbases || c->by_address)
    return -1;
  int64_t sum = 0, bits = 0;
  for (int i = 0; i < c->nbases; i++) {
    int64_t n = c->bases[i].cls->is_empty ? 0 : value_bytes(c->bases[i].cls->ty);
    if (n < 0)
      return -1;
    sum += n;
  }
  for (int i = 0; i < c->nfields; i++) {
    Member *m = c->fields[i].member;
    if (m->is_bitfield) {
      bits += m->bit_width;
      continue;
    }
    int64_t n = value_bytes(m->ty);
    if (n < 0 || (c->is_union && n != ty->size))
      return -1;
    sum = c->is_union ? n : sum + n;
  }
  return bits % 8 ? -1 : sum + bits / 8;
}

void init_traits(void) {
  for (int i = 1; i < TR_COUNT; i++)
    intern_name(cxx_trait_names[i], strlen(cxx_trait_names[i]))->trait = i;
}

int64_t type_trait(TraitId id, Type **ty, int n, Token *tok) {
  bool constructs = id >= TR_CONSTRUCTIBLE && id <= TR_NOTHROW_CONSTRUCTIBLE;
  bool two = id >= TR_SAME && id <= TR_NOTHROW_ASSIGNABLE;
  if (constructs ? n < 1 : n != 1 + two)
    error_tok(tok, "'%s' needs %s", cxx_trait_names[id], constructs ? "at least one type" : two ? "two types" : "one type");
  Type *t = ty[0], *u = n > 1 ? ty[1] : NULL;
  CxxClass *c = is_class(t) ? t->cls : NULL;
  switch (id) {
  case TR_SAME: return same_type(t, u);
  case TR_CLASS: return c && !c->is_union;
  case TR_UNION: return c && c->is_union;
  case TR_ENUM: return t->kind == TY_ENUM;
  case TR_BASE_OF:
    if (!c || !is_class(u) || c->is_union || u->cls->is_union)
      return false;
    if (same_type_nocv(t, u))
      return true;
    require_complete(u, tok);
    return derived_from(u->cls, c);
  default: break;
  }
  Type *e = elem_type(t);
  CxxClass *ec = is_class(e) ? e->cls : NULL;
  if (ec)
    require_complete(e, tok);
  bool copyable = ec ? !ec->by_address && !(ec->nvbases || ec->is_dynamic) && trivially_assignable(ec) : is_scalar(e);
  switch (id) {
  case TR_EMPTY: return c && !c->is_union && c->is_empty;
  case TR_POLYMORPHIC: return c && is_polymorphic(c);
  case TR_ABSTRACT: return c && c->is_abstract;
  case TR_FINAL: return c && c->is_final;
  case TR_AGGREGATE: return t->kind == TY_ARRAY || (c && c->is_aggregate);
  case TR_VIRTUAL_DTOR: return c && find_dtor(c)->is_virtual;
  case TR_DESTRUCTIBLE: return destructible(t, false);
  case TR_NOTHROW_DESTRUCTIBLE: return destructible(t, true);
  case TR_TRIVIAL_DTOR:
  case TR_TRIVIALLY_DESTRUCTIBLE:
    return destructible(t, false) && (is_ref(t) || !ec || ec->trivial_dtor);
  case TR_TRIVIALLY_COPYABLE: return copyable;
  case TR_TRIVIAL: return copyable && (!ec || ec->trivial_default);
  case TR_STANDARD_LAYOUT: return ec ? is_standard_layout(ec) : is_scalar(e);
  case TR_POD: return ec ? copyable && ec->trivial_default && is_standard_layout(ec) : is_scalar(e);
  case TR_LITERAL_TYPE: return !ec || ec->trivial_dtor;
  case TR_TRIVIAL_COPY: return ec ? ec->trivial_copy : is_scalar(e);
  case TR_TRIVIAL_CTOR: return ec ? ec->trivial_default : is_scalar(e);
  case TR_TRIVIAL_ASSIGN: return !e->is_const && (ec ? ec->trivial_assign : is_scalar(e));
  case TR_UNIQUE: return t->size > 0 && value_bytes(t) == t->size;
  case TR_CONSTRUCTIBLE:
  case TR_TRIVIALLY_CONSTRUCTIBLE:
  case TR_NOTHROW_CONSTRUCTIBLE:
    return try_trait(0, ty, n, id == TR_TRIVIALLY_CONSTRUCTIBLE, id == TR_NOTHROW_CONSTRUCTIBLE, tok);
  case TR_ASSIGNABLE:
  case TR_TRIVIALLY_ASSIGNABLE:
  case TR_NOTHROW_ASSIGNABLE:
    return try_trait(1, ty, n, id == TR_TRIVIALLY_ASSIGNABLE, id == TR_NOTHROW_ASSIGNABLE, tok);
  default: return try_trait(2, ty, n, false, false, tok);
  }
}

bool is_polymorphic(CxxClass *c) {
  if (c->nvfuncs)
    return true;
  for (int i = 0; i < c->nbases; i++)
    if (is_polymorphic(c->bases[i].cls))
      return true;
  return false;
}

static bool trivially_assignable(CxxClass *c) {
  bool ok = true;
  for (int i = 0; i < c->nfuncs; i++)
    if (is_assignment(c->funcs[i], false) || is_assignment(c->funcs[i], true))
      ok &= c->funcs[i]->is_trivial || c->funcs[i]->is_deleted;
  return ok;
}

static bool is_standard_layout(CxxClass *c) {
  if (c->is_dynamic)
    return false;
  int with_data = 0;
  bool own = false;
  Access access = AC_PUBLIC;
  for (int i = 0; i < c->nfields; i++) {
    Field *f = &c->fields[i];
    Type *e = elem_type(f->member->ty);
    if (is_ref(f->member->ty) || (is_class(e) && !is_standard_layout(e->cls)))
      return false;
    if (f->decl) {
      if (own && f->decl->access != access)
        return false;
      access = f->decl->access;
      own = true;
    }
  }
  with_data = own;
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (!is_standard_layout(b))
      return false;
    with_data += !b->is_empty;
    if (c->nfields && is_class(elem_type(c->fields[0].member->ty)) && elem_type(c->fields[0].member->ty)->cls == b)
      return false;
  }
  return with_data <= 1;
}

typedef struct {
  int kind;
  Type **ty;
  int n;
  Token *tok;
  Node *result;
} TraitTry;

static void run_trait(void *arg) {
  TraitTry *t = arg;
  Token *tok = t->tok;
  Node **args = xcalloc(t->n, sizeof(Node *));
  for (int i = 1; i < t->n; i++) {
    Type *a = t->ty[i];
    Type *v = nonref(a);
    args[i - 1] = set_cat(deref(num(0, pointer_to(v), tok), tok), is_ref(a) && a->ref == 1 ? CAT_LVALUE : CAT_XVALUE);
  }
  Type *ty = t->ty[0];
  if (t->kind == 0) {
    if (ty->kind == TY_VOID || ty->kind == TY_FUNC || (ty->kind == TY_ARRAY && ty->array_len < 0))
      error_tok(tok, "not constructible");
    Obj *o = plain_temp(ty, tok);
    t->result = t->n == 1 ? init_value(var_node(o, tok), ty, tok) : init_direct(var_node(o, tok), ty, args, t->n - 1, tok);
    CxxFunc *d = is_class(elem_type(ty)) ? find_dtor(elem_type(ty)->cls) : NULL;
    if (d && d->is_deleted)
      error_tok(tok, "not destructible");
    if (d)
      check_access(d->decl, NULL, tok);
  } else if (t->kind == 1) {
    Type *v = nonref(ty);
    Node *dst = set_cat(deref(num(0, pointer_to(v), tok), tok), is_ref(ty) && ty->ref == 1 ? CAT_LVALUE : CAT_XVALUE);
    t->result = binary_op(T_ASSIGN, dst, args[0], tok);
  } else {
    Type *v = nonref(ty);
    t->result = convert(set_cat(deref(num(0, pointer_to(v), tok), tok), is_ref(ty) && ty->ref == 1 ? CAT_LVALUE : CAT_XVALUE),
                        t->ty[1], NULL, tok);
  }
}

// Whether construction (0), assignment (1) or conversion (2) is well-formed.
static bool try_trait(int kind, Type **ty, int n, bool trivially, bool nothrow, Token *tok) {
  TraitTry t = {kind, ty, n, tok, NULL};
  if (kind == 2 && ty[0]->kind == TY_VOID)
    return ty[1]->kind == TY_VOID;
  Cx saved = cx;
  cx.uneval++;
  cx.scope = global_ns;
  cx.this_cls = NULL;
  cx.fn = NULL;
  bool ok = cxx_try(run_trait, &t);
  cx = saved;
  if (ok && (trivially || nothrow))
    ok = nothrow ? !may_throw(t.result) : !calls_function(t.result);
  return ok;
}
