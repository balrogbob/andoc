// cxx_init.c - initialization, temporaries, destruction, new and delete.
//
// Whatever has to be undone when an exception passes goes through two places:
// finish_expr() for the temporaries of a full-expression and close_scope() for
// the variables of a block. cleanup_region() is where they will put an ND_TRY.
#include "cxx.h"
#include "cxx_parse.h"

//
// Class prvalues: the initialization of an object that is not chosen yet
//

// A node that stands for the object of a class prvalue.
bool is_hole(Node *n) {
  return n->kind == ND_VAR && !n->var;
}

Node *new_prvalue(Type *ty, Token *tok, Node **dest) {
  Node *p = new_node(ND_CXX_PRV, tok);
  p->ty = ty;
  p->cat = CAT_PRVALUE;
  p->cxx = xcalloc(1, sizeof(CxxInfo));
  Node *d = new_node(ND_VAR, tok);
  d->ty = ty;
  d->cxx = p->cxx;
  p->cxx->dests = d;
  *dest = d;
  return p;
}

// Any expression of class type and prvalue category as an ND_CXX_PRV.
Node *as_prvalue(Node *n) {
  if (n->kind == ND_CXX_PRV)
    return n;
  if (is_glvalue(n))
    return convert(n, uncv(n->ty), NULL, n->tok);
  if (n->kind == ND_COMMA) {
    Node *r = as_prvalue(n->rhs);
    r->cxx->init = comma(n->lhs, r->cxx->init);
    return r;
  }
  Node *dest;
  Node *p = new_prvalue(uncv(n->ty), n->tok, &dest);
  p->cxx->init = assign_node(dest, n);
  return p;
}

// Lets the prvalue initialize dst. The result is void, or NULL if there is
// nothing to do.
Node *init_from_prvalue(Node *dst, Node *prv) {
  CxxInfo *x = prv->cxx;
  for (Node *d = x->dests, *next; d; d = next) {
    next = d->next;
    Type *ty = d->ty;
    if (is_hole(dst)) {
      d->cxx = dst->cxx;
      d->next = dst->cxx->dests;
      dst->cxx->dests = d;
    } else {
      *d = *copy_glvalue(dst);
      d->ty = ty;
    }
  }
  x->dests = NULL;
  return x->init;
}

static Node *each_element(Node *dst, Type *ty, Node *(*init)(Node *, Type *, Token *), Token *tok);

static Node *comma_list(Node **v, int n) {
  if (n == 0)
    return NULL;
  if (n == 1)
    return v[0];
  return comma(comma_list(v, n / 2), comma_list(v + n / 2, n - n / 2));
}

typedef struct {
  Node **v;
  int n, cap;
} NodeList;

static void add(NodeList *l, Node *n) {
  if (!n)
    return;
  if (l->n == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 8;
    l->v = realloc(l->v, l->cap * sizeof(Node *));
  }
  l->v[l->n++] = n;
}

static Node *join(NodeList *l) {
  Node *n = comma_list(l->v, l->n);
  free(l->v);
  return n;
}

//
// Temporaries
//

// A local for the compiler's own use, never destroyed.
Obj *plain_temp(Type *ty, Token *tok) {
  return new_lvar("", ty, tok);
}

bool needs_destroy(Type *ty) {
  ty = elem_type(ty);
  return is_class(ty) && !ty->cls->trivial_dtor;
}

static Node *flag_value(Obj *flag, int v, Token *tok) {
  return assign_node(var_node(flag, tok), num(v, ty_char, tok));
}

// The object n has: a glvalue is itself, a prvalue goes to a temporary.
Node *materialize(Node *n) {
  if (n->kind == ND_CXX_LIST || n->ty->kind == TY_VOID)
    error_tok(n->tok, "a value is needed here");
  if (is_glvalue(n))
    return n;
  Token *tok = n->tok;
  Type *ty = n->ty;
  Obj *t = new_lvar("", uncv(ty), tok);
  Node *init;
  if (is_class(ty)) {
    require_complete(ty, tok);
    if (ty->cls->is_abstract)
      error_tok(tok, "a value of the abstract type '%s'", cxx_type_str(ty));
    init = init_from_prvalue(var_node(t, tok), as_prvalue(n));
  } else {
    init = assign_node(var_node(t, tok), n);
  }
  if (!cx.uneval) {
    Temp *e = xcalloc(1, sizeof(Temp));
    e->up = cx.temps;
    e->var = t;
    e->ty = uncv(ty);
    if (needs_destroy(ty)) {
      check_dtor(ty, tok);
      if (cx.cond) {
        e->flag = plain_temp(ty_char, tok);
        init = comma(init, flag_value(e->flag, 1, tok));
      }
    }
    cx.temps = e;
  }
  Node *r = var_node(t, tok);
  r->ty = ty;
  r->cat = CAT_XVALUE;
  return comma(init, r);
}

// What to run for an object when control leaves its lifetime.
static Node *undo_object(Node *obj, Type *ty, Obj *flag, Token *tok) {
  Node *d = destroy(obj, ty, tok);
  if (!flag)
    return d;
  Node *c = new_node(ND_COND, tok);
  c->cond = load(var_node(flag, tok));
  c->then = as_void(d, tok);
  c->els = num_void(tok);
  c->ty = ty_void;
  return c;
}

// The end of a full-expression: destroys its temporaries.
Node *finish_expr(Node *e) {
  Node *undo = NULL, *flags = NULL;
  for (Temp *t = cx.temps; t; t = t->up) {
    if (!needs_destroy(t->ty))
      continue;
    if (t->flag)
      flags = comma(flags, flag_value(t->flag, 0, t->var->tok));
    undo = comma(undo, undo_object(var_node(t->var, t->var->tok), t->ty, t->flag, t->var->tok));
  }
  cx.temps = NULL;
  return comma(flags, comma(e, undo));
}

bool has_destroyed_temps(void) {
  for (Temp *t = cx.temps; t; t = t->up)
    if (needs_destroy(t->ty))
      return true;
  return false;
}

// The same as finish_expr for an expression whose scalar value is wanted.
Node *full_expr_value(Node *e) {
  if (!has_destroyed_temps()) {
    cx.temps = NULL;
    return e;
  }
  Node *pre = NULL;
  Node *v = save_value(e, &pre);
  return comma(finish_expr(pre), v);
}

// The temporary whose object, or part of it, the glvalue n is.
static Temp *temp_of(Node *n) {
  for (;;) {
    if (n->kind == ND_COMMA)
      n = n->rhs;
    else if (n->kind == ND_MEMBER || (n->kind == ND_DEREF && (n->lhs->kind == ND_ADDR || n->lhs->kind == ND_ADD || n->lhs->kind == ND_CAST)))
      n = n->lhs;
    else if (n->kind == ND_ADDR || n->kind == ND_ADD || n->kind == ND_CAST)
      n = n->lhs;
    else
      break;
  }
  if (n->kind != ND_VAR || !n->var)
    return NULL;
  for (Temp *t = cx.temps; t; t = t->up)
    if (t->var == n->var)
      return t;
  return NULL;
}

// Temporaries that a reference being initialized is bound to live as long as
// the reference: they become static objects, or get a cleanup of their own.
// *pre receives what must run before the initialization.
void extend_temps(bool is_static, Decl *owner, Node **pre) {
  Temp **p = &cx.temps, *found = NULL;
  int n = 0;
  while (*p) {
    Temp *t = *p;
    if (!t->is_bound) {
      p = &t->up;
      continue;
    }
    *p = t->up;
    t->up = found;       // now oldest first
    found = t;
  }
  for (Temp *t = found; t; t = t->up) {
    Obj *o = t->var;
    if (is_static) {
      for (Obj **q = &cur_fn->locals; *q; q = &(*q)->next)
        if (*q == o) {
          *q = o->next;
          break;
        }
      o->is_local = false;
      o->name = mangle_ref_temp(owner, n++);
      o->is_definition = true;
      o->is_static = owner->is_internal || o->is_static;
      o->is_weak = !o->is_static && owner->is_inline;
      add_global(o);
      add_ref(o);
      if (needs_destroy(t->ty))
        *pre = comma(*pre, register_destructor(o, t->ty, o->tok));
    } else if (needs_destroy(t->ty)) {
      if (t->flag)
        *pre = comma(*pre, flag_value(t->flag, 0, o->tok));
      push_cleanup(var_node(o, o->tok), t->ty, t->flag, o->tok);
    }
  }
}

//
// Destruction
//

void check_dtor(Type *ty, Token *tok) {
  ty = elem_type(ty);
  if (!is_class(ty) || cx.uneval)
    return;
  CxxFunc *d = find_dtor(ty->cls);
  if (!d)
    return;
  if (d->is_deleted)
    error_tok(tok, "use of the deleted function '%s'", func_str(d));
  check_access(d->decl, NULL, tok);
  use_function(d);
}

static Node *destroy_element(Node *elem, void *arg) {
  return destroy(elem, elem->ty, arg);
}

// Destroys an object of exactly the type ty; NULL if there is nothing to do.
Node *destroy(Node *obj, Type *ty, Token *tok) {
  if (!needs_destroy(ty))
    return NULL;
  if (ty->kind == TY_ARRAY)
    return array_loop(obj, num((int64_t)ty->size / elem_type(ty)->size, ty_intptr, tok), elem_type(ty), true,
                      destroy_element, tok, tok);
  CxxFunc *d = find_dtor(ty->cls);
  use_function(d);
  Node *self = retype(addr_of(obj), pointer_to(uncv(ty)));
  Node *c = raw_call(fn_ref(dtor_obj(d, 1), tok), ty_void, &self, 1, tok);
  c->nothrow = true;
  return c;
}

// Something a scope's end has to destroy, or with ty NULL a mark that jumps
// must not pass.
void push_cleanup(Node *obj, Type *ty, Obj *flag, Token *tok) {
  Cleanup *c = xcalloc(1, sizeof(Cleanup));
  c->up = cx.cleanups;
  c->obj = obj;
  c->ty = ty && needs_destroy(ty) ? ty : NULL;
  c->flag = flag;
  c->tok = tok;
  c->after = cx.stmts;
  if (c->ty)
    check_dtor(ty, tok);
  cx.cleanups = c;
}

// The statements that destroy what is in scope at `from` and not at `to`.
// What `return` leaves is not the variable that is the result.
Node *run_cleanups(Cleanup *from, Cleanup *to, bool is_return) {
  Node head = {0}, *cur = &head;
  for (Cleanup *c = from; c != to; c = c->up)
    if (c->ty && !(is_return && c->is_result))
      cur = cur->next = expr_stmt(undo_object(copy_glvalue(c->obj), c->ty, c->flag, c->tok), c->tok);
  return head.next;
}

// The statements of a region during which an object lives, and what destroys
// it. With exceptions this becomes an ND_TRY.
Node *cleanup_region(Node *stmts, Node *undo) {
  Node **p = &stmts;
  while (*p)
    p = &(*p)->next;
  *p = undo;
  return stmts;
}

// The end of a block: every variable's region begins after the statement that
// initialized it.
void close_scope(Cleanup *to) {
  for (Cleanup *c = cx.cleanups; c != to; c = c->up)
    if (c->ty)
      *c->after = cleanup_region(*c->after, run_cleanups(c, c->up, false));
  while (*cx.stmts)
    cx.stmts = &(*cx.stmts)->next;
  cx.cleanups = to;
}

//
// Loops over arrays
//

// Runs f on each of the n elements (of type elem) of the object arr, last to
// first if backwards.
Node *array_loop(Node *arr, Node *n, Type *elem, bool backwards, Node *(*f)(Node *elem, void *arg), void *arg, Token *tok) {
  Type *pt = pointer_to(elem);
  Obj *p = plain_temp(pt, tok), *end = plain_temp(pt, tok);
  Node *base = retype(addr_of(arr), pt);
  Node *bytes = arith(T_STAR, n, num(elem->size, ty_intptr, tok), tok);
  Node *start = assign_node(var_node(backwards ? end : p, tok), base);
  Node *stop = new_node(ND_ADD, tok);
  stop->lhs = set_cat(var_node(backwards ? end : p, tok), CAT_PRVALUE);
  stop->rhs = bytes;
  stop->ty = pt;
  Node *last = assign_node(var_node(backwards ? p : end, tok), stop);

  Node *step = unary_op(backwards ? T_DEC : T_INC, var_node(p, tok), false, tok);
  Node *body = f(deref(set_cat(var_node(p, tok), CAT_PRVALUE), tok), arg);
  Node *loop = new_node(ND_FOR, tok);
  loop->brk_label = new_label();
  loop->cont_label = new_label();
  loop->cond = arith(T_NE, var_node(p, tok), var_node(end, tok), tok);
  loop->inc = backwards ? NULL : step;
  loop->then = new_block(body ? expr_stmt(body, tok) : NULL, tok);
  if (backwards) {
    Node *s = expr_stmt(step, tok);
    s->next = loop->then->body;
    loop->then->body = s;
  }
  Node *e = new_node(ND_STMT_EXPR, tok);
  e->ty = ty_void;
  Node *all = expr_stmt(start, tok);
  all->next = expr_stmt(last, tok);
  all->next->next = loop;
  e->body = new_block(all, tok);
  return e;
}

static int64_t element_count(Type *ty) {
  int64_t n = 1;
  for (; ty->kind == TY_ARRAY; ty = ty->base)
    n *= ty->array_len;
  return n;
}

//
// Initialization
//

static bool has_member_ptr(Type *ty) {
  ty = elem_type(ty);
  return is_class(ty) ? ty->cls->has_member_ptr : ty->mclass && ty->base->kind != TY_FUNC;
}

static Node *zero_element(Node *dst, Type *ty, Token *tok) {
  return zero_object(dst, tok);
}

// Zero bytes are not a null pointer to a data member.
static Node *null_member_ptrs(Node *dst, Token *tok) {
  Type *ty = dst->ty;
  if (ty->kind == TY_ARRAY)
    return each_element(dst, ty, zero_element, tok);
  NodeList l = {0};
  CxxClass *c = ty->cls;
  for (int i = 0; i < c->nbases; i++)
    if (has_member_ptr(c->bases[i].ty))
      add(&l, null_member_ptrs(direct_base(copy_glvalue(dst), &c->bases[i], tok), tok));
  for (int i = 0; i < c->nfields && !(c->is_union && i); i++)
    if (has_member_ptr(c->fields[i].member->ty))
      add(&l, zero_object(member_object(dst, c->fields[i].member, tok), tok));
  return join(&l);
}

static Node *zero_bytes(Node *dst, Token *tok);

Node *zero_object(Node *dst, Token *tok) {
  if ((dst->ty->kind == TY_ARRAY || is_class(dst->ty)) && has_member_ptr(dst->ty)) {
    Node *z = zero_bytes(copy_glvalue(dst), tok);
    return comma(z, null_member_ptrs(dst, tok));
  }
  return zero_bytes(dst, tok);
}

static Node *zero_bytes(Node *dst, Token *tok) {
  int64_t size = dst->ty->size;
  if (dst->ty->kind != TY_ARRAY && !is_struct_or_union(dst->ty))
    return assign_node(dst, zero_value(dst->ty, tok));
  if (dst->kind == ND_VAR && dst->var && dst->var->is_local && dst->var->ty->size == size) {
    Node *n = new_node(ND_MEMZERO, tok);
    n->var = dst->var;
    n->ty = ty_void;
    return n;
  }
  if (!size)
    return NULL;
  Type *vp = pointer_to(ty_void);
  Node *args[] = {retype(addr_of(dst), vp), num(0, ty_int, tok), num(size, ty_uintptr, tok)};
  Node *c = raw_call(fn_ref(runtime_fn("memset", vp, 3, vp, ty_int, ty_uintptr), tok), vp, args, 3, tok);
  c->nothrow = true;
  return c;
}

// Copies the bytes of a trivially copyable object, but not the tail padding,
// which may hold members of a derived class.
Node *copy_trivially(Node *dst, Node *src, Token *tok) {
  Type *ty = uncv(dst->ty);
  CxxClass *c = ty->cls;
  if (c->is_empty)
    return has_effects(src) ? src : NULL;
  if (c->base_ty) {
    dst = retype(addr_of(dst), pointer_to(c->base_ty));
    src = retype(addr_of(src), pointer_to(c->base_ty));
    dst = deref(dst, tok);
    src = deref(src, tok);
  } else {
    dst->ty = ty;
    if (src->kind == ND_COMMA)
      src->is_literal = true;
    src->ty = ty;
  }
  return assign_node(dst, src);
}

// Calls a constructor for dst; NULL if a trivial one has nothing to do.
Node *construct(Node *dst, CxxFunc *ctor, Node **args, int n, bool base, Token *tok) {
  if (ctor->is_deleted)
    error_tok(tok, "use of the deleted function '%s'", func_str(ctor));
  check_access(ctor->decl, NULL, tok);
  if (ctor->decl->deprecated)
    warn_if_deprecated(ctor->decl, tok);
  if (ctor->is_trivial) {
    if (!n && !ctor->nparams)
      return NULL;
    return copy_trivially(dst, materialize(convert_known(args[0], ctor->params[0].ty, NULL, tok)), tok);
  }
  use_function(ctor);
  Node **a = convert_args(ctor, args, &n, tok);
  CxxClass *c = ctor->cls;
  Node *self = retype(addr_of(dst), pointer_to(c->ty));
  Obj *f = base ? func_obj(ctor) : ctor_obj(ctor);
  Node *vtt = base && c->nvbases ? ctor_vtt_arg(c, tok) : NULL;
  return make_call(fn_ref(f, tok), ctor->ty, ctor, self, vtt, a, n, tok);
}

static void check_abstract(Type *ty, Token *tok) {
  if (ty->cls->is_abstract)
    error_tok(tok, "an object of the abstract type '%s'", cxx_type_str(ty));
}

typedef struct {
  Token *tok;
  Type *ty;
  Node *(*init)(Node *, Type *, Token *);
} ElemInit;

static Node *init_element(Node *e, void *arg) {
  ElemInit *a = arg;
  return a->init(e, a->ty, a->tok);
}

static Node *each_element(Node *dst, Type *ty, Node *(*init)(Node *, Type *, Token *), Token *tok) {
  ElemInit a = {tok, uncv(elem_type(ty)), init};
  return array_loop(dst, num(element_count(ty), ty_intptr, tok), a.ty, false, init_element, &a, tok);
}

// The default constructor that `T x;` calls.
static CxxFunc *pick_default(CxxClass *c, Token *tok) {
  if (!c->ctors)
    error_tok(tok, "'%s' has no default constructor", cxx_type_str(c->ty));
  CxxFunc *f = overload(c->ctors, NULL, NULL, NULL, 0, false, tok, true);
  if (!f)
    error_tok(tok, "'%s' has no default constructor", cxx_type_str(c->ty));
  return f;
}

Node *init_default(Node *dst, Type *ty, Token *tok) {
  Type *e = elem_type(ty);
  if (!is_class(e)) {
    if (is_ref(ty))
      error_tok(tok, "a reference needs an initializer");
    return NULL;
  }
  require_complete(e, tok);
  check_abstract(e, tok);
  CxxFunc *f = pick_default(e->cls, tok);
  if (f->is_trivial && !f->is_deleted) {
    check_access(f->decl, NULL, tok);
    return NULL;
  }
  if (ty->kind == TY_ARRAY)
    return each_element(dst, ty, init_default, tok);
  return construct(dst, f, NULL, 0, false, tok);
}

Node *init_value(Node *dst, Type *ty, Token *tok) {
  Type *e = elem_type(ty);
  if (is_ref(ty))
    error_tok(tok, "a reference needs an initializer");
  if (!is_class(e))
    return zero_object(dst, tok);
  require_complete(e, tok);
  check_abstract(e, tok);
  CxxFunc *f = pick_default(e->cls, tok);
  if (f->is_deleted)
    construct(dst, f, NULL, 0, false, tok);
  if (f->is_trivial)
    return zero_object(dst, tok);
  if (ty->kind == TY_ARRAY)
    return each_element(dst, ty, init_value, tok);
  Node *zero = f->is_user_provided ? NULL : zero_object(copy_glvalue(dst), tok);
  return comma(zero, construct(dst, f, NULL, 0, false, tok));
}

// Element i of the array object.
static Node *element(Node *arr, int64_t i, Token *tok) {
  Type *e = arr->ty->base;
  Node *p = retype(addr_of(copy_glvalue(arr)), pointer_to(e));
  if (i) {
    Node *a = new_node(ND_ADD, tok);
    a->lhs = p;
    a->rhs = num(i * e->size, ty_intptr, tok);
    a->ty = p->ty;
    p = a;
  }
  Node *d = new_node(ND_DEREF, tok);
  d->lhs = p;
  d->ty = e;
  return d;
}

static bool is_char_array(Type *ty) {
  return ty->kind == TY_ARRAY && ty->base->kind != TY_ARRAY && is_integer(ty->base) && (ty->base->kind == TY_CHAR || ty->base->chr);
}

static bool is_string(Node *e) {
  return e->kind == ND_VAR && e->var && e->ty->kind == TY_ARRAY && e->tok->kind == TK_STR && e->var->init_data;
}

// Whether the string literal e can initialize an array of type ty.
static bool string_fits(Type *ty, Node *e) {
  if (!is_char_array(ty) || !is_string(e))
    return false;
  Type *a = uncv(ty->base), *b = uncv(e->ty->base);
  return same_type(a, b) || (a->kind == TY_CHAR && !a->chr && (b == ty_char || b->chr == 2));
}

static Node *init_string(Node *dst, Type **ty, Node *e, Token *tok) {
  int n = e->ty->array_len;
  if ((*ty)->array_len < 0)
    *ty = array_of((*ty)->base, n);
  int len = (*ty)->array_len, size = (*ty)->base->size;
  if (n > len)
    error_tok(tok, "the string is too long for the array");
  Node *zero = NULL;
  if (n < len) {
    dst->ty = *ty;
    if (dst->kind == ND_VAR && dst->var && dst->var->ty->size < 0)
      dst->var->ty = *ty;
    zero = zero_object(copy_glvalue(dst), tok);
  }
  // Copied as a structure of the literal's size.
  Type *bytes = struct_type();
  bytes->size = n * size;
  bytes->align = size;
  Member *m = xcalloc(1, sizeof(Member));
  m->ty = array_of(uncv((*ty)->base), n);
  m->align = size;
  bytes->members = m;
  Node *to = deref(retype(addr_of(dst), pointer_to(bytes)), tok);
  Node *from = deref(retype(addr_of(e), pointer_to(bytes)), tok);
  return comma(zero, assign_node(to, from));
}

// dst is the reference itself, as a pointer.
static Node *init_reference(Node *dst, Type *ty, Node *e, Token *tok) {
  Node *g = convert(e, ty, "the initialization of a reference", tok);
  Temp *t = temp_of(g);
  if (t && !cx.in_ctor_init)
    t->is_bound = true;
  return assign_node(dst, retype(addr_of(g), dst->ty));
}

Node *init_copy(Node *dst, Type *ty, Node *e, Token *tok) {
  if (is_ref(ty))
    return init_reference(dst, ty, e, tok);
  if (e->kind == ND_CXX_LIST)
    return init_list(dst, ty, e, true, tok);
  if (ty->kind == TY_ARRAY) {
    if (string_fits(ty, e))
      return init_string(dst, &ty, e, tok);
    error_tok(tok, "an array needs a braced list as its initializer");
  }
  if (is_class(ty)) {
    require_complete(ty, tok);
    check_abstract(ty, tok);
    return init_from_prvalue(dst, convert(e, uncv(ty), "an initialization", tok));
  }
  Node *v = convert(e, ty, "an initialization", tok);
  if (v->kind == ND_COMMA && ty->kind == TY_STRUCT)
    v->is_literal = true;
  return assign_node(dst, v);
}

Node *init_direct(Node *dst, Type *ty, Node **args, int n, Token *tok) {
  if (n == 0)
    return init_value(dst, ty, tok);
  if (is_ref(ty)) {
    if (n > 1)
      error_tok(tok, "a reference is initialized with one value");
    return init_reference(dst, ty, args[0], tok);
  }
  if (!is_class(ty)) {
    if (n > 1 || ty->kind == TY_ARRAY) {
      if (n == 1 && string_fits(ty, args[0]))
        return init_copy(dst, ty, args[0], tok);
      error_tok(tok, "'%s' cannot be initialized with %d values in parentheses", cxx_type_str(ty), n);
    }
    Node *v = convert_direct(args[0], ty, tok);
    if (!v)
      return init_copy(dst, ty, args[0], tok);
    return assign_node(dst, v);
  }
  require_complete(ty, tok);
  check_abstract(ty, tok);
  ty = uncv(ty);
  CxxClass *c = ty->cls;
  Node *e = args[0];
  bool plain = e->kind != ND_CXX_LIST && e->kind != ND_CXX_SET;
  if (n == 1 && plain && is_class(e->ty) && e->ty->cls == c && cat_of(e) == CAT_PRVALUE)
    return init_from_prvalue(dst, as_prvalue(e));
  if (n == 1 && plain && is_class(e->ty) && !derived_from(e->ty->cls, c)) {
    // A conversion function of the argument makes the object itself.
    CxxFunc *f = overload(c->ctors, NULL, NULL, args, 1, false, tok, true);
    if (!f || is_copy_ctor(f, false) || is_copy_ctor(f, true)) {
      f = explicit_conversion(e, ty, tok);
      if (f && !f->is_ctor && !is_ref(f->ty->return_ty)) {
        Node *r = call_function(f, materialize(e), NULL, 0, false, tok);
        if (r->ty->cls == c)
          return init_from_prvalue(dst, as_prvalue(r));
        args[0] = r;
      }
    }
  }
  return construct(dst, overload(c->ctors, NULL, NULL, args, n, false, tok, false), args, n, false, tok);
}

typedef struct {
  Node **el;
  int n, i;
  Name **names;     // designated initializers
} Cursor;

static Node *init_aggregate(Node *dst, Type *ty, Cursor *cur, Token *tok);

// A default member initializer, parsed again for this object. self is the
// object it is in, or NULL in a constructor.
Node *default_member_init(CxxClass *c, Field *f, Node *dst, Node *self) {
  Cx saved = cx;
  Node *pre = NULL;
  Token *tok = f->init;
  cx.scope = c->scope;
  cx.seq_limit = c->end_seq ? c->end_seq : INT32_MAX;
  if (self) {
    Obj *p = plain_temp(pointer_to(c->ty), tok);
    pre = assign_node(var_node(p, tok), retype(addr_of(copy_glvalue(self)), p->ty));
    cx.this_obj = p;
    cx.this_cls = c;
    cx.this_cv = 0;
  }
  Token *end;
  Type *ty = f->member->ty;
  bool is_list;
  Node *init = parse_initializer(&end, tok, dst, &ty, &is_list);
  Temp *temps = cx.temps;
  cx = saved;
  cx.temps = temps;
  return comma(pre, init);
}

// What a member without an initializer in a braced list gets.
static Node *init_missing(CxxClass *c, Field *f, Node *dst, Node *obj, Token *tok) {
  Type *ty = f->member->ty;
  if (f->init)
    return default_member_init(c, f, dst, obj);
  if (is_ref(ty))
    error_tok(tok, "a reference member is not initialized");
  if (f->anon || is_class(ty)) {
    Node *list = new_node(ND_CXX_LIST, tok);
    list->ty = ty_void;
    list->cxx = xcalloc(1, sizeof(CxxInfo));
    return init_list(dst, ty, list, true, tok);
  }
  return init_value(dst, ty, tok);
}

static bool is_aggregate(Type *ty) {
  return ty->kind == TY_ARRAY || (is_class(ty) && (require_complete(ty, NULL), ty->cls->is_aggregate));
}

// The next initializer of the list, for one element of the aggregate.
static Node *init_next(Node *dst, Type *ty, Cursor *cur, Token *tok) {
  Node *e = cur->el[cur->i];
  if (e->kind == ND_CXX_LIST) {
    cur->i++;
    return is_ref(ty) ? init_copy(dst, ty, e, e->tok) : init_list(dst, ty, e, true, e->tok);
  }
  if (ty->kind == TY_ARRAY ? !string_fits(ty, e) : is_aggregate(ty) && !converts(e, uncv(ty)))
    return init_aggregate(dst, ty, cur, tok);         // its braces were left out
  cur->i++;
  check_narrowing(e, ty, e->tok);
  return init_copy(dst, ty, e, e->tok);
}

// The object as a glvalue of the member, and of a reference member itself.
Node *member_object(Node *obj, Member *m, Token *tok) {
  Node *n = new_node(ND_MEMBER, tok);
  n->lhs = copy_glvalue(obj);
  n->member = m;
  n->ty = m->ty;
  return n;
}

static bool zero_is_enough(Type *ty) {
  ty = elem_type(ty);
  if (!is_class(ty))
    return !ty->mclass;
  require_complete(ty, NULL);
  return ty->cls->trivial_default && ty->cls->is_pod && !ty->cls->has_member_ptr;
}

static Node *init_aggregate(Node *dst, Type *ty, Cursor *cur, Token *tok) {
  NodeList l = {0};
  if (ty->kind == TY_ARRAY) {
    int64_t len = ty->array_len;
    if (len > cur->n - cur->i && zero_is_enough(ty->base) && !is_hole(dst)) {
      Node *z = copy_glvalue(dst);
      z->ty = ty;
      add(&l, zero_object(z, tok));
      for (int64_t i = 0; i < len && cur->i < cur->n; i++)
        add(&l, init_next(element(dst, i, tok), ty->base, cur, tok));
      return join(&l);
    }
    int64_t i = 0;
    for (; i < len && cur->i < cur->n; i++)
      add(&l, init_next(element(dst, i, tok), ty->base, cur, tok));
    if (i < len) {
      Node *rest = element(dst, i, tok);
      Type *t = array_of(ty->base, len - i);
      rest = deref(retype(addr_of(rest), pointer_to(t)), tok);
      add(&l, init_empty(rest, t, tok));
    }
    return join(&l);
  }
  CxxClass *c = ty->cls;
  for (int i = 0; i < c->nbases; i++) {
    Node *b = direct_base(copy_glvalue(dst), &c->bases[i], tok);
    if (cur->i < cur->n)
      add(&l, init_next(b, c->bases[i].ty, cur, tok));
    else
      add(&l, init_empty(b, c->bases[i].ty, tok));
  }
  bool any = false;
  for (int i = 0; i < c->nfields; i++) {
    Field *f = &c->fields[i];
    if (!f->decl && !f->anon)
      continue;
    if (c->is_union && any)
      break;
    if (cur->names && cur->i < cur->n) {
      Node *m = member_object(dst, f->member, tok);
      if (f->decl && f->decl->name == cur->names[cur->i]) {
        add(&l, init_next(m, f->member->ty, cur, tok));
        any = true;
        continue;
      }
      if (f->anon && lookup_class(f->anon, cur->names[cur->i], LK_ALL)) {
        add(&l, init_aggregate(m, f->member->ty, cur, tok));
        any = true;
        continue;
      }
      if (!c->is_union)
        add(&l, init_missing(c, f, m, dst, tok));
      continue;
    }
    if (c->is_union && cur->i >= cur->n) {
      // The member with a default initializer, or the first.
      for (int k = i; k < c->nfields; k++)
        if (c->fields[k].init)
          f = &c->fields[k];
    }
    any = true;
    Node *m = member_object(dst, f->member, tok);
    if (cur->i < cur->n)
      add(&l, init_next(m, f->member->ty, cur, tok));
    else
      add(&l, init_missing(c, f, m, dst, tok));
  }
  return join(&l);
}

// Initialization with {}.
Node *init_empty(Node *dst, Type *ty, Token *tok) {
  Type *e = elem_type(ty);
  if (is_class(e)) {
    require_complete(e, tok);
    if (e->cls->is_aggregate && !e->cls->trivial_default) {
      if (ty->kind == TY_ARRAY)
        return each_element(dst, ty, init_empty, tok);
      Cursor cur = {0};
      return init_aggregate(dst, ty, &cur, tok);
    }
  }
  return init_value(dst, ty, tok);
}

// An array from a braced list; *ty gets the length if it had none.
Node *init_array_list(Node *dst, Type **ty, Node *list, Token *tok) {
  CxxInfo *x = list->cxx;
  if (x->n == 1 && x->elems[0]->kind != ND_CXX_LIST && string_fits(*ty, x->elems[0]))
    return init_string(dst, ty, x->elems[0], tok);
  Cursor cur = {x->elems, x->n, 0};
  if ((*ty)->array_len < 0) {
    NodeList l = {0};
    Type *e = (*ty)->base;
    int64_t i = 0;
    dst->ty = *ty;
    for (; cur.i < cur.n; i++)
      add(&l, init_next(element(dst, i, tok), e, &cur, tok));
    if (!i)
      error_tok(tok, "an array of unknown size is initialized with {}");
    *ty = array_of(e, i);
    return join(&l);
  }
  Node *n = x->n ? init_aggregate(dst, *ty, &cur, tok) : init_empty(dst, *ty, tok);
  if (cur.i < cur.n)
    error_tok(cur.el[cur.i]->tok, "too many initializers for '%s'", cxx_type_str(*ty));
  return n;
}

Node *init_list(Node *dst, Type *ty, Node *list, bool copy, Token *tok) {
  CxxInfo *x = list->cxx;
  if (is_ref(ty))
    return init_reference(dst, ty, list, tok);
  if (x->names && !is_class(ty))
    error_tok(tok, "only a class can have designated initializers");
  if (ty->kind == TY_ARRAY)
    return init_array_list(dst, &ty, list, tok);
  if (!is_class(ty)) {
    if (x->n == 0)
      return zero_object(dst, tok);
    if (x->n > 1 || x->elems[0]->kind == ND_CXX_LIST)
      error_tok(tok, "'%s' cannot be initialized with this list", cxx_type_str(ty));
    Node *e = x->elems[0];
    if (!copy && ty->kind == TY_ENUM && ty->is_enum_fixed && opt_cxx_version >= 201703 && is_integer(e->ty) &&
        !(e->ty->kind == TY_ENUM && e->ty->is_scoped) && !same_type_nocv(e->ty, ty)) {
      check_narrowing(e, ty->enum_base, tok);
      return assign_node(dst, cast(load(e), uncv(ty)));
    }
    check_narrowing(e, ty, tok);
    return copy ? init_copy(dst, ty, x->elems[0], tok) : init_direct(dst, ty, x->elems, 1, tok);
  }
  require_complete(ty, tok);
  check_abstract(ty, tok);
  ty = uncv(ty);
  CxxClass *c = ty->cls;
  Node *e = x->n == 1 ? x->elems[0] : NULL;
  if (e && e->kind != ND_CXX_LIST && e->kind != ND_CXX_SET && is_class(e->ty) && derived_from(e->ty->cls, c))
    return copy ? init_copy(dst, ty, e, tok) : init_direct(dst, ty, &e, 1, tok);
  if (c->is_aggregate) {
    Cursor cur = {x->elems, x->n, 0, x->names};
    Node *n = init_aggregate(dst, ty, &cur, tok);
    if (cur.i < cur.n && x->names)
      error_tok(cur.el[cur.i]->tok, "the designator '%s' names no member of '%s' after the one before it", x->names[cur.i]->s,
                cxx_type_str(ty));
    if (cur.i < cur.n)
      error_tok(cur.el[cur.i]->tok, "too many initializers for '%s'", cxx_type_str(ty));
    return n;
  }
  if (x->names)
    error_tok(tok, "'%s' is no aggregate and cannot have designated initializers", cxx_type_str(ty));
  if (x->n == 0 && default_ctor(c))
    return init_value(dst, ty, tok);
  CxxFunc *f = overload(c->ctors, NULL, NULL, x->elems, x->n, false, tok, false);
  if (copy && f->is_explicit)
    error_tok(tok, "the explicit constructor '%s' cannot be used here", func_str(f));
  for (int i = 0; i < x->n && i < f->nparams; i++)
    check_narrowing(x->elems[i], nonref(f->params[i].ty), tok);
  return construct(dst, f, x->elems, x->n, false, tok);
}

// In a braced list a conversion must not lose values.
void check_narrowing(Node *e, Type *ty, Token *tok) {
  if (e->kind == ND_CXX_LIST || e->kind == ND_CXX_SET || cx.uneval)
    return;
  Type *from = e->ty;
  if (!is_real(ty) || !is_real(from) || ty->mclass || from->mclass || same_type_nocv(ty, from))
    return;
  if (e->kind == ND_MEMBER)
    from = value_type(e);
  if (from->kind == TY_ENUM && from->enum_base)
    from = from->enum_base;
  if (ty->kind == TY_ENUM)
    return;
  bool narrow;
  if (is_flonum(from))
    narrow = !is_flonum(ty) || ty->size < from->size;
  else if (is_flonum(ty))
    narrow = true;
  else if (ty->kind == TY_BOOL)
    narrow = from->kind != TY_BOOL;
  else
    narrow = ty->size < from->size || (ty->size == from->size && ty->is_unsigned != from->is_unsigned) ||
             (ty->is_unsigned && !from->is_unsigned);
  if (from->kind == TY_BOOL && !is_flonum(ty))
    narrow = false;
  if (!narrow)
    return;
  Node *v;
  bool known = const_value(e, &v);
  if (known) {
    if (is_flonum(from) && is_flonum(ty))
      return;
    if (is_flonum(ty)) {
      long double x = from->is_unsigned ? (long double)(uint64_t)v->val : (long double)v->val;
      if (round_fp(x, ty) == x)
        return;
    } else if (is_integer(from)) {
      int64_t t = truncate_int(v->val, ty);
      bool neg_from = !from->is_unsigned && v->val < 0, neg_to = !ty->is_unsigned && t < 0;
      if (t == v->val && neg_from == neg_to)
        return;
    }
  }
  if (!known && !error_trap) {
    diag_tok(tok, DG_WARN, "narrowing", "narrowing conversion from '%s' to '%s' in a braced list", cxx_type_str(e->ty),
             cxx_type_str(ty));
    return;
  }
  error_tok(tok, "narrowing conversion from '%s' to '%s' in a braced list", cxx_type_str(e->ty), cxx_type_str(ty));
}

//
// new and delete
//

static Decl *allocation_set(Type *elem, int op, bool global) {
  Name *name = operator_name(op);
  if (!global && is_class(elem)) {
    Decl *d = lookup_class(elem->cls, name, LK_ALL);
    if (d)
      return d;
  }
  return declared_here(global_ns, name);
}

// The deallocation function for objects of the type: with a size if that is
// all there is, or for the global ones.
static CxxFunc *usual_delete(Type *elem, bool array, bool global, bool *sized, bool *aligned) {
  Decl *set = allocation_set(elem, array ? T_DELETE_ARRAY : T_DELETE, global);
  CxxFunc *best = NULL;
  int best_score = -1;
  bool over = elem->align > 16 && opt_cxx_version >= 201703;
  for (Decl *d = set; d; d = d->next) {
    CxxFunc *f = d->fn;
    bool s = false, a = false, ok = true;
    for (int i = 1; i < f->nparams; i++) {
      Type *t = f->params[i].ty;
      if (same_type(uncv(t), ty_uintptr) && i == 1)
        s = true;
      else if (t->kind == TY_ENUM && t->decl == align_val_decl)
        a = true;
      else
        ok = false;
    }
    if (!ok)
      continue;
    bool known = elem->size >= 0 && !(is_class(elem) && !elem->cls->is_complete);
    if (s && !known)
      continue;
    int score = (a == over) * 4 + (f->cls ? !s : s) * 2;
    if (score > best_score) {
      best = f;
      best_score = score;
      *sized = s;
      *aligned = a;
    }
  }
  return best;
}

static Node *call_delete(CxxFunc *f, Node *p, Node *size, bool sized, bool aligned, Type *elem, Token *tok) {
  check_access(f->decl, NULL, tok);
  Node *args[3];
  int n = 0;
  args[n++] = cast(p, pointer_to(ty_void));
  if (sized)
    args[n++] = size;
  if (aligned)
    args[n++] = num(elem->align, align_val_decl->ty, tok);
  return call_function(f, NULL, args, n, true, tok);
}

static int64_t cookie_size(Type *elem, bool wanted) {
  return wanted ? MAX(ty_uintptr->size, elem->align) : 0;
}

typedef struct {
  Token *tok;
  Type *ty;
} NewInit;

static Node *new_default(Node *e, void *arg) {
  NewInit *a = arg;
  return init_default(e, a->ty, a->tok);
}

static Node *new_value(Node *e, void *arg) {
  NewInit *a = arg;
  return init_value(e, a->ty, a->tok);
}

Node *new_expr(Token **rest, Token *tok, bool global) {
  Token *start = tok;
  tok = tok->next;
  Node **placement = NULL;
  int nplace = 0;
  if (is(tok, T_LPAREN) && !starts_type(tok->next))
    nplace = parse_args(&tok, tok, &placement);
  Type *ty;
  Node *count = NULL;
  if (is(tok, T_LPAREN)) {
    ty = parse_type_id_new(&tok, tok->next, true, &count);
    tok = skip_tok(tok, T_RPAREN);
  } else {
    ty = parse_type_id_new(&tok, tok, false, &count);
  }
  Node **args = NULL, *list = NULL;
  int n = -1;
  if (is(tok, T_LPAREN))
    n = parse_args(&tok, tok, &args);
  else if (is(tok, T_LBRACE))
    list = braced_list(&tok, tok);
  *rest = tok;
  if (uses_auto(ty)) {
    Node *e = n == 1 ? args[0] : list && list->cxx->n == 1 ? list->cxx->elems[0] : NULL;
    if (!e)
      error_tok(start, "'new auto' needs one initializer");
    ty = deduce_auto(ty, e, start);
  }
  if (is_ref(ty) || ty->kind == TY_FUNC || ty->kind == TY_VOID)
    error_tok(start, "new of the type '%s'", cxx_type_str(ty));
  bool array = ty->kind == TY_ARRAY;
  Type *elem = elem_type(ty);
  require_complete(elem, start);
  if (is_class(elem) && elem->cls->is_abstract)
    error_tok(start, "an object of the abstract type '%s'", cxx_type_str(elem));

  // The number of elements, of all dimensions.
  Node *pre = NULL, *total = NULL;
  int64_t inner = 1, known = -1;
  if (array) {
    Type *first = ty->base;
    inner = element_count(first);
    if (count) {
      count = convert(count, ty_uintptr, "the size of an array", start);
      Node *v;
      if (const_value(count, &v))
        known = v->val;
      total = known >= 0 ? num(known * inner, ty_uintptr, start)
                         : save_value(arith(T_STAR, count, num(inner, ty_uintptr, start), start), &pre);
      if (known >= 0)
        known *= inner;
    } else {
      if (ty->array_len < 0) {
        if (!list)
          error_tok(start, "new of an array of unknown size");
        ty = array_of(first, list->cxx->n);
      }
      known = element_count(ty);
      total = num(known, ty_uintptr, start);
    }
  }

  Decl *set = allocation_set(elem, array ? T_NEW_ARRAY : T_NEW, global);
  bool aligned = elem->align > 16 && opt_cxx_version >= 201703;
  Node **all = xcalloc(nplace + 2, sizeof(Node *));
  bool sized = false, al = false;
  bool wants_cookie = false;
  if (array) {
    CxxFunc *del = usual_delete(elem, true, global, &sized, &al);
    wants_cookie = needs_destroy(elem) || (sized && del && del->cls);
  }
  int64_t cookie = cookie_size(elem, wants_cookie);
  int k = 0;
  Node *size = num(elem->size, ty_uintptr, start);
  if (array) {
    size = arith(T_STAR, copy_glvalue(total), size, start);
    if (known >= 0)
      size = num(known * elem->size, ty_uintptr, start);
  }
  all[k++] = size;
  if (aligned)
    all[k++] = num(elem->align, align_val_decl->ty, start);
  for (int i = 0; i < nplace; i++)
    all[k++] = placement[i];
  CxxFunc *f = overload(set, NULL, NULL, all, k, false, start, aligned);
  if (!f && aligned) {
    for (int i = 0; i < nplace; i++)
      all[1 + i] = placement[i];
    f = overload(set, NULL, NULL, all, --k, false, start, false);
  }
  bool reserved = !f->cls && f->nparams == 2 && f->params[1].ty->kind == TY_PTR && f->params[1].ty->base->kind == TY_VOID;
  if (reserved && array)
    cookie = 0;
  if (cookie)
    all[0] = size->kind == ND_NUM ? num(size->val + cookie, ty_uintptr, start)
                                  : arith(T_PLUS, size, num(cookie, ty_uintptr, start), start);
  check_access(f->decl, is_class(elem) && f->cls ? elem->cls : NULL, start);
  Node *mem = call_function(f, NULL, all, k, true, start);

  Type *pt = pointer_to(uncv(elem));
  Obj *p = plain_temp(pt, start);
  Node *make = NULL;
  if (cookie) {
    Obj *raw = plain_temp(pointer_to(ty_char), start);
    pre = comma(pre, assign_node(var_node(raw, start), cast(mem, raw->ty)));
    Node *base = set_cat(var_node(raw, start), CAT_PRVALUE);
    Node *at = arith(T_PLUS, base, num(cookie, ty_intptr, start), start);
    Node *slot = arith(T_PLUS, copy_glvalue(base), num(cookie - ty_uintptr->size, ty_intptr, start), start);
    make = assign_node(deref(cast(slot, pointer_to(ty_uintptr)), start), copy_glvalue(total));
    pre = comma(pre, assign_node(var_node(p, start), cast(at, pt)));
  } else {
    pre = comma(pre, assign_node(var_node(p, start), cast(mem, pt)));
  }

  Node *obj = deref(set_cat(var_node(p, start), CAT_PRVALUE), start);
  Node *init = NULL;
  if (!array) {
    if (list)
      init = init_list(obj, uncv(ty), list, false, start);
    else if (n > 0)
      init = init_direct(obj, uncv(ty), args, n, start);
    else if (n == 0)
      init = init_value(obj, uncv(ty), start);
    else
      init = init_default(obj, uncv(ty), start);
  } else if (list && list->cxx->n) {
    Type *t = !count ? ty : array_of(ty->base, known < 0 ? list->cxx->n : known / inner);
    init = init_array_list(deref(retype(addr_of(obj), pointer_to(t)), start), &t, list, start);
    if (known < 0) {                    // the others, whose number is not known
      int64_t done = list->cxx->n * inner;
      Node *rest = deref(arith(T_PLUS, addr_of(copy_glvalue(obj)), num(done, ty_intptr, start), start), start);
      NewInit a = {start, uncv(elem)};
      init = comma(init, array_loop(rest, arith(T_MINUS, copy_glvalue(total), num(done, ty_uintptr, start), start), a.ty,
                                    false, new_value, &a, start));
    }
  } else if (n > 0) {
    error_tok(start, "an array is initialized with a braced list");
  } else {
    bool value = n == 0 || list;
    NewInit a = {start, uncv(elem)};
    bool trivial = is_class(elem) ? pick_default(elem->cls, start)->is_trivial : true;
    if (!trivial)
      init = array_loop(obj, copy_glvalue(total), a.ty, false, value ? new_value : new_default, &a, start);
    else if (value && !elem->mclass) {
      Type *vp = pointer_to(ty_void);
      Node *a3[] = {retype(addr_of(obj), vp), num(0, ty_int, start),
                    arith(T_STAR, copy_glvalue(total), num(elem->size, ty_uintptr, start), start)};
      init = raw_call(fn_ref(runtime_fn("memset", vp, 3, vp, ty_int, ty_uintptr), start), vp, a3, 3, start);
    }
  }
  init = comma(make, init);
  if (init && f->ty->is_noexcept && !reserved) {        // may return a null pointer
    Node *c = new_node(ND_COND, start);
    c->cond = arith(T_NE, var_node(p, start), num(0, pt, start), start);
    c->then = as_void(init, start);
    c->els = num_void(start);
    c->ty = ty_void;
    init = c;
  }
  Node *r = set_cat(var_node(p, start), CAT_PRVALUE);
  r->ty = pointer_to(array ? ty->base : ty);
  return comma(comma(pre, init), r);
}

Node *delete_expr(Token **rest, Token *tok, bool global) {
  Token *start = tok;
  tok = tok->next;
  bool array = is(tok, T_LBRACKET) && is(tok->next, T_RBRACKET);
  if (array)
    tok = tok->next->next;
  Node *e = parse_unary_operand(rest, tok);
  if (e->kind != ND_CXX_SET && is_class(e->ty)) {
    e = to_builtin(e, WANT_POINTER, start);
    if (!e)
      error_tok(start, "delete of a value that is not a pointer");
  }
  e = load(e);
  if (e->ty->kind != TY_PTR || e->ty->is_nullptr || e->ty->base->kind == TY_FUNC || e->ty->base->kind == TY_VOID)
    error_tok(start, "delete of a value of type '%s'", cxx_type_str(e->ty));
  Type *ty = e->ty->base, *elem = uncv(elem_type(ty));
  Node *pre = NULL;
  Obj *p = plain_temp(pointer_to(elem), start);
  pre = assign_node(var_node(p, start), cast(e, p->ty));
#define PTR() set_cat(var_node(p, start), CAT_PRVALUE)
  bool complete = !is_class(elem) || elem->cls->is_complete;
  if (complete)
    check_dtor(elem, start);
  Node *act = NULL;
  bool sized, aligned;
  if (!array && complete && is_class(elem) && find_dtor(elem->cls)->is_virtual) {
    CxxFunc *d = find_dtor(elem->cls);
    if (global) {
      // The complete object's address, before it is destroyed.
      Obj *whole = plain_temp(pointer_to(ty_void), start);
      act = assign_node(var_node(whole, start), complete_object(PTR(), start));
      act = comma(act, call_function(d, deref(PTR(), start), NULL, 0, false, start));
      CxxFunc *f = usual_delete(elem, false, true, &sized, &aligned);
      act = comma(act, call_delete(f, set_cat(var_node(whole, start), CAT_PRVALUE), num(elem->size, ty_uintptr, start), sized, aligned, elem, start));
    } else {
      Node *self = PTR();
      Node *callee = virtual_callee(&self, d, start, 1);
      act = raw_call(callee, ty_void, &self, 1, start);
    }
  } else {
    CxxFunc *f = usual_delete(elem, array, global, &sized, &aligned);
    if (!f)
      error_tok(start, "no operator delete for '%s'", cxx_type_str(elem));
    Node *size = num(complete ? elem->size : 1, ty_uintptr, start);
    if (!array) {
      act = complete ? destroy(deref(PTR(), start), elem, start) : NULL;
      act = comma(act, call_delete(f, PTR(), size, sized, aligned, elem, start));
    } else {
      bool wanted = complete && (needs_destroy(elem) || (sized && f->cls));
      int64_t cookie = cookie_size(elem, wanted);
      Node *mem = PTR();
      if (cookie) {
        Obj *n = plain_temp(ty_uintptr, start);
        Node *slot = arith(T_MINUS, cast(PTR(), pointer_to(ty_uintptr)), num(1, ty_intptr, start), start);
        act = assign_node(var_node(n, start), load(deref(slot, start)));
        if (needs_destroy(elem))
          act = comma(act, array_loop(deref(PTR(), start), set_cat(var_node(n, start), CAT_PRVALUE), elem, true, destroy_element, start, start));
        mem = arith(T_MINUS, cast(PTR(), pointer_to(ty_char)), num(cookie, ty_intptr, start), start);
        size = arith(T_PLUS, arith(T_STAR, set_cat(var_node(n, start), CAT_PRVALUE), size, start), num(cookie, ty_uintptr, start), start);
      } else if (sized && !f->cls) {
        // Without a cookie the size is not known.
        for (Decl *d = allocation_set(elem, T_DELETE_ARRAY, true); d; d = d->next)
          if (d->fn->nparams == 1)
            f = d->fn;
        sized = aligned = false;
      }
      act = comma(act, call_delete(f, mem, size, sized, aligned, elem, start));
    }
  }
#undef PTR
  Node *c = new_node(ND_COND, start);
  c->cond = arith(T_NE, var_node(p, start), num(0, p->ty, start), start);
  c->then = as_void(act, start);
  c->els = num_void(start);
  c->ty = ty_void;
  return comma(pre, c);
}

// What a deleting destructor does last.
Node *delete_object(Type *ty, Node *p, Token *tok) {
  bool sized, aligned;
  CxxFunc *f = usual_delete(ty, false, false, &sized, &aligned);
  if (!f)
    error_tok(tok, "no operator delete for '%s'", cxx_type_str(ty));
  return call_delete(f, p, num(ty->size, ty_uintptr, tok), sized, aligned, ty, tok);
}
