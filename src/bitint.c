// bitint.c - bit-precise integers, _BitInt(N) (C23 6.2.5).
//
// The parser builds ordinary typed trees whose types have the kind TY_BITINT.
// This file evaluates constant expressions that need more than 64 bits, and
// at the end of parsing rewrites the trees (lower_bitints), so the optimizer
// and the code generators never see a bit-precise type:
//
// * N <= 64. The value lives in the standard integer type of its size,
//   always sign- or zero-extended from N bits. An operation is done in int or
//   a 64-bit type (the work type), and results that may exceed N bits are
//   extended again (extend_small). The TY_BITINT type becomes that standard
//   type.
// * N > 64. The value is an array of 64-bit limbs in memory, and the type
//   becomes a structure of its size and alignment, which is also how the ABIs
//   pass it: x86-64 psABI, AAPCS64 (whose alignment is 16), and clang's
//   convention on Windows. Short operations are expanded limb by limb, the
//   others call runtime/bitint.c.
//
// The ABIs leave the unused high bits of an object, argument or result
// unspecified. Everything stored here has them extended, but everything read
// from memory that other code may have written is extended after the read.
// Only locals whose address is never taken are trusted.
#include "andoc.h"
#include "bitint_limbs.h"

extern Type *ty_int128;
extern Type *ty_uint128;

// A type's width as bitint_limbs.h wants it: negative for a signed type.
static int signed_bits(Type *ty) {
  int w = ty->kind == TY_PTR ? 64 : int_width(ty);
  return ty->is_unsigned || ty->kind == TY_PTR || ty->kind == TY_BOOL ? w : -w;
}

static int limbs_of(Type *ty) {
  return BI_LIMBS(int_width(ty));
}

//
// Literals
//

// A constant with a wb suffix, whose digits begin at p. Returns false if the
// suffix is another one. The type is the narrowest that holds the value: with
// a sign bit, and at least 2 bits, unless the suffix has a u (6.4.4.1).
bool convert_bitint_constant(Token *tok, char *p, char *end, int base) {
  char *q = p;
  while (q < end && *q != 'w' && *q != 'W' && *q != 'u' && *q != 'U')
    q++;
  static char *sfx[] = {"wb", "WB", "uwb", "uWB", "Uwb", "UWB", "wbu", "wbU", "WBu", "WBU", NULL};
  int k = 0;
  while (sfx[k] && !((int)strlen(sfx[k]) == end - q && !strncmp(sfx[k], q, end - q)))
    k++;
  if (!sfx[k])
    return false;
  bool uns = end - q == 3;

  int cap = (int)((q - p) * 4 / 64) + 2;
  uint64_t *v = xcalloc(cap, 8);
  for (; p < q; p++) {
    if (*p == '\'')
      continue;   // a digit separator, which the tokenizer has checked
    int d = isdigit((unsigned char)*p) ? *p - '0'
            : isxdigit((unsigned char)*p) ? (*p | 32) - 'a' + 10 : 99;
    if (d >= base)
      error_tok(tok, "invalid digit in integer constant");
    uint64_t c = d;
    for (int i = 0; i < cap; i++) {   // v = v * base + d
      uint64_t lo = (v[i] & 0xffffffff) * base + c, hi = (v[i] >> 32) * base + (lo >> 32);
      v[i] = hi << 32 | (lo & 0xffffffff);
      c = hi >> 32;
    }
  }
  int n = cap;
  while (n > 0 && v[n - 1] == 0)
    n--;
  int width = n ? 64 * n - bi_clz64(v[n - 1]) : 0;
  width = uns ? MAX(width, 1) : MAX(width + 1, 2);
  if (width > BITINT_MAXWIDTH)
    error_tok(tok, "integer constant is too large for _BitInt(%d)", BITINT_MAXWIDTH);
  tok->kind = TK_NUM;
  tok->ty = bitint_type(width, uns);
  tok->val = (int64_t)v[0];
  if (width > 64) {
    tok->wide = xcalloc(tok->ty->size, 1);
    memcpy(tok->wide, v, MIN(cap * 8, tok->ty->size));
  }
  return true;
}

//
// Constant evaluation
//

bool is_wide_int(Type *ty) {
  return ty->kind == TY_INT128 || is_wide_bitint(ty);
}

// The value of node in limbs_of(its type) limbs, extended.
static uint64_t *eval_limbs(Node *node) {
  Type *ty = node->ty;
  int bits = signed_bits(ty), n = BI_LIMBS(bits);
  uint64_t *r = xcalloc(n, 8);
  if (!is_wide_int(ty)) {
    r[0] = (uint64_t)eval_int(node);
    bi_close(r, bits, n);
    return r;
  }
  switch (node->kind) {
  case ND_NUM:
    if (nx(node)->wide) {
      memcpy(r, nx(node)->wide, n * 8);
    } else {
      r[0] = (uint64_t)node->val;
      for (int i = 1; i < n; i++)
        r[i] = !ty->is_unsigned && node->val < 0 ? ~0ULL : 0;
    }
    return r;
  case ND_VAR: case ND_MEMBER: case ND_DEREF:
    if (!constant_limbs(node, r, n))
      break;
    return r;
  case ND_CAST: {
    Type *from = node->lhs->ty;
    if (is_flonum(from)) {
      long double v = eval_float(node->lhs);
      bool neg = v < 0;
      if (neg)
        v = -v;
      if (!(v >= 1) || v - v != 0)   // a fraction, or a NaN or infinity
        return r;
      int exp = 0;
      for (; v >= 18446744073709551616.0L; exp++)
        v /= 2;
      // v < 2^64 has at most 113 significant bits: split off the fraction.
      uint64_t hi = (uint64_t)v, lo = (uint64_t)((v - (long double)hi) * 18446744073709551616.0L);
      bi_from_parts(r, bits, n, lo, hi, exp - 64, neg);
      return r;
    }
    if (!is_integer(from) && from->kind != TY_PTR)
      break;
    uint64_t *v = eval_limbs(node->lhs);
    int fb = signed_bits(from), fn = BI_LIMBS(fb);
    for (int i = 0; i < n; i++)
      r[i] = i < fn ? v[i] : fb < 0 && (int64_t)v[fn - 1] < 0 ? ~0ULL : 0;
    bi_close(r, bits, n);
    return r;
  }
  case ND_NEG: {
    uint64_t *a = eval_limbs(node->lhs), *zero = xcalloc(n, 8);
    bi_addsub(r, bits, n, zero, bits, a, bits, 1);
    return r;
  }
  case ND_BITNOT: {
    uint64_t *a = eval_limbs(node->lhs);
    for (int i = 0; i < n; i++)
      r[i] = ~a[i];
    bi_close(r, bits, n);
    return r;
  }
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD:
  case ND_BITAND: case ND_BITOR: case ND_BITXOR: {
    uint64_t *a = eval_limbs(node->lhs), *b = eval_limbs(node->rhs);
    switch (node->kind) {
    case ND_ADD: bi_addsub(r, bits, n, a, bits, b, bits, 0); break;
    case ND_SUB: bi_addsub(r, bits, n, a, bits, b, bits, 1); break;
    case ND_MUL: bi_mul(r, bits, n, a, bits, b, bits); break;
    case ND_BITAND: for (int i = 0; i < n; i++) r[i] = a[i] & b[i]; break;
    case ND_BITOR:  for (int i = 0; i < n; i++) r[i] = a[i] | b[i]; break;
    case ND_BITXOR: for (int i = 0; i < n; i++) r[i] = a[i] ^ b[i]; break;
    default: {
      if (wide_is_zero(node->rhs))
        error_tok(node->tok, "division by zero in constant expression");
      uint32_t *scratch = xcalloc(BI_DIV_SCRATCH(bits, bits), 4);
      bool div = node->kind == ND_DIV;
      bi_divmod(div ? r : NULL, div ? NULL : r, bits, n, a, bits, b, bits, scratch);
      free(scratch);
    }
    }
    return r;
  }
  case ND_SHL: case ND_SHR: {
    uint64_t *a = eval_limbs(node->lhs), *b = eval_limbs(node->rhs);
    unsigned count = b[0] > INT32_MAX ? INT32_MAX : (unsigned)b[0];
    if (node->kind == ND_SHL)
      bi_shl(r, bits, n, a, bits, count);
    else
      bi_shr(r, bits, n, a, bits, count);
    return r;
  }
  case ND_COND:
    return eval_limbs(eval_int(new_cast(nx(node)->cond, ty_bool)) ? nx(node)->then : nx(node)->els);
  case ND_COMMA:
    return eval_limbs(node->rhs);
  default:
    break;
  }
  error_tok(node->tok, "expression is not a compile-time constant");
}

void wide_eval(Node *node, uint64_t *out, int n) {
  uint64_t *v = eval_limbs(node);
  int bits = signed_bits(node->ty), vn = BI_LIMBS(bits);
  for (int i = 0; i < n; i++)
    out[i] = i < vn ? v[i] : bits < 0 && (int64_t)v[vn - 1] < 0 ? ~0ULL : 0;
}

bool wide_is_zero(Node *node) {
  uint64_t *v = eval_limbs(node);
  for (int i = 0; i < limbs_of(node->ty); i++)
    if (v[i])
      return false;
  return true;
}

int wide_compare(Node *node) {
  int c = bi_cmp(eval_limbs(node->lhs), signed_bits(node->lhs->ty),
                 eval_limbs(node->rhs), signed_bits(node->rhs->ty));
  switch (node->kind) {
  case ND_EQ: return c == 0;
  case ND_NE: return c != 0;
  case ND_LT: return c < 0;
  default:    return c <= 0;
  }
}

int wide_round(Node *node, int prec, uint64_t m[2], int *exp) {
  return bi_round(eval_limbs(node), signed_bits(node->ty), prec, m, exp);
}

static int precision_of(Type *ty) {
  return ty->kind == TY_FLOAT ? 24
         : ty->kind == TY_DOUBLE || target.long_double_is_double ? 53
         : target.long_double_is_quad ? 113 : 64;
}

long double wide_to_ldouble(Node *node, Type *ty) {
  uint64_t m[2];
  int exp, neg = wide_round(node, precision_of(ty), m, &exp);
  long double v = (long double)m[1] * 18446744073709551616.0L + (long double)m[0];
  for (; exp > 0; exp--)
    v *= 2;
  return neg ? -v : v;
}

bool wide_representable(Node *node, Type *ty) {
  if (is_flonum(node->ty)) {   // to an integer type
    Node *c = new_cast(node, ty);
    long double v = eval_float(node);
    return v - v == 0 && wide_to_ldouble(c, ty_ldouble) == v;
  }
  if (is_flonum(ty)) {
    uint64_t m[2];
    int exp, neg = wide_round(node, precision_of(ty), m, &exp);
    int n = limbs_of(node->ty) + 1;
    uint64_t *back = xcalloc(n, 8);
    bi_from_parts(back, -64 * n, n, m[0], m[1], exp, neg);
    return bi_cmp(back, -64 * n, eval_limbs(node), signed_bits(node->ty)) == 0;
  }
  if (ty->kind == TY_BOOL) {
    uint64_t one = 1;
    return wide_is_zero(node) || bi_cmp(eval_limbs(node), signed_bits(node->ty), &one, 64) == 0;
  }
  return bi_cmp(eval_limbs(new_cast(node, ty)), signed_bits(ty), eval_limbs(node),
                signed_bits(node->ty)) == 0;
}

//
// Lowering: tree construction
//

static Obj *fn;                // the function being rewritten

// Temporaries of the full expression being lowered, reused by later ones.
static Obj **temps;
static int ntemps, cap_temps;  // temps[0..ntemps_live) are in use
static int ntemps_live;
static int stmt_expr_depth;
static char canonical_name[] = "";   // Obj.name of temporaries known to be extended
static char temp_name[] = "";

static Node *mk(NodeKind kind, Type *ty, Token *tok, Node *lhs, Node *rhs) {
  Node *n = xcalloc(1, sizeof(Node));
  n->kind = kind;
  n->ty = ty;
  n->tok = tok;
  n->lhs = lhs;
  n->rhs = rhs;
  n->lowered = n;
  return n;
}

static Node *num(int64_t v, Type *ty, Token *tok) {
  Node *n = mk(ND_NUM, ty, tok, NULL, NULL);
  n->val = v;
  return n;
}

static Node *u64(uint64_t v, Token *tok) {
  return num((int64_t)v, ty_uintptr, tok);
}

static Node *var(Obj *o, Token *tok) {
  Node *n = mk(ND_VAR, o->ty, tok, NULL, NULL);
  n->var = o;
  return n;
}

static Node *cast(Node *e, Type *ty) {
  return e->ty == ty ? e : mk(ND_CAST, ty, e->tok, e, NULL);
}

static Node *bin(NodeKind kind, Node *a, Node *b) {
  return mk(kind, a->ty, a->tok, a, b);
}

static Node *compare(NodeKind kind, Node *a, Node *b) {
  return mk(kind, ty_int, a->tok, a, b);
}

static Node *assign(Node *lhs, Node *rhs) {
  return mk(ND_ASSIGN, lhs->ty, lhs->tok, lhs, rhs);
}

// a, then b; either may be NULL.
static Node *seq(Node *a, Node *b) {
  return !a ? b : !b ? a : mk(ND_COMMA, b->ty, b->tok, a, b);
}

static void then(Node **pre, Node *e) {
  *pre = seq(*pre, e);
}

static Obj *new_temp(Type *ty, char *name, Token *tok) {
  for (int i = ntemps_live; i < ntemps; i++)
    if (temps[i]->ty == ty) {
      Obj *o = temps[i];
      temps[i] = temps[ntemps_live];
      temps[ntemps_live++] = o;
      o->name = name;
      return o;
    }
  Obj *o = new_local_in(fn, ty, tok);
  o->name = name;
  if (ntemps == cap_temps) {
    cap_temps = cap_temps ? 2 * cap_temps : 16;
    temps = realloc(temps, sizeof(Obj *) * cap_temps);
  }
  temps[ntemps++] = temps[ntemps_live];
  temps[ntemps_live++] = o;
  return o;
}

// At the end of a full expression its temporaries become free, except in a
// statement expression, whose value may be one of them.
static void end_full_expression(void) {
  if (!stmt_expr_depth)
    ntemps_live = 0;
}

// A new 64-bit temporary set to e, evaluated in *pre.
static Node *hold(Node *e, Node **pre) {
  Obj *t = new_temp(ty_uintptr, canonical_name, e->tok);
  then(pre, assign(var(t, e->tok), cast(e, ty_uintptr)));
  return var(t, e->tok);
}

static Node *address(Node *lv) {
  return cast(mk(ND_ADDR, pointer_to(lv->ty), lv->tok, lv, NULL), pointer_to(ty_uintptr));
}

//
// Lowering: _BitInt(N) for N <= 64
//

static Node *lower(Node *n);
static Node *lower_lvalue(Node *n);

static bool is_small(Type *ty) {
  return is_bitint(ty) && ty->bit_width <= 64;
}

static bool is_whole(Type *ty) {
  return ty->bit_width == ty->size * 8;
}

// Whether the ABI defines every register bit that code for a value of the
// type's size relies on. Below 32 bits it does not: a callee or caller may
// leave anything above _BitInt(8), where char is extended in practice.
static bool is_whole_register(Type *ty) {
  return is_whole(ty) && ty->size >= 4;
}

// The type that operations on a small _BitInt are done in.
static Type *work_type(Type *ty) {
  if (ty->bit_width <= 32)
    return ty->is_unsigned ? ty_uint : ty_int;
  return ty->is_unsigned ? ty_uintptr : ty_intptr;
}

// e with the sign or zero extension of its low `width` bits.
static Node *extend_bits(Node *e, int width, bool is_unsigned) {
  int k = e->ty->size * 8 - width;
  if (k <= 0)
    return e;
  if (is_unsigned)
    return bin(ND_BITAND, e, num((int64_t)(~0ULL >> (64 - width)), e->ty, e->tok));
  Type *st = e->ty->size == 8 ? ty_intptr : ty_int;
  e = bin(ND_SHL, cast(e, st), num(k, st, e->tok));
  return bin(ND_SHR, e, num(k, st, e->tok));
}

// The value of type ty in the low bits of e, an expression of any integer type.
static Node *extend_small(Node *e, Type *ty) {
  return cast(extend_bits(cast(e, work_type(ty)), ty->bit_width, ty->is_unsigned), ty);
}

// Whether every value of type `from` is a value of type `to`.
static bool holds(Type *to, Type *from) {
  int t = signed_bits(to), f = signed_bits(from);
  if ((t < 0) == (f < 0))
    return BI_ABS(t) >= BI_ABS(f);
  return t < 0 && -t > f;
}

static bool has_wide(Type *ty) {
  return is_wide_bitint(ty);
}

static bool is_int_or_ptr(Type *ty) {
  return is_integer(ty) || ty->kind == TY_PTR;
}

// An expression of type w (int or 64 bits) whose low `width` bits are n's.
// Chains of operations that carry only upwards are extended once at the end.
static Node *low_bits(Node *n, Type *w, int width) {
  if (n->kind == ND_CAST && is_small(n->ty) && n->ty->bit_width >= width &&
      is_integer(n->lhs->ty) && n->lhs->ty->kind != TY_BOOL && !is_wide_int(n->lhs->ty)) {
    if (int_width(n->lhs->ty) >= width)
      return low_bits(n->lhs, w, width);
    return cast(lower(n->lhs), w);
  }
  if (is_small(n->ty) && n->ty->bit_width >= width && !n->lowered && !is_constant(n)) {
    Type *nw = work_type(n->ty);
    int nb = n->ty->bit_width;
    switch (n->kind) {
    case ND_ADD: case ND_SUB: case ND_MUL: case ND_BITAND: case ND_BITOR: case ND_BITXOR: {
      Node *a = low_bits(n->lhs, nw, nb), *b = low_bits(n->rhs, nw, nb);
      return cast(mk(n->kind, nw, n->tok, a, b), w);
    }
    case ND_NEG: case ND_BITNOT:
      return cast(mk(n->kind, nw, n->tok, low_bits(n->lhs, nw, nb), NULL), w);
    default:
      break;
    }
  }
  return cast(lower(n), w);
}

// A read of an lvalue of small _BitInt type.
static Node *read_small(Node *lv) {
  if (is_whole(lv->ty))
    return lv;
  if (lv->kind == ND_VAR && lv->var->is_local && !lv->var->addr_taken && !lv->var->ty->is_volatile)
    return lv;
  if (lv->kind == ND_MEMBER && lv->member->is_bitfield)
    return lv;   // extended from the field's width
  return extend_small(cast(lv, work_type(lv->ty)), lv->ty);
}

//
// Lowering: _BitInt(N) for N > 64
//

// An operand of a wide operation. Exactly one of k, lv and small is set.
typedef struct {
  uint64_t *k;       // a constant's limbs
  Node *lv;          // an lvalue that can be evaluated repeatedly
  Node *small;       // a 64-bit temporary
  int bits;          // width, negative if signed (bitint_limbs.h)
  bool canonical;    // lv: the unused bits are known to be extended
} Operand;

static bool safe_constant(Node *n);

// Whether n is a constant that can be evaluated without a diagnostic.
static bool foldable(Node *n) {
  return is_constant(n) && safe_constant(n);
}

static bool safe_constant(Node *n) {
  if (!n)
    return true;
  if (!n->ty || (!is_integer(n->ty) && !is_flonum(n->ty)))
    return false;
  if (!safe_constant(n->lhs) || !safe_constant(n->rhs) || !safe_constant(nx(n)->cond) ||
      !safe_constant(nx(n)->then) || !safe_constant(nx(n)->els))
    return false;
  if ((n->kind == ND_DIV || n->kind == ND_MOD) && is_integer(n->ty) && wide_is_zero(n->rhs))
    return false;
  return true;
}

// Makes r, a lowered expression with a value in memory, an lvalue that can be
// evaluated repeatedly and has no side effects; those go to *pre.
static Node *stable(Node *r, Node **pre) {
  switch (r->kind) {
  case ND_VAR:
    return r;
  case ND_MEMBER: {
    if (r->member->is_bitfield)
      break;
    Node *m = mk(ND_MEMBER, r->ty, r->tok, stable(r->lhs, pre), NULL);
    m->member = r->member;
    return m;
  }
  case ND_COMMA:
    then(pre, r->lhs);
    return stable(r->rhs, pre);
  case ND_DEREF: {
    Obj *p = new_temp(ty_uintptr, temp_name, r->tok);
    then(pre, assign(var(p, r->tok), cast(r->lhs, ty_uintptr)));
    return mk(ND_DEREF, r->ty, r->tok, cast(var(p, r->tok), pointer_to(r->ty)), NULL);
  }
  default:
    break;
  }
  Obj *t = new_temp(r->ty, temp_name, r->tok);
  then(pre, assign(var(t, r->tok), r));
  return var(t, r->tok);
}

// Opens the integer expression e as an operand. mod: if not 0, only its value
// modulo 2^mod matters; otherwise its exact value does.
static Operand open_operand(Node *e, int mod, Node **pre) {
  Operand o = {0};
  while (e->kind == ND_CAST && is_integer(e->ty) && e->ty->kind != TY_BOOL && !e->lowered &&
         is_integer(e->lhs->ty) &&
         (holds(e->ty, e->lhs->ty) || (mod && int_width(e->ty) >= mod)))
    e = e->lhs;
  o.bits = signed_bits(e->ty);
  if (is_integer(e->ty) && foldable(e)) {
    o.k = eval_limbs(e);
    o.canonical = true;
    return o;
  }
  if (is_wide_int(e->ty)) {
    Node *r = lower(e);
    if (e->ty->kind == TY_INT128 && r->kind != ND_VAR) {
      Obj *t = new_temp(r->ty, canonical_name, e->tok);
      then(pre, assign(var(t, e->tok), r));
      r = var(t, e->tok);
    }
    o.lv = stable(r, pre);
    o.canonical = o.bits % 64 == 0 || (o.lv->kind == ND_VAR && o.lv->var->name == canonical_name);
    return o;
  }
  o.small = hold(lower(e), pre);
  o.bits = o.bits < 0 ? -64 : 64;
  o.canonical = true;
  return o;
}

static Node *limb_at(Node *lv, int i) {
  static Member **members;
  static int cap;
  if (i >= cap) {
    int n = i + 16;
    members = realloc(members, sizeof(Member *) * n);
    memset(members + cap, 0, sizeof(Member *) * (n - cap));
    cap = n;
  }
  if (!members[i] || members[i]->ty != ty_uintptr) {
    Member *m = members[i] = xcalloc(1, sizeof(Member));
    m->ty = ty_uintptr;
    m->align = 8;
    m->offset = 8 * i;
    m->idx = i;
  }
  if (lv->ty->kind == TY_INT128) {   // the code generators want a structure here
    Type *p = pointer_to(bitint_type(128, lv->ty->is_unsigned));
    lv = mk(ND_DEREF, p->base, lv->tok, cast(mk(ND_ADDR, pointer_to(lv->ty), lv->tok, lv, NULL), p), NULL);
  }
  Node *n = mk(ND_MEMBER, ty_uintptr, lv->tok, lv, NULL);
  n->member = members[i];
  return n;
}

static Node *sign_fill(Node *e) {
  Node *s = bin(ND_SHR, cast(e, ty_intptr), num(63, ty_intptr, e->tok));
  return cast(s, ty_uintptr);
}

// Limb i of the operand, extended to any number of limbs.
static Node *limb(Operand *o, int i, Token *tok) {
  int n = BI_LIMBS(o->bits), top = BI_ABS(o->bits) % 64;
  bool fill = i >= n;
  if (o->k)
    return u64(!fill ? o->k[i] : o->bits < 0 && (int64_t)o->k[n - 1] < 0 ? ~0ULL : 0, tok);
  if (fill && o->bits > 0)
    return u64(0, tok);
  if (o->small)
    return fill ? sign_fill(o->small) : o->small;
  Node *v = limb_at(o->lv, fill ? n - 1 : i);
  if (fill)
    return o->canonical ? sign_fill(v)
                        : sign_fill(bin(ND_SHL, v, u64(64 - top, tok)));
  if (i == n - 1 && !o->canonical)
    return cast(extend_bits(v, top, o->bits > 0), ty_uintptr);
  return v;
}

static Type *runtime_param(Type **cur, Type *ty) {
  Type *p = copy_type(ty);
  p->next = NULL;
  *cur = p;
  return p;
}

// A call of the runtime function `name`; args is NULL-terminated.
static Node *call(char *name, Type *ret, Node **args, Token *tok) {
  Type *fty = func_type(ret);
  Type **cur = &fty->params;
  Node head = {0}, *last = &head;
  for (int i = 0; args[i]; i++) {
    cur = &runtime_param(cur, args[i]->ty)->next;
    Node *a = mk(ND_NULL_EXPR, NULL, tok, NULL, NULL);
    copy_node(a, args[i]);
    a->lowered = a;
    a->next = NULL;
    last = last->next = a;
  }
  Obj *f = runtime_function(name, fty, fn, tok);
  Node *c = mk(ND_FUNCALL, ret, tok, var(f, tok), NULL);
  c->nothrow = true;
  c->func_ty = fty;
  c->args = head.next;
  return c;
}

static Node *int_num(int v, Token *tok) {
  return num(v, ty_int, tok);
}

static Node *operand_address(Operand *o, Token *tok) {
  if (o->small)
    return address(o->small);
  if (o->lv)
    return address(o->lv);
  int n = BI_LIMBS(o->bits);
  char *data = xcalloc(n, 8);
  for (int i = 0; i < n; i++)
    for (int j = 0; j < 8; j++)
      data[8 * i + j] = (char)(o->k[i] >> (8 * j));
  Obj *c = new_const_object(array_of(ty_uintptr, n), data, fn, tok);
  return address(var(c, tok));
}

// r = name(a [, b]) where dst has type ty; count: an extra argument.
static Node *call_op(char *name, Node *dst, Operand *a, Operand *b, Node *count) {
  Token *tok = dst->tok;
  Type *ty = dst->ty;
  Node *args[9] = {address(dst), int_num(signed_bits(ty), tok), int_num(ty->size / 8, tok),
                   operand_address(a, tok), int_num(a->bits, tok)};
  int n = 5;
  if (b) {
    args[n++] = operand_address(b, tok);
    args[n++] = int_num(b->bits, tok);
  }
  if (count)
    args[n++] = count;
  return call(name, ty_void, args, tok);
}

// How many limbs an operation may have to be expanded in place.
enum { INLINE_CARRY = 4, INLINE_PLAIN = 8 };

// Stores the limbs v[0..limbs_of) to dst, lowest first or (down) highest
// first, extending the top one if `extend`, and fills the padding limb.
static void store_limbs(Node *dst, Node **v, bool extend, bool down, Node **pre) {
  Type *ty = dst->ty;
  int n = limbs_of(ty), top = ty->bit_width % 64;
  if (extend && top)
    v[n - 1] = cast(extend_bits(v[n - 1], top, ty->is_unsigned), ty_uintptr);
  for (int k = 0; k < n; k++) {
    int i = down ? n - 1 - k : k;
    then(pre, assign(limb_at(dst, i), v[i]));
  }
  for (int i = n; i < ty->size / 8; i++)
    then(pre, assign(limb_at(dst, i), ty->is_unsigned ? u64(0, dst->tok)
                                                      : sign_fill(limb_at(dst, n - 1))));
}

static bool in_type(Operand *o, Type *ty) {
  int t = signed_bits(ty);
  return (t < 0) == (o->bits < 0) ? BI_ABS(t) >= BI_ABS(o->bits) : t < 0 && -t > o->bits;
}

static bool is_operand_var(Operand *o, Node *dst) {
  return o->lv && o->lv->kind == ND_VAR && dst->kind == ND_VAR && o->lv->var == dst->var;
}

static Node *pick(Node *cond, Node *a, Node *b) {
  Node *n = mk(ND_COND, a->ty, a->tok, NULL, NULL);
  nxw(n)->cond = cond;
  nxw(n)->then = a;
  nxw(n)->els = b;
  return n;
}

// Shift of x by a variable count c (a 64-bit temporary), two limbs.
static void shift_two(bool left, Operand *x, Node *c, Node *dst, Node **pre) {
  Token *tok = dst->tok;
  Node *x0 = hold(limb(x, 0, tok), pre), *x1 = hold(limb(x, 1, tok), pre);
  Node *s = hold(bin(ND_BITAND, c, u64(63, tok)), pre);
  Node *inv = bin(ND_BITXOR, s, u64(63, tok));
  Node *big = compare(ND_NE, bin(ND_BITAND, c, u64(64, tok)), u64(0, tok));
  Node *v[2];
  if (left) {
    Node *lo = hold(bin(ND_SHL, x0, s), pre);
    Node *hi = bin(ND_BITOR, bin(ND_SHL, x1, s),
                   bin(ND_SHR, bin(ND_SHR, x0, u64(1, tok)), inv));
    v[1] = hold(pick(big, lo, hi), pre);
    v[0] = pick(big, u64(0, tok), lo);
  } else {
    bool sgn = !dst->ty->is_unsigned;
    Type *t = sgn ? ty_intptr : ty_uintptr;
    Node *hi = hold(bin(ND_SHR, cast(x1, t), cast(s, t)), pre);
    Node *lo = bin(ND_BITOR, bin(ND_SHR, x0, s),
                   bin(ND_SHL, bin(ND_SHL, x1, u64(1, tok)), inv));
    v[0] = pick(big, hi, lo);
    v[1] = pick(big, sgn ? sign_fill(x1) : u64(0, tok), hi);
  }
  store_limbs(dst, v, left, false, pre);
}

// The count of a shift as a value of type unsigned int. Counts of 2^32 and
// more are undefined, like all from the width on.
static Node *shift_count(Node *n, Node **pre) {
  if (has_wide(n->ty)) {
    Operand o = open_operand(n, 32, pre);
    return cast(limb(&o, 0, n->tok), ty_uint);
  }
  return cast(lower(n), ty_uint);
}

static bool is_wide_op(Node *n) {
  switch (n->kind) {
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD: case ND_BITAND:
  case ND_BITOR: case ND_BITXOR: case ND_SHL: case ND_SHR: case ND_NEG: case ND_BITNOT:
  case ND_CAST:
    return has_wide(n->ty) && !n->lowered;
  default:
    return false;
  }
}

// k if the constant n is 2^k, else -1.
static int power_of_two(Node *n) {
  uint64_t *v = eval_limbs(n);
  int k = -1;
  for (int i = 0; i < limbs_of(n->ty); i++) {
    if (!v[i])
      continue;
    if (k >= 0 || (v[i] & (v[i] - 1)))
      return -1;
    k = 64 * i + 63 - bi_clz64(v[i]);
  }
  return k;
}

// Evaluates n, for which is_wide_op holds, into dst, an lvalue as stable()
// makes them whose type has n's width and sign. dst may be a variable that n
// reads. Operands are evaluated completely before dst is written.
static void emit(Node *n, Node *dst, Node **pre) {
  Type *ty = dst->ty;
  Token *tok = dst->tok = n->tok;
  int width = ty->bit_width, nl = limbs_of(ty);
  Node *v[INLINE_PLAIN];

  switch (n->kind) {
  case ND_CAST: {
    Type *from = n->lhs->ty;
    if (is_flonum(from)) {
      Node *e = lower(n->lhs);
      Node *args[5] = {address(dst), int_num(signed_bits(ty), tok), int_num(ty->size / 8, tok)};
      if (from->kind == TY_LDOUBLE && !target.long_double_is_double) {
        Obj *t = new_temp(from, temp_name, tok);
        then(pre, assign(var(t, tok), e));
        args[3] = address(var(t, tok));
        then(pre, call(target.long_double_is_quad ? "__andoc_bi_from_quad" : "__andoc_bi_from_x87",
                       ty_void, args, tok));
      } else {
        args[3] = cast(e, ty_double);
        then(pre, call("__andoc_bi_from_double", ty_void, args, tok));
      }
      return;
    }
    if (!is_int_or_ptr(from))
      error_tok(tok, "invalid conversion to _BitInt");
    Operand a = open_operand(n->lhs, width, pre);
    if (nl <= INLINE_PLAIN) {
      for (int i = 0; i < nl; i++)
        v[i] = limb(&a, i, tok);
      store_limbs(dst, v, !in_type(&a, ty), false, pre);
    } else {
      then(pre, call_op("__andoc_bi_ext", dst, &a, NULL, NULL));
    }
    return;
  }

  case ND_BITAND: case ND_BITOR: case ND_BITXOR: case ND_BITNOT: {
    Operand a = open_operand(n->lhs, width, pre), b;
    if (n->kind == ND_BITNOT) {
      if (nl > INLINE_PLAIN) {
        then(pre, call_op("__andoc_bi_not", dst, &a, NULL, NULL));
        return;
      }
      for (int i = 0; i < nl; i++)
        v[i] = mk(ND_BITNOT, ty_uintptr, tok, limb(&a, i, tok), NULL);
      store_limbs(dst, v, ty->is_unsigned || !in_type(&a, ty), false, pre);
      return;
    }
    b = open_operand(n->rhs, width, pre);
    if (nl > INLINE_PLAIN) {
      then(pre, call_op(n->kind == ND_BITAND ? "__andoc_bi_and" : n->kind == ND_BITOR
                        ? "__andoc_bi_or" : "__andoc_bi_xor", dst, &a, &b, NULL));
      return;
    }
    for (int i = 0; i < nl; i++)
      v[i] = bin(n->kind, limb(&a, i, tok), limb(&b, i, tok));
    store_limbs(dst, v, !in_type(&a, ty) || !in_type(&b, ty), false, pre);
    return;
  }

  case ND_ADD: case ND_SUB: case ND_NEG: {
    bool sub = n->kind != ND_ADD;
    Operand a = {0}, b;
    if (n->kind == ND_NEG) {
      static uint64_t zero[1];
      a.k = zero;
      a.bits = 64;
      a.canonical = true;
      b = open_operand(n->lhs, width, pre);
    } else {
      a = open_operand(n->lhs, width, pre);
      b = open_operand(n->rhs, width, pre);
    }
    if (nl > INLINE_CARRY) {
      then(pre, call_op(sub ? "__andoc_bi_sub" : "__andoc_bi_add", dst, &a, &b, NULL));
      return;
    }
    Node *carry = NULL;
    for (int i = 0; i < nl; i++) {
      Node *x = limb(&a, i, tok), *y = limb(&b, i, tok);
      NodeKind op = sub ? ND_SUB : ND_ADD;
      if (i == nl - 1) {   // no carry out
        v[i] = bin(op, x, y);
        if (carry)
          v[i] = bin(op, v[i], carry);
        break;
      }
      x = hold(x, pre);
      if (sub)
        y = y->kind == ND_NUM ? y : hold(y, pre);
      Node *t = hold(bin(op, x, y), pre);
      Node *c = sub ? compare(ND_LT, x, y) : compare(ND_LT, t, x);
      if (carry) {
        Node *t2 = hold(bin(op, t, carry), pre);
        c = mk(ND_BITOR, ty_int, tok, c, sub ? compare(ND_LT, t, carry) : compare(ND_LT, t2, t));
        t = t2;
      }
      carry = hold(c, pre);
      v[i] = t;
    }
    store_limbs(dst, v, true, false, pre);
    return;
  }

  case ND_SHL: {
    Operand a = open_operand(n->lhs, width, pre);
    if (nl <= INLINE_PLAIN && foldable(n->rhs)) {
      uint64_t c = (uint64_t)eval_limbs(n->rhs)[0];
      int w = (int)(MIN(c, 65535) / 64), s = (int)(c % 64);
      for (int i = 0; i < nl; i++) {
        v[i] = i >= w ? limb(&a, i - w, tok) : u64(0, tok);
        if (s && i >= w)
          v[i] = bin(ND_SHL, v[i], u64(s, tok));
        if (s && i > w)
          v[i] = bin(ND_BITOR, v[i], bin(ND_SHR, limb(&a, i - w - 1, tok), u64(64 - s, tok)));
      }
      store_limbs(dst, v, true, true, pre);
      return;
    }
    Node *c = shift_count(n->rhs, pre);
    if (nl == 2)
      shift_two(true, &a, hold(c, pre), dst, pre);
    else
      then(pre, call_op("__andoc_bi_shl", dst, &a, NULL, c));
    return;
  }

  case ND_SHR: {
    Operand a = open_operand(n->lhs, 0, pre);
    if (nl <= INLINE_PLAIN && foldable(n->rhs)) {
      uint64_t c = (uint64_t)eval_limbs(n->rhs)[0];
      int w = (int)(MIN(c, 65535) / 64), s = (int)(c % 64);
      Type *t = ty->is_unsigned ? ty_uintptr : ty_intptr;
      for (int i = 0; i < nl; i++) {
        v[i] = limb(&a, MIN(i + w, nl), tok);
        if (!s)
          continue;
        if (i == nl - 1) {
          v[i] = cast(bin(ND_SHR, cast(v[i], t), num(s, t, tok)), ty_uintptr);
          continue;
        }
        v[i] = bin(ND_BITOR, bin(ND_SHR, v[i], u64(s, tok)),
                   bin(ND_SHL, limb(&a, MIN(i + w + 1, nl), tok), u64(64 - s, tok)));
      }
      // Filling limbs read the top limb of a, so it must still be there.
      if (w + (s != 0) > 0 && is_operand_var(&a, dst))
        for (int i = 0; i < nl; i++)
          v[i] = hold(v[i], pre);
      store_limbs(dst, v, false, false, pre);
      return;
    }
    Node *c = shift_count(n->rhs, pre);
    if (nl == 2)
      shift_two(false, &a, hold(c, pre), dst, pre);
    else
      then(pre, call_op("__andoc_bi_shr", dst, &a, NULL, c));
    return;
  }

  case ND_MUL: case ND_DIV: case ND_MOD: {
    int log = n->kind != ND_MUL && ty->is_unsigned && foldable(n->rhs) ? power_of_two(n->rhs) : -1;
    if (log >= 0) {   // x / 2^log, x % 2^log
      Node *r = mk(ND_SHR, n->ty, tok, n->lhs, num(log, ty_int, tok));
      if (n->kind == ND_MOD) {
        r->kind = ND_BITAND;
        r->rhs = mk(ND_SUB, n->rhs->ty, tok, n->rhs, new_cast(num(1, ty_int, tok), n->rhs->ty));
        r->rhs->rhs->lowered = r->rhs->lowered = NULL;
      }
      r->lowered = NULL;
      emit(r, dst, pre);
      return;
    }
    int mod = n->kind == ND_MUL ? width : 0;
    Operand a = open_operand(n->lhs, mod, pre), b = open_operand(n->rhs, mod, pre);
    if (n->kind == ND_MUL && nl == 2) {
      Node *x0 = hold(limb(&a, 0, tok), pre), *y0 = hold(limb(&b, 0, tok), pre);
      Node *hi = mk(ND_BUILTIN, ty_uintptr, tok, x0, y0);
      hi->builtin = BI_UMULH;
      hi = bin(ND_ADD, hi, bin(ND_MUL, limb(&a, 1, tok), y0));
      v[1] = hold(bin(ND_ADD, hi, bin(ND_MUL, x0, limb(&b, 1, tok))), pre);
      v[0] = bin(ND_MUL, x0, y0);
      store_limbs(dst, v, true, false, pre);
      return;
    }
    Node *out = dst;
    if (is_operand_var(&a, dst) || is_operand_var(&b, dst))
      out = var(new_temp(ty, canonical_name, tok), tok);
    then(pre, call_op(n->kind == ND_MUL ? "__andoc_bi_mul" : n->kind == ND_DIV
                      ? "__andoc_bi_div" : "__andoc_bi_mod", out, &a, &b, NULL));
    if (out != dst)
      then(pre, assign(dst, out));
    return;
  }
  default:
    unreachable();
  }
}

// n != 0 as an int, for n of any wide type.
static Node *test_wide(Node *n) {
  Node *pre = NULL;
  Operand o = open_operand(n, 0, &pre);
  int nl = BI_LIMBS(o.bits);
  if (nl > INLINE_PLAIN && !o.k) {
    Node *args[3] = {operand_address(&o, n->tok), int_num(o.bits, n->tok)};
    return seq(pre, call("__andoc_bi_test", ty_int, args, n->tok));
  }
  Node *v = NULL;
  for (int i = 0; i < nl; i++)
    v = v ? bin(ND_BITOR, v, limb(&o, i, n->tok)) : limb(&o, i, n->tok);
  return seq(pre, compare(ND_NE, v, u64(0, n->tok)));
}

// n in a context where only its truth matters.
static Node *lower_truth(Node *n) {
  if (!has_wide(n->ty))
    return lower(n);
  Node *r = test_wide(n);
  r->expect = n->expect;
  return r;
}

static Node *compare_wide(Node *n) {
  Token *tok = n->tok;
  Node *pre = NULL;
  Operand a = open_operand(n->lhs, 0, &pre), b = open_operand(n->rhs, 0, &pre);
  int nl = MAX(BI_LIMBS(a.bits), BI_LIMBS(b.bits));
  bool eq = n->kind == ND_EQ || n->kind == ND_NE;
  // Operands of different signs may need a limb more to tell them apart.
  if ((a.bits < 0) != (b.bits < 0) && nl < limbs_of(n->lhs->ty))
    nl++;
  if (nl > (eq ? INLINE_PLAIN : INLINE_CARRY)) {
    Node *args[5] = {operand_address(&a, tok), int_num(a.bits, tok),
                     operand_address(&b, tok), int_num(b.bits, tok)};
    return seq(pre, compare(n->kind, call("__andoc_bi_cmp", ty_int, args, tok), int_num(0, tok)));
  }
  if (eq) {
    Node *v = NULL;
    for (int i = 0; i < nl; i++) {
      Node *x = bin(ND_BITXOR, limb(&a, i, tok), limb(&b, i, tok));
      v = v ? bin(ND_BITOR, v, x) : x;
    }
    return seq(pre, compare(n->kind, v, u64(0, tok)));
  }
  // a < b: the borrow of a - b, with the top limbs compared as signed
  // ones if an operand is. a <= b is !(b < a).
  Operand *x = n->kind == ND_LT ? &a : &b, *y = n->kind == ND_LT ? &b : &a;
  bool sgn = a.bits < 0 || b.bits < 0;
  Node *lt = NULL;
  for (int i = 0; i < nl; i++) {
    bool s = sgn && i == nl - 1;
    Type *t = s ? ty_intptr : ty_uintptr;
    Node *p = hold(limb(x, i, tok), &pre), *q = hold(limb(y, i, tok), &pre);
    Node *less = compare(ND_LT, cast(p, t), cast(q, t));
    if (lt) {
      Node *same = mk(ND_BITAND, ty_int, tok, compare(ND_EQ, p, q), lt);
      less = mk(ND_BITOR, ty_int, tok, less, same);
    }
    lt = i < nl - 1 ? cast(hold(less, &pre), ty_int) : less;
  }
  if (n->kind == ND_LE)
    lt = compare(ND_EQ, lt, int_num(0, tok));
  return seq(pre, lt);
}

// Conversion of a wide value to another scalar type.
static Node *convert_from_wide(Node *n) {
  Type *to = n->ty;
  Token *tok = n->tok;
  if (to->kind == TY_BOOL)
    return cast(test_wide(n->lhs), ty_bool);
  Node *pre = NULL;
  if (is_flonum(to)) {
    Operand a = open_operand(n->lhs, 0, &pre);
    if (to->kind == TY_LDOUBLE && !target.long_double_is_double) {
      Obj *t = new_temp(to, temp_name, tok);
      Node *args[4] = {address(var(t, tok)), operand_address(&a, tok), int_num(a.bits, tok)};
      then(&pre, call(target.long_double_is_quad ? "__andoc_bi_to_quad" : "__andoc_bi_to_x87",
                      ty_void, args, tok));
      return seq(pre, var(t, tok));
    }
    Node *args[3] = {operand_address(&a, tok), int_num(a.bits, tok)};
    bool f = to->kind == TY_FLOAT;
    return seq(pre, cast(call(f ? "__andoc_bi_to_float" : "__andoc_bi_to_double",
                              f ? ty_float : ty_double, args, tok), to));
  }
  if (to->kind == TY_INT128) {
    Operand a = open_operand(n->lhs, 128, &pre);
    Obj *t = new_temp(to, canonical_name, tok);
    for (int i = 0; i < 2; i++)
      then(&pre, assign(limb_at(var(t, tok), i), limb(&a, i, tok)));
    return seq(pre, var(t, tok));
  }
  Operand a = open_operand(n->lhs, is_integer(to) ? int_width(to) : 64, &pre);
  Node *v = limb(&a, 0, tok);
  return seq(pre, is_bitint(to) ? extend_small(v, to) : cast(v, to));
}

// Bit-fields of a wide type: a field of any width at any bit position, in
// pieces that lie in one unit (64 bits, or a byte when the structure may end
// or be misaligned inside a 64-bit one).
static Node *field_piece(Node *base, int64_t pos, int *width) {
  int unit = base->ty->align >= 8 ? 64 : 8;
  Member *m = xcalloc(1, sizeof(Member));
  m->ty = unit == 64 ? ty_uintptr : ty_uchar;
  m->align = m->bf_unit = unit / 8;
  m->is_bitfield = true;
  m->offset = (int)(pos / unit * (unit / 8));
  m->bit_offset = (int)(pos % unit);
  m->bit_width = *width = MIN(*width, unit - m->bit_offset);
  Node *n = mk(ND_MEMBER, m->ty, base->tok, base, NULL);
  n->member = m;
  if (m->bit_width == unit) {   // a whole unit
    m->is_bitfield = false;
    m->bit_width = 0;
  }
  return n;
}

static int64_t field_position(Member *m) {
  return (int64_t)m->offset * 8 + m->bit_offset;
}

// The value of the field m of base, a stable lvalue, in a new temporary.
static Node *read_field(Node *base, Member *m, Type *ty, Node **pre) {
  Token *tok = base->tok;
  Obj *t = new_temp(ty, canonical_name, tok);
  int w = m->bit_width, nf = (w + 63) / 64, nl = ty->size / 8;
  for (int i = 0; i < nl; i++) {
    Node *v = NULL;
    if (i >= nf) {
      v = ty->is_unsigned ? u64(0, tok) : sign_fill(limb_at(var(t, tok), nf - 1));
    } else {
      int bits = MIN(64, w - 64 * i);
      for (int done = 0; done < bits;) {
        int k = bits - done;
        Node *p = cast(field_piece(base, field_position(m) + 64 * i + done, &k), ty_uintptr);
        if (done)
          p = bin(ND_SHL, p, u64(done, tok));
        v = v ? bin(ND_BITOR, v, p) : p;
        done += k;
      }
      if (!ty->is_unsigned)
        v = cast(extend_bits(v, bits, false), ty_uintptr);
    }
    then(pre, assign(limb_at(var(t, tok), i), v));
  }
  return var(t, tok);
}

static Node *assign_field(Node *n) {
  Node *pre = NULL;
  Member *m = n->lhs->member;
  Node *base = stable(lower_lvalue(n->lhs->lhs), &pre);
  Operand a = open_operand(n->rhs, m->bit_width, &pre);
  for (int i = 0; i * 64 < m->bit_width; i++) {
    Node *v = hold(limb(&a, i, n->tok), &pre);
    int bits = MIN(64, m->bit_width - 64 * i);
    for (int done = 0; done < bits;) {
      int k = bits - done;
      Node *p = field_piece(base, field_position(m) + 64 * i + done, &k);
      then(&pre, assign(p, cast(done ? bin(ND_SHR, v, u64(done, n->tok)) : v, p->ty)));
      done += k;
    }
  }
  Type *ty = n->lhs->ty;
  Node *value = read_field(base, m, ty, &pre);
  return seq(pre, value);
}

//
// Lowering: the walk
//

static void lower_list(Node **pp) {
  for (; *pp; pp = &(*pp)->next) {
    Node *next = (*pp)->next, *r = lower(*pp);
    if (r != *pp) {   // the replacement may be shared: link a copy
      Node *c = mk(ND_NULL_EXPR, NULL, r->tok, NULL, NULL);
      copy_node(c, r);
      c->lowered = c;
      c->next = next;
      *pp = c;
    }
  }
}

// The object that n designates, with every expression inside it lowered.
static Node *lower_lvalue(Node *n) {
  switch (n->kind) {
  case ND_VAR: case ND_VLA_PTR:
    return n;
  case ND_MEMBER:
    n->lhs = lower_lvalue(n->lhs);
    return n;
  case ND_DEREF:
    n->lhs = lower(n->lhs);
    return n;
  case ND_COMMA:
    if (!n->lowered) {
      n->lhs = lower(n->lhs);
      n->rhs = lower_lvalue(n->rhs);
    }
    return n;
  default:
    return lower(n);
  }
}

static Node *constant(Node *n) {
  Type *ty = n->ty;
  if (!has_wide(ty)) {
    Node *k = num(0, ty, n->tok);
    k->val = (int64_t)eval_limbs(n)[0];
    return k;
  }
  Operand o = {.k = xcalloc(ty->size, 1), .bits = ty->size * 8};
  wide_eval(n, o.k, ty->size / 8);
  return mk(ND_DEREF, ty, n->tok, cast(operand_address(&o, n->tok), pointer_to(ty)), NULL);
}

static Node *switch_wide(Node *n) {
  // The cases become labels; a chain of comparisons jumps to them.
  Token *tok = n->tok;
  Node *head = mk(ND_BLOCK, NULL, tok, NULL, NULL), **tail = &head->body;
  Obj *t = new_local_in(fn, nx(n)->cond->ty, tok);
  Node *set = mk(ND_EXPR_STMT, NULL, tok, NULL, NULL);
  set->lhs = mk(ND_ASSIGN, t->ty, tok, var(t, tok), nx(n)->cond);
  set->lhs->lowered = NULL;
  set->lowered = NULL;
  *tail = set;
  tail = &set->next;
  for (Node *c = nx(n)->case_next; c; c = nx(c)->case_next) {
    Node *test;
    if (nx(c)->cas_old == nx(c)->cas_new) {
      test = compare(ND_EQ, var(t, tok), nx(c)->cas_old);
    } else {
      Node *lo = compare(ND_LE, nx(c)->cas_old, var(t, tok)), *hi = compare(ND_LE, var(t, tok), nx(c)->cas_new);
      lo->lowered = hi->lowered = NULL;
      test = mk(ND_LOGAND, ty_int, tok, lo, hi);
    }
    test->lowered = NULL;
    Node *jump = mk(ND_GOTO, NULL, tok, NULL, NULL);
    nxw(jump)->unique_label = nx(c)->unique_label;
    Node *s = mk(ND_IF, NULL, tok, NULL, NULL);
    nxw(s)->cond = test;
    nxw(s)->then = jump;
    s->lowered = NULL;
    *tail = s;
    tail = &s->next;
    c->kind = ND_LABEL;
    nxw(c)->cas_old = nxw(c)->cas_new = NULL;
  }
  Node *jump = mk(ND_GOTO, NULL, tok, NULL, NULL);
  nxw(jump)->unique_label = nx(n)->default_case ? nx(nx(n)->default_case)->unique_label : nx(n)->brk_label;
  if (nx(n)->default_case)
    nx(n)->default_case->kind = ND_LABEL;
  *tail = jump;
  jump->next = nx(n)->then;
  Node *end = mk(ND_LABEL, NULL, tok, mk(ND_NULL_EXPR, ty_void, tok, NULL, NULL), NULL);
  nxw(end)->unique_label = nx(n)->brk_label;
  if (nx(n)->then) {
    // n->then is one statement, but not necessarily a block
    Node *body = mk(ND_BLOCK, NULL, tok, NULL, NULL);
    body->body = nx(n)->then;
    body->lowered = NULL;
    jump->next = body;
    body->next = end;
  } else {
    jump->next = end;
  }
  head->lowered = NULL;
  return lower(head);
}

// Lowers the operands of a node that needs no change itself.
static void lower_children(Node *n) {
  bool value = n->ty != NULL;
  if (n->kind == ND_ASSIGN || n->kind == ND_ADDR || n->kind == ND_MEMBER) {
    n->lhs = lower_lvalue(n->lhs);
  } else if (n->kind == ND_NOT || n->kind == ND_LOGAND || n->kind == ND_LOGOR) {
    n->lhs = lower_truth(n->lhs);
    if (n->rhs)
      n->rhs = lower_truth(n->rhs);
    return;
  } else if (n->lhs) {
    n->lhs = lower(n->lhs);
  }
  if (n->kind == ND_EXPR_STMT || n->kind == ND_RETURN)
    end_full_expression();
  if (n->rhs)
    n->rhs = lower(n->rhs);
  if (nx(n)->init)
    nxw(n)->init = lower(nx(n)->init);
  if (nx(n)->cond) {
    if (n->kind == ND_SWITCH || n->kind == ND_BUILTIN)
      nxw(n)->cond = lower(nx(n)->cond);
    else
      nxw(n)->cond = lower_truth(nx(n)->cond);
    if (!value)
      end_full_expression();
  }
  if (nx(n)->inc) {
    nxw(n)->inc = lower(nx(n)->inc);
    end_full_expression();
  }
  if (nx(n)->then)
    nxw(n)->then = lower(nx(n)->then);
  if (nx(n)->els)
    nxw(n)->els = lower(nx(n)->els);
  if (n->body) {
    bool se = n->kind == ND_STMT_EXPR;
    stmt_expr_depth += se;
    lower_list(&n->body);
    stmt_expr_depth -= se;
  }
  if (n->args)
    lower_list(&n->args);
  if (nx(n)->cas_addr) {
    nxw(n)->cas_addr = lower(nx(n)->cas_addr);
    nxw(n)->cas_old = lower(nx(n)->cas_old);
    nxw(n)->cas_new = lower(nx(n)->cas_new);
  }
  if (nx(n)->asm_outputs)
    lower_list(&nxw(n)->asm_outputs);
  if (nx(n)->asm_inputs)
    lower_list(&nxw(n)->asm_inputs);
}

static Node *lower_wide_value(Node *n) {
  Node *pre = NULL;
  switch (n->kind) {
  case ND_VAR: case ND_DEREF:
    return lower_lvalue(n);
  case ND_MEMBER:
    lower_lvalue(n);
    if (!n->member->is_bitfield)
      return n;
    Node *f = read_field(stable(n->lhs, &pre), n->member, n->ty, &pre);
    return seq(pre, f);
  case ND_ASSIGN: {
    Node *lhs = n->lhs;
    if (lhs->kind == ND_MEMBER && lhs->member->is_bitfield)
      return assign_field(n);
    // A value computed for a local that nothing else can see is computed in place.
    if (lhs->kind == ND_VAR && lhs->var->is_local && !lhs->var->addr_taken &&
        !lhs->ty->is_volatile && is_wide_op(n->rhs) && !foldable(n->rhs)) {
      Node *dst = var(lhs->var, n->tok);
      emit(n->rhs, dst, &pre);
      return seq(pre, dst);
    }
    lower_children(n);
    return n;
  }
  case ND_FUNCALL:
    lower_children(n);
    if (!n->ret_buffer)
      n->ret_buffer = new_local_in(fn, n->ty, n->tok);
    return n;
  default:
    if (is_wide_op(n)) {
      Node *dst = var(new_temp(n->ty, canonical_name, n->tok), n->tok);
      emit(n, dst, &pre);
      return seq(pre, dst);
    }
    lower_children(n);
    return n;
  }
}

static Node *lower_small_value(Node *n) {
  Type *ty = n->ty, *w = work_type(ty);
  switch (n->kind) {
  case ND_VAR: case ND_DEREF: case ND_MEMBER:
    return read_small(lower_lvalue(n));
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_NEG:
    return extend_small(low_bits(n, w, ty->bit_width), ty);
  case ND_BITNOT: case ND_BITAND: case ND_BITOR: case ND_BITXOR: {
    Node *a = cast(lower(n->lhs), w), *b = n->rhs ? cast(lower(n->rhs), w) : NULL;
    Node *r = mk(n->kind, w, n->tok, a, b);
    return n->kind == ND_BITNOT ? extend_small(r, ty) : cast(r, ty);
  }
  case ND_DIV: case ND_MOD:
    return cast(mk(n->kind, w, n->tok, cast(lower(n->lhs), w), cast(lower(n->rhs), w)), ty);
  case ND_SHL: case ND_SHR: {
    Node *pre = NULL;
    Node *a = n->kind == ND_SHL ? low_bits(n->lhs, w, ty->bit_width) : cast(lower(n->lhs), w);
    Node *c = cast(shift_count(n->rhs, &pre), w);
    if (pre)
      c = seq(pre, c);
    Node *r = mk(n->kind, w, n->tok, a, c);
    return n->kind == ND_SHL ? extend_small(r, ty) : cast(r, ty);
  }
  case ND_CAST: {
    Type *from = n->lhs->ty;
    if (is_wide_bitint(from))
      return convert_from_wide(n);
    if (is_flonum(from))
      return extend_small(cast(lower(n->lhs), w), ty);
    if (!is_int_or_ptr(from)) {
      n->lhs = lower(n->lhs);   // an array or function that decays
      return extend_small(cast(n->lhs, ty_uintptr), ty);
    }
    if (holds(ty, from))
      return cast(lower(n->lhs), ty);
    if (is_bitint(from) || int_width(from) <= 64)
      return extend_small(low_bits(n->lhs, w, ty->bit_width), ty);
    return extend_small(cast(lower(n->lhs), w), ty);
  }
  case ND_FUNCALL:
    lower_children(n);
    return is_whole_register(ty) ? n : extend_small(cast(n, w), ty);
  case ND_ATOMIC_RMW: case ND_ATOMIC_LOAD: case ND_EXCH:
    lower_children(n);
    return is_whole(ty) ? n : extend_small(cast(n, w), ty);
  default:
    lower_children(n);
    return n;
  }
}

static Node *rewrite(Node *n) {
  Type *ty = n->ty;
  if (is_bitint(ty)) {
    if (foldable(n))
      return constant(n);
    return is_wide_bitint(ty) ? lower_wide_value(n) : lower_small_value(n);
  }
  switch (n->kind) {
  case ND_CAST:
    if (is_wide_bitint(n->lhs->ty)) {
      if (ty->kind != TY_VOID)
        return convert_from_wide(n);
    }
    break;
  case ND_EQ: case ND_NE: case ND_LT: case ND_LE: {
    Type *t = n->lhs->ty;
    if (!is_bitint(t))
      break;
    if (foldable(n))
      return num(eval_int(n), ty_int, n->tok);
    if (is_wide_bitint(t))
      return compare_wide(n);
    Type *w = work_type(t);
    return compare(n->kind, cast(lower(n->lhs), w), cast(lower(n->rhs), w));
  }
  case ND_SHL: case ND_SHR:   // the count may be a _BitInt
    if (is_bitint(n->rhs->ty)) {
      Node *pre = NULL, *c = shift_count(n->rhs, &pre);
      n->lhs = lower(n->lhs);
      n->rhs = seq(pre, cast(c, ty));
      return n;
    }
    break;
  case ND_SWITCH:
    if (is_wide_bitint(nx(n)->cond->ty))
      return switch_wide(n);
    if (is_bitint(nx(n)->cond->ty)) {
      nxw(n)->cond = cast(lower(nx(n)->cond), work_type(nx(n)->cond->ty));
      end_full_expression();
      nxw(n)->then = lower(nx(n)->then);
      return n;
    }
    break;
  case ND_VAR: case ND_DEREF: case ND_MEMBER:
    return lower_lvalue(n);
  default:
    break;
  }
  lower_children(n);
  return n;
}

// The replacement of n, an expression whose value is used or a statement.
// Trees share nodes, so each node remembers its replacement.
static Node *lower(Node *n) {
  if (n->lowered)
    return n->lowered;
  Node *r = rewrite(n);
  if (!r->expect)
    r->expect = n->expect;
  n->lowered = r;
  r->lowered = r;
  return r;
}

// Marks the locals of _BitInt type whose address is used.
static void find_addresses(Node *n) {
  for (; n; n = n->next) {
    if (n->kind == ND_ADDR)
      for (Node *v = n->lhs; v; v = v->kind == ND_COMMA ? v->rhs : NULL)
        if (v->kind == ND_VAR)
          v->var->addr_taken = true;
    find_addresses(n->lhs);
    find_addresses(n->rhs);
    find_addresses(nx(n)->cond);
    find_addresses(nx(n)->then);
    find_addresses(nx(n)->els);
    find_addresses(nx(n)->init);
    find_addresses(nx(n)->inc);
    find_addresses(n->body);
    find_addresses(n->args);
    find_addresses(nx(n)->cas_addr);
    find_addresses(nx(n)->cas_old);
    find_addresses(nx(n)->cas_new);
    find_addresses(nx(n)->asm_outputs);
    find_addresses(nx(n)->asm_inputs);
  }
}

static void lower_function(Obj *f) {
  fn = f;
  ntemps = ntemps_live = 0;
  find_addresses(f->body);
  lower_children(f->body);

  // The caller leaves the unused bits of an argument unspecified.
  Node *pre = NULL, **tail = &pre;
  for (Obj *p = f->params; p; p = p->next) {
    if (!is_small(p->ty) || is_whole_register(p->ty) || p->addr_taken || p->ty->is_volatile)
      continue;
    Node *v = var(p, p->tok);
    Node *s = mk(ND_EXPR_STMT, NULL, p->tok, NULL, NULL);
    s->lhs = assign(v, extend_small(cast(v, work_type(p->ty)), p->ty));
    *tail = s;
    tail = &s->next;
  }
  *tail = f->body->body;
  f->body->body = pre;
}

void lower_bitints(Obj *prog) {
  for (Obj *o = prog; o; o = o->next)
    if (o->is_function && o->is_definition && o->body)
      lower_function(o);

  for (Type *t = bitint_types; t; t = tx(t)->next_bitint) {
    if (t->bit_width <= 64) {
      t->kind = t->size == 1 ? TY_CHAR : t->size == 2 ? TY_SHORT : t->size == 4 ? TY_INT
                : ty_intptr->kind;
    } else {
      // One member of the right size and alignment: enough for the code that
      // classifies structures for calls.
      Member *m = xcalloc(1, sizeof(Member));
      m->ty = array_of(ty_uintptr, t->size / 8);
      m->tok = NULL;
      m->align = t->align;
      t->kind = TY_STRUCT;
      t->members = m;
    }
  }
}
