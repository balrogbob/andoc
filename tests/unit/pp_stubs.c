// pp_stubs.c - stand-ins for the type.c globals that tokenize.c and
// preprocess.c use, so that the tokenizer/preprocessor unit tests link without
// the type module. Only the fields those modules read are meaningful.
#include "andoc.h"

static Type t_void = {.kind = TY_VOID, .size = 1, .align = 1};
static Type t_bool = {.kind = TY_BOOL, .size = 1, .align = 1, .is_unsigned = true};
static Type t_char = {.kind = TY_CHAR, .size = 1, .align = 1};
static Type t_schar = {.kind = TY_CHAR, .size = 1, .align = 1};
static Type t_short = {.kind = TY_SHORT, .size = 2, .align = 2};
static Type t_int = {.kind = TY_INT, .size = 4, .align = 4};
static Type t_long = {.kind = TY_LONG, .size = 8, .align = 8};
static Type t_llong = {.kind = TY_LLONG, .size = 8, .align = 8};
static Type t_uchar = {.kind = TY_CHAR, .size = 1, .align = 1, .is_unsigned = true};
static Type t_ushort = {.kind = TY_SHORT, .size = 2, .align = 2, .is_unsigned = true};
static Type t_uint = {.kind = TY_INT, .size = 4, .align = 4, .is_unsigned = true};
static Type t_ulong = {.kind = TY_LONG, .size = 8, .align = 8, .is_unsigned = true};
static Type t_ullong = {.kind = TY_LLONG, .size = 8, .align = 8, .is_unsigned = true};
static Type t_float = {.kind = TY_FLOAT, .size = 4, .align = 4};
static Type t_double = {.kind = TY_DOUBLE, .size = 8, .align = 8};
static Type t_ldouble = {.kind = TY_LDOUBLE, .size = 16, .align = 16};

Type *ty_void = &t_void;
Type *ty_bool = &t_bool;
Type *ty_char = &t_char;
Type *ty_schar = &t_schar;
Type *ty_short = &t_short;
Type *ty_int = &t_int;
Type *ty_long = &t_long;
Type *ty_llong = &t_llong;
Type *ty_uchar = &t_uchar;
Type *ty_ushort = &t_ushort;
Type *ty_uint = &t_uint;
Type *ty_ulong = &t_ulong;
Type *ty_ullong = &t_ullong;
Type *ty_float = &t_float;
Type *ty_half[HALF_NUM];
bool have_halfs;
Type *ty_double = &t_double;
Type *ty_ldouble = &t_ldouble;

Type *array_of(Type *base, int len) {
  Type *t = xcalloc(1, sizeof(Type));
  t->kind = TY_ARRAY;
  t->base = base;
  t->array_len = len;
  t->size = base->size * len;
  t->align = base->align;
  return t;
}

// bitint.c: wb constants are not part of these tests.
bool convert_bitint_constant(Token *tok, char *p, char *end, int base) {
  (void)tok, (void)p, (void)end, (void)base;
  return false;
}

// type.c: nor are imaginary constants.
Type *complex_type(Type *base) { return base; }
Type *ty_wchar, *ty_char8, *ty_char16, *ty_char32;     // C++ only
