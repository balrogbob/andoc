// type.c - C types: the ty_* singletons, type constructors, compatibility
// (C11 6.2.7) and add_type(), which gives every expression its result type
// and inserts the usual arithmetic conversions and pointer scaling.
#include "andoc.h"

Type *ty_void;
Type *ty_bool;

Type *ty_char;
Type *ty_schar;
Type *ty_short;
Type *ty_int;
Type *ty_long;
Type *ty_llong;

Type *ty_uchar;
Type *ty_ushort;
Type *ty_uint;
Type *ty_ulong;
Type *ty_ullong;
Type *ty_intptr;     // pointer-sized signed/unsigned integers (long long when long is 4 bytes)
Type *ty_uintptr;

Type *ty_float;
Type *ty_double;
Type *ty_ldouble;
Type *ty_int128;     // __int128 (16 bytes, align 16)
Type *ty_uint128;    // unsigned __int128
Type *bitint_types;
// The unqualified types that bitint_type() has made.
static Type *small_bitint[2][65];
static Type **wide_bitint;
static int nwide_bitint;

static Type *new_type(TypeKind kind, int size, int align) {
  Type *ty = xcalloc(1, sizeof(Type));
  ty->kind = kind;
  ty->size = size;
  ty->align = align;
  return ty;
}

static Type *new_unsigned(TypeKind kind, int size) {
  Type *ty = new_type(kind, size, size);
  ty->is_unsigned = true;
  return ty;
}

void init_types(void) {
  bitint_types = NULL;
  nwide_bitint = 0;
  memset(small_bitint, 0, sizeof(small_bitint));
  ty_void = new_type(TY_VOID, 1, 1);
  ty_bool = new_unsigned(TY_BOOL, 1);

  ty_char = new_type(TY_CHAR, 1, 1);
  ty_char->is_unsigned = target.char_is_unsigned;
  ty_schar = new_type(TY_CHAR, 1, 1);
  ty_short = new_type(TY_SHORT, 2, 2);
  ty_int = new_type(TY_INT, 4, 4);
  ty_long = new_type(TY_LONG, target.long_size, target.long_size);
  ty_llong = new_type(TY_LLONG, 8, 8);

  ty_uchar = new_unsigned(TY_CHAR, 1);
  ty_ushort = new_unsigned(TY_SHORT, 2);
  ty_uint = new_unsigned(TY_INT, 4);
  ty_ulong = new_unsigned(TY_LONG, target.long_size);
  ty_ullong = new_unsigned(TY_LLONG, 8);

  ty_intptr = target.long_size == 8 ? ty_long : ty_llong;
  ty_uintptr = target.long_size == 8 ? ty_ulong : ty_ullong;

  ty_float = new_type(TY_FLOAT, 4, 4);
  ty_double = new_type(TY_DOUBLE, 8, 8);
  ty_ldouble = new_type(TY_LDOUBLE, target.long_double_size, target.long_double_size);
  ty_int128 = new_type(TY_INT128, 16, 16);
  ty_uint128 = new_unsigned(TY_INT128, 16);
}

bool is_integer(Type *ty) {
  switch (ty->kind) {
  case TY_BOOL:
  case TY_CHAR:
  case TY_SHORT:
  case TY_INT:
  case TY_LONG:
  case TY_LLONG:
  case TY_INT128:
  case TY_BITINT:
  case TY_ENUM:
    return true;
  default:
    return false;
  }
}

bool is_flonum(Type *ty) {
  return ty->kind == TY_FLOAT || ty->kind == TY_DOUBLE || ty->kind == TY_LDOUBLE;
}

bool is_numeric(Type *ty) {
  return is_integer(ty) || is_flonum(ty);
}

bool is_struct_or_union(Type *ty) {
  return ty->kind == TY_STRUCT || ty->kind == TY_UNION;
}

Type *copy_type(Type *ty) {
  Type *t = xcalloc(1, sizeof(Type));
  *t = *ty;
  t->origin = ty;
  if (t->kind == TY_BITINT) {
    t->next_bitint = bitint_types;
    bitint_types = t;
  }
  return t;
}

// _BitInt(width). Up to 64 bits: size and alignment of the smallest standard
// integer type that holds it (x86-64 psABI, AAPCS64, and clang on Windows).
// Above: 64-bit limbs with alignment 8 on x86-64, 128-bit limbs with
// alignment 16 on AArch64.
Type *bitint_type(int width, bool is_unsigned) {
  Type **slot = NULL;
  if (width <= 64) {
    slot = &small_bitint[is_unsigned][width];
    if (*slot)
      return *slot;
  } else {
    for (int i = 0; i < nwide_bitint; i++)
      if (wide_bitint[i]->bit_width == width && wide_bitint[i]->is_unsigned == is_unsigned)
        return wide_bitint[i];
  }
  int size, align;
  if (width <= 64) {
    size = width <= 8 ? 1 : width <= 16 ? 2 : width <= 32 ? 4 : 8;
    align = size;
  } else {
    align = target.arch == ARCH_ARM64 ? 16 : 8;
    size = (width + align * 8 - 1) / (align * 8) * align;
  }
  Type *ty = new_type(TY_BITINT, size, align);
  ty->is_unsigned = is_unsigned;
  ty->bit_width = width;
  ty->next_bitint = bitint_types;
  bitint_types = ty;
  if (slot) {
    *slot = ty;
  } else {
    if (nwide_bitint % 16 == 0)
      wide_bitint = realloc(wide_bitint, sizeof(Type *) * (nwide_bitint + 16));
    wide_bitint[nwide_bitint++] = ty;
  }
  return ty;
}

int int_width(Type *ty) {
  return ty->kind == TY_BITINT ? ty->bit_width : ty->kind == TY_BOOL ? 1 : ty->size * 8;
}

Type *pointer_to(Type *base) {
  Type *ty = new_unsigned(TY_PTR, 8);
  ty->base = base;
  return ty;
}

Type *func_type(Type *return_ty) {
  Type *ty = new_type(TY_FUNC, 1, 1);
  ty->return_ty = return_ty;
  return ty;
}

Type *array_of(Type *base, int size) {
  Type *ty = new_type(TY_ARRAY, size < 0 ? 0 : base->size * size, base->align);
  ty->base = base;
  ty->array_len = size;
  return ty;
}

Type *vla_of(Type *base, Node *expr) {
  Type *ty = new_type(TY_VLA, 0, base->align);
  ty->base = base;
  ty->vla_len = expr;
  return ty;
}

Type *enum_type(void) {
  return new_type(TY_ENUM, 4, 4);
}

Type *struct_type(void) {
  return new_type(TY_STRUCT, 0, 1);
}

// A token that only carries a name (used for built-in struct members).
static Token *builtin_name(char *name) {
  static File *file;
  if (!file) {
    file = xcalloc(1, sizeof(File));
    file->name = "<built-in>";
    file->contents = "";
  }
  Token *tok = xcalloc(1, sizeof(Token));
  tok->kind = TK_IDENT;
  tok->loc = name;
  tok->len = strlen(name);
  tok->file = file;
  tok->filename = file->name;
  tok->line_no = 1;
  return tok;
}

static Member *builtin_member(char *name, Type *ty, int offset, int idx) {
  Member *m = xcalloc(1, sizeof(Member));
  m->name = builtin_name(name);
  m->tok = m->name;
  m->ty = ty;
  m->align = ty->align;
  m->offset = offset;
  m->idx = idx;
  return m;
}

// Target-specific __builtin_va_list. See docs/DESIGN.md ("ABI notes").
Type *va_list_type(void) {
  if (target.ms_abi)
    return pointer_to(ty_char);   // Microsoft x64: va_list is char *
  Type *st = struct_type();
  if (target.arch == ARCH_X86_64) {
    Type *uint_ty = ty_uint;
    Member *m1 = builtin_member("gp_offset", uint_ty, 0, 0);
    Member *m2 = builtin_member("fp_offset", uint_ty, 4, 1);
    Member *m3 = builtin_member("overflow_arg_area", pointer_to(ty_void), 8, 2);
    Member *m4 = builtin_member("reg_save_area", pointer_to(ty_void), 16, 3);
    m1->next = m2;
    m2->next = m3;
    m3->next = m4;
    st->members = m1;
    st->size = 24;
    st->align = 8;
    return array_of(st, 1);
  }
  Member *m1 = builtin_member("__stack", pointer_to(ty_void), 0, 0);
  Member *m2 = builtin_member("__gr_top", pointer_to(ty_void), 8, 1);
  Member *m3 = builtin_member("__vr_top", pointer_to(ty_void), 16, 2);
  Member *m4 = builtin_member("__gr_offs", ty_int, 24, 3);
  Member *m5 = builtin_member("__vr_offs", ty_int, 28, 4);
  m1->next = m2;
  m2->next = m3;
  m3->next = m4;
  m4->next = m5;
  st->members = m1;
  st->size = 32;
  st->align = 8;
  return st;
}

// Follow copy_type() links back to the type the copies were made from.
static Type *canonical(Type *ty) {
  while (ty->origin)
    ty = ty->origin;
  return ty;
}

static bool is_compatible_quals(Type *t1, Type *t2) {
  return t1->is_const == t2->is_const && t1->is_volatile == t2->is_volatile &&
         t1->is_atomic == t2->is_atomic;
}

// Compatibility of two types, qualifiers of the pointed-to/element types
// included; the top-level qualifiers of t1 and t2 are ignored.
static bool compatible(Type *t1, Type *t2, bool top) {
  if (t1 == t2)
    return true;
  if (!top && !is_compatible_quals(t1, t2))
    return false;

  // Enumerated types are compatible with their underlying integer type.
  if (t1->kind == TY_ENUM || t2->kind == TY_ENUM) {
    Type *e = t1->kind == TY_ENUM ? t1 : t2;
    Type *o = e == t1 ? t2 : t1;
    if (o->kind == TY_ENUM)
      return e->size == o->size && e->is_unsigned == o->is_unsigned;
    if (!is_integer(o) || e->size != o->size || e->is_unsigned != o->is_unsigned)
      return false;
    return o->kind == TY_INT || o->kind == TY_LONG || o->kind == TY_LLONG;
  }

  if (t1->kind != t2->kind)
    return false;

  switch (t1->kind) {
  case TY_CHAR:
    // plain char, signed char and unsigned char are three distinct types
    return canonical(t1) == canonical(t2);
  case TY_BOOL:
  case TY_VOID:
  case TY_SHORT:
  case TY_INT:
  case TY_LONG:
  case TY_LLONG:
  case TY_INT128:
  case TY_BITINT:
  case TY_FLOAT:
  case TY_DOUBLE:
  case TY_LDOUBLE:
    return t1->is_unsigned == t2->is_unsigned && t1->bit_width == t2->bit_width;
  case TY_PTR:
    return compatible(t1->base, t2->base, false);
  case TY_ARRAY:
  case TY_VLA:
    if (!compatible(t1->base, t2->base, false))
      return false;
    if (t1->kind == TY_ARRAY && t2->kind == TY_ARRAY && t1->array_len >= 0 && t2->array_len >= 0)
      return t1->array_len == t2->array_len;
    return true;
  case TY_FUNC: {
    if (!compatible(t1->return_ty, t2->return_ty, false))
      return false;
    if (t1->is_variadic != t2->is_variadic)
      return false;
    if (t1->is_oldstyle || t2->is_oldstyle)
      return true;
    Type *p1 = t1->params, *p2 = t2->params;
    for (; p1 && p2; p1 = p1->next, p2 = p2->next)
      if (!compatible(p1->origin ? p1->origin : p1, p2->origin ? p2->origin : p2, true))
        return false;
    return !p1 && !p2;
  }
  case TY_STRUCT:
  case TY_UNION:
    return canonical(t1) == canonical(t2);
  default:
    return false;
  }
}

bool is_compatible(Type *t1, Type *t2) {
  return compatible(t1, t2, true);
}

//
// Conversions
//

// Integer promotion (C11 6.3.1.1) of an arithmetic type.
static Type *int_promote(Type *ty) {
  if (ty->kind == TY_ENUM) {
    if (ty->size > 4)
      return ty->is_unsigned ? ty_uintptr : ty_intptr;
    return ty->is_unsigned ? ty_uint : ty_int;
  }
  if (!is_integer(ty) || ty->kind == TY_BITINT)   // bit-precise types are not promoted
    return ty;
  if (ty->size < 4 || ty->kind == TY_BOOL)
    return ty_int;
  return ty;
}

static int int_rank(Type *ty) {
  switch (ty->kind) {
  case TY_CHAR:
  case TY_BOOL:
    return 1;
  case TY_SHORT:
    return 2;
  case TY_INT:
    return 3;
  case TY_LONG:
    return 4;
  case TY_LLONG:
    return 5;
  case TY_INT128:
    return 6;
  default:
    return 3;
  }
}

static Type *integer_of(int rank, bool is_unsigned) {
  switch (rank) {
  case 1: return is_unsigned ? ty_uchar : ty_schar;
  case 2: return is_unsigned ? ty_ushort : ty_short;
  case 3: return is_unsigned ? ty_uint : ty_int;
  case 4: return is_unsigned ? ty_ulong : ty_long;
  case 6: return is_unsigned ? ty_uint128 : ty_int128;
  default: return is_unsigned ? ty_ullong : ty_llong;
  }
}

// Usual arithmetic conversions (C11 6.3.1.8): the common real type of a and b.
static Type *arith_common(Type *a, Type *b) {
  if (a->kind == TY_LDOUBLE || b->kind == TY_LDOUBLE)
    return ty_ldouble;
  if (a->kind == TY_DOUBLE || b->kind == TY_DOUBLE)
    return ty_double;
  if (a->kind == TY_FLOAT || b->kind == TY_FLOAT)
    return ty_float;

  a = int_promote(a);
  b = int_promote(b);
  if (a->kind == TY_BITINT || b->kind == TY_BITINT) {
    // C23 6.3.1.1: the wider type has the higher rank; at equal width a
    // standard or extended type outranks a bit-precise one.
    int wa = int_width(a), wb = int_width(b);
    if (wa != wb)   // the wider type represents every value it must
      return wa > wb ? a : b;
    Type *r = a->kind == TY_BITINT ? b : a;
    if (r->kind == TY_BITINT || r->is_unsigned || (!a->is_unsigned && !b->is_unsigned))
      return r->kind == TY_BITINT && b->is_unsigned ? b : r->kind == TY_BITINT ? a : r;
    return integer_of(int_rank(r), true);
  }
  if (a->is_unsigned == b->is_unsigned) {
    return int_rank(a) >= int_rank(b) ? a : b;
  }
  Type *u = a->is_unsigned ? a : b;
  Type *s = a->is_unsigned ? b : a;
  if (int_rank(u) >= int_rank(s))
    return u;
  if (s->size > u->size)
    return s;
  return integer_of(int_rank(s), true);
}

// Node constructors used only while typing (new_cast is in parse.c).
static Node *new_node_like(NodeKind kind, Node *from, Type *ty) {
  Node *n = xcalloc(1, sizeof(Node));
  n->kind = kind;
  n->tok = from->tok;
  n->ty = ty;
  return n;
}

static Node *new_binop(NodeKind kind, Node *lhs, Node *rhs, Type *ty) {
  Node *n = new_node_like(kind, lhs, ty);
  n->lhs = lhs;
  n->rhs = rhs;
  return n;
}

static Node *new_long_num(Node *from, int64_t val) {
  Node *n = new_node_like(ND_NUM, from, ty_intptr);
  n->val = val;
  return n;
}

// Size in bytes of an element type, as an expression for pointer arithmetic.
static Node *elem_size_node(Node *from, Type *base) {
  if (base->kind == TY_VLA) {
    if (!base->vla_size)
      error_tok(from->tok, "internal error: VLA without a size object");
    Node *n = new_node_like(ND_VAR, from, base->vla_size->ty);
    n->var = base->vla_size;
    return n;
  }
  if (base->kind == TY_VOID || base->kind == TY_FUNC)
    return new_long_num(from, 1);
  return new_long_num(from, base->size);
}

static Node *cast_to(Node *expr, Type *ty) {
  return new_cast(expr, ty);
}

// Pointer arithmetic: scale the integer operand by the element size, so the
// backends only ever see integer ADD/SUB on 64-bit values.
static Node *scale_index(Node *idx, Node *from, Type *base) {
  Node *i = cast_to(idx, ty_intptr);
  Node *sz = elem_size_node(from, base);
  if (sz->kind == ND_NUM && sz->val == 1)
    return i;
  Node *m = new_binop(ND_MUL, i, sz, ty_intptr);
  m->tok = from->tok;
  return m;
}

static Type *ptr_base(Type *ty) {
  return ty->base;
}

static bool is_ptr_like(Type *ty) {
  return ty->kind == TY_PTR || ty->kind == TY_ARRAY || ty->kind == TY_VLA;
}

// Result pointer type for an array/pointer operand.
static Type *decayed(Type *ty) {
  if (ty->kind == TY_ARRAY || ty->kind == TY_VLA)
    return pointer_to(ty->base);
  if (ty->kind == TY_FUNC)
    return pointer_to(ty);
  return ty;
}

// Result type of a conditional expression operand pair (C11 6.5.15).
static Type *cond_type(Node *then, Node *els) {
  Type *a = then->ty, *b = els->ty;
  if (is_numeric(a) && is_numeric(b))
    return arith_common(a, b);
  if (a->kind == TY_VOID || b->kind == TY_VOID)
    return ty_void;
  if (is_struct_or_union(a) && is_struct_or_union(b))
    return a;
  if (is_ptr_like(a) || is_ptr_like(b)) {
    Type *pa = decayed(a), *pb = decayed(b);
    if (pa->kind == TY_PTR && pb->kind == TY_PTR) {
      if (pa->base->kind == TY_VOID)
        return pb;
      return pa;
    }
    if (pa->kind == TY_PTR && is_integer(b))
      return pa;
    if (pb->kind == TY_PTR && is_integer(a))
      return pb;
    return pa;
  }
  return a;
}

// Called with a node whose children are typed; sets node->ty and inserts
// conversions. Statement nodes are left untyped.
void add_type(Node *node) {
  if (!node || node->ty)
    return;

  if (node->kind == ND_MEMBER && node->member) {
    node->ty = node->member->ty;
    return;
  }

  switch (node->kind) {
  case ND_NULL_EXPR:
  case ND_MEMZERO:
  case ND_ASM:
  case ND_FENCE:
    node->ty = ty_void;
    return;

  case ND_NUM:
  case ND_VAR:
  case ND_VLA_PTR:
  case ND_MEMBER:
  case ND_FUNCALL:
  case ND_CAST:
  case ND_STMT_EXPR:
  case ND_VA_ARG:
  case ND_ALLOCA:
  case ND_BUILTIN:
  case ND_CAS:
  case ND_EXCH:
  case ND_ATOMIC_RMW:
  case ND_ATOMIC_LOAD:
  case ND_ATOMIC_STORE:
  case ND_VA_START:
  case ND_VA_COPY:
  case ND_LABEL_VAL:
    // Set by the parser, which knows the source type; nothing to infer
    // except the result of a call through a function type.
    if (node->kind == ND_FUNCALL && node->func_ty)
      node->ty = node->func_ty->return_ty;
    else if (node->kind == ND_ALLOCA || node->kind == ND_LABEL_VAL)
      node->ty = pointer_to(ty_void);
    else if (node->kind == ND_VA_COPY || node->kind == ND_VA_START)
      node->ty = ty_void;
    else if (node->kind == ND_ATOMIC_STORE)
      node->ty = ty_void;
    return;

  case ND_COMMA:
    add_type(node->rhs);
    node->ty = node->rhs->ty;
    return;

  case ND_ASSIGN:
    add_type(node->lhs);
    add_type(node->rhs);
    node->ty = node->lhs->ty;
    return;

  case ND_COND: {
    add_type(node->then);
    add_type(node->els);
    Type *t = cond_type(node->then, node->els);
    node->ty = t;
    if (t->kind != TY_VOID && node->then->ty != t && is_numeric(t))
      node->then = cast_to(node->then, t);
    if (t->kind != TY_VOID && node->els->ty != t && is_numeric(t))
      node->els = cast_to(node->els, t);
    if (is_ptr_like(node->then->ty) && t->kind == TY_PTR && node->then->ty != t)
      node->then = cast_to(node->then, t);
    if (is_ptr_like(node->els->ty) && t->kind == TY_PTR && node->els->ty != t)
      node->els = cast_to(node->els, t);
    return;
  }

  case ND_NOT:
  case ND_LOGAND:
  case ND_LOGOR:
  case ND_EQ:
  case ND_NE:
  case ND_LT:
  case ND_LE: {
    add_type(node->lhs);
    if (node->rhs)
      add_type(node->rhs);
    if (node->kind == ND_NOT || node->kind == ND_LOGAND || node->kind == ND_LOGOR) {
      node->ty = ty_int;
      return;
    }
    Type *a = node->lhs->ty, *b = node->rhs->ty;
    if (is_ptr_like(a) || is_ptr_like(b)) {
      if (is_integer(a))
        node->lhs = cast_to(node->lhs, decayed(b));
      else if (is_integer(b))
        node->rhs = cast_to(node->rhs, decayed(a));
    } else if (is_numeric(a) && is_numeric(b)) {
      Type *t = arith_common(a, b);
      if (node->lhs->ty != t)
        node->lhs = cast_to(node->lhs, t);
      if (node->rhs->ty != t)
        node->rhs = cast_to(node->rhs, t);
    }
    node->ty = ty_int;
    return;
  }

  case ND_ADDR:
    add_type(node->lhs);
    node->ty = pointer_to(node->lhs->ty);
    return;

  case ND_DEREF: {
    add_type(node->lhs);
    Type *base = node->lhs->ty;
    if (base->kind == TY_PTR || base->kind == TY_ARRAY || base->kind == TY_VLA) {
      if (base->base->kind == TY_VOID)
        error_tok(node->tok, "dereferencing a void pointer");
      node->ty = base->base;
      return;
    }
    if (base->kind == TY_FUNC) {
      node->ty = base;
      return;
    }
    error_tok(node->tok, "invalid pointer dereference");
  }

  case ND_NEG:
  case ND_BITNOT: {
    add_type(node->lhs);
    Type *t = int_promote(node->lhs->ty);
    if (!is_numeric(node->lhs->ty))
      error_tok(node->tok, "invalid operand");
    if (is_integer(t) && node->lhs->ty != t)
      node->lhs = cast_to(node->lhs, t);
    else if (is_flonum(t) && node->lhs->ty != t)
      node->lhs = cast_to(node->lhs, t);
    node->ty = t;
    return;
  }

  case ND_SHL:
  case ND_SHR: {
    add_type(node->lhs);
    add_type(node->rhs);
    Type *a = int_promote(node->lhs->ty);
    Type *b = int_promote(node->rhs->ty);
    if (!is_integer(node->lhs->ty) || !is_integer(node->rhs->ty))
      error_tok(node->tok, "invalid operands to shift");
    if (node->lhs->ty != a)
      node->lhs = cast_to(node->lhs, a);
    if (node->rhs->ty != b)
      node->rhs = cast_to(node->rhs, b);
    node->ty = a;
    return;
  }

  case ND_ADD: {
    add_type(node->lhs);
    add_type(node->rhs);
    Type *a = node->lhs->ty, *b = node->rhs->ty;
    if (is_numeric(a) && is_numeric(b)) {
      Type *t = arith_common(a, b);
      node->lhs = cast_to(node->lhs, t);
      node->rhs = cast_to(node->rhs, t);
      node->ty = t;
      return;
    }
    if (is_ptr_like(a) && is_integer(b)) {
      node->rhs = scale_index(node->rhs, node, ptr_base(a));
      node->ty = decayed(a);
      return;
    }
    if (is_integer(a) && is_ptr_like(b)) {
      Node *tmp = node->lhs;
      node->lhs = node->rhs;
      node->rhs = tmp;
      node->rhs = scale_index(node->rhs, node, ptr_base(node->lhs->ty));
      node->ty = decayed(node->lhs->ty);
      return;
    }
    error_tok(node->tok, "invalid operands");
  }

  case ND_SUB: {
    add_type(node->lhs);
    add_type(node->rhs);
    Type *a = node->lhs->ty, *b = node->rhs->ty;
    if (is_numeric(a) && is_numeric(b)) {
      Type *t = arith_common(a, b);
      node->lhs = cast_to(node->lhs, t);
      node->rhs = cast_to(node->rhs, t);
      node->ty = t;
      return;
    }
    if (is_ptr_like(a) && is_integer(b)) {
      node->rhs = scale_index(node->rhs, node, ptr_base(a));
      node->ty = decayed(a);
      return;
    }
    if (is_ptr_like(a) && is_ptr_like(b)) {
      // (p - q) / sizeof(*p)
      Node *diff = new_binop(ND_SUB, cast_to(node->lhs, ty_intptr),
                             cast_to(node->rhs, ty_intptr), ty_intptr);
      diff->tok = node->tok;
      Node *sz = elem_size_node(node, ptr_base(decayed(a)));
      node->kind = ND_DIV;
      node->lhs = diff;
      node->rhs = sz;
      node->ty = ty_intptr;
      return;
    }
    error_tok(node->tok, "invalid operands");
  }

  case ND_MUL:
  case ND_DIV:
  case ND_MOD:
  case ND_BITAND:
  case ND_BITOR:
  case ND_BITXOR: {
    add_type(node->lhs);
    add_type(node->rhs);
    Type *a = node->lhs->ty, *b = node->rhs->ty;
    if (!is_numeric(a) || !is_numeric(b))
      error_tok(node->tok, "invalid operands");
    if (node->kind == ND_MOD || node->kind == ND_BITAND || node->kind == ND_BITOR ||
        node->kind == ND_BITXOR) {
      if (is_flonum(a) || is_flonum(b))
        error_tok(node->tok, "invalid operands: floating-point operand");
    }
    Type *t = arith_common(a, b);
    node->lhs = cast_to(node->lhs, t);
    node->rhs = cast_to(node->rhs, t);
    node->ty = t;
    return;
  }

  default:
    // Statements and anything else the parser types directly.
    return;
  }
}

// Expose the promoted/common helpers to the parser through the same rules.
Type *usual_arith_type(Type *a, Type *b) {
  return arith_common(a, b);
}

Type *promoted_type(Type *ty) {
  return int_promote(ty);
}

Type *decay_type(Type *ty) {
  return decayed(ty);
}
