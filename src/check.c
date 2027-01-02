// check.c - constraints on conversions and operands (C23 6.5): implicit
// conversions as if by assignment, comparisons, conditional expressions and
// controlling expressions. The parser and add_type() call these; a function
// here returns when the program may be compiled, after a warning at most.
//
// Severity follows GCC 14: what is an error there by default is one in every
// language version; the other constraint violations are errors from C23 on
// and warnings before (DG_C23). See "diag_tok" for the options.
#include "andoc.h"

Type *decay_type(Type *ty);                 // type.c
Type *usual_arith_type(Type *a, Type *b);   // type.c
Type *value_type(Node *n);                  // type.c

//
// Type names for messages
//

static char *quals_str(Type *ty) {
  return format("%s%s%s%s", ty->is_const ? "const " : "", ty->is_volatile ? "volatile " : "",
                ty->is_restrict ? "restrict " : "", ty->is_atomic ? "_Atomic " : "");
}

static char *base_name(Type *ty) {
  switch (ty->kind) {
  case TY_VOID: return "void";
  case TY_BOOL: return "bool";
  case TY_CHAR: return is_compatible(ty, ty_char) ? "char" : ty->is_unsigned ? "unsigned char" : "signed char";
  case TY_SHORT: return ty->is_unsigned ? "unsigned short" : "short";
  case TY_INT: return ty->is_unsigned ? "unsigned int" : "int";
  case TY_LONG: return ty->is_unsigned ? "unsigned long" : "long";
  case TY_LLONG: return ty->is_unsigned ? "unsigned long long" : "long long";
  case TY_INT128: return ty->is_unsigned ? "unsigned __int128" : "__int128";
  case TY_BITINT: return format("%s_BitInt(%d)", ty->is_unsigned ? "unsigned " : "", ty->bit_width);
  case TY_HALF: return tx(ty)->half == HALF_FP16 ? "__fp16" : tx(ty)->half == HALF_BF16 ? "__bf16" : "_Float16";
  case TY_FLOAT: return "float";
  case TY_DOUBLE: return "double";
  case TY_LDOUBLE: return "long double";
  case TY_VECTOR: return format("__attribute__((vector_size(%d))) %s", ty->size, base_name(ty->base));
  case TY_COMPLEX: return format("%s _Complex", base_name(ty->base));
  case TY_ENUM:
  case TY_STRUCT:
  case TY_UNION: {
    char *kw = ty->kind == TY_ENUM ? "enum" : ty->kind == TY_UNION ? "union" : "struct";
    while (ty->origin)       // a parameter's copy carries the parameter's name
      ty = ty->origin;
    return ty->name ? format("%s %.*s", kw, ty->name->len, ty->name->loc) : format("%s <unnamed>", kw);
  }
  default: return "<type>";
  }
}

static char *decl_str(Type *ty, char *inner) {
  bool paren = *inner == '*';
  switch (ty->kind) {
  case TY_PTR:
    if (ty->is_nullptr)
      return format("%snullptr_t%s%s", quals_str(ty), *inner ? " " : "", inner);
    return decl_str(ty->base, format("*%s%s", quals_str(ty), inner));
  case TY_ARRAY:
    if (ty->array_len >= 0)
      return decl_str(ty->base, format(paren ? "(%s)[%d]" : "%s[%d]", inner, ty->array_len));
    return decl_str(ty->base, format(paren ? "(%s)[]" : "%s[]", inner));
  case TY_VLA:
    return decl_str(ty->base, format(paren ? "(%s)[*]" : "%s[*]", inner));
  case TY_FUNC: {
    char *ps = "";
    for (Type *p = ty->params; p; p = p->next)
      ps = format("%s%s%s", ps, *ps ? ", " : "", decl_str(p, ""));
    if (ty->is_variadic)
      ps = format("%s%s...", ps, *ps ? ", " : "");
    else if (!*ps && !ty->is_oldstyle)
      ps = "void";
    return decl_str(ty->return_ty, format(paren ? "(%s)(%s)" : "%s(%s)", inner, ps));
  }
  default:
    return format("%s%s%s%s", quals_str(ty), base_name(ty), *inner ? " " : "", inner);
  }
}

char *type_str(Type *ty) {
  char *s = decl_str(ty, "");
  size_t n = strlen(s);      // "const " of an unnamed declarator leaves a space
  return n && s[n - 1] == ' ' ? xstrndup(s, n - 1) : s;
}

//
// Implicit conversions
//

typedef enum {
  CV_OK,
  CV_INT_TO_PTR,
  CV_PTR_TO_INT,
  CV_PTR_MISMATCH,
  CV_PTR_SIGN,      // pointers to integers that differ only in signedness
  CV_DISCARD,       // a qualifier of the pointed-to type is lost
  CV_FUNC_VOID,     // function pointer <-> void *: an extension
  CV_BAD,
} Conv;

static bool is_plain_ptr(Type *ty) {
  return ty->kind == TY_PTR && !ty->is_nullptr;
}

// Pointed-to types a (target) and b (source), qualifiers aside.
static Conv pointee_conv(Type *a, Type *b) {
  if (a->kind == TY_VOID || b->kind == TY_VOID)
    return a->kind == TY_FUNC || b->kind == TY_FUNC ? CV_FUNC_VOID : CV_OK;
  if (is_compatible(a, b) && a->is_atomic == b->is_atomic)
    return CV_OK;
  if (is_integer(a) && is_integer(b) && a->size == b->size && a->is_atomic == b->is_atomic &&
      a->kind != TY_BOOL && b->kind != TY_BOOL) {
    Type *x = a->kind == TY_ENUM && tx(a)->enum_base ? tx(a)->enum_base : a;
    Type *y = b->kind == TY_ENUM && tx(b)->enum_base ? tx(b)->enum_base : b;
    if (x->kind == y->kind && x->bit_width == y->bit_width)
      return CV_PTR_SIGN;
  }
  return CV_PTR_MISMATCH;
}

static Type *elem_of(Type *ty) {
  while (ty->kind == TY_ARRAY || ty->kind == TY_VLA)
    ty = ty->base;
  return ty;
}

static bool discards(Type *a, Type *b) {
  a = elem_of(a);
  b = elem_of(b);
  return (b->is_const && !a->is_const) || (b->is_volatile && !a->is_volatile) ||
         (b->is_restrict && !a->is_restrict);
}

static Conv conversion(Node *e, Type *to) {
  Type *from = decay_type(e->ty);
  if (is_struct_or_union(to)) {
    if (is_struct_or_union(from) && is_compatible(to, from))
      return CV_OK;
    if (to->is_transparent)
      for (Member *m = to->members; m; m = m->next) {
        Conv c = conversion(e, m->ty);
        if (c == CV_OK || c == CV_DISCARD)
          return CV_OK;
      }
    return CV_BAD;
  }
  if (is_vector(to))
    return is_vector(from) && vector_convertible(to, from) ? CV_OK : CV_BAD;
  if (is_numeric(to)) {
    if (is_numeric(from))
      return CV_OK;
    if (from->kind != TY_PTR)
      return CV_BAD;
    if (to->kind == TY_BOOL || (to->kind == TY_ENUM && tx(to)->enum_base && tx(to)->enum_base->kind == TY_BOOL))
      return CV_OK;
    return is_integer(to) && !from->is_nullptr ? CV_PTR_TO_INT : CV_BAD;
  }
  if (to->kind != TY_PTR)
    return CV_BAD;
  if (from->kind == TY_PTR && from->is_nullptr)
    return CV_OK;
  if (is_null_pointer_constant(e))
    return CV_OK;
  if (to->is_nullptr)
    return CV_BAD;
  if (is_integer(from))
    return CV_INT_TO_PTR;
  if (from->kind != TY_PTR)
    return CV_BAD;
  Conv c = pointee_conv(to->base, from->base);
  return c == CV_OK && discards(to->base, from->base) ? CV_DISCARD : c;
}

// The conversion of e to type `to` in an assignment, initialization, argument
// or return statement ("what", for the message) (6.5.17.2).
void check_conversion(Node *e, Type *to, Token *tok, char *what) {
  Type *from = e->ty;
  if (to == from || (is_numeric(to) && is_numeric(from)))
    return;
  if (from->kind == TY_VOID)
    error_tok(tok, "a void expression has no value to use in %s", what);
  switch (conversion(e, to)) {
  case CV_OK:
    return;
  case CV_INT_TO_PTR:
    diag_tok(tok, DG_ERROR, "int-conversion", "%s makes a pointer ('%s') from an integer ('%s') without a cast",
             what, type_str(to), type_str(from));
    return;
  case CV_PTR_TO_INT:
    diag_tok(tok, DG_ERROR, "int-conversion", "%s makes an integer ('%s') from a pointer ('%s') without a cast",
             what, type_str(to), type_str(decay_type(from)));
    return;
  case CV_PTR_MISMATCH:
    diag_tok(tok, DG_ERROR, "incompatible-pointer-types", "%s of '%s' from incompatible pointer type '%s'",
             what, type_str(to), type_str(decay_type(from)));
    return;
  case CV_PTR_SIGN:
    diag_tok(tok, opt_c_version >= 202311 ? DG_ERROR : DG_OFF, "pointer-sign",
             "pointer targets in %s differ in signedness: '%s' from '%s'", what, type_str(to),
             type_str(decay_type(from)));
    return;
  case CV_DISCARD:
    diag_tok(tok, DG_C23, "discarded-qualifiers", "%s of '%s' from '%s' discards a qualifier", what,
             type_str(to), type_str(decay_type(from)));
    return;
  case CV_FUNC_VOID:
    diag_tok(tok, DG_OFF, "pedantic", "%s converts between a function pointer and 'void *'", what);
    return;
  case CV_BAD:
    error_tok(tok, "incompatible types in %s: '%s' from '%s'", what, type_str(to), type_str(from));
  }
}

//
// Operands
//

static bool is_scalar(Type *ty) {
  return is_numeric(ty) || ty->kind == TY_PTR || ty->kind == TY_ARRAY || ty->kind == TY_VLA ||
         ty->kind == TY_FUNC;
}

// An operand of ! && || or a controlling expression.
void check_scalar(Node *e, Token *tok) {
  if (!is_scalar(e->ty))
    error_tok(tok, "'%s' value where a scalar is required", type_str(e->ty));
}

// Operands of == and != (eq) or of the relational operators.
void check_comparison(Node *l, Node *r, bool eq, Token *tok) {
  Type *a = l->ty, *b = r->ty;
  if (is_complex(a) || is_complex(b)) {
    if (!is_numeric(a) || !is_numeric(b) || !eq)
      error_tok(tok, "invalid operands to a comparison ('%s' and '%s')", type_str(a), type_str(b));
    return;
  }
  if (is_numeric(a) && is_numeric(b))
    return;
  a = decay_type(a);
  b = decay_type(b);
  if (!is_scalar(a) || !is_scalar(b) || is_flonum(a) || is_flonum(b))
    error_tok(tok, "invalid operands to a comparison ('%s' and '%s')", type_str(a), type_str(b));
  if (is_plain_ptr(a) && is_plain_ptr(b)) {
    Conv c = pointee_conv(a->base, b->base);
    if (c != CV_OK && c != CV_FUNC_VOID && !is_null_pointer_constant(l) && !is_null_pointer_constant(r))
      diag_tok(tok, DG_C23, "compare-distinct-pointer-types",
               "comparison of distinct pointer types '%s' and '%s' lacks a cast", type_str(a), type_str(b));
    return;
  }
  bool an = is_null_pointer_constant(l), bn = is_null_pointer_constant(r);
  if (a->is_nullptr || b->is_nullptr) {
    // nullptr_t compares equal to pointers and null pointer constants only.
    if (!eq || (is_integer(a) && !an) || (is_integer(b) && !bn))
      error_tok(tok, "invalid operands to a comparison ('%s' and '%s')", type_str(a), type_str(b));
    return;
  }
  if (is_integer(a) ? an : bn) {
    if (!eq)
      diag_tok(tok, opt_c_version >= 202311 ? DG_ERROR : DG_OFF, "pedantic",
               "ordered comparison of a pointer with integer zero");
    return;
  }
  diag_tok(tok, DG_C23, "pointer-integer-compare", "comparison between pointer and integer ('%s' and '%s')",
           type_str(a), type_str(b));
}

// A pointer to base with the qualifiers of the types q1 and q2 point to.
static Type *merge_pointee(Type *base, Type *q1, Type *q2) {
  Type *a = elem_of(q1), *b = elem_of(q2);
  Type *e = elem_of(base);
  bool c = a->is_const || b->is_const, v = a->is_volatile || b->is_volatile;
  if (e->is_const == c && e->is_volatile == v)
    return pointer_to(base);
  if (base->kind == TY_ARRAY || base->kind == TY_VLA)   // qualifies the elements
    return pointer_to(q1 == base ? q2 : q1);
  Type *t = copy_type(base);
  t->is_const = c;
  t->is_volatile = v;
  return pointer_to(t);
}

// Type of `? then : els` (6.5.16).
Type *conditional_type(Node *then, Node *els, Token *tok) {
  Type *a = then->ty, *b = els->ty;
  if (is_numeric(a) && is_numeric(b))
    return usual_arith_type(value_type(then), value_type(els));
  if (a->kind == TY_VOID || b->kind == TY_VOID)
    return ty_void;
  if (is_struct_or_union(a) && is_struct_or_union(b) && is_compatible(a, b))
    return a;
  if (is_vector(a) && is_vector(b) && vector_convertible(a, b))
    return a;
  a = decay_type(a);
  b = decay_type(b);
  if (a->kind == TY_PTR && b->kind == TY_PTR) {
    if (a->is_nullptr)
      return b;
    if (b->is_nullptr || is_null_pointer_constant(els))
      return a;
    if (is_null_pointer_constant(then))
      return b;
    Type *x = a->base, *y = b->base;
    if (x->kind == TY_VOID || y->kind == TY_VOID)
      return merge_pointee(x->kind == TY_VOID ? x : y, x, y);
    switch (pointee_conv(x, y)) {
    case CV_OK: {
      // the composite type: the array with a size, the function with a prototype
      bool second = (x->kind == TY_ARRAY && x->array_len < 0) || (x->kind == TY_FUNC && x->is_oldstyle);
      return merge_pointee(second ? y : x, x, y);
    }
    case CV_PTR_SIGN:
      diag_tok(tok, opt_c_version >= 202311 ? DG_ERROR : DG_OFF, "pointer-sign",
               "pointer types '%s' and '%s' in a conditional expression differ in signedness",
               type_str(a), type_str(b));
      return a;
    default:
      diag_tok(tok, DG_ERROR, "incompatible-pointer-types",
               "pointer types '%s' and '%s' do not match in a conditional expression", type_str(a), type_str(b));
      return merge_pointee(ty_void, x, y);
    }
  }
  if (is_plain_ptr(a) && is_integer(b)) {
    if (!is_null_pointer_constant(els))
      diag_tok(tok, DG_ERROR, "int-conversion", "pointer and integer types '%s' and '%s' in a conditional expression",
               type_str(a), type_str(b));
    return a;
  }
  if (is_integer(a) && is_plain_ptr(b)) {
    if (!is_null_pointer_constant(then))
      diag_tok(tok, DG_ERROR, "int-conversion", "pointer and integer types '%s' and '%s' in a conditional expression",
               type_str(b), type_str(a));
    return b;
  }
  error_tok(tok, "types '%s' and '%s' do not match in a conditional expression", type_str(a), type_str(b));
}
