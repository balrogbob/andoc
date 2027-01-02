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
Type *ty_half[HALF_NUM];
Type *half_element[HALF_NUM];
Type *ty_double;
Type *ty_ldouble;
Type *ty_int128;     // __int128 (16 bytes, align 16)
Type *ty_uint128;    // unsigned __int128
Type *bitint_types;
// The unqualified types that bitint_type() has made.
static Type *small_bitint[2][65];
static Type **wide_bitint;
static int nwide_bitint;
Type *complex_types;
static Type *complex_of[TY_LDOUBLE + 1][2];   // by component kind and signedness

Type *ty_nullptr;    // nullptr_t
Type *ty_wchar;
Type *ty_char8;
Type *ty_char16;
Type *ty_char32;
static Type *va_list_ty;

// Follow copy_type() links back to the type the copies were made from.
Type *canonical(Type *ty) {
  while (ty->origin)
    ty = ty->origin;
  return ty;
}

const TypeX no_type_x;

TypeX *txw(Type *ty) {
  if (!ty->x || ty->x->owner != ty) {
    TypeX *x = arena_alloc(sizeof(TypeX));
    if (ty->x)
      *x = *ty->x;
    x->owner = ty;
    ty->x = x;
  }
  return ty->x;
}

static Type *new_type(TypeKind kind, int size, int align) {
  Type *ty = arena_alloc(sizeof(Type));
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

static Type *new_char_type(Type *like, int chr) {
  Type *ty = new_type(like->kind, like->size, like->align);
  ty->is_unsigned = like->is_unsigned;
  ty->chr = chr;
  return ty;
}

bool have_vectors;
bool opt_fp_contract;
static Type **vectors;     // all that vector_of() made
static int nvectors;

void init_types(void) {
  bitint_types = NULL;
  nwide_bitint = 0;
  memset(small_bitint, 0, sizeof(small_bitint));
  nvectors = 0;
  have_vectors = false;
  complex_types = NULL;
  memset(complex_of, 0, sizeof(complex_of));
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
  for (int i = 0; i < HALF_NUM; i++) {
    ty_half[i] = new_type(TY_HALF, 2, 2);
    txw(ty_half[i])->half = i;
    half_element[i] = copy_type(ty_half[i]);
    half_element[i]->origin = NULL;
  }
  have_halfs = false;
  ty_double = new_type(TY_DOUBLE, 8, 8);
  ty_ldouble = new_type(TY_LDOUBLE, target.long_double_size, target.long_double_size);
  ty_int128 = new_type(TY_INT128, 16, 16);
  ty_uint128 = new_unsigned(TY_INT128, 16);

  ty_nullptr = pointer_to(ty_void);
  ty_nullptr->is_nullptr = true;
  va_list_ty = NULL;

  bool wchar16 = target.os == OS_WINDOWS && !target.posix;
  ty_wchar = new_char_type(wchar16 ? ty_ushort : target.arch == ARCH_ARM64 ? ty_uint : ty_int, 1);
  ty_char8 = new_char_type(ty_uchar, 2);
  ty_char16 = new_char_type(ty_ushort, 3);
  ty_char32 = new_char_type(ty_uint, 4);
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
  return ty->kind == TY_FLOAT || ty->kind == TY_DOUBLE || ty->kind == TY_LDOUBLE || ty->kind == TY_HALF;
}

bool is_numeric(Type *ty) {
  return is_integer(ty) || is_flonum(ty) || ty->kind == TY_COMPLEX;
}

bool is_real(Type *ty) {
  return is_integer(ty) || is_flonum(ty);
}

bool is_vector(Type *ty) { return ty->kind == TY_VECTOR; }

bool is_struct_or_union(Type *ty) {
  return ty->kind == TY_STRUCT || ty->kind == TY_UNION;
}

Type *copy_type(Type *ty) {
  Type *t = arena_alloc(sizeof(Type));
  *t = *ty;
  if (t->x)
    txw(t);
  t->origin = ty;
  if (t->kind == TY_BITINT) {
    txw(t)->next_bitint = bitint_types;
    bitint_types = t;
  } else if (t->kind == TY_COMPLEX) {
    txw(t)->next_complex = complex_types;
    complex_types = t;
  }
  if (tx(t)->copies)
    txw(t)->copies = NULL;
  if (ty->array_len == INCOMPLETE_TAG) {
    // The copy must be completed with the original.
    Type *root = canonical(ty);
    txw(t)->next_copy = tx(root)->copies;
    txw(root)->copies = t;
  }
  return t;
}

Type *vector_of(Type *base, int len, char *name) {
  have_vectors = true;
  base = canonical(base);
  if (base->kind == TY_HALF)
    base = half_element[tx(base)->half];
  if (base->kind == TY_LDOUBLE && base->size == 8)
    base = ty_double;
  for (int i = 0; i < nvectors; i++) {
    Type *v = vectors[i];
    if (v->base == base && v->array_len == len && (tx(v)->vec_name && name ? !strcmp(tx(v)->vec_name, name) : tx(v)->vec_name == name))
      return v;
  }
  Type *v = new_type(TY_VECTOR, base->size * len, base->size * len);
  v->base = base;
  v->array_len = len;
  txw(v)->vec_name = name;
  if (nvectors % 64 == 0)
    vectors = realloc(vectors, sizeof(Type *) * (nvectors + 64));
  vectors[nvectors++] = v;
  return v;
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
  txw(ty)->next_bitint = bitint_types;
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

// Give the copies made while ty was incomplete its definition.
void complete_copies(Type *ty) {
  ty = canonical(ty);
  Type *next;
  for (Type *t = tx(ty)->copies; t; t = next) {
    next = tx(t)->next_copy;
    t->size = ty->size;
    t->align = ty->align;
    t->is_unsigned = ty->is_unsigned;
    t->array_len = ty->array_len;
    SET_X(tx, t, enum_base, tx(ty)->enum_base);
    SET_X(tx, t, is_enum_fixed, tx(ty)->is_enum_fixed);
    SET_X(tx, t, enumerators, tx(ty)->enumerators);
    SET_X(tx, t, nodiscard, tx(ty)->nodiscard);
    SET_X(tx, t, deprecated, tx(ty)->deprecated);
    t->is_transparent = ty->is_transparent;
    t->members = ty->members;
    t->is_flexible = ty->is_flexible;
    t->is_packed = ty->is_packed;
    if (tx(t)->next_copy)
      txw(t)->next_copy = NULL;
  }
  if (tx(ty)->copies)
    txw(ty)->copies = NULL;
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
  txw(ty)->vla_len = expr;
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
  Token *tok = arena_alloc(sizeof(Token));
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

// The complex type whose parts have type `base`: a real floating type, or a
// standard integer type (GNU). It has the representation of an array of two
// parts (C11 6.2.5p13) and carries them as members, which is how the rest of
// the compiler reaches them.
Type *complex_type(Type *base) {
  base = canonical(base);
  bool plain_char = base == ty_char;
  Type **slot = &complex_of[base->kind][base->is_unsigned];
  if (*slot && !plain_char)
    return *slot;
  Type *ty = new_type(TY_COMPLEX, base->size * 2, base->align);
  ty->is_complex = true;
  ty->base = base;
  ty->members = builtin_member("__real__", base, 0, 0);
  ty->members->next = builtin_member("__imag__", base, base->size, 1);
  txw(ty)->next_complex = complex_types;
  complex_types = ty;
  if (!plain_char)
    *slot = ty;
  return ty;
}

// Target-specific __builtin_va_list. See docs/DESIGN.md ("ABI notes").
static Type *make_va_list(void) {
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

Type *va_list_type(void) {
  if (!va_list_ty)
    va_list_ty = make_va_list();
  return va_list_ty;
}

static bool is_compatible_quals(Type *t1, Type *t2) {
  return t1->is_const == t2->is_const && t1->is_volatile == t2->is_volatile &&
         t1->is_restrict == t2->is_restrict && t1->is_atomic == t2->is_atomic;
}

bool same_quals(Type *t1, Type *t2) {
  while ((t1->kind == TY_ARRAY || t1->kind == TY_VLA) && (t2->kind == TY_ARRAY || t2->kind == TY_VLA)) {
    t1 = t1->base;
    t2 = t2->base;
  }
  return is_compatible_quals(t1, t2);
}

bool is_incomplete(Type *ty) {
  return ty->kind == TY_VOID || (ty->kind == TY_ARRAY && ty->array_len < 0) ||
         ((is_struct_or_union(ty) || ty->kind == TY_ENUM) && ty->array_len == INCOMPLETE_TAG);
}

static bool compatible(Type *t1, Type *t2, bool top);

// Pairs of tagged types under comparison: types that refer to themselves
// meet the same pair again, which is then taken to be compatible.
typedef struct TagPair TagPair;
struct TagPair {
  TagPair *up;
  Type *a, *b;
};
static TagPair *tag_pairs;

static bool same_name(Token *a, Token *b) {
  if (!a || !b)
    return a == b;
  return a->len == b->len && !memcmp(a->loc, b->loc, a->len);
}

static Member *member_named(Type *ty, Token *name) {
  for (Member *m = ty->members; m; m = m->next)
    if (m->name && same_name(m->name, name))
      return m;
  return NULL;
}

static bool compatible_tags(Type *a, Type *b, bool same_tag);

static bool compatible_members(Member *m, Member *n) {
  if (m->is_bitfield != n->is_bitfield || m->align != n->align || m->offset != n->offset)
    return false;
  if (m->is_bitfield && (m->bit_width != n->bit_width || m->bit_offset != n->bit_offset))
    return false;
  // Anonymous structures and unions count as members of the enclosing type.
  if (!m->name && is_struct_or_union(m->ty) && m->ty->kind == n->ty->kind)
    return compatible_tags(m->ty, n->ty, true);
  return compatible(m->ty, n->ty, false);
}

// Compatibility of two struct, union or enum types (C23 6.2.7): one type, or
// two with the same tag and corresponding members. same_tag: skip the test of
// the tags and of the language version.
static bool compatible_tags(Type *a, Type *b, bool same_tag) {
  a = canonical(a);
  b = canonical(b);
  if (a == b)
    return true;
  for (TagPair *p = tag_pairs; p; p = p->up)
    if ((p->a == a && p->b == b) || (p->a == b && p->b == a))
      return true;
  if (!same_tag && (opt_c_version < 202311 || !a->name || !same_name(a->name, b->name)))
    return false;
  if (a->array_len == INCOMPLETE_TAG || b->array_len == INCOMPLETE_TAG)
    return true;
  if (a->size != b->size || a->align != b->align)
    return false;

  TagPair pair = {tag_pairs, a, b};
  tag_pairs = &pair;
  bool ok = true;
  if (a->kind == TY_ENUM) {
    int na = 0, nb = 0;
    ok = tx(a)->is_enum_fixed == tx(b)->is_enum_fixed && compatible(tx(a)->enum_base, tx(b)->enum_base, true);
    for (Enumerator *e = tx(b)->enumerators; e; e = e->next)
      nb++;
    Enumerator *f = tx(b)->enumerators;
    for (Enumerator *e = tx(a)->enumerators; e && ok; e = e->next, na++) {
      if (!f || !same_name(e->name, f->name))   // normally in the same order
        for (f = tx(b)->enumerators; f && !same_name(e->name, f->name);)
          f = f->next;
      ok = f && e->val == f->val && e->is_unsigned == f->is_unsigned;
      f = f ? f->next : NULL;
    }
    ok = ok && na == nb;
  } else {
    Member *m = a->members, *n = b->members;
    for (; m && n && ok; m = m->next, n = n->next) {
      Member *c = n;
      if (!same_name(m->name, n->name))
        c = a->kind == TY_UNION && m->name ? member_named(b, m->name) : NULL;
      ok = c && compatible_members(m, c);
    }
    ok = ok && !m && !n;
  }
  tag_pairs = pair.up;
  return ok;
}

bool same_definition(Type *t1, Type *t2) {
  return compatible_tags(t1, t2, true);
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
    if (t1->kind == t2->kind)
      return compatible_tags(t1, t2, false);
    Type *e = t1->kind == TY_ENUM ? t1 : t2;
    Type *o = e == t1 ? t2 : t1;
    return tx(e)->enum_base && compatible(tx(e)->enum_base, o, true);
  }

  bool a1 = t1->kind == TY_ARRAY || t1->kind == TY_VLA, a2 = t2->kind == TY_ARRAY || t2->kind == TY_VLA;
  if (t1->kind != t2->kind && !(a1 && a2))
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
  case TY_HALF:
    return tx(t1)->half == tx(t2)->half;
  case TY_COMPLEX:
    return compatible(t1->base, t2->base, true);
  case TY_VECTOR:   // int8x16_t is compatible with vector_size(16) signed char, not with poly8x16_t
    return t1->array_len == t2->array_len && compatible(t1->base, t2->base, true) &&
           (!tx(t1)->vec_name || !tx(t2)->vec_name || !strcmp(tx(t1)->vec_name, tx(t2)->vec_name));
  case TY_PTR:
    return t1->is_nullptr == t2->is_nullptr && compatible(t1->base, t2->base, false);
  case TY_ARRAY:
  case TY_VLA:
    if (!compatible(t1->base, t2->base, top))   // an array's qualifiers are its elements'
      return false;
    if (t1->kind == TY_ARRAY && t2->kind == TY_ARRAY && t1->array_len >= 0 && t2->array_len >= 0)
      return t1->array_len == t2->array_len;
    return true;
  case TY_FUNC: {
    if (!compatible(t1->return_ty, t2->return_ty, true))   // a value has no qualifiers
      return false;
    if (t1->is_variadic != t2->is_variadic)
      return false;
    if (t1->is_oldstyle || t2->is_oldstyle)
      return true;
    Type *p1 = t1->params, *p2 = t2->params;
    for (; p1 && p2; p1 = p1->next, p2 = p2->next)
      if (!compatible(p1, p2, true))
        return false;
    return !p1 && !p2;
  }
  case TY_STRUCT:
  case TY_UNION:
    return compatible_tags(t1, t2, false);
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
Type *int_promote(Type *ty) {
  if (ty->kind == TY_HALF && tx(ty)->half == HALF_FP16)
    return ty_float;
  if (ty->kind == TY_ENUM) {
    if (tx(ty)->enum_base)
      return int_promote(tx(ty)->enum_base);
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

// The type the value of n has in arithmetic, before the promotion of its type:
// a bit-field whose values all fit in an int is an int, whatever its declared
// type (6.3.1.1p2), and so is the result of assigning to one.
Type *value_type(Node *n) {
  Node *m = n;
  while (m->kind == ND_ASSIGN || (m->kind == ND_COMMA && !m->is_literal))
    m = m->kind == ND_ASSIGN ? m->lhs : m->rhs;
  if (m->kind != ND_MEMBER || !m->member->is_bitfield || !is_integer(n->ty) || n->ty->kind == TY_BITINT)
    return n->ty;
  int width = m->member->bit_width;
  if (width < 32 || (width == 32 && !n->ty->is_unsigned))
    return ty_int;
  return width == 32 ? ty_uint : n->ty;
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

// Usual arithmetic conversions (C11 6.3.1.8): the common type of a and b,
// which is complex when one of them is.
Type *arith_common(Type *a, Type *b) {
  if (a->kind == TY_COMPLEX || b->kind == TY_COMPLEX)
    return complex_type(arith_common(a->kind == TY_COMPLEX ? a->base : a, b->kind == TY_COMPLEX ? b->base : b));
  if (a->kind == TY_LDOUBLE || b->kind == TY_LDOUBLE)
    return ty_ldouble;
  if (a->kind == TY_DOUBLE || b->kind == TY_DOUBLE)
    return ty_double;
  if (a->kind == TY_FLOAT || b->kind == TY_FLOAT)
    return ty_float;
  if (a->kind == TY_HALF || b->kind == TY_HALF) {
    Type *h = a->kind == TY_HALF ? a : b, *o = h == a ? b : a;
    return tx(h)->half == HALF_FP16 || (o->kind == TY_HALF && tx(o)->half != tx(h)->half) ? ty_float : ty_half[tx(h)->half];
  }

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
  Node *n = arena_alloc(sizeof(Node));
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
    if (!tx(base)->vla_size)
      error_tok(from->tok, "internal error: VLA without a size object");
    Node *n = new_node_like(ND_VAR, from, tx(base)->vla_size->ty);
    n->var = tx(base)->vla_size;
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

// Converts the operands of + - * / == != to their common type and returns it.
// A real operand next to a complex one is converted to the real type of the
// parts only (6.3.1.8): x * (a + bi) is (x*a) + (x*b)i, without the products
// by a zero imaginary part that would turn infinities into NaNs and lose the
// signs of zeros (Annex G).
static Type *convert_operands(Node *node) {
  Type *t = arith_common(value_type(node->lhs), value_type(node->rhs));
  if (t->kind != TY_COMPLEX) {
    node->lhs = cast_to(node->lhs, t);
    node->rhs = cast_to(node->rhs, t);
    return t;
  }
  if (!is_flonum(t->base) && !(is_integer(t->base) && t->base->kind <= TY_LLONG))
    error_tok(node->tok, "complex numbers with parts of type '%s' are not supported", type_str(t->base));
  node->lhs = cast_to(node->lhs, node->lhs->ty->kind == TY_COMPLEX ? t : t->base);
  node->rhs = cast_to(node->rhs, node->rhs->ty->kind == TY_COMPLEX ? t : t->base);
  return t;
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

// An operand type that pointer arithmetic can step through.
static void check_ptr_arith(Type *ty, Token *tok) {
  if (ty->is_nullptr)
    error_tok(tok, "invalid operands: arithmetic on nullptr_t");
  Type *b = ty->base;
  if (b->kind != TY_VOID && is_incomplete(b))
    error_tok(tok, "arithmetic on a pointer to an incomplete type ('%s')", type_str(b));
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

  case ND_EH_SEL:
    node->ty = ty_int;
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
    add_type(nx(node)->then);
    add_type(nx(node)->els);
    if (nx(node)->cond && nx(node)->cond->ty && is_vector(nx(node)->cond->ty)) {
      vector_operator(node);
      return;
    }
    Type *t = conditional_type(nx(node)->then, nx(node)->els, node->tok);
    node->ty = t;
    if (is_vector(t)) {
      nxw(node)->then = cast_to(nx(node)->then, t);
      nxw(node)->els = cast_to(nx(node)->els, t);
      return;
    }
    if (t->kind == TY_PTR && is_integer(nx(node)->then->ty))
      nxw(node)->then = cast_to(nx(node)->then, t);
    if (t->kind == TY_PTR && is_integer(nx(node)->els->ty))
      nxw(node)->els = cast_to(nx(node)->els, t);
    if (t->kind != TY_VOID && nx(node)->then->ty != t && is_numeric(t))
      nxw(node)->then = cast_to(nx(node)->then, t);
    if (t->kind != TY_VOID && nx(node)->els->ty != t && is_numeric(t))
      nxw(node)->els = cast_to(nx(node)->els, t);
    if (is_ptr_like(nx(node)->then->ty) && t->kind == TY_PTR && nx(node)->then->ty != t)
      nxw(node)->then = cast_to(nx(node)->then, t);
    if (is_ptr_like(nx(node)->els->ty) && t->kind == TY_PTR && nx(node)->els->ty != t)
      nxw(node)->els = cast_to(nx(node)->els, t);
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
    if (is_vector(node->lhs->ty) || (node->rhs && is_vector(node->rhs->ty))) {
      vector_operator(node);
      return;
    }
    if (node->kind == ND_NOT || node->kind == ND_LOGAND || node->kind == ND_LOGOR) {
      check_scalar(node->lhs, node->tok);
      if (node->rhs)
        check_scalar(node->rhs, node->tok);
      node->ty = ty_int;
      return;
    }
    Type *a = node->lhs->ty, *b = node->rhs->ty;
    check_comparison(node->lhs, node->rhs, node->kind == ND_EQ || node->kind == ND_NE, node->tok);
    if (is_ptr_like(a) || is_ptr_like(b) || a->kind == TY_FUNC || b->kind == TY_FUNC) {
      if (is_integer(a))
        node->lhs = cast_to(node->lhs, decayed(b));
      else if (is_integer(b))
        node->rhs = cast_to(node->rhs, decayed(a));
    } else if (is_numeric(a) && is_numeric(b)) {
      convert_operands(node);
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
      if (base->is_nullptr)
        error_tok(node->tok, "dereferencing nullptr_t");
      if (base->base->kind == TY_VOID)
        error_tok(node->tok, "dereferencing a void pointer");
      node->ty = base->base;
      return;
    }
    if (base->kind == TY_FUNC) {   // *f is f
      node->ty = base;
      return;
    }
    error_tok(node->tok, "invalid pointer dereference");
  }

  case ND_NEG:
  case ND_BITNOT: {
    add_type(node->lhs);
    if (is_vector(node->lhs->ty)) {
      vector_operator(node);
      return;
    }
    Type *t = int_promote(value_type(node->lhs));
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
    if (is_vector(node->lhs->ty) || is_vector(node->rhs->ty)) {
      vector_operator(node);
      return;
    }
    Type *a = int_promote(value_type(node->lhs));
    Type *b = int_promote(value_type(node->rhs));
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
      node->ty = convert_operands(node);
      return;
    }
    if (is_vector(a) || is_vector(b)) {
      vector_operator(node);
      return;
    }
    if (is_ptr_like(a) && is_integer(b)) {
      check_ptr_arith(a, node->tok);
      node->rhs = scale_index(node->rhs, node, ptr_base(a));
      node->ty = decayed(a);
      return;
    }
    if (is_integer(a) && is_ptr_like(b)) {
      check_ptr_arith(b, node->tok);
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
      node->ty = convert_operands(node);
      return;
    }
    if (is_vector(a) || is_vector(b)) {
      vector_operator(node);
      return;
    }
    if (is_ptr_like(a) && is_integer(b)) {
      check_ptr_arith(a, node->tok);
      node->rhs = scale_index(node->rhs, node, ptr_base(a));
      node->ty = decayed(a);
      return;
    }
    if (is_ptr_like(a) && is_ptr_like(b)) {
      check_ptr_arith(a, node->tok);
      check_ptr_arith(b, node->tok);
      if (!is_compatible(a->base, b->base))
        error_tok(node->tok, "invalid operands: difference of '%s' and '%s'", type_str(a), type_str(b));
      // (p - q) / sizeof(*p)
      Node *diff = new_binop(ND_SUB, cast_to(node->lhs, ty_intptr),
                             cast_to(node->rhs, ty_intptr), ty_intptr);
      diff->tok = node->tok;
      Node *sz = elem_size_node(node, ptr_base(decayed(a)));
      node->kind = ND_DIV;
      node->exact = true;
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
    if (is_vector(a) || is_vector(b)) {
      vector_operator(node);
      return;
    }
    if (!is_numeric(a) || !is_numeric(b))
      error_tok(node->tok, "invalid operands");
    if (node->kind == ND_MOD || node->kind == ND_BITAND || node->kind == ND_BITOR ||
        node->kind == ND_BITXOR) {
      if (is_flonum(a) || is_flonum(b))
        error_tok(node->tok, "invalid operands: floating-point operand");
      if (a->kind == TY_COMPLEX || b->kind == TY_COMPLEX)
        error_tok(node->tok, "invalid operands: complex operand");
    }
    node->ty = convert_operands(node);
    if (node->kind == ND_DIV && is_complex(node->rhs->ty) && is_integer(node->ty->base))
      error_tok(node->tok, "division of complex integers is not supported");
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
