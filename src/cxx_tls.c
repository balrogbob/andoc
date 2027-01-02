// cxx_tls.c - thread_local variables of namespaces and classes whose
// initialization or destruction runs code. __tls_init does it for all of the
// file, the first time a thread uses one: other code gets at such a variable
// through the function _ZTW<name>, which calls _ZTH<name>, an alias of
// __tls_init, before it returns the address.
#include "cxx.h"

typedef struct Wrapper Wrapper;
struct Wrapper {
  Wrapper *next;
  Decl *v;
  Obj *fn;
};

static Wrapper *wrappers;
static Obj *init_fn;               // __tls_init
static Node **init_tail;

static bool needs_wrapper(Decl *v) {
  if (!v->is_tls || v->is_gnu_tls || cx.uneval || function_around(v->scope))
    return false;
  if (v->is_constinit && !(is_class(elem_type(v->ty)) && needs_destroy(v->ty)))
    return false;
  return !v->is_init || v->is_tls_dynamic;
}

static Obj *make_function(char *name, Type *ret, Decl *v) {
  Obj *fn = new_obj(name, func_type(ret), v->tok);
  fn->is_function = true;
  add_global(fn);
  return fn;
}

// The variable's Obj as an expression, for code that is not its initializer.
Node *tls_variable(Decl *v, Token *tok) {
  if (!needs_wrapper(v))
    return var_node(v->var, tok);
  Wrapper *w = wrappers;
  while (w && w->v != v)
    w = w->next;
  if (!w) {
    w = xcalloc(1, sizeof(Wrapper));
    w->v = v;
    w->fn = make_function(mangle_tls("_ZTW", v), pointer_to(v->var->ty), v);
    w->fn->is_definition = true;
    w->fn->is_static = v->is_internal;
    w->fn->is_weak = w->fn->is_hidden = !v->is_internal;
    w->next = wrappers;
    wrappers = w;
  }
  Node *call = raw_call(fn_ref(w->fn, tok), pointer_to(v->var->ty), NULL, 0, tok);
  return deref(call, tok);
}

// The function that the initializers of these variables are parts of.
Obj *tls_init_function(void) {
  if (!init_fn) {
    init_fn = new_obj("__tls_init", func_type(ty_void), NULL);
    init_fn->is_function = init_fn->is_static = true;
    init_fn->body = new_node(ND_BLOCK, NULL);
    init_tail = &init_fn->body->body;
  }
  return init_fn;
}

// Adds the code that initializes v and registers its destructor.
void run_at_thread_start(Decl *v, Node *stmt) {
  Obj *fn = tls_init_function();
  if (!fn->is_definition) {
    fn->is_definition = true;
    add_global(fn);
    Obj *guard = new_obj("__tls_guard", ty_char, v->tok);
    guard->is_definition = guard->is_static = guard->is_tls = true;
    add_global(guard);
    Node *set = expr_stmt(assign_node(var_node(guard, v->tok), num(1, ty_char, v->tok)), v->tok);
    Node *ret = new_node(ND_RETURN, v->tok);
    Node *done = arith(T_NE, var_node(guard, v->tok), num(0, ty_char, v->tok), v->tok);
    *init_tail = new_if(done, ret, NULL, v->tok);
    (*init_tail)->next = set;
    init_tail = &set->next;
  }
  *init_tail = stmt;
  init_tail = &stmt->next;
  v->is_tls_dynamic = true;
  if (v->is_internal)
    return;
  char *name = mangle_tls("_ZTH", v);
  Obj *alias = find_global_obj(name);
  if (!alias)
    alias = make_function(name, ty_void, v);
  alias->is_extern = false;
  alias->alias_target = fn->name;
  alias->is_weak = v->is_inline;
  alias->is_hidden = v->var->is_hidden;
}

// Defines the functions _ZTW..., when it is known what the file has.
void finish_tls(void) {
  for (Wrapper *w = wrappers; w; w = w->next) {
    Decl *v = w->v;
    Token *tok = v->tok;
    cur_fn = cur_ref_owner = w->fn;
    Node *body = NULL;
    Node **tail = &body;
    if (v->is_tls_dynamic) {
      push_stmt(&tail, expr_stmt(raw_call(fn_ref(init_fn, tok), ty_void, NULL, 0, tok), tok));
    } else if (!v->is_init) {
      // The file that defines it has the function if there is something to do.
      char *name = mangle_tls("_ZTH", v);
      Obj *init = find_global_obj(name);
      if (!init) {
        init = make_function(name, ty_void, v);
        init->is_extern = init->is_weak = init->is_weak_attr = true;
      }
      Node *there = arith(T_NE, addr_of(fn_ref(init, tok)), num(0, pointer_to(init->ty), tok), tok);
      Node *call = expr_stmt(raw_call(fn_ref(init, tok), ty_void, NULL, 0, tok), tok);
      push_stmt(&tail, new_if(there, call, NULL, tok));
    }
    Node *ret = new_node(ND_RETURN, tok);
    ret->lhs = addr_of(var_node(v->var, tok));
    push_stmt(&tail, ret);
    w->fn->body = new_block(body, tok);
  }
  cur_fn = cur_ref_owner = NULL;
}
