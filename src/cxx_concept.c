// cxx_concept.c - concepts, requires-clauses and requires-expressions, and
// functions whose parameters are declared with `auto`.
//
// A constraint is kept as tokens. formula() makes a tree of its && and || from
// them. To check it, the atoms (what is between the operators) are evaluated
// where the parameters are bound to arguments; one that is invalid there is
// false. To order two constraints, the concepts in them are replaced by their
// definitions, with the parameters standing for themselves; atoms are the same
// if they are the same tokens of a concept with the same arguments.
#include "cxx_parse.h"

typedef enum { FM_ATOM, FM_AND, FM_OR } FormulaKind;

struct Formula {
  FormulaKind kind;
  Formula *l, *r;
  Token *tok, *end;
  TArgs *args;             // normalized atom: of the concept that it is in
};

typedef struct Known {
  struct Known *next;
  Formula *f;
} Known;

bool any_concepts;

static bool is_name(Token *tok, Name **n, char *s) {
  if (!*n)
    *n = intern_name(s, strlen(s));
  return name_of(tok) == *n;
}

bool is_requires(Token *tok) {
  static Name *n;
  return opt_cxx_version >= 202002 && tok->kind == TK_IDENT && is_name(tok, &n, "requires");
}

bool is_concept_definition(Token *tok) {
  static Name *n;
  return opt_cxx_version >= 202002 && tok->kind == TK_IDENT && is_name(tok, &n, "concept") && tok->next->kind == TK_IDENT;
}

//
// Concepts by name
//

// The concept that the possibly qualified name at tok means, or NULL. *last is
// the last part of the name.
static Template *concept_name(Token **last, Token *tok) {
  if (!any_concepts || (tok->kind != TK_IDENT && !is(tok, T_SCOPE)))
    return NULL;
  bool ambiguous = lookup_ambiguous;
  Scope *sc = NULL;
  Decl *d = NULL;
  if (is(tok, T_SCOPE)) {
    sc = global_ns;
    tok = tok->next;
  }
  for (; tok->kind == TK_IDENT; tok = tok->next->next) {
    bool more = is(tok->next, T_SCOPE);
    int what = more ? LK_SCOPE : LK_ALL;
    d = sc ? lookup_in(sc, name_of(tok), what) : lookup(name_of(tok), what);
    if (!more)
      break;
    if (!d || d->kind != D_NAMESPACE)
      return NULL;
    sc = dx(d)->ns;
    d = NULL;
  }
  lookup_ambiguous = ambiguous;
  *last = tok;
  return d && d->kind == D_TEMPLATE && d->tmpl->kind == TM_CONCEPT ? d->tmpl : NULL;
}

// The token after the type-constraint (C or C<...>) at tok, or NULL.
Token *skip_type_constraint(Token *tok) {
  Token *last;
  if (!concept_name(&last, tok))
    return NULL;
  Token *gt = is(last->next, T_LT) ? skip_angles(last->next) : NULL;
  return gt ? gt->next : last->next;
}

// Whether `C auto` starts at tok; *rest is the placeholder.
bool is_constrained_auto(Token **rest, Token *tok) {
  Token *t = skip_type_constraint(tok);
  if (!t || (!is(t, T_AUTO) && !(is(t, T_DECLTYPE) && is(t->next, T_LPAREN) && is(t->next->next, T_AUTO))))
    return false;
  *rest = t;
  return true;
}

Token *concept_definition(Token *tok, TParams *ps) {
  Token *name = tok->next;
  Scope *sc = cx.scope;
  Decl *old = declared_here(sc, name_of(name));
  if (old)
    error_tok(name, "redeclaration of '%s'", name_of(name)->s);
  if (sc->kind != SC_NAMESPACE)
    error_tok(name, "a concept can only be defined in a namespace");
  any_concepts = true;
  Token *expr = skip_tok(skip_attributes(name->next), T_ASSIGN);
  Token *end = expr;
  while (!is(end, T_SEMI)) {
    if (end->kind == TK_EOF)
      error_tok(end, "expected ';'");
    end = is(end, T_LPAREN) || is(end, T_LBRACE) || is(end, T_LBRACKET) ? skip_balanced(end) : end->next;
  }
  Template *t = new_template(TM_CONCEPT, name_of(name), name, ps, sc);
  declare_template(t);
  t->first = t->def = (TDecl){ps, expr, sc, decl_seq + 1};
  t->def_body = end;
  return end->next;
}

//
// Formulas
//

// The end of the operand of a requires-clause at tok.
static Token *skip_operand(Token *tok) {
  if (is(tok, T_LPAREN))
    return skip_balanced(tok);
  if (is_requires(tok)) {
    tok = tok->next;
    if (is(tok, T_LPAREN))
      tok = skip_balanced(tok);
    if (!is(tok, T_LBRACE))
      error_tok(tok, "expected '{'");
    return skip_balanced(tok);
  }
  if (tok->kind != TK_IDENT && !is(tok, T_SCOPE))
    return tok->next;                  // true or false
  Token *after;
  walk_name(tok, &after);
  return after;
}

// The end of the requires-clause whose first token after `requires` is tok.
Token *skip_requires_clause(Token *tok) {
  for (;;) {
    tok = skip_operand(tok);
    if (!is(tok, T_ANDAND) && !is(tok, T_OROR))
      return tok;
    tok = tok->next;
  }
}

static Formula *new_formula(FormulaKind kind, Formula *l, Formula *r) {
  Formula *f = xcalloc(1, sizeof(Formula));
  f->kind = kind;
  f->l = l;
  f->r = r;
  return f;
}

static Formula *atom(Token *tok, Token *end) {
  Formula *f = new_formula(FM_ATOM, NULL, NULL);
  f->tok = tok;
  f->end = end;
  return f;
}

Token *token_before(Token *tok, Token *end) {
  while (tok->next != end)
    tok = tok->next;
  return tok;
}

static Formula *either(Token **rest, Token *tok, bool clause);

static Formula *operand(Token **rest, Token *tok, bool clause) {
  Token *end = *rest = clause ? skip_operand(tok) : logic_end(tok);
  if (is(tok, T_LPAREN) && skip_balanced(tok) == end) {
    Token *close = token_before(tok, end), *t;
    // A fold is an atom; the '...' of a template argument is no fold.
    for (t = tok->next; t != close && !(is(t, T_ELLIPSIS) && (t == tok->next || !(is(t->next, T_GT) || is(t->next, T_SHR) || is(t->next, T_COMMA))));)
      t = is(t, T_LPAREN) || is(t, T_LBRACE) || is(t, T_LBRACKET) ? skip_balanced(t) : t->next;
    if (t == close) {
      Formula *f = either(&t, tok->next, false);
      if (t == close)
        return f;
    }
  }
  return atom(tok, end);
}

static Formula *both(Token **rest, Token *tok, bool clause) {
  Formula *f = operand(&tok, tok, clause);
  while (is(tok, T_ANDAND))
    f = new_formula(FM_AND, f, operand(&tok, tok->next, clause));
  *rest = tok;
  return f;
}

static Formula *either(Token **rest, Token *tok, bool clause) {
  Formula *f = both(&tok, tok, clause);
  while (is(tok, T_OROR))
    f = new_formula(FM_OR, f, both(&tok, tok->next, clause));
  *rest = tok;
  return f;
}

// The formula of the expression up to end; that of a requires-clause if end is
// NULL.
static Formula *formula(Token *tok, Token *end) {
  Token *t;
  Formula *f = either(&t, tok, !end);
  return !end || t == end ? f : atom(tok, end);
}

//
// Checking
//

typedef struct {
  Token *tok, *end;
  bool value;
} TryAtom;

static void try_atom(void *arg) {
  TryAtom *t = arg;
  cx.no_gt = false;
  t->value = parse_atom(t->tok, t->end);
}

static bool holds(Formula *f) {
  if (f->kind == FM_AND)
    return holds(f->l) && holds(f->r);
  if (f->kind == FM_OR)
    return holds(f->l) || holds(f->r);
  TryAtom t = {f->tok, f->end};
  return cxx_try(try_atom, &t) && t.value;
}

// Whether the arguments satisfy the concept t.
bool concept_holds(Template *t, TArgs *args, Token *tok) {
  static char yes, no;
  uint64_t hash = hash_args(args);
  Specialization *s = find_specialization(t, args, hash);
  if (s)
    return s->p == &yes;
  Scope *sc;
  TArgs *full = complete_args(t, args, &sc, tok);
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.tmpl = t, .args = full};
  enter_template(&in, sc, t->def.seq, tok);
  cx.pattern = false;
  cx.uneval = 0;
  if (!t->formula)
    t->formula = formula(t->def.tok, t->def_body);
  bool r = holds(t->formula);
  restore_state(&saved);
  if (!find_specialization(t, args, hash))
    add_specialization(t, args, hash, r ? &yes : &no);
  return r;
}

// The arguments of the type-constraint whose name ends at last, for the
// argument a.
static TArgs *constraint_args(Token *last, TArg *a) {
  Token *end;
  TArgs *given = is(last->next, T_LT) && skip_angles(last->next) ? parse_template_args(&end, last->next) : new_args(0);
  TArgs *all = new_args(given->n + 1);
  all->args[0] = *a;
  memcpy(all->args + 1, given->args, given->n * sizeof(TArg));
  return all;
}

// Whether a fits the type-constraint at tok.
static bool fits(Token *tok, TArg *a) {
  Token *last;
  Template *t = concept_name(&last, tok);
  if (!t)
    error_tok(tok, "expected a concept");
  return concept_holds(t, constraint_args(last, a), tok);
}

static TArg type_arg_of(TArg *a, TParam *p) {
  return p->kind == TP_VALUE ? (TArg){.ty = a->ty} : *a;
}

// Whether args satisfy the constraints in the template-head ps. The current
// scope has the parameters.
bool params_satisfied(TParams *ps, TArgs *args) {
  if (!ps->constrained)
    return true;
  for (int i = 0; i < ps->n; i++) {
    TParam *p = &ps->p[i];
    if (!p->concept)
      continue;
    TArg *a = &args->args[i];
    for (int k = 0; k < (a->pack ? a->pack->n : 1); k++) {
      TArg e = type_arg_of(a->pack ? &a->pack->args[k] : a, p);
      if (!fits(p->concept, &e))
        return false;
    }
  }
  return !ps->requires_tok || holds(formula(ps->requires_tok, NULL));
}

// The same, given the scope sc that binds the parameters.
bool args_satisfy(Template *t, TDecl *decl, TArgs *args, Scope *sc, Token *tok) {
  if (!decl->params || !decl->params->constrained)
    return true;
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.tmpl = t, .args = args};
  enter_template(&in, sc, decl->seq, tok);
  cx.pattern = false;
  cx.uneval = 0;
  bool r = params_satisfied(decl->params, args);
  restore_state(&saved);
  return r;
}

void check_args(Template *t, TArgs *args, Scope *sc, Token *tok) {
  if (!args_satisfy(t, &t->first, args, sc, tok))
    error_tok(tok, "'%s<%s>' does not satisfy its constraints", t->name->s, args_str(args));
}

// Whether the requires-clause after a declarator holds in the scope sc.
bool clause_holds(Token *tok, Scope *sc) {
  Scope *saved = cx.scope;
  cx.scope = sc;
  bool r = holds(formula(tok, NULL));
  cx.scope = saved;
  return r;
}

// The same for a function that is no specialization of a template.
bool function_satisfied(CxxFunc *fn) {
  if (!fn->requires_tok || fn->is_satisfied)
    return true;
  if (fn->is_unsatisfied)
    return false;
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.cls = fn->cls, .fn = fn};
  enter_template(&in, fn->requires_scope, fn->requires_seq, fn->tok);
  cx.pattern = false;
  cx.uneval = 0;
  fn->is_satisfied = clause_holds(fn->requires_tok, fn->requires_scope);
  fn->is_unsatisfied = !fn->is_satisfied;
  restore_state(&saved);
  return fn->is_satisfied;
}

//
// requires-expressions
//

typedef struct {
  Token *tok;              // the '(' of the parameters, or a requirement
} TryRequirement;

static void try_params(void *arg) {
  int n;
  bool variadic;
  FnPack *packs;
  Token *rest;
  parse_params(&rest, ((TryRequirement *)arg)->tok, &n, &variadic, &packs);
}

static void try_requirement(void *arg) {
  Token *tok = ((TryRequirement *)arg)->tok;
  if (is(tok, T_TYPENAME)) {
    parse_type_id(&tok, tok);
  } else if (is_requires(tok)) {
    Token *end = tok;
    while (!is(end, T_SEMI))
      end = is(end, T_LPAREN) || is(end, T_LBRACE) || is(end, T_LBRACKET) ? skip_balanced(end) : end->next;
    if (!holds(formula(tok->next, end)))
      error_tok(tok, "a nested requirement does not hold");
    return;
  } else if (is(tok, T_LBRACE)) {
    Node *e = parse_expr(&tok, tok->next);
    tok = skip_tok(tok, T_RBRACE);
    if (is(tok, T_NOEXCEPT)) {
      if (may_throw(e))
        error_tok(tok, "the expression can throw");
      tok = tok->next;
    }
    if (is(tok, T_ARROW)) {
      TArg a = {.ty = decltype_of(e, true)};
      if (!fits(tok->next, &a))
        error_tok(tok, "the type of the expression does not satisfy the constraint");
      tok = skip_type_constraint(tok->next);
    }
  } else {
    parse_expr(&tok, tok);
  }
  skip_tok(tok, T_SEMI);
}

Node *requires_expr(Token **rest, Token *tok) {
  Token *start = tok;
  tok = tok->next;
  Scope *saved = cx.scope;
  bool no_gt = cx.no_gt;
  cx.no_gt = false;
  cx.uneval++;
  cx.scope = new_scope(SC_PARAMS, saved, NULL);
  cx.scope->has_packs = saved->has_packs;
  bool ok = true;
  if (is(tok, T_LPAREN)) {
    TryRequirement t = {tok};
    ok = cxx_try(try_params, &t);
    tok = skip_balanced(tok);
  }
  if (!is(tok, T_LBRACE))
    error_tok(tok, "expected '{'");
  Token *end = *rest = skip_balanced(tok);
  for (tok = tok->next; ok && tok->next != end;) {
    TryRequirement t = {tok};
    ok = cxx_try(try_requirement, &t);
    while (!is(tok, T_SEMI) && tok->next != end)
      tok = is(tok, T_LPAREN) || is(tok, T_LBRACE) || is(tok, T_LBRACKET) ? skip_balanced(tok) : tok->next;
    if (is(tok, T_SEMI))
      tok = tok->next;
  }
  cx.scope = saved;
  cx.uneval--;
  cx.no_gt = no_gt;
  return num(ok, ty_bool, start);
}

//
// Which of two constraints says more
//

static Formula *normalize(Formula *f, TArgs *args);

static Formula *normal_concept(Template *t, TArgs *args, Token *tok) {
  Scope *sc;
  args = complete_args(t, args, &sc, tok);
  SavedState saved;
  save_state(&saved);
  Instantiation in = {.tmpl = t, .args = args};
  enter_template(&in, sc, t->def.seq, tok);
  if (!t->formula)
    t->formula = formula(t->def.tok, t->def_body);
  Formula *f = normalize(t->formula, args);
  restore_state(&saved);
  return f;
}

static Formula *normalize(Formula *f, TArgs *args) {
  if (f->kind != FM_ATOM)
    return new_formula(f->kind, normalize(f->l, args), normalize(f->r, args));
  Token *last;
  Template *t = concept_name(&last, f->tok);
  if (t && is(last->next, T_LT) && skip_angles(last->next) && skip_angles(last->next)->next == f->end) {
    Token *end;
    return normal_concept(t, parse_template_args(&end, last->next), f->tok);
  }
  Formula *a = atom(f->tok, f->end);
  a->args = args;
  return a;
}

static Formula *join(Formula *a, Formula *b) {
  return a ? new_formula(FM_AND, a, b) : b;
}

typedef struct {
  Template *t;
  CxxFunc *fn;
  Formula *f;
} TryNormal;

static void try_normal(void *arg) {
  TryNormal *n = arg;
  if (n->fn) {
    Instantiation in = {.cls = n->fn->cls, .fn = n->fn};
    enter_template(&in, n->fn->requires_scope, n->fn->requires_seq, n->fn->tok);
    cx.pattern = false;
    n->f = normalize(formula(n->fn->requires_tok, NULL), NULL);
    return;
  }
  Template *t = n->t;
  TParams *ps = t->first.params;
  Instantiation in = {.tmpl = t};
  enter_template(&in, ps->scope, INT32_MAX, t->tok);
  cx.pattern = true;
  for (int i = 0; i < ps->n; i++)
    if (ps->p[i].concept) {
      Token *last;
      Template *c = concept_name(&last, ps->p[i].concept);
      TArg *a = generic_arg(&ps->p[i], i);
      TArg e = type_arg_of(a->pack ? &a->pack->args[0] : a, &ps->p[i]);
      e.is_expansion = false;
      if (e.ty)
        n->f = join(n->f, normal_concept(c, constraint_args(last, &e), last));
    }
  if (ps->requires_tok)
    n->f = join(n->f, normalize(formula(ps->requires_tok, NULL), NULL));
  if (t->trailing) {
    cx.scope = t->trailing_scope;
    n->f = join(n->f, normalize(formula(t->trailing, NULL), NULL));
  }
}

static Formula *normal_form(Template *t, CxxFunc *fn) {
  bool *done = t ? &t->has_normal : &fn->has_normal;
  Formula **f = t ? &t->normal : &fn->normal;
  if (*done)
    return *f;
  *done = true;
  TryNormal n = {t, fn};
  if (t ? !t->first.params->constrained && !t->trailing : !fn->requires_tok)
    return NULL;
  SavedState saved;
  save_state(&saved);
  if (cxx_try(try_normal, &n))
    *f = n.f;
  restore_state(&saved);
  return *f;
}

// Whether something in r follows from all of l. Each step takes one formula
// apart; more than MAX_STEPS of them count as no.
#define MAX_STEPS 20000
static bool follows(Known *l, Known *r, int *steps) {
  if (++*steps > MAX_STEPS)
    return false;
  for (Known *k = l; k; k = k->next) {
    Formula *f = k->f;
    if (f->kind == FM_ATOM)
      continue;
    k->f = f->l;
    bool ok;
    if (f->kind == FM_AND) {
      Known more = {l, f->r};
      ok = follows(&more, r, steps);
    } else {
      ok = follows(l, r, steps);
      k->f = f->r;
      ok = ok && follows(l, r, steps);
    }
    k->f = f;
    return ok;
  }
  for (Known *k = r; k; k = k->next) {
    Formula *f = k->f;
    if (f->kind == FM_ATOM)
      continue;
    k->f = f->l;
    bool ok;
    if (f->kind == FM_OR) {
      Known more = {r, f->r};
      ok = follows(l, &more, steps);
    } else {
      ok = follows(l, r, steps);
      k->f = f->r;
      ok = ok && follows(l, r, steps);
    }
    k->f = f;
    return ok;
  }
  for (Known *a = l; a; a = a->next)
    for (Known *b = r; b; b = b->next)
      if (a->f->tok == b->f->tok && (a->f->args == b->f->args || (a->f->args && b->f->args && same_args(a->f->args, b->f->args))))
        return true;
  return false;
}

static bool subsumes(Formula *a, Formula *b) {
  if (!a || !b)
    return !b;
  Known l = {NULL, a}, r = {NULL, b};
  int steps = 0;
  return follows(&l, &r, &steps);
}

static int compare_formulas(Formula *a, Formula *b) {
  if (!a && !b)
    return 0;
  bool ab = subsumes(a, b), ba = subsumes(b, a);
  return ab == ba ? 0 : ab ? -1 : 1;
}

// -1 if a's constraints say more than b's, 1 if b's do, else 0.
int compare_constraints(Template *a, Template *b) {
  return compare_formulas(normal_form(a, NULL), normal_form(b, NULL));
}

int compare_function_constraints(CxxFunc *a, CxxFunc *b) {
  if (!a->requires_tok && !b->requires_tok)
    return 0;
  return compare_formulas(normal_form(NULL, a), normal_form(NULL, b));
}

static bool same_range(Token *a, Token *ae, Scope *as, Token *b, Token *be, Scope *bs) {
  if (!a || !b)
    return !a && !b;
  Dep x = {.kind = DEP_TOKENS, .tok = a, .end = ae, .scope = as}, y = {.kind = DEP_TOKENS, .tok = b, .end = be, .scope = bs};
  return same_dep(&x, &y);
}

bool same_clause(Token *a, Scope *as, Token *b, Scope *bs) {
  return same_range(a, a ? skip_requires_clause(a) : NULL, as, b, b ? skip_requires_clause(b) : NULL, bs);
}

// The same for functions that are no templates: their clauses may have no
// meaning yet, so only the tokens count.
bool spells_same_clause(Token *a, Token *b) {
  if (!a || !b || a == b)
    return a == b;
  Token *ae = skip_requires_clause(a), *be = skip_requires_clause(b);
  for (; a != ae && b != be; a = a->next, b = b->next)
    if (a->kind != b->kind || a->len != b->len || memcmp(a->loc, b->loc, a->len))
      return false;
  return a == ae && b == be;
}

// Whether two template-heads have the same constraints.
bool same_constraints(TParams *a, TParams *b) {
  if (!a->constrained && !b->constrained)
    return true;
  for (int i = 0; i < a->n; i++) {
    Token *x = a->p[i].concept, *y = b->p[i].concept;
    if (!same_range(x, x ? skip_type_constraint(x) : NULL, a->scope, y, y ? skip_type_constraint(y) : NULL, b->scope))
      return false;
  }
  return same_clause(a->requires_tok, a->scope, b->requires_tok, b->scope);
}

//
// Parameters declared with auto
//

static Token *add_token(TokenList *l, Token *tok) {
  Token *t = xcalloc(1, sizeof(Token));
  *t = *tok;
  t->next = NULL;
  if (is(t, T_LT))
    t->str = NULL;                     // where the '>' of the copied tokens is
  *l->tail = t;
  l->tail = &t->next;
  return t;
}

void add_tokens(TokenList *l, Token *tok, Token *end) {
  for (; tok != end; tok = tok->next)
    add_token(l, tok);
}

void add_id(TokenList *l, int id) {
  Token *t = add_token(l, l->at);
  t->kind = isalpha((unsigned char)*token_spelling(id)) ? TK_KEYWORD : TK_PUNCT;
  t->val = id;
  t->str = NULL;
}

static void add_param_name(TokenList *l, int i) {
  Token *t = add_token(l, l->at);
  t->kind = TK_IDENT;
  t->val = 0;
  char *s = format("auto:%d", i + 1);
  t->str = (char *)intern_name(s, strlen(s));
}

// Whether one of the parameters in the parentheses at tok is declared with
// auto.
bool has_auto_param(Token *tok) {
  Token *end = skip_balanced(tok);
  for (tok = tok->next; tok->next != end;) {
    if (is(tok, T_AUTO))
      return true;
    tok = is(tok, T_LPAREN) || is(tok, T_LBRACE) || is(tok, T_LBRACKET) ? skip_balanced(tok) : tok->next;
  }
  return false;
}

// Copies the parameters at tok to sig with a name in the place of each auto,
// and adds the template parameters with these names to head, which has n.
Token *name_auto_params(TokenList *head, TokenList *sig, Token *tok, int n) {
  int nauto = 0;
  Token *end = skip_balanced(tok);
  add_token(sig, tok);
  for (tok = tok->next; tok->next != end;) {
    Token *constraint = tok, *a;
    if (is_constrained_auto(&a, tok))
      tok = a;
    if (is(tok, T_AUTO)) {
      sig->at = head->at = tok;
      add_param_name(sig, nauto);
      if (n++)
        add_id(head, T_COMMA);
      if (constraint == tok)
        add_id(head, T_CLASS);
      else
        add_tokens(head, constraint, tok);
      Token *t = tok->next;
      while (t->next != end && !is(t, T_COMMA) && !is(t, T_ELLIPSIS) && !is(t, T_ASSIGN))
        t = is(t, T_LPAREN) && !is(t->next, T_AND) && !is(t->next, T_STAR) && !is(t->next, T_ANDAND) ? skip_balanced(t) : t->next;
      if (is(t, T_ELLIPSIS))
        add_id(head, T_ELLIPSIS);
      add_param_name(head, nauto++);
      tok = tok->next;
      continue;
    }
    Token *to = is(tok, T_LPAREN) || is(tok, T_LBRACE) || is(tok, T_LBRACKET) ? tok->next : NULL;
    if (to && (is(to, T_AND) || is(to, T_ANDAND) || is(to, T_STAR)))
      to = NULL;                       // a declarator
    to = to ? skip_balanced(tok) : tok->next;
    add_tokens(sig, tok, to);
    tok = to;
  }
  add_token(sig, tok);
  return end;
}

// If the declaration at tok, whose own template-head starts at `head` (or is
// NULL), is of a function with such parameters: the declaration of the
// template that it means.
Token *abbreviated_template(Token *tok, Token *own) {
  Token *paren = tok;
  for (Token *prev = NULL;;) {
    if (paren->kind == TK_EOF || is(paren, T_SEMI) || is(paren, T_LBRACE) || is(paren, T_RBRACE) || is(paren, T_COLON) ||
        (is(paren, T_ASSIGN) && !(prev && is(prev, T_OPERATOR))))
      return NULL;
    if (is(paren, T_LPAREN) && !(prev && is(prev, T_DECLTYPE)) && has_auto_param(paren))
      break;
    prev = paren;
    paren = is(paren, T_LPAREN) ? skip_balanced(paren) : paren->next;
  }
  TokenList head = {.at = tok}, sig = {.at = tok};
  head.tail = &head.first;
  sig.tail = &sig.first;
  add_id(&head, T_TEMPLATE);
  add_id(&head, T_LT);
  Token *gt = own ? skip_angles(own->next) : NULL;
  if (gt)
    add_tokens(&head, own->next->next, gt);
  Token *rest = name_auto_params(&head, &sig, paren, own && own->next->next != gt);
  add_id(&head, T_GT);
  if (gt)
    add_tokens(&head, gt->next, tok);  // a requires-clause
  add_tokens(&head, tok, paren);
  *head.tail = sig.first;
  *sig.tail = rest;
  return head.first;
}
