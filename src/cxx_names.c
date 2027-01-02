// cxx_names.c - names, scopes and name lookup of the C++ front end, and the
// state that a nested or tentative parse saves.
#include "cxx.h"

Cx cx;
Scope *global_ns;
Scope *std_ns;
int decl_seq;
bool lookup_ambiguous;

//
// Names
//

static HashMap names;
static Name *op_names[T_CONVERSION + 1];

Name *intern_name(char *s, int len) {
  Name *n = hashmap_get2(&names, s, len);
  if (!n) {
    n = xcalloc(1, sizeof(Name));
    n->s = xstrndup(s, len);
    n->len = len;
    hashmap_put2(&names, n->s, len, n);
  }
  return n;
}

static char *spellings[] = {
  [T_NONE] = "",
#define X(id, s) [T_##id] = s,
  CXX_KEYWORDS(X) CXX_PUNCTUATORS(X)
#undef X
  [T_CALL] = "()", [T_INDEX] = "[]", [T_NEW_ARRAY] = " new[]", [T_DELETE_ARRAY] = " delete[]",
};

char *token_spelling(int id) {
  return spellings[id];
}

Name *operator_name(int op) {
  if (!op_names[op]) {
    bool word = op == T_NEW || op == T_DELETE;
    char *s = op == T_CONVERSION ? "operator <conversion>" : format("operator%s%s", word ? " " : "", spellings[op]);
    op_names[op] = intern_name(s, strlen(s));
    op_names[op]->op = op;
  }
  return op_names[op];
}

static void init_names(void) {
  init_traits();
  static struct {
    char *s;
    int id;
  } kw[] = {
#define X(id, s) {s, T_##id},
    CXX_KEYWORDS(X)
#undef X
    {"__inline", T_INLINE}, {"__inline__", T_INLINE}, {"__const", T_CONST}, {"__const__", T_CONST},
    {"__volatile", T_VOLATILE}, {"__volatile__", T_VOLATILE}, {"__signed", T_SIGNED}, {"__signed__", T_SIGNED},
    {"__complex__", T_COMPLEX}, {"__complex", T_COMPLEX}, {"__real", T_REAL}, {"__imag", T_IMAG},
    {"__asm", T_ASM}, {"__asm__", T_ASM}, {"__attribute", T_ATTRIBUTE}, {"__restrict__", T_RESTRICT},
    {"__typeof", T_TYPEOF}, {"typeof", T_TYPEOF}, {"__alignof", T_ALIGNOF}, {"__alignof__", T_ALIGNOF},
    {"_Alignof", T_ALIGNOF}, {"_Static_assert", T_STATIC_ASSERT}, {"__thread", T_THREAD_LOCAL},
    {"_Bool", T_BOOL}, {"__decltype", T_DECLTYPE}, {"__decltype__", T_DECLTYPE}, {"_Alignas", T_ALIGNAS},
    // Clang's, in Android's headers: allowed and ignored where __restrict is
    {"_Nonnull", T_RESTRICT}, {"_Nullable", T_RESTRICT}, {"_Null_unspecified", T_RESTRICT},
    {"__nonnull", T_RESTRICT}, {"__nullable", T_RESTRICT}, {"__null_unspecified", T_RESTRICT},
  };
  for (size_t i = 0; i < sizeof(kw) / sizeof(*kw); i++) {
    if (opt_cxx_version < 202002 && (kw[i].id == T_CHAR8 || kw[i].id == T_CONSTEVAL || kw[i].id == T_CONSTINIT))
      continue;
    intern_name(kw[i].s, strlen(kw[i].s))->kw = kw[i].id;
  }
}

static int punct_id(Token *tok) {
  static HashMap map;
  if (!map.used) {
#define X(id, s) hashmap_put(&map, s, (void *)(intptr_t)T_##id);
    CXX_PUNCTUATORS(X)
#undef X
  }
  if (isalpha((unsigned char)*tok->loc) || strchr("<%:", *tok->loc)) {   // digraphs, alternative tokens
    static int ids[] = {T_LBRACKET, T_RBRACKET, T_LBRACE, T_RBRACE, T_ANDAND, T_OROR, T_NOT, T_CARET,
                        T_TILDE, T_AND, T_OR, T_AND_EQ, T_OR_EQ, T_CARET_EQ, T_NE};
    for (size_t i = 0; i < sizeof(ids) / sizeof(*ids); i++)
      if (equal(tok, spellings[ids[i]]))
        return ids[i];
  }
  return (int)(intptr_t)hashmap_get2(&map, tok->loc, tok->len);
}

// Interns the identifiers and numbers the keywords and punctuators.
void cxx_convert_tokens(Token *tok) {
  init_names();
  static int single[128];
  for (; tok->kind != TK_EOF; tok = tok->next) {
    if (tok->kind == TK_IDENT) {
      Name *n = intern_name(tok->loc, tok->len);
      tok->str = (char *)n;
      tok->val = n->kw;
      if (n->kw)
        tok->kind = TK_KEYWORD;
    } else if (tok->kind == TK_PUNCT) {
      int c = tok->len == 1 ? (unsigned char)*tok->loc : 0;
      if (c && c < 128) {
        if (!single[c])
          single[c] = punct_id(tok);
        tok->val = single[c];
      } else {
        tok->val = punct_id(tok);
      }
    }
  }
}

Token *skip_tok(Token *tok, int id) {
  if (!is(tok, id))
    error_tok(tok, "expected '%s'", spellings[id]);
  return tok->next;
}

Token *skip_balanced(Token *tok) {
  Token *start = tok;
  int depth = 0;
  for (; tok->kind != TK_EOF; tok = tok->next) {
    if (tok->kind != TK_PUNCT)
      continue;
    if (tok->val == T_LPAREN || tok->val == T_LBRACE || tok->val == T_LBRACKET)
      depth++;
    else if ((tok->val == T_RPAREN || tok->val == T_RBRACE || tok->val == T_RBRACKET) && --depth == 0)
      return tok->next;
  }
  error_tok(start, "unbalanced '%s'", spellings[start->val]);
}

//
// Parser state
//

void save_state(SavedState *s) {
  s->cx = cx;
  s->cur_fn = cur_fn;
  s->cur_ref_owner = cur_ref_owner;
  s->cur_labels = cur_labels;
  s->pending_gotos = pending_gotos;
  s->vis = vis_cur;
  s->isa = opt_isa;
}

void restore_state(SavedState *s) {
  cx = s->cx;
  cur_fn = s->cur_fn;
  cur_ref_owner = s->cur_ref_owner;
  cur_labels = s->cur_labels;
  pending_gotos = s->pending_gotos;
  vis_cur = s->vis;
  opt_isa = s->isa;
  if (cx.stmts)
    *cx.stmts = NULL;         // what a failed attempt has added
}

// The accesses to check when a declaration is known (check_access). Those from
// first_delayed on are the innermost declaration's.
static int ndelayed, first_delayed;

// The evaluation of a constant that the attempt is part of. Those begun since
// then end with a failed attempt, while their stack frames still exist.
static void *attempt_run;

static void end_attempt_runs(void) { end_constant_runs(attempt_run); }

bool cxx_try(void (*f)(void *), void *arg) {
  int first = first_delayed, n = ndelayed;
  jmp_buf here, *outer = error_trap;
  void *outer_run = attempt_run;
  attempt_run = constant_run();
  before_leave = end_attempt_runs;
  SavedState *s = xcalloc(1, sizeof(SavedState));
  save_state(s);
  if (setjmp(here)) {
    error_trap = outer;
    attempt_run = outer_run;
    restore_state(s);
    free(s);
    first_delayed = first;
    ndelayed = n;
    return false;
  }
  error_trap = &here;
  bool delay = cx.delay_access;
  cx.delay_access = false;
  f(arg);
  cx.delay_access = delay;
  error_trap = outer;
  attempt_run = outer_run;
  free(s);
  return true;
}

//
// Scopes: one table maps (scope, name) to what is declared there
//

typedef struct Binding Binding;
struct Binding {
  Binding *next;
  Scope *scope;
  Name *name;
  Decl *decl;    // variable, functions, typedef, ...
  Decl *last;    // of the functions
  Decl *tag;     // a class or enum hidden by decl
};

static Binding **table;
static size_t table_size, table_used;

static size_t binding_slot(Scope *sc, Name *name) {
  uint64_t h = ((uintptr_t)sc >> 4) * 0x9E3779B97F4A7C15ull ^ ((uintptr_t)name >> 4) * 0xC2B2AE3D27D4EB4Full;
  return (h ^ h >> 29) & (table_size - 1);
}

static Binding *find_binding(Scope *sc, Name *name) {
  if (!table_size)
    return NULL;
  Binding *b = table[binding_slot(sc, name)];
  while (b && (b->scope != sc || b->name != name))
    b = b->next;
  return b;
}

static Binding *get_binding(Scope *sc, Name *name) {
  Binding *b = find_binding(sc, name);
  if (b)
    return b;
  if (table_used >= table_size) {
    Binding **old = table;
    size_t n = table_size;
    table_size = n ? n * 2 : 4096;
    table = xcalloc(table_size, sizeof(Binding *));
    for (size_t i = 0; i < n; i++)
      for (Binding *p = old[i], *next; p; p = next) {
        next = p->next;
        size_t k = binding_slot(p->scope, p->name);
        p->next = table[k];
        table[k] = p;
      }
    free(old);
  }
  b = arena_alloc(sizeof(Binding));
  b->scope = sc;
  b->name = name;
  size_t k = binding_slot(sc, name);
  b->next = table[k];
  table[k] = b;
  table_used++;
  return b;
}

const DeclX no_decl_x;

DeclX *dxw(Decl *d) {
  if (!d->x || d->x->owner != d) {
    DeclX *x = arena_alloc(sizeof(DeclX));
    if (d->x)
      *x = *d->x;
    x->owner = d;
    d->x = x;
  }
  return d->x;
}

void copy_decl(Decl *to, const Decl *from) {
  *to = *from;
  if (to->x)
    dxw(to);
}

Scope *new_scope(ScopeKind kind, Scope *parent, Name *name) {
  Scope *sc = arena_alloc(sizeof(Scope));
  sc->kind = kind;
  sc->parent = parent;
  sc->name = name;
  sc->tail = &sc->decls;
  if (parent)
    sc->fn = parent->fn, sc->has_packs = parent->has_packs;
  return sc;
}

Decl *new_decl(DeclKind kind, Name *name, Token *tok, Scope *scope) {
  Decl *d = arena_alloc(sizeof(Decl));
  d->kind = kind;
  d->name = name;
  d->tok = tok;
  d->scope = scope;
  d->seq = ++decl_seq;
  d->visibility = vis_cur;
  return d;
}

void bind_decl(Scope *sc, Name *name, Decl *d) {
  *sc->tail = d;
  sc->tail = &d->scope_next;
  if (!name)
    return;
  Binding *b = get_binding(sc, name);
  if (d->is_tag && b->decl && !b->decl->is_tag) {
    b->tag = d;
  } else if (d->kind == D_FUNC && b->decl && b->decl->kind == D_FUNC) {
    b->last->next = d;
    while (b->last->next)
      b->last = b->last->next;
  } else {
    if (b->decl && b->decl->is_tag)
      b->tag = b->decl;
    b->decl = b->last = d;
  }
}

static bool matches(Decl *d, int what) {
  if (what == LK_ALL)
    return true;
  return d->kind == D_TYPE || (what == LK_SCOPE && d->kind == D_NAMESPACE);
}

// Whether d, which is bound in sc, was declared before the place looked from.
static bool visible(Decl *d, Scope *sc) {
  if (d->is_hidden || (d->seq > cx.seq_limit && sc->kind == SC_NAMESPACE))
    return false;
  // An alias template is not declared yet in the type that it stands for.
  return !(d->kind == D_TEMPLATE && cx.inst && d->tmpl == cx.inst->tmpl && d->tmpl->kind == TM_ALIAS);
}

// The functions of the set d that are not declared too late.
static Decl *earlier_functions(Decl *d) {
  Decl head = {0}, *cur = &head;
  for (; d && d->seq <= cx.seq_limit; d = d->next) {
    Decl *c = xcalloc(1, sizeof(Decl));
    copy_decl(c, d);
    c->next = NULL;
    cur = cur->next = c;
  }
  return head.next;
}

Decl *lookup_here(Scope *sc, Name *name, int what) {
  Binding *b = find_binding(sc, name);
  if (!b)
    return NULL;
  for (Decl *d = b->decl; d; d = d->next)
    if (visible(d, sc) && matches(d, what))
      return d->kind == D_FUNC && sc->kind == SC_NAMESPACE && b->last->seq > cx.seq_limit ? earlier_functions(d) : d;
  return b->tag && visible(b->tag, sc) ? b->tag : NULL;
}

Decl *declared_here(Scope *sc, Name *name) {
  Binding *b = find_binding(sc, name);
  return b ? b->decl : NULL;
}

// The namespace that a declaration of qual::name redeclares it in: qual, or an
// inline namespace in it when only that one declares the name.
Scope *declaring_scope(Scope *qual, Name *name) {
  if (qual->kind != SC_NAMESPACE || declared_here(qual, name))
    return qual;
  for (int i = 0; i < qual->nusings; i++) {
    Scope *in = qual->usings[i];
    if (in->is_inline && in->parent == qual) {
      in = declaring_scope(in, name);
      if (declared_here(in, name))
        return in;
    }
  }
  return qual;
}

// The declarations of two scopes together: functions overload, anything else
// must be the same entity.
static Decl *merge(Decl *a, Decl *b) {
  if (!a || !b)
    return a ? a : b;
  if (a->kind != D_FUNC || b->kind != D_FUNC) {
    if (a->is_tag && !b->is_tag && b->kind != D_TYPE)
      return b;
    bool same = real_decl(a) == real_decl(b) || (a->kind == D_TYPE && b->kind == D_TYPE && same_type(a->ty, b->ty));
    if (!same && !(b->is_tag && a->kind != D_TYPE))
      lookup_ambiguous = true;
    return a;
  }
  Decl head = {0}, *cur = &head;
  for (int k = 0; k < 2; k++)
    for (Decl *d = k ? b : a; d; d = d->next) {
      bool dup = false;
      for (Decl *e = head.next; e && !dup; e = e->next)
        dup = e->fn == d->fn;
      if (dup)
        continue;
      Decl *c = xcalloc(1, sizeof(Decl));
      copy_decl(c, d);
      c->next = NULL;
      cur = cur->next = c;
    }
  return head.next;
}

static int lookup_mark;

// Whether the i-th using-directive of sc comes before the place looked from.
static bool nominates(Scope *sc, int i) {
  return sc->using_seqs[i] <= cx.seq_limit || sc->kind != SC_NAMESPACE;
}

// The members of namespace sc called name, those of its inline namespaces, and
// where there are none those of the namespaces it nominates.
static Decl *lookup_ns(Scope *sc, Name *name, int what) {
  if (sc->mark == lookup_mark)
    return NULL;
  sc->mark = lookup_mark;
  Decl *d = lookup_here(sc, name, what);
  for (int i = 0; i < sc->nusings; i++)
    if (sc->usings[i]->is_inline && sc->usings[i]->parent == sc)
      d = merge(d, lookup_ns(sc->usings[i], name, what));
  for (int i = 0; !d && i < sc->nusings; i++) {
    if (sc->usings[i]->is_inline && sc->usings[i]->parent == sc)
      continue;
    Decl *found = NULL;
    for (; i < sc->nusings; i++)
      if (nominates(sc, i))
        found = merge(found, lookup_ns(sc->usings[i], name, what));
    return found;
  }
  return d;
}

static bool skipped_base;    // lookup() has passed over a base

static Decl *lookup_member(CxxClass *c, Name *name, int what, bool skip_dependent) {
  if (c->in_template && !c->is_complete)
    complete_class(c, NULL);
  Decl *d = lookup_here(c->scope, name, what);
  if (d)
    return d;
  CxxClass *from = NULL;
  for (int i = 0; i < c->nbases; i++) {
    if (skip_dependent && c->bases[i].is_dependent) {
      skipped_base = true;
      continue;
    }
    Decl *e = lookup_class(c->bases[i].cls, name, what);
    if (!e)
      continue;
    CxxClass *owner = e->scope->cls;
    if (!d) {
      d = e;
      from = owner;
    } else if (from != owner && real_decl(e) != real_decl(d)) {
      // One hides the other when its class is derived from the other's.
      if (owner && from && derived_from(owner, from)) {
        d = e;
        from = owner;
      } else if (!(owner && from && derived_from(from, owner))) {
        lookup_ambiguous = true;
      }
    }
  }
  return d;
}

// In the class and, where it has no such member, in its bases.
Decl *lookup_class(CxxClass *c, Name *name, int what) {
  return lookup_member(c, name, what, false);
}

Decl *lookup_in(Scope *sc, Name *name, int what) {
  lookup_ambiguous = false;
  if (sc->kind == SC_CLASS)
    return lookup_class(sc->cls, name, what);
  if (sc->kind == SC_NAMESPACE) {
    lookup_mark++;
    return lookup_ns(sc, name, what);
  }
  return lookup_here(sc, name, what);
}

static bool encloses(Scope *outer, Scope *sc) {
  for (; sc; sc = sc->parent)
    if (sc == outer)
      return true;
  return false;
}

// Unqualified lookup that does not see members of classes: for operators.
Decl *lookup_nonmember(Name *name) {
  Scope *saved = cx.scope;
  Decl *d = NULL;
  while (cx.scope && !d) {
    while (cx.scope && cx.scope->kind == SC_CLASS)
      cx.scope = cx.scope->parent;
    if (!cx.scope)
      break;
    d = cx.scope->kind == SC_NAMESPACE ? lookup(name, LK_ALL) : lookup_here(cx.scope, name, LK_ALL);
    if (cx.scope->kind == SC_NAMESPACE)
      break;
    cx.scope = cx.scope->parent;
  }
  cx.scope = saved;
  return d && d->kind == D_FUNC ? d : NULL;
}

static Decl *lookup_from(Name *name, int what, bool skip_dependent) {
  Scope *pending[64];
  int n = 0;
  lookup_ambiguous = false;
  for (Scope *sc = cx.scope; sc; sc = sc->parent) {
    Decl *d;
    if (sc->kind == SC_CLASS) {
      d = lookup_member(sc->cls, name, what, skip_dependent);
    } else {
      d = lookup_here(sc, name, what);
      for (int i = 0; i < sc->nusings && n < 64; i++) {
        if (!nominates(sc, i))
          continue;
        // What a nominated namespace nominates is nominated as well.
        pending[n++] = sc->usings[i];
        for (int k = n - 1; k < n; k++)
          for (int j = 0; j < pending[k]->nusings && n < 64; j++) {
            bool have = !nominates(pending[k], j);
            for (int m = 0; m < n && !have; m++)
              have = pending[m] == pending[k]->usings[j];
            if (!have)
              pending[n++] = pending[k]->usings[j];
          }
      }
      if (sc->kind == SC_NAMESPACE)
        for (int i = 0; i < n; i++)
          if (pending[i] && encloses(sc, pending[i])) {
            d = merge(d, lookup_here(pending[i], name, what));
            pending[i] = NULL;
          }
    }
    if (d)
      return d;
  }
  return NULL;
}

// An unqualified name of a template is not looked up in bases that depend on
// its parameters. One that is nowhere else is taken from there, though.
Decl *lookup(Name *name, int what) {
  skipped_base = false;
  Decl *d = lookup_from(name, what, true);
  return d || !skipped_base ? d : lookup_from(name, what, false);
}

Scope *enclosing_ns(Scope *sc) {
  while (sc->kind != SC_NAMESPACE)
    sc = sc->parent;
  return sc;
}

// What is visible to code at seq in a class that waits for the class to be
// complete: all of the outermost class; seq for code outside of classes, which
// the body of a member that is defined outside is.
int complete_class_limit(Scope *sc, int seq) {
  for (; sc && sc->kind != SC_NAMESPACE; sc = sc->parent)
    if (sc->kind == SC_CLASS && (!sc->cls->end_seq || sc->cls->end_seq > seq))
      seq = sc->cls->end_seq ? sc->cls->end_seq : INT32_MAX;
  return seq;
}

CxxClass *current_class(void) {
  for (Scope *sc = cx.scope; sc; sc = sc->parent)
    if (sc->kind == SC_CLASS)
      return sc->cls;
  return NULL;
}

//
// Access
//

static bool is_friend(CxxClass *c) {
  for (int i = 0; i < c->nfriends; i++) {
    for (Scope *sc = cx.scope; sc; sc = sc->parent)
      if (sc->kind == SC_CLASS && sc->cls == c->friends[i])
        return true;
  }
  // Closures and local classes have the access of the functions around them.
  for (Scope *sc = cx.scope; sc; sc = sc->parent) {
    for (int i = 0; sc->fn && i < c->nfriend_fns; i++)
      if (c->friend_fns[i] == sc->fn)
        return true;
    for (int i = 0; sc->fn && i < c->nfriend_tmpls; i++)
      if (sc->fn->tmpl == c->friend_tmpls[i])
        return true;
  }
  for (int i = 0; i < c->nfriend_fns; i++)
    if (cx.fn && c->friend_fns[i] == cx.fn)
      return true;
  for (int i = 0; i < c->nfriend_tmpls; i++) {
    if (cx.fn && cx.fn->tmpl == c->friend_tmpls[i])
      return true;
    for (Scope *sc = cx.scope; sc; sc = sc->parent)
      if (sc->kind == SC_CLASS && sc->cls->tmpl == c->friend_tmpls[i])
        return true;
  }
  return false;
}

// Whether the current scope is inside class c (or a class nested in it) or a
// friend of it.
static bool inside(CxxClass *c) {
  for (Scope *sc = cx.scope; sc; sc = sc->parent)
    if (sc->kind == SC_CLASS && sc->cls == c)
      return true;
  return is_friend(c);
}

// Whether the current scope may convert c to its base (or name base's public
// members through c).
static bool base_accessible(CxxClass *c, CxxClass *base) {
  if (c == base)
    return true;
  for (int i = 0; i < c->nbases; i++) {
    Base *b = &c->bases[i];
    if (!derived_from(b->cls, base) || !base_accessible(b->cls, base))
      continue;
    if (b->access == AC_PUBLIC || inside(c))
      return true;
    if (b->access == AC_PROTECTED)
      for (Scope *sc = cx.scope; sc; sc = sc->parent)
        if (sc->kind == SC_CLASS && derived_from(sc->cls, c))
          return true;
  }
  return false;
}

bool base_access_ok(CxxClass *c, CxxClass *base) {
  return base_accessible(c, base);
}

bool accessible(Decl *d, CxxClass *naming) {
  CxxClass *c = d->scope && d->scope->kind == SC_CLASS ? d->scope->cls : NULL;
  if (!c)
    return true;
  if (inside(c))
    return true;
  if (!naming)
    naming = c;
  if (d->access == AC_PRIVATE)
    return false;
  if (d->access == AC_PROTECTED) {
    for (Scope *sc = cx.scope; sc; sc = sc->parent)
      if (sc->kind == SC_CLASS && derived_from(sc->cls, c))
        return true;
    return is_friend(naming);
  }
  return base_accessible(naming, c);
}

// Checks to make when the scope of the declared entity is known.
typedef struct {
  Decl *d;
  CxxClass *naming;
  Token *tok;
} DelayedAccess;

static DelayedAccess *delayed;
static int cap_delayed;

void check_access(Decl *d, CxxClass *naming, Token *tok) {
  if (accessible(d, naming))
    return;
  if (cx.delay_access) {
    DelayedAccess a = {d, naming, tok};
    PUSH(delayed, ndelayed, cap_delayed, a);
    return;
  }
  char *how = d->access == AC_PRIVATE ? "private" : d->access == AC_PROTECTED ? "protected" : "inaccessible";
  error_tok(tok, "'%s' is %s", d->fn ? func_str(d->fn) : d->name ? format("%s", d->name->s) : "member", how);
}

// From here to check_delayed_access() accesses are not checked, as the scope of
// what is declared is not known yet.
AccessDelay delay_access(void) {
  AccessDelay d = {first_delayed, cx.delay_access};
  first_delayed = ndelayed;
  cx.delay_access = true;
  return d;
}

// The names in a declaration are used from the scope sc, or from anywhere if it
// is NULL.
void check_delayed_access(AccessDelay d, Scope *sc) {
  cx.delay_access = false;
  Scope *saved = cx.scope;
  cx.scope = sc;
  for (int i = first_delayed; sc && i < ndelayed; i++)
    check_access(delayed[i].d, delayed[i].naming, delayed[i].tok);
  ndelayed = first_delayed;
  first_delayed = d.first;
  cx.delay_access = d.was_delayed;
  cx.scope = saved;
}

// A protected member that is not static is accessed in a derived class only
// through objects of that class.
void check_protected(Decl *d, CxxClass *obj, Token *tok) {
  CxxClass *c = d->scope->kind == SC_CLASS ? d->scope->cls : NULL;
  Decl *r = real_decl(d);
  if (d->access != AC_PROTECTED || !c || inside(c) || (r->kind != D_FIELD && (r->kind != D_FUNC || r->fn->is_static)))
    return;
  for (Scope *sc = cx.scope; sc; sc = sc->parent)
    if (sc->kind == SC_CLASS && derived_from(obj, sc->cls))
      return;
  if (!is_friend(obj))
    error_tok(tok, "'%s' is protected in '%s', and the object is of type '%s'", d->fn ? func_str(d->fn) : d->name->s,
              cxx_type_str(c->ty), cxx_type_str(obj->ty));
}

void warn_if_deprecated(Decl *d, Token *tok) {
  if (dx(d)->deprecated)
    diag_tok(tok, DG_WARN, "deprecated-declarations", "'%s' is deprecated%s%s", d->name->s,
             *dx(d)->deprecated ? ": " : "", dx(d)->deprecated);
}
