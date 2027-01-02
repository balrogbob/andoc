// parse.c - recursive-descent parser for C11 (plus the GNU/Clang extensions
// that system headers use). Produces a typed AST (Node trees per function,
// Obj list for globals) and evaluates constant expressions and global
// initializers. Builtins are lowered here; see docs/components/parser.md.
#include "andoc.h"
#include "asm_stmt.h"
#include "parse.h"
#include "softfp128.h"
#include <math.h>
#include <float.h>

extern const char *andoc_builtin_names[];

//
// Parser state
//

typedef struct VarScope VarScope;
struct VarScope {
  Obj *var;          // variable or function (NULL for typedefs and enum constants)
  Type *type_def;    // typedef name
  bool is_enum;      // enumerator
  int64_t enum_val;
  Type *enum_ty;     // type of the enumerator
  char *deprecated;  // typedef names and enumerators
  bool is_pending;   // `auto` object whose initializer is being parsed
};

typedef struct Scope Scope;
struct Scope {
  Scope *next;
  HashMap vars;   // identifier -> VarScope*
  HashMap tags;   // struct/union/enum tag -> Type*
  bool is_body;   // the block of a function: its parameters (in next) are in the same scope
};

// Initializer tree: one node per object (scalar, struct, union, array).
typedef struct Initializer Initializer;
struct Initializer {
  Type *ty;
  Token *tok;
  Node *expr;                 // scalar, or a whole struct/union value
  Initializer **children;     // array elements or struct members (by index)
  Member **mems;              // struct/union: members that take positional initializers
  int nchildren;
  int cap;                    // arrays: children[] has this many entries
  struct InitData *data;      // arrays: elements given as bytes (#embed)
  struct InitData **data_tail;
  bool is_flexible;           // trailing flexible array member
};

// Elements idx .. idx+n-1 of an integer array, as the bytes of the object.
// children[] entries in that range were given later and override them.
typedef struct InitData {
  struct InitData *next;
  int idx, n;
  char *bytes;
} InitData;

Obj *globals_head;
static Obj *globals_tail;
HashMap global_map;          // C name -> Obj, for find_global()
static Scope *global_scope;
static Scope *scope;
Obj *cur_fn;                 // function being parsed, NULL at file scope
Obj *cur_ref_owner;          // Obj whose refs[] record global references
static Obj *cur_func_str;           // __func__ object of cur_fn (created lazily)
static Obj *last_params;            // Obj list built by the last parameter list
static Scope *last_param_scope;     // and the scope with the names declared in it
static bool next_block_is_body;     // the next compound_stmt() is a function's
static bool stmt_in_block;          // stmt() is called for a block item (read and cleared there)
static Token *pending_fallthrough;  // [[fallthrough]] whose next block item was not seen yet
static bool in_static_init;         // parsing the initializer of an object with static storage

// Declarations of variably modified types, which no jump may enter the scope of.
struct VmDecl {
  struct VmDecl *up;
};
static struct VmDecl *cur_vm;

static Node *cur_brk_node;          // innermost break target (ND_FOR/ND_DO/ND_SWITCH)
static Node *cur_switch;            // innermost switch
static char *cur_brk_label;
static char *cur_cont_label;
HashMap cur_labels;          // label name -> ND_LABEL, per function
Node *pending_gotos;         // ND_GOTO / ND_LABEL_VAL to resolve at function end
static Node *vla_pending;           // VLA size/allocation statements waiting for a declaration

int unique_counter;
int string_counter;
static int pack_stack[16];
static int pack_depth;
int pack_cur;               // 0 = default alignment
static int vis_stack[16];
static int vis_depth;
int vis_cur;                // 0 default, 2 hidden (from #pragma GCC visibility)
static HashMap pragma_placeholder; // names created only by __andoc_pragma_weak

bool opt_fcommon;
bool opt_visibility_hidden;
bool opt_visibility_inlines_hidden;
int opt_level;
bool opt_dump_ir;
bool opt_eh_syntax;
bool opt_strict_aliasing = true;
bool opt_exe = true;
bool opt_delete_null_checks = true;
bool opt_fast_math;

//
// Diagnostics and token helpers
//

char *tok_name(Token *tok) {
  return xstrndup(tok->loc, tok->len);
}

// A keyword with this spelling. For the keywords that only C23 has: before,
// they are identifiers with nothing special about them.
static bool is_kw(Token *tok, char *s) {
  return tok->kind == TK_KEYWORD && equal(tok, s);
}

bool name_is(Token *tok, char *s) {
  return tok->len == (int)strlen(s) && !strncmp(tok->loc, s, tok->len);
}

// Strip one leading and trailing "__" pair (for __attribute__ spellings).
bool attr_is(Token *tok, char *s) {
  int n = tok->len;
  char *p = tok->loc;
  if (n > 4 && p[0] == '_' && p[1] == '_' && p[n - 1] == '_' && p[n - 2] == '_') {
    p += 2;
    n -= 4;
  }
  return n == (int)strlen(s) && !strncmp(p, s, n);
}

extern Type *ty_int128;
extern Type *ty_uint128;

char *new_label(void) {
  return format(".L.%d", unique_counter++);
}

// Skip a balanced "( ... )" starting at tok (which must be '(').
// Returns the token after the matching ')'.
Token *skip_parens(Token *tok) {
  int depth = 0;
  for (;;) {
    if (tok->kind == TK_EOF)
      error_tok(tok, "unbalanced parentheses");
    if (equal(tok, "(") || equal(tok, "[") || equal(tok, "{"))
      depth++;
    else if (equal(tok, ")") || equal(tok, "]") || equal(tok, "}"))
      depth--;
    tok = tok->next;
    if (depth == 0)
      return tok;
  }
}

//
// Scopes
//

static Scope *enter_scope(void) {
  Scope *sc = xcalloc(1, sizeof(Scope));
  sc->next = scope;
  scope = sc;
  return sc;
}

static void leave_scope(void) {
  scope = scope->next;
}

static VarScope *find_var(Token *tok) {
  for (Scope *sc = scope; sc; sc = sc->next) {
    VarScope *vs = hashmap_get2(&sc->vars, tok->loc, tok->len);
    if (vs)
      return vs;
  }
  return NULL;
}

static VarScope *push_var(Scope *sc, char *name, int len) {
  VarScope *vs = xcalloc(1, sizeof(VarScope));
  hashmap_put2(&sc->vars, name, len, vs);
  return vs;
}

// The declaration of a name in the current scope, or NULL.
static VarScope *find_in_scope(Token *name) {
  VarScope *vs = hashmap_get2(&scope->vars, name->loc, name->len);
  if (!vs && scope->is_body)
    vs = hashmap_get2(&scope->next->vars, name->loc, name->len);
  return vs;
}

static noreturn void redeclared(Token *name) {
  error_tok(name, "redeclaration of '%.*s'", name->len, name->loc);
}

// A new object without linkage, or a function parameter: the name must be new
// in its scope.
static VarScope *push_new_var(Scope *sc, Token *name, Obj *o) {
  if (sc == scope ? find_in_scope(name) : hashmap_get2(&sc->vars, name->loc, name->len))
    redeclared(name);
  VarScope *vs = push_var(sc, name->loc, name->len);
  vs->var = o;
  return vs;
}

// A block-scope declaration of something with linkage (o).
static void push_linked_var(Token *name, Obj *o) {
  VarScope *vs = find_in_scope(name);
  if (vs && vs->var != o)
    redeclared(name);
  if (!vs)
    push_var(scope, name->loc, name->len)->var = o;
}

// A typedef name may be redeclared as the same type.
static void push_typedef(Token *name, Type *ty, char *deprecated) {
  VarScope *vs = find_in_scope(name);
  if (vs && !vs->type_def)
    redeclared(name);
  if (vs && (!is_compatible(vs->type_def, ty) || !same_quals(vs->type_def, ty)))
    error_tok(name, "typedef '%.*s' redeclared with a different type ('%s' and '%s')", name->len, name->loc,
              type_str(vs->type_def), type_str(ty));
  if (!vs)
    vs = push_var(scope, name->loc, name->len);
  if (!vs->type_def || !is_incomplete(ty))
    vs->type_def = ty;
  if (deprecated)
    vs->deprecated = deprecated;
}

static void warn_deprecated(Token *tok, char *msg) {
  diag_tok(tok, DG_WARN, "deprecated-declarations", "'%.*s' is deprecated%s%s", tok->len, tok->loc,
           *msg ? ": " : "", msg);
}

static Type *find_tag_any(Token *tok) {
  for (Scope *sc = scope; sc; sc = sc->next) {
    Type *ty = hashmap_get2(&sc->tags, tok->loc, tok->len);
    if (ty)
      return ty;
  }
  return NULL;
}

static bool is_typedef_name(Token *tok) {
  if (tok->kind != TK_IDENT)
    return false;
  VarScope *vs = find_var(tok);
  return vs && vs->type_def;
}

//
// Node and object constructors
//

static bool cx_limited_range;   // #pragma STDC CX_LIMITED_RANGE ON is in effect

// Counts of the nodes made so far that call something or access memory in an
// order that can be observed, and of those that store: operand_order() compares
// them to learn what an operand contains without walking it.
static unsigned long nodes_calling, nodes_storing;

const NodeX no_node_x;

NodeX *nxw(Node *n) {
  if (!n->x || n->x->owner != n) {
    NodeX *x = arena_alloc(sizeof(NodeX));
    if (n->x)
      *x = *n->x;
    x->owner = n;
    n->x = x;
  }
  return n->x;
}

void copy_node(Node *to, const Node *from) {
  *to = *from;
  if (to->x)
    nxw(to);
}

Node *new_node(NodeKind kind, Token *tok) {
  Node *n = arena_alloc(sizeof(Node));
  n->kind = kind;
  n->tok = tok;
  if (kind == ND_FUNCALL || (kind >= ND_CAS && kind <= ND_VA_ARG) || kind == ND_ASM)
    nodes_calling++;
  else if (kind == ND_ASSIGN)
    nodes_storing++;
  return n;
}

Node *new_unary_node(NodeKind kind, Node *lhs, Token *tok) {
  Node *n = new_node(kind, tok);
  n->lhs = lhs;
  if (kind == ND_NEG || kind == ND_NOT || kind == ND_BITNOT) {
    add_type(lhs);
  }
  add_type(n);
  return n;
}

Node *new_binary(NodeKind kind, Node *lhs, Node *rhs, Token *tok) {
  Node *n = new_node(kind, tok);
  n->lhs = lhs;
  n->rhs = rhs;
  n->cx_limited = cx_limited_range;
  switch (kind) {
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD:
  case ND_BITAND: case ND_BITOR: case ND_BITXOR: case ND_SHL: case ND_SHR:
  case ND_EQ: case ND_NE: case ND_LT: case ND_LE: case ND_LOGAND: case ND_LOGOR:
    add_type(lhs);
    add_type(rhs);
    break;
  default:
    break;
  }
  add_type(n);
  return n;
}

Node *new_comma(Node *a, Node *b, Token *tok) {
  if (!a)
    return b;
  if (!b)
    return a;
  return new_binary(ND_COMMA, a, b, tok);
}

Node *new_int_node(int64_t val, Type *ty, Token *tok) {
  Node *n = new_node(ND_NUM, tok);
  n->val = val;
  n->ty = ty;
  return n;
}

Node *new_ulong_node(uint64_t val, Token *tok) {
  return new_int_node((int64_t)val, ty_uintptr, tok);
}

Node *new_float_node(long double val, Type *ty, Token *tok) {
  Node *n = new_node(ND_NUM, tok);
  nxw(n)->fval = val;
  n->ty = ty;
  return n;
}


Node *new_complex_node(Node *re, Node *im, Token *tok) {
  Node *n = new_node(ND_COMPLEX, tok);
  n->lhs = re;
  n->rhs = im;
  n->ty = complex_type(re->ty);
  return n;
}

// The real (k = 0) or imaginary (k = 1) part of n: an lvalue when n is one. A
// real number is its own real part.
Node *complex_part(Node *n, int k) {
  add_type(n);
  if (!is_complex(n->ty)) {
    if (k == 0)
      return n;
    Node *zero = is_integer(n->ty) ? new_int_node(0, promoted_type(n->ty), n->tok) : new_float_node(0, unqualified(n->ty), n->tok);
    return is_const_node(n) ? zero : new_comma(n, zero, n->tok);
  }
  if (n->kind == ND_COMPLEX && (k == 0 ? n->rhs : n->lhs)->kind == ND_NUM)
    return k == 0 ? n->lhs : n->rhs;
  return member_node(n, k == 0 ? n->ty->members : n->ty->members->next, n->tok);
}

static Node *emutls_ref(Obj *var, Token *tok);

// Emulated TLS (Android before API 29, whose dynamic linker has no ELF TLS):
// thread-local variables become control blocks "__emutls_v.<name>" and each
// access calls __emutls_get_address, as clang does (compiler-rt's ABI).
static bool use_emutls(void) {
  return (target.os == OS_ANDROID && target.api_level < 29) || target.os == OS_WINDOWS;
}

static Node *imp_ref(Obj *var, Token *tok);

Node *new_var_node(Obj *var, Token *tok) {
  if (var->is_tls && use_emutls())
    return emutls_ref(var, tok);
  if (var->is_dllimport && !var->is_local)
    return imp_ref(var, tok);
  Node *n = new_node(ND_VAR, tok);
  n->var = var;
  n->ty = var->ty;
  return n;
}

Node *dup_node(Node *n) {
  Node *c = arena_alloc(sizeof(Node));
  copy_node(c, n);
  c->next = NULL;
  return c;
}

Obj *new_obj(char *name, Type *ty, Token *tok) {
  Obj *o = xcalloc(1, sizeof(Obj));
  o->name = name;
  o->ty = ty;
  o->tok = tok;
  o->align = ty->align ? ty->align : 1;
  o->isa = opt_isa;
  return o;
}

void add_global(Obj *o) {
  o->next = NULL;
  if (globals_tail)
    globals_tail->next = o;
  else
    globals_head = o;
  globals_tail = o;
  hashmap_put(&global_map, o->name, o);
}

// Local variable in the current function (or a hidden temporary).
Obj *new_lvar(char *name, Type *ty, Token *tok) {
  Obj *o = new_obj(name, ty, tok);
  o->is_local = true;
  if (cur_fn) {
    // Prepend: fn->params is the tail of fn->locals (see function_definition).
    o->next = cur_fn->locals;
    cur_fn->locals = o;
  }
  return o;
}

// Anonymous static object: string literals and file-scope compound literals.
Obj *new_anon_gvar(Type *ty, Token *tok) {
  Obj *o = new_obj(format(".L..%d", string_counter++), ty, tok);
  o->is_static = true;
  o->is_definition = true;
  add_global(o);
  return o;
}

// bool, or an enumeration with that underlying type.
static bool is_bool_type(Type *ty) {
  return ty->kind == TY_BOOL || (ty->kind == TY_ENUM && tx(ty)->enum_base && tx(ty)->enum_base->kind == TY_BOOL);
}

Node *new_cast(Node *expr, Type *ty) {
  add_type(expr);
  if (expr->ty == ty)
    return expr;
  if (ty->kind == TY_ENUM && is_bool_type(ty))   // enum E : bool converts as bool does
    expr = new_cast(expr, ty_bool);
  if (is_complex(ty) && !is_complex(expr->ty) && is_numeric(expr->ty)) {
    Node *im = is_flonum(ty->base) ? new_float_node(0, ty->base, expr->tok) : new_int_node(0, ty->base, expr->tok);
    Node *n = new_complex_node(new_cast(expr, ty->base), im, expr->tok);
    n->ty = ty;
    return n;
  }
  if (is_complex(expr->ty) && is_real(ty) && ty->kind != TY_BOOL)   // the imaginary part is discarded
    return new_cast(complex_part(expr, 0), ty);
  Node *n = new_node(ND_CAST, expr->tok);
  n->lhs = expr;
  n->ty = ty;
  return n;
}

// Pointer type for a VLA size expression, and the expression of a type's
// size in bytes (constant or a read of the VLA's size object).
static Node *size_expr_of(Type *ty, Token *tok) {
  if (ty->kind == TY_VLA) {
    if (!tx(ty)->vla_size)
      error_tok(tok, "internal error: VLA without size object");
    return new_var_node(tx(ty)->vla_size, tok);
  }
  return new_ulong_node(ty->size, tok);
}

// The storage of an ND_ALLOCA, which has an alignment of 16, for a greater one.
static Node *align_storage(Node *al, int64_t align, Token *tok) {
  if (align <= 16)
    return al;
  al->lhs = new_binary(ND_ADD, al->lhs, new_ulong_node(align - 16, tok), tok);
  Node *up = new_binary(ND_ADD, new_cast(al, ty_uintptr), new_ulong_node(align - 1, tok), tok);
  return new_cast(new_binary(ND_BITAND, up, new_ulong_node(-align, tok), tok), al->ty);
}

// Make a note that a function uses alloca-like storage.
static void need_alloca_bottom(Token *tok) {
  if (!cur_fn)
    error_tok(tok, "variable length arrays are only allowed in functions");
  if (!cur_fn->alloca_bottom)
    cur_fn->alloca_bottom = new_lvar("", pointer_to(ty_void), tok);
}

// Record a reference from the object being parsed to a file-scope name.
void add_ref(Obj *var) {
  if (!var || var->is_local || !cur_ref_owner)
    return;
  strarray_push(&cur_ref_owner->refs, var->name);
}

//
// Forward declarations for the parser sections below
//

static Type *declspec(Token **rest, Token *tok, Attr *attr);
static Type *declarator(Token **rest, Token *tok, Type *ty, Token **name, Attr *attr);
static Type *type_name(Token **rest, Token *tok);
static Type *type_name_attr(Token **rest, Token *tok, Attr *attr);
static bool is_typename(Token *tok);
static Type *struct_decl(Token **rest, Token *tok, bool is_union);
static Type *enum_specifier(Token **rest, Token *tok);
static Node *const_expr_node(Token **rest, Token *tok);
static Node *expr(Token **rest, Token *tok);
static Node *assign(Token **rest, Token *tok);
static Node *conditional(Token **rest, Token *tok);
static Node *logor_expr(Token **rest, Token *tok);
static Node *logand_expr(Token **rest, Token *tok);
static Node *bitor_expr(Token **rest, Token *tok);
static Node *bitxor_expr(Token **rest, Token *tok);
static Node *bitand_expr(Token **rest, Token *tok);
static Node *equality(Token **rest, Token *tok);
static Node *relational(Token **rest, Token *tok);
static Node *shift_expr(Token **rest, Token *tok);
static Node *add_expr(Token **rest, Token *tok);
static Node *mul_expr(Token **rest, Token *tok);
static Node *cast_expr(Token **rest, Token *tok);
static Node *postfix_rest(Token **rest, Token *tok, Node *node);
static Node *compound_literal(Token **rest, Token *tok, Type *ty, Token *start, Attr *attr);
static Obj *library_function(char *ln, Token *tok);
static Node *sizeof_expr(Node *e, Token *tok);
static void check_sizeof(Type *ty, Token *tok);
static Node *func_name_node(Token *tok);
static Node *struct_ref(Node *node, Token *name);
static Node *funcall(Token **rest, Token *tok, Node *fn);
static Node *complex_function(char *nm, Node **a, int n, Token *tok);
static Node *cast_expr(Token **rest, Token *tok);
static Node *unary(Token **rest, Token *tok);
static Node *postfix(Token **rest, Token *tok);
static Node *primary(Token **rest, Token *tok);
static Node *compound_stmt(Token **rest, Token *tok);
static Node *stmt(Token **rest, Token *tok);
static Token *skip_attr_specs(Token *tok);
static Token *static_assert_message(Token *t, char **msg);
static bool is_stack_pointer(Obj *o);
static Node *read_stack_pointer(Obj *o, Token *tok);
static Node *lvar_init_expr(Obj *var, Token **rest, Token *tok);
static Initializer *new_initializer(Type *ty, Token *tok);
static void initializer(Token **rest, Token *tok, Initializer *init, bool elided);
static Obj *declare_global(Token *name_tok, Type *ty, Attr *attr, bool is_def);

//
// Attributes and pragmas
//

void init_attr(Attr *attr) {
  memset(attr, 0, sizeof(*attr));
  attr->isa = opt_isa | ISA_KNOWN;
}

Type *with_quals(Type *ty, bool c, bool v, bool a) {
  if (!c && !v && !a)
    return ty;
  if (ty->kind == TY_ARRAY || ty->kind == TY_VLA) {   // the elements are qualified
    Type *t = copy_type(ty);
    t->base = with_quals(ty->base, c, v, a);
    return t;
  }
  Type *t = copy_type(ty);
  t->is_const = t->is_const || c;
  t->is_volatile = t->is_volatile || v;
  t->is_atomic = t->is_atomic || a;
  return t;
}

static char *string_value(Token *tok) {
  if (tok->kind != TK_STR)
    error_tok(tok, "expected a string literal");
  return concat_strings(&tok, tok)->str;
}

// The name of a NEON type in the ABI, __Int8x16_t: it is a type of its own.
static char *neon_name(Type *base, int len, bool poly) {
  char *kind = poly ? "Poly" : base->kind == TY_FLOAT || base->kind == TY_DOUBLE ? "Float" : base->is_unsigned ? "Uint" : "Int";
  return format("__%s%dx%d_t", kind, base->size * 8, len);
}

Type *vector_attribute(Type *ty, Attr *a) {
  if (!a->vec_tok)
    return ty;
  if (ty->kind == TY_PTR || ty->kind == TY_ARRAY || ty->kind == TY_VLA) {
    Type *base = vector_attribute(ty->base, a);
    if (base == ty->base)
      return ty;
    Type *t = ty->kind == TY_ARRAY ? array_of(base, ty->array_len) : copy_type(ty);
    t->base = base;
    if (t->kind == TY_PTR)
      t->origin = NULL;
    return t;
  }
  if (ty->kind == TY_FUNC) {
    Type *t = copy_type(ty);
    t->origin = NULL;
    t->return_ty = vector_attribute(ty->return_ty, a);
    return t;
  }
  Token *at = a->vec_tok;
  a->vec_tok = NULL;
  if (ty->kind == TY_DEPENDENT)
    error_tok(at, "a vector type with elements of a dependent type is not supported");
  Type *base = unqualified(ty);
  if (base->kind == TY_ENUM && tx(base)->enum_base)
    base = tx(base)->enum_base;
  if (!is_real(base) || is_bitint(base) || base->kind == TY_BOOL || base->kind == TY_ENUM)
    error_tok(at, "invalid element type '%s' of a vector", type_str(ty));
  int64_t bytes = a->vec_bytes ? a->vec_bytes : a->vec_len * base->size;
  if (bytes < base->size || bytes % base->size)
    error_tok(at, "the size of a vector is not a multiple of the size of its elements");
  if ((bytes & (bytes - 1)) || bytes > 1 << 20)
    error_tok(at, "the number of elements of a vector is not a power of two");
  int len = (int)(bytes / base->size);
  char *name = a->vec_name && a->vec_name[0] < '_' ? neon_name(base, len, a->vec_name[0]) : a->vec_name;
  Type *v = vector_of(base, len, name);
  if (a->may_alias) {
    v = copy_type(v);
    txw(v)->may_alias = true;
  }
  return with_quals(v, ty->is_const, ty->is_volatile, false);
}

Type *typedef_type(Type *ty, Attr *a) {
  if (!is_vector(ty) || !a->align || a->align == ty->align)
    return ty;
  ty = copy_type(ty);
  ty->align = a->align;
  return ty;
}

// Apply one __attribute__ item. `open` is the '(' of its argument list, or
// NULL if the attribute has no arguments.
static void apply_attr(Attr *attr, Token *name, Token *open) {
  Token *arg = open ? open->next : NULL;

  if (attr_is(name, "aligned") || attr_is(name, "align")) {
    if (arg) {
      Token *t = arg;
      int64_t n = const_expr(&t, arg);
      if (n <= 0 || (n & (n - 1)))
        error_tok(arg, "requested alignment is not a power of 2");
      attr->align = (int)n;
    } else {
      attr->align = 16;
    }
  } else if (attr_is(name, "may_alias")) {
    attr->may_alias = true;
  } else if (attr_is(name, "packed")) {
    attr->is_packed = true;
  } else if (attr_is(name, "gcc_struct")) {
    attr->bit_layout = BITS_GCC;
  } else if (attr_is(name, "ms_struct")) {
    attr->bit_layout = BITS_MS;
  } else if (attr_is(name, "weak")) {
    attr->is_weak = true;
  } else if (attr_is(name, "used")) {
    attr->is_used = true;
  } else if (attr_is(name, "noinline") || attr_is(name, "noipa")) {
    attr->is_noinline = true;
  } else if (attr_is(name, "optnone") ||
             (attr_is(name, "optimize") && arg && arg->kind == TK_STR && arg->str && arg->str[strspn(arg->str, "-")] == 'O' &&
              !strcmp(arg->str + strspn(arg->str, "-") + 1, "0"))) {
    attr->no_optimization = true;
  } else if (attr_is(name, "always_inline")) {
    attr->is_always_inline = true;
  } else if (attr_is(name, "target") && arg) {
    if (!attr->isa)
      attr->isa = opt_isa | ISA_KNOWN;
    for (Token *t = arg; t->kind == TK_STR;) {
      char *s = concat_strings(&t, t)->str;
      if (!isa_target(s, &attr->isa))
        warn_tok(arg, "unknown target '%s'", s);
      if (equal(t, ","))
        t = t->next;
    }
    attr->has_target = true;
  } else if (attr_is(name, "noreturn")) {
    attr->is_noreturn = true;
  } else if (attr_is(name, "transparent_union")) {
    attr->is_transparent = true;
  } else if (attr_is(name, "dllimport")) {
    attr->is_dllimport = true;
  } else if (attr_is(name, "dllexport")) {
    attr->is_dllexport = true;
  } else if (attr_is(name, "selectany")) {
    // __declspec(selectany): duplicate definitions are folded by the linker,
    // which a weak definition gives us.
    attr->is_weak = true;
  } else if (attr_is(name, "thread")) {
    attr->is_tls = true;        // __declspec(thread)
  } else if (attr_is(name, "sysv_abi")) {
    if (target.ms_abi)
      error_tok(name, "the sysv_abi calling convention is not supported on Windows");
  } else if (attr_is(name, "ms_abi")) {
    // the only convention on Windows; accepted elsewhere (and ignored)
  } else if (attr_is(name, "gnu_inline")) {
    attr->is_gnu_inline = true;
  } else if (attr_is(name, "overloadable")) {
    attr->is_overloadable = true;
  } else if (opt_cxx_version && attr_is(name, "enable_if") && arg) {
    // Only constants are understood: Bionic's enable_if(1, "") breaks ties.
    if (equal(arg->next, ",") && (equal(arg, "true") || (arg->kind == TK_NUM && arg->val)))
      attr->enable_if++;
    else
      attr->enable_if_fails = true;
  } else if (attr_is(name, "alias") && arg) {
    attr->alias = string_value(arg);
  } else if (attr_is(name, "ifunc") && arg) {
    if (target.ms_abi)
      error_tok(name, "ifunc is not supported on this target");
    attr->alias = string_value(arg);
    attr->is_ifunc = true;
  } else if (attr_is(name, "section") && arg) {
    attr->section = string_value(arg);
  } else if (attr_is(name, "visibility") && arg) {
    char *v = string_value(arg);
    if (!strcmp(v, "default"))
      attr->visibility = 1;
    else if (!strcmp(v, "hidden") || !strcmp(v, "internal"))
      attr->visibility = 2;
    else if (!strcmp(v, "protected"))
      attr->visibility = 3;
  } else if (attr_is(name, "constructor")) {
    attr->ctor_prio = (arg && arg->kind == TK_NUM) ? (int)arg->val : 65535;
  } else if (attr_is(name, "destructor")) {
    attr->dtor_prio = (arg && arg->kind == TK_NUM) ? (int)arg->val : 65535;
  } else if (attr_is(name, "mode") && arg) {
    if (attr_is(arg, "QI") || attr_is(arg, "byte"))
      attr->mode_size = 1;
    else if (attr_is(arg, "HI"))
      attr->mode_size = 2;
    else if (attr_is(arg, "SI"))
      attr->mode_size = 4;
    else if (attr_is(arg, "DI") || attr_is(arg, "word") || attr_is(arg, "pointer"))
      attr->mode_size = 8;
    else
      error_tok(arg, "unknown machine mode");
  } else if (opt_cxx_version && attr_is(name, "abi_tag")) {
    int n = 0;
    while (attr->abi_tags && attr->abi_tags[n])
      n++;
    attr->has_abi_tag = true;
    for (Token *t = arg; t && !equal(t, ")"); t = t->next)
      if (!equal(t, ",")) {
        attr->abi_tags = realloc(attr->abi_tags, (n + 2) * sizeof(char *));
        attr->abi_tags[n++] = string_value(t);
        attr->abi_tags[n] = NULL;
      }
  } else if (opt_cxx_version && attr_is(name, "init_priority") && arg) {
    Token *t = arg;
    int64_t n = const_expr(&t, arg);
    if (n < 101 || n > 65535)
      error_tok(arg, "init_priority needs a number from 101 to 65535");
    attr->init_priority = (int)n;
  } else if (attr_is(name, "cleanup")) {
    error_tok(name, "attribute cleanup is not supported yet");
  } else if (attr_is(name, "vector_size") || attr_is(name, "ext_vector_type") || attr_is(name, "neon_vector_type") ||
             attr_is(name, "neon_polyvector_type")) {
    if (!arg)
      error_tok(name, "attribute '%.*s' needs a size", name->len, name->loc);
    Token *t = arg;
    int64_t n = const_expr(&t, arg);
    if (n < 1 || n > 1 << 20)
      error_tok(arg, "invalid size of a vector");
    attr->vec_tok = name;
    attr->vec_bytes = attr_is(name, "vector_size") ? n : 0;
    attr->vec_len = n;
    if (attr_is(name, "neon_vector_type"))
      attr->vec_name = "";
    else if (attr_is(name, "neon_polyvector_type"))
      attr->vec_name = "P";
  } else if (attr_is(name, "andoc_vector_name") && arg) {
    attr->vec_name = string_value(arg);
  }
  // Everything else (unused, format, nonnull, deprecated, ...) is ignored.
}

bool is_attr_list(Token *tok) {
  return equal(tok, "[") && equal(tok->next, "[");
}

// The optional ("message") of a standard attribute.
static char *attr_message(Token *name, Token *open) {
  if (!open)
    return "";
  Token *t = open->next;
  if (t->kind != TK_STR || t->ty->base->size != 1)
    error_tok(t, "attribute '%.*s' takes one string literal", name->len, name->loc);
  char *msg = concat_strings(&t, t)->str;
  skip(t, ")");
  return msg;
}

// One attribute of a [[...]] list without a prefix (C23 6.7.13).
static void apply_std_attr(Attr *attr, Token *name, Token *open) {
  if (attr_is(name, "deprecated")) {
    attr->deprecated = attr_message(name, open);
  } else if (attr_is(name, "nodiscard")) {
    attr->nodiscard = attr_message(name, open);
    attr->nodiscard_tok = name;
  } else if (attr_is(name, "maybe_unused") || attr_is(name, "noreturn") || attr_is(name, "_Noreturn") ||
             attr_is(name, "fallthrough") || attr_is(name, "unsequenced") || attr_is(name, "reproducible") ||
             name_is(name, "___Noreturn__")) {
    if (open)
      error_tok(open, "attribute '%.*s' takes no arguments", name->len, name->loc);
    if (attr_is(name, "fallthrough")) {
      attr->fallthrough_tok = name;
    } else if (attr_is(name, "unsequenced") || attr_is(name, "reproducible")) {
      attr->function_tok = name;
    } else if (!attr_is(name, "maybe_unused")) {
      attr->is_noreturn = true;
      attr->noreturn_tok = name;
    }
    // unsequenced and reproducible promise what the optimizer does not use.
  } else if (opt_cxx_version && attr_is(name, "no_unique_address")) {
    attr->is_overlapping = true;
  } else if (opt_cxx_version && (attr_is(name, "likely") || attr_is(name, "unlikely") || attr_is(name, "carries_dependency"))) {
    // no effect
  } else {
    diag_tok(name, DG_WARN, "attributes", "unknown attribute '%.*s' ignored", name->len, name->loc);
  }
}

// One C23 attribute specifier [[ ... ]].
static Token *std_attributes(Token *tok, Attr *attr) {
  tok = tok->next->next;
  while (!equal(tok, "]")) {
    if (equal(tok, ",")) {
      tok = tok->next;
      continue;
    }
    if (tok->kind != TK_IDENT && tok->kind != TK_KEYWORD)
      error_tok(tok, "expected an attribute name");
    Token *prefix = NULL, *name = tok;
    tok = tok->next;
    if (equal(tok, "::") || (equal(tok, ":") && equal(tok->next, ":"))) {
      tok = equal(tok, "::") ? tok->next : tok->next->next;
      if (tok->kind != TK_IDENT && tok->kind != TK_KEYWORD)
        error_tok(tok, "expected an attribute name");
      prefix = name;
      name = tok;
      tok = tok->next;
    }
    Token *open = NULL;
    if (equal(tok, "(")) {
      open = tok;
      tok = skip_parens(tok);
    }
    if (!prefix)
      apply_std_attr(attr, name, open);
    else if (attr_is(prefix, "gnu"))
      apply_attr(attr, name, open && !equal(open->next, ")") ? open : NULL);
    else
      diag_tok(prefix, DG_WARN, "attributes", "unknown attribute '%.*s::%.*s' ignored", prefix->len, prefix->loc,
               name->len, name->loc);
    if (!equal(tok, "]") && !equal(tok, ","))
      error_tok(tok, "expected ',' or ']' in an attribute list");
  }
  return skip(tok->next, "]");
}

// Parse any number of __attribute__((...)) groups and [[...]] lists at tok.
void parse_attributes(Token **rest, Token *tok, Attr *attr) {
  for (;;) {
    if (is_attr_list(tok)) {
      tok = std_attributes(tok, attr);
      continue;
    }
    if (!equal(tok, "__attribute__") && !equal(tok, "__attribute"))
      break;
    tok = skip(tok->next, "(");
    tok = skip(tok, "(");
    while (!equal(tok, ")")) {
      if (equal(tok, ",")) {
        tok = tok->next;
        continue;
      }
      if (tok->kind == TK_EOF)
        error_tok(tok, "unterminated attribute");
      Token *name = tok;
      tok = tok->next;
      if (equal(tok, "(")) {
        Token *open = tok;
        apply_attr(attr, name, open);
        tok = skip_parens(open);
      } else {
        apply_attr(attr, name, NULL);
      }
    }
    tok = skip(tok, ")");
    tok = skip(tok, ")");
  }
  // Only vector types record it, when both are in one list of attributes.
  if (attr->may_alias && !attr->vec_tok)
    opt_strict_aliasing = false;
  *rest = tok;
}

// #pragma pack: __andoc_pragma_pack ( args ). Returns the token after ')'.
Token *pragma_pack(Token *tok) {
  tok = skip(tok->next, "(");
  int n = -1;
  bool push = false, pop = false;
  while (!equal(tok, ")")) {
    if (equal(tok, ",")) {
      tok = tok->next;
      continue;
    }
    if (name_is(tok, "push"))
      push = true;
    else if (name_is(tok, "pop"))
      pop = true;
    else if (tok->kind == TK_NUM)
      n = (int)tok->val;
    else
      error_tok(tok, "invalid argument to #pragma pack");
    tok = tok->next;
  }
  tok = tok->next;
  if (push && pack_depth < 16)
    pack_stack[pack_depth++] = pack_cur;
  if (pop) {
    if (pack_depth > 0)
      pack_cur = pack_stack[--pack_depth];
    else
      pack_cur = 0;
  }
  if (n >= 0)
    pack_cur = n;
  else if (!push && !pop)
    pack_cur = 0;
  return tok;
}

// #pragma STDC FENV_ACCESS: __andoc_pragma_fenv ( ON | OFF ). A function that
// is defined while it is on, or turns it on, is compiled without optimization.
// #pragma STDC CX_LIMITED_RANGE: ( CX_ON | CX_OFF ), to the end of the block.
static bool fenv_access;

// #pragma GCC target and its kin: __andoc_pragma_target ( features )
Token *pragma_target(Token *tok) {
  opt_isa = (unsigned)tok->next->next->val;
  return tok->next->next->next->next;
}

Token *pragma_fenv(Token *tok) {
  Token *arg = tok->next->next;
  bool on = equal(arg, "ON");
  if (equal(arg, "CX_ON") || equal(arg, "CX_OFF"))
    cx_limited_range = equal(arg, "CX_ON");
  else if (cur_fn)
    cur_fn->fenv_access |= on;
  else
    fenv_access = on;
  return tok->next->next->next->next;
}

// #pragma GCC visibility push(hidden) / pop: __andoc_pragma_visibility ( ... )
Token *pragma_visibility(Token *tok) {
  tok = skip(tok->next, "(");
  while (!equal(tok, ")")) {
    if (name_is(tok, "push")) {
      if (vis_depth < 16)
        vis_stack[vis_depth++] = vis_cur;
    } else if (name_is(tok, "pop")) {
      vis_cur = vis_depth > 0 ? vis_stack[--vis_depth] : 0;
    } else if (name_is(tok, "hidden") || name_is(tok, "internal")) {
      vis_cur = 2;
    } else if (name_is(tok, "default")) {
      vis_cur = opt_cxx_version ? 1 : 0;
    }
    tok = tok->next;
  }
  return tok->next;
}

Obj *find_global_obj(char *name) {
  return hashmap_get(&global_map, name);
}

// A file-scope symbol named only by #pragma weak: it takes the type of the
// first real declaration that follows.
static Obj *pragma_symbol(Token *name_tok) {
  char *name = tok_name(name_tok);
  Obj *o = find_global_obj(name);
  if (o)
    return o;
  o = new_obj(name, ty_int, name_tok);
  o->is_definition = false;
  add_global(o);
  hashmap_put(&pragma_placeholder, name, o);
  VarScope *vs = hashmap_get2(&global_scope->vars, name_tok->loc, name_tok->len);
  if (!vs)
    vs = push_var(global_scope, name_tok->loc, name_tok->len);
  vs->var = o;
  return o;
}

Token *pragma_weak(Token *tok) {
  tok = skip(tok->next, "(");
  Token *name = tok;
  Obj *o = pragma_symbol(name);
  tok = tok->next;
  o->is_weak = o->is_weak_attr = true;
  if (equal(tok, ",")) {
    Token *target = tok->next;
    o->alias_target = tok_name(target);
    tok = target->next;
  }
  return skip(tok, ")");
}

//
// Declaration specifiers
//

static bool is_typename(Token *tok) {
  while (tok->kind == TK_KEYWORD && equal(tok, "__extension__"))   // may also precede an expression
    tok = tok->next;
  if (tok->kind == TK_PUNCT)
    return is_attr_list(tok);
  static char *kw[] = {
    "void", "_Bool", "bool", "char", "short", "int", "long", "float", "double",
    "signed", "unsigned", "__signed", "__signed__", "struct", "union", "enum",
    "typedef", "static", "extern", "inline", "__inline", "__inline__", "_Thread_local",
    "__thread", "thread_local", "auto", "register", "const", "__const", "__const__",
    "volatile", "__volatile", "__volatile__", "restrict", "__restrict", "__restrict__",
    "_Atomic", "__attribute__", "__attribute", "_Alignas", "alignas", "_Noreturn",
    "typeof", "__typeof", "__typeof__", "typeof_unqual", "__typeof_unqual", "__typeof_unqual__",
    "constexpr", "__auto_type", "__builtin_va_list",
    "_Nonnull", "_Nullable", "_Null_unspecified", "__nonnull", "__nullable",
    "__null_unspecified", "_BitInt", "_Complex", "__complex__", "__complex", "__int128", "__int128_t", "__uint128_t",
    "_Float32", "_Float64", "_Float32x", "_Float64x", "_Float128", "_Float16", "__fp16", "__bf16", NULL,
  };
  if (tok->kind == TK_IDENT && is_builtin_type_name(tok))
    return true;
  if (tok->kind == TK_KEYWORD) {
    for (int i = 0; kw[i]; i++)
      if (equal(tok, kw[i]))
        return true;
  }
  return is_typedef_name(tok);
}

// Which 2-byte floating type tok names, or -1.
static int half_type_name(Token *tok) {
  if (equal(tok, "_Float16"))
    return HALF_FLOAT16;
  if (target.arch != ARCH_ARM64)
    return -1;
  return equal(tok, "__fp16") ? HALF_FP16 : equal(tok, "__bf16") ? HALF_BF16 : -1;
}

// Type names of GCC that are identifiers for the tokenizer.
bool is_builtin_type_name(Token *tok) {
  if (*tok->loc == '_' && half_type_name(tok) >= 0)
    return true;
  return *tok->loc == '_' &&
         (equal(tok, "__int128_t") || equal(tok, "__uint128_t") || equal(tok, "_Float32") ||
          equal(tok, "_Float64") || equal(tok, "_Float32x") || equal(tok, "_Float64x") ||
          equal(tok, "_Float128"));
}

// An operand of sizeof, alignas, ...: a complete object type.
static void check_object_type(Type *ty, Token *tok, char *what) {
  if (ty->kind == TY_FUNC || is_incomplete(ty))
    error_tok(tok, "%s of the %s type '%s'", what, ty->kind == TY_FUNC ? "function" : "incomplete", type_str(ty));
}

// Struct/union/enum/typedef-name/basic type keywords only; used in declspec.
enum {
  SP_VOID = 1 << 0,
  SP_BOOL = 1 << 1,
  SP_CHAR = 1 << 2,
  SP_SHORT = 1 << 3,
  SP_INT = 1 << 4,
  SP_FLOAT = 1 << 5,
  SP_DOUBLE = 1 << 6,
  SP_SIGNED = 1 << 7,
  SP_UNSIGNED = 1 << 8,
};

// Set by declaration() just before its declspec call: a block-scope `auto`
// with no type specifier is then allowed (C23 type inference). declspec
// clears it on entry so nested declspec calls never see it.
static bool auto_infer_ok;

// A storage-class specifier, which can appear once.
static void once(bool *flag, Token *tok) {
  if (*flag)
    error_tok(tok, "duplicate '%.*s'", tok->len, tok->loc);
  *flag = true;
}

static Type *declspec(Token **rest, Token *tok, Attr *attr) {
  bool allow_auto_infer = auto_infer_ok;
  auto_infer_ok = false;
  int counter = 0;
  int longs = 0;
  bool i128 = false;
  Token *cx_tok = NULL;  // _Complex
  int bitint = 0;        // N of _BitInt(N)
  Token *bitint_tok = NULL;
  Type *ty = NULL;
  bool is_const = false, is_volatile = false, is_atomic = false, is_restrict = false;
  Token *start = tok, *restrict_tok = NULL;

  for (;;) {
    if (tok->kind == TK_IDENT && !is_builtin_type_name(tok)) {
      if (ty || counter || longs || i128 || cx_tok || !is_typedef_name(tok))
        break;
      VarScope *vs = find_var(tok);
      ty = vs->type_def;
      if (vs->deprecated)
        warn_deprecated(tok, vs->deprecated);
      tok = tok->next;
      continue;
    }
    if (is_attr_list(tok)) {
      // Before the specifiers they belong to the declared entities, after them
      // to the type; nothing but the declarators may follow then.
      bool leading = tok == start;
      parse_attributes(&tok, tok, attr);
      if (leading) {
        start = tok;
        continue;
      }
      break;
    }
    if (equal(tok, "typedef")) {
      once(&attr->is_typedef, tok);
    } else if (equal(tok, "static")) {
      once(&attr->is_static, tok);
    } else if (equal(tok, "extern")) {
      once(&attr->is_extern, tok);
    } else if (equal(tok, "inline") || equal(tok, "__inline") || equal(tok, "__inline__")) {
      attr->is_inline = true;
      attr->inline_tok = tok;
    } else if (equal(tok, "_Thread_local") || equal(tok, "__thread") || equal(tok, "thread_local")) {
      once(&attr->is_tls, tok);
    } else if (equal(tok, "constexpr")) {
      // C23 constexpr: an object specifier, checked by check_constexpr_decl().
      once(&attr->is_constexpr, tok);
    } else if (equal(tok, "auto") || equal(tok, "__auto_type")) {
      once(&attr->is_auto, tok);
    } else if (equal(tok, "register")) {
      once(&attr->is_register, tok);
    } else if (equal(tok, "restrict") || equal(tok, "__restrict") || equal(tok, "__restrict__")) {
      is_restrict = true;
      restrict_tok = tok;
    } else if (equal(tok, "__extension__") || equal(tok, "_Nonnull") ||
               equal(tok, "_Nullable") || equal(tok, "_Null_unspecified") ||
               equal(tok, "__nullable") || equal(tok, "__null_unspecified")) {
      // accepted and ignored
    } else if (equal(tok, "__nonnull")) {
      if (equal(tok->next, "("))
        tok = skip_parens(tok->next) ;
      else
        tok = tok->next;
      continue;
    } else if (equal(tok, "_Noreturn")) {
      attr->is_noreturn = true;
      attr->noreturn_tok = tok;
    } else if (equal(tok, "const") || equal(tok, "__const") || equal(tok, "__const__")) {
      is_const = true;
    } else if (equal(tok, "volatile") || equal(tok, "__volatile") || equal(tok, "__volatile__")) {
      is_volatile = true;
    } else if (equal(tok, "_Atomic") && !equal(tok->next, "(")) {
      is_atomic = true;
    } else if (equal(tok, "_Atomic")) {
      if (ty || counter || longs)
        error_tok(tok, "invalid type specifier");
      Token *at = tok;
      ty = type_name(&tok, tok->next->next);
      tok = skip(tok, ")");
      if (is_wide_bitint(ty))
        error_tok(tok, "_Atomic _BitInt types wider than 64 bits are not supported");
      if (is_complex(ty))
        error_tok(at, "_Atomic complex types are not supported");
      if (ty->kind == TY_ARRAY || ty->kind == TY_VLA || ty->kind == TY_FUNC || ty->is_const ||
          ty->is_volatile || ty->is_restrict || ty->is_atomic || is_incomplete(ty))
        error_tok(at, "_Atomic cannot be applied to '%s'", type_str(ty));
      ty = copy_type(ty);
      ty->is_atomic = true;
      continue;
    } else if (equal(tok, "__attribute__") || equal(tok, "__attribute")) {
      parse_attributes(&tok, tok, attr);
      continue;
    } else if (equal(tok, "_Alignas") || equal(tok, "alignas")) {
      Token *at = tok;
      tok = skip(tok->next, "(");
      int64_t align;
      if (is_typename(tok)) {
        Type *t = type_name(&tok, tok);
        check_object_type(t, at, "alignment");
        align = t->align;
      } else {
        align = const_expr(&tok, tok);
        if (align < 0 || (align & (align - 1)) || align > 0x10000000)
          error_tok(at, "requested alignment is not a power of 2");
      }
      tok = skip(tok, ")");
      attr->alignas_tok = at;
      if (align > attr->align)
        attr->align = (int)align;
      continue;
    } else if (equal(tok, "typeof") || equal(tok, "__typeof") || equal(tok, "__typeof__") ||
               equal(tok, "typeof_unqual") || equal(tok, "__typeof_unqual") ||
               equal(tok, "__typeof_unqual__")) {
      if (ty || counter || longs || i128)
        error_tok(tok, "invalid type specifier");
      bool unqual = strstr(tok_name(tok), "unqual") != NULL;
      tok = skip(tok->next, "(");
      Type *t;
      if (is_typename(tok)) {
        t = type_name(&tok, tok);
      } else {
        Token *at = tok;
        Node *e = expr(&tok, tok);
        add_type(e);
        if (e->kind == ND_MEMBER && e->member->is_bitfield)
          error_tok(at, "typeof applied to a bit-field");
        t = e->kind == ND_VLA_PTR ? e->var->ty : e->ty;
      }
      tok = skip(tok, ")");
      if (unqual)
        t = unqualified(t);
      ty = t;
      continue;
    } else if (equal(tok, "struct") || equal(tok, "union")) {
      if (ty || counter || longs)
        break;
      ty = struct_decl(&tok, tok->next, equal(tok, "union"));
      continue;
    } else if (equal(tok, "enum")) {
      if (ty || counter || longs)
        break;
      ty = enum_specifier(&tok, tok->next);
      continue;
    } else if (equal(tok, "__builtin_va_list")) {
      if (ty || counter || longs)
        break;
      ty = va_list_type();
    } else if (equal(tok, "_Float32") || equal(tok, "_Float64") || equal(tok, "_Float32x") ||
               equal(tok, "_Float64x") || equal(tok, "_Float128")) {
      // GCC's IEEE float types. _Float128 is approximated by long double.
      if (ty || counter || longs)
        break;
      ty = equal(tok, "_Float32") ? ty_float
           : (equal(tok, "_Float64") || equal(tok, "_Float32x")) ? ty_double
           : ty_ldouble;
    } else if (*tok->loc == '_' && half_type_name(tok) >= 0) {
      if (ty || counter || longs)
        break;
      ty = ty_half[half_type_name(tok)];
      have_halfs = true;
    } else if (equal(tok, "_Complex") || equal(tok, "__complex__") || equal(tok, "__complex")) {
      if (cx_tok)
        error_tok(tok, "duplicate '%.*s'", tok->len, tok->loc);
      cx_tok = tok;
    } else if (equal(tok, "_BitInt")) {
      // combines with signed/unsigned only
      if (ty || longs || i128 || bitint || (counter & ~(SP_SIGNED | SP_UNSIGNED)))
        error_tok(tok, "invalid type specifier");
      bitint_tok = tok;
      Token *t = skip(tok->next, "(");
      Token *w = t;
      int64_t n = const_expr(&t, t);
      if (n < 1)
        error_tok(w, "the width of a _BitInt type must be positive");
      if (n > BITINT_MAXWIDTH)
        error_tok(w, "the width of a _BitInt type is at most %d", BITINT_MAXWIDTH);
      bitint = (int)n;
      tok = skip(t, ")");
      continue;
    } else if (equal(tok, "__int128")) {
      // combines with signed/unsigned/int only
      if (ty || longs || i128 || (counter & (SP_VOID | SP_BOOL | SP_CHAR | SP_SHORT | SP_FLOAT | SP_DOUBLE)))
        break;
      i128 = true;
    } else if (equal(tok, "__int128_t") || equal(tok, "__uint128_t")) {
      if (ty || counter || longs || i128)
        break;
      ty = equal(tok, "__int128_t") ? ty_int128 : ty_uint128;
    } else if (equal(tok, "void")) {
      counter += SP_VOID;
    } else if (equal(tok, "_Bool") || equal(tok, "bool")) {
      counter += SP_BOOL;
    } else if (equal(tok, "char")) {
      counter += SP_CHAR;
    } else if (equal(tok, "short")) {
      counter += SP_SHORT;
    } else if (equal(tok, "int")) {
      counter += SP_INT;
    } else if (equal(tok, "long")) {
      longs++;
    } else if (equal(tok, "float")) {
      counter += SP_FLOAT;
    } else if (equal(tok, "double")) {
      counter += SP_DOUBLE;
    } else if (equal(tok, "signed") || equal(tok, "__signed") || equal(tok, "__signed__")) {
      counter += SP_SIGNED;
    } else if (equal(tok, "unsigned")) {
      counter += SP_UNSIGNED;
    } else {
      break;
    }
    tok = tok->next;
  }

  // One storage class at most, but thread_local goes with static and extern,
  // constexpr with auto, register and static, and auto that infers with all.
  bool infer = !ty && attr->is_auto && allow_auto_infer && !counter && !longs && !i128 && !bitint && !cx_tok;
  if (attr->is_typedef + attr->is_static + attr->is_extern + attr->is_register > 1 ||
      (attr->is_tls && (attr->is_typedef || attr->is_register)) ||
      (attr->is_auto && (attr->is_typedef || (!infer && (attr->is_static || attr->is_extern ||
                                                         attr->is_register || attr->is_tls)))))
    error_tok(start, "conflicting storage-class specifiers");
  if (infer) {
    *rest = tok;   // C23: the declaration infers its type from the initializer
    if (restrict_tok)
      error_tok(restrict_tok, "'restrict' needs a pointer type");
    attr->is_const_auto = is_const;
    attr->is_volatile_auto = is_volatile;
    attr->is_atomic_auto = is_atomic;
    return NULL;
  }
  if (bitint) {
    if (ty || longs || i128 || (counter & ~(SP_SIGNED | SP_UNSIGNED)) ||
        (counter & (SP_SIGNED | SP_UNSIGNED)) == (SP_SIGNED | SP_UNSIGNED))
      error_tok(bitint_tok, "invalid type specifier");
    if (bitint < 2 && !(counter & SP_UNSIGNED))
      error_tok(bitint_tok, "a signed _BitInt type needs at least 2 bits");
    ty = bitint_type(bitint, counter & SP_UNSIGNED);
  }
  if (cx_tok && !ty && !counter && !longs && !i128)
    counter = SP_DOUBLE;   // GNU: _Complex alone
  if (i128 && !ty)
    ty = (counter & SP_UNSIGNED) ? ty_uint128 : ty_int128;
  if (!ty) {
    int c = counter;
    bool uns = c & SP_UNSIGNED;
    bool sgn = c & SP_SIGNED;
    if (uns && sgn)
      error_tok(tok, "both signed and unsigned specified");
    int base_bits = c & ~(SP_SIGNED | SP_UNSIGNED | SP_INT);
    if (base_bits & (base_bits - 1))
      error_tok(tok, "invalid type specifier");
    if (longs > 2 || (base_bits && longs && !(base_bits & SP_DOUBLE && longs == 1)) ||
        ((c & SP_INT) && base_bits & ~SP_SHORT) || ((uns || sgn) && base_bits & ~(SP_SHORT | SP_CHAR)))
      error_tok(tok, "invalid type specifier");
    if (base_bits & SP_VOID) {
      ty = ty_void;
    } else if (base_bits & SP_BOOL) {
      ty = ty_bool;
    } else if (base_bits & SP_CHAR) {
      ty = uns ? ty_uchar : sgn ? ty_schar : ty_char;
    } else if (base_bits & SP_SHORT) {
      ty = uns ? ty_ushort : ty_short;
    } else if (base_bits & SP_FLOAT) {
      ty = ty_float;
    } else if (base_bits & SP_DOUBLE) {
      ty = longs ? ty_ldouble : ty_double;
    } else if (longs >= 2) {
      ty = uns ? ty_ullong : ty_llong;
    } else if (longs == 1) {
      ty = uns ? ty_ulong : ty_long;
    } else if (base_bits == 0 && (c & SP_INT || uns || sgn)) {
      ty = uns ? ty_uint : ty_int;
    } else if (base_bits == 0 && c == 0 && longs == 0) {
      error_tok(tok, "type name expected");
    } else {
      error_tok(tok, "invalid type specifier");
    }
  }
  if (cx_tok) {
    // Beside the real floating types, GNU C has the standard integer types.
    if (ty->kind == TY_HALF || (!is_flonum(ty) && !(is_integer(ty) && ty->kind >= TY_CHAR && ty->kind <= TY_LLONG)))
      error_tok(cx_tok, "_Complex cannot be applied to '%s'", type_str(ty));
    ty = complex_type(ty);
  }
  if (is_atomic && is_complex(ty))
    error_tok(cx_tok ? cx_tok : start, "_Atomic complex types are not supported");
  if (is_atomic && is_wide_bitint(ty))
    error_tok(tok, "_Atomic _BitInt types wider than 64 bits are not supported");
  if (attr->mode_size && is_integer(ty) && ty->kind != TY_ENUM && !is_bitint(ty)) {
    static Type *by_size[2][9];
    int idx = ty->is_unsigned;
    Type *mapped = NULL;
    switch (attr->mode_size) {
    case 1: mapped = idx ? ty_uchar : ty_schar; break;
    case 2: mapped = idx ? ty_ushort : ty_short; break;
    case 4: mapped = idx ? ty_uint : ty_int; break;
    case 8: mapped = idx ? ty_uintptr : ty_intptr; break;
    }
    (void)by_size;
    if (mapped)
      ty = mapped;
  }

  *rest = tok;
  if (is_atomic && (ty->kind == TY_ARRAY || ty->kind == TY_VLA || ty->kind == TY_FUNC))
    error_tok(start, "_Atomic cannot be applied to '%s'", type_str(ty));
  if (is_restrict) {
    if (ty->kind != TY_PTR || ty->is_nullptr || ty->base->kind == TY_FUNC)
      error_tok(restrict_tok, "'restrict' applied to '%s'", type_str(ty));
    ty = copy_type(ty);
    ty->is_restrict = true;
  }
  return vector_attribute(with_quals(ty, is_const, is_volatile, is_atomic), attr);
}

//
// Struct, union and enum
//

static bool has_storage_class(Attr *a) {
  return a->is_typedef || a->is_static || a->is_extern || a->is_tls || a->is_auto || a->is_register;
}

// Variably modified: a VLA, or built from one.
static bool is_vm_type(Type *ty) {
  while (ty->kind != TY_VLA) {
    if (ty->kind == TY_FUNC)
      ty = ty->return_ty;
    else if (ty->kind == TY_PTR || ty->kind == TY_ARRAY)
      ty = ty->base;
    else
      return false;
  }
  return true;
}

// static_assert ( constant-expression [, message] ) ; at tok, if there is one.
static bool static_assertion(Token **rest, Token *tok) {
  if (!is_kw(tok, "_Static_assert") && !is_kw(tok, "static_assert"))
    return false;
  Token *t = skip(tok->next, "(");
  int64_t v = const_expr(&t, t);
  char *msg = NULL;
  t = static_assert_message(t, &msg);
  t = skip(t, ")");
  *rest = skip(t, ";");
  if (!v)
    error_tok(tok, "static assertion failed%s%s", msg ? ": " : "", msg ? msg : "");
  return true;
}

// An alignment specifier must not ask for less than the type's alignment.
static void check_alignas(Attr *a, Type *ty) {
  if (a->alignas_tok && a->align && a->align < ty->align && !is_incomplete(ty))
    error_tok(a->alignas_tok, "alignment is less than that of the type (%d)", ty->align);
}

static int64_t max_i64(int64_t a, int64_t b) { return a > b ? a : b; }
static int64_t min_i64(int64_t a, int64_t b) { return a < b ? a : b; }

static Type *struct_decl(Token **rest, Token *tok, bool is_union);
static Type *enum_specifier(Token **rest, Token *tok);
static Node *expr(Token **rest, Token *tok);
static Node *assign(Token **rest, Token *tok);
static Node *conditional(Token **rest, Token *tok);
static Node *cast_expr(Token **rest, Token *tok);
static Node *unary(Token **rest, Token *tok);
static Node *postfix(Token **rest, Token *tok);
static Node *primary(Token **rest, Token *tok);
static Node *compound_stmt(Token **rest, Token *tok);
static Node *stmt(Token **rest, Token *tok);
static Node *lvar_init_expr(Obj *var, Token **rest, Token *tok);
static Initializer *new_initializer(Type *ty, Token *tok);
static void initializer(Token **rest, Token *tok, Initializer *init, bool elided);
static Obj *declare_global(Token *name_tok, Type *ty, Attr *attr, bool is_def);

// Notes in attr the attributes that matter for the layout (packed, ms_struct,
// gcc_struct) in an `__attribute__` after the struct body whose first member
// token is tok (the body's '{' has been consumed).
static void trailing_layout_attrs(Token *tok, Attr *attr) {
  int depth = 1;
  Token *t = tok;
  for (; t->kind != TK_EOF; t = t->next) {
    if (equal(t, "{"))
      depth++;
    else if (equal(t, "}") && --depth == 0) {
      t = t->next;
      break;
    }
  }
  while (equal(t, "__attribute__") || equal(t, "__attribute")) {
    t = skip(t->next, "(");
    t = t->next;  // the inner '('; the loop below scans its contents
    int pd = 1;
    while (t->kind != TK_EOF && pd > 0) {
      if (equal(t, "("))
        pd++;
      else if (equal(t, ")"))
        pd--;
      else if (t->kind == TK_IDENT && attr_is(t, "packed"))
        attr->is_packed = true;
      else if (t->kind == TK_IDENT && attr_is(t, "gcc_struct"))
        attr->bit_layout = BITS_GCC;
      else if (t->kind == TK_IDENT && attr_is(t, "ms_struct"))
        attr->bit_layout = BITS_MS;
      t = t->next;
    }
    t = skip(t, ")");  // the outer ')' of __attribute__(( ))
  }
}

// The type a tag names; error if it is another kind of tag.
static Type *check_tag_kind(Type *ty, TypeKind kind, Token *tag) {
  if (ty && ty->kind != kind)
    error_tok(tag, "'%.*s' was declared as another kind of tag", tag->len, tag->loc);
  return ty;
}

// The type of this tag, declared in this scope (here) or in any.
static Type *find_tag(Token *tag, TypeKind kind, bool here) {
  Type *ty = here ? hashmap_get2(&scope->tags, tag->loc, tag->len) : find_tag_any(tag);
  return check_tag_kind(ty, kind, tag);
}

// Enter a member in the names of its struct or union; duplicates are errors.
static void add_member_name(HashMap *names, Member *m) {
  if (!m->name) {
    if (is_struct_or_union(m->ty) && !m->is_bitfield)   // anonymous: its members are ours
      for (Member *a = m->ty->members; a; a = a->next)
        add_member_name(names, a);
    return;
  }
  if (hashmap_get2(names, m->name->loc, m->name->len))
    error_tok(m->name, "duplicate member '%.*s'", m->name->len, m->name->loc);
  hashmap_put2(names, m->name->loc, m->name->len, m);
}

// A second definition of a tag in one scope (C23): it must be the same type
// again, and the first one stays.
static Type *redefined_tag(Type *prev, Type *ty, Token *tag) {
  if (!same_definition(prev, ty))
    error_tok(tag, "redefinition of '%.*s' as a different type", tag->len, tag->loc);
  hashmap_put2(&scope->tags, tag->loc, tag->len, prev);
  return prev;
}

static void tag_attributes(Type *ty, Attr *attr) {
  if (attr->nodiscard)
    txw(ty)->nodiscard = attr->nodiscard;
  if (attr->deprecated)
    txw(ty)->deprecated = attr->deprecated;
  if (attr->is_transparent && ty->kind == TY_UNION)
    ty->is_transparent = true;
  if (attr->noreturn_tok || attr->fallthrough_tok)
    error_tok(attr->noreturn_tok ? attr->noreturn_tok : attr->fallthrough_tok,
              "this attribute does not apply to a type");
}

// How the bit-field m of a structure of `size` bytes is read and written: as
// one unit of its type or, where that would reach past the end (packed), as a
// smaller one; 0: byte by byte, when no unit holds the field.
int bitfield_unit(Member *m, int size) {
  if (m->ty->size > 8)
    return m->ty->size;   // wide _BitInt: accessed in limbs (bitint.c)
  for (int u = m->ty->size; u; u /= 2)
    if (m->offset + u <= size && m->bit_offset + m->bit_width <= u * 8)
      return u;
  return 0;
}

// What a bit-field of type ty gives its structure as alignment, in System V's
// layout. `want` is what an attribute asks for, or 0; `pack` is that of #pragma
// pack, which counts instead of `packed` (as in GCC and Clang), or 0.
int bitfield_align(Type *ty, int want, bool packed, int pack) {
  int align = MAX(packed && !pack ? 1 : ty->align, want);
  return MAX(pack ? MIN(align, pack) : align, 1);
}

// Whether a structure with these attributes has Microsoft's layout. Like GCC,
// only x86 knows the attribute ms_struct.
bool ms_bitfields(BitLayout layout) {
  if (layout == BITS_TARGET)
    return target.os == OS_WINDOWS && !target.posix;
  return layout == BITS_MS && target.arch == ARCH_X86_64;
}

// Places the bit-field m of a structure as Microsoft's compilers do: in a
// whole unit of its type, which the next bit-fields share if their types have
// that size and they fit. *bits is always the end of the last unit, so what is
// not a bit-field (it must set u->size = 0) starts after it. `pack` is that of
// #pragma pack, 0 without one; m->align what an attribute asks for, or 0.
// Returns false for a field of width 0, which has no place.
bool place_ms_bitfield(BitUnit *u, Member *m, int64_t width, bool packed, int pack, int64_t *bits, int64_t *align) {
  int64_t size = (int64_t)m->ty->size * 8, natural = MAX(MAX(m->ty->align, 1), m->align);
  int64_t place = packed ? MAX(m->align, 1) : natural;
  if (pack) {
    natural = MIN(natural, pack);
    place = MIN(place, pack);
  }
  if (width == 0) {
    // It counts only right after another bit-field, and then even if packed;
    // but like GCC, an `aligned` of its own always moves what follows.
    if (m->align)
      *bits = align_to(*bits, (pack ? MIN(m->align, pack) : m->align) * 8);
    if (u->size) {
      if (u->size != size)
        *bits = align_to(*bits, place * 8);
      *align = MAX(*align, natural);
    }
    u->size = 0;
    return false;
  }
  if (u->size != size || u->next + width > u->start + size) {
    // Like GCC, a unit right after one of its size is aligned only as an
    // attribute says: it differs if that one was packed and this one is not.
    if (u->size == size)
      place = pack ? MIN(m->align, pack) : m->align;
    *bits = align_to(*bits, MAX(place, 1) * 8);
    *u = (BitUnit){size, *bits, *bits};
    *bits += align_to(width, size);   // C++: it may be wider than its type
  }
  m->offset = (int)(u->start / 8);
  m->bit_offset = (int)(u->next - u->start + u->start % 8);
  u->next += width;
  if (!packed)
    *align = MAX(*align, natural);
  return true;
}

static Type *struct_decl(Token **rest, Token *tok, bool is_union) {
  TypeKind kind = is_union ? TY_UNION : TY_STRUCT;
  Attr attr;
  init_attr(&attr);
  parse_attributes(&tok, tok, &attr);

  Token *tag = NULL;
  if (tok->kind == TK_IDENT) {
    tag = tok;
    tok = tok->next;
  }
  parse_attributes(&tok, tok, &attr);

  if (tag && !equal(tok, "{")) {
    Type *ty;
    if (equal(tok, ";")) {
      // "struct X;" declares a new incomplete tag in this scope
      ty = find_tag(tag, kind, true);
    } else {
      ty = find_tag(tag, kind, false);
      if (ty && tx(ty)->deprecated)
        warn_deprecated(tag, tx(ty)->deprecated);
    }
    if (!ty) {
      ty = struct_type();
      ty->kind = kind;
      ty->array_len = INCOMPLETE_TAG;
      ty->name = tag;
      hashmap_put2(&scope->tags, tag->loc, tag->len, ty);
    }
    if (equal(tok, ";"))
      tag_attributes(ty, &attr);
    *rest = tok;
    return ty;
  }

  if (!equal(tok, "{"))
    error_tok(tok, "expected '{' or a struct/union tag");

  Type *ty = NULL, *prev = NULL;
  if (tag) {
    prev = find_tag(tag, kind, true);
    if (prev && prev->in_definition)
      error_tok(tag, "nested redefinition of '%.*s'", tag->len, tag->loc);
    if (prev && prev->array_len == INCOMPLETE_TAG) {
      ty = prev;
      prev = NULL;
    }
  }
  if (!ty) {
    ty = struct_type();
    ty->kind = kind;
    ty->name = tag;
    ty->array_len = INCOMPLETE_TAG;
    if (tag)
      hashmap_put2(&scope->tags, tag->loc, tag->len, ty);
  }
  ty->in_definition = true;
  tok = tok->next;
  HashMap names = {0};

  Member head = {0};
  Member *cur = &head;
  int idx = 0;
  int64_t bits = 0;           // struct: bit position of the next free bit
  int64_t union_bytes = 0;    // union: largest member size
  int64_t struct_align = 1;
  bool is_flex = false;
  // GCC/Clang accept __attribute__((packed)) after the closing brace, but the
  // layout below needs it, so look for it before laying out the members.
  trailing_layout_attrs(tok, &attr);
  bool packed = attr.is_packed, ms = ms_bitfields(attr.bit_layout);
  BitUnit unit = {0};

  while (!equal(tok, "}")) {
    if (tok->kind == TK_EOF)
      error_tok(tok, "unterminated struct definition");
    if (equal(tok, "__andoc_pragma_pack")) {
      tok = pragma_pack(tok);
      continue;
    }
    if (static_assertion(&tok, tok))
      continue;
    if (equal(tok, ";")) {   // an extension: a stray semicolon
      tok = tok->next;
      continue;
    }

    Attr ma;
    init_attr(&ma);
    Token *decl_start = tok;
    Type *base = declspec(&tok, tok, &ma);
    if (ma.is_constexpr)
      error_tok(tok, "constexpr is not allowed on a struct or union member");
    if (has_storage_class(&ma) || ma.inline_tok || ma.noreturn_tok || ma.nodiscard_tok || ma.fallthrough_tok)
      error_tok(decl_start, "this specifier or attribute is not allowed on a struct or union member");

    if (equal(tok, ";")) {
      // anonymous struct/union member (C11) or an empty declaration
      tok = tok->next;
      if (is_struct_or_union(base) && !base->name) {
        Member *m = xcalloc(1, sizeof(Member));
        m->ty = base;
        m->tok = tok;
        m->idx = idx++;
        m->align = MAX(packed || ma.is_packed ? 1 : base->align, ma.align);
        if (pack_cur)
          m->align = MIN(m->align, pack_cur);
        unit.size = 0;
        cur = cur->next = m;
        add_member_name(&names, m);
        if (is_union) {
          union_bytes = max_i64(union_bytes, base->size);
        } else {
          bits = align_to(bits, m->align * 8);
          m->offset = bits / 8;
          bits += (int64_t)base->size * 8;
        }
        struct_align = max_i64(struct_align, m->align);
      } else {
        diag_tok(decl_start, DG_WARN, "missing-declarations", "this declaration declares no member");
      }
      continue;
    }

    Attr first_attr = ma;
    for (;;) {
      Token *name = NULL;
      Type *mty;
      int64_t width = -1;
      Token *decl_tok = tok;
      ma = first_attr;       // what a declarator adds is its own
      if (equal(tok, ":")) {
        mty = base;
      } else {
        mty = declarator(&tok, tok, base, &name, &ma);
      }
      if (equal(tok, ":")) {
        Token *t = tok->next;
        width = const_expr(&t, t);
        tok = t;
        if (width < 0)
          error_tok(decl_tok, "negative width of a bit-field");
        if (width == 0 && name)
          error_tok(name, "zero width of a named bit-field");
        if (ma.alignas_tok)
          error_tok(ma.alignas_tok, "alignas applied to a bit-field");
      }
      parse_attributes(&tok, tok, &ma);
      mty = vector_attribute(mty, &ma);

      if (is_flex && !is_union)
        error_tok(decl_tok, "a flexible array member must be the last one");
      if (mty->kind == TY_ARRAY && mty->array_len < 0) {
        is_flex = true;
      } else if (mty->kind == TY_FUNC) {
        error_tok(decl_tok, "field declared as a function");
      } else if (is_vm_type(mty)) {
        error_tok(decl_tok, "field has a variably modified type");
      } else if (is_incomplete(mty)) {
        error_tok(decl_tok, "field has incomplete type");
      }
      check_alignas(&ma, mty);

      // Packed: the type's alignment does not count, the member's own does.
      bool member_packed = packed || ma.is_packed;
      int64_t ma_val = mty->align && !member_packed ? mty->align : 1;
      if (ma.align > ma_val)
        ma_val = ma.align;
      if (pack_cur && ma_val > pack_cur)
        ma_val = pack_cur;

      Member *m = xcalloc(1, sizeof(Member));
      m->ty = mty;
      m->name = name;
      m->tok = name ? name : decl_tok;
      m->idx = idx++;
      m->deprecated = ma.deprecated;

      if (width >= 0) {
        int64_t size = (int64_t)mty->size * 8;
        if (!is_integer(mty))
          error_tok(decl_tok, "bit-field has invalid type");
        if (width > (is_bitint(mty) ? mty->bit_width : is_bool_type(mty) ? 1 : size))
          error_tok(decl_tok, "width of bit-field exceeds its type");
        // A unit of a wide _BitInt is larger than its alignment: the field may
        // begin at any aligned address from which it fits in the type.
        int64_t step = is_bitint(mty) ? (int64_t)mty->align * 8 : size;
        if (ms && !is_union) {
          m->align = ma.align;
          if (!place_ms_bitfield(&unit, m, width, member_packed, pack_cur, &bits, &struct_align))
            goto next_declarator;
        } else if (width == 0) {
          if (ms)
            goto next_declarator;
          step = max_i64(step, (int64_t)ma.align * 8);
          if (!is_union)
            bits = align_to(bits, step);
          // AAPCS64 10.1.8.2: the container counts for the structure's
          // alignment, packed or not. In the x86-64 psABI it does not.
          if (target.arch == ARCH_ARM64)
            struct_align = max_i64(struct_align, max_i64(ma.align, mty->align));
          goto next_declarator;   // zero-width bit-fields have no member
        }
        m->is_bitfield = true;
        m->bit_width = (int)width;
        if (ms && !is_union) {
          // it has its place
        } else if (is_union) {
          m->offset = 0;
          m->bit_offset = 0;
          union_bytes = max_i64(union_bytes, (width + 7) / 8);
        } else if (member_packed || pack_cur) {
          // (GCC; Clang ignores the attribute under #pragma pack.)
          if (ma.align)
            bits = align_to(bits, (pack_cur ? MIN(ma.align, pack_cur) : ma.align) * 8);
          m->offset = (int)(bits / 8);
          m->bit_offset = (int)(bits % 8);
          bits += width;
        } else {
          if (ma.align)
            bits = align_to(bits, ma.align * 8);
          if (bits % step + width > size)
            bits = align_to(bits, step);
          m->offset = (int)(bits / step * (step / 8));
          m->bit_offset = (int)(bits % step);
          bits += width;
        }
        m->align = ms ? (int)ma_val : bitfield_align(mty, ma.align, member_packed, pack_cur);
        if (ms ? !member_packed : name || target.arch == ARCH_ARM64)
          struct_align = max_i64(struct_align, m->align);
      } else {
        m->align = (int)ma_val;
        unit.size = 0;
        if (is_union) {
          m->offset = 0;
          union_bytes = max_i64(union_bytes, mty->size);
        } else {
          bits = align_to(bits, ma_val * 8);
          m->offset = (int)(bits / 8);
          bits += (int64_t)mty->size * 8;
        }
        struct_align = max_i64(struct_align, ma_val);
      }
      cur = cur->next = m;
      if (name)
        add_member_name(&names, m);

    next_declarator:
      if (equal(tok, ",")) {
        tok = tok->next;
        continue;
      }
      break;
    }
    tok = skip(tok, ";");
  }
  tok = tok->next;   // '}'
  parse_attributes(&tok, tok, &attr);

  if (attr.align > struct_align)
    struct_align = attr.align;
  int64_t total_bits = is_union ? union_bytes * 8 : bits;
  ty->array_len = 0;
  ty->in_definition = false;
  tag_attributes(ty, &attr);
  ty->members = head.next;
  ty->is_flexible = is_flex;
  ty->is_packed = packed;
  ty->align = (int)struct_align;
  ty->size = (int)align_to((total_bits + 7) / 8, struct_align);
  for (Member *m = ty->members; m; m = m->next)
    if (m->is_bitfield)
      m->bf_unit = bitfield_unit(m, ty->size);
  complete_copies(ty);
  *rest = tok;
  return prev ? redefined_tag(prev, ty, tag) : ty;
}

// The integer type an enumeration without a fixed one is compatible with, as
// GCC and Clang choose it: unsigned int, or int with a negative enumerator, or
// the 64-bit types; the smallest that fits when packed.
static Type *enum_compatible_type(int64_t lo, uint64_t hi, bool packed) {
  if (packed && lo < 0) {
    if (lo >= INT8_MIN && hi <= INT8_MAX)
      return ty_schar;
    if (lo >= INT16_MIN && hi <= INT16_MAX)
      return ty_short;
  } else if (packed && hi <= UINT16_MAX) {
    return hi <= UINT8_MAX ? ty_uchar : ty_ushort;
  }
  if (lo < 0)
    return lo >= INT32_MIN && hi <= INT32_MAX ? ty_int : ty_intptr;
  return hi <= UINT32_MAX ? ty_uint : ty_uintptr;
}

static void set_enum_base(Type *ty, Type *base) {
  txw(ty)->enum_base = base;
  ty->size = base->size;
  ty->align = base->align;
  ty->is_unsigned = base->is_unsigned;
  ty->array_len = 0;
}

// Type of an enumerator while its list is still being read (and, unless the
// enumeration's own type is used, after it).
static Type *enumerator_type(int64_t val, bool is_unsigned) {
  if (is_unsigned)
    return ty_uintptr;
  return val >= INT32_MIN && val <= INT32_MAX ? ty_int : ty_intptr;
}

static bool fits_integer(int64_t val, bool is_unsigned, Type *ty) {
  if (ty->kind == TY_BOOL)
    return !is_unsigned && (val == 0 || val == 1);
  if (is_unsigned)
    return ty->is_unsigned && ty->size >= 8;
  if (val < 0)
    return !ty->is_unsigned && (ty->size >= 8 || val >= -((int64_t)1 << (ty->size * 8 - 1)));
  int bits = ty->size * 8 - !ty->is_unsigned;
  return bits >= 63 || val < ((int64_t)1 << bits);
}

static Type *enum_specifier(Token **rest, Token *tok) {
  Attr attr;
  init_attr(&attr);
  parse_attributes(&tok, tok, &attr);
  Token *tag = NULL;
  if (tok->kind == TK_IDENT) {
    tag = tok;
    tok = tok->next;
  }
  parse_attributes(&tok, tok, &attr);

  // C23: a fixed underlying type, "enum E : size_t { ... }". The enum takes
  // that type's size and signedness. ("enum E : 3" in a struct is a bit-field.)
  Type *fixed = NULL;
  if (equal(tok, ":") && is_typename(tok->next)) {
    Token *at = tok->next;
    Attr fa;
    init_attr(&fa);
    fixed = declspec(&tok, at, &fa);
    if (has_storage_class(&fa) || fa.is_constexpr || fa.inline_tok || fa.noreturn_tok || fa.alignas_tok)
      error_tok(at, "expected the underlying type of the enumeration");
    if (!is_integer(fixed) || fixed->kind == TY_ENUM || is_bitint(fixed))
      error_tok(at, "an enum's underlying type must be an integer type");
    fixed = unqualified(fixed);
    if (!equal(tok, "{") && !equal(tok, ";"))
      error_tok(tok, "an underlying type is only allowed in a definition or in 'enum %.*s : type;'",
                tag ? tag->len : 0, tag ? tag->loc : "");
  }

  if (tag && !equal(tok, "{")) {
    Type *ty = find_tag(tag, TY_ENUM, equal(tok, ";"));
    if (!ty) {
      ty = enum_type();
      ty->array_len = INCOMPLETE_TAG;
      ty->name = tag;
      hashmap_put2(&scope->tags, tag->loc, tag->len, ty);
      if (!fixed && opt_c_version >= 202311)
        diag_tok(tag, DG_WARN, "pedantic", "forward reference to 'enum %.*s', which has no fixed underlying type",
                 tag->len, tag->loc);
    } else if (tx(ty)->deprecated && !equal(tok, ";")) {
      warn_deprecated(tag, tx(ty)->deprecated);
    }
    if (fixed) {
      if (tx(ty)->enum_base && (!tx(ty)->is_enum_fixed || !is_compatible(tx(ty)->enum_base, fixed)))
        error_tok(tag, "'enum %.*s' was declared with another underlying type", tag->len, tag->loc);
      if (!tx(ty)->enum_base) {
        txw(ty)->is_enum_fixed = true;
        set_enum_base(ty, fixed);
        complete_copies(ty);
      }
    }
    if (equal(tok, ";"))
      tag_attributes(ty, &attr);
    *rest = tok;
    return ty;
  }
  if (!equal(tok, "{"))
    error_tok(tok, "expected '{' after enum");

  Type *ty = NULL, *prev = NULL;
  if (tag) {
    prev = find_tag(tag, TY_ENUM, true);
    if (prev && prev->in_definition)
      error_tok(tag, "nested redefinition of 'enum %.*s'", tag->len, tag->loc);
    if (prev && tx(prev)->enum_base && (tx(prev)->is_enum_fixed != (fixed != NULL) ||
                                    (fixed && !is_compatible(tx(prev)->enum_base, fixed))))
      error_tok(tag, "'enum %.*s' was declared with another underlying type", tag->len, tag->loc);
    if (prev && !tx(prev)->enumerators) {   // only declared so far
      ty = prev;
      prev = NULL;
    }
  }
  if (!ty) {
    ty = enum_type();
    ty->name = tag;
    ty->array_len = INCOMPLETE_TAG;
    if (tag)
      hashmap_put2(&scope->tags, tag->loc, tag->len, ty);
  }
  if (fixed) {
    txw(ty)->is_enum_fixed = true;
    set_enum_base(ty, fixed);
  }
  ty->in_definition = true;
  tok = tok->next;

  Enumerator head = {0};
  Enumerator *cur = &head;
  int64_t val = 0;            // the next value, as a uint64_t if val_uns
  bool val_uns = false, overflow = false;
  int64_t lo = 0;
  uint64_t hi = 0;
  bool all_int = true;
  while (!equal(tok, "}")) {
    Token *name = tok;
    if (name->kind != TK_IDENT)
      error_tok(name, "expected an enumerator name");
    tok = tok->next;
    Attr ea;
    init_attr(&ea);
    parse_attributes(&tok, tok, &ea);
    if (equal(tok, "=")) {
      Token *at = tok->next;
      Node *e = const_expr_node(&tok, at);
      val = eval(e);
      val_uns = e->ty->is_unsigned && val < 0;
      overflow = false;
    }
    if (overflow || (fixed && !fits_integer(val, val_uns, fixed)))
      error_tok(name, "value of enumerator '%.*s' does not fit in %s", name->len, name->loc,
                fixed ? format("the underlying type '%s'", type_str(fixed)) : "any integer type");

    Enumerator *en = xcalloc(1, sizeof(Enumerator));
    en->name = name;
    en->val = val;
    en->is_unsigned = val_uns;
    cur = cur->next = en;
    VarScope *vs = find_in_scope(name);
    if (vs) {
      // C23: allowed when the whole enum is defined again (redefined_tag checks)
      if (!prev || !vs->is_enum || vs->enum_val != val)
        redeclared(name);
    } else {
      vs = push_var(scope, name->loc, name->len);
      vs->is_enum = true;
      vs->enum_val = val;
      vs->enum_ty = fixed ? ty : enumerator_type(val, val_uns);
    }
    if (ea.deprecated)
      vs->deprecated = ea.deprecated;
    if (!val_uns)
      lo = min_i64(lo, val);
    if (val_uns || val > 0)
      hi = MAX(hi, (uint64_t)val);
    all_int = all_int && !val_uns && val >= INT32_MIN && val <= INT32_MAX;

    overflow = val_uns && val == -1;
    if (!val_uns && val == INT64_MAX)
      val_uns = true;
    val = (int64_t)((uint64_t)val + 1);
    if (!equal(tok, ","))
      break;
    tok = tok->next;
  }
  if (!head.next)
    error_tok(tok, "an enumeration needs at least one enumerator");
  tok = skip(tok, "}");
  parse_attributes(&tok, tok, &attr);

  if (!fixed) {
    if (lo < 0 && hi > INT64_MAX)
      error_tok(tag ? tag : tok, "the enumerators do not fit in one integer type");
    set_enum_base(ty, enum_compatible_type(lo, hi, attr.is_packed));
    // C23 6.7.3.3: when not all values fit in int, the enumerators have the
    // enumerated type once the list is complete.
    if (!all_int && opt_c_version >= 202311 && !prev)
      for (Enumerator *e = head.next; e; e = e->next)
        find_in_scope(e->name)->enum_ty = ty;
  }
  txw(ty)->enumerators = head.next;
  ty->in_definition = false;
  tag_attributes(ty, &attr);
  complete_copies(ty);
  *rest = tok;
  return prev ? redefined_tag(prev, ty, tag) : ty;
}

//
// Declarators
//

static Type *array_suffix(Token **rest, Token *tok, Type *ty, Attr *attr);
static Type *func_params(Token **rest, Token *tok, Type *ret, Attr *attr);

// Parse the suffixes of a declarator: "[...]" and "(...)". Sets *rest to the
// token after them (and after any trailing attributes).
static Type *type_suffix(Token **rest, Token *tok, Type *ty, Attr *attr) {
  if (equal(tok, "("))
    return func_params(rest, tok->next, ty, attr);
  if (equal(tok, "["))
    return array_suffix(rest, tok, ty, attr);
  *rest = tok;
  return ty;
}

// `static` and type qualifiers in the [] of a parameter: they belong to the
// pointer that an outermost array becomes. Set by the outermost array_suffix.
typedef struct {
  Token *tok;       // the first of them, or NULL
  bool is_const, is_volatile, is_restrict;
} ArrayQuals;
static ArrayQuals array_quals;

static int param_depth;     // > 0 inside a parameter list

static void check_element_type(Type *ty, Token *tok) {
  if (ty->kind == TY_FUNC || ty->kind == TY_VOID || is_incomplete(ty))
    error_tok(tok, "array of elements of type '%s'", type_str(ty));
}

static Type *array_suffix(Token **rest, Token *tok, Type *ty, Attr *attr) {
  Token *open = tok;
  tok = tok->next;
  ArrayQuals q = {0};
  for (;; tok = tok->next) {
    if (equal(tok, "const"))
      q.is_const = true;
    else if (equal(tok, "volatile"))
      q.is_volatile = true;
    else if (equal(tok, "restrict") || equal(tok, "__restrict") || equal(tok, "__restrict__"))
      q.is_restrict = true;
    else if (equal(tok, "_Nonnull") || equal(tok, "_Nullable") || equal(tok, "_Null_unspecified"))
      continue;
    else if (!equal(tok, "static") && !equal(tok, "_Atomic"))
      break;
    if (!q.tok)
      q.tok = tok;
  }
  if (q.tok && !param_depth)
    error_tok(q.tok, "'static' or a type qualifier in an array declarator that is not a parameter");

  if (equal(tok, "]") || (equal(tok, "*") && equal(tok->next, "]"))) {
    bool star = equal(tok, "*");
    if (star && !param_depth)
      error_tok(tok, "'[*]' outside of a function prototype");
    if (star)
      tok = tok->next;
    tok = skip(tok, "]");
    parse_attributes(&tok, tok, attr);
    Type *inner = type_suffix(rest, tok, ty, attr);
    check_element_type(inner, open);
    array_quals = q;
    return array_of(inner, -1);
  }

  Node *len = assign(&tok, tok);
  tok = skip(tok, "]");
  parse_attributes(&tok, tok, attr);
  Type *inner = type_suffix(rest, tok, ty, attr);
  check_element_type(inner, open);
  array_quals = q;

  add_type(len);
  if (!is_integer(len->ty))
    error_tok(open, "size of array has non-integer type");
  if (is_const_node(len)) {
    int64_t n = eval(len);
    if (n < 0)
      error_tok(open, "array size is negative");
    if (inner->size > 0 && n > INT32_MAX / inner->size)
      error_tok(open, "array is too large");
    if (inner->kind != TY_VLA)
      return array_of(inner, (int)n);
  }

  // Variable length array: sizes are computed when the declaration runs.
  Type *vla = vla_of(inner, len);
  Obj *sz = new_lvar("", ty_uintptr, open);
  txw(vla)->vla_size = sz;
  Node *elem = size_expr_of(inner, open);
  Node *bytes = new_binary(ND_MUL, new_cast(len, ty_uintptr), elem, open);
  Node *assign_size = new_binary(ND_ASSIGN, new_var_node(sz, open), bytes, open);
  vla_pending = new_comma(vla_pending, assign_size, open);
  return vla;
}

// Parameter list after '('; returns a function type with its parameter
// Types and sets last_params to the matching parameter Objs.
static Type *func_params(Token **rest, Token *tok, Type *ret, Attr *attr) {
  if (ret->kind == TY_FUNC || ret->kind == TY_ARRAY || ret->kind == TY_VLA)
    error_tok(tok, "a function cannot return %s", ret->kind == TY_FUNC ? "a function" : "an array");
  Type *fn = func_type(ret);
  Scope *sc = enter_scope();
  param_depth++;
  Obj *obj_head = NULL, *obj_tail = NULL;
  Type head = {0};
  Type *cur = &head;

  if (equal(tok, "void") && equal(tok->next, ")")) {
    tok = tok->next;
  } else if (equal(tok, ")")) {
    fn->is_oldstyle = opt_c_version < 202311;   // C23: the same as (void)
  } else if (tok->kind == TK_IDENT && !is_typename(tok)) {
    if (opt_c_version >= 202311)
      error_tok(tok, "unknown type name '%.*s'", tok->len, tok->loc);
    // K&R identifier list: parameter types come from the declarations
    // that follow the declarator.
    fn->is_oldstyle = true;
    for (;;) {
      Obj *o = new_obj(tok_name(tok), ty_int, tok);
      o->is_local = true;
      if (obj_tail)
        obj_tail->next = o;
      else
        obj_head = o;
      obj_tail = o;
      Type *p = copy_type(ty_int);
      p->name = tok;
      cur = cur->next = p;
      tok = tok->next;
      if (!equal(tok, ","))
        break;
      tok = tok->next;
    }
  } else {
    for (;;) {
      if (equal(tok, "...")) {
        fn->is_variadic = true;
        tok = tok->next;
        break;
      }
      Attr pa;
      init_attr(&pa);
      Token *start = tok;
      Type *base = declspec(&tok, tok, &pa);
      if (pa.is_constexpr)
        error_tok(tok, "constexpr is not allowed on a parameter");
      if (pa.is_typedef || pa.is_static || pa.is_extern || pa.is_tls || pa.is_auto || pa.inline_tok ||
          pa.alignas_tok)
        error_tok(start, "a parameter allows no storage class but 'register', no 'inline' and no 'alignas'");
      Token *name = NULL;
      array_quals = (ArrayQuals){0};
      Type *pty = declarator(&tok, tok, base, &name, &pa);
      if (pa.noreturn_tok || pa.nodiscard_tok || pa.fallthrough_tok)
        error_tok(start, "this specifier or attribute does not apply to a parameter");
      if (pty->kind == TY_ARRAY || pty->kind == TY_VLA) {
        pty = pointer_to(pty->base);
        pty->is_restrict = array_quals.is_restrict;
        pty->is_const = array_quals.is_const;
        pty->is_volatile = array_quals.is_volatile;
      } else if (pty->kind == TY_FUNC)
        pty = pointer_to(pty);
      else if (pty->kind == TY_VOID)
        error_tok(name ? name : tok, "parameter has void type");

      Type *p = copy_type(pty);
      p->name = name;
      p->next = NULL;
      cur = cur->next = p;

      Obj *o = new_obj(name ? tok_name(name) : "", pty, name ? name : tok);
      o->is_local = true;
      o->is_static = false;
      o->is_register = pa.is_register;
      o->deprecated = pa.deprecated;
      if (name)
        push_new_var(sc, name, o);
      if (obj_tail)
        obj_tail->next = o;
      else
        obj_head = o;
      obj_tail = o;

      if (!equal(tok, ","))
        break;
      tok = tok->next;
    }
  }
  tok = skip(tok, ")");
  parse_attributes(&tok, tok, attr);
  leave_scope();
  param_depth--;

  fn->params = head.next;
  last_params = obj_head;
  last_param_scope = sc;
  *rest = tok;
  return fn;
}

// Declarator: pointers, then a name or a nested declarator, then suffixes.
// `name` receives the identifier token (NULL for abstract declarators).
static Type *declarator(Token **rest, Token *tok, Type *ty, Token **name, Attr *attr) {
  parse_attributes(&tok, tok, attr);   // int (__attribute__((ms_abi)) *fp)(int)
  while (equal(tok, "*")) {
    Token *star = tok;
    ty = pointer_to(ty);
    tok = tok->next;
    bool c = false, v = false, a = false, r = false;
    for (;;) {
      if (equal(tok, "const") || equal(tok, "__const") || equal(tok, "__const__")) {
        c = true;
      } else if (equal(tok, "volatile") || equal(tok, "__volatile") || equal(tok, "__volatile__")) {
        v = true;
      } else if (equal(tok, "_Atomic") && !equal(tok->next, "(")) {
        a = true;
      } else if (equal(tok, "restrict") || equal(tok, "__restrict") || equal(tok, "__restrict__")) {
        if (ty->base->kind == TY_FUNC)
          error_tok(star, "'restrict' applied to a pointer to a function");
        r = true;
      } else if (equal(tok, "_Nonnull") || equal(tok, "_Nullable") || equal(tok, "_Null_unspecified")) {
        // accepted and ignored
      } else if (equal(tok, "__attribute__") || equal(tok, "__attribute") || is_attr_list(tok)) {
        parse_attributes(&tok, tok, attr);
        continue;
      } else {
        break;
      }
      tok = tok->next;
    }
    ty->is_const = c;
    ty->is_volatile = v;
    ty->is_atomic = a;
    ty->is_restrict = r;
  }

  // A parenthesised declarator: "(" followed by something other than ")"
  // or a type name is a nested declarator, not a parameter list.
  bool attr_first = (equal(tok->next, "__attribute__") || equal(tok->next, "__attribute")) &&
                    (equal(skip_attr_specs(tok->next), "*") || equal(skip_attr_specs(tok->next), "("));
  if (equal(tok, "(") && !equal(tok->next, ")") && (!is_typename(tok->next) || attr_first)) {
    Token *inner = tok->next;
    Token *after = skip_parens(tok);
    Token *end;
    ty = type_suffix(&end, after, ty, attr);
    Token *dummy;
    ty = declarator(&dummy, inner, ty, name, attr);
    *rest = end;
    return vector_attribute(ty, attr);
  }

  if (tok->kind == TK_IDENT && name) {
    *name = tok;
    tok = tok->next;
    parse_attributes(&tok, tok, attr);
  }
  ty = type_suffix(&tok, tok, ty, attr);
  parse_attributes(&tok, tok, attr);
  if (equal(tok, "__asm__") || equal(tok, "__asm") || equal(tok, "asm")) {
    Token *t = skip(tok->next, "(");
    if (t->kind != TK_STR)
      error_tok(t, "expected a string literal in asm label");
    attr->asm_name = concat_strings(&t, t)->str;
    tok = skip(t, ")");
    parse_attributes(&tok, tok, attr);   // attributes may follow the asm label
  }
  *rest = tok;
  return vector_attribute(ty, attr);
}

// type-name: specifiers followed by an abstract declarator.
static Type *type_name(Token **rest, Token *tok) {
  if (opt_cxx_version)
    return cxx_type_name(rest, tok);
  Attr attr;
  init_attr(&attr);
  Token *start = tok;
  Type *ty = type_name_attr(rest, tok, &attr);
  if (attr.is_constexpr)
    error_tok(start, "constexpr is not allowed in a type name");
  if (has_storage_class(&attr))
    error_tok(start, "a storage class is not allowed in a type name");
  return ty;
}

// The same with the storage-class specifiers that a compound literal allows.
static Type *type_name_attr(Token **rest, Token *tok, Attr *attr) {
  Token *start = tok;
  Type *ty = declspec(&tok, tok, attr);
  if (attr->inline_tok || attr->noreturn_tok || attr->alignas_tok || attr->nodiscard_tok || attr->fallthrough_tok)
    error_tok(start, "this specifier or attribute is not allowed in a type name");
  Token *name = NULL;
  ty = declarator(rest, tok, ty, &name, attr);
  if (name)
    error_tok(name, "unexpected name in a type name");
  return ty;
}

//
// Constant evaluation
//

// The value of a C23 constexpr object (Obj.constval). `known` is set once the
// initializer has been checked and its value recorded; until then the object
// is not a constant. A structure, union or array has its bytes in `data`.
typedef struct ConstexprVal ConstexprVal;
struct ConstexprVal {
  bool known;
  bool is_flo;      // fval is valid (floating object); otherwise ival
  int64_t ival;     // integer bits, already truncated to the object's type
  long double fval; // floating value, rounded to the object's type
  uint64_t *wide;   // limbs of a value of a type for which is_wide_int() holds
  u128 quad;        // the same in binary128
  char *data;       // aggregates and complex numbers: the bytes, as in Obj.init_data
};
// The constexpr object whose initializer is being parsed (NULL otherwise).
// Saved and restored around nested initializers.
static Obj *constexpr_init_var;

static bool exact_fp_consts(void);
static u128 eval_quad(Node *node);

static ConstexprVal *find_constexpr(Obj *var) {
  return var->constval;
}

static ConstexprVal *constexpr_register(Obj *var) {
  if (!var->constval)
    var->constval = xcalloc(1, sizeof(ConstexprVal));
  return var->constval;
}


// The bytes of the subobject that n (a member or element of a constexpr
// aggregate) designates, or NULL if n is something else.
static char *const_subobject(Node *n) {
  switch (n->kind) {
  case ND_VAR:
    return n->var->constval && n->var->constval->known ? n->var->constval->data : NULL;
  case ND_MEMBER: {
    char *p = const_subobject(n->lhs);
    return p ? p + n->member->offset : NULL;
  }
  case ND_DEREF: {
    // array element: *(array + constant byte offset)
    Node *a = n->lhs, *off = NULL;
    if (a->kind == ND_ADD) {
      off = a->rhs;
      a = a->lhs;
    }
    if (a->ty->kind != TY_ARRAY || (off && !is_const_node(off)))
      return NULL;
    char *p = const_subobject(a);
    if (!p)
      return NULL;
    int64_t o = off ? eval_rel(off, NULL) : 0;
    return o >= 0 && o + n->ty->size <= a->ty->size ? p + o : NULL;
  }
  default:
    return NULL;
  }
}

static bool is_const_subobject(Node *n) {
  return (is_numeric(n->ty) || n->ty->kind == TY_PTR) && const_subobject(n);
}

bool is_const_node(Node *n) {
  if (!n)
    return false;
  switch (n->kind) {
  case ND_NUM:
    return true;
  case ND_VAR: {
    ConstexprVal *c = find_constexpr(n->var);
    return c && c->known && (!c->data || is_complex(n->ty));
  }
  case ND_MEMBER:
    if (is_complex(n->lhs->ty))
      return is_const_node(n->lhs);
    return is_const_subobject(n);
  case ND_DEREF:
    return is_const_subobject(n);
  case ND_VLANES:
    for (Node *a = n->args; a; a = a->next)
      if (!is_const_node(a))
        return false;
    return true;
  case ND_CAST:
    if (is_vector(n->lhs->ty) && n->ty->kind == TY_INT128)
      return false;
    return is_const_node(n->lhs);
  case ND_NEG:
  case ND_BITNOT:
  case ND_NOT:
  case ND_VSPLAT:
  case ND_VCONV:
    return is_const_node(n->lhs);
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD:
  case ND_BITAND: case ND_BITOR: case ND_BITXOR: case ND_SHL: case ND_SHR:
  case ND_EQ: case ND_NE: case ND_LT: case ND_LE: case ND_LOGAND: case ND_LOGOR:
  case ND_COMPLEX: case ND_VELEM: case ND_VSHUF:
    return is_const_node(n->lhs) && is_const_node(n->rhs);
  case ND_COND:
    return is_const_node(nx(n)->cond) && is_const_node(nx(n)->then) && is_const_node(nx(n)->els);
  default:
    return false;
  }
}

int64_t truncate_int(int64_t v, Type *ty) {
  if (ty->kind == TY_BOOL)
    return v != 0;
  if (is_bitint(ty) && ty->bit_width < 64) {
    int k = 64 - ty->bit_width;
    uint64_t u = (uint64_t)v << k;
    return ty->is_unsigned ? (int64_t)(u >> k) : (int64_t)u >> k;
  }
  switch (ty->size) {
  case 1: return ty->is_unsigned ? (int64_t)(uint8_t)v : (int64_t)(int8_t)v;
  case 2: return ty->is_unsigned ? (int64_t)(uint16_t)v : (int64_t)(int16_t)v;
  case 4: return ty->is_unsigned ? (int64_t)(uint32_t)v : (int64_t)(int32_t)v;
  default: return v;
  }
}

long double round_fp(long double x, Type *ty) {
  if (ty->kind == TY_HALF)
    return half_value(half_bits(x));
  if (ty->kind == TY_FLOAT)
    return (float)x;
  if (ty->kind == TY_DOUBLE || (ty->kind == TY_LDOUBLE && target.long_double_is_double))
    return (double)x;
  return x;
}

// Integer (or pointer) value of the constant subobject n at p.
static int64_t subobject_int(Node *n, char *p) {
  uint64_t v = 0;
  if (n->kind == ND_MEMBER && n->member->is_bitfield) {
    Member *m = n->member;
    for (int i = 0; i < m->bit_width; i++) {
      int b = m->bit_offset + i;
      v |= (uint64_t)((p[b >> 3] >> (b & 7)) & 1) << i;
    }
    if (!n->ty->is_unsigned && m->bit_width < 64 && (v >> (m->bit_width - 1)) & 1)
      v |= ~(uint64_t)0 << m->bit_width;
    return (int64_t)v;
  }
  for (int i = 0; i < n->ty->size && i < 8; i++)
    v |= (uint64_t)(uint8_t)p[i] << (8 * i);
  return truncate_int((int64_t)v, n->ty);
}

static u128 load_u128(char *p) {
  u128 q = {0, 0};
  for (int i = 7; i >= 0; i--) {
    q.lo = (q.lo << 8) | (uint8_t)p[i];
    q.hi = (q.hi << 8) | (uint8_t)p[8 + i];
  }
  return q;
}

// Floating value of type ty at p (target format).
long double fp_at(Type *ty, char *p) {
  if (ty->kind == TY_HALF)
    return half_value((uint16_t)((uint8_t)p[0] | (uint8_t)p[1] << 8));
  if (ty->kind == TY_FLOAT) {
    float f;
    memcpy(&f, p, 4);
    return f;
  }
  if (ty->kind == TY_DOUBLE || ty->size == 8) {
    double d;
    memcpy(&d, p, 8);
    return d;
  }
  // binary128 or x87: the same sign and exponent fields, other significands
  u128 q = load_u128(p);
  uint64_t se = target.long_double_is_quad ? q.hi >> 48 : q.hi & 0xffff;
  int e = (int)(se & 0x7fff);
  long double m;
  if (target.long_double_is_quad) {
    uint64_t frac = q.hi & 0xffffffffffffULL;
    if (e == 0x7fff)
      return frac | q.lo ? NAN : se >> 15 ? -INFINITY : INFINITY;
    m = ((e ? 1.0L : 0.0L) + frac / 281474976710656.0L) + q.lo / 281474976710656.0L / 18446744073709551616.0L;
  } else {
    if (e == 0x7fff)
      return q.lo << 1 ? NAN : se >> 15 ? -INFINITY : INFINITY;
    m = q.lo / 9223372036854775808.0L;
  }
  int k = (e ? e : 1) - 16383;
  long double f = k < 0 ? 0.5L : 2.0L;
  for (int i = k < 0 ? -k : k; i; i >>= 1, f *= f)
    if (i & 1)
      m *= f;
  return se >> 15 ? -m : m;
}

// A constant that is computed from vectors, as a number of its type. The
// bytes of a wider one than 64 bits are in *wide too.
static Node *from_vector(Node *node) {
  Type *ty = unqualified(node->ty);
  char *bytes = xcalloc(MAX(node->lhs->ty->size, 16), 1), *p = bytes;
  vector_constant(node->lhs, bytes);
  if (node->kind == ND_VELEM) {
    int64_t i = eval(node->rhs);
    if (i < 0 || i >= node->lhs->ty->array_len)
      error_tok(node->tok, "the index of a vector element is out of range");
    p += i * ty->size;
  }
  if (is_flonum(ty))
    return new_float_node(fp_at(ty, p), ty, node->tok);
  int64_t v = 0;
  memcpy(&v, p, MIN(ty->size, 8));
  Node *n = new_int_node(truncate_int(v, ty), ty, node->tok);
  if (ty->size > 8)
    nxw(n)->wide = (uint64_t *)p;
  return n;
}

static bool is_from_vector(Node *n) {
  return n->kind == ND_VELEM || (n->kind == ND_CAST && is_vector(n->lhs->ty));
}

static void eval_complex(Node *node, u128 out[2]);
static void eval_complex_int(Node *node, int64_t out[2]);
static bool complex_equal(Node *a, Node *b);
static long double fp_of_quad(u128 q, Type *ty);

// n: a part of a complex constant that is not an object. Which part.
static int part_index(Node *n) {
  return n->kind == ND_MEMBER && is_complex(n->lhs->ty) && !const_subobject(n) ? n->member->idx : -1;
}

long double eval_fp(Node *node) {
  if (is_from_vector(node))
    return eval_fp(from_vector(node));
  switch (node->kind) {
  case ND_MEMBER:
  case ND_DEREF:
    if (part_index(node) >= 0) {
      u128 q[2];
      eval_complex(node->lhs, q);
      return fp_of_quad(q[part_index(node)], node->ty);
    }
    if (is_const_subobject(node)) {
      char *p = const_subobject(node);
      if (is_flonum(node->ty))
        return fp_at(node->ty, p);
      int64_t v = subobject_int(node, p);
      return node->ty->is_unsigned ? (long double)(uint64_t)v : (long double)v;
    }
    error_tok(node->tok, "initializer element is not a compile-time constant");
  case ND_NUM:
    if (is_flonum(node->ty))
      return round_fp(nx(node)->fval, node->ty);
    return node->ty->is_unsigned ? (long double)(uint64_t)node->val : (long double)node->val;
  case ND_CAST: {
    Type *src = node->lhs->ty;
    long double x;
    if (is_wide_int(src))
      return wide_to_ldouble(node->lhs, node->ty);
    if (is_flonum(src))
      x = eval_fp(node->lhs);
    else if (src->is_unsigned)
      x = (long double)(uint64_t)eval_rel(node->lhs, NULL);
    else
      x = (long double)eval_rel(node->lhs, NULL);
    return round_fp(x, node->ty);
  }
  case ND_NEG:
    return round_fp(-eval_fp(node->lhs), node->ty);
  case ND_ADD:
    return round_fp(eval_fp(node->lhs) + eval_fp(node->rhs), node->ty);
  case ND_SUB:
    return round_fp(eval_fp(node->lhs) - eval_fp(node->rhs), node->ty);
  case ND_MUL:
    return round_fp(eval_fp(node->lhs) * eval_fp(node->rhs), node->ty);
  case ND_DIV:
    return round_fp(eval_fp(node->lhs) / eval_fp(node->rhs), node->ty);
  case ND_COND:
    return eval_truth(nx(node)->cond) ? eval_fp(nx(node)->then) : eval_fp(nx(node)->els);
  case ND_COMMA:
    eval_rel(node->lhs, NULL);
    return eval_fp(node->rhs);
  case ND_VAR: {
    ConstexprVal *c = find_constexpr(node->var);
    if (c && c->known)
      return c->is_flo ? c->fval
             : node->ty->is_unsigned ? (long double)(uint64_t)c->ival : (long double)c->ival;
    error_tok(node->tok, "initializer element is not a compile-time constant");
  }
  default:
    error_tok(node->tok, "initializer element is not a compile-time constant");
  }
}

// Truth value of a constant expression; the address of an object is true.
bool eval_truth(Node *node) {
  if (is_complex(node->ty))
    return !complex_equal(node, new_int_node(0, ty_int, node->tok));
  if (is_flonum(node->ty))
    return eval_fp(node) != 0;
  if (is_wide_int(node->ty))
    return !wide_is_zero(node);
  char **label = NULL;
  int64_t v = eval_rel(node, &label);
  return label || v;
}

// Offset of an address constant (&var, &var.member, &arr[i]); sets *label.
static int64_t eval_addr(Node *node, char ***label) {
  switch (node->kind) {
  case ND_VAR:
    if (node->var->is_local || node->var->is_auto_literal)
      error_tok(node->tok, "initializer element is not a compile-time constant");
    *label = &node->var->name;
    return 0;
  case ND_DEREF:
    return eval_rel(node->lhs, label);
  case ND_MEMBER:
    return eval_addr(node->lhs, label) + node->member->offset;
  default:
    error_tok(node->tok, "initializer element is not a compile-time constant");
  }
}

// Integer value of a constant expression. If `label` is non-NULL, an address
// constant is accepted: its symbol is stored in *label and the returned value
// is the addend.
int64_t eval_rel(Node *node, char ***label) {
  Type *ty = node->ty;
  if (is_from_vector(node))
    return eval_rel(from_vector(node), label);
  // A value of more than 64 bits is computed by wide_eval; this gives its low
  // 64 bits.
  if (is_wide_int(ty)) {
    uint64_t v;
    wide_eval(node, &v, 1);
    return (int64_t)v;
  }
  if ((node->kind == ND_EQ || node->kind == ND_NE || node->kind == ND_LT || node->kind == ND_LE) &&
      is_wide_int(node->lhs->ty))
    return wide_compare(node);
  if ((node->kind == ND_EQ || node->kind == ND_NE) && (is_complex(node->lhs->ty) || is_complex(node->rhs->ty)))
    return complex_equal(node->lhs, node->rhs) == (node->kind == ND_EQ);
  if ((node->kind == ND_EQ || node->kind == ND_NE || node->kind == ND_LT || node->kind == ND_LE) &&
      is_flonum(node->lhs->ty)) {
    long double a = eval_fp(node->lhs), b = eval_fp(node->rhs);
    switch (node->kind) {
    case ND_EQ: return a == b;
    case ND_NE: return a != b;
    case ND_LT: return a < b;
    default:    return a <= b;
    }
  }

  switch (node->kind) {
  case ND_NUM:
    if (is_flonum(ty))
      return (int64_t)nx(node)->fval;
    return truncate_int(node->val, ty);
  case ND_VAR: {
    ConstexprVal *c = find_constexpr(node->var);
    if (c && c->known)
      return c->is_flo ? (int64_t)c->fval : truncate_int(c->ival, ty);
    if (label && (ty->kind == TY_ARRAY || ty->kind == TY_FUNC) && !node->var->is_local &&
        !node->var->is_auto_literal) {
      *label = &node->var->name;
      return 0;
    }
    error_tok(node->tok, "initializer element is not a compile-time constant");
  }
  case ND_ADDR:
    if (!label)
      error_tok(node->tok, "initializer element is not a compile-time constant");
    return eval_addr(node->lhs, label);
  case ND_MEMBER:
  case ND_DEREF:
    if (part_index(node) >= 0) {
      int64_t v[2];
      eval_complex_int(node->lhs, v);
      return v[part_index(node)];
    }
    if (is_const_subobject(node))
      return subobject_int(node, const_subobject(node));
    if (label && (ty->kind == TY_ARRAY || ty->kind == TY_FUNC))   // decays to an address
      return eval_addr(node, label);
    error_tok(node->tok, "initializer element is not a compile-time constant");
  case ND_CAST:
    if (ty->kind == TY_BOOL && (is_wide_int(node->lhs->ty) || is_complex(node->lhs->ty)))
      return eval_truth(node->lhs);
    if (is_flonum(node->lhs->ty)) {
      long double v = eval_fp(node->lhs);
      if (ty->kind == TY_BOOL)
        return v != 0;
      if (ty->is_unsigned && v >= 9223372036854775808.0L)
        return truncate_int((int64_t)(uint64_t)v, ty);
      return truncate_int((int64_t)v, ty);
    }
    if (label && ty->size < 8) {
      char **l = NULL;
      int64_t v = eval_rel(node->lhs, &l);
      if (l && ty->kind != TY_BOOL)
        error_tok(node->tok, "an address does not fit in '%s' in a constant expression", type_str(ty));
      return l ? 1 : truncate_int(v, ty);
    }
    return truncate_int(eval_rel(node->lhs, label), ty);
  case ND_NEG:
    return truncate_int(-eval_rel(node->lhs, NULL), ty);
  case ND_BITNOT:
    return truncate_int(~eval_rel(node->lhs, NULL), ty);
  case ND_NOT:
    return !eval_truth(node->lhs);
  case ND_ADD: {
    char **l1 = NULL, **l2 = NULL;
    int64_t a = eval_rel(node->lhs, label ? &l1 : NULL);
    int64_t b = eval_rel(node->rhs, label ? &l2 : NULL);
    if (l1 && l2)
      error_tok(node->tok, "initializer element is not a compile-time constant");
    if (label)
      *label = l1 ? l1 : l2;
    return truncate_int((int64_t)((uint64_t)a + (uint64_t)b), ty);
  }
  case ND_SUB: {
    char **l1 = NULL;
    int64_t a = eval_rel(node->lhs, label ? &l1 : NULL);
    int64_t b = eval_rel(node->rhs, NULL);
    if (label)
      *label = l1;
    return truncate_int((int64_t)((uint64_t)a - (uint64_t)b), ty);
  }
  case ND_MUL:
    return truncate_int((int64_t)((uint64_t)eval_rel(node->lhs, NULL) * (uint64_t)eval_rel(node->rhs, NULL)), ty);
  case ND_DIV:
  case ND_MOD: {
    int64_t a = eval_rel(node->lhs, NULL);
    int64_t b = eval_rel(node->rhs, NULL);
    if (b == 0)
      error_tok(node->tok, "division by zero in constant expression");
    if (node->lhs->ty->is_unsigned) {
      uint64_t ua = (uint64_t)a, ub = (uint64_t)b;
      return truncate_int((int64_t)(node->kind == ND_DIV ? ua / ub : ua % ub), ty);
    }
    if (b == -1)
      return node->kind == ND_DIV ? truncate_int((int64_t)(0 - (uint64_t)a), ty) : 0;
    return truncate_int(node->kind == ND_DIV ? a / b : a % b, ty);
  }
  case ND_BITAND: return truncate_int(eval_rel(node->lhs, NULL) & eval_rel(node->rhs, NULL), ty);
  case ND_BITOR:  return truncate_int(eval_rel(node->lhs, NULL) | eval_rel(node->rhs, NULL), ty);
  case ND_BITXOR: return truncate_int(eval_rel(node->lhs, NULL) ^ eval_rel(node->rhs, NULL), ty);
  case ND_SHL: {
    int64_t a = eval_rel(node->lhs, NULL);
    int64_t b = eval_rel(node->rhs, NULL);
    return truncate_int((int64_t)((uint64_t)a << (b & 63)), ty);
  }
  case ND_SHR: {
    int64_t a = eval_rel(node->lhs, NULL);
    int64_t b = eval_rel(node->rhs, NULL) & 63;
    if (node->lhs->ty->is_unsigned)
      return truncate_int((int64_t)((uint64_t)a >> b), ty);
    return truncate_int(a >> b, ty);
  }
  case ND_EQ: return eval_rel(node->lhs, NULL) == eval_rel(node->rhs, NULL);
  case ND_NE: return eval_rel(node->lhs, NULL) != eval_rel(node->rhs, NULL);
  case ND_LT:
  case ND_LE: {
    int64_t a = eval_rel(node->lhs, NULL), b = eval_rel(node->rhs, NULL);
    bool u = node->lhs->ty->is_unsigned;
    if (node->kind == ND_LT)
      return u ? (uint64_t)a < (uint64_t)b : a < b;
    return u ? (uint64_t)a <= (uint64_t)b : a <= b;
  }
  case ND_LOGAND:
    return eval_truth(node->lhs) && eval_truth(node->rhs);
  case ND_LOGOR:
    return eval_truth(node->lhs) || eval_truth(node->rhs);
  case ND_COND:
    return eval_truth(nx(node)->cond) ? eval_rel(nx(node)->then, label) : eval_rel(nx(node)->els, label);
  case ND_COMMA:
    eval_rel(node->lhs, NULL);
    return eval_rel(node->rhs, label);
  case ND_LABEL_VAL:
    // &&label in a static initializer: the label's name is only known once
    // the function is finished (resolve_gotos fills node->unique_label).
    if (!label)
      error_tok(node->tok, "expression is not a compile-time constant");
    *label = &nxw(node)->unique_label;
    return 0;
  default:
    error_tok(node->tok, "expression is not a compile-time constant");
  }
}

int64_t eval(Node *node) {
  if (is_flonum(node->ty))
    return (int64_t)eval_fp(node);
  return eval_rel(node, NULL);
}

int64_t eval_int(Node *node) {
  return eval(node);
}

long double eval_float(Node *node) {
  return eval_fp(node);
}

bool is_constant(Node *node) {
  return is_const_node(node);
}

// The value of a constant object or subobject of a type for which is_wide_int()
// holds, in n limbs; false if the node is something else.
bool constant_limbs(Node *node, uint64_t *out, int n) {
  if (node->kind == ND_VAR) {
    ConstexprVal *c = find_constexpr(node->var);
    if (!c || !c->known || !c->wide)
      return false;
    memcpy(out, c->wide, n * 8);
    return true;
  }
  if ((node->kind != ND_MEMBER && node->kind != ND_DEREF) || !is_const_subobject(node))
    return false;
  char *p = const_subobject(node);
  int at = 0, width = node->ty->size * 8;
  if (node->kind == ND_MEMBER && node->member->is_bitfield) {
    at = node->member->bit_offset;
    width = node->member->bit_width;
  }
  int bit = 0;
  for (int i = 0; i < n * 64; i++) {
    if (i < width)
      bit = (p[(at + i) >> 3] >> ((at + i) & 7)) & 1;
    else if (node->ty->is_unsigned)
      bit = 0;
    out[i / 64] |= (uint64_t)bit << (i % 64);
  }
  return true;
}

// Parse an integer constant expression; its value is eval() of the result.
static Node *const_expr_node(Token **rest, Token *tok) {
  if (opt_cxx_version)
    return cxx_const_operand(rest, tok);
  Node *node = conditional(rest, tok);
  add_type(node);
  if (!is_const_node(node))
    error_tok(node->tok, "expression is not an integer constant expression");
  if (is_flonum(node->ty))
    error_tok(node->tok, "floating-point constant in an integer constant expression");
  if (!is_integer(node->ty))
    error_tok(node->tok, "'%s' value in an integer constant expression", type_str(node->ty));
  return node;
}

int64_t const_expr(Token **rest, Token *tok) {
  return eval(const_expr_node(rest, tok));
}

// 6.3.3.3: an integer constant expression with the value 0, such an expression
// cast to void *, or nullptr.
bool is_null_pointer_constant(Node *n) {
  if (n->ty->kind == TY_PTR) {
    if (n->ty->is_nullptr)
      return n->kind == ND_NUM;
    Type *b = n->ty->base;
    if (n->kind != ND_CAST || b->kind != TY_VOID || !same_quals(b, ty_void))
      return false;
    n = n->lhs;
    if (n->ty->kind == TY_PTR)
      return n->ty->is_nullptr && n->kind == ND_NUM;
  }
  if (!is_integer(n->ty) || !is_const_node(n))
    return false;
  return is_wide_int(n->ty) ? wide_is_zero(n) : eval(n) == 0;
}

//
// C23 constexpr objects (6.7.1, 6.7.2)
//

// The type of a constexpr object: const-qualified (for arrays, the elements).
Type *const_qualify(Type *ty) {
  if (ty->kind == TY_ARRAY) {
    Type *t = copy_type(ty);
    t->base = const_qualify(ty->base);
    return t;
  }
  return with_quals(ty, true, false, false);
}

// 2^n for 0 <= n <= 64, exact in long double (no libm: see fp_const users).
static long double pow2l(int n) {
  long double r = 1.0L;
  for (int i = 0; i < n; i++)
    r *= 2.0L;
  return r;
}

// A type no constexpr object may have, also of a member (6.7.2p6).
static bool not_constexpr_type(Type *ty) {
  while (ty->kind == TY_ARRAY)
    ty = ty->base;
  if (is_struct_or_union(ty))
    for (Member *m = ty->members; m; m = m->next)
      if (not_constexpr_type(m->ty))
        return true;
  return ty->is_volatile || ty->is_atomic || ty->is_restrict || is_vm_type(ty) || is_vector(ty);
}

// Validates a declarator with constexpr and returns the object's type
// (const-qualified). has_init: the declaration has an initializer.
static Type *check_constexpr_decl(Attr *va, Type *ty, Token *name, bool has_init) {
  if (!va->is_constexpr)
    return ty;
  if (va->is_typedef)
    error_tok(name, "constexpr cannot be used with a typedef");
  if (ty->kind == TY_FUNC)
    error_tok(name, "constexpr cannot be used with a function");
  if (va->is_extern)
    error_tok(name, "constexpr object cannot have extern storage class");
  if (va->is_tls)
    error_tok(name, "constexpr object cannot be _Thread_local");
  if (ty->kind == TY_VLA)
    error_tok(name, "constexpr object cannot have a variable length array type");
  if (not_constexpr_type(ty))
    error_tok(name, "constexpr object cannot be volatile, atomic or restrict-qualified, or variably modified");
  if (!has_init)
    error_tok(name, "constexpr object requires an initializer");
  return const_qualify(ty);
}

// Checks one scalar initializer element e (before its conversion to ty) of a
// constexpr object: it must be a constant expression, and its value must be
// exactly representable in ty. A pointer may only take a null pointer constant.
static void check_constexpr_init(Node *e, Type *ty, Token *tok) {
  if (!is_const_node(e))
    error_tok(tok, "initializer of a constexpr object is not a constant expression");
  if (is_complex(ty) || (is_complex(e->ty) && ty->kind != TY_BOOL)) {
    check_constexpr_init(complex_part(e, 0), is_complex(ty) ? ty->base : ty, tok);
    Node *im = complex_part(e, 1);
    if (is_complex(ty))
      check_constexpr_init(im, ty->base, tok);
    else if (eval_truth(im))
      error_tok(tok, "constexpr value is not exactly representable in the object's type");
    return;
  }
  if (ty->kind == TY_PTR) {
    if (!is_integer(e->ty) && e->ty->kind != TY_PTR)
      error_tok(tok, "constexpr pointer must be initialized with a null pointer constant");
    if (eval_rel(e, NULL) != 0)
      error_tok(tok, "constexpr pointer must be initialized with a null pointer constant");
    return;
  }
  if (is_wide_int(ty) || is_wide_int(e->ty) || is_bitint(ty)) {
    if (!wide_representable(e, ty))
      error_tok(tok, "constexpr value is not exactly representable in the object's type");
    return;
  }
  if (is_flonum(ty)) {
    long double v = is_flonum(e->ty) ? eval_fp(e)
                    : e->ty->is_unsigned ? (long double)(uint64_t)eval_rel(e, NULL)
                    : (long double)eval_rel(e, NULL);
    if (v != v)   // NaN: nothing to check
      return;
    long double r = round_fp(v, ty);
    if (r != v)
      error_tok(tok, "constexpr value is not exactly representable in the object's type");
    return;
  }
  if (!is_integer(ty))
    return;
  if (ty->kind == TY_BOOL) {
    bool ok;
    if (is_flonum(e->ty)) {
      long double v = eval_fp(e);
      ok = v == 0 || v == 1;
    } else {
      int64_t v = eval_rel(e, NULL);
      ok = e->ty->is_unsigned ? (uint64_t)v <= 1 : (v == 0 || v == 1);
    }
    if (!ok)
      error_tok(tok, "constexpr value is not exactly representable in the object's type");
    return;
  }
  int bits = ty->size * 8;
  bool ok;
  if (is_flonum(e->ty)) {
    long double v = eval_fp(e);
    long double lo = ty->is_unsigned ? 0.0L : -pow2l(bits - 1);
    long double hi = ty->is_unsigned ? pow2l(bits) - 1.0L : pow2l(bits - 1) - 1.0L;
    // Range first (NaN fails it), then integrality: the value must survive a
    // round trip through the 64-bit integer of its sign. No libm is used.
    ok = v >= lo && v <= hi;
    if (ok)
      ok = v < 0 ? (long double)(int64_t)v == v : (long double)(uint64_t)v == v;
  } else {
    int64_t v = eval_rel(e, NULL);
    if (e->ty->is_unsigned) {
      uint64_t u = (uint64_t)v;
      if (ty->is_unsigned)
        ok = bits >= 64 || u <= (1ULL << bits) - 1;
      else
        ok = u <= (uint64_t)(bits >= 64 ? INT64_MAX : (1LL << (bits - 1)) - 1);
    } else if (ty->is_unsigned) {
      ok = v >= 0 && (bits >= 64 || (uint64_t)v <= (1ULL << bits) - 1);
    } else {
      ok = bits >= 64 || (v >= -(1LL << (bits - 1)) && v <= (1LL << (bits - 1)) - 1);
    }
  }
  if (!ok)
    error_tok(tok, "constexpr value does not fit in the object's type");
}

// Records the value of a constexpr object once its initializer is complete.
// expr is the converted initializer (its type is the object's type).
static void constexpr_record(Obj *var, Node *expr) {
  ConstexprVal *c = find_constexpr(var);
  if (!c || !expr)
    return;
  if (is_flonum(expr->ty)) {
    c->is_flo = true;
    c->fval = eval_fp(expr);
    c->quad = eval_quad(expr);
  } else {
    c->ival = eval_rel(expr, NULL);   // a pointer is null
    if (is_wide_int(expr->ty)) {
      c->wide = xcalloc(expr->ty->size / 8, 8);
      wide_eval(expr, c->wide, expr->ty->size / 8);
    }
  }
  c->known = true;
}

//
// String literal concatenation
//

// The encoding prefix of a string literal token ("" if none).
static char *string_prefix(Token *tok) {
  if (tok->loc[0] == '"' || tok->loc[0] == 'R')
    return "";
  return tok->loc[1] == '8' ? "u8" : tok->loc[0] == 'u' ? "u" : tok->loc[0] == 'U' ? "U" : "L";
}

// Join adjacent string literal tokens into one token with a combined value.
// Literals without a prefix take the encoding of the prefixed ones, which must
// all have the same prefix.
Token *concat_strings(Token **rest, Token *tok) {
  if (tok->next->kind != TK_STR) {
    Token *out = arena_alloc(sizeof(Token));
    *out = *tok;
    out->next = NULL;
    out->len = 0;
    *rest = tok->next;
    return out;
  }
  Type *ty = tok->ty;
  char *prefix = "";
  for (Token *t = tok; t->kind == TK_STR; t = t->next) {
    char *p = string_prefix(t);
    if (!*p)
      continue;
    if (*prefix && strcmp(p, prefix))
      error_tok(t, "concatenation of string literals with different prefixes");
    prefix = p;
    ty = t->ty;
  }
  int width = ty->base->size;
  ByteBuf b = {0};
  Token *t = tok;
  for (; t->kind == TK_STR; t = t->next) {
    Token *s = t->ty->base->size == width ? t : tokenize_string_literal(t, ty->base);
    buf_write(&b, s->str, (size_t)(s->ty->array_len - 1) * width);
  }
  int n = b.len / width;
  buf_zero(&b, width);
  Token *out = arena_alloc(sizeof(Token));
  *out = *tok;
  out->next = NULL;
  out->str = (char *)b.data;
  out->len = 0;
  out->ty = array_of(ty->base, n + 1);
  *rest = t;
  return out;
}

//
// Initializers
//

static bool is_aggregate(Type *ty) {
  return ty->kind == TY_ARRAY || ty->kind == TY_VLA || is_struct_or_union(ty) || is_vector(ty);
}

// A constexpr object of this type has its value in ConstexprVal.data.
static bool is_kept_as_bytes(Type *ty) {
  return is_aggregate(ty) || is_complex(ty);
}

// The optional ", message" of _Static_assert; the message may be several
// adjacent string literals. Returns the token after it.
static Token *static_assert_message(Token *t, char **msg) {
  if (!equal(t, ","))
    return t;
  t = t->next;
  while (t->kind == TK_STR) {
    if (!*msg && t->ty->base->size == 1)
      *msg = t->str;
    t = t->next;
  }
  return t;
}

static bool is_char_array(Type *ty) {
  return ty->kind == TY_ARRAY && ty->base->kind == TY_CHAR;
}

// An array that a string literal token initializes: a char array, or an array
// of 16/32-bit integers (wchar_t, char16_t, char32_t, int, ...) for a literal
// with the matching element size (L"", u"", U"").
static bool is_string_target(Type *ty, Token *str) {
  if (is_char_array(ty))
    return true;
  if (ty->kind != TY_ARRAY || !is_integer(ty->base) || ty->base->kind == TY_BOOL ||
      ty->base->kind == TY_ENUM || ty->base->size <= 1 || ty->base->size > 4)
    return false;
  // Of adjacent literals ("a" L"b"), a prefixed one gives the element size.
  while (str->ty->base->size == 1 && str->next->kind == TK_STR)
    str = str->next;
  return str->ty->base->size == ty->base->size;
}

static bool is_designator_start(Token *tok) {
  return equal(tok, "[") || equal(tok, ".") ||
         (tok->kind == TK_IDENT && equal(tok->next, ":"));
}

static Initializer *new_initializer(Type *ty, Token *tok) {
  Initializer *init = xcalloc(1, sizeof(Initializer));
  init->ty = ty;
  init->tok = tok;
  if (ty->kind == TY_VLA)
    error_tok(tok, "variable-sized object may not be initialized");
  if (ty->kind == TY_ARRAY || is_vector(ty)) {
    init->nchildren = ty->array_len < 0 ? 0 : ty->array_len;
    // Long arrays get their entries when they are needed (init_child_slot).
    init->cap = init->nchildren <= 4096 ? init->nchildren : 0;
    init->children = xcalloc(init->cap ? init->cap : 1, sizeof(Initializer *));
  } else if (is_struct_or_union(ty)) {
    if (ty->array_len == INCOMPLETE_TAG)
      error_tok(tok, "initialization of an incomplete type");
    int n = 0;
    for (Member *m = ty->members; m; m = m->next)
      if (!(m->is_bitfield && !m->name))
        n++;
    init->mems = xcalloc(n ? n : 1, sizeof(Member *));
    int i = 0;
    for (Member *m = ty->members; m; m = m->next)
      if (!(m->is_bitfield && !m->name))
        init->mems[i++] = m;
    init->nchildren = n;
    init->children = xcalloc(n ? n : 1, sizeof(Initializer *));
  }
  return init;
}

static Initializer *child_init(Initializer *init, int idx) {
  if (init->ty->kind == TY_ARRAY || is_vector(init->ty)) {
    if (idx >= init->nchildren) {
      if (init->ty->array_len >= 0)
        error_tok(init->tok, "array index %d out of bounds", idx);
      init->nchildren = idx + 1;
    }
    if (idx >= init->cap) {
      int64_t n = MAX((int64_t)idx + 1, (int64_t)init->cap * 2);
      if (init->ty->array_len >= 0)
        n = MIN(n, init->nchildren);
      n = MIN(MAX(n, 8), INT32_MAX);
      Initializer **c = xcalloc(n, sizeof(Initializer *));
      if (init->cap)
        memcpy(c, init->children, init->cap * sizeof(Initializer *));
      init->children = c;
      init->cap = (int)n;
    }
    if (!init->children[idx])
      init->children[idx] = new_initializer(init->ty->base, init->tok);
    return init->children[idx];
  }
  if (!init->children[idx])
    init->children[idx] = new_initializer(init->mems[idx]->ty, init->tok);
  return init->children[idx];
}

// One level of a designator chain: child idx of init was designated.
typedef struct Designated Designated;
struct Designated {
  Designated *up;
  Initializer *init;
  int idx;
};

static Designated *push_designated(Designated *up, Initializer *init, int idx) {
  Designated *d = xcalloc(1, sizeof(Designated));
  d->up = up;
  d->init = init;
  d->idx = idx;
  return d;
}

// Whether ty has a member of this name, also inside anonymous members.
static bool has_member(Type *ty, Token *name) {
  for (Member *m = ty->members; m; m = m->next) {
    if (m->name && m->name->len == name->len && !strncmp(m->name->loc, name->loc, name->len))
      return true;
    if (!m->name && is_struct_or_union(m->ty) && has_member(m->ty, name))
      return true;
  }
  return false;
}

// Parse a designator chain at tok. For a range "[lo ... hi]" returns the
// array itself and sets *lo/*hi; otherwise returns the designated subobject.
// *path is the chain, innermost level first; anonymous members that a field
// designator goes through are levels of their own.
static Initializer *designation(Token **rest, Token *tok, Initializer *init, Designated **path,
                                int *lo_out, int *hi_out) {
  Initializer *cur = init;
  *path = NULL;
  *lo_out = -1;
  *hi_out = -1;
  while (is_designator_start(tok)) {
    if (equal(tok, "[")) {
      if (cur->ty->kind != TY_ARRAY && !is_vector(cur->ty))
        error_tok(tok, "array index in non-array initializer");
      Token *t = tok->next;
      int64_t lo = const_expr(&t, t);
      int64_t hi = lo;
      if (equal(t, "...")) {
        t = t->next;
        hi = const_expr(&t, t);
      }
      tok = skip(t, "]");
      if (lo < 0 || hi < lo)
        error_tok(t, "invalid array designator range");
      if (cur->ty->array_len >= 0 && hi >= cur->ty->array_len)
        error_tok(t, "array designator out of bounds");
      *path = push_designated(*path, cur, (int)hi);
      if (hi != lo) {
        *lo_out = (int)lo;
        *hi_out = (int)hi;
        *rest = tok;
        return cur;
      }
      cur = child_init(cur, (int)lo);
    } else {
      Token *name;
      if (equal(tok, ".")) {
        name = tok->next;
        tok = name->next;
      } else {
        name = tok;
        tok = tok->next->next;
      }
      if (!is_struct_or_union(cur->ty))
        error_tok(name, "field designator in non-struct initializer");
      for (bool found = false; !found;) {
        int i = 0;
        for (; i < cur->nchildren; i++) {
          Member *m = cur->mems[i];
          if (m->name && m->name->len == name->len && !strncmp(m->name->loc, name->loc, name->len)) {
            found = true;
            break;
          }
          if (!m->name && is_struct_or_union(m->ty) && has_member(m->ty, name))
            break;   // look for it in there
        }
        if (i == cur->nchildren)
          error_tok(name, "field designator does not name a member");
        // the member of a union that is designated last is the one that counts
        for (int k = 0; cur->ty->kind == TY_UNION && k < cur->nchildren; k++)
          if (k != i)
            cur->children[k] = NULL;
        *path = push_designated(*path, cur, i);
        cur = child_init(cur, i);
      }
    }
  }
  *rest = tok;
  return cur;
}

static void initializer(Token **rest, Token *tok, Initializer *init, bool elided);

// #embed data (a TK_EMBED token) for the elements of an integer array from idx
// on: they are kept as bytes. Returns the number of elements taken, or 0 when
// the array's type needs an expression for each element.
static int embed_init(Token *tok, Initializer *init, int idx, int limit) {
  Type *base = init->ty->base;
  if (init->ty->kind != TY_ARRAY || !is_integer(base) || base->kind == TY_BOOL ||
      base->kind == TY_ENUM || base->size > 8 || !(base->size == 1 || base->size == 2 ||
      base->size == 4 || base->size == 8) || idx >= limit)
    return 0;
  if (constexpr_init_var && base->size == 1 && !base->is_unsigned)
    return 0;    // each value has to be checked
  int64_t n = MIN(tok->val, (int64_t)limit - idx);
  split_embed(tok, n);
  InitData *d = xcalloc(1, sizeof(InitData));
  d->idx = idx;
  d->n = (int)n;
  d->bytes = tok->str;
  if (base->size > 1) {
    d->bytes = xcalloc(n, base->size);
    for (int64_t i = 0; i < n; i++)
      d->bytes[i * base->size] = tok->str[i];
  }
  // These elements replace earlier initializers of the same ones.
  for (int64_t i = idx; i < init->cap && i < idx + n; i++)
    init->children[i] = NULL;
  if (init->nchildren < idx + n)
    init->nchildren = (int)(idx + n);
  if (!init->data)
    init->data_tail = &init->data;
  *init->data_tail = d;
  init->data_tail = &d->next;
  return (int)n;
}

// The number of children that initializers without designators can reach.
static int init_limit(Initializer *init) {
  if (init->ty->kind == TY_ARRAY)
    return init->ty->array_len < 0 ? INT32_MAX : init->ty->array_len;
  return init->ty->kind == TY_UNION ? 1 : init->nchildren;
}

// The value of a vector whose elements have initializers of their own.
static void vector_init(Initializer *init) {
  Type *ty = init->ty, *base = ty->base;
  Node *n = new_node(ND_VLANES, init->tok), **end = &n->args;
  n->ty = unqualified(ty);
  for (int i = 0; i < ty->array_len; i++, end = &(*end)->next) {
    Initializer *c = i < init->cap ? init->children[i] : NULL;
    *end = c && c->expr ? dup_node(c->expr)
           : is_flonum(base) ? new_float_node(0, base, init->tok) : new_int_node(0, base, init->tok);
  }
  init->expr = n;
}

// Items of a braced list (braced) or of an elided sub-aggregate, from child
// idx on.
static void init_items(Token **rest, Token *tok, Initializer *init, bool braced, int idx) {
  int limit = init_limit(init);
  int embedded;

  for (;;) {
    if (braced && equal(tok, "}"))
      break;
    if (!braced && (idx >= limit || is_designator_start(tok) || equal(tok, "}")))
      break;

    if (is_designator_start(tok)) {
      if (!braced)
        break;
      int lo, hi;
      Designated *path;
      Initializer *cur = designation(&tok, tok, init, &path, &lo, &hi);
      if (equal(tok, "="))
        tok = tok->next;
      if (lo >= 0) {
        Token *start = tok;
        for (int i = lo; i <= hi; i++) {
          Token *t = start;
          initializer(&t, start, child_init(cur, i), true);
          tok = t;
        }
      } else {
        initializer(&tok, tok, cur, true);
      }
      // The items that follow go on after the designated subobject, first
      // within the aggregates the chain went into.
      for (; path->up; path = path->up) {
        if (path->idx + 1 < init_limit(path->init) && equal(tok, ",") &&
            !equal(tok->next, "}") && !is_designator_start(tok->next))
          init_items(&tok, tok->next, path->init, false, path->idx + 1);
      }
      idx = path->idx + 1;
    } else if (idx >= limit) {
      // excess element: check it parses, then discard
      diag_tok(tok, DG_C23, "excess-initializers", "excess elements in initializer");
      if (tok->kind == TK_EMBED)
        tok = tok->next;
      else if (equal(tok, "{"))
        tok = skip_parens(tok);
      else
        assign(&tok, tok);
    } else if (tok->kind == TK_EMBED && (embedded = embed_init(tok, init, idx, limit)) > 0) {
      tok = tok->next;
      idx += embedded;
    } else {
      initializer(&tok, tok, child_init(init, idx), true);
      idx++;
    }

    if (equal(tok, ",")) {
      if (braced) {
        tok = tok->next;
        continue;
      }
      Token *n = tok->next;
      if (idx >= limit || equal(n, "}") || is_designator_start(n))
        break;
      tok = n;
      continue;
    }
    break;
  }
  *rest = tok;
}

// A string literal (possibly several adjacent ones) initializing a char array.
static void string_init(Token **rest, Token *tok, Initializer *init) {
  Token *str = concat_strings(rest, tok);
  Type *sty = str->ty;
  int total = sty->array_len;
  Type *ty = init->ty;
  if (sty->base->size != ty->base->size)
    error_tok(tok, "array initialized from an incompatible string literal");
  if (ty->array_len < 0) {
    init->children = xcalloc(total ? total : 1, sizeof(Initializer *));
    init->nchildren = total;
    ty = array_of(ty->base, total);
    init->ty = ty;
  }
  int n = MIN(total, ty->array_len);
  int sz = sty->base->size;
  if (total - 1 > ty->array_len)
    diag_tok(tok, DG_C23, "excess-initializers", "string literal of %d elements for an array of %d",
             total - 1, ty->array_len);
  for (int i = 0; i < n; i++) {
    int64_t v;
    if (sz == 1)
      v = (uint8_t)str->str[i];
    else if (sz == 2)
      v = ((uint16_t *)str->str)[i];
    else
      v = ((uint32_t *)str->str)[i];
    Initializer *c = child_init(init, i);
    c->expr = new_cast(new_int_node(v, ty_int, tok), c->ty);
  }
}

// `auto`: the initializer was already parsed to find the type.
static Node *parsed_init;
static Token *parsed_init_start, *parsed_init_end;

static Node *init_expr(Token **rest, Token *tok) {
  if (parsed_init && tok == parsed_init_start) {
    Node *e = parsed_init;
    parsed_init = NULL;
    *rest = parsed_init_end;
    return e;
  }
  Node *e = assign(rest, tok);
  add_type(e);
  return e;
}

// Initializes a character array from a string literal, which GNU C also allows
// in parentheses. Returns false, with nothing done, if the initializer is not
// just that: in `char a[] = {"abc"[0]}` the literal is part of an expression.
static bool string_initializer(Token **rest, Token *tok, Initializer *init) {
  int depth = 0;
  Token *str = tok;
  for (; equal(str, "("); str = str->next)
    depth++;
  if (str->kind != TK_STR || !is_string_target(init->ty, str))
    return false;
  Token *t = str;
  while (t->kind == TK_STR)
    t = t->next;
  for (; depth > 0; depth--, t = t->next)
    if (!equal(t, ")"))
      return false;
  if (equal(t, "[") || equal(t, "+") || equal(t, "-") || equal(t, "?") || equal(t, "=="))
    return false;
  string_init(rest, str, init);
  *rest = t;
  return true;
}

static void initializer(Token **rest, Token *tok, Initializer *init, bool elided) {
  Type *ty = init->ty;

  if (string_initializer(rest, tok, init))
    return;
  if (equal(tok, "{")) {
    Token *t;
    if (string_initializer(&t, tok->next, init)) {
      *rest = equal(t, ",") ? skip(t->next, "}") : skip(t, "}");
      return;
    }
  }

  if (is_aggregate(ty)) {
    if (equal(tok, "{")) {
      Token *t = tok->next;
      init_items(&t, t, init, true, 0);
      *rest = skip(t, "}");
      if (is_vector(ty))
        vector_init(init);
      return;
    }
    if (is_struct_or_union(ty) || is_vector(ty)) {
      Token *t = tok;
      Node *e = init_expr(&t, tok);
      if (is_vector(ty) && (is_vector(e->ty) || !elided)) {
        check_conversion(e, ty, tok, "initialization");
        init->expr = new_cast(e, ty);
        *rest = t;
        return;
      }
      if (is_struct_or_union(e->ty) && is_compatible(e->ty, ty)) {
        if (constexpr_init_var && !const_subobject(e))
          error_tok(tok, "initializer of a constexpr object is not a constant expression");
        init->expr = e;
        *rest = t;
        return;
      }
    }
    if (!elided)
      error_tok(tok, "invalid initializer for aggregate type");
    init_items(rest, tok, init, false, 0);
    if (is_vector(ty))
      vector_init(init);
    return;
  }

  // scalar, possibly in braces
  if (equal(tok, "{")) {
    Token *t = tok->next;
    if (equal(t, "{"))
      diag_tok(t, DG_WARN, "excess-initializers", "braces around a scalar initializer");
    if (equal(t, "}")) {     // C23: the default value
      init->expr = new_cast(new_int_node(0, ty_int, tok), ty->kind == TY_BOOL ? ty : unqualified(ty));
      *rest = t->next;
      return;
    }
    initializer(&t, t, init, false);
    if (equal(t, ","))
      t = t->next;
    if (!equal(t, "}")) {
      diag_tok(t, DG_C23, "excess-initializers", "excess elements in scalar initializer");
      while (!equal(t, "}")) {
        assign(&t, t);
        if (equal(t, ","))
          t = t->next;
      }
    }
    *rest = skip(t, "}");
    return;
  }
  Node *e = init_expr(rest, tok);
  check_conversion(e, ty, tok, "initialization");
  if (constexpr_init_var)
    check_constexpr_init(e, ty, tok);
  init->expr = new_cast(e, ty);
}

// Final type of an initialized object: unknown-size arrays take the number
// of elements given, and a flexible array member grows the struct.
static Type *finalize_type(Initializer *init) {
  Type *ty = init->ty;
  if (ty->kind == TY_ARRAY) {
    if (ty->array_len < 0)
      ty = array_of(ty->base, init->nchildren);
    return ty;
  }
  if (is_struct_or_union(ty) && ty->is_flexible && init->nchildren > 0) {
    int last = init->nchildren - 1;
    Initializer *c = init->children[last];
    Member *m = init->mems[last];
    if (c && m->ty->kind == TY_ARRAY && m->ty->array_len < 0) {
      Type *nt = copy_type(ty);
      int64_t total = m->offset + (int64_t)m->ty->base->size * c->nchildren;
      if (c->nchildren == 0)
        total = m->offset;
      nt->size = (int)align_to(total, ty->align);
      return nt;
    }
  }
  return ty;
}

//
// Global initializer data
//

char *gbuf;
Relocation *grel_head;
Relocation **grel_tail;

// Store v (of `bits` bits) at bit position `pos` of gbuf.
void put_bits(char *buf, int64_t pos, int64_t width, uint64_t val) {
  for (int64_t i = 0; i < width; i++) {
    int64_t p = pos + i;
    uint8_t mask = (uint8_t)(1u << (p & 7));
    if ((val >> i) & 1)
      buf[p >> 3] |= mask;
    else
      buf[p >> 3] &= (uint8_t)~mask;
  }
}


// ---- Exact floating constants on binary128 targets ------------------------
// eval_fp computes in the host's long double. On an x86_64 host that is x87
// (64-bit significand), so a static 1.0L/3.0L was rounded to 64 bits before it
// was emitted as a 113-bit value, and differs from gcc. Where the target's long
// double is binary128 (aarch64, and every Android target) static initializers
// are folded here in binary128 with the soft-float core of softfp128.h,
// rounding float and double intermediates to their own precision as C requires
// (113 bits is enough for that to match direct rounding for + - * /), and
// floating literals are converted from their text exactly (literal_round).
// x86_64 Linux, whose long double is x87, keeps eval_fp on a host that has the
// same format: there the host arithmetic is the target's. Other hosts (ARM
// ones, or built with MSVC's 64-bit long double) compute it here as well, with
// long double results rounded to 64 bits.
// Still host precision: the comparisons in eval_rel.

#ifndef HOST_LDBL_IS_X87   // 0 on an x86_64 host tests the other hosts' path
#define HOST_LDBL_IS_X87 (LDBL_MANT_DIG == 64)
#endif

static bool exact_fp_consts(void) {
  return target.long_double_is_quad || (!HOST_LDBL_IS_X87 && !target.long_double_is_double);
}

// ---- Exact floating literals ----------------------------------------------
// The tokenizer converts literals with host strtold, which on an x86_64 host
// keeps 64 significand bits. For binary128 targets the literal's text is
// converted again here, exactly: value = N / D with big integers N and D, then
// the 128 leading quotient bits (plus a sticky bit) are rounded by round_pack.

typedef struct {
  uint32_t *d; // little-endian 32-bit limbs
  int n;       // limbs in use (no leading zero limbs)
  int cap;
} Big;

static void big_reserve(Big *b, int n) {
  if (n <= b->cap)
    return;
  int cap = b->cap ? b->cap : 4;
  while (cap < n)
    cap *= 2;
  uint32_t *d = calloc(cap, 4);
  if (b->n)
    memcpy(d, b->d, b->n * 4);
  b->d = d;
  b->cap = cap;
}

static void big_trim(Big *b) {
  while (b->n && b->d[b->n - 1] == 0)
    b->n--;
}

static void big_set(Big *b, uint32_t v) {
  big_reserve(b, 1);
  b->d[0] = v;
  b->n = v ? 1 : 0;
}

// b = b * m + a
static void big_muladd(Big *b, uint32_t m, uint32_t a) {
  uint64_t carry = a;
  for (int i = 0; i < b->n; i++) {
    uint64_t t = (uint64_t)b->d[i] * m + carry;
    b->d[i] = (uint32_t)t;
    carry = t >> 32;
  }
  if (carry) {
    big_reserve(b, b->n + 1);
    b->d[b->n++] = (uint32_t)carry;
  }
}

static void big_shl(Big *b, int64_t k) {
  if (b->n == 0 || k == 0)
    return;
  int w = (int)(k / 32), r = (int)(k % 32);
  big_reserve(b, b->n + w + 1);
  b->d[b->n + w] = 0;
  for (int i = b->n - 1; i >= 0; i--) {
    uint32_t v = b->d[i];
    b->d[i + w + 1] |= r ? v >> (32 - r) : 0;
    b->d[i + w] = v << r;
  }
  for (int i = 0; i < w; i++)
    b->d[i] = 0;
  b->n += w + 1;
  big_trim(b);
}

static int64_t big_bitlen(Big *b) {
  if (b->n == 0)
    return 0;
  uint32_t top = b->d[b->n - 1];
  int bits = 0;
  while (top) {
    bits++;
    top >>= 1;
  }
  return (int64_t)(b->n - 1) * 32 + bits;
}

static int big_cmp(Big *a, Big *b) {
  if (a->n != b->n)
    return a->n < b->n ? -1 : 1;
  for (int i = a->n - 1; i >= 0; i--)
    if (a->d[i] != b->d[i])
      return a->d[i] < b->d[i] ? -1 : 1;
  return 0;
}

// a -= b, with a >= b.
static void big_sub(Big *a, Big *b) {
  int64_t borrow = 0;
  for (int i = 0; i < a->n; i++) {
    int64_t t = (int64_t)a->d[i] - (i < b->n ? b->d[i] : 0) - borrow;
    borrow = t < 0;
    a->d[i] = (uint32_t)(t + (borrow ? (int64_t)1 << 32 : 0));
  }
  big_trim(a);
}

static void big_pow(Big *b, uint32_t base, int64_t k) {
  for (int64_t i = 0; i < k; i++)
    big_muladd(b, base, 0);
}

static int hexval(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  return (c | 0x20) - 'a' + 10;
}

// Magnitude encoding of the floating literal at s[0..len) (suffix allowed) in
// a format with `prec` significand bits and exponents emin..emax, correctly
// rounded to nearest even.
static u128 literal_round(char *s, int len, int prec, int emin, int emax) {
  char *end = s + len;
  bool hex = len > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
  if (hex)
    s += 2;
  Big N = {0}, D = {0};
  big_set(&N, 0);
  big_set(&D, 1);
  int64_t frac = 0; // digits after the point
  bool seen_point = false;
  for (; s < end; s++) {
    if (*s == '.') {
      seen_point = true;
      continue;
    }
    if (*s == '\'')
      continue;   // digit separator
    if (hex ? !isxdigit((unsigned char)*s) : !isdigit((unsigned char)*s))
      break;
    big_muladd(&N, hex ? 16 : 10, hex ? hexval(*s) : *s - '0');
    if (seen_point)
      frac++;
  }
  int64_t exp = 0;
  if (s < end && (hex ? (*s == 'p' || *s == 'P') : (*s == 'e' || *s == 'E'))) {
    s++;
    bool neg = false;
    if (*s == '+' || *s == '-')
      neg = *s++ == '-';
    for (; s < end && (isdigit((unsigned char)*s) || *s == '\''); s++)
      if (*s != '\'' && exp < 1000000)
        exp = exp * 10 + (*s - '0');
    if (neg)
      exp = -exp;
  }
  if (N.n == 0)
    return mk(0, 0);

  // Exponents far outside the format round to infinity or zero.
  int64_t scale = hex ? exp - 4 * frac : exp - frac; // power of 2 or of 10
  int64_t mag = hex ? scale + big_bitlen(&N) : (scale + big_bitlen(&N) * 30103 / 100000);
  if (hex ? mag > emax + 2 : mag > emax / 3 + 2)
    return mag_inf(prec, emax);
  if (hex ? mag < emin - prec - 2 : mag < (emin - prec) / 3 - 2)
    return mk(0, 0);

  if (hex) {
    if (scale >= 0)
      big_shl(&N, scale);
    else
      big_shl(&D, -scale);
  } else {
    if (scale >= 0)
      big_pow(&N, 10, scale);
    else
      big_pow(&D, 10, -scale);
  }

  // Scale so that 1 <= N/D < 2, then take 128 quotient bits.
  int64_t e = big_bitlen(&N) - big_bitlen(&D);
  if (e >= 0)
    big_shl(&D, e);
  else
    big_shl(&N, -e);
  if (big_cmp(&N, &D) < 0) {
    e--;
    big_shl(&N, 1);
  }
  u128 S = mk(0, 0);
  for (int i = 127; i >= 0; i--) {
    if (big_cmp(&N, &D) >= 0) {
      big_sub(&N, &D);
      if (i >= 64)
        S.hi |= 1ULL << (i - 64);
      else
        S.lo |= 1ULL << i;
    }
    big_shl(&N, 1);
  }
  if (N.n)
    S.lo |= 1; // sticky
  return round_pack(e, S, prec, emin, emax);
}

// True if node is a floating literal straight from the source (not a folded
// value), so its text can be converted again.
static u128 quad_from_ieee(uint64_t bits, int fbits, int ebits);

static Token *literal_token(Node *node) {
  Token *t = node->tok;
  if (node->kind != ND_NUM || !t || t->kind != TK_NUM || !t->ty)
    return NULL;
  Type *ty = is_complex(t->ty) ? t->ty->base : t->ty;   // of an imaginary constant
  if (!is_flonum(ty) || ty->kind != node->ty->kind || token_fval(t) != nx(node)->fval)
    return NULL;
  return t;
}

// binary128 bits -> x87 bits (rounded to nearest even) and back (exact). Both
// have the same exponent range; x87 stores the leading significand bit.
static u128 x87_from_quad(u128 q) {
  uint64_t se = q.hi >> 48, frac = q.hi & 0xffffffffffffULL;
  if ((se & 0x7fff) == 0x7fff)
    return mk(se, 1ULL << 63 | frac << 15 | q.lo >> 49);
  uint64_t m = ((se & 0x7fff) != 0 ? 1ULL << 63 : 0) | frac << 15 | q.lo >> 49;
  uint64_t rest = q.lo & ((1ULL << 49) - 1), half = 1ULL << 48;
  if (rest > half || (rest == half && (m & 1))) {
    if (++m == 0) {
      m = 1ULL << 63;
      se++;
    }
  }
  if ((se & 0x7fff) == 0 && m >> 63)
    se++;   // the largest subnormal rounded up to the smallest normal number
  return mk(se, m);
}

static u128 quad_from_x87(u128 x) {
  uint64_t f = x.lo << 1;   // without the leading bit
  return mk((x.hi & 0xffff) << 48 | f >> 16, f << 48);
}

// A long double in the target's format (see load_u128) -> binary128.
static u128 quad_from_target(u128 v) {
  return target.long_double_is_quad ? v : quad_from_x87(v);
}

static bool is_binary64(Type *ty) {
  return ty->kind == TY_DOUBLE || (ty->kind == TY_LDOUBLE && target.long_double_is_double);
}

// Binary128 value of a floating literal node of type ty, exactly rounded to
// ty's own precision.
static u128 quad_of_literal(Token *t, Type *ty) {
  if (ty->kind == TY_HALF) {
    u128 m = literal_round(t->loc, t->len, 11, -14, 15);
    return quad_from_ieee(m.lo, 10, 5);
  }
  if (ty->kind == TY_FLOAT) {
    u128 m = literal_round(t->loc, t->len, 24, -126, 127);
    return quad_from_ieee(m.lo, 23, 8);
  }
  if (is_binary64(ty)) {
    u128 m = literal_round(t->loc, t->len, 53, -1022, 1023);
    return quad_from_ieee(m.lo, 52, 11);
  }
  if (!target.long_double_is_quad) {
    u128 m = literal_round(t->loc, t->len, 64, BIN128_EMIN, BIN128_EMAX);
    uint64_t be = m.hi << 1 | m.lo >> 63;
    return quad_from_x87(mk(be, (be ? 1ULL << 63 : 0) | m.lo << 1 >> 1));
  }
  return literal_round(t->loc, t->len, BIN128_PREC, BIN128_EMIN, BIN128_EMAX);
}

void literal_bytes(char *text, int len, int size, uint8_t out[16]) {
  static const struct { int size, prec, emax; } formats[] = {{2, 11, 15}, {4, 24, 127}, {8, 53, 1023}, {10, 64, BIN128_EMAX}, {16, BIN128_PREC, BIN128_EMAX}};
  int i = 0;
  while (formats[i].size != size)
    i++;
  u128 m = literal_round(text, len, formats[i].prec, 1 - formats[i].emax, formats[i].emax);
  if (size == 10) {   // the leading bit is stored
    uint64_t be = m.hi << 1 | m.lo >> 63;
    m = mk(be, (be ? 1ULL << 63 : 0) | m.lo << 1 >> 1);
  }
  for (int k = 0; k < size; k++)
    out[k] = (uint8_t)((k < 8 ? m.lo : m.hi) >> (8 * (k % 8)));
}

// For code generators: the exact bits of a long double literal in the target's
// format, where the host's long double may not hold them. Returns false (use node->fval) otherwise.
bool ldouble_literal_bits(Node *node, uint64_t *lo, uint64_t *hi) {
  if (!exact_fp_consts() || node->ty->kind != TY_LDOUBLE)
    return false;
  if (nx(node)->wide) {                    // from quad_node
    *lo = nx(node)->wide[0];
    *hi = nx(node)->wide[1];
    return true;
  }
  Token *t = literal_token(node);
  if (!t)
    return false;
  u128 q = quad_of_literal(t, node->ty);
  if (!target.long_double_is_quad)
    q = x87_from_quad(q);
  *lo = q.lo;
  *hi = q.hi;
  return true;
}

// Binary128 bits of a host long double (exact: x87 and double widen exactly).
static u128 quad_of_host(long double v) {
  if (target.long_double_is_double)   // no wider type exists there
    return quad_from_ieee(double_const_bits(v), 52, 11);
  uint8_t b[16];
  ldouble_target_bytes(v, b);
  u128 q = {0, 0};
  for (int i = 7; i >= 0; i--) {
    q.lo = (q.lo << 8) | b[i];
    q.hi = (q.hi << 8) | b[8 + i];
  }
  return quad_from_target(q);
}

// Binary128 value of an integer (exact for 64-bit values, which fit 113 bits).
static u128 quad_of_int(int64_t v, bool is_unsigned) {
  bool neg = !is_unsigned && v < 0;
  uint64_t m = neg ? 0 - (uint64_t)v : (uint64_t)v;
  u128 zero = {0, 0};
  if (m == 0)
    return zero;
  return with_sign(pack_from_m(m, 0, BIN128_PREC, BIN128_EMIN, BIN128_EMAX), neg);
}

// Bits of q in an IEEE format with fbits fraction and ebits exponent bits
// (double: 52/11, float: 23/8), rounded to nearest even.
static uint64_t quad_to_ieee(u128 q, int fbits, int ebits) {
  int emax = (1 << (ebits - 1)) - 1;
  uint64_t maxe = (1ULL << ebits) - 1, mag;
  switch (classify(q)) {
  case CL_ZERO:
    mag = 0;
    break;
  case CL_INF:
    mag = maxe << fbits;
    break;
  case CL_NAN:
    mag = (maxe << fbits) | (1ULL << (fbits - 1));
    break;
  default: {
    fp_t x = unpack_fin(q);
    mag = round_pack(x.e, x.S, fbits + 1, 1 - emax, emax).lo;
    break;
  }
  }
  return ((q.hi >> 63) << (fbits + ebits)) | mag;
}

// The binary128 value of IEEE bits (exact widening).
static u128 quad_from_ieee(uint64_t bits, int fbits, int ebits) {
  int emax = (1 << (ebits - 1)) - 1;
  uint64_t maxe = (1ULL << ebits) - 1;
  uint64_t sign = bits >> (fbits + ebits), E = (bits >> fbits) & maxe;
  uint64_t frac = bits & ((1ULL << fbits) - 1), be;
  u128 f;
  if (E == maxe) {
    be = 0x7fff;
    f = shl128(mk(0, frac), 112 - fbits);
  } else if (E == 0) {
    if (frac == 0)
      return mk(sign << 63, 0);
    int p = 63 - clz64(frac);                 // leading bit of the subnormal
    be = (uint64_t)((int64_t)p + 1 - emax - fbits + 16383);
    f = shl128(mk(0, frac & ~(1ULL << p)), 112 - p);
  } else {
    be = (uint64_t)((int64_t)E - emax + 16383);
    f = shl128(mk(0, frac), 112 - fbits);
  }
  return mk((sign << 63) | (be << 48) | (f.hi & M48), f.lo);
}

// Rounds a binary128 value to the precision of ty.
static u128 quad_fit(u128 q, Type *ty) {
  if (ty->kind == TY_HALF)
    return quad_from_ieee(quad_to_ieee(q, 10, 5), 10, 5);
  if (ty->kind == TY_FLOAT)
    return quad_from_ieee(quad_to_ieee(q, 23, 8), 23, 8);
  if (is_binary64(ty))
    return quad_from_ieee(quad_to_ieee(q, 52, 11), 52, 11);
  return target.long_double_is_quad ? q : quad_from_x87(x87_from_quad(q));
}

// Binary128 value of a wide integer constant, rounded once to ty's precision.
static u128 quad_of_wide(Node *node, Type *ty) {
  uint64_t m[2];
  int exp, prec = ty->kind == TY_HALF ? 11 : ty->kind == TY_FLOAT ? 24 : is_binary64(ty) ? 53 : 113;
  int neg = wide_round(node, prec, m, &exp);
  if (!(m[0] | m[1]))
    return mk(0, 0);
  int top = m[1] ? 127 - clz64(m[1]) : 63 - clz64(m[0]);   // the leading bit
  exp += top;
  int s = 112 - top;
  if (s < 0) {           // rounded up to 2^113
    m[1] = m[0] = 0;
  } else if (s >= 64) {
    m[1] = m[0] << (s - 64);
    m[0] = 0;
  } else if (s) {
    m[1] = m[1] << s | m[0] >> (64 - s);
    m[0] <<= s;
  }
  uint64_t sign = neg ? SIGN64 : 0;
  int max = ty->kind == TY_HALF ? 15 : ty->kind == TY_FLOAT ? 127 : is_binary64(ty) ? 1023 : 16383;
  if (exp > max)
    return mk(sign | (uint64_t)0x7fff << 48, 0);
  return mk(sign | (uint64_t)(exp + 16383) << 48 | (m[1] & M48), m[0]);
}

// Value of a floating constant expression in binary128; mirrors eval_fp.
static u128 eval_quad(Node *node) {
  Type *ty = node->ty;
  switch (node->kind) {
  case ND_NUM:
    if (is_flonum(ty)) {
      if (nx(node)->wide && ty->kind == TY_LDOUBLE)
        return mk(nx(node)->wide[1], nx(node)->wide[0]);
      Token *t = literal_token(node);
      if (t)
        return quad_of_literal(t, ty);
      return quad_fit(quad_of_host(nx(node)->fval), ty);
    }
    return quad_of_int(node->val, ty->is_unsigned);
  case ND_CAST: {
    Type *src = node->lhs->ty;
    if (is_wide_int(src))
      return quad_fit(quad_of_wide(node->lhs, ty), ty);
    u128 x = is_flonum(src) ? eval_quad(node->lhs)
                            : quad_of_int(eval_rel(node->lhs, NULL), src->is_unsigned);
    return quad_fit(x, ty);
  }
  case ND_NEG: {
    u128 x = eval_quad(node->lhs);
    x.hi ^= SIGN64;
    return x;
  }
  case ND_ADD:
  case ND_SUB:
  case ND_MUL:
  case ND_DIV: {
    u128 a = eval_quad(node->lhs), b = eval_quad(node->rhs), r;
    if (node->kind == ND_ADD)
      r = tf_addsub(a, b, 0);
    else if (node->kind == ND_SUB)
      r = tf_addsub(a, b, 1);
    else if (node->kind == ND_MUL)
      r = tf_mul(a, b);
    else
      r = tf_div(a, b);
    return quad_fit(r, ty);
  }
  case ND_COND:
    return eval_truth(nx(node)->cond) ? eval_quad(nx(node)->then) : eval_quad(nx(node)->els);
  case ND_COMMA:
    eval_rel(node->lhs, NULL);
    return eval_quad(node->rhs);
  case ND_VAR:
    if (is_flonum(ty) && node->var->constval && node->var->constval->known)
      return node->var->constval->quad;
    return quad_fit(quad_of_host(eval_fp(node)), ty);
  case ND_MEMBER:
  case ND_DEREF:
    if (is_flonum(ty) && part_index(node) >= 0) {
      u128 q[2];
      eval_complex(node->lhs, q);
      return q[part_index(node)];
    }
    if (ty->kind == TY_LDOUBLE && ty->size == 16 && is_const_subobject(node))
      return quad_from_target(load_u128(const_subobject(node)));
    return quad_fit(quad_of_host(eval_fp(node)), ty);
  default:
    // Other forms (named constants, ...) take the host value.
    return quad_fit(quad_of_host(eval_fp(node)), ty);
  }
}

// Little-endian store of the low n bytes of v.
static void put_le(char *dst, uint64_t v, int n) {
  for (int i = 0; i < n; i++)
    dst[i] = (char)(v >> (8 * i));
}

// Stores q in the target's format of the floating type ty, rounded to it.
static void put_quad(char *dst, u128 q, Type *ty) {
  if (ty->kind == TY_HALF) {
    put_le(dst, quad_to_ieee(q, 10, 5), 2);
  } else if (ty->kind == TY_FLOAT) {
    put_le(dst, quad_to_ieee(q, 23, 8), 4);
  } else if (is_binary64(ty)) {
    put_le(dst, quad_to_ieee(q, 52, 11), 8);
  } else {
    if (!target.long_double_is_quad)
      q = x87_from_quad(q);
    put_le(dst, q.lo, 8);
    put_le(dst + 8, q.hi, 8);
  }
}

static long double fp_of_quad(u128 q, Type *ty) {
  char b[16];
  put_quad(b, q, ty);
  return fp_at(ty, b);
}

// ---- Complex constants ------------------------------------------------------
// Both parts are computed at once in binary128, on every target: the products
// and sums of a multiplication or division of float and double numbers are
// (nearly) exact there, so that the parts come out rounded once, as GCC has
// them. The rules for infinities and NaNs are those of runtime/complex.c.

// For cxx_const.c, which keeps the long double numbers of targets where they
// are binary128 as their bits.
static u128 from_bits(unsigned __int128 x) { return mk((uint64_t)(x >> 64), (uint64_t)x); }
static unsigned __int128 to_bits(u128 q) { return (unsigned __int128)q.hi << 64 | q.lo; }

unsigned __int128 quad_of_number(Node *num) { return to_bits(eval_quad(num)); }
unsigned __int128 quad_of_fp(long double v) { return to_bits(quad_of_host(v)); }
long double fp_of_quad_bits(unsigned __int128 x, Type *ty) { return fp_of_quad(from_bits(x), ty); }

Node *quad_node(unsigned __int128 x, Type *ty, Token *tok) {
  Node *n = new_float_node(fp_of_quad_bits(x, ty), ty, tok);
  nxw(n)->wide = arena_alloc(16);
  nx(n)->wide[0] = (uint64_t)x;
  nx(n)->wide[1] = (uint64_t)(x >> 64);
  return n;
}

// The result of an arithmetic operation, or the truth of a comparison.
unsigned __int128 quad_binary(NodeKind kind, unsigned __int128 x, unsigned __int128 y) {
  u128 a = from_bits(x), b = from_bits(y);
  bool nan = classify(a) == CL_NAN || classify(b) == CL_NAN;
  switch (kind) {
  case ND_ADD: return to_bits(tf_addsub(a, b, 0));
  case ND_SUB: return to_bits(tf_addsub(a, b, 1));
  case ND_MUL: return to_bits(tf_mul(a, b));
  case ND_DIV: return to_bits(tf_div(a, b));
  case ND_EQ: return !nan && !tf_cmp_ordered(a, b);
  case ND_NE: return nan || tf_cmp_ordered(a, b);
  case ND_LT: return !nan && tf_cmp_ordered(a, b) < 0;
  case ND_LE: return !nan && tf_cmp_ordered(a, b) <= 0;
  default: unreachable();
  }
}

static bool q_inf(u128 x) { return classify(x) == CL_INF; }
static bool q_nan(u128 x) { return classify(x) == CL_NAN; }
static bool q_zero(u128 x) { return classify(x) == CL_ZERO; }
static bool q_finite(u128 x) { return !q_inf(x) && !q_nan(x); }

// One or zero (infinity: one if x is infinite, else zero) with the sign of x.
static u128 q_box(u128 x, bool one) {
  return mk((x.hi & SIGN64) | (one ? (uint64_t)0x3fff << 48 : 0), 0);
}

static u128 q_infinity(u128 x) {   // x times infinity
  return q_zero(x) || q_nan(x) ? default_nan() : mk((x.hi & SIGN64) | (uint64_t)0x7fff << 48, 0);
}

// x * 2^n, rounded once.
static u128 q_scale(u128 x, int n) {
  if (!q_finite(x) || q_zero(x))
    return x;
  fp_t f = unpack_fin(x);
  return with_sign(round_pack(f.e + n, f.S, BIN128_PREC, BIN128_EMIN, BIN128_EMAX), x.hi >> 63);
}

static int q_exponent(u128 x) {
  return q_finite(x) && !q_zero(x) ? (int)unpack_fin(x).e : -20000;
}

// a*c + b*d, or with minus a*c - b*d
static u128 q_dot(u128 a, u128 c, u128 b, u128 d, bool minus) {
  return tf_addsub(tf_mul(a, c), tf_mul(b, d), minus);
}

static void q_complex_mul(u128 a, u128 b, u128 c, u128 d, u128 out[2]) {
  out[0] = q_dot(a, c, b, d, true);
  out[1] = q_dot(a, d, b, c, false);
  if (!q_nan(out[0]) || !q_nan(out[1]))
    return;
  // Annex G: an infinite factor, or an overflow, gives an infinity.
  bool ab = q_inf(a) || q_inf(b), cd = q_inf(c) || q_inf(d);
  bool over = q_inf(tf_mul(a, c)) || q_inf(tf_mul(b, d)) || q_inf(tf_mul(a, d)) || q_inf(tf_mul(b, c));
  if (!ab && !cd && !over)
    return;
  if (ab) {
    a = q_box(a, q_inf(a));
    b = q_box(b, q_inf(b));
  }
  if (cd) {
    c = q_box(c, q_inf(c));
    d = q_box(d, q_inf(d));
  }
  if (q_nan(a)) a = q_box(a, false);
  if (q_nan(b)) b = q_box(b, false);
  if (q_nan(c)) c = q_box(c, false);
  if (q_nan(d)) d = q_box(d, false);
  out[0] = q_infinity(q_dot(a, c, b, d, true));
  out[1] = q_infinity(q_dot(a, d, b, c, false));
}

static void q_complex_div(u128 a, u128 b, u128 c, u128 d, u128 out[2]) {
  // The exponents are taken out, so that nothing overflows or vanishes.
  int s = MAX(q_exponent(c), q_exponent(d)), t = MAX(q_exponent(a), q_exponent(b));
  u128 cs = q_scale(c, -s), ds = q_scale(d, -s), as = q_scale(a, -t), bs = q_scale(b, -t);
  u128 den = q_dot(cs, cs, ds, ds, false);
  out[0] = q_scale(tf_div(q_dot(as, cs, bs, ds, false), den), t - s);
  out[1] = q_scale(tf_div(q_dot(bs, cs, as, ds, true), den), t - s);
  if (!q_nan(out[0]) || !q_nan(out[1]))
    return;
  if (q_zero(c) && q_zero(d) && (!q_nan(a) || !q_nan(b))) {
    u128 inf = mk((c.hi & SIGN64) | (uint64_t)0x7fff << 48, 0);
    out[0] = tf_mul(inf, a);
    out[1] = tf_mul(inf, b);
  } else if ((q_inf(a) || q_inf(b)) && q_finite(c) && q_finite(d)) {
    a = q_box(a, q_inf(a));
    b = q_box(b, q_inf(b));
    out[0] = q_infinity(q_dot(a, cs, b, ds, false));
    out[1] = q_infinity(q_dot(b, cs, a, ds, true));
  } else if ((q_inf(c) || q_inf(d)) && q_finite(a) && q_finite(b)) {
    c = q_box(c, q_inf(c));
    d = q_box(d, q_inf(d));
    out[0] = tf_mul(mk(0, 0), q_dot(as, c, bs, d, false));
    out[1] = tf_mul(mk(0, 0), q_dot(bs, c, as, d, true));
  }
}

// The value of a constant expression of complex floating or of real type; the
// imaginary part of a real number is 0.
static void eval_complex(Node *node, u128 out[2]) {
  Type *ty = node->ty;
  if (!is_complex(ty)) {
    out[0] = eval_quad(new_cast(node, is_flonum(ty) ? ty : ty_ldouble));
    out[1] = mk(0, 0);
    return;
  }
  Type *base = ty->base;
  if (is_integer(base)) {
    int64_t v[2];
    eval_complex_int(node, v);
    out[0] = quad_of_int(v[0], base->is_unsigned);
    out[1] = quad_of_int(v[1], base->is_unsigned);
    return;
  }
  char *p = const_subobject(node);
  if (p) {
    for (int k = 0; k < 2; k++, p += base->size)
      out[k] = base->size == 16 ? quad_from_target(load_u128(p)) : quad_of_host(fp_at(base, p));
    return;
  }
  u128 l[2], r[2];
  switch (node->kind) {
  case ND_COMPLEX:
    out[0] = eval_quad(node->lhs);
    out[1] = eval_quad(node->rhs);
    return;
  case ND_COMMA:
    eval_complex(node->rhs, out);
    return;
  case ND_COND:
    eval_complex(eval_truth(nx(node)->cond) ? nx(node)->then : nx(node)->els, out);
    return;
  case ND_CAST:
  case ND_NEG:
  case ND_BITNOT:
    eval_complex(node->lhs, out);
    if (node->kind == ND_NEG)
      out[0].hi ^= SIGN64;
    if (node->kind != ND_CAST)
      out[1].hi ^= SIGN64;
    break;
  case ND_ADD:
  case ND_SUB: {
    eval_complex(node->lhs, l);
    eval_complex(node->rhs, r);
    bool minus = node->kind == ND_SUB;
    out[0] = tf_addsub(l[0], r[0], minus);
    if (!is_complex(node->rhs->ty)) {
      out[1] = l[1];
    } else if (!is_complex(node->lhs->ty)) {
      out[1] = r[1];
      if (minus)
        out[1].hi ^= SIGN64;
    } else {
      out[1] = tf_addsub(l[1], r[1], minus);
    }
    break;
  }
  case ND_MUL:
  case ND_DIV: {
    eval_complex(node->lhs, l);
    eval_complex(node->rhs, r);
    bool mul = node->kind == ND_MUL;
    if (!is_complex(node->rhs->ty)) {
      for (int k = 0; k < 2; k++)
        out[k] = mul ? tf_mul(l[k], r[0]) : tf_div(l[k], r[0]);
    } else if (mul && !is_complex(node->lhs->ty)) {
      for (int k = 0; k < 2; k++)
        out[k] = tf_mul(l[0], r[k]);
    } else {
      (mul ? q_complex_mul : q_complex_div)(l[0], l[1], r[0], r[1], out);
    }
    break;
  }
  default:
    error_tok(node->tok, "initializer element is not a compile-time constant");
  }
  out[0] = quad_fit(out[0], base);
  out[1] = quad_fit(out[1], base);
}

// The same for a complex integer type (GNU) or an integer.
static void eval_complex_int(Node *node, int64_t out[2]) {
  Type *ty = node->ty;
  if (!is_complex(ty)) {
    out[0] = eval_rel(node, NULL);
    out[1] = 0;
    return;
  }
  char *p = const_subobject(node);
  int64_t l[2], r[2];
  if (p) {
    for (int k = 0; k < 2; k++, p += ty->base->size) {
      out[k] = 0;
      memcpy(&out[k], p, ty->base->size);   // the hosts are little-endian too
    }
  } else if (node->kind == ND_COMPLEX) {
    out[0] = eval_rel(node->lhs, NULL);
    out[1] = eval_rel(node->rhs, NULL);
  } else if (node->kind == ND_COND) {
    eval_complex_int(eval_truth(nx(node)->cond) ? nx(node)->then : nx(node)->els, out);
  } else if (node->kind == ND_CAST && is_flonum(node->lhs->ty->base)) {
    u128 q[2];
    eval_complex(node->lhs, q);
    for (int k = 0; k < 2; k++) {
      long double v = fp_of_quad(q[k], node->lhs->ty->base);
      out[k] = ty->base->is_unsigned && v >= 9223372036854775808.0L ? (int64_t)(uint64_t)v : (int64_t)v;
    }
  } else if (node->kind == ND_CAST || node->kind == ND_NEG || node->kind == ND_BITNOT) {
    eval_complex_int(node->lhs, out);
    if (node->kind == ND_NEG)
      out[0] = (int64_t)(0 - (uint64_t)out[0]);
    if (node->kind != ND_CAST)
      out[1] = (int64_t)(0 - (uint64_t)out[1]);
  } else if (node->kind == ND_DIV) {   // by an integer
    eval_complex_int(node->lhs, l);
    int64_t d = eval_rel(node->rhs, NULL);
    if (d == 0)
      error_tok(node->tok, "division by zero in constant expression");
    for (int k = 0; k < 2; k++)
      out[k] = ty->base->is_unsigned ? (int64_t)((uint64_t)l[k] / (uint64_t)d) : d == -1 ? (int64_t)(0 - (uint64_t)l[k]) : l[k] / d;
  } else if (node->kind == ND_ADD || node->kind == ND_SUB || node->kind == ND_MUL) {
    eval_complex_int(node->lhs, l);
    eval_complex_int(node->rhs, r);
    uint64_t a = l[0], b = l[1], c = r[0], d = r[1];
    if (node->kind == ND_MUL) {
      out[0] = (int64_t)(a * c - b * d);
      out[1] = (int64_t)(a * d + b * c);
    } else {
      out[0] = (int64_t)(node->kind == ND_ADD ? a + c : a - c);
      out[1] = (int64_t)(node->kind == ND_ADD ? b + d : b - d);
    }
  } else {
    error_tok(node->tok, "expression is not a compile-time constant");
  }
  for (int k = 0; k < 2; k++)
    out[k] = truncate_int(out[k], ty->base);
}

// Whether two constants, at least one of them complex or of any type next to
// an integer, are equal.
static bool complex_equal(Node *a, Node *b) {
  u128 x[2], y[2];
  eval_complex(a, x);
  eval_complex(b, y);
  for (int k = 0; k < 2; k++)
    if (q_nan(x[k]) || q_nan(y[k]) || tf_cmp_ordered(x[k], y[k]) != 0)
      return false;
  return true;
}

void scalar_constant(Node *n, Type *ty, char *out) {
  char *saved = gbuf;
  gbuf = out;
  write_scalar(n, ty, 0);
  gbuf = saved;
}

// The bytes of a complex constant; false if n is not one.
bool complex_constant(Node *n, char *out) {
  if (!is_const_node(n))
    return false;
  Type *base = n->ty->base;
  if (is_integer(base)) {
    int64_t v[2];
    eval_complex_int(n, v);
    put_le(out, v[0], base->size);
    put_le(out + base->size, v[1], base->size);
  } else {
    u128 q[2];
    eval_complex(n, q);
    put_quad(out, q[0], base);
    put_quad(out + base->size, q[1], base);
  }
  return true;
}

long double constant_part(char *bytes, Type *base) {
  return fp_at(base, bytes);
}

void write_scalar(Node *expr, Type *ty, int64_t off) {
  if (is_vector(ty)) {
    vector_constant(expr, gbuf + off);
    return;
  }
  if (is_complex(ty)) {
    if (!complex_constant(new_cast(expr, ty), gbuf + off))
      error_tok(expr->tok, "initializer element is not a compile-time constant");
    return;
  }
  Node *num = expr;
  while (num->kind == ND_CAST && num->lhs->ty && num->ty->kind == num->lhs->ty->kind)
    num = num->lhs;
  if (is_flonum(ty) && num->kind == ND_NUM && num->ty->kind == ty->kind &&
      is_snan_value(nx(num)->fval)) {
    uint8_t b[16] = {0};
    if (ty->kind == TY_LDOUBLE)
      ldouble_target_bytes(nx(num)->fval, b);
    memcpy(gbuf + off, b, ty->size);
    if (ty->kind == TY_FLOAT)
      put_le(gbuf + off, float_const_bits(nx(num)->fval), 4);
    else if (ty->kind == TY_DOUBLE)
      put_le(gbuf + off, double_const_bits(nx(num)->fval), 8);
    return;
  }
  if (is_flonum(ty) && exact_fp_consts()) {
    put_quad(gbuf + off, eval_quad(new_cast(expr, ty)), ty);
    return;
  }
  if (is_flonum(ty)) {
    long double v = eval_fp(new_cast(expr, ty));
    if (ty->kind == TY_HALF) {
      put_le(gbuf + off, half_bits(v), 2);
    } else if (ty->kind == TY_FLOAT) {
      float f = (float)v;
      memcpy(gbuf + off, &f, 4);
    } else if (ty->kind == TY_DOUBLE) {
      double d = (double)v;
      memcpy(gbuf + off, &d, 8);
    } else {
      // long double: IEEE binary128 (Android, aarch64) or x87 80-bit (x86_64 Linux)
      uint8_t bytes[16] = {0};
      ldouble_target_bytes(v, bytes);
      memcpy(gbuf + off, bytes, ty->size);
    }
    return;
  }

  char **label = NULL;
  Node *cv = new_cast(expr, ty);
  if (is_wide_int(ty)) {
    int n = ty->size / 8;
    uint64_t *v = xcalloc(n, 8);
    wide_eval(cv, v, n);
    for (int i = 0; i < n; i++)
      put_le(gbuf + off + 8 * i, v[i], 8);
    return;
  }
  int64_t v = eval_rel(cv, &label);
  if (label) {
    Relocation *r = xcalloc(1, sizeof(Relocation));
    r->offset = (int)off;
    r->label = label;
    r->addend = v;
    *grel_tail = r;
    grel_tail = &r->next;
    return;
  }
  for (int i = 0; i < ty->size && i < 8; i++)
    gbuf[off + i] = (char)(v >> (8 * i));
}

// A structure or union as a constant initializer: a constexpr object or a
// subobject of one, or (an extension for those without constexpr) a compound
// literal of constants.
static void copy_struct_constant(Node *e, int64_t off) {
  char *p = const_subobject(e);
  Obj *o = !p && e->kind == ND_VAR && e->var->is_literal ? e->var : NULL;
  if (o) {
    p = o->init_data;
    for (Relocation *r = o->rel; r; r = r->next) {
      Relocation *n = xcalloc(1, sizeof(Relocation));
      *n = *r;
      n->next = NULL;
      n->offset += (int)off;
      *grel_tail = n;
      grel_tail = &n->next;
    }
  }
  if (!p)
    error_tok(e->tok, "initializer element is not a compile-time constant");
  memcpy(gbuf + off, p, e->ty->size);
}

static void write_init(Initializer *init, int64_t off) {
  Type *ty = init->ty;
  if (init->expr && is_struct_or_union(ty)) {
    copy_struct_constant(init->expr, off);
    return;
  }
  if (init->expr) {
    write_scalar(init->expr, ty, off);
    return;
  }
  if (ty->kind == TY_ARRAY) {
    int64_t esz = ty->base->size;
    for (InitData *d = init->data; d; d = d->next)
      memcpy(gbuf + off + d->idx * esz, d->bytes, d->n * esz);
    for (int i = 0; i < init->nchildren && i < init->cap; i++)
      if (init->children[i])
        write_init(init->children[i], off + i * esz);
    return;
  }
  if (is_struct_or_union(ty)) {
    for (int i = 0; i < init->nchildren; i++) {
      Initializer *c = init->children[i];
      if (!c)
        continue;
      Member *m = init->mems[i];
      if (m->is_bitfield) {
        int n = (m->bit_width + 63) / 64;
        uint64_t *v = xcalloc(n, 8);
        if (c->expr)
          wide_eval(new_cast(c->expr, m->ty), v, n);
        for (int k = 0; k < n; k++)
          put_bits(gbuf, (off + m->offset) * 8 + m->bit_offset + 64 * k,
                   MIN(64, m->bit_width - 64 * k), v[k]);
      } else {
        write_init(c, off + m->offset);
      }
      if (ty->kind == TY_UNION)
        break;
    }
  }
}

// Initialize a file-scope object from the initializer at tok.
static void global_init(Obj *var, Token **rest, Token *tok) {
  Initializer *init = new_initializer(var->ty, tok);
  Obj *saved = cur_ref_owner;
  cur_ref_owner = var;
  Obj *saved_ce = constexpr_init_var;
  constexpr_init_var = find_constexpr(var) ? var : NULL;
  bool saved_static = in_static_init;
  in_static_init = true;
  // A compound literal in the initializer is an object of its own.
  char *saved_buf = gbuf;
  Relocation *saved_head = grel_head, **saved_tail = grel_tail;
  initializer(rest, tok, init, false);
  in_static_init = saved_static;
  constexpr_init_var = saved_ce;
  cur_ref_owner = saved;

  Type *ty = finalize_type(init);
  if (ty->kind == TY_ARRAY && ty->array_len == 0 && var->ty->array_len < 0)
    diag_tok(tok, DG_C23 == DG_ERROR ? DG_ERROR : DG_OFF, "pedantic",
             "an array of unknown size cannot have an empty initializer");
  if (find_constexpr(var) && !is_kept_as_bytes(ty))
    constexpr_record(var, init->expr);
  var->ty = ty;
  var->align = MAX(var->align, ty->align ? ty->align : 1);   // keep _Alignas / aligned()
  gbuf = xcalloc(ty->size ? ty->size : 1, 1);
  grel_head = NULL;
  grel_tail = &grel_head;
  write_init(init, 0);
  var->init_data = gbuf;
  var->rel = grel_head;
  if (find_constexpr(var) && is_kept_as_bytes(ty)) {
    var->constval->data = gbuf;
    var->constval->known = true;
  }
  gbuf = saved_buf;
  grel_head = saved_head;
  grel_tail = saved_tail;
  var->is_definition = true;
  var->is_tentative = false;
}

//
// Local initializers: zero the object, then assign the initialized parts
//

Node *var_ref(Obj *var, Token *tok) {
  if (var->ty->kind == TY_VLA) {
    Node *n = new_node(ND_VLA_PTR, tok);
    n->var = var;
    n->ty = pointer_to(var->ty->base);
    return n;
  }
  return new_var_node(var, tok);
}

// Assigns the elements d of the local array lhs from a static copy, as a
// struct holding them.
static Node *copy_init_data(Node *lhs, InitData *d, Type *base, Token *tok) {
  Type *arr = array_of(base, d->n);
  Obj *src = new_anon_gvar(arr, tok);
  src->init_data = d->bytes;
  Member *m = xcalloc(1, sizeof(Member));
  m->ty = arr;
  m->align = base->align;
  Type *st = struct_type();
  st->members = m;
  st->size = arr->size;
  st->align = base->align;
  Node *side[2] = {new_binary(ND_ADD, dup_node(lhs), new_int_node(d->idx, ty_intptr, tok), tok),
                   new_unary_node(ND_ADDR, new_var_node(src, tok), tok)};
  for (int i = 0; i < 2; i++)
    side[i] = new_unary_node(ND_DEREF, new_cast(side[i], pointer_to(st)), tok);
  Node *a = new_node(ND_ASSIGN, tok);
  a->lhs = side[0];
  a->rhs = side[1];
  add_type(a);
  return a;
}

static Node *init_assignments(Node *lhs, Initializer *init, Token *tok) {
  if (init->expr) {
    Node *a = new_node(ND_ASSIGN, tok);
    a->lhs = lhs;
    a->rhs = init->expr;
    add_type(a);
    return a;
  }
  Node *out = NULL;
  Type *ty = init->ty;
  if (ty->kind == TY_ARRAY) {
    for (InitData *d = init->data; d; d = d->next)
      out = new_comma(out, copy_init_data(lhs, d, ty->base, tok), tok);
    for (int i = 0; i < init->nchildren && i < init->cap; i++) {
      if (!init->children[i])
        continue;
      Node *idx = new_binary(ND_ADD, dup_node(lhs), new_int_node(i, ty_intptr, tok), tok);
      Node *elem = new_unary_node(ND_DEREF, idx, tok);
      add_type(elem);
      out = new_comma(out, init_assignments(elem, init->children[i], tok), tok);
    }
    return out;
  }
  if (is_struct_or_union(ty)) {
    for (int i = 0; i < init->nchildren; i++) {
      if (!init->children[i])
        continue;
      Node *mem = new_node(ND_MEMBER, tok);
      mem->lhs = dup_node(lhs);
      mem->member = init->mems[i];
      add_type(mem);
      out = new_comma(out, init_assignments(mem, init->children[i], tok), tok);
      if (ty->kind == TY_UNION)
        break;
    }
  }
  return out;
}

// Node that zeroes var and then assigns its initialized parts.
static Node *lvar_init_node(Obj *var, Initializer *init) {
  Token *tok = var->tok;
  if ((is_wide_bitint(var->ty) || is_complex(var->ty) || is_vector(var->ty)) && init->expr)
    return init_assignments(var_ref(var, tok), init, tok);
  Node *zero = new_node(ND_MEMZERO, tok);
  zero->var = var;
  zero->ty = ty_void;
  Node *body = init_assignments(var_ref(var, tok), init, tok);
  return new_comma(zero, body, tok);
}

// Local declaration with an initializer at *rest; sets the object's final type.
static Node *lvar_init_expr(Obj *var, Token **rest, Token *tok) {
  Initializer *init = new_initializer(var->ty, tok);
  Obj *saved_ce = constexpr_init_var;
  constexpr_init_var = find_constexpr(var) ? var : NULL;
  initializer(rest, tok, init, false);
  constexpr_init_var = saved_ce;
  bool unknown_size = var->ty->kind == TY_ARRAY && var->ty->array_len < 0;
  var->ty = finalize_type(init);
  if (unknown_size && var->ty->array_len == 0)
    diag_tok(tok, DG_C23 == DG_ERROR ? DG_ERROR : DG_OFF, "pedantic",
             "an array of unknown size cannot have an empty initializer");
  if (find_constexpr(var) && is_kept_as_bytes(var->ty)) {
    char *saved_buf = gbuf;
    gbuf = var->constval->data = xcalloc(var->ty->size ? var->ty->size : 1, 1);
    write_init(init, 0);     // a constexpr initializer has no relocations
    gbuf = saved_buf;
    var->constval->known = true;
  } else if (find_constexpr(var)) {
    constexpr_record(var, init->expr);
  }
  var->align = MAX(var->align, var->ty->align ? var->ty->align : 1);
  return lvar_init_node(var, init);
}

//
// Global declarations (shared by file scope and implicit declarations)
//

// A declaration of something already declared with linkage (C23 6.7.1, 6.2.2):
// the types must be compatible and the linkage and storage must agree.
static void check_redeclaration(Obj *o, Type *ty, Attr *attr, Token *name) {
  // Bionic declares ioctl for int and for unsigned requests, both for the same
  // symbol. There is no overload resolution here: the first declaration stays.
  if (attr && attr->is_overloadable && ty->kind == TY_FUNC && o->ty->kind == TY_FUNC)
    return;
  if (!is_compatible(o->ty, ty) || !same_quals(o->ty, ty))
    error_tok(name, "conflicting types for '%.*s': '%s', before '%s'", name->len, name->loc, type_str(ty),
              type_str(o->ty));
  if (!attr)
    return;
  bool func = ty->kind == TY_FUNC;
  if (attr->is_static && !o->is_static)
    error_tok(name, "static declaration of '%.*s' follows a non-static one", name->len, name->loc);
  if (!func && !attr->is_static && !attr->is_extern && !attr->is_constexpr && o->is_static)
    error_tok(name, "non-static declaration of '%.*s' follows a static one", name->len, name->loc);
  if (!func && attr->is_tls != o->is_tls)
    error_tok(name, "'%.*s' is thread-local in only one of its declarations", name->len, name->loc);
}

// Find or create the file-scope object for a name and merge the attributes of
// this declaration into it. attr is NULL when the compiler declares it.
static Obj *declare_global(Token *name_tok, Type *ty, Attr *attr, bool is_def) {
  char *name = tok_name(name_tok);
  Obj *o = find_global_obj(name);
  VarScope *vs = hashmap_get2(&global_scope->vars, name_tok->loc, name_tok->len);
  if (vs && !vs->var && scope == global_scope)
    redeclared(name_tok);    // a typedef name or an enumerator
  if (o && hashmap_get(&pragma_placeholder, name)) {
    o->ty = ty;
    hashmap_delete(&pragma_placeholder, name);
  } else if (o && o->is_placeholder && attr) {
    o->ty = ty;
    o->is_placeholder = false;
  } else if (o && attr) {
    check_redeclaration(o, ty, attr, name_tok);
  }
  if (!o) {
    o = new_obj(name, ty, name_tok);
    o->is_placeholder = !attr;
    add_global(o);
  }
  if (!vs)
    vs = push_var(global_scope, name_tok->loc, name_tok->len);
  if (vs->var || (!vs->type_def && !vs->is_enum))
    vs->var = o;

  if (ty->kind == TY_FUNC && o->ty->kind == TY_FUNC) {
    bool overload = attr && attr->is_overloadable && !is_compatible(o->ty, ty);
    if ((!ty->is_oldstyle || o->ty->is_oldstyle) && !overload)
      o->ty = ty;
  } else if (o->ty->kind == TY_ARRAY && o->ty->array_len < 0 && ty->kind == TY_ARRAY) {
    o->ty = ty;
  }
  o->align = MAX(o->align, ty->align ? ty->align : 1);
  o->tok = name_tok;
  if (ty->kind == TY_FUNC)
    o->is_function = true;   // declarations too, not only definitions

  if (attr) {
    if (attr->is_static)
      o->is_static = true;
    if (attr->is_extern)
      o->is_extern = true;
    if (attr->is_inline)
      o->is_inline = true;
    if (attr->is_noreturn)
      o->is_noreturn = true;
    if (attr->is_tls)
      o->is_tls = true;
    if (attr->is_dllexport) {
      o->is_dllexport = true;
      o->is_used_attr = true;     // an export is always emitted
    }
    if (attr->is_dllimport && ty->kind != TY_FUNC)
      o->is_dllimport = true;     // data: accessed through __imp_<name>
    if (attr->is_weak)
      o->is_weak = true;
    if (attr->is_used)
      o->is_used_attr = true;
    if (attr->is_noinline)
      o->is_noinline = true;
    if (attr->no_optimization)
      o->fenv_access = true;
    if (attr->is_always_inline)
      o->is_always_inline = true;
    if (ty->kind == TY_FUNC && !o->has_target && (attr->has_target || is_def || !o->is_definition))
      o->isa = attr->isa & ~ISA_KNOWN;
    o->has_target |= attr->has_target;
    if (attr->is_gnu_inline)
      o->is_gnu_inline = true;
    if (attr->nodiscard)
      o->nodiscard = attr->nodiscard;
    if (attr->deprecated)
      o->deprecated = attr->deprecated;
    if (attr->align > (int)o->align)
      o->align = attr->align;
    if (attr->section)
      o->section = attr->section;
    if (attr->asm_name)
      o->asm_name = attr->asm_name;
    if (attr->alias) {
      o->alias_target = attr->alias;
      o->is_ifunc = attr->is_ifunc;
    }
    if (attr->ctor_prio)
      o->constructor_prio = attr->ctor_prio;
    if (attr->dtor_prio)
      o->destructor_prio = attr->dtor_prio;
    int vis = attr->visibility ? attr->visibility : (vis_cur ? 2 : 0);
    if (vis == 2)
      o->is_hidden = true;
    else if (vis == 3)
      o->is_protected = true;
    if (attr->visibility)
      o->has_visibility = true;
  }
  if (is_def) {
    o->is_definition = true;
    // Only what is defined here: other declarations may be another library's.
    if (opt_visibility_hidden && !o->has_visibility && !o->is_static)
      o->is_hidden = true;
  }
  return o;
}

// Implicit declaration of an unknown function: "extern int name()".
static Obj *implicit_function(Token *tok) {
  diag_tok(tok, DG_C99, "implicit-function-declaration", "implicit declaration of function '%.*s'",
           tok->len, tok->loc);
  Type *fn = func_type(ty_int);
  fn->is_oldstyle = true;
  return declare_global(tok, fn, NULL, false);
}

//
// Expressions
//

static Node *lvalue_once(Node *lhs, Node **pre, Token *tok);

static bool is_lvalue(Node *n) {
  switch (n->kind) {
  case ND_VAR:
    return n->ty->kind != TY_FUNC;
  case ND_DEREF:
  case ND_VLA_PTR:       // the pointer slot of a VLA (see var_ref)
    return true;
  case ND_MEMBER:
  case ND_VELEM:
    return is_lvalue(n->lhs);
  case ND_COMMA:
    return n->is_literal;
  default:
    return false;
  }
}

// Whether ty has a const member, however deep: its objects cannot be assigned.
static bool has_const_member(Type *ty) {
  while (ty->kind == TY_ARRAY)
    ty = ty->base;
  if (is_struct_or_union(ty))
    for (Member *m = ty->members; m; m = m->next) {
      Type *t = m->ty;
      while (t->kind == TY_ARRAY)
        t = t->base;
      if (t->is_const || has_const_member(t))
        return true;
    }
  return false;
}

// The operand that an assignment, ++ or -- in the program modifies.
static void check_assignable(Node *lhs, Token *tok) {
  add_type(lhs);
  if (lhs->ty->kind == TY_ARRAY || lhs->ty->kind == TY_FUNC || lhs->kind == ND_VLA_PTR)
    error_tok(tok, "array or function is not assignable");
  if (!is_lvalue(lhs))
    error_tok(tok, "not an lvalue");
  if (is_incomplete(lhs->ty))
    error_tok(tok, "assignment to an object of the incomplete type '%s'", type_str(lhs->ty));
  if (lhs->ty->is_const || (lhs->kind == ND_VELEM && lhs->lhs->ty->is_const))
    error_tok(tok, "cannot assign to a const-qualified object");
  if (has_const_member(lhs->ty))
    error_tok(tok, "cannot assign to a '%s', which has a const-qualified member", type_str(lhs->ty));
}

// An assignment in the program: `lhs = rhs`.
static Node *assignment(Node *lhs, Node *rhs, Token *tok) {
  check_assignable(lhs, tok);
  add_type(rhs);
  check_conversion(rhs, lhs->ty, tok, "assignment");
  return assign_to(lhs, rhs, tok);
}

// Store rhs, converted, in lhs; no constraints are checked.
Node *assign_to(Node *lhs, Node *rhs, Token *tok) {
  add_type(lhs);
  add_type(rhs);
  if (lhs->kind == ND_COMMA && lhs->is_literal)   // (T){init} = rhs
    return new_comma(lhs->lhs, assign_to(lhs->rhs, rhs, tok), tok);
  if (is_struct_or_union(lhs->ty)) {
    if (!is_compatible(rhs->ty, lhs->ty))
      error_tok(tok, "incompatible struct types in assignment");
  } else {
    rhs = new_cast(rhs, lhs->ty);
  }
  return new_binary(ND_ASSIGN, lhs, rhs, tok);
}

Type *unqualified(Type *ty) {
  if ((ty->kind == TY_ARRAY || ty->kind == TY_VLA) && unqualified(ty->base) != ty->base) {
    Type *t = copy_type(ty);
    t->base = unqualified(ty->base);
    t->is_const = t->is_volatile = false;
    return t;
  }
  if (!ty->is_const && !ty->is_volatile && !ty->is_atomic && !ty->is_restrict)
    return ty;
  Type *t = copy_type(ty);
  t->is_const = t->is_volatile = t->is_atomic = t->is_restrict = false;
  return t;
}

// Make an lvalue safe to use twice: any pointer it depends on is evaluated
// once into a temporary (returned via *pre, to be sequenced first).
static Node *lvalue_once(Node *lhs, Node **pre, Token *tok) {
  add_type(lhs);
  switch (lhs->kind) {
  case ND_VAR:
  case ND_VLA_PTR:
    return lhs;
  case ND_COMMA:          // a compound literal
    if (!lhs->is_literal)
      error_tok(tok, "not an lvalue");
    *pre = new_comma(*pre, lhs->lhs, tok);
    return lhs->rhs;
  case ND_DEREF: {
    Obj *tmp = new_lvar("", pointer_to(lhs->ty), tok);
    *pre = new_comma(*pre, assign_to(var_ref(tmp, tok), new_cast(lhs->lhs, tmp->ty), tok), tok);
    return new_unary_node(ND_DEREF, var_ref(tmp, tok), tok);
  }
  case ND_MEMBER: {
    Obj *tmp = new_lvar("", pointer_to(lhs->lhs->ty), tok);
    Node *addr = new_unary_node(ND_ADDR, lhs->lhs, tok);
    *pre = new_comma(*pre, assign_to(var_ref(tmp, tok), addr, tok), tok);
    Node *m = new_node(ND_MEMBER, lhs->tok);
    m->lhs = new_unary_node(ND_DEREF, var_ref(tmp, tok), tok);
    m->member = lhs->member;
    m->ty = lhs->ty;
    return m;
  }
  case ND_VELEM: {
    Node *base = lvalue_once(lhs->lhs, pre, tok), *idx = lhs->rhs;
    if (idx->kind != ND_NUM) {
      Obj *tmp = new_lvar("", idx->ty, tok);
      *pre = new_comma(*pre, assign_to(var_ref(tmp, tok), idx, tok), tok);
      idx = var_ref(tmp, tok);
    }
    Node *e = new_node(ND_VELEM, lhs->tok);
    e->lhs = base;
    e->rhs = idx;
    e->ty = lhs->ty;
    return e;
  }
  default:
    error_tok(tok, "not an lvalue");
  }
}

static NodeKind compound_op(Token *tok) {
  if (equal(tok, "+=")) return ND_ADD;
  if (equal(tok, "-=")) return ND_SUB;
  if (equal(tok, "*=")) return ND_MUL;
  if (equal(tok, "/=")) return ND_DIV;
  if (equal(tok, "%=")) return ND_MOD;
  if (equal(tok, "&=")) return ND_BITAND;
  if (equal(tok, "|=")) return ND_BITOR;
  if (equal(tok, "^=")) return ND_BITXOR;
  if (equal(tok, "<<=")) return ND_SHL;
  return ND_SHR;
}

static AtomicOp atomic_op_of(NodeKind k) {
  switch (k) {
  case ND_ADD: return AT_ADD;
  case ND_SUB: return AT_SUB;
  case ND_BITAND: return AT_AND;
  case ND_BITOR: return AT_OR;
  default: return AT_XOR;
  }
}

// lhs op= rhs, ++ and -- on an atomic object where no single instruction does
// it: compare-and-swap until no other thread came in between.
//   ({ T *p = &lhs; R r = rhs; T old = load(p), new;
//      do new = old op r; while (!cas(p, &old, new)); new or old; })
static Node *atomic_update(NodeKind op, Node *lhs, Node *rhs, bool old_value, Token *tok) {
  Type *ty = unqualified(lhs->ty);
  Obj *p = new_lvar("", pointer_to(lhs->ty), tok);
  Obj *r = new_lvar("", unqualified(rhs->ty), tok);
  Obj *old = new_lvar("", ty, tok), *new = new_lvar("", ty, tok);

  Node *load = new_node(ND_ATOMIC_LOAD, tok);
  load->lhs = var_ref(p, tok);
  load->ty = ty;
  Node *pre = assign_to(var_ref(p, tok), new_unary_node(ND_ADDR, lhs, tok), tok);
  pre = new_comma(pre, assign_to(var_ref(r, tok), rhs, tok), tok);
  pre = new_comma(pre, assign_to(var_ref(old, tok), load, tok), tok);

  Node *cas = new_node(ND_CAS, tok);
  nxw(cas)->cas_addr = var_ref(p, tok);
  nxw(cas)->cas_old = new_unary_node(ND_ADDR, var_ref(old, tok), tok);
  nxw(cas)->cas_new = var_ref(new, tok);
  add_type(nx(cas)->cas_old);
  add_type(nx(cas)->cas_new);
  cas->ty = ty_bool;
  Node *val = new_binary(op, var_ref(old, tok), var_ref(r, tok), tok);
  Node *loop = new_node(ND_DO, tok);
  nxw(loop)->brk_label = new_label();
  nxw(loop)->cont_label = new_label();
  nxw(loop)->then = new_unary_node(ND_EXPR_STMT, assign_to(var_ref(new, tok), val, tok), tok);
  nxw(loop)->cond = new_unary_node(ND_NOT, cas, tok);

  Node *n = new_node(ND_STMT_EXPR, tok);
  n->body = new_node(ND_BLOCK, tok);
  n->body->body = new_unary_node(ND_EXPR_STMT, pre, tok);
  n->body->body->next = loop;
  loop->next = new_unary_node(ND_EXPR_STMT, var_ref(old_value ? old : new, tok), tok);
  n->ty = ty;
  return n;
}

// Whether op= on an object of type ty needs atomic_update; the integer
// operations that one instruction does are ND_ATOMIC_RMW. Objects wider than 8
// bytes (long double) are updated like ordinary ones.
static bool needs_atomic_update(NodeKind op, Node *lhs, Type *rhs) {
  Type *ty = lhs->ty;
  if (!ty->is_atomic || ty->size > 8 || (lhs->kind == ND_MEMBER && lhs->member->is_bitfield))
    return false;
  return !is_integer(ty) || !is_integer(rhs) || ty->kind == TY_BOOL ||
         !(op == ND_ADD || op == ND_SUB || op == ND_BITAND || op == ND_BITOR || op == ND_BITXOR);
}

static Node *compound_assign(NodeKind op, Node *lhs, Node *rhs, Token *tok) {
  add_type(lhs);
  add_type(rhs);
  check_assignable(lhs, tok);
  if (is_vector(lhs->ty) || is_vector(rhs->ty)) {
    // vector_operator() checks the operands
  } else if (lhs->ty->kind == TY_PTR ? !(op == ND_ADD || op == ND_SUB) || !is_integer(rhs->ty)
                              : !is_numeric(lhs->ty) || !is_numeric(rhs->ty))
    error_tok(tok, "invalid operands to a compound assignment ('%s' and '%s')", type_str(lhs->ty),
              type_str(rhs->ty));

  if (needs_atomic_update(op, lhs, rhs->ty))
    return atomic_update(op, lhs, rhs, false, tok);
  if (lhs->ty->is_atomic && is_integer(lhs->ty) &&
      (op == ND_ADD || op == ND_SUB || op == ND_BITAND || op == ND_BITOR || op == ND_BITXOR)) {
    Node *r = new_node(ND_ATOMIC_RMW, tok);
    r->lhs = new_unary_node(ND_ADDR, lhs, tok);
    r->rhs = new_cast(rhs, unqualified(lhs->ty));
    nxw(r)->atomic_op = atomic_op_of(op);
    r->atomic_fetch_first = false;
    r->ty = unqualified(lhs->ty);
    return r;
  }

  Node *pre = NULL;
  Node *lv = lvalue_once(lhs, &pre, tok);
  Node *val = new_binary(op, dup_node(lv), rhs, tok);
  if (is_vector(val->ty))
    check_conversion(val, lhs->ty, tok, "assignment");
  Node *asg = assign_to(lv, val, tok);
  return new_comma(pre, asg, tok);
}

static Node *incdec(Node *lhs, bool inc, bool is_post, Token *tok) {
  add_type(lhs);
  check_assignable(lhs, tok);
  if (!is_numeric(lhs->ty) && !is_vector(lhs->ty) && (lhs->ty->kind != TY_PTR || lhs->ty->is_nullptr))
    error_tok(tok, "'%s' operand of ++ or --", type_str(lhs->ty));
  if (needs_atomic_update(ND_ADD, lhs, ty_int))
    return atomic_update(inc ? ND_ADD : ND_SUB, lhs, new_int_node(1, ty_int, tok), is_post, tok);
  if (lhs->ty->is_atomic && is_integer(lhs->ty)) {
    Node *r = new_node(ND_ATOMIC_RMW, tok);
    r->lhs = new_unary_node(ND_ADDR, lhs, tok);
    r->rhs = new_cast(new_int_node(1, ty_int, tok), unqualified(lhs->ty));   // its size is the access size
    nxw(r)->atomic_op = inc ? AT_ADD : AT_SUB;
    r->atomic_fetch_first = is_post;
    r->ty = unqualified(lhs->ty);
    return r;
  }

  Node *pre = NULL;
  Node *lv = lvalue_once(lhs, &pre, tok);
  Node *one = new_int_node(1, ty_int, tok);
  Node *nv = new_binary(inc ? ND_ADD : ND_SUB, dup_node(lv), one, tok);
  Node *store = assign_to(dup_node(lv), nv, tok);
  if (!is_post)
    return new_comma(pre, assign_to(lv, nv, tok), tok);

  Obj *old = new_lvar("", value_type(lhs), tok);
  Node *save = assign_to(var_ref(old, tok), dup_node(lv), tok);
  Node *result = new_comma(save, new_comma(store, var_ref(old, tok), tok), tok);
  return new_comma(pre, result, tok);
}

// Attributes, builtins and asm statements come here for their operands, so in
// C++ the operand parsers hand over to the C++ ones.
static Node *expr(Token **rest, Token *tok) {
  if (opt_cxx_version)
    return cxx_operand(rest, tok);
  Node *node = assign(&tok, tok);
  while (equal(tok, ",")) {
    Token *t = tok;
    node = new_binary(ND_COMMA, node, assign(&tok, tok->next), t);
  }
  *rest = tok;
  return node;
}

// What an operand contains: see operand_order().
typedef struct {
  unsigned long calling, storing;
} Effects;

static Effects effects_now(void) {
  return (Effects){nodes_calling, nodes_storing};
}

static Node *into_temp(Node **e, Token *tok) {
  Obj *tmp = new_lvar("", unqualified(decay_type(value_type(*e))), tok);
  Node *save = assign_to(var_ref(tmp, tok), *e, tok);
  *e = var_ref(tmp, tok);
  return save;
}

static Node *assign(Token **rest, Token *tok) {
  if (opt_cxx_version)
    return cxx_operand(rest, tok);
  Effects start = effects_now();
  Node *node = conditional(&tok, tok);
  if (equal(tok, "=")) {
    Token *op = tok;
    Node *rhs = assign(rest, tok->next);
    return assignment(node, rhs, op);
  }
  static char *ops[] = {"+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", NULL};
  for (int i = 0; ops[i]; i++) {
    if (equal(tok, ops[i])) {
      Token *op = tok;
      Effects mid = effects_now();
      Node *rhs = assign(&tok, tok->next);
      *rest = tok;
      // GCC and Clang evaluate the right side first here.
      bool lcalls = mid.calling != start.calling, rcalls = nodes_calling != mid.calling;
      bool ordered = rcalls || (lcalls && nodes_storing != mid.storing);
      add_type(rhs);
      Node *first = ordered && cur_fn && is_numeric(rhs->ty) ? into_temp(&rhs, op) : NULL;
      return new_comma(first, compound_assign(compound_op(op), node, rhs, op), op);
    }
  }
  *rest = tok;
  return node;
}

static Node *conditional(Token **rest, Token *tok) {
  Node *cond = logor_expr(&tok, tok);
  if (!equal(tok, "?")) {
    *rest = tok;
    return cond;
  }
  Token *t = tok;
  if (equal(tok->next, ":")) {
    // GNU "a ?: b": a is evaluated once
    add_type(cond);
    check_scalar(cond, t);
    Obj *tmp = new_lvar("", unqualified(decay_type(cond->ty)), t);
    Node *els = conditional(&tok, tok->next->next);
    Node *first = assign_to(var_ref(tmp, t), cond, t);
    Node *n = new_node(ND_COND, t);
    nxw(n)->cond = var_ref(tmp, t);
    nxw(n)->then = var_ref(tmp, t);
    nxw(n)->els = els;
    add_type(n);
    *rest = tok;
    return new_comma(first, n, t);
  }
  Node *then = expr(&tok, tok->next);
  tok = skip(tok, ":");
  Node *els = conditional(&tok, tok);
  add_type(cond);
  check_scalar(cond, t);
  Node *n = new_node(ND_COND, t);
  nxw(n)->cond = cond;
  nxw(n)->then = then;
  nxw(n)->els = els;
  add_type(n);
  *rest = tok;
  return n;
}

static Node *logor_expr(Token **rest, Token *tok);

static Node *logand_expr(Token **rest, Token *tok) {
  Node *node = bitor_expr(&tok, tok);
  while (equal(tok, "&&")) {
    Token *t = tok;
    node = new_binary(ND_LOGAND, node, bitor_expr(&tok, tok->next), t);
  }
  *rest = tok;
  return node;
}

static Node *logor_expr(Token **rest, Token *tok) {
  Node *node = logand_expr(&tok, tok);
  while (equal(tok, "||")) {
    Token *t = tok;
    node = new_binary(ND_LOGOR, node, logand_expr(&tok, tok->next), t);
  }
  *rest = tok;
  return node;
}

// The order in which the operands of a binary operator are evaluated is left
// open by C, and the back ends differ. Programs rely on what GCC does, though:
// `next() << 32 | next()` calls left to right, and `x + f()` reads x after the
// call. So when the left operand calls something, or stores and the right one
// calls, the left one goes into a temporary first; when only the right one
// calls, that one does.
//
// start and mid are the counts before and after parsing lhs. Returns the node
// that evaluates one operand, which becomes its value, or NULL if the order
// does not matter.
static Node *operand_order(Node **lhs, Node **rhs, Effects start, Effects mid, Token *tok) {
  bool lcalls = mid.calling != start.calling, lstores = mid.storing != start.storing;
  bool rcalls = nodes_calling != mid.calling;
  Node **first = lcalls || (lstores && rcalls) ? lhs : rcalls ? rhs : NULL;
  if (!first || !cur_fn || (first == lhs ? *rhs : *lhs)->kind == ND_NUM)
    return NULL;
  add_type(*first);
  if (!is_numeric((*first)->ty) && !is_vector((*first)->ty) && decay_type((*first)->ty)->kind != TY_PTR)
    return NULL;
  return into_temp(first, tok);
}

static Node *bitor_expr(Token **rest, Token *tok) {
  Effects start = effects_now();
  Node *node = bitxor_expr(&tok, tok);
  while (equal(tok, "|")) {
    Token *t = tok;
    Effects mid = effects_now();
    Node *rhs = bitxor_expr(&tok, tok->next);
    Node *first = operand_order(&node, &rhs, start, mid, t);
    node = new_comma(first, new_binary(ND_BITOR, node, rhs, t), t);
  }
  *rest = tok;
  return node;
}

static Node *bitxor_expr(Token **rest, Token *tok) {
  Effects start = effects_now();
  Node *node = bitand_expr(&tok, tok);
  while (equal(tok, "^")) {
    Token *t = tok;
    Effects mid = effects_now();
    Node *rhs = bitand_expr(&tok, tok->next);
    Node *first = operand_order(&node, &rhs, start, mid, t);
    node = new_comma(first, new_binary(ND_BITXOR, node, rhs, t), t);
  }
  *rest = tok;
  return node;
}

static Node *bitand_expr(Token **rest, Token *tok) {
  Effects start = effects_now();
  Node *node = equality(&tok, tok);
  while (equal(tok, "&")) {
    Token *t = tok;
    Effects mid = effects_now();
    Node *rhs = equality(&tok, tok->next);
    Node *first = operand_order(&node, &rhs, start, mid, t);
    node = new_comma(first, new_binary(ND_BITAND, node, rhs, t), t);
  }
  *rest = tok;
  return node;
}

static Node *equality(Token **rest, Token *tok) {
  Effects start = effects_now();
  Node *node = relational(&tok, tok);
  for (;;) {
    Token *t = tok;
    Effects mid = effects_now();
    if (equal(tok, "==")) {
      Node *rhs = relational(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_EQ, node, rhs, t), t);
    } else if (equal(tok, "!=")) {
      Node *rhs = relational(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_NE, node, rhs, t), t);
    } else {
      *rest = tok;
      return node;
    }
  }
}

static Node *relational(Token **rest, Token *tok) {
  Effects start = effects_now();
  Node *node = shift_expr(&tok, tok);
  for (;;) {
    Token *t = tok;
    Effects mid = effects_now();
    if (equal(tok, "<")) {
      Node *rhs = shift_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_LT, node, rhs, t), t);
    } else if (equal(tok, "<=")) {
      Node *rhs = shift_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_LE, node, rhs, t), t);
    } else if (equal(tok, ">")) {
      Node *rhs = shift_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_LT, rhs, node, t), t);
    } else if (equal(tok, ">=")) {
      Node *rhs = shift_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_LE, rhs, node, t), t);
    } else {
      *rest = tok;
      return node;
    }
  }
}

static Node *shift_expr(Token **rest, Token *tok) {
  Effects start = effects_now();
  Node *node = add_expr(&tok, tok);
  for (;;) {
    Token *t = tok;
    Effects mid = effects_now();
    if (equal(tok, "<<")) {
      Node *rhs = add_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_SHL, node, rhs, t), t);
    } else if (equal(tok, ">>")) {
      Node *rhs = add_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_SHR, node, rhs, t), t);
    } else {
      *rest = tok;
      return node;
    }
  }
}

static Node *add_expr(Token **rest, Token *tok) {
  Effects start = effects_now();
  Node *node = mul_expr(&tok, tok);
  for (;;) {
    Token *t = tok;
    Effects mid = effects_now();
    if (equal(tok, "+")) {
      Node *rhs = mul_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_ADD, node, rhs, t), t);
    } else if (equal(tok, "-")) {
      Node *rhs = mul_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_SUB, node, rhs, t), t);
    } else {
      *rest = tok;
      return node;
    }
  }
}

static Node *mul_expr(Token **rest, Token *tok) {
  Effects start = effects_now();
  Node *node = cast_expr(&tok, tok);
  for (;;) {
    Token *t = tok;
    Effects mid = effects_now();
    if (equal(tok, "*")) {
      Node *rhs = cast_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_MUL, node, rhs, t), t);
    } else if (equal(tok, "/")) {
      Node *rhs = cast_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_DIV, node, rhs, t), t);
    } else if (equal(tok, "%")) {
      Node *rhs = cast_expr(&tok, tok->next);
      Node *first = operand_order(&node, &rhs, start, mid, t);
      node = new_comma(first, new_binary(ND_MOD, node, rhs, t), t);
    } else {
      *rest = tok;
      return node;
    }
  }
}

// Parse a type name. Any run-time size computations that its VLA dimensions
// need are returned in *pre (not left pending for the enclosing declaration).
static Type *type_name_with_size(Token **rest, Token *tok, Node **pre, Attr *attr) {
  Node *saved = vla_pending;
  vla_pending = NULL;
  Type *ty = attr ? type_name_attr(rest, tok, attr) : type_name(rest, tok);
  *pre = vla_pending;
  vla_pending = saved;
  return ty;
}

static Node *cast_to_type(Token **rest, Token *tok, Type *ty, Token *start);

static Node *cast_expr(Token **rest, Token *tok) {
  if (equal(tok, "(") && is_typename(tok->next)) {
    Token *start = tok;
    Node *pre = NULL;
    Attr attr;
    init_attr(&attr);
    Type *ty = type_name_with_size(&tok, tok->next, &pre, &attr);
    tok = skip(tok, ")");
    if (equal(tok, "{")) {
      if (pre)
        error_tok(start, "variably modified type in compound literal is not supported");
      Node *lit = compound_literal(&tok, tok, ty, start, &attr);
      return postfix_rest(rest, tok, lit);
    }
    if (attr.is_constexpr || has_storage_class(&attr))
      error_tok(start, "a storage class is not allowed in a type name");
    if (pre)
      return new_comma(pre, cast_to_type(rest, tok, ty, start), start);
    return cast_to_type(rest, tok, ty, start);
  }
  Node *n = unary(rest, tok);
  if (n->ty && n->ty->is_volatile)
    nodes_calling++;     // the order of volatile accesses is observable
  return n;
}

// The operand and conversion of a cast to ty (the type name is already parsed).
static Node *cast_to_type(Token **rest, Token *tok, Type *ty, Token *start) {
  Node *e = cast_expr(rest, tok);
  add_type(e);
  if (ty->kind == TY_VOID)
    return new_cast(e, ty_void);
  if (is_struct_or_union(ty)) {
    if (!is_compatible(e->ty, ty))
      error_tok(start, "invalid cast to a struct type");
    diag_tok(start, DG_OFF, "pedantic", "cast to a struct or union type");
    return e;
  }
  Type *from = decay_type(e->ty);
  bool to_ptr = ty->kind == TY_PTR, from_ptr = from->kind == TY_PTR;
  if (is_vector(ty) || is_vector(from)) {   // the bits stay
    if (ty->size != from->size || !(is_vector(ty) || is_integer(ty)) || !(is_vector(from) || is_integer(from)))
      error_tok(start, "invalid cast from '%s' to '%s'", type_str(e->ty), type_str(ty));
    return new_cast(e, ty);
  }
  if (ty->kind == TY_ARRAY || ty->kind == TY_VLA || ty->kind == TY_FUNC)
    error_tok(start, "invalid cast to an array or function type");
  if (!(is_numeric(from) || from_ptr) || (to_ptr && !is_integer(from) && !from_ptr) ||
      (from_ptr && (is_flonum(ty) || is_complex(ty))) ||
      (to_ptr && ty->is_nullptr && !(from_ptr && from->is_nullptr) && !is_null_pointer_constant(e)) ||
      (from_ptr && from->is_nullptr && !to_ptr && ty->kind != TY_BOOL))
    error_tok(start, "invalid cast from '%s' to '%s'", type_str(e->ty), type_str(ty));
  return new_cast(e, ty);
}

static Node *new_sizeof_node(Type *ty, Token *tok) {
  return ty->kind == TY_VLA ? size_expr_of(ty, tok) : new_ulong_node(ty->size, tok);
}

// sizeof (void) and sizeof a function are 1, as in GCC.
static void check_sizeof(Type *ty, Token *tok) {
  if (ty->kind == TY_VOID || ty->kind == TY_FUNC)
    diag_tok(tok, DG_OFF, "pedantic", "sizeof applied to '%s'", type_str(ty));
  else
    check_object_type(ty, tok, "sizeof");
}

static Node *sizeof_expr(Node *e, Token *tok) {
  add_type(e);
  if (e->kind == ND_MEMBER && e->member->is_bitfield)
    error_tok(tok, "sizeof applied to a bit-field");
  Type *ty = e->kind == ND_VLA_PTR ? e->var->ty : e->ty;
  check_sizeof(ty, tok);
  return new_sizeof_node(ty, tok);
}

static Node *unary(Token **rest, Token *tok) {
  if (equal(tok, "+")) {
    Node *e = cast_expr(rest, tok->next);
    add_type(e);
    if (is_vector(e->ty))
      return new_cast(e, unqualified(e->ty));
    if (!is_numeric(e->ty))
      error_tok(tok, "'%s' operand of unary +", type_str(e->ty));
    return new_cast(e, promoted_type(value_type(e)));
  }
  if (equal(tok, "-"))
    return new_unary_node(ND_NEG, cast_expr(rest, tok->next), tok);
  if (equal(tok, "&")) {
    Node *e = cast_expr(rest, tok->next);
    add_type(e);
    if (e->kind == ND_MEMBER && e->member->is_bitfield)
      error_tok(tok, "cannot take the address of a bit-field");
    if (e->kind == ND_VLA_PTR) {
      Node *p = dup_node(e);      // its value is the address of the array
      p->ty = pointer_to(e->var->ty);
      return p;
    }
    if (e->kind == ND_CAST && e->ty->kind == TY_VOID && equal(e->tok, "*"))
      return e->lhs;              // &*p with p a void pointer
    if (!is_lvalue(e) && e->ty->kind != TY_FUNC)
      error_tok(tok, "cannot take the address of a value");
    for (Node *b = e;; b = b->lhs) {
      if (b->kind == ND_COMMA && b->is_literal)
        b = b->rhs;
      if (b->kind == ND_VAR && b->var->is_register && !b->var->name[0])
        error_tok(tok, "address of a register compound literal");
      if (b->kind == ND_VAR && b->var->is_register)
        error_tok(tok, "address of the register object '%s'", b->var->name);
      if (b->kind != ND_MEMBER)
        break;
    }
    return new_unary_node(ND_ADDR, e, tok);
  }
  if (equal(tok, "*")) {
    Node *e = cast_expr(rest, tok->next);
    add_type(e);
    if (e->ty->kind == TY_PTR && !e->ty->is_nullptr && e->ty->base->kind == TY_VOID) {
      Node *v = new_node(ND_CAST, tok);   // a void expression
      v->lhs = e;
      v->ty = ty_void;
      return v;
    }
    return new_unary_node(ND_DEREF, e, tok);
  }
  if (equal(tok, "!"))
    return new_unary_node(ND_NOT, cast_expr(rest, tok->next), tok);
  if (equal(tok, "~"))
    return new_unary_node(ND_BITNOT, cast_expr(rest, tok->next), tok);
  if (tok->kind == TK_KEYWORD && (equal(tok, "__real__") || equal(tok, "__real") || equal(tok, "__imag__") || equal(tok, "__imag"))) {
    Node *e = cast_expr(rest, tok->next);
    add_type(e);
    if (!is_numeric(e->ty))
      error_tok(tok, "'%s' operand of %.*s", type_str(e->ty), tok->len, tok->loc);
    return complex_part(e, tok->loc[2] == 'i');
  }
  if (equal(tok, "&&")) {
    // labels as values: &&label
    Node *n = new_node(ND_LABEL_VAL, tok);
    nxw(n)->label = tok_name(tok->next);
    n->ty = pointer_to(ty_void);
    nxw(n)->goto_next = pending_gotos;
    pending_gotos = n;
    *rest = tok->next->next;
    return n;
  }
  if (equal(tok, "++")) {
    Node *e = unary(rest, tok->next);
    return incdec(e, true, false, tok);
  }
  if (equal(tok, "--")) {
    Node *e = unary(rest, tok->next);
    return incdec(e, false, false, tok);
  }
  if (equal(tok, "__extension__"))
    return cast_expr(rest, tok->next);
  if (equal(tok, "sizeof")) {
    if (equal(tok->next, "(") && is_typename(tok->next->next)) {
      Token *t = tok->next->next;
      Node *pre = NULL;
      Attr attr;
      init_attr(&attr);
      Type *ty = type_name_with_size(&t, t, &pre, &attr);
      t = skip(t, ")");
      if (equal(t, "{")) {       // sizeof applied to a compound literal
        if (pre)
          error_tok(tok, "variably modified type in compound literal is not supported");
        Node *e = postfix_rest(rest, t, compound_literal(&t, t, ty, tok, &attr));
        return sizeof_expr(e, tok);
      }
      if (attr.is_constexpr || has_storage_class(&attr))
        error_tok(tok, "a storage class is not allowed in a type name");
      *rest = t;
      check_sizeof(ty, tok);
      return new_comma(pre, new_sizeof_node(ty, tok), tok);
    }
    return sizeof_expr(unary(rest, tok->next), tok);
  }
  if (equal(tok, "_Alignof") || equal(tok, "__alignof__") || equal(tok, "alignof") ||
      equal(tok, "__alignof")) {
    if (equal(tok->next, "(") && is_typename(tok->next->next)) {
      Token *t = tok->next->next;
      Type *ty = type_name(&t, t);
      *rest = skip(t, ")");
      if (ty->kind != TY_VOID && ty->kind != TY_FUNC && !(ty->kind == TY_ARRAY && ty->array_len < 0))
        check_object_type(ty, tok, "alignof");
      return new_ulong_node(ty->align, tok);
    }
    Node *e = unary(rest, tok->next);
    add_type(e);
    Type *ty = e->kind == ND_VLA_PTR ? e->var->ty : e->ty;
    int align = e->kind == ND_VAR ? (int)e->var->align : e->kind == ND_MEMBER ? (int)e->member->align : 0;
    return new_ulong_node(MAX(align, (int)ty->align), tok);
  }
  return postfix(rest, tok);
}

static Member *find_member_direct(Type *ty, Token *name) {
  for (Member *m = ty->members; m; m = m->next)
    if (m->name && m->name->len == name->len && !strncmp(m->name->loc, name->loc, name->len))
      return m;
  return NULL;
}

Node *member_node(Node *base, Member *m, Token *tok) {
  Node *n = new_node(ND_MEMBER, tok);
  n->lhs = base;
  n->member = m;
  // The member has the qualifiers of the object too.
  int q = base->ty->is_const + 2 * base->ty->is_volatile;
  if (q && !m->qualified[q - 1])
    m->qualified[q - 1] = with_quals(m->ty, q & 1, q & 2, false);
  n->ty = q ? m->qualified[q - 1] : m->ty;
  return n;
}

// Find a member by name, looking through anonymous struct/union members.
static Node *member_lookup(Node *node, Token *name) {
  Member *m = find_member_direct(node->ty, name);
  if (m)
    return member_node(node, m, name);
  for (Member *a = node->ty->members; a; a = a->next) {
    if (!a->name && is_struct_or_union(a->ty)) {
      Node *base = member_node(node, a, name);
      Node *r = member_lookup(base, name);
      if (r)
        return r;
    }
  }
  return NULL;
}

static Node *struct_ref(Node *node, Token *name) {
  add_type(node);
  if (!is_struct_or_union(node->ty))
    error_tok(name, "member access on a non struct/union value");
  if (is_incomplete(node->ty))
    error_tok(name, "member access on the incomplete type '%s'", type_str(node->ty));
  Node *m = member_lookup(node, name);
  if (!m)
    error_tok(name, "no member named '%.*s'", name->len, name->loc);
  if (m->member->deprecated)
    warn_deprecated(name, m->member->deprecated);
  return m;
}

static Node *funcall(Token **rest, Token *tok, Node *fn) {
  add_type(fn);
  Type *fty;
  if (fn->ty->kind == TY_FUNC)
    fty = fn->ty;
  else if (fn->ty->kind == TY_PTR && fn->ty->base->kind == TY_FUNC)
    fty = fn->ty->base;
  else
    error_tok(tok, "called object is not a function");
  if (fty->return_ty->kind != TY_VOID && is_incomplete(fty->return_ty))
    error_tok(tok, "call of a function that returns the incomplete type '%s'", type_str(fty->return_ty));

  Token *start = tok;
  tok = tok->next;
  Node head = {0};
  Node *cur = &head;
  Type *param = fty->params;
  int nargs = 0;
  while (!equal(tok, ")")) {
    if (nargs > 0)
      tok = skip(tok, ",");
    Token *at = tok;
    Node *arg = assign(&tok, tok);
    add_type(arg);
    nargs++;
    if (arg->ty->kind == TY_VOID)
      error_tok(at, "a void expression has no value to pass");
    if (param && !fty->is_oldstyle) {
      check_conversion(arg, param, at, "argument");
      if (!is_struct_or_union(param))
        arg = new_cast(arg, param);
      param = param->next;
    } else if (arg->ty->kind == TY_FLOAT || (arg->ty->kind == TY_HALF && tx(arg->ty)->half == HALF_FP16)) {
      arg = new_cast(arg, ty_double);
    } else if (is_integer(arg->ty) && !is_bitint(arg->ty)) {
      arg = new_cast(arg, promoted_type(value_type(arg)));
    }
    cur = cur->next = arg;
  }
  if (!fty->is_oldstyle && !fty->is_variadic) {
    int want = 0;
    for (Type *p = fty->params; p; p = p->next)
      want++;
    if (nargs < want)
      error_tok(start, "too few arguments to function call");
    if (nargs > want)
      error_tok(start, "too many arguments to function call");
  }
  *rest = skip(tok, ")");

  // The accessors of <complex.h> need no call (7.1.4 reserves their names).
  if (nargs == 1 && is_complex(head.next->ty) && fn->kind == ND_VAR && fn->var->is_function &&
      !fn->var->is_static && !fn->var->is_definition) {
    Node *n = complex_function(fn->var->name, &head.next, 1, start);
    if (n && is_compatible(n->ty, fty->return_ty))
      return n;
  }

  Node *n = new_node(ND_FUNCALL, start);
  n->lhs = fn;
  n->func_ty = fty;
  n->args = head.next;
  n->ty = fty->return_ty;
  if (is_struct_or_union(fty->return_ty) || is_complex(fty->return_ty))
    n->ret_buffer = new_lvar("", fty->return_ty, start);
  return n;
}

// a[i], where either may be the array; an element of a vector.
static Node *subscript(Node *a, Node *i, Token *tok) {
  add_type(a);
  add_type(i);
  if (!is_vector(a->ty) && !is_vector(i->ty))
    return new_unary_node(ND_DEREF, new_binary(ND_ADD, a, i, tok), tok);
  return vector_element(a, i, tok);
}

Node *vector_element(Node *a, Node *i, Token *tok) {
  if (!is_vector(a->ty)) {
    Node *t = a;
    a = i;
    i = t;
  }
  if (!is_vector(a->ty) || !is_integer(i->ty))
    error_tok(tok, "the index of a vector element is not an integer");
  Node *n = new_node(ND_VELEM, tok);
  n->lhs = a;
  n->rhs = new_cast(i, ty_intptr);
  if (is_const_node(i)) {
    n->rhs = new_int_node(eval(i), ty_intptr, tok);
    if (n->rhs->val < 0 || n->rhs->val >= a->ty->array_len)
      diag_tok(tok, DG_WARN, "array-bounds", "the index of a vector element is out of range");
  }
  n->ty = with_quals(a->ty->base, a->ty->is_const, a->ty->is_volatile, false);
  return n;
}

static Node *postfix_rest(Token **rest, Token *tok, Node *node) {
  for (;;) {
    if (equal(tok, "(")) {
      node = funcall(&tok, tok, node);
    } else if (equal(tok, "[")) {
      Token *t = tok;
      Node *idx = expr(&tok, tok->next);
      tok = skip(tok, "]");
      node = subscript(node, idx, t);
    } else if (equal(tok, ".")) {
      node = struct_ref(node, tok->next);
      tok = tok->next->next;
    } else if (equal(tok, "->")) {
      node = new_unary_node(ND_DEREF, node, tok);
      node = struct_ref(node, tok->next);
      tok = tok->next->next;
    } else if (equal(tok, "++")) {
      node = incdec(node, true, true, tok);
      tok = tok->next;
    } else if (equal(tok, "--")) {
      node = incdec(node, false, true, tok);
      tok = tok->next;
    } else {
      *rest = tok;
      return node;
    }
  }
}

static Node *postfix(Token **rest, Token *tok) {
  Node *node = primary(&tok, tok);
  return postfix_rest(rest, tok, node);
}

Node *string_node(Token *tok) {
  Obj *o = new_anon_gvar(tok->ty, tok);
  o->init_data = xcalloc(tok->ty->size ? tok->ty->size : 1, 1);
  memcpy(o->init_data, tok->str, tok->ty->size);
  o->is_string = true;
  return new_var_node(o, tok);
}

// The string s as an array of elem, like that of a literal.
Obj *string_object(char *s, Type *elem, Token *tok) {
  int n = strlen(s) + 1;
  Obj *o = new_anon_gvar(array_of(elem, n), tok);
  o->init_data = xcalloc(n, 1);
  memcpy(o->init_data, s, n);
  o->is_string = true;
  return o;
}

static Node *func_name_node(Token *tok) {
  if (!cur_fn)
    error_tok(tok, "__func__ used outside of a function");
  if (!cur_func_str) {
    cur_func_str = string_object(cur_fn->name, ty_char, tok);
  }
  return new_var_node(cur_func_str, tok);
}

static Node *compound_literal(Token **rest, Token *tok, Type *ty, Token *start, Attr *attr) {
  if (attr->is_typedef || attr->is_extern || attr->is_auto)
    error_tok(start, "a compound literal allows only constexpr, register, static and thread_local");
  if (attr->is_tls && cur_fn && !attr->is_static)
    error_tok(start, "a thread_local compound literal in a function must be static");
  if (attr->is_register && !cur_fn)
    error_tok(start, "'register' at file scope");
  if (ty->kind == TY_VOID || ty->kind == TY_FUNC || (is_incomplete(ty) && ty->kind != TY_ARRAY))
    error_tok(start, "compound literal of type '%s'", type_str(ty));
  if (attr->is_constexpr)
    ty = check_constexpr_decl(attr, ty, start, true);
  // A constexpr literal can always be static: it does not change.
  if (!cur_fn || attr->is_static || attr->is_constexpr || in_static_init) {
    Obj *o = new_anon_gvar(ty, start);
    o->is_literal = true;
    o->is_auto_literal = cur_fn && !attr->is_static;
    o->is_tls = attr->is_tls;
    if (attr->is_constexpr)
      constexpr_register(o);
    global_init(o, rest, tok);
    add_ref(o);
    return new_var_node(o, start);
  }
  Obj *o = new_lvar("", ty, start);
  o->is_register = attr->is_register;
  Node *init = lvar_init_expr(o, rest, tok);
  Node *n = new_comma(init, var_ref(o, start), start);
  n->is_literal = true;
  return n;
}

Node *generic_selection(Token **rest, Token *tok) {
  Token *start = tok;
  tok = skip(tok->next, "(");
  Node *ctrl = assign(&tok, tok);
  add_type(ctrl);
  // Lvalue conversion: arrays and functions decay, qualifiers are dropped (C11 6.5.1.1p2).
  Type *ct = unqualified(decay_type(ctrl->ty));
  Node *sel = NULL, *def = NULL;
  Type *seen = NULL;      // association types so far (copies, via next)
  while (equal(tok, ",")) {
    tok = tok->next;
    if (equal(tok, "default")) {
      if (def)
        error_tok(tok, "duplicate default association in _Generic");
      tok = skip(tok->next, ":");
      Node *e = assign(&tok, tok);
      def = e;
    } else {
      Token *at = tok;
      Type *t = type_name(&tok, tok);
      if (t->kind == TY_FUNC || is_vm_type(t) || (is_incomplete(t) && t->kind != TY_VOID))
        error_tok(at, "_Generic association with the type '%s'", type_str(t));
      for (Type *s = seen; s; s = s->next)
        if (is_compatible(s, t) && same_quals(s, t))
          error_tok(at, "_Generic has two associations compatible with '%s'", type_str(t));
      Type *copy = copy_type(t);
      copy->next = seen;
      seen = copy;
      tok = skip(tok, ":");
      Node *e = assign(&tok, tok);
      // The controlling type is unqualified after lvalue conversion, so an
      // association type with top-level qualifiers never matches it.
      if (!sel && !t->is_const && !t->is_volatile && !t->is_atomic && is_compatible(t, ct))
        sel = e;
    }
  }
  tok = skip(tok, ")");
  *rest = tok;
  if (!sel)
    sel = def;
  if (!sel)
    error_tok(start, "no matching association in _Generic");
  return sel;
}

static Node *eh_syntax_expr(Token **rest, Token *tok);

static Node *primary(Token **rest, Token *tok) {
  if (opt_eh_syntax) {
    Node *n = eh_syntax_expr(rest, tok);
    if (n)
      return n;
  }
  if (tok->kind == TK_EMBED)
    embed_first(tok);
  if (equal(tok, "(") && equal(tok->next, "{")) {
    // GNU statement expression
    Token *t = tok->next;
    Node *blk = compound_stmt(&t, t);
    Node *n = new_node(ND_STMT_EXPR, tok);
    n->body = blk;
    Node *last = NULL;
    for (Node *s = blk->body; s; s = s->next)
      last = s;
    if (!cur_fn)
      error_tok(tok, "statement expression outside of a function");
    n->ty = (last && last->kind == ND_EXPR_STMT) ? last->lhs->ty : ty_void;
    *rest = skip(t, ")");
    return n;
  }
  if (equal(tok, "(")) {
    Node *n = expr(&tok, tok->next);
    *rest = skip(tok, ")");
    return n;
  }
  if (tok->kind == TK_STR) {
    Token *s = concat_strings(rest, tok);
    return string_node(s);
  }
  if (tok->kind == TK_NUM) {
    Node *n;
    Type *part = is_complex(tok->ty) ? tok->ty->base : tok->ty;
    if (is_flonum(part))
      n = new_float_node(token_fval(tok), part, tok);
    else
      n = new_int_node(tok->val, part, tok);
    SET_X(nx, n, wide, tok->wide);
    if (is_complex(tok->ty))   // 1.0i
      n = new_complex_node(is_flonum(part) ? new_float_node(0, part, tok) : new_int_node(0, part, tok), n, tok);
    *rest = tok->next;
    return n;
  }
  if (tok->kind == TK_IDENT || tok->kind == TK_KEYWORD) {
    if (equal(tok, "_Generic"))
      return generic_selection(rest, tok);
    if (tok->kind == TK_KEYWORD) {
      if (equal(tok, "true") || equal(tok, "false")) {
        *rest = tok->next;
        return new_int_node(equal(tok, "true"), ty_bool, tok);
      }
      if (equal(tok, "nullptr")) {
        *rest = tok->next;
        return new_int_node(0, ty_nullptr, tok);
      }
    }
    if (equal(tok, "__func__") || equal(tok, "__FUNCTION__") || equal(tok, "__PRETTY_FUNCTION__")) {
      *rest = tok->next;
      return func_name_node(tok);
    }
    if (startswith(format("%.*s", tok->len, tok->loc), "__builtin_") ||
        startswith(format("%.*s", tok->len, tok->loc), "__atomic_") ||
        startswith(format("%.*s", tok->len, tok->loc), "__sync_") ||
        startswith(format("%.*s", tok->len, tok->loc), "__c11_")) {
      Node *b = builtin_expr(rest, tok);
      if (b)
        return b;
    }
    VarScope *vs = find_var(tok);
    if (!vs) {
      if (equal(tok->next, "(") && tok->kind == TK_IDENT) {
        Obj *fn = implicit_function(tok);
        *rest = tok->next;
        add_ref(fn);
        return new_var_node(fn, tok);
      }
      error_tok(tok, "undefined variable '%.*s'", tok->len, tok->loc);
    }
    *rest = tok->next;
    if (vs->is_enum) {
      if (vs->deprecated)
        warn_deprecated(tok, vs->deprecated);
      return new_int_node(vs->enum_val, vs->enum_ty, tok);
    }
    if (vs->var) {
      if (vs->var->deprecated)
        warn_deprecated(tok, vs->var->deprecated);
      if (is_stack_pointer(vs->var))
        return read_stack_pointer(vs->var, tok);
      add_ref(vs->var);
      return var_ref(vs->var, tok);
    }
    if (vs->is_pending)
      error_tok(tok, "'%.*s' is used in its own initializer, which gives it its type", tok->len, tok->loc);
    error_tok(tok, "'%.*s' is a type name, not an expression", tok->len, tok->loc);
  }
  error_tok(tok, "expected an expression");
}

//
// Builtins
//

// Parse "( arg, ... )" at open into argv (at most max kept); returns the count.
Node *builtin_arg(Token **rest, Token *tok) {
  Node *e = assign(rest, tok);
  add_type(e);
  return e;
}

Type *builtin_type_arg(Token **rest, Token *tok) { return type_name(rest, tok); }

static int parse_args(Token **rest, Token *open, Node **argv, int max) {
  Token *tok = skip(open, "(");
  int n = 0;
  while (!equal(tok, ")")) {
    if (n > 0)
      tok = skip(tok, ",");
    Node *e = assign(&tok, tok);
    add_type(e);
    if (n < max)
      argv[n] = e;
    n++;
  }
  *rest = tok->next;
  return n;
}

// The va_list object address as needed by ND_VA_* (pointer to the list).
static Node *va_list_addr(Node *ap, Token *tok) {
  add_type(ap);
  if (ap->ty->kind == TY_ARRAY)
    return new_cast(new_unary_node(ND_ADDR, ap, tok), pointer_to(ap->ty->base));
  if (ap->ty->kind == TY_PTR && !target.ms_abi)
    return ap;
  return new_unary_node(ND_ADDR, ap, tok);   // ms_abi: va_list is char *, pass its address
}

static Type *mk_fn(Type *ret, Type **ps, int n, bool variadic) {
  Type *f = func_type(ret);
  Type head = {0};
  Type *cur = &head;
  for (int i = 0; i < n; i++) {
    Type *p = copy_type(ps[i]);
    p->origin = NULL;
    p->next = NULL;
    cur = cur->next = p;
  }
  f->params = head.next;
  f->is_variadic = variadic;
  return f;
}

// Library function that __builtin_NAME forwards to, or NULL.
static char *lib_builtin_name(char *nm) {
  static char *names[] = {"fabs", "fabsf", "fabsl", "copysign", "copysignf", "copysignl",
                          "sqrt", "sqrtf", "memcpy", "memmove", "memset", "memcmp", "strlen",
                          "strcmp", "strncmp", "strcpy", "strchr", "memchr", "abort", "exit", "malloc",
                          "free", "abs", "labs", "llabs", NULL};
  if (!startswith(nm, "__builtin_"))
    return NULL;
  for (int i = 0; names[i]; i++)
    if (!strcmp(nm + 10, names[i]))
      return names[i];
  return math_function(nm + 10) ? nm + 10 : NULL;
}

static Type *lib_type(char *name) {
  Type *cvoid = with_quals(ty_void, true, false, false);
  Type *cchar = with_quals(ty_char, true, false, false);
  Type *vp = pointer_to(ty_void);
  Type *cvp = pointer_to(cvoid);
  Type *cp = pointer_to(cchar);
  Type *sz = ty_uintptr;
  Type *ps[3];
  int args = math_function(name);
  if (args) {
    char last = name[strlen(name) - 1];
    Type *t = math_function(xstrndup(name, strlen(name) - 1)) != args ? ty_double : last == 'f' ? ty_float : ty_ldouble;
    ps[0] = ps[1] = ps[2] = t;
    return mk_fn(t, ps, args, false);
  }
  if (!strcmp(name, "fabs") || !strcmp(name, "sqrt"))
    { ps[0] = ty_double; return mk_fn(ty_double, ps, 1, false); }
  if (!strcmp(name, "fabsf") || !strcmp(name, "sqrtf"))
    { ps[0] = ty_float; return mk_fn(ty_float, ps, 1, false); }
  if (!strcmp(name, "fabsl"))
    { ps[0] = ty_ldouble; return mk_fn(ty_ldouble, ps, 1, false); }
  if (!strcmp(name, "copysign"))
    { ps[0] = ps[1] = ty_double; return mk_fn(ty_double, ps, 2, false); }
  if (!strcmp(name, "copysignf"))
    { ps[0] = ps[1] = ty_float; return mk_fn(ty_float, ps, 2, false); }
  if (!strcmp(name, "copysignl"))
    { ps[0] = ps[1] = ty_ldouble; return mk_fn(ty_ldouble, ps, 2, false); }
  if (!strcmp(name, "memcpy") || !strcmp(name, "memmove"))
    { ps[0] = vp; ps[1] = cvp; ps[2] = sz; return mk_fn(vp, ps, 3, false); }
  if (!strcmp(name, "memset"))
    { ps[0] = vp; ps[1] = ty_int; ps[2] = sz; return mk_fn(vp, ps, 3, false); }
  if (!strcmp(name, "memchr"))
    { ps[0] = cvp; ps[1] = ty_int; ps[2] = sz; return mk_fn(vp, ps, 3, false); }
  if (!strcmp(name, "memcmp"))
    { ps[0] = cvp; ps[1] = cvp; ps[2] = sz; return mk_fn(ty_int, ps, 3, false); }
  if (!strcmp(name, "strlen"))
    { ps[0] = cp; return mk_fn(sz, ps, 1, false); }
  if (!strcmp(name, "strcmp"))
    { ps[0] = cp; ps[1] = cp; return mk_fn(ty_int, ps, 2, false); }
  if (!strcmp(name, "strncmp"))
    { ps[0] = cp; ps[1] = cp; ps[2] = sz; return mk_fn(ty_int, ps, 3, false); }
  if (!strcmp(name, "strcpy"))
    { ps[0] = pointer_to(ty_char); ps[1] = cp; return mk_fn(pointer_to(ty_char), ps, 2, false); }
  if (!strcmp(name, "strchr"))
    { ps[0] = cp; ps[1] = ty_int; return mk_fn(pointer_to(ty_char), ps, 2, false); }
  if (!strcmp(name, "memchr"))
    { ps[0] = cvp; ps[1] = ty_int; ps[2] = sz; return mk_fn(vp, ps, 3, false); }
  if (!strcmp(name, "abort"))
    return mk_fn(ty_void, ps, 0, false);
  if (!strcmp(name, "exit"))
    { ps[0] = ty_int; return mk_fn(ty_void, ps, 1, false); }
  if (!strcmp(name, "malloc"))
    { ps[0] = sz; return mk_fn(vp, ps, 1, false); }
  if (!strcmp(name, "free"))
    { ps[0] = vp; return mk_fn(ty_void, ps, 1, false); }
  if (!strcmp(name, "abs"))
    { ps[0] = ty_int; return mk_fn(ty_int, ps, 1, false); }
  if (!strcmp(name, "labs"))
    { ps[0] = ty_long; return mk_fn(ty_long, ps, 1, false); }
  { ps[0] = ty_llong; return mk_fn(ty_llong, ps, 1, false); }   // llabs
}

// Evaluate x once into a temporary. *pre assigns it; *ref reads it back.
static void float_arg(Node *x, Token *tok, Node **pre, Node **ref) {
  add_type(x);
  if (is_complex(x->ty))
    error_tok(tok, "a real argument is needed, not '%s'", type_str(x->ty));
  if (!is_flonum(x->ty))
    x = new_cast(x, ty_double);
  Obj *t = new_lvar("", x->ty, tok);
  *pre = assign_to(var_ref(t, tok), x, tok);
  *ref = var_ref(t, tok);
}

static Node *fp_const(long double v, Type *ty, Token *tok) {
  return new_float_node(v, ty, tok);
}

static Node *fp_cmp(NodeKind k, Node *a, Node *b, Token *tok) {
  return new_binary(k, a, b, tok);
}

static Node *fp_isnan(Node *v, Token *tok) {
  return fp_cmp(ND_NE, dup_node(v), dup_node(v), tok);
}

static Node *fp_isinf(Node *v, Token *tok) {
  Node *pos = fp_cmp(ND_EQ, dup_node(v), fp_const(INFINITY, ty_double, tok), tok);
  Node *neg = fp_cmp(ND_EQ, dup_node(v), fp_const(-INFINITY, ty_double, tok), tok);
  return new_binary(ND_LOGOR, pos, neg, tok);
}

static Node *fp_isfinite(Node *v, Token *tok) {
  Node *d1 = new_binary(ND_SUB, dup_node(v), dup_node(v), tok);
  Node *d2 = new_binary(ND_SUB, dup_node(v), dup_node(v), tok);
  return fp_cmp(ND_EQ, d1, d2, tok);
}

static Node *fp_isnormal(Node *v, Token *tok) {
  long double minv = v->ty->kind == TY_HALF ? half_value(0x400) : v->ty->kind == TY_FLOAT ? FLT_MIN
                   : v->ty->kind == TY_DOUBLE ? DBL_MIN : LDBL_MIN;
  Node *zero = new_int_node(0, ty_int, tok);
  Node *neg = new_binary(ND_SUB, zero, dup_node(v), tok);
  Node *lt0 = fp_cmp(ND_LT, dup_node(v), new_int_node(0, ty_int, tok), tok);
  Node *absv = new_node(ND_COND, tok);
  nxw(absv)->cond = lt0;
  nxw(absv)->then = neg;
  nxw(absv)->els = dup_node(v);
  add_type(absv);
  Node *big = fp_cmp(ND_LE, fp_const(minv, v->ty, tok), absv, tok);
  return new_binary(ND_LOGAND, big, fp_isfinite(v, tok), tok);
}

// Sign bit of a floating value, read from its representation.
static Node *fp_signbit(Node *v, Token *tok) {
  Node *addr = new_unary_node(ND_ADDR, dup_node(v), tok);
  Node *res;
  if (v->ty->kind == TY_HALF) {
    Node *p = new_cast(addr, pointer_to(ty_ushort));
    res = new_binary(ND_SHR, new_unary_node(ND_DEREF, p, tok), new_int_node(15, ty_int, tok), tok);
  } else if (v->ty->kind == TY_FLOAT) {
    Node *p = new_cast(addr, pointer_to(ty_uint));
    res = new_binary(ND_SHR, new_unary_node(ND_DEREF, p, tok), new_int_node(31, ty_int, tok), tok);
  } else if (v->ty->kind == TY_DOUBLE || (v->ty->kind == TY_LDOUBLE && target.long_double_is_double)) {
    Node *p = new_cast(addr, pointer_to(ty_uintptr));
    res = new_binary(ND_SHR, new_unary_node(ND_DEREF, p, tok), new_int_node(63, ty_int, tok), tok);
  } else {
    int byte = target.long_double_is_quad ? 15 : 9;
    Node *p = new_cast(addr, pointer_to(ty_uchar));
    Node *q = new_binary(ND_ADD, p, new_int_node(byte, ty_int, tok), tok);
    res = new_binary(ND_SHR, new_unary_node(ND_DEREF, q, tok), new_int_node(7, ty_int, tok), tok);
  }
  return new_cast(res, ty_int);
}

static Type *unqual_pointee(Node *p, Token *tok) {
  add_type(p);
  if (p->ty->kind != TY_PTR && p->ty->kind != TY_ARRAY)
    error_tok(tok, "atomic operation needs a pointer");
  Type *base = p->ty->base;
  int sz = base->size;
  if (sz != 1 && sz != 2 && sz != 4 && sz != 8)
    error_tok(tok, "unsupported size for atomic operation");
  return unqualified(base);
}

// Operation of an RMW builtin. Match the operation word right after the
// prefix so that "__sync_fetch_and_xor" is XOR, not AND.
static AtomicOp atomic_rmw_op(char *name) {
  char *s = name;
  if (startswith(s, "__sync_fetch_and_"))
    s += 17;
  else if (startswith(s, "__atomic_fetch_"))
    s += 15;
  else if (startswith(s, "__c11_atomic_fetch_"))
    s += 19;
  else if (startswith(s, "__sync_"))       // __sync_OP_and_fetch
    s += 7;
  else if (startswith(s, "__c11_atomic_"))
    s += 13;
  else if (startswith(s, "__atomic_"))     // __atomic_OP_fetch
    s += 9;
  if (startswith(s, "add"))
    return AT_ADD;
  if (startswith(s, "sub"))
    return AT_SUB;
  if (startswith(s, "nand"))
    return AT_NAND;
  if (startswith(s, "and"))
    return AT_AND;
  if (startswith(s, "xor"))
    return AT_XOR;
  if (startswith(s, "or"))
    return AT_OR;
  unreachable();
}

static Node *atomic_node(NodeKind k, Node *lhs, Node *rhs, Token *tok, Type *ty) {
  Node *n = new_node(k, tok);
  n->lhs = lhs;
  n->rhs = rhs;
  n->ty = ty;
  return n;
}

// Lower the __atomic_*, __sync_* and __c11_atomic_* builtins. nm is the full name.
// __builtin_clzg(x[, zero]), __builtin_ctzg(x[, zero]) and __builtin_popcountg(x):
// x of any unsigned integer type, not promoted; `zero` is the result for 0.
// Computed from the 64-bit pieces of x.
static Node *generic_bit_count(char *nm, Node **a, int n, Token *tok) {
  bool pop = !strcmp(nm, "__builtin_popcountg"), clz = !strcmp(nm, "__builtin_clzg");
  if (n < 1 || n > (pop ? 1 : 2))
    error_tok(tok, "wrong number of arguments to %s", nm);
  add_type(a[0]);
  Type *ty = unqualified(a[0]->ty);
  if (!is_integer(ty) || !ty->is_unsigned || is_bool_type(ty) || ty->kind == TY_ENUM)
    error_tok(tok, "the argument of %s needs an unsigned integer type", nm);
  int width = is_bitint(ty) ? ty->bit_width : ty->size * 8;
  int pieces = (width + 63) / 64;
  Obj *x = new_lvar("", ty, tok);
  Node *pre = new_binary(ND_ASSIGN, new_var_node(x, tok), a[0], tok);
  Node *res;
  if (n == 2) {
    Obj *zero = new_lvar("", ty_int, tok);
    pre = new_comma(pre, new_binary(ND_ASSIGN, new_var_node(zero, tok), new_cast(a[1], ty_int), tok), tok);
    res = new_var_node(zero, tok);
  } else {
    res = new_int_node(pop ? 0 : width, ty_int, tok);
  }
  // The piece that decides comes last, so that its test is outermost.
  for (int i = 0; i < pieces; i++) {
    int k = clz ? i : pieces - 1 - i;
    Node *v[2];
    for (int j = 0; j < 2; j++) {
      v[j] = new_var_node(x, tok);
      if (k)
        v[j] = new_binary(ND_SHR, v[j], new_int_node(64 * k, ty_int, tok), tok);
      v[j] = new_cast(v[j], ty_uintptr);
    }
    Node *count = new_node(ND_BUILTIN, tok);
    count->builtin = pop ? BI_POPCOUNT : clz ? BI_CLZ : BI_CTZ;
    count->lhs = v[0];
    count->ty = ty_int;
    if (pop) {
      res = new_binary(ND_ADD, res, count, tok);
      continue;
    }
    int add = clz ? width - 64 * (k + 1) : 64 * k;
    Node *c = new_node(ND_COND, tok);
    nxw(c)->cond = v[1];
    nxw(c)->then = add ? new_binary(ND_ADD, count, new_int_node(add, ty_int, tok), tok) : count;
    nxw(c)->els = res;
    res = c;
  }
  add_type(res);
  return new_comma(pre, res, tok);
}

static Node *atomic_builtin(Token **rest, Token *tok, char *nm, Node **a, int n) {
  char *b = nm;
  (void)rest;
  if (!startswith(b, "__atomic_") && !startswith(b, "__sync_") && !startswith(b, "__c11_"))
    return NULL;
  if (!strcmp(b, "__atomic_thread_fence") || !strcmp(b, "__atomic_signal_fence") ||
      !strcmp(b, "__sync_synchronize") || !strcmp(b, "__c11_atomic_thread_fence") ||
      !strcmp(b, "__c11_atomic_signal_fence")) {
    Node *f = new_node(ND_FENCE, tok);
    f->ty = ty_void;
    return f;
  }
  if (!strcmp(b, "__atomic_always_lock_free") || !strcmp(b, "__atomic_is_lock_free") ||
      !strcmp(b, "__c11_atomic_is_lock_free")) {
    int64_t size = eval(a[0]);
    return new_int_node(size == 1 || size == 2 || size == 4 || size == 8, ty_int, tok);
  }
  if (n < 1)
    error_tok(tok, "too few arguments to %s", nm);
  Node *p = a[0];
  Type *pt = unqual_pointee(p, tok);
  if ((pt->kind == TY_STRUCT || pt->kind == TY_UNION) &&
      (!strcmp(b, "__atomic_load") || !strcmp(b, "__atomic_store") || !strcmp(b, "__atomic_exchange") ||
       !strcmp(b, "__atomic_compare_exchange"))) {
    // As an integer of the same size.
    pt = pt->size == 1 ? ty_uchar : pt->size == 2 ? ty_ushort : pt->size == 4 ? ty_uint : ty_ullong;
    int nptrs = !strcmp(b, "__atomic_exchange") || !strcmp(b, "__atomic_compare_exchange") ? 3 : 2;
    for (int i = 0; i < nptrs && i < n; i++)
      a[i] = new_cast(a[i], pointer_to(pt));
    p = a[0];
  }
  Node *pv = p;

  if (!strcmp(b, "__atomic_load_n") || !strcmp(b, "__c11_atomic_load")) {
    return atomic_node(ND_ATOMIC_LOAD, pv, NULL, tok, pt);
  }
  if (!strcmp(b, "__atomic_load")) {
    Node *ld = atomic_node(ND_ATOMIC_LOAD, pv, NULL, tok, pt);
    Node *dst = new_unary_node(ND_DEREF, a[1], tok);
    return new_cast(assign_to(dst, ld, tok), ty_void);
  }
  if (!strcmp(b, "__atomic_store_n") || !strcmp(b, "__c11_atomic_store")) {
    Node *s = atomic_node(ND_ATOMIC_STORE, pv, new_cast(a[1], pt), tok, ty_void);
    return s;
  }
  if (!strcmp(b, "__atomic_store")) {
    Node *s = atomic_node(ND_ATOMIC_STORE, pv, new_cast(new_unary_node(ND_DEREF, a[1], tok), pt), tok, ty_void);
    return s;
  }
  if (!strcmp(b, "__atomic_exchange_n") || !strcmp(b, "__c11_atomic_exchange")) {
    return atomic_node(ND_EXCH, pv, new_cast(a[1], pt), tok, pt);
  }
  if (!strcmp(b, "__atomic_exchange")) {
    Node *ex = atomic_node(ND_EXCH, pv, new_cast(new_unary_node(ND_DEREF, a[1], tok), pt), tok, pt);
    Node *dst = new_unary_node(ND_DEREF, a[2], tok);
    return new_cast(assign_to(dst, ex, tok), ty_void);
  }
  if (!strcmp(b, "__atomic_compare_exchange_n") || !strcmp(b, "__atomic_compare_exchange") ||
      !strcmp(b, "__c11_atomic_compare_exchange_strong") ||
      !strcmp(b, "__c11_atomic_compare_exchange_weak")) {
    Node *cas = new_node(ND_CAS, tok);
    nxw(cas)->cas_addr = pv;
    nxw(cas)->cas_old = a[1];
    bool by_ptr = !strcmp(b, "__atomic_compare_exchange");
    nxw(cas)->cas_new = new_cast(by_ptr ? new_unary_node(ND_DEREF, a[2], tok) : a[2], pt);
    cas->ty = ty_bool;
    return cas;
  }
  if (!strcmp(b, "__sync_bool_compare_and_swap") || !strcmp(b, "__sync_val_compare_and_swap")) {
    Obj *tmp = new_lvar("", pt, tok);
    Node *save = assign_to(var_ref(tmp, tok), new_cast(a[1], pt), tok);
    Node *cas = new_node(ND_CAS, tok);
    nxw(cas)->cas_addr = pv;
    nxw(cas)->cas_old = new_unary_node(ND_ADDR, var_ref(tmp, tok), tok);
    nxw(cas)->cas_new = new_cast(a[2], pt);
    cas->ty = ty_bool;
    if (b[7] == 'b')
      return new_comma(save, cas, tok);
    return new_comma(save, new_comma(cas, var_ref(tmp, tok), tok), tok);
  }
  if (!strcmp(b, "__sync_lock_test_and_set"))
    return atomic_node(ND_EXCH, pv, new_cast(a[1], pt), tok, pt);
  if (!strcmp(b, "__sync_lock_release") || !strcmp(b, "__atomic_clear")) {
    Node *zero = new_int_node(0, ty_int, tok);
    return atomic_node(ND_ATOMIC_STORE, pv, new_cast(zero, pt), tok, ty_void);
  }
  if (!strcmp(b, "__atomic_test_and_set")) {
    Node *ex = atomic_node(ND_EXCH, pv, new_cast(new_int_node(1, ty_int, tok), ty_uchar), tok, ty_uchar);
    Node *ne = new_binary(ND_NE, ex, new_int_node(0, ty_int, tok), tok);
    return new_cast(ne, ty_bool);
  }
  if (!strcmp(b, "__c11_atomic_init")) {
    Node *dst = new_unary_node(ND_DEREF, p, tok);
    return assign_to(dst, a[1], tok);
  }

  // read-modify-write: __atomic_fetch_OP, __atomic_OP_fetch, __sync_*, __c11_atomic_fetch_OP
  bool fetch_first;
  char *op;
  if (startswith(b, "__atomic_fetch_") || startswith(b, "__sync_fetch_and_") ||
      startswith(b, "__c11_atomic_fetch_")) {
    fetch_first = true;
  } else if (startswith(b, "__atomic_") || startswith(b, "__sync_") || startswith(b, "__c11_")) {
    fetch_first = false;
  } else {
    return NULL;
  }
  op = b;
  if (!strstr(op, "_fetch") && !strstr(op, "_and_fetch") && !strstr(op, "_or_fetch") &&
      !strstr(op, "_xor_fetch") && !strstr(op, "_sub_fetch") && !strstr(op, "_add_fetch") &&
      !strstr(op, "_nand_fetch") && !strstr(op, "fetch_"))
    return NULL;
  Node *r = atomic_node(ND_ATOMIC_RMW, pv, new_cast(a[1], pt), tok, pt);
  nxw(r)->atomic_op = atomic_rmw_op(op);
  r->atomic_fetch_first = fetch_first;
  return r;
}

// *(T *)__emutls_get_address(&var): one access to a thread-local variable
// under emulated TLS. `var` itself becomes the control block at the end of
// parse() (lower_emutls).
static Node *emutls_ref(Obj *var, Token *tok) {
  char *ln = "__emutls_get_address";
  Obj *fn = find_global_obj(ln);
  if (!fn) {
    Token *t = arena_alloc(sizeof(Token));
    *t = *tok;
    t->loc = ln;
    t->len = strlen(ln);
    Type *vp = pointer_to(ty_void);
    fn = declare_global(t, mk_fn(vp, (Type *[]){vp}, 1, false), NULL, false);
  }
  add_ref(fn);

  Node *v = new_node(ND_VAR, tok);
  v->var = var;
  v->ty = var->ty;
  Node *f = new_node(ND_VAR, tok);
  f->var = fn;
  f->ty = fn->ty;

  Node *call = new_node(ND_FUNCALL, tok);
  call->lhs = f;
  call->func_ty = fn->ty;
  call->args = new_cast(new_unary_node(ND_ADDR, v, tok), pointer_to(ty_void));
  call->ty = fn->ty->return_ty;
  return new_unary_node(ND_DEREF, new_cast(call, pointer_to(var->ty)), tok);
}

// A __declspec(dllimport) variable x lives behind the import address table:
// every use is *__imp_x, where `T *__imp_x` is an extern the linker resolves
// to x's IAT slot.
static Node *imp_ref(Obj *var, Token *tok) {
  char *nm = format("__imp_%s", var->asm_name ? var->asm_name : var->name);
  Obj *imp = find_global_obj(nm);
  if (!imp) {
    imp = new_obj(nm, pointer_to(var->ty), tok);
    imp->is_extern = true;
    imp->is_static = false;
    add_global(imp);
  }
  add_ref(imp);
  Node *v = new_node(ND_VAR, tok);
  v->var = imp;
  v->ty = imp->ty;
  return new_unary_node(ND_DEREF, v, tok);
}

static Type *unqual_target(Node *p, Token *tok) {
  add_type(p);
  if (p->ty->kind != TY_PTR && p->ty->kind != TY_ARRAY)
    error_tok(tok, "the result argument of an overflow builtin must be a pointer");
  return p->ty->base;
}

// __builtin_{add,sub,mul}_overflow with a _BitInt operand or result: the exact
// result r is computed in a signed _BitInt type that holds it and every value
// of *p; there is an overflow if *p, set to it, differs from it.
static Node *bitint_overflow(NodeKind op, Node *x, Node *y, Node *p, Token *tok) {
  Type *target_ty = unqual_target(p, tok);
  if (!is_integer(x->ty) || !is_integer(y->ty) || !is_integer(target_ty))
    error_tok(tok, "overflow builtin with a non-integer operand");
  int wx = int_width(x->ty) + 1, wy = int_width(y->ty) + 1;
  int w = MAX(op == ND_MUL ? wx + wy : MAX(wx, wy) + 1, int_width(target_ty) + 1);
  Type *ty = bitint_type(w, false);
  Obj *exact = new_lvar("", ty, tok), *ptr = new_lvar("", pointer_to(target_ty), tok);
  Node *set_ptr = assign_to(var_ref(ptr, tok), p, tok);
  Node *r = new_binary(op, new_cast(x, ty), new_cast(y, ty), tok);
  Node *set = assign_to(var_ref(exact, tok), r, tok);
  Node *store = assign_to(new_unary_node(ND_DEREF, var_ref(ptr, tok), tok), var_ref(exact, tok), tok);
  Node *back = new_cast(new_cast(var_ref(exact, tok), unqualified(target_ty)), ty);
  Node *ne = new_cast(new_binary(ND_NE, back, var_ref(exact, tok), tok), ty_bool);
  return new_comma(set_ptr, new_comma(set, new_comma(store, ne, tok), tok), tok);
}

// The C library function ln (one that lib_type knows), declared if need be.
static Obj *library_function(char *ln, Token *tok) {
  Obj *o = find_global_obj(ln);
  if (!o) {
    Token *t = arena_alloc(sizeof(Token));
    *t = *tok;
    t->loc = ln;
    t->len = strlen(ln);
    o = declare_global(t, lib_type(ln), NULL, false);
  }
  add_ref(o);
  return o;
}

// creal, cimag and conj, also for float and long double: the value of a call
// with the n arguments a, or NULL if nm is another function.
static Node *complex_function(char *nm, Node **a, int n, Token *tok) {
  static char *names[] = {"creal", "cimag", "conj"};
  for (int i = 0; i < 3; i++) {
    int len = strlen(names[i]);
    if (strncmp(nm, names[i], len) || (nm[len] && nm[len + 1]))
      continue;
    Type *part = !nm[len] ? ty_double : nm[len] == 'f' ? ty_float : nm[len] == 'l' ? ty_ldouble : NULL;
    if (!part)
      continue;
    if (n != 1 || !is_numeric(a[0]->ty))
      error_tok(tok, "%s needs one complex argument", nm);
    Node *z = new_cast(a[0], complex_type(part));
    return i == 2 ? new_unary_node(ND_BITNOT, z, tok) : new_cast(complex_part(z, i), part);
  }
  return NULL;
}

// The type of __builtin_{add,sub}c{b,s,,l,ll}, or NULL for another name.
static Type *carry_type(char *nm) {
  if (strncmp(nm, "__builtin_addc", 14) && strncmp(nm, "__builtin_subc", 14))
    return NULL;
  char *s = nm + 14;
  return !*s ? ty_uint : !strcmp(s, "b") ? ty_uchar : !strcmp(s, "s") ? ty_ushort :
         !strcmp(s, "l") ? ty_ulong : !strcmp(s, "ll") ? ty_ullong : NULL;
}

static Node *overflow_into(BuiltinKind op, Node *x, Node *y, Obj *sum, Token *tok) {
  Node *n = new_node(ND_BUILTIN, tok);
  n->builtin = op;
  n->lhs = x;
  n->rhs = y;
  nxw(n)->cond = new_unary_node(ND_ADDR, new_var_node(sum, tok), tok);
  add_type(nx(n)->cond);
  n->ty = ty_bool;
  return n;
}

// __builtin_addc(x, y, carry_in, &carry_out) and its kin.
static Node *add_with_carry(char *nm, Node **a, Token *tok) {
  Type *t = carry_type(nm);
  BuiltinKind op = nm[10] == 'a' ? BI_ADD_OVERFLOW : BI_SUB_OVERFLOW;
  Obj *sum = new_lvar("", t, tok), *out = new_lvar("", t, tok), *in = new_lvar("", t, tok);
  Node *n = new_binary(ND_ASSIGN, new_var_node(in, tok), new_cast(a[2], t), tok);
  Node *first = overflow_into(op, new_cast(a[0], t), new_cast(a[1], t), sum, tok);
  n = new_binary(ND_COMMA, n, new_binary(ND_ASSIGN, new_var_node(out, tok), new_cast(first, t), tok), tok);
  Node *both = overflow_into(op, new_var_node(sum, tok), new_var_node(in, tok), sum, tok);
  both = new_binary(ND_BITOR, new_var_node(out, tok), new_cast(both, t), tok);
  n = new_binary(ND_COMMA, n, new_binary(ND_ASSIGN, new_unary_node(ND_DEREF, a[3], tok), new_cast(both, t), tok), tok);
  n = new_binary(ND_COMMA, n, new_cast(new_var_node(sum, tok), t), tok);
  add_type(n);
  return n;
}

// Builtins that take a type argument or are otherwise special-cased.
Node *builtin_expr(Token **rest, Token *tok) {
  char *nm = tok_name(tok);
  Token *open = tok->next;
  if (!equal(open, "("))
    return NULL;

  Node *vec = vector_builtin(rest, tok, nm);
  if (vec)
    return vec;
  char *ln = lib_builtin_name(nm);
  if (ln && opt_cxx_version)
    return cxx_library_call(rest, open, library_function(ln, tok));
  if (ln)
    return funcall(rest, open, new_var_node(library_function(ln, tok), tok));

  if (!strcmp(nm, "__builtin_va_arg")) {
    Token *t = open->next;
    Node *ap = assign(&t, t);
    t = skip(t, ",");
    Type *ty = type_name(&t, t);
    *rest = skip(t, ")");
    Node *va = new_node(ND_VA_ARG, tok);
    va->lhs = va_list_addr(ap, tok);
    va->ty = pointer_to(ty);
    return new_unary_node(ND_DEREF, va, tok);
  }
  if (!strcmp(nm, "__builtin_types_compatible_p")) {
    Token *t = open->next;
    Type *t1 = type_name(&t, t);
    t = skip(t, ",");
    Type *t2 = type_name(&t, t);
    *rest = skip(t, ")");
    return new_int_node(is_compatible(t1, t2), ty_int, tok);
  }
  if (!strcmp(nm, "__builtin_offsetof")) {
    Token *t = open->next;
    Type *ty = type_name(&t, t);
    t = skip(t, ",");
    int64_t off = 0;
    Type *cur = ty;
    Node *var = NULL;                  // GNU: the part of indices that are not constant
    while (!equal(t, ")")) {
      if (equal(t, ".") || t->kind == TK_IDENT) {
        // offsetof(type, member) or offsetof(type, .member)
        Token *name = equal(t, ".") ? t->next : t;
        t = name->next;
        Member *found = NULL;
        int64_t base = 0;
        // search members, through anonymous ones
        Member *m = find_member_direct(cur, name);
        if (m) {
          found = m;
          base = 0;
        } else {
          for (Member *a = cur->members; a && !found; a = a->next) {
            if (!a->name && is_struct_or_union(a->ty)) {
              Member *mm = find_member_direct(a->ty, name);
              if (mm) {
                found = mm;
                base = a->offset;
              }
            }
          }
        }
        if (!found)
          error_tok(name, "no member named '%.*s'", name->len, name->loc);
        off += base + found->offset;
        cur = found->ty;
      } else if (equal(t, "[")) {
        Token *e = t->next;
        Node *i = expr(&e, e);
        t = skip(e, "]");
        add_type(i);
        if (!is_integer(i->ty))
          error_tok(e, "the index is not an integer");
        cur = cur->base;
        if (is_const_node(i)) {
          off += eval(i) * cur->size;
        } else {
          i = new_binary(ND_MUL, new_cast(i, ty_ulong), new_ulong_node(cur->size, tok), tok);
          var = var ? new_binary(ND_ADD, var, i, tok) : i;
        }
      } else {
        error_tok(t, "invalid offsetof designator");
      }
    }
    *rest = t->next;
    Node *fixed = new_ulong_node(off, tok);
    return var ? new_binary(ND_ADD, var, fixed, tok) : fixed;
  }
  if (!strcmp(nm, "__builtin_choose_expr")) {
    Node *a[3] = {0};
    parse_args(rest, open, a, 3);
    return eval(a[0]) ? a[1] : a[2];
  }

  Node *a[8] = {0};
  int n = parse_args(rest, open, a, 8);
  Node *r = cpu_builtin(nm, a, n, tok);
  if (r)
    return r;
  add_type(a[0]);

  if (!strcmp(nm, "__builtin_expect") || !strcmp(nm, "__builtin_expect_with_probability")) {
    // The value is a[0]; the expectation is kept on it as a branch hint for
    // the IR backend (ir_build.c, gen_cond_br).
    if (n >= 2 && a[1] && is_const_node(a[1]) && is_integer(a[1]->ty))
      a[0]->expect = eval(a[1]) ? 2 : 1;
    return a[0];
  }
  if (!strcmp(nm, "__builtin_assume_aligned"))
    return a[0];
  if (!strcmp(nm, "__builtin_constant_p")) {
    bool c = is_const_node(a[0]) ||
             (a[0]->kind == ND_VAR && a[0]->var->name && !strncmp(a[0]->var->name, ".L..", 4));
    return new_int_node(c, ty_int, tok);
  }
  if (!strcmp(nm, "__builtin_classify_type")) {
    Type *t = a[0]->ty;
    int64_t c = 5;
    switch (t->kind) {
    case TY_VOID: c = 0; break;
    case TY_BOOL: c = 4; break;
    case TY_BITINT: c = 18; break;
    case TY_ENUM: c = 3; break;
    case TY_HALF: case TY_FLOAT: case TY_DOUBLE: case TY_LDOUBLE: c = 8; break;
    case TY_COMPLEX: c = 9; break;
    case TY_STRUCT: c = 12; break;
    case TY_UNION: c = 13; break;
    case TY_ARRAY: case TY_VLA: case TY_PTR: case TY_FUNC: c = 5; break;
    default: c = 1; break;
    }
    return new_int_node(c, ty_int, tok);
  }
  if (!strcmp(nm, "__builtin_object_size") || !strcmp(nm, "__builtin_dynamic_object_size")) {
    int64_t t = n > 1 ? eval(a[1]) : 0;
    return new_ulong_node((t == 0 || t == 1) ? (uint64_t)-1 : 0, tok);
  }
  if (!strcmp(nm, "__builtin_LINE") || !strcmp(nm, "__builtin_COLUMN"))
    return new_int_node(nm[10] == 'L' ? tok->line_no : token_column(tok), ty_int, tok);
  if (!strcmp(nm, "__builtin_FILE"))
    return new_var_node(string_object(tok->filename, ty_char, tok), tok);
  if (!strcmp(nm, "__builtin_FUNCTION"))
    return cur_fn ? func_name_node(tok) : new_var_node(string_object("", ty_char, tok), tok);
  if (!strcmp(nm, "__builtin_trap") || !strcmp(nm, "__builtin_unreachable")) {
    r = new_node(ND_BUILTIN, tok);
    r->builtin = !strcmp(nm, "__builtin_unreachable") ? BI_UNREACHABLE : BI_TRAP;
    r->ty = ty_void;
    return r;
  }
  if (!strcmp(nm, "__builtin_va_start")) {
    // va_start(ap) (C23) or va_start(ap, last): the second argument is ignored
    Node *s = new_node(ND_VA_START, tok);
    s->lhs = va_list_addr(a[0], tok);
    s->ty = ty_void;
    return s;
  }
  if (!strcmp(nm, "__builtin_va_end"))
    return new_cast(a[0], ty_void);
  if (!strcmp(nm, "__builtin_va_copy")) {
    Node *c = new_node(ND_VA_COPY, tok);
    c->lhs = va_list_addr(a[0], tok);
    c->rhs = va_list_addr(a[1], tok);
    c->ty = ty_void;
    return c;
  }
  if (!strcmp(nm, "__builtin_alloca") || !strcmp(nm, "__builtin_alloca_with_align")) {
    Node *al = new_node(ND_ALLOCA, tok);
    al->lhs = new_cast(a[0], ty_uintptr);
    al->ty = pointer_to(ty_void);
    need_alloca_bottom(tok);
    cur_fn->calls_alloca = true;
    int64_t align = target.arch == ARCH_X86_64 && (cur_fn->isa & ISA_AVX) ? 32 : 16;    // __BIGGEST_ALIGNMENT__
    if (nm[16]) {
      align = eval(a[1]) / 8;
      if (align < 1 || align > 1 << 24 || (align & (align - 1)))
        error_tok(tok, "the alignment must be a power of 2, in bits");
    }
    return align_storage(al, align, tok);
  }
  if (!strcmp(nm, "__builtin_frame_address") || !strcmp(nm, "__builtin_return_address")) {
    if (n != 1 || eval(a[0]) != 0)
      error_tok(tok, "only a zero argument is supported");
    r = new_node(ND_BUILTIN, tok);
    r->builtin = strstr(nm, "frame") ? BI_FRAME_ADDRESS : BI_RETURN_ADDRESS;
    r->ty = pointer_to(ty_void);
    return r;
  }
  if (!strcmp(nm, "__builtin_prefetch")) {
    r = new_node(ND_BUILTIN, tok);
    r->builtin = BI_PREFETCH;
    r->lhs = a[0];
    r->ty = ty_void;
    return r;
  }
  if (!strcmp(nm, "__builtin_huge_val") || !strcmp(nm, "__builtin_inf")) {
    return new_float_node(INFINITY, ty_double, tok);
  }
  if (!strcmp(nm, "__builtin_huge_valf") || !strcmp(nm, "__builtin_inff")) {
    return new_float_node(INFINITY, ty_float, tok);
  }
  if (!strcmp(nm, "__builtin_huge_vall") || !strcmp(nm, "__builtin_infl")) {
    return new_float_node(INFINITY, ty_ldouble, tok);
  }
  if (!strcmp(nm, "__builtin_huge_valf16") || !strcmp(nm, "__builtin_inff16") || !strcmp(nm, "__builtin_nanf16")) {
    have_halfs = true;
    return new_float_node(nm[10] == 'n' ? NAN : INFINITY, ty_half[HALF_FLOAT16], tok);
  }
  if (!strcmp(nm, "__builtin_nan")) return new_float_node(NAN, ty_double, tok);
  if (!strcmp(nm, "__builtin_nanf")) return new_float_node(NAN, ty_float, tok);
  if (!strcmp(nm, "__builtin_nanl")) return new_float_node(NAN, ty_ldouble, tok);
  if (!strcmp(nm, "__builtin_nans")) return new_float_node(snan_value(), ty_double, tok);
  if (!strcmp(nm, "__builtin_nansf")) return new_float_node(snan_value(), ty_float, tok);
  if (!strcmp(nm, "__builtin_nansl")) return new_float_node(snan_value(), ty_ldouble, tok);

  if (!strcmp(nm, "__builtin_complex")) {
    if (n != 2 || !is_flonum(a[0]->ty) || !is_flonum(a[1]->ty) || a[0]->ty->kind != a[1]->ty->kind)
      error_tok(tok, "__builtin_complex needs two arguments of one real floating type");
    return new_complex_node(new_cast(a[0], unqualified(a[0]->ty)), new_cast(a[1], unqualified(a[1]->ty)), tok);
  }
  if ((r = complex_function(nm + 10, a, n, tok)) != NULL)
    return r;

  // Floating classification.
  if (!strcmp(nm, "__builtin_isnan") || !strcmp(nm, "__builtin_isinf") ||
      !strcmp(nm, "__builtin_isfinite") || !strcmp(nm, "__builtin_isnormal") ||
      !strcmp(nm, "__builtin_signbit") || !strcmp(nm, "__builtin_isinf_sign")) {
    Node *pre, *v;
    float_arg(a[0], tok, &pre, &v);
    Node *res;
    if (!strcmp(nm, "__builtin_isnan"))
      res = fp_isnan(v, tok);
    else if (!strcmp(nm, "__builtin_isinf"))
      res = fp_isinf(v, tok);
    else if (!strcmp(nm, "__builtin_isfinite"))
      res = fp_isfinite(v, tok);
    else if (!strcmp(nm, "__builtin_isnormal"))
      res = fp_isnormal(v, tok);
    else if (!strcmp(nm, "__builtin_signbit"))
      res = fp_signbit(v, tok);
    else {
      Node *pos = fp_cmp(ND_EQ, dup_node(v), fp_const(INFINITY, ty_double, tok), tok);
      Node *neg = fp_cmp(ND_EQ, dup_node(v), fp_const(-INFINITY, ty_double, tok), tok);
      Node *inner = new_node(ND_COND, tok);
      nxw(inner)->cond = neg;
      nxw(inner)->then = new_int_node(-1, ty_int, tok);
      nxw(inner)->els = new_int_node(0, ty_int, tok);
      add_type(inner);
      res = new_node(ND_COND, tok);
      nxw(res)->cond = pos;
      nxw(res)->then = new_int_node(1, ty_int, tok);
      nxw(res)->els = inner;
      add_type(res);
    }
    return new_comma(pre, res, tok);
  }
  if (!strcmp(nm, "__builtin_fpclassify")) {
    if (n != 6)
      error_tok(tok, "__builtin_fpclassify needs six arguments");
    Node *pre, *v;
    float_arg(a[5], tok, &pre, &v);
    Node *zero = fp_cmp(ND_EQ, dup_node(v), new_int_node(0, ty_int, tok), tok);
    Node *normal = fp_isnormal(v, tok);
    Node *c3 = new_node(ND_COND, tok);
    nxw(c3)->cond = normal;
    nxw(c3)->then = a[2];
    nxw(c3)->els = a[3];
    add_type(c3);
    Node *c2 = new_node(ND_COND, tok);
    nxw(c2)->cond = zero;
    nxw(c2)->then = a[4];
    nxw(c2)->els = c3;
    add_type(c2);
    Node *c1 = new_node(ND_COND, tok);
    nxw(c1)->cond = fp_isinf(dup_node(v), tok);
    nxw(c1)->then = a[1];
    nxw(c1)->els = c2;
    add_type(c1);
    Node *c0 = new_node(ND_COND, tok);
    nxw(c0)->cond = fp_isnan(dup_node(v), tok);
    nxw(c0)->then = a[0];
    nxw(c0)->els = c1;
    add_type(c0);
    return new_comma(pre, c0, tok);
  }
  if (!strcmp(nm, "__builtin_isgreater") || !strcmp(nm, "__builtin_isgreaterequal") ||
      !strcmp(nm, "__builtin_isless") || !strcmp(nm, "__builtin_islessequal") ||
      !strcmp(nm, "__builtin_islessgreater") || !strcmp(nm, "__builtin_isunordered")) {
    Node *x1, *x2, *y1, *y2;
    Node *p1, *p2;
    float_arg(a[0], tok, &p1, &x1);
    float_arg(a[1], tok, &p2, &y1);
    x2 = dup_node(x1);
    y2 = dup_node(y1);
    Node *res;
    if (!strcmp(nm, "__builtin_isgreater"))
      res = fp_cmp(ND_LT, y1, x1, tok);
    else if (!strcmp(nm, "__builtin_isgreaterequal"))
      res = fp_cmp(ND_LE, y1, x1, tok);
    else if (!strcmp(nm, "__builtin_isless"))
      res = fp_cmp(ND_LT, x1, y1, tok);
    else if (!strcmp(nm, "__builtin_islessequal"))
      res = fp_cmp(ND_LE, x1, y1, tok);
    else if (!strcmp(nm, "__builtin_islessgreater"))
      res = new_binary(ND_LOGOR, fp_cmp(ND_LT, x1, y1, tok), fp_cmp(ND_LT, x2, y2, tok), tok);
    else
      res = new_binary(ND_LOGOR, fp_isnan(x1, tok), fp_isnan(y1, tok), tok);
    return new_comma(p1, new_comma(p2, res, tok), tok);
  }
  if (!strcmp(nm, "__builtin_clzg") || !strcmp(nm, "__builtin_ctzg") || !strcmp(nm, "__builtin_popcountg"))
    return generic_bit_count(nm, a, n, tok);
  if (!strcmp(nm, "__builtin_andoc_umulh")) {   // high half of a 64 x 64 bit product
    if (n != 2)
      error_tok(tok, "%s needs two arguments", nm);
    r = new_node(ND_BUILTIN, tok);
    r->builtin = BI_UMULH;
    r->lhs = new_cast(a[0], ty_uintptr);
    r->rhs = new_cast(a[1], ty_uintptr);
    r->ty = ty_uintptr;
    return r;
  }
  if (!strcmp(nm, "__builtin_bswap16") || !strcmp(nm, "__builtin_bswap32") ||
      !strcmp(nm, "__builtin_bswap64")) {
    r = new_node(ND_BUILTIN, tok);
    Type *t = nm[15] == '1' ? ty_ushort : nm[15] == '3' ? ty_uint : ty_uintptr;
    r->builtin = t == ty_ushort ? BI_BSWAP16 : t == ty_uint ? BI_BSWAP32 : BI_BSWAP64;
    r->lhs = new_cast(a[0], t);
    r->ty = t;
    return r;
  }
  if (carry_type(nm)) {
    if (n != 4)
      error_tok(tok, "'%s' needs four arguments", nm);
    return add_with_carry(nm, a, tok);
  }
  if (startswith(nm, "__builtin_add_overflow") || startswith(nm, "__builtin_sub_overflow") ||
      startswith(nm, "__builtin_mul_overflow") || startswith(nm, "__builtin_sadd_overflow") ||
      startswith(nm, "__builtin_saddl_overflow") || startswith(nm, "__builtin_saddll_overflow") ||
      startswith(nm, "__builtin_uadd_overflow") || startswith(nm, "__builtin_uaddl_overflow") ||
      startswith(nm, "__builtin_uaddll_overflow") || startswith(nm, "__builtin_ssub_overflow") ||
      startswith(nm, "__builtin_ssubl_overflow") || startswith(nm, "__builtin_ssubll_overflow") ||
      startswith(nm, "__builtin_usub_overflow") || startswith(nm, "__builtin_usubl_overflow") ||
      startswith(nm, "__builtin_usubll_overflow") || startswith(nm, "__builtin_smul_overflow") ||
      startswith(nm, "__builtin_smull_overflow") || startswith(nm, "__builtin_smulll_overflow") ||
      startswith(nm, "__builtin_umul_overflow") || startswith(nm, "__builtin_umull_overflow") ||
      startswith(nm, "__builtin_umulll_overflow")) {
    if (n != 3)
      error_tok(tok, "overflow builtin needs three arguments");
    // Typed variants (__builtin_sadd_overflow, __builtin_uaddl_overflow, ...)
    // fix the operation type; the generic ones use the operands' types.
    Type *fixed = NULL;
    char *s = nm + 10;
    if (s[0] == 's' || s[0] == 'u') {
      bool uns = s[0] == 'u';
      char *op = s + 1;
      if (!strncmp(op, "add", 3) || !strncmp(op, "sub", 3) || !strncmp(op, "mul", 3)) {
        char *suffix = op + 3;
        if (!strncmp(suffix, "_overflow", 9) && suffix[9] == 0)
          fixed = uns ? ty_uint : ty_int;
        else if (!strncmp(suffix, "l_overflow", 10) && suffix[10] == 0)
          fixed = uns ? ty_ulong : ty_long;
        else if (!strncmp(suffix, "ll_overflow", 11) && suffix[11] == 0)
          fixed = uns ? ty_ullong : ty_llong;
      }
    }
    Node *x = a[0], *y = a[1];
    add_type(x);
    add_type(y);
    if (is_complex(x->ty) || is_complex(y->ty))
      error_tok(tok, "overflow builtin needs integer arguments");
    if (fixed) {
      x = new_cast(x, fixed);
      y = new_cast(y, fixed);
    }
    if (a[2] && (is_bitint(x->ty) || is_bitint(y->ty) || is_bitint(unqual_target(a[2], tok))))
      return bitint_overflow(strstr(s, "add") ? ND_ADD : strstr(s, "sub") ? ND_SUB : ND_MUL,
                             x, y, a[2], tok);
    r = new_node(ND_BUILTIN, tok);
    r->builtin = strstr(s, "add") ? BI_ADD_OVERFLOW : strstr(s, "sub") ? BI_SUB_OVERFLOW : BI_MUL_OVERFLOW;
    r->lhs = x;
    r->rhs = y;
    nxw(r)->cond = a[2];
    add_type(a[2]);
    r->ty = ty_bool;
    return r;
  }
  if (!strcmp(nm, "__builtin_clz") || !strcmp(nm, "__builtin_clzl") || !strcmp(nm, "__builtin_clzll") ||
      !strcmp(nm, "__builtin_ctz") || !strcmp(nm, "__builtin_ctzl") || !strcmp(nm, "__builtin_ctzll") ||
      !strcmp(nm, "__builtin_popcount") || !strcmp(nm, "__builtin_popcountl") || !strcmp(nm, "__builtin_popcountll") ||
      !strcmp(nm, "__builtin_ffs") || !strcmp(nm, "__builtin_ffsl") || !strcmp(nm, "__builtin_ffsll") ||
      !strcmp(nm, "__builtin_parity") || !strcmp(nm, "__builtin_parityl") || !strcmp(nm, "__builtin_parityll") ||
      !strcmp(nm, "__builtin_clrsb") || !strcmp(nm, "__builtin_clrsbl") || !strcmp(nm, "__builtin_clrsbll")) {
    bool wide = nm[strlen(nm) - 1] == 'l' || (strlen(nm) > 2 && nm[strlen(nm) - 2] == 'l' && nm[strlen(nm) - 1] == 'l');
    bool clrsb = strstr(nm, "clrsb") != NULL;
    bool ll = strlen(nm) > 2 && nm[strlen(nm) - 2] == 'l' && nm[strlen(nm) - 1] == 'l';
    Type *t = wide ? (clrsb ? (ll ? ty_intptr : ty_long) : (ll ? ty_uintptr : ty_ulong)) : (clrsb ? ty_int : ty_uint);
    BuiltinKind k = strstr(nm, "clz") ? BI_CLZ : strstr(nm, "ctz") ? BI_CTZ :
                    strstr(nm, "popcount") ? BI_POPCOUNT : strstr(nm, "ffs") ? BI_FFS :
                    strstr(nm, "parity") ? BI_PARITY : BI_CLRSB;
    r = new_node(ND_BUILTIN, tok);
    r->builtin = k;
    r->lhs = new_cast(a[0], t);
    r->ty = ty_int;
    return r;
  }
  if (startswith(nm, "__builtin_"))
    return NULL;
  return atomic_builtin(rest, tok, nm, a, n);
}

//
// Statements
//

Node *expr_stmt(Node *e, Token *tok) {
  Node *n = new_node(ND_EXPR_STMT, tok);
  n->lhs = e;
  add_type(e);
  return n;
}

static void append_node(Node **cur, Node *n) {
  while (*cur)
    cur = &(*cur)->next;
  *cur = n;
}

// Statements that a declaration produced for its VLAs (size and storage).
static Node *flush_vla_pending(Token *tok) {
  Node *head = NULL;
  if (vla_pending) {
    head = expr_stmt(vla_pending, tok);
    vla_pending = NULL;
  }
  return head;
}

// What the specifiers of a declaration say, checked against the declared type
// (func: a function; object: neither a function nor a typedef).
static void check_declaration(Attr *a, Type *ty, Token *name) {
  bool func = ty->kind == TY_FUNC && !a->is_typedef;
  bool object = !func && !a->is_typedef;
  if (!func && a->inline_tok)
    error_tok(a->inline_tok, "'inline' applied to '%.*s', which is not a function", name->len, name->loc);
  if (!func && a->noreturn_tok)
    error_tok(a->noreturn_tok, "'noreturn' applied to '%.*s', which is not a function", name->len, name->loc);
  if (!func && a->nodiscard_tok)
    error_tok(a->nodiscard_tok, "'nodiscard' applied to '%.*s', which is not a function", name->len, name->loc);
  if (a->fallthrough_tok)
    error_tok(a->fallthrough_tok, "'fallthrough' applied to a declaration");
  if (a->function_tok) {
    Type *t = ty;
    while (t->kind == TY_PTR || t->kind == TY_ARRAY)
      t = t->base;
    if (t->kind != TY_FUNC)
      error_tok(a->function_tok, "'%.*s' applied to something else than a function", a->function_tok->len,
                a->function_tok->loc);
  }
  if (a->alignas_tok && !(object && !a->is_register))
    error_tok(a->alignas_tok, "alignas applied to something else than an object in memory");
  check_alignas(a, ty);
  if (func && (a->is_tls || a->is_auto || a->is_register))
    error_tok(name, "invalid storage class for the function '%.*s'", name->len, name->loc);
  if (object && ty->kind == TY_VOID)
    error_tok(name, "'%.*s' declared void", name->len, name->loc);
  if (a->is_typedef && a->is_transparent && ty->kind == TY_UNION) {
    while (ty->origin)
      ty = ty->origin;
    ty->is_transparent = true;
  }
}

// `auto` without a type: the object takes the type of its initializer, with
// qualifiers dropped (arrays and functions decay). tok is the token after the
// declarator. The parsed initializer is kept for initializer(), so that the
// declaration goes on as if the type had been written; refs receives the
// names it refers to.
static Type *infer_type(Token *tok, Attr *va, Token *name, bool is_static, StringArray *refs) {
  if (!equal(tok, "="))
    error_tok(name, "declaration with 'auto' requires an initializer");
  Token *start = tok->next;
  if (equal(start, "{"))
    error_tok(start, "'auto' cannot infer a type from a braced initializer");
  Obj *saved = cur_ref_owner;
  bool saved_static = in_static_init;
  Obj holder = {0};
  if (is_static) {
    cur_ref_owner = &holder;
    in_static_init = true;
  }
  // The name hides an outer one from here on, but has no type yet.
  if (find_in_scope(name))
    redeclared(name);
  push_var(scope, name->loc, name->len)->is_pending = true;
  Node *e = assign(&parsed_init_end, start);
  hashmap_delete2(&scope->vars, name->loc, name->len);
  cur_ref_owner = saved;
  in_static_init = saved_static;
  *refs = holder.refs;
  add_type(e);
  if (e->ty->kind == TY_VOID)
    error_tok(start, "'auto' cannot infer a type from a void expression");
  parsed_init = e;
  parsed_init_start = start;
  if (!equal(parsed_init_end, ";"))
    error_tok(parsed_init_end, "a declaration that infers its type has one declarator only");
  return with_quals(unqualified(decay_type(e->ty)), va->is_const_auto, va->is_volatile_auto, va->is_atomic_auto);
}

// `= {}` of a variable length array: fill it with zeros.
static Node *vla_zero_init(Token **rest, Token *tok, Obj *o) {
  if (!equal(tok, "{") || !equal(tok->next, "}"))
    error_tok(tok, "a variable length array can only have the initializer {}");
  *rest = tok->next->next;
  Node *call = new_node(ND_FUNCALL, tok);
  Obj *fn = library_function("memset", tok);
  Node *f = new_var_node(fn, tok);
  Node *dst = new_cast(var_ref(o, tok), pointer_to(ty_void));
  Node *zero = new_int_node(0, ty_int, tok);
  Node *size = new_cast(new_var_node(tx(o->ty)->vla_size, tok), ty_uintptr);
  call->lhs = f;
  call->func_ty = fn->ty;
  dst->next = zero;
  zero->next = size;
  call->args = dst;
  call->ty = fn->ty->return_ty;
  return call;
}

// register long x asm("r10");
void set_register(Obj *o, Attr *a, Token *name) {
  int cls, reg;
  if (!a->is_register)
    error_tok(name, "a register name needs 'register' or 'static' in the declaration of '%s'", o->name);
  if (!asm_register(a->asm_name, &cls, &reg) || cls == AC_NUM)
    error_tok(name, "invalid register name '%s' for the register variable '%s'", a->asm_name, o->name);
  o->asm_reg = a->asm_name;
}

static bool is_stack_pointer(Obj *o) {
  int cls, reg;
  return o->asm_reg && asm_register(o->asm_reg, &cls, &reg) && cls == AC_INT && reg == asm_sp();
}

// The value of a register variable that is the stack pointer, read by an asm
// statement: ({ T v; asm("mov %%rsp,%0" : "=r"(v)); v; })
static Node *read_stack_pointer(Obj *o, Token *tok) {
  Type *ty = o->ty->size == 8 ? unqualified(o->ty) : ty_uintptr;
  Obj *v = new_lvar("", ty, tok);
  AsmStmt *s = xcalloc(1, sizeof(AsmStmt));
  s->tok = tok;
  s->text = target.arch == ARCH_ARM64 ? "mov %0, sp" : "mov %%rsp, %0";
  s->is_volatile = true;
  s->ops = xcalloc(1, sizeof(AsmOperand));
  *s->ops = (AsmOperand){.constraint = "=r", .tok = tok, .ty = ty, .size = 8, .is_out = true, .input = -1, .var = v};
  s->nops = s->nout = 1;
  asm_constraints(s);
  Node *n = new_node(ND_ASM, tok);
  nxw(n)->asm_stmt = s;
  n->ty = ty_void;
  nxw(n)->asm_outputs = new_var_node(v, tok);
  Node *e = new_node(ND_STMT_EXPR, tok);
  e->body = new_node(ND_BLOCK, tok);
  e->body->body = n;
  n->next = expr_stmt(new_cast(var_ref(v, tok), unqualified(o->ty)), tok);
  e->ty = unqualified(o->ty);
  return e;
}

// Declaration inside a block (or a for-init): returns statements in order.
static Node *declaration(Token **rest, Token *tok) {
  Attr attr;
  init_attr(&attr);
  Token *start = tok;
  auto_infer_ok = true;
  Type *base = declspec(&tok, tok, &attr);
  auto_infer_ok = false;
  Node head = {0};
  Node *cur = &head;

  if (equal(tok, ";")) {
    if (!base)
      error_tok(tok, "type name expected");
    if (attr.is_constexpr || attr.inline_tok || attr.noreturn_tok || attr.alignas_tok || attr.fallthrough_tok)
      error_tok(start, "a declaration that declares nothing has specifiers or attributes for one");
    *rest = tok->next;
    return NULL;
  }
  if (attr.is_tls && !attr.is_static && !attr.is_extern)
    error_tok(start, "a thread-local object in a block must be static or extern");

  for (;;) {
    Attr va = attr;
    Token *name = NULL;
    // An 'auto' declaration has no base type yet: a placeholder is used for
    // the declarator, which must then be a plain identifier.
    Type *ty = declarator(&tok, tok, base ? base : ty_int, &name, &va);
    if (!name)
      error_tok(tok, "expected an identifier");
    StringArray refs = {0};
    if (!base) {
      if (ty != ty_int)
        error_tok(name, "'auto' must declare a plain identifier");
      if (va.is_extern)
        error_tok(name, "an initialized 'extern' declaration in a block");
      ty = infer_type(tok, &va, name, va.is_static, &refs);
    }
    check_declaration(&va, ty, name);
    ty = check_constexpr_decl(&va, ty, name, equal(tok, "="));

    if (equal(tok, "=") && (va.is_typedef || ty->kind == TY_FUNC || va.is_extern))
      error_tok(tok, "%s cannot be initialized here",
                va.is_typedef ? "a typedef" : va.is_extern ? "an extern declaration" : "a function");
    if (is_vm_type(ty)) {
      if (va.is_extern || (va.is_static && ty->kind == TY_VLA))
        error_tok(name, "a variably modified type is not allowed with this storage class");
      if (ty->kind != TY_FUNC) {
        struct VmDecl *vm = xcalloc(1, sizeof(struct VmDecl));
        vm->up = cur_vm;
        cur_vm = vm;
      }
    }

    if (va.is_typedef) {
      push_typedef(name, typedef_type(ty, &va), va.deprecated);
      // A typedef of a VLA computes its size where the typedef is declared.
      Node *pre = flush_vla_pending(name);
      if (pre)
        append_node(&cur->next, pre), cur = cur->next;
    } else if (ty->kind == TY_FUNC) {
      if (va.is_static)
        error_tok(name, "a function declared in a block cannot be static");
      vla_pending = NULL;
      push_linked_var(name, declare_global(name, ty, &va, false));
    } else if (va.is_extern) {
      vla_pending = NULL;
      push_linked_var(name, declare_global(name, ty, &va, false));
    } else if (va.is_static) {
      vla_pending = NULL;
      Obj *o = new_obj(format(".L%s.%.*s.%d", cur_fn->name, name->len, name->loc,
                              unique_counter++), ty, name);
      if (va.align > (int)o->align)
        o->align = va.align;     // _Alignas / __attribute__((aligned))
      o->is_static = true;
      o->is_definition = true;
      o->is_tls = va.is_tls;          // static __thread / _Thread_local
      o->is_used_attr = va.is_used;
      o->deprecated = va.deprecated;
      o->refs = refs;
      if (va.section)
        o->section = va.section;
      o->asm_name = va.asm_name;
      add_global(o);
      push_new_var(scope, name, o);
      if (va.is_constexpr)
        constexpr_register(o);
      if (equal(tok, "="))
        global_init(o, &tok, tok->next);
      if (is_incomplete(o->ty))
        error_tok(name, "'%.*s' has the incomplete type '%s'", name->len, name->loc, type_str(o->ty));
    } else {
      Node *pre = flush_vla_pending(name);
      if (pre)
        append_node(&cur->next, pre), cur = cur->next;
      Obj *o = new_lvar(tok_name(name), ty, name);
      if (va.align > (int)o->align)
        o->align = va.align;
      o->is_register = va.is_register;
      if (va.asm_name)
        set_register(o, &va, name);
      o->deprecated = va.deprecated;
      push_new_var(scope, name, o);
      if (va.is_constexpr)
        constexpr_register(o);
      if (ty->kind == TY_VLA) {
        need_alloca_bottom(name);
        Node *al = new_node(ND_ALLOCA, name);
        al->vla_storage = true;
        al->lhs = new_cast(new_var_node(tx(ty)->vla_size, name), ty_uintptr);
        al->ty = pointer_to(ty_void);
        Node *asg = assign_to(var_ref(o, name), align_storage(al, MAX(ty->align, o->align), name), name);
        cur = cur->next = expr_stmt(asg, name);
        if (equal(tok, "="))
          cur = cur->next = expr_stmt(vla_zero_init(&tok, tok->next, o), name);
      } else if (equal(tok, "=")) {
        if (is_incomplete(ty) && ty->kind != TY_ARRAY)
          error_tok(name, "'%.*s' has the incomplete type '%s'", name->len, name->loc, type_str(ty));
        Node *init = lvar_init_expr(o, &tok, tok->next);
        cur = cur->next = expr_stmt(init, name);
      }
      if (is_incomplete(o->ty))
        error_tok(name, "'%.*s' has the incomplete type '%s'", name->len, name->loc, type_str(o->ty));
    }

    if (equal(tok, ",")) {
      tok = tok->next;
      continue;
    }
    break;
  }
  *rest = skip(tok, ";");
  return head.next;
}

static void add_case(Node *c) {
  Node **pp = &nxw(cur_switch)->case_next;
  bool wide = is_wide_bitint(nx(cur_switch)->cond->ty);
  for (Node *o = nx(cur_switch)->case_next; o; o = nx(o)->case_next)
    if (wide ? !wide_compare(new_binary(ND_LT, nx(c)->cas_new, nx(o)->cas_old, c->tok)) &&
               !wide_compare(new_binary(ND_LT, nx(o)->cas_new, nx(c)->cas_old, c->tok))
             : !(nx(c)->end < nx(o)->begin || nx(c)->begin > nx(o)->end))
      error_tok(c->tok, "duplicate case value");
  while (*pp)
    pp = &nxw((*pp))->case_next;
  *pp = c;
}

// The controlling expression of a selection or iteration statement.
static Node *condition(Token **rest, Token *tok) {
  Node *e = expr(rest, tok);
  add_type(e);
  check_scalar(e, tok);
  return e;
}

// After a label: whether the next block item is not a statement (a
// declaration, or nothing), so that the label stands alone (C23).
static bool label_stands_alone(Token *tok) {
  if (equal(tok, "}"))
    return true;
  Token *t = skip_attr_specs(tok);
  if (equal(t, "__extension__"))
    t = t->next;
  if (is_kw(t, "static_assert") || is_kw(t, "_Static_assert"))
    return true;
  return is_typename(t) && !(t->kind == TK_IDENT && equal(t->next, ":"));
}

// The statement that a label is attached to.
static Node *labeled_stmt(Token **rest, Token *tok, bool in_block) {
  if (in_block && label_stands_alone(tok)) {
    *rest = tok;
    return new_node(ND_BLOCK, tok);
  }
  stmt_in_block = in_block;
  return stmt(rest, tok);
}

// Attributes in front of a statement or on their own (an attribute
// declaration): *rest is the statement, or the token after the ';'.
static bool stmt_attributes(Token **rest, Token *tok) {
  Token *start = tok;
  Attr a;
  init_attr(&a);
  parse_attributes(&tok, tok, &a);
  bool alone = equal(tok, ";");
  if (a.fallthrough_tok) {
    if (!alone)
      error_tok(a.fallthrough_tok, "'fallthrough' must be a statement of its own");
    if (!cur_switch)
      error_tok(a.fallthrough_tok, "'fallthrough' outside of a switch statement");
    pending_fallthrough = a.fallthrough_tok;
  }
  if (a.noreturn_tok || a.nodiscard_tok || a.deprecated)
    error_tok(start, "this attribute does not apply to a statement");
  *rest = alone ? tok->next : tok;
  return alone;
}

// A block item follows [[fallthrough]]: it must be a label of the switch.
static void check_fallthrough(Token *tok) {
  if (equal(tok, ";") || equal(tok, "}") || (tok->kind == TK_IDENT && equal(tok->next, ":")))
    return;      // look further
  tok = skip_attr_specs(tok);
  if (!is_kw(tok, "case") && !is_kw(tok, "default"))
    error_tok(pending_fallthrough, "'fallthrough' is not followed by a label of the switch statement");
  pending_fallthrough = NULL;
}

static void check_discarded(Node *e) {
  while (e->kind == ND_COMMA)
    e = e->rhs;
  if (e->kind != ND_FUNCALL)
    return;
  char *msg = e->lhs->kind == ND_VAR ? e->lhs->var->nodiscard : NULL;
  Type *rt = e->func_ty->return_ty;
  if (!msg && (is_struct_or_union(rt) || rt->kind == TY_ENUM))
    msg = tx(rt)->nodiscard;
  if (msg)
    diag_tok(e->tok, DG_WARN, "unused-result", "the value of a call declared nodiscard is not used%s%s",
             *msg ? ": " : "", msg);
}

//
// asm statements (asm_stmt.h)
//

// The value of a constant or of an address constant (symbol + offset).
static bool asm_constant(Node *n, Obj **sym, int64_t *val) {
  add_type(n);
  *sym = NULL;
  if (is_flonum(n->ty) || n->ty->size > 8)
    return false;
  if ((is_integer(n->ty) || n->ty->kind == TY_PTR) && is_const_node(n)) {
    *val = eval(n);
    return true;
  }
  int64_t v;
  switch (n->kind) {
  case ND_CAST:
    return n->ty->size == 8 && asm_constant(n->lhs, sym, val);
  case ND_ADD:
  case ND_SUB:
    if (asm_constant(n->lhs, sym, val) && is_const_node(n->rhs)) {
      v = eval(n->rhs);
      *val += n->kind == ND_ADD ? v : -v;
      return true;
    }
    return false;
  case ND_ADDR:
  case ND_VAR:
  case ND_MEMBER:
  case ND_DEREF:
    *val = 0;
    if (n->kind == ND_ADDR)
      n = n->lhs;
    else if (n->ty->kind != TY_ARRAY && n->ty->kind != TY_FUNC)
      return false;
    for (; n->kind == ND_MEMBER; n = n->lhs)
      *val += n->member->offset;
    if (n->kind == ND_DEREF) {
      v = *val;
      if (!asm_constant(n->lhs, sym, val))
        return false;
      *val += v;
      return true;
    }
    if (n->kind != ND_VAR || n->var->is_local || n->var->is_tls || n->var->is_dllimport)
      return false;
    *sym = n->var;
    return true;
  default:
    return false;
  }
}

static Node *asm_operands(Token **rest, Token *tok, AsmStmt *s, bool out) {
  Node head = {0}, *cur = &head;
  while (!equal(tok, ":") && !equal(tok, "::") && !equal(tok, ")")) {
    if (cur != &head)
      tok = skip(tok, ",");
    s->ops = realloc(s->ops, sizeof(AsmOperand) * (s->nops + 1));
    AsmOperand *op = &s->ops[s->nops++];
    *op = (AsmOperand){.tok = tok, .is_out = out, .is_in = !out, .match = -1, .input = -1};
    if (equal(tok, "[")) {
      if (tok->next->kind != TK_IDENT && tok->next->kind != TK_KEYWORD)
        error_tok(tok->next, "expected an operand name");
      op->name = tok_name(tok->next);
      tok = skip(tok->next->next, "]");
    }
    if (tok->kind != TK_STR)
      error_tok(tok, "expected a string literal for the constraint of an 'asm' operand");
    op->constraint = concat_strings(&tok, tok)->str;
    tok = skip(tok, "(");
    Node *e;
    VarScope *vs = tok->kind == TK_IDENT && equal(tok->next, ")") ? find_var(tok) : NULL;
    if (vs && vs->var && is_stack_pointer(vs->var)) {
      e = new_var_node(vs->var, tok);      // the register itself, not a copy
      tok = tok->next;
    } else {
      e = expr(&tok, tok);
    }
    tok = skip(tok, ")");
    add_type(e);
    if (opt_cxx_version && !out && strpbrk(op->constraint, "inIJKLMNSZsgX"))
      e = cxx_constant(e);
    if (e->ty->kind == TY_VOID)
      error_tok(op->tok, "'asm' operand has the type 'void'");
    cur = cur->next = expr_stmt(e, op->tok);
  }
  *rest = tok;
  return head.next;
}

// The register of a register variable that is an operand, checked against
// what the constraint allows.
static void asm_register_var(AsmOperand *op, Node *e) {
  int cls, reg;
  if (op->kind != AO_REG || e->kind != ND_VAR || !e->var->asm_reg)
    return;
  asm_register(e->var->asm_reg, &cls, &reg);
  if (cls != op->cls || (!(op->regs >> reg & 1) && reg != asm_sp()))
    error_tok(op->tok, "the register of '%s' does not fit the constraint of the 'asm' operand", e->var->name);
  op->regs = (uint32_t)1 << reg;
}

// Whether output e can go straight to the variable.
static bool asm_plain_var(Node *e) {
  return e->kind == ND_VAR && e->var->is_local && !e->ty->is_volatile && e->ty->kind != TY_HALF && !e->ty->is_atomic &&
         (is_integer(e->ty) || is_flonum(e->ty) || e->ty->kind == TY_PTR || e->ty->kind == TY_VECTOR) &&
         MAX(e->var->align, e->ty->align) <= 16;
}

// e (a structure or union of 1, 2, 4, 8 or 16 bytes) as an integer.
static Node *asm_as_int(Node *e, Token *tok) {
  Type *t = e->ty->size == 1 ? ty_uchar : e->ty->size == 2 ? ty_ushort : e->ty->size == 4 ? ty_uint
            : e->ty->size == 8 ? ty_uintptr : ty_uint128;
  return new_unary_node(ND_DEREF, new_cast(new_unary_node(ND_ADDR, e, tok), pointer_to(t)), tok);
}

// asm volatile goto ("template" : outputs : inputs : clobbers : labels);
//
// The result is a block. Outputs in registers go to local variables: to the
// one of the program if it is one, else to a temporary that is assigned to the
// lvalue afterwards. So bit-fields, volatile objects and the like need nothing
// special in the back ends, and a lvalue is evaluated once.
// Statements seen so far, for branch().
static int num_labels, num_asms;

Node *asm_node(Token **rest, Token *tok) {
  Token *start = tok;
  AsmStmt *s = xcalloc(1, sizeof(AsmStmt));
  s->tok = tok;
  num_asms++;
  Node *n = new_node(ND_ASM, tok);
  nxw(n)->asm_stmt = s;
  n->ty = ty_void;
  int nvol = 0, ninl = 0, ngoto = 0;
  for (tok = tok->next;; tok = tok->next) {
    if (equal(tok, "volatile") || equal(tok, "__volatile") || equal(tok, "__volatile__"))
      nvol++;
    else if (equal(tok, "inline") || equal(tok, "__inline") || equal(tok, "__inline__"))
      ninl++;
    else if (equal(tok, "goto"))
      ngoto++;
    else
      break;
    if (nvol > 1 || ninl > 1 || ngoto > 1)
      error_tok(tok, "duplicate 'asm' qualifier '%.*s'", tok->len, tok->loc);
  }
  tok = skip(tok, "(");
  if (tok->kind != TK_STR)
    error_tok(tok, "expected a string literal in 'asm'");
  s->text = concat_strings(&tok, tok)->str;
  s->is_goto = ngoto;
  s->is_volatile = nvol || ngoto;
  if (equal(tok, ")") && !ngoto) {
    s->basic = s->is_volatile = s->clobber_mem = true;
    *rest = skip(skip(tok, ")"), ";");
    return n;
  }

  // "::" may be one token.
  int part = 0;
  Node *ops[2] = {0};
  while (!equal(tok, ")")) {
    part += equal(tok, "::") ? 2 : 1;
    if (!equal(tok, "::"))
      tok = skip(tok, ":");
    else
      tok = tok->next;
    if (part > (ngoto ? 4 : 3))
      error_tok(tok, "expected ')'");
    if (part <= 2) {
      ops[part - 1] = asm_operands(&tok, tok, s, part == 1);
      if (part == 1)
        s->nout = s->nops;
    } else if (part == 3) {
      for (bool first = true; !equal(tok, ":") && !equal(tok, ")"); first = false) {
        if (!first)
          tok = skip(tok, ",");
        if (tok->kind != TK_STR)
          error_tok(tok, "expected a string literal in the clobber list");
        Token *t = tok;
        char *name = concat_strings(&tok, tok)->str;
        int cls, reg;
        if (!asm_register(name, &cls, &reg))
          error_tok(t, "unknown register name '%s' in 'asm'", name);
        s->clobber_mem |= !strcmp(name, "memory");
        if (cls < AC_NUM && !(cls == AC_INT && reg == asm_sp()))
          s->clobber[cls] |= (uint32_t)1 << reg;
      }
    } else {
      Node head = {0}, *cur = &head;
      while (!equal(tok, ")")) {
        if (cur != &head)
          tok = skip(tok, ",");
        if (tok->kind != TK_IDENT)
          error_tok(tok, "expected a label name");
        Node *g = new_node(ND_GOTO, tok);
        nxw(g)->label = tok_name(tok);
        nxw(g)->vm_scope = cur_vm;
        nxw(g)->goto_next = pending_gotos;
        pending_gotos = g;
        cur = cur->next = g;
        s->labels = realloc(s->labels, sizeof(char *) * (s->nlabels + 1));
        s->labels[s->nlabels++] = nx(g)->label;
        tok = tok->next;
      }
      nxw(n)->asm_labels = head.next;
    }
  }
  if (ngoto && part < 4)
    error_tok(tok, "expected ':' and the labels of 'asm goto'");
  *rest = skip(skip(tok, ")"), ";");
  if (!s->nout)
    s->is_volatile = true;

  Node *exprs = ops[0];
  if (!exprs)
    exprs = ops[1];
  else
    append_node(&exprs, ops[1]);
  Node *stmt = exprs;
  for (int i = 0; i < s->nops; i++, stmt = stmt->next) {
    AsmOperand *op = &s->ops[i];
    Node *e = stmt->lhs;
    if (op->is_out && !is_lvalue(e))
      error_tok(op->tok, "lvalue required in 'asm' statement");
    if (op->is_out && e->ty->is_const)
      error_tok(op->tok, "a const-qualified object is used as 'asm' output");
    op->ty = decay_type(e->ty);
    if (!op->is_out)
      op->has_imm = asm_constant(e, &op->imm_sym, &op->imm_val);
    if (strchr(op->constraint, 'm') && !op->has_imm)   // memory can hold any type
      op->ty = op->ty->kind == TY_PTR ? op->ty : e->ty;
    if (is_incomplete(e->ty) && e->ty->kind != TY_FUNC && e->ty->kind != TY_ARRAY)
      error_tok(op->tok, "'asm' operand has the incomplete type '%s'", type_str(e->ty));
    op->size = op->ty->size;
    if (op->name && op->name[0] == '%')
      op->name++;
  }
  asm_constraints(s);
  asm_check_template(s);

  Node *pre = NULL, *post = NULL;
  int ninputs = 0;
  stmt = exprs;
  for (int i = 0; i < s->nops; i++, stmt = stmt->next) {
    AsmOperand *op = &s->ops[i];
    Node *e = stmt->lhs, *in = NULL;
    Token *t = op->tok;
    if (op->kind == AO_MEM) {
      if (op->match >= 0)
        continue;                  // the output's object itself
      if (e->kind == ND_MEMBER && e->member->is_bitfield)
        error_tok(t, "a bit-field cannot be a memory operand of 'asm'");
      if (!is_lvalue(e) && e->ty->kind != TY_FUNC)
        error_tok(t, "memory input %d is not directly addressable", i);
      in = new_unary_node(ND_ADDR, e, t);
    } else if (op->is_out) {
      Node *lv = e;
      Type *ty = unqualified(e->ty);
      asm_register_var(op, e);
      if (e->kind == ND_VAR && e->var->asm_reg && op->kind == AO_REG && op->regs == (uint32_t)1 << asm_sp() &&
          op->cls == AC_INT)
        continue;                  // the stack pointer: the register itself
      if (!asm_plain_var(e) || op->kind == AO_FLAG) {
        Node *lpre = NULL;
        lv = lvalue_once(e, &lpre, t);
        if (lpre)
          append_node(&pre, expr_stmt(lpre, t));
        if (is_struct_or_union(ty) && !op->list) {
          lv = asm_as_int(lv, t);
          add_type(lv);
          ty = lv->ty;
        }
        if (op->kind == AO_FLAG) {
          if (!is_integer(ty))
            error_tok(t, "invalid type of a flag output");
          op->size = 4;
        }
        if (ty->align > 16) {        // the direct back ends address it from the frame register
          ty = copy_type(ty);
          ty->align = 16;
        }
        Obj *tmp = new_lvar("", op->kind == AO_FLAG ? ty_int : ty, t);
        if (op->is_in)
          append_node(&pre, expr_stmt(assign_to(var_ref(tmp, t), lv, t), t));
        append_node(&post, expr_stmt(assign_to(lv, var_ref(tmp, t), t), t));
        e = var_ref(tmp, t);
      }
      op->var = e->var;
      append_node(&nxw(n)->asm_outputs, new_var_node(e->var, t));
      if (op->is_in)
        in = new_var_node(e->var, t);
    } else {
      asm_register_var(op, e);
      if (op->kind == AO_REG && op->cls == AC_INT && op->regs == (uint32_t)1 << asm_sp())
        continue;
      if (is_struct_or_union(e->ty)) {
        if (!is_lvalue(e)) {
          Obj *tmp = new_lvar("", e->ty, t);
          e = new_comma(assign_to(var_ref(tmp, t), e, t), var_ref(tmp, t), t);
          e->is_literal = true;
        }
        if (!op->list)
          e = asm_as_int(e, t);
      } else if (e->ty->kind == TY_ARRAY || e->ty->kind == TY_VLA || e->ty->kind == TY_FUNC) {
        e = new_cast(e, op->ty);
      }
      add_type(e);
      // An integer that shares a wider output's place fills it.
      if (op->match >= 0 && is_integer(e->ty) && is_integer(s->ops[op->match].ty) &&
          e->ty->size < s->ops[op->match].size)
        e = new_cast(e, unqualified(s->ops[op->match].ty));
      if (op->match >= 0 && (is_flonum(e->ty) != is_flonum(s->ops[op->match].ty) ||
                             (is_flonum(e->ty) && e->ty->size != s->ops[op->match].size)))
        error_tok(t, "'asm' operand has a type that does not match operand %d", op->match);
      op->ty = e->ty;
      op->size = e->ty->size;
      in = e;
    }
    if (in) {
      add_type(in);
      op->input = ninputs++;
      append_node(&nxw(n)->asm_inputs, in);
    }
  }
  asm_check_fixed(s);
  cur_fn->asm_clobber[0] |= s->clobber[AC_INT];
  cur_fn->asm_clobber[1] |= s->clobber[AC_FP];
  if (!pre && !post)
    return n;

  Node *block = new_node(ND_BLOCK, start);
  block->body = pre;
  append_node(&block->body, n);
  if (!post)
    return block;
  if (nx(n)->asm_labels) {
    // Each way out of the statement assigns the results.
    Node *done = new_node(ND_LABEL, start);
    nxw(done)->unique_label = new_label();
    done->lhs = new_node(ND_BLOCK, start);
    Node *list = post;
    Node *skip_it = new_node(ND_GOTO, start);
    nxw(skip_it)->unique_label = nx(done)->unique_label;
    append_node(&list, skip_it);
    for (Node *g = nx(n)->asm_labels; g; g = g->next) {
      Node *l = new_node(ND_LABEL, start);
      nxw(l)->unique_label = new_label();
      l->lhs = new_node(ND_BLOCK, start);
      append_node(&list, l);
      for (Node *p = post; p != skip_it; p = p->next)
        append_node(&list, expr_stmt(dup_node(p->lhs), start));
      Node *to = new_node(ND_GOTO, start);
      copy_node(to, g);
      to->next = NULL;
      nxw(to)->goto_next = pending_gotos;
      pending_gotos = to;
      append_node(&list, to);
      Node *own = new_node(ND_GOTO, start);
      nxw(own)->unique_label = nx(l)->unique_label;
      nxw(l)->goto_next = own;
    }
    append_node(&list, done);
    // The statement jumps to the new labels.
    Node *own_head = NULL;
    for (Node *l = list; l; l = l->next)
      if (l->kind == ND_LABEL && nx(l)->goto_next)
        append_node(&own_head, nx(l)->goto_next);
    nxw(n)->asm_labels = own_head;
    post = list;
  }
  append_node(&block->body, post);
  return block;
}

// The statement after if (cond) or its else. An asm statement in a branch that
// is never taken may have operands that fit no constraint, so it does not reach
// the back ends at any level; a label could be jumped to and keeps the branch.
static Node *branch(Token **rest, Token *tok, Node *cond, bool taken_if_zero) {
  int labels = num_labels, asms = num_asms;
  Node *n = stmt(rest, tok);
  if (num_asms != asms && num_labels == labels && is_integer(cond->ty) && cond->ty->size <= 8 &&
      is_constant(cond) && !eval_int(cond) != taken_if_zero)
    return new_node(ND_BLOCK, tok);
  return n;
}

// The nodes for C++ exceptions, in C for tests and runtime/cxx (-fandoc-eh):
//
//   __andoc_try stmt __andoc_catch(ptr, sel; type, ..., 0; cleanup) stmt
//   __andoc_resume;
//   __andoc_sel(type)       the selector value of a type
//   __andoc_nothrow(call)
//
// ptr and sel are local variables, a type is a global one or 0 for all types.
static Obj *eh_syntax_type(Token **rest, Token *tok) {
  *rest = tok->next;
  if (equal(tok, "0"))
    return NULL;
  VarScope *vs = tok->kind == TK_IDENT ? find_var(tok) : NULL;
  if (!vs || !vs->var)
    error_tok(tok, "expected a variable");
  return vs->var;
}

static Node *eh_syntax_stmt(Token **rest, Token *tok) {
  if (equal(tok, "__andoc_resume")) {
    *rest = skip(tok->next, ";");
    return new_node(ND_EH_RESUME, tok);
  }
  if (!equal(tok, "__andoc_try"))
    return NULL;
  Node *n = new_node(ND_TRY, tok);
  nxw(n)->then = stmt(&tok, tok->next);
  tok = skip(skip(tok, "__andoc_catch"), "(");
  nxw(n)->eh_ptr = eh_syntax_type(&tok, tok);
  nxw(n)->eh_sel = eh_syntax_type(&tok, skip(tok, ","));
  tok = skip(tok, ";");
  while (!equal(tok, ";")) {
    nxw(n)->eh_types = realloc(nx(n)->eh_types, sizeof(Obj *) * (nx(n)->eh_ntypes + 1));
    nx(n)->eh_types[nxw(n)->eh_ntypes++] = eh_syntax_type(&tok, tok);
    if (equal(tok, ","))
      tok = tok->next;
  }
  tok = tok->next;
  if (equal(tok, "cleanup")) {
    n->eh_cleanup = true;
    tok = tok->next;
  }
  nxw(n)->els = stmt(rest, skip(tok, ")"));
  return n;
}

static Node *eh_syntax_expr(Token **rest, Token *tok) {
  if (equal(tok, "__andoc_sel")) {
    Node *n = new_node(ND_EH_SEL, tok);
    n->var = eh_syntax_type(&tok, skip(tok->next, "("));
    *rest = skip(tok, ")");
    return n;
  }
  if (equal(tok, "__andoc_nothrow")) {
    Node *n = assign(&tok, skip(tok->next, "("));
    if (n->kind != ND_FUNCALL)
      error_tok(tok, "expected a call");
    n->nothrow = true;
    *rest = skip(tok, ")");
    return n;
  }
  return NULL;
}

static Node *stmt(Token **rest, Token *tok) {
  bool in_block = stmt_in_block;
  stmt_in_block = false;
  if (equal(tok, "return")) {
    Node *n = new_node(ND_RETURN, tok);
    Type *rt = cur_fn->ty->return_ty;
    if (cur_fn->is_noreturn)
      diag_tok(tok, DG_WARN, "invalid-noreturn", "'%s' is declared noreturn and has a return statement",
               cur_fn->name);
    if (equal(tok->next, ";")) {
      if (rt->kind != TY_VOID)
        diag_tok(tok, DG_C99, "return-mismatch", "return without a value in a function returning '%s'",
                 type_str(rt));
      *rest = tok->next->next;
      return n;
    }
    Token *at = tok->next;
    Node *e = expr(&tok, tok->next);
    add_type(e);
    if (rt->kind != TY_VOID)
      check_conversion(e, rt, at, "return");
    else if (e->ty->kind != TY_VOID)
      diag_tok(at, DG_C99, "return-mismatch", "return with a value in a function returning void");
    else
      diag_tok(at, DG_OFF, "pedantic", "return with an expression in a function returning void");
    if (rt->kind != TY_VOID && !is_struct_or_union(rt))
      e = new_cast(e, rt);
    n->lhs = e;
    *rest = skip(tok, ";");
    return n;
  }

  if (equal(tok, "if")) {
    Node *n = new_node(ND_IF, tok);
    tok = skip(tok->next, "(");
    nxw(n)->cond = condition(&tok, tok);
    tok = skip(tok, ")");
    nxw(n)->then = branch(&tok, tok, nx(n)->cond, false);
    if (equal(tok, "else")) {
      Token *ft = pending_fallthrough;
      pending_fallthrough = NULL;
      nxw(n)->els = branch(&tok, tok->next, nx(n)->cond, true);
      if (!pending_fallthrough)
        pending_fallthrough = ft;
    }
    *rest = tok;
    return n;
  }

  if (equal(tok, "for")) {
    Node *n = new_node(ND_FOR, tok);
    tok = skip(tok->next, "(");
    enter_scope();
    struct VmDecl *vm = cur_vm;
    if (static_assertion(&tok, tok)) {
      // a declaration, though of nothing
    } else if (is_typename(tok)) {
      if (equal(tok, "extern") || equal(tok, "static") || equal(tok, "typedef"))
        diag_tok(tok, DG_WARN, "pedantic", "'%.*s' in the declaration of a for statement", tok->len, tok->loc);
      Node *decls = declaration(&tok, tok);
      Node *blk = new_node(ND_BLOCK, tok);
      blk->body = decls;
      nxw(n)->init = blk;
    } else {
      if (!equal(tok, ";")) {
        nxw(n)->init = expr_stmt(expr(&tok, tok), tok);
      }
      tok = skip(tok, ";");
    }
    if (!equal(tok, ";"))
      nxw(n)->cond = condition(&tok, tok);
    tok = skip(tok, ";");
    if (!equal(tok, ")"))
      nxw(n)->inc = expr(&tok, tok);
    tok = skip(tok, ")");

    nxw(n)->brk_label = new_label();
    nxw(n)->cont_label = new_label();
    char *sb = cur_brk_label, *sc = cur_cont_label;
    Node *sbn = cur_brk_node;
    cur_brk_label = nx(n)->brk_label;
    cur_cont_label = nx(n)->cont_label;
    cur_brk_node = n;
    nxw(n)->then = stmt(&tok, tok);
    cur_brk_label = sb;
    cur_cont_label = sc;
    cur_brk_node = sbn;
    leave_scope();
    cur_vm = vm;
    *rest = tok;
    return n;
  }

  if (equal(tok, "while")) {
    Node *n = new_node(ND_FOR, tok);
    tok = skip(tok->next, "(");
    nxw(n)->cond = condition(&tok, tok);
    tok = skip(tok, ")");
    nxw(n)->brk_label = new_label();
    nxw(n)->cont_label = new_label();
    char *sb = cur_brk_label, *sc = cur_cont_label;
    Node *sbn = cur_brk_node;
    cur_brk_label = nx(n)->brk_label;
    cur_cont_label = nx(n)->cont_label;
    cur_brk_node = n;
    nxw(n)->then = stmt(&tok, tok);
    cur_brk_label = sb;
    cur_cont_label = sc;
    cur_brk_node = sbn;
    *rest = tok;
    return n;
  }

  if (equal(tok, "do")) {
    Node *n = new_node(ND_DO, tok);
    nxw(n)->brk_label = new_label();
    nxw(n)->cont_label = new_label();
    char *sb = cur_brk_label, *sc = cur_cont_label;
    Node *sbn = cur_brk_node;
    cur_brk_label = nx(n)->brk_label;
    cur_cont_label = nx(n)->cont_label;
    cur_brk_node = n;
    nxw(n)->then = stmt(&tok, tok->next);
    cur_brk_label = sb;
    cur_cont_label = sc;
    cur_brk_node = sbn;
    tok = skip(tok, "while");
    tok = skip(tok, "(");
    nxw(n)->cond = condition(&tok, tok);
    tok = skip(tok, ")");
    *rest = skip(tok, ";");
    return n;
  }

  if (equal(tok, "switch")) {
    Node *n = new_node(ND_SWITCH, tok);
    tok = skip(tok->next, "(");
    nxw(n)->cond = expr(&tok, tok);
    tok = skip(tok, ")");
    add_type(nx(n)->cond);
    if (!is_integer(nx(n)->cond->ty))
      error_tok(n->tok, "switch quantity is not an integer");
    nxw(n)->cond = new_cast(nx(n)->cond, promoted_type(value_type(nx(n)->cond)));
    nxw(n)->brk_label = new_label();
    char *sb = cur_brk_label;
    Node *sbn = cur_brk_node, *ssw = cur_switch;
    cur_brk_label = nx(n)->brk_label;
    cur_brk_node = n;
    cur_switch = n;
    nxw(n)->vm_scope = cur_vm;
    nxw(n)->then = stmt(&tok, tok);
    if (pending_fallthrough)
      error_tok(pending_fallthrough, "'fallthrough' is not followed by a label of the switch statement");
    cur_brk_label = sb;
    cur_brk_node = sbn;
    cur_switch = ssw;
    *rest = tok;
    return n;
  }

  if (equal(tok, "case")) {
    if (!cur_switch)
      error_tok(tok, "stray case");
    Node *c = new_node(ND_CASE, tok);
    num_labels++;
    Token *t = tok->next;
    Node *lo_node = const_expr_node(&t, t), *hi_node = lo_node;
    if (equal(t, "..."))
      hi_node = const_expr_node(&t, t->next);
    Type *ct = nx(cur_switch)->cond->ty;
    if (is_wide_bitint(ct)) {
      // The bounds stay expressions, in cas_old and cas_new (lower_bitints).
      nxw(c)->cas_old = new_cast(lo_node, ct);
      nxw(c)->cas_new = hi_node == lo_node ? nx(c)->cas_old : new_cast(hi_node, ct);
    }
    int64_t lo = eval(lo_node), hi = eval(hi_node);
    nxw(c)->begin = (int64_t)truncate_int(lo, ct);
    nxw(c)->end = (int64_t)truncate_int(hi, ct);
    if (is_wide_bitint(ct) ? wide_compare(new_binary(ND_LT, nx(c)->cas_new, nx(c)->cas_old, tok))
        : ct->is_unsigned ? (uint64_t)nx(c)->begin > (uint64_t)nx(c)->end : nx(c)->begin > nx(c)->end)
      error_tok(tok, "empty range in case");
    nxw(c)->unique_label = new_label();
    if (cur_vm != nx(cur_switch)->vm_scope)
      error_tok(tok, "the switch jumps into the scope of a variably modified type");
    tok = skip(t, ":");
    c->lhs = labeled_stmt(rest, tok, in_block);
    add_case(c);
    return c;
  }

  if (equal(tok, "default")) {
    if (!cur_switch)
      error_tok(tok, "stray default");
    if (nx(cur_switch)->default_case)
      error_tok(tok, "multiple default labels in one switch");
    Node *c = new_node(ND_CASE, tok);
    num_labels++;
    nxw(c)->unique_label = new_label();
    nxw(cur_switch)->default_case = c;
    if (cur_vm != nx(cur_switch)->vm_scope)
      error_tok(tok, "the switch jumps into the scope of a variably modified type");
    tok = skip(tok->next, ":");
    c->lhs = labeled_stmt(rest, tok, in_block);
    return c;
  }

  if (equal(tok, "break")) {
    if (!cur_brk_label)
      error_tok(tok, "stray break");
    Node *n = new_node(ND_GOTO, tok);
    nxw(n)->unique_label = cur_brk_label;
    *rest = skip(tok->next, ";");
    return n;
  }

  if (equal(tok, "continue")) {
    if (!cur_cont_label)
      error_tok(tok, "stray continue");
    Node *n = new_node(ND_GOTO, tok);
    nxw(n)->unique_label = cur_cont_label;
    *rest = skip(tok->next, ";");
    return n;
  }

  if (equal(tok, "goto")) {
    if (equal(tok->next, "*")) {
      Node *n = new_node(ND_GOTO_EXPR, tok);
      n->lhs = new_cast(expr(&tok, tok->next->next), pointer_to(ty_void));
      *rest = skip(tok, ";");
      return n;
    }
    Node *n = new_node(ND_GOTO, tok);
    if (tok->next->kind != TK_IDENT)
      error_tok(tok->next, "expected a label name");
    nxw(n)->label = tok_name(tok->next);
    nxw(n)->vm_scope = cur_vm;
    nxw(n)->goto_next = pending_gotos;
    pending_gotos = n;
    *rest = skip(tok->next->next, ";");
    return n;
  }

  if (equal(tok, "{"))
    return compound_stmt(rest, tok);

  if (equal(tok, ";")) {
    *rest = tok->next;
    return new_node(ND_BLOCK, tok);
  }

  if (tok->kind == TK_IDENT && equal(tok->next, ":")) {
    Node *n = new_node(ND_LABEL, tok);
    num_labels++;
    nxw(n)->label = tok_name(tok);
    // Symbol name for this label; also the name used by &&label relocations
    // in static initializers, so backends define it as a local symbol here.
    nxw(n)->unique_label = format(".L%s.label.%s.%d", cur_fn ? cur_fn->name : "",
                             nx(n)->label, unique_counter++);
    if (hashmap_get(&cur_labels, nx(n)->label))
      error_tok(tok, "duplicate label '%s'", nx(n)->label);
    hashmap_put(&cur_labels, nx(n)->label, n);
    nxw(n)->vm_scope = cur_vm;
    tok = tok->next->next;
    if (equal(tok, "__attribute__") || equal(tok, "__attribute")) {   // of the label
      Attr dummy;
      init_attr(&dummy);
      parse_attributes(&tok, tok, &dummy);
      if (equal(tok, ";")) {
        n->lhs = new_node(ND_BLOCK, tok);
        *rest = tok->next;
        return n;
      }
    }
    n->lhs = labeled_stmt(rest, tok, in_block);
    return n;
  }

  if (equal(tok, "__attribute__") || equal(tok, "__attribute") || is_attr_list(tok)) {
    Token *start = tok;
    if (stmt_attributes(rest, tok))
      return new_node(ND_BLOCK, start);
    stmt_in_block = in_block;
    return stmt(rest, *rest);
  }

  if (equal(tok, "__extension__") && !is_typename(tok->next))
    return stmt(rest, tok->next);

  if (equal(tok, "__label__")) {
    while (!equal(tok, ";"))
      tok = tok->next;
    *rest = tok->next;
    return new_node(ND_BLOCK, tok);
  }

  if (equal(tok, "__andoc_pragma_pack")) {
    *rest = pragma_pack(tok);
    return new_node(ND_BLOCK, tok);
  }
  if (equal(tok, "__andoc_pragma_visibility")) {
    *rest = pragma_visibility(tok);
    return new_node(ND_BLOCK, tok);
  }
  if (equal(tok, "__andoc_pragma_weak")) {
    *rest = pragma_weak(tok);
    return new_node(ND_BLOCK, tok);
  }
  if (equal(tok, "__andoc_pragma_fenv")) {
    *rest = pragma_fenv(tok);
    return new_node(ND_BLOCK, tok);
  }
  if (equal(tok, "__andoc_pragma_target")) {
    *rest = pragma_target(tok);
    return new_node(ND_BLOCK, tok);
  }

  if (equal(tok, "asm") || equal(tok, "__asm") || equal(tok, "__asm__"))
    return asm_node(rest, tok);

  if (opt_eh_syntax) {
    Node *n = eh_syntax_stmt(rest, tok);
    if (n)
      return n;
  }

  Node *e = expr(&tok, tok);
  *rest = skip(tok, ";");
  add_type(e);
  check_discarded(e);
  return expr_stmt(e, e->tok);
}

// The token after any __attribute__((...)) groups and C23 [[...]] attribute
// lists at tok.
static Token *skip_attr_specs(Token *tok) {
  for (;;) {
    if ((equal(tok, "__attribute__") || equal(tok, "__attribute")) && equal(tok->next, "(")) {
      tok = skip_parens(tok->next);
    } else if (equal(tok, "[") && equal(tok->next, "[")) {
      tok = skip_parens(tok);
    } else {
      return tok;
    }
  }
}

// True if the attributes at tok begin a statement, not a declaration: an
// attribute-only null statement (`__attribute__((fallthrough));`) or a
// statement that cannot start a declaration.
static bool attr_starts_stmt(Token *tok) {
  Token *t = skip_attr_specs(tok);
  if (t == tok)
    return false;
  return equal(t, ";") || !is_typename(t);
}

static Node *compound_stmt(Token **rest, Token *tok) {
  Node *blk = new_node(ND_BLOCK, tok);
  Node head = {0};
  Node *cur = &head;
  tok = skip(tok, "{");
  enter_scope()->is_body = next_block_is_body;
  next_block_is_body = false;
  struct VmDecl *vm = cur_vm;
  bool cx_limited = cx_limited_range;
  while (!equal(tok, "}")) {
    if (tok->kind == TK_EOF)
      error_tok(tok, "unterminated compound statement");
    if (pending_fallthrough)
      check_fallthrough(tok);
    bool is_label = tok->kind == TK_IDENT && equal(tok->next, ":");
    if (equal(tok, "__andoc_pragma_pack") || equal(tok, "__andoc_pragma_visibility") ||
        equal(tok, "__andoc_pragma_weak") || equal(tok, "__andoc_pragma_fenv") ||
        equal(tok, "__andoc_pragma_target")) {
      cur = cur->next = stmt(&tok, tok);
      continue;
    }
    if (static_assertion(&tok, tok))
      continue;
    if (attr_starts_stmt(tok)) {
      if (!stmt_attributes(&tok, tok)) {
        stmt_in_block = true;
        cur = cur->next = stmt(&tok, tok);
      }
      continue;
    }
    if (!is_label && is_typename(tok) && !(equal(tok, "__extension__") && !is_typename(tok->next))) {
      Node *decls = declaration(&tok, tok);
      if (decls) {
        append_node(&cur->next, decls);
        while (cur->next)
          cur = cur->next;
      }
      continue;
    }
    stmt_in_block = true;
    cur = cur->next = stmt(&tok, tok);
  }
  leave_scope();
  cur_vm = vm;
  cx_limited_range = cx_limited;
  blk->body = head.next;
  *rest = tok->next;
  return blk;
}

//
// Function definitions
//

// Parameter VLA sizes are created before the function is known (cur_fn is
// NULL), so they are attached to the function's locals here.
static void attach_size_vars(Node *n) {
  if (!n)
    return;
  if (n->kind == ND_VAR && n->var && n->var->is_local) {
    bool found = false;
    for (Obj *o = cur_fn->locals; o; o = o->next)
      if (o == n->var)
        found = true;
    if (!found) {
      n->var->next = cur_fn->locals;
      cur_fn->locals = n->var;
    }
  }
  attach_size_vars(n->lhs);
  attach_size_vars(n->rhs);
}

void resolve_gotos(void) {
  for (Node *g = pending_gotos; g; g = nx(g)->goto_next) {
    Node *l = hashmap_get(&cur_labels, nx(g)->label);
    if (!l)
      error_tok(g->tok, "use of undeclared label '%s'", nx(g)->label);
    nxw(g)->unique_label = nx(l)->unique_label;
    if (g->kind == ND_GOTO && nx(l)->vm_scope) {
      struct VmDecl *vm = nx(g)->vm_scope;
      while (vm && vm != nx(l)->vm_scope)
        vm = vm->up;
      if (!vm)
        error_tok(g->tok, "goto jumps into the scope of a variably modified type");
    }
  }
  pending_gotos = NULL;
}

static bool is_defined(Obj *fn) { return fn->body || fn->lazy; }

// Parses the body of fn at tok, whose parameters are in param_scope.
static void function_body(Token **rest, Token *tok, Obj *fn, Scope *param_scope, Token *name) {
  cur_fn = fn;
  cur_ref_owner = fn;
  cur_func_str = NULL;
  memset(&cur_labels, 0, sizeof(cur_labels));
  pending_gotos = NULL;
  cur_brk_label = NULL;
  cur_cont_label = NULL;
  cur_brk_node = NULL;
  cur_switch = NULL;
  cur_vm = NULL;
  pending_fallthrough = NULL;

  // The scope of the parameter list goes on in the body (tags declared there).
  scope = param_scope;
  for (Obj *p = fn->params; p; p = p->next) {
    if (is_incomplete(p->ty))
      error_tok(p->tok, "parameter '%s' has the incomplete type '%s'", p->name, type_str(p->ty));
    if (p->name[0]) {
      push_var(scope, p->tok->loc, p->tok->len)->var = p;
    } else if (opt_c_version < 202311) {
      diag_tok(p->tok, DG_OFF, "pedantic", "a parameter of a function definition without a name");
    }
  }

  // VLA sizes for parameter types run before the body.
  Node *pre = flush_vla_pending(tok);
  if (pre) {
    attach_size_vars(pre);
  }

  next_block_is_body = true;
  Node *body = compound_stmt(&tok, tok);
  if (pre) {
    pre->next = body->body;
    body->body = pre;
  }
  resolve_gotos();

  // main() returns 0 when control reaches the end of its body.
  if (!strcmp(fn->name, "main") && fn->ty->return_ty->kind == TY_INT) {
    Node *r = new_node(ND_RETURN, name);
    r->lhs = new_int_node(0, ty_int, name);
    append_node(&body->body, r);
  }
  leave_scope();
  fn->body = body;
  cur_fn = NULL;
  cur_ref_owner = NULL;
  *rest = tok;
}

// Headers define many small functions of which a file uses few. The body of an
// inline function of a system header is parsed at the end of the file, and only
// if something refers to the function. What the body names was declared before
// it, and nothing at file scope can give these names another meaning later.
typedef struct LazyBody {
  Token *body, *name;
  Scope *params;
  int pack;
  bool cx_limited;
} LazyBody;

static bool any_lazy;

// The token after the block at tok, or NULL.
static Token *skip_block(Token *tok) {
  int depth = 0;
  for (; tok->kind != TK_EOF; tok = tok->next) {
    if (tok->kind != TK_PUNCT || tok->len != 1)
      continue;
    if (*tok->loc == '{')
      depth++;
    else if (*tok->loc == '}' && --depth == 0)
      return tok->next;
  }
  return NULL;
}

static bool postpone_body(Token **rest, Token *tok, Obj *fn, Scope *params, Token *name) {
  if (!fn->is_inline || !(fn->is_static || (fn->is_gnu_inline && fn->is_extern)) || fn->is_used_attr ||
      fn->constructor_prio > 0 || fn->destructor_prio > 0 || vla_pending || !in_system_header(name))
    return false;
  Token *end = skip_block(tok);
  if (!end)
    return false;
  fn->lazy = xcalloc(1, sizeof(LazyBody));
  *fn->lazy = (LazyBody){tok, name, params, pack_cur, cx_limited_range};
  fn->body = NULL;
  any_lazy = true;
  scope = params;
  leave_scope();
  *rest = end;
  return true;
}

// Parses the bodies that o needs, directly or not.
static void parse_needed(Obj *o) {
  if (o->is_live)
    return;
  o->is_live = true;
  if (o->lazy) {
    LazyBody *l = o->lazy;
    Token *end;
    o->lazy = NULL;
    pack_cur = l->pack;
    cx_limited_range = l->cx_limited;
    function_body(&end, l->body, o, l->params, l->name);
  }
  for (int i = 0; i < o->refs.len; i++) {
    Obj *t = find_global(o->refs.data[i]);
    if (t)
      parse_needed(t);
  }
  Obj *t = o->alias_target ? find_global(o->alias_target) : NULL;
  if (t)
    parse_needed(t);
}

static void parse_lazy_bodies(void) {
  if (!any_lazy)
    return;
  for (Obj *o = globals_head; o; o = o->next)
    if (!o->lazy)
      parse_needed(o);
  for (Obj *o = globals_head; o; o = o->next) {
    o->is_live = false;       // compute_liveness() decides
    if (o->lazy)
      o->is_definition = false;
  }
}

static void function_definition(Token **rest, Token *tok, Type *fty, Token *name, Attr *attr) {
  Obj *params = last_params;

  Scope *param_scope = last_param_scope;

  if (attr->is_typedef || attr->is_auto || attr->is_register || attr->is_tls)
    error_tok(name, "invalid storage class for the function '%.*s'", name->len, name->loc);
  if (fty->return_ty->kind != TY_VOID && is_incomplete(fty->return_ty))
    error_tok(name, "'%.*s' returns the incomplete type '%s'", name->len, name->loc, type_str(fty->return_ty));

  // K&R parameter declarations between ')' and '{'
  if (fty->is_oldstyle && !equal(tok, "{")) {
    while (!equal(tok, "{")) {
      Attr a2;
      init_attr(&a2);
      Type *b = declspec(&tok, tok, &a2);
      for (;;) {
        Token *nm = NULL;
        Type *t = declarator(&tok, tok, b, &nm, &a2);
        if (t->kind == TY_FLOAT)
          t = ty_double;
        else if (is_integer(t) && !is_bitint(t) && t->size < 4)
          t = ty_int;
        else if (t->kind == TY_ARRAY)
          t = pointer_to(t->base);
        Obj *p = params;
        while (p && nm && !(strlen(p->name) == (size_t)nm->len && !strncmp(p->name, nm->loc, nm->len)))
          p = p->next;
        if (!p || !nm)
          error_tok(nm ? nm : tok, "a declaration for something that is not a parameter");
        p->ty = t;
        if (!equal(tok, ","))
          break;
        tok = tok->next;
      }
      tok = skip(tok, ";");
    }
  }

  Obj *prev = find_global_obj(tok_name(name));
  if (prev && is_defined(prev) && !prev->is_gnu_inline)
    error_tok(name, "redefinition of '%.*s'", name->len, name->loc);
  Obj *fn = declare_global(name, fty, attr, true);
  if (!attr->is_gnu_inline && fn->is_gnu_inline)
    fn->is_gnu_inline = false;      // a real definition replaces the inline one
  fn->is_definition = true;
  fn->is_function = true;
  fn->is_variadic_def = fty->is_variadic;
  fn->params = params;
  fn->is_static = fn->is_static || (attr && attr->is_static);
  // Locals are prepended as they are created, so the parameter chain
  // becomes the tail of fn->locals.
  fn->locals = params;

  fn->fenv_access |= fenv_access;
  fn->lazy = NULL;
  if (!postpone_body(rest, tok, fn, param_scope, name))
    function_body(rest, tok, fn, param_scope, name);
}

//
// File scope
//

static void global_declaration(Token **rest, Token *tok) {
  Attr attr;
  init_attr(&attr);
  Token *start = tok;
  if (is_attr_list(tok) && equal(skip_attr_specs(tok), ";")) {   // an attribute declaration
    parse_attributes(&tok, tok, &attr);
    if (attr.fallthrough_tok)
      error_tok(attr.fallthrough_tok, "'fallthrough' outside of a switch statement");
    *rest = tok->next;
    return;
  }
  auto_infer_ok = true;
  Type *base = declspec(&tok, tok, &attr);
  auto_infer_ok = false;
  if (equal(tok, ";")) {
    if (!base)
      error_tok(tok, "type name expected");
    if (attr.is_constexpr || attr.inline_tok || attr.noreturn_tok || attr.alignas_tok || attr.fallthrough_tok ||
        attr.is_auto || attr.is_register)
      error_tok(start, "a declaration that declares nothing has specifiers or attributes for one");
    *rest = tok->next;
    return;
  }
  if (attr.is_auto && base)
    error_tok(start, "'auto' at file scope");

  for (bool first = true;; first = false) {
    Attr va = attr;
    Token *name = NULL;
    Type *ty = declarator(&tok, tok, base ? base : ty_int, &name, &va);
    if (!name)
      error_tok(tok, "expected a name");
    StringArray refs = {0};
    if (!base) {
      if (ty != ty_int)
        error_tok(name, "'auto' must declare a plain identifier");
      ty = infer_type(tok, &va, name, true, &refs);
    }
    check_declaration(&va, ty, name);
    if (attr.is_register) {
      // Only the stack pointer: register unsigned long sp asm("rsp");
      if (!va.asm_name)
        error_tok(start, "'register' at file scope");
      Obj *o = new_obj(tok_name(name), ty, name);
      o->is_local = true;
      set_register(o, &va, name);
      if (!is_stack_pointer(o))
        error_tok(name, "a global register variable can only be the stack pointer");
      push_new_var(scope, name, o);
      if (!equal(tok, ","))
        break;
      tok = tok->next;
      continue;
    }
    ty = check_constexpr_decl(&va, ty, name, equal(tok, "="));
    if (is_vm_type(ty))
      error_tok(name, "variably modified type at file scope");

    if (va.is_typedef) {
      if (equal(tok, "="))
        error_tok(tok, "a typedef cannot be initialized");
      push_typedef(name, typedef_type(ty, &va), va.deprecated);
    } else if (ty->kind == TY_FUNC &&
               (equal(tok, "{") || (ty->is_oldstyle && !equal(tok, ";") && !equal(tok, ",")))) {
      if (!first)
        error_tok(tok, "expected ';'");
      if (ty == base)
        error_tok(name, "a function definition needs a parameter list in its declarator");
      function_definition(&tok, tok, ty, name, &va);
      vla_pending = NULL;
      *rest = tok;
      return;
    } else if (ty->kind == TY_FUNC) {
      if (equal(tok, "="))
        error_tok(tok, "a function cannot be initialized");
      declare_global(name, ty, &va, false);
    } else {
      if (va.is_constexpr)
        va.is_static = true;   // file-scope constexpr: internal linkage, like static const
      Obj *o = declare_global(name, ty, &va, false);
      for (int i = 0; i < refs.len; i++)
        strarray_push(&o->refs, refs.data[i]);
      if (va.is_constexpr)
        constexpr_register(o);
      if (equal(tok, "=")) {
        if (o->is_definition)
          error_tok(name, "redefinition of '%.*s'", name->len, name->loc);
        if (is_incomplete(ty) && ty->kind != TY_ARRAY)
          error_tok(name, "'%.*s' has the incomplete type '%s'", name->len, name->loc, type_str(ty));
        if (ty->kind == TY_ARRAY && ty->array_len >= 0)
          o->ty = ty;
        global_init(o, &tok, tok->next);
      } else if (!va.is_extern && !o->is_definition) {
        o->is_tentative = true;   // becomes .bss unless a later declaration defines it
      }
    }
    vla_pending = NULL;

    if (equal(tok, ",")) {
      tok = tok->next;
      continue;
    }
    break;
  }
  *rest = skip(tok, ";");
}

// Reachability: a function or variable is emitted when it is a root or is
// referenced (transitively) from a root. Roots are external definitions,
// __attribute__((used)), constructors/destructors, and all data definitions.
static void check_isa(Obj *fn, Obj *t) {
  unsigned needs = target.arch == ARCH_X86_64 ? ISA_AVX | ISA_AVX2 | ISA_FMA | ISA_F16C : 0;
  if (t->is_always_inline && fn->is_function && (t->isa & ~fn->isa & needs))
    error_tok(fn->tok, "inlining failed in call to always_inline '%s' in '%s': target specific option mismatch", t->name,
              fn->name);
}

static void mark_live(Obj *o) {
  if (o->is_live)
    return;
  o->is_live = true;
  if (o->is_function && o->is_definition && (o->isa & ISA_MISSING))
    error_tok(o->tok, "'%s' is for a processor feature that is not supported", o->name);
  if (o->avx_tok)
    error_tok(o->avx_tok, "vectors of 32 bytes and AVX instructions need the target option -mavx");
  for (int i = 0; i < o->refs.len; i++) {
    Obj *t = find_global(o->refs.data[i]);
    if (!t)
      continue;
    check_isa(o, t);
    mark_live(t);
  }
  if (o->alias_target) {
    Obj *t = find_global(o->alias_target);
    if (t)
      mark_live(t);
  }
}

static void compute_liveness(void) {
  for (Obj *o = globals_head; o; o = o->next) {
    if (o->is_function) {
      o->is_root = (!o->is_static && (!o->is_inline || o->is_extern) && !(o->is_gnu_inline && o->is_extern)) ||
                   o->is_used_attr ||
                   o->constructor_prio > 0 || o->destructor_prio > 0;
    } else {
      // Every data definition is emitted (codegen_common.c), so whatever its
      // initializer points at must be emitted too, even if nothing uses it.
      o->is_root = !o->emit_on_use && (!o->is_static || o->is_used_attr || o->is_definition);
    }
  }
  for (Obj *o = globals_head; o; o = o->next)
    if (o->is_root)
      mark_live(o);
  for (Obj *o = globals_head; o; o = o->next)
    if (o->emit_on_use && o->is_live)
      o->is_definition = true;
}

//
// Objects that bitint.c creates while it rewrites the functions
//

Obj *new_local_in(Obj *fn, Type *ty, Token *tok) {
  cur_fn = fn;
  Obj *o = new_lvar("", ty, tok);
  cur_fn = NULL;
  return o;
}

// A constant object with ty->size bytes of data, referenced by fn.
Obj *new_const_object(Type *ty, char *data, Obj *fn, Token *tok) {
  Obj *o = new_anon_gvar(const_qualify(ty), tok);
  o->init_data = data;
  strarray_push(&fn->refs, o->name);
  return o;
}

// The runtime library function `name`, referenced by fn.
Obj *runtime_function(char *name, Type *fty, Obj *fn, Token *tok) {
  Obj *o = find_global_obj(name);
  if (!o) {
    o = new_obj(name, fty, tok);
    o->is_function = true;
    o->is_extern = true;
    add_global(o);
  }
  strarray_push(&fn->refs, name);
  return o;
}

Obj *find_global(char *name) {
  return hashmap_get(&global_map, name);
}

// Emulated TLS, after liveness (references are recorded by name): each
// thread-local object becomes its control block
//   __emutls_v.<name> = { size, align, 0, &__emutls_t.<name> or 0 }
// keeping the variable's linkage and visibility, and a non-zero initializer
// moves to the local template __emutls_t.<name>.
static void lower_emutls(void) {
  for (Obj *o = globals_head; o; o = o->next) {
    if (!o->is_tls || o->is_function)
      continue;
    char *sym = o->asm_name ? o->asm_name : o->name;
    o->is_tls = false;
    o->is_common = false;
    Type *elem = o->ty;
    int64_t size = elem->size < 0 ? 0 : elem->size;
    int64_t align = o->align ? o->align : 1;

    Obj *tmpl = NULL;
    if (o->is_definition && o->init_data) {
      bool nonzero = o->rel != NULL;
      for (int64_t i = 0; i < size && !nonzero; i++)
        nonzero = o->init_data[i] != 0;
      if (nonzero) {
        tmpl = new_obj(format("__emutls_t.%s", sym), elem, o->tok);
        tmpl->is_static = true;
        tmpl->is_definition = true;
        tmpl->is_live = true;
        tmpl->align = align;
        tmpl->init_data = o->init_data;
        tmpl->rel = o->rel;
        add_global(tmpl);
      }
    }

    o->asm_name = NULL;
    o->name = format("__emutls_v.%s", sym);
    o->ty = array_of(ty_intptr, 4);
    o->align = 8;
    o->rel = NULL;
    if (o->is_definition) {
      int64_t *ctl = xcalloc(4, sizeof(int64_t));
      ctl[0] = size;
      ctl[1] = align;
      o->init_data = (char *)ctl;
      if (tmpl) {
        Relocation *r = xcalloc(1, sizeof(Relocation));
        r->offset = 24;
        r->label = &tmpl->name;
        o->rel = r;
      }
    } else {
      o->init_data = NULL;
    }
  }
}

TopAsm *top_asms;

static void push_top_level_asm(Token *text) {
  static TopAsm **end = &top_asms;
  *end = xcalloc(1, sizeof(TopAsm));
  (*end)->tok = text;
  end = &(*end)->next;
}

// Text for the assembler that the compiler made itself; tok is for errors.
void add_top_level_asm(char *text, Token *tok) {
  Token *t = arena_alloc(sizeof(Token));
  *t = *tok;
  t->str = text;
  push_top_level_asm(t);
}

Token *top_level_asm(Token *tok) {
  tok = tok->next;
  while (equal(tok, "volatile") || equal(tok, "__volatile__") || equal(tok, "__volatile") ||
         equal(tok, "inline") || equal(tok, "__inline__") || equal(tok, "__inline"))
    tok = tok->next;
  tok = skip(tok, "(");
  if (tok->kind != TK_STR || tok->ty->base->size != 1)
    error_tok(tok, "expected a string literal");
  push_top_level_asm(concat_strings(&tok, tok));
  if (equal(tok, ":"))
    error_tok(tok, "a top-level asm cannot have operands");
  return skip(skip(tok, ")"), ";");
}

void parse_begin(void) {
  globals_head = NULL;
  globals_tail = NULL;
  global_scope = xcalloc(1, sizeof(Scope));
  scope = global_scope;
  pack_depth = 0;
  pack_cur = 0;
  vis_depth = 0;
  vis_cur = 0;
  vla_pending = NULL;
}


Obj *parse(Token *tok) {
  parse_begin();
  while (tok->kind != TK_EOF) {
    if (static_assertion(&tok, tok))
      continue;
    if (equal(tok, "__andoc_pragma_pack")) {
      tok = pragma_pack(tok);
      continue;
    }
    if (equal(tok, "__andoc_pragma_visibility")) {
      tok = pragma_visibility(tok);
      continue;
    }
    if (equal(tok, "__andoc_pragma_weak")) {
      tok = pragma_weak(tok);
      continue;
    }
    if (equal(tok, "__andoc_pragma_fenv")) {
      tok = pragma_fenv(tok);
      continue;
    }
    if (equal(tok, "__andoc_pragma_target")) {
      tok = pragma_target(tok);
      continue;
    }
    if (equal(tok, "asm") || equal(tok, "__asm") || equal(tok, "__asm__")) {
      tok = top_level_asm(tok);
      continue;
    }
    if (equal(tok, ";")) {
      tok = tok->next;
      continue;
    }
    global_declaration(&tok, tok);
  }
  return parse_end();
}

// What follows the last declaration, in C and in C++.
Obj *parse_end(void) {
  parse_lazy_bodies();
  // Tentative definitions (C11 6.9.2): with no real definition in the
  // file, `int x;` defines x zero-initialized.
  for (Obj *o = globals_head; o; o = o->next) {
    if (o->is_tentative && !o->is_definition && !o->is_function) {
      o->is_definition = true;
      o->is_common = opt_fcommon && !o->is_static && !o->is_tls;
      if (o->ty->kind == TY_ARRAY && o->ty->array_len < 0)
        o->ty = array_of(o->ty->base, 1);  // int a[]; -> one element
      if (is_incomplete(o->ty))
        error_tok(o->tok, "'%s' has the incomplete type '%s'", o->name, type_str(o->ty));
      o->align = MAX(o->align, o->ty->align);   // the type may have been completed since
    }
  }

  if (bitint_types)
    lower_bitints(globals_head);
  if (complex_types)
    lower_complex(globals_head);
  if (have_halfs)
    lower_halfs(globals_head);
  if (have_vectors)
    lower_vectors(globals_head);
  compute_liveness();
  if (use_emutls())
    lower_emutls();

  // __declspec(dllexport) definitions: elf_write.c turns this list into the
  // object's .andoc.exports section for the PE linker.
  dll_exports = (StringArray){0};
  for (Obj *o = globals_head; o; o = o->next)
    if (o->is_dllexport && o->is_definition && !o->is_local)
      strarray_push(&dll_exports, o->asm_name ? o->asm_name : o->name);
  return globals_head;
}
