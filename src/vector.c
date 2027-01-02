// vector.c - vector types: what operators and builtins mean on them, constants,
// and the pass that rewrites everything but whole values (variables,
// loads, stores, calls) into instructions, ND_INSN. See docs/SIMD.md.
#include "insn.h"
#include "parse.h"


//
// Types of operators
//

static bool x86(void) { return target.arch == ARCH_X86_64; }

extern Type *ty_int128, *ty_uint128;

// The integer type of this size.
static Type *int_of(int size, bool is_unsigned) {
  switch (size) {
  case 1: return is_unsigned ? ty_uchar : ty_schar;
  case 2: return is_unsigned ? ty_ushort : ty_short;
  case 4: return is_unsigned ? ty_uint : ty_int;
  case 16: return is_unsigned ? ty_uint128 : ty_int128;
  default:
    if (target.long_size == 8)
      return is_unsigned ? ty_ulong : ty_long;
    return is_unsigned ? ty_ullong : ty_llong;
  }
}

// The vector of integers with lanes like those of ty.
static Type *int_vector(Type *ty, bool is_unsigned) {
  return vector_of(int_of(ty->base->size, is_unsigned), ty->array_len, NULL);
}

static bool same_element(Type *a, Type *b) {
  return a->kind == b->kind && a->size == b->size && (a->is_unsigned == b->is_unsigned || is_flonum(a));
}

bool vector_convertible(Type *to, Type *from) {
  return to->size == from->size && ((is_integer(to->base) && is_integer(from->base)) || same_element(to->base, from->base));
}

// Whether the scalar e can become an element of type to without a loss.
static bool fits_element(Node *e, Type *to) {
  Type *from = e->ty;
  if (is_const_node(e) && !is_complex(from)) {
    if (is_integer(from) && is_integer(to)) {
      int64_t v = eval(e);
      return to->size == 8 || truncate_int(v, to) == v || truncate_int(v, int_of(to->size, !to->is_unsigned)) == v;
    }
    if (is_integer(to))
      return false;
    long double v = eval_fp(new_cast(e, ty_ldouble));
    return round_fp(v, to) == v || v != v;
  }
  if (is_flonum(from))
    return is_flonum(to) && from->size <= to->size;
  if (is_flonum(to))
    return from->size < to->size;
  return from->size <= to->size;
}

static Node *spread(Node *e, Type *vec, bool check) {
  if (!is_real(e->ty) || is_bitint(e->ty) || (is_flonum(e->ty) && is_integer(vec->base)))
    error_tok(e->tok, "invalid operands: '%s' and '%s'", type_str(vec), type_str(e->ty));
  if (check && !fits_element(e, vec->base))
    error_tok(e->tok, "conversion of '%s' to an element of '%s' would lose bits", type_str(e->ty), type_str(vec));
  Node *n = new_unary_node(ND_VSPLAT, new_cast(e, vec->base), e->tok);
  n->ty = vec;
  return n;
}

static Node *zero_vector(Type *ty, Token *tok) {
  Node *n = new_node(ND_VSPLAT, tok);
  n->lhs = is_flonum(ty->base) ? new_float_node(0, ty->base, tok) : new_int_node(0, ty->base, tok);
  n->ty = ty;
  return n;
}

// Gives the two operands one type, which is the result.
static Type *match_operands(Node *n, Node **l, Node **r) {
  Type *a = (*l)->ty, *b = (*r)->ty;
  if (!is_vector(a)) {
    a = unqualified(b);
    *l = spread(*l, a, true);
  } else if (!is_vector(b)) {
    a = unqualified(a);
    *r = spread(*r, a, n->kind != ND_SHL && n->kind != ND_SHR);
  } else {
    a = unqualified(a);
    b = unqualified(b);
    if (a->array_len != b->array_len || !vector_convertible(a, b))
      error_tok(n->tok, "invalid operands: '%s' and '%s'", type_str(a), type_str(b));
  }
  if ((*l)->ty != a)
    *l = new_cast(*l, a);
  if ((*r)->ty != a)
    *r = new_cast(*r, a);
  return a;
}

static Node *not_zero(Node *e) {
  if (!is_vector(e->ty))
    error_tok(e->tok, "invalid operand '%s' next to a vector", type_str(e->ty));
  Node *n = new_binary(ND_NE, e, zero_vector(unqualified(e->ty), e->tok), e->tok);
  add_type(n);
  return n;
}

void vector_operator(Node *n) {
  switch (n->kind) {
  case ND_NEG:
    n->ty = unqualified(n->lhs->ty);
    return;
  case ND_BITNOT:
    n->ty = unqualified(n->lhs->ty);
    if (!is_integer(n->ty->base))
      error_tok(n->tok, "invalid operand of ~: '%s'", type_str(n->ty));
    return;
  case ND_NOT:
    if (!opt_cxx_version)
      break;
    n->kind = ND_EQ;
    n->rhs = zero_vector(unqualified(n->lhs->ty), n->tok);
    n->ty = int_vector(n->lhs->ty, false);
    return;
  case ND_LOGAND: case ND_LOGOR:
    if (!opt_cxx_version)
      break;
    n->lhs = not_zero(n->lhs);
    n->rhs = not_zero(n->rhs);
    n->kind = n->kind == ND_LOGAND ? ND_BITAND : ND_BITOR;
    n->ty = match_operands(n, &n->lhs, &n->rhs);
    return;
  case ND_EQ: case ND_NE: case ND_LT: case ND_LE:
    n->ty = int_vector(match_operands(n, &n->lhs, &n->rhs), false);
    return;
  case ND_COND: {
    if (!opt_cxx_version)
      break;
    Type *c = nx(n)->cond->ty, *t;
    if (!is_vector(nx(n)->then->ty) && !is_vector(nx(n)->els->ty)) {
      Type *base = arith_common(nx(n)->then->ty, nx(n)->els->ty);
      if (!is_real(base) || base->size != c->base->size)
        error_tok(n->tok, "the operands of ?: do not fit the vector of conditions");
      t = vector_of(base, c->array_len, NULL);
      nxw(n)->then = spread(nx(n)->then, t, false);
      nxw(n)->els = spread(nx(n)->els, t, false);
    } else {
      t = match_operands(n, &nxw(n)->then, &nxw(n)->els);
    }
    if (t->array_len != c->array_len || t->base->size != c->base->size || !is_integer(c->base))
      error_tok(n->tok, "the operands of ?: do not fit the vector of conditions");
    n->ty = t;
    return;
  }
  case ND_MOD: case ND_BITAND: case ND_BITOR: case ND_BITXOR: case ND_SHL: case ND_SHR:
    n->ty = match_operands(n, &n->lhs, &n->rhs);
    if (!is_integer(n->ty->base))
      break;
    return;
  default:
    n->ty = match_operands(n, &n->lhs, &n->rhs);
    return;
  }
  error_tok(n->tok, "invalid operand of type '%s'",
            type_str(n->kind == ND_COND ? nx(n)->cond->ty : is_vector(n->lhs->ty) ? n->lhs->ty : n->rhs->ty));
}

//
// Constants
//

// The element of type ty at p.
static Node *constant_at(Type *ty, char *p, Token *tok) {
  if (is_flonum(ty))
    return new_float_node(fp_at(ty, p), ty, tok);
  int64_t v = 0;
  memcpy(&v, p, ty->size);
  return new_int_node(truncate_int(v, ty), ty, tok);
}

// One lane of an operator, as an expression of numbers.
static Node *lane_operator(Node *n, Node *a, Node *b, Token *tok) {
  Type *ty = n->ty->base;
  Node *r = new_node(n->kind, tok);
  r->lhs = a;
  r->rhs = b;
  add_type(r);
  if (n->kind == ND_EQ || n->kind == ND_NE || n->kind == ND_LT || n->kind == ND_LE)
    r = new_unary_node(ND_NEG, r, tok);
  return new_cast(r, ty);
}

void vector_constant(Node *n, char *out) {
  Type *ty = n->ty, *base = ty->base;
  int len = ty->array_len, size = is_vector(ty) ? base->size : 0;
  if (!is_vector(ty)) {   // a number whose bits become a vector
    scalar_constant(n, ty, out);
    return;
  }
  switch (n->kind) {
  case ND_VLANES: {
    Node *a = n->args;
    for (int i = 0; i < len; i++, a = a->next)
      scalar_constant(a, base, out + i * size);
    return;
  }
  case ND_VSPLAT:
    for (int i = 0; i < len; i++)
      scalar_constant(n->lhs, base, out + i * size);
    return;
  case ND_CAST:
    vector_constant(n->lhs, out);
    return;
  case ND_COMMA:
    vector_constant(n->rhs, out);
    return;
  default:
    break;
  }
  if (!n->lhs || !is_vector(n->lhs->ty) || !is_const_node(n))
    error_tok(n->tok, "not a constant expression");
  Type *from = n->lhs->ty;
  char *a = xcalloc(2 * from->size, 1), *b = a + from->size;
  vector_constant(n->lhs, a);
  if (n->rhs)
    vector_constant(n->rhs, b);
  for (int i = 0; i < len; i++) {
    char *to = out + i * size;
    if (n->kind == ND_VSHUF) {
      if (nx(n)->lanes[i] >= 0)
        memcpy(to, a + nx(n)->lanes[i] * size, size);
      continue;
    }
    int from_size = from->base->size;
    Node *x = constant_at(from->base, a + i * from_size, n->tok);
    if (n->kind == ND_VCONV) {
      scalar_constant(new_cast(x, base), base, to);
      continue;
    }
    Node *y = n->rhs ? constant_at(from->base, b + i * from_size, n->tok) : NULL;
    scalar_constant(lane_operator(n, x, y, n->tok), base, to);
  }
  free(a);
}

// Whether evaluating the constant n reports nothing.
static bool quiet_constant(Node *n) {
  if (!n || n->kind == ND_NUM)
    return true;
  if (n->kind == ND_VSHUFV || n->kind == ND_COND)
    return false;
  if (n->kind == ND_DIV || n->kind == ND_MOD) {
    Type *ty = is_vector(n->ty) ? n->ty->base : n->ty;
    if (is_integer(ty))
      return false;
  }
  for (Node *a = n->args; a; a = a->next)
    if (!quiet_constant(a))
      return false;
  return quiet_constant(n->lhs) && quiet_constant(n->rhs);
}

//
// Builtins
//

static Node *vector_arg(Token **rest, Token *tok) {
  Node *e = builtin_arg(rest, tok);
  if (!is_vector(e->ty))
    error_tok(e->tok, "not a vector: '%s'", type_str(e->ty));
  return e;
}

static Node *shuffle_builtin(Token **rest, Token *tok, bool clang) {
  Token *at = tok;
  tok = skip(tok->next, "(");
  Node *a = vector_arg(&tok, tok);
  tok = skip(tok, ",");
  Node *b = vector_arg(&tok, tok), *mask = NULL;
  Type *ty = unqualified(a->ty);
  Node *n = new_node(ND_VSHUF, at);
  if (clang) {
    if (b->ty->array_len != ty->array_len || !same_element(ty->base, b->ty->base))
      error_tok(b->tok, "the vectors of a shuffle have different types");
    int8_t lanes[64];
    int len = 0;
    while (equal(tok, ",")) {
      Token *t = tok->next;
      int64_t v = const_expr(&tok, t);
      if (v < -1 || v >= 2 * ty->array_len || len == 64)
        error_tok(t, "the index of an element is out of range");
      lanes[len++] = (int8_t)v;
    }
    if (!len || (len & (len - 1)))
      error_tok(at, "the number of elements of a vector is not a power of two");
    nxw(n)->lanes = xcalloc(len, 1);
    memcpy(nx(n)->lanes, lanes, len);
    n->ty = len == ty->array_len ? ty : vector_of(ty->base, len, NULL);
  } else {
    if (equal(tok, ","))
      mask = vector_arg(&tok, tok->next);
    else
      mask = b, b = a;
    int len = ty->array_len;
    if (!is_compatible(unqualified(b->ty), ty))
      error_tok(b->tok, "the vectors of a shuffle have different types");
    if (!is_integer(mask->ty->base) || mask->ty->array_len != len || mask->ty->base->size != ty->base->size)
      error_tok(mask->tok, "the mask of a shuffle does not fit the vector");
    n->ty = ty;
    if (is_const_node(mask) && quiet_constant(mask) && len <= 64) {
      char *bytes = xcalloc(mask->ty->size, 1);
      vector_constant(mask, bytes);
      nxw(n)->lanes = xcalloc(len, 1);
      for (int i = 0; i < len; i++)
        nx(n)->lanes[i] = bytes[i * ty->base->size] & (a == b ? len - 1 : 2 * len - 1);
      free(bytes);
    } else {
      n->kind = ND_VSHUFV;
      nxw(n)->cond = mask;
    }
  }
  n->lhs = a;
  n->rhs = a == b && n->kind == ND_VSHUFV ? NULL : b;
  *rest = skip(tok, ")");
  return n;
}

static Node *convert_builtin(Token **rest, Token *tok) {
  Token *at = tok;
  Node *a = vector_arg(&tok, skip(tok->next, "("));
  Type *ty = unqualified(builtin_type_arg(&tok, skip(tok, ",")));
  if (!is_vector(ty) || ty->array_len != a->ty->array_len)
    error_tok(at, "'%s' has not as many elements as '%s'", type_str(ty), type_str(a->ty));
  *rest = skip(tok, ")");
  Node *n = new_node(ND_VCONV, at);
  n->lhs = a;
  n->ty = ty;
  return n;
}

static Node *insn_builtin(Token **rest, Token *tok, InsnKind kind) {
  Token *at = tok;
  tok = skip(tok->next, "(");
  Type *ret = NULL;
  if (kind != INSN_STORE) {
    ret = unqualified(builtin_type_arg(&tok, tok));
    tok = skip(tok, ",");
  }
  if (tok->kind != TK_STR)
    error_tok(tok, "the text of an instruction must be a string");
  Token *str = concat_strings(&tok, tok);
  char *text = xstrndup(str->str, str->ty->array_len - 1);
  Node *args = NULL, **end = &args;
  bool mem = kind != INSN_PURE;
  while (equal(tok, ",")) {
    Node *e = builtin_arg(&tok, tok->next);
    if (mem) {
      e = new_unary_node(ND_ADDR, e, e->tok);
      add_type(e);
      mem = false;
    } else if (is_integer(e->ty)) {
      Node *v;
      if (opt_cxx_version && !is_const_node(e) && const_value(e, &v) && v->kind == ND_NUM)
        e = v;                         // a constant variable, say
      e = new_cast(e, int_promote(e->ty));
    } else if (e->ty->kind == TY_STRUCT || is_vector(e->ty) || is_flonum(e->ty)) {
      e = dup_node(e);
    } else {
      e = new_cast(e, decay_type(e->ty));
    }
    e->next = NULL;
    *end = e;
    end = &e->next;
  }
  if (mem)
    error_tok(at, "the instruction needs an object in memory");
  *rest = skip(tok, ")");
  Type *ty = ret && is_integer(ret) ? int_promote(ret) : ret;
  Node *n = new_node(ND_INSN, at);
  nxw(n)->insn = new_insn(kind, text, ty, &args, at);
  n->args = args;
  n->ty = ret ? ty : ty_void;
  if (ret && ret->kind == TY_STRUCT)
    n->ret_buffer = new_lvar("", ret, at);
  return ret == ty ? n : new_cast(n, ret);
}

Node *vector_builtin(Token **rest, Token *tok, char *nm) {
  static char *names[] = {"__builtin_andoc_insn", "__builtin_andoc_load_insn", "__builtin_andoc_store_insn",
                          "__builtin_shufflevector", "__builtin_shuffle", "__builtin_convertvector"};
  int k = 0;
  while (k < 6 && strcmp(nm, names[k]))
    k++;
  if (k == 6)
    return NULL;
  if (k < 3)
    return insn_builtin(rest, tok, (InsnKind[]){INSN_PURE, INSN_LOAD, INSN_STORE}[k]);
  return k == 5 ? convert_builtin(rest, tok) : shuffle_builtin(rest, tok, k == 3);
}

//
// Lowering: construction of trees. All functions from here on take and return
// lowered expressions, unless they say otherwise. An operand that is needed
// twice goes to a temporary first; the assignments collect in `pre`.
//

static Obj *fn;                // the function being rewritten
static Node *pre;
static char temp_name[] = "";  // Obj.name of the temporaries

static Node *lower(Node *n);

static Node *mk(NodeKind kind, Type *ty, Token *tok, Node *lhs, Node *rhs) {
  Node *n = xcalloc(1, sizeof(Node));
  n->kind = kind;
  n->ty = ty;
  n->tok = tok;
  n->lhs = lhs;
  n->rhs = rhs;
  n->vec = n;
  return n;
}

static Node *num(int64_t v, Type *ty, Token *tok) {
  Node *n = mk(ND_NUM, ty, tok, NULL, NULL);
  n->val = v;
  return n;
}

static Node *var(Obj *o, Token *tok) {
  Node *n = mk(ND_VAR, o->ty, tok, NULL, NULL);
  n->var = o;
  return n;
}

static Node *cast(Node *e, Type *ty) {
  if (e->ty == ty)
    return e;
  if (is_vector(ty) && e->kind == ND_CAST && is_vector(e->ty) && is_vector(e->lhs->ty) && e->ty->size == e->lhs->ty->size)
    return cast(e->lhs, ty);
  return mk(ND_CAST, ty, e->tok, e, NULL);
}

static Node *assign(Node *lhs, Node *rhs) { return mk(ND_ASSIGN, lhs->ty, lhs->tok, lhs, rhs); }

static Node *seq(Node *a, Node *b) {
  return !a ? b : !b ? a : mk(ND_COMMA, b->ty, b->tok, a, b);
}

// Whether e may be evaluated any number of times, also later.
static bool is_held(Node *e) {
  if (e->kind == ND_CAST && is_vector(e->ty))
    return is_held(e->lhs);
  return e->kind == ND_NUM || (e->kind == ND_VAR && e->var->name == temp_name) ||
         (e->kind == ND_INSN && !e->args && nx(e)->insn->kind == INSN_PURE);
}

// e as an object in memory.
static Node *in_temp(Node *e) {
  Obj *t = new_local_in(fn, unqualified(e->ty), e->tok);
  t->name = temp_name;
  pre = seq(pre, assign(var(t, e->tok), e));
  return var(t, e->tok);
}

static Node *hold(Node *e) {
  return is_held(e) ? e : in_temp(e);
}

// A number for the text of an instruction. Other constants go to registers.
static Node *imm(int64_t v, Token *tok) {
  Node *n = num(v, ty_int, tok);
  n->exact = true;
  return n;
}

// The instruction `text` with the operands a, b, c (NULL: no more).
static Node *insn(Type *ty, char *text, Node *a, Node *b, Node *c, Token *tok) {
  Node *arg[] = {a, b, c}, *args = NULL, **end = &args;
  for (int i = 0; i < 3 && arg[i]; i++) {
    Node *n = xcalloc(1, sizeof(Node));   // the operand may be in another list too
    if (is_integer(arg[i]->ty) && !arg[i]->exact && is_const_node(arg[i]))   // looks like none
      copy_node(n, mk(ND_COMMA, arg[i]->ty, tok, mk(ND_NULL_EXPR, ty_void, tok, NULL, NULL), arg[i]));
    else
      copy_node(n, arg[i]);
    n->vec = n;
    n->next = NULL;
    *end = n;
    end = &n->next;
  }
  Node *n = mk(ND_INSN, ty, tok, NULL, NULL);
  nxw(n)->insn = new_insn(INSN_PURE, text, ty, &args, tok);
  n->args = args;
  return n;
}

static Node *insn1(Type *ty, char *text, Node *a) { return insn(ty, text, a, NULL, NULL, a->tok); }
static Node *insn2(Type *ty, char *text, Node *a, Node *b) { return insn(ty, text, a, b, NULL, a->tok); }

// a in a register that is larger or smaller; more bytes have any value.
static Node *resize(Node *a, Type *ty) {
  return a->ty->size == ty->size ? cast(a, ty) : insn1(ty, "", a);
}

// The text of an arm64 instruction, with .T for the arrangement of ty in place of every $.
static char *arm_text(char *fmt, Type *ty) {
  ByteBuf b = {0};
  bool one = ty->array_len == 1;
  for (char *p = fmt; *p; p++) {
    if (*p == '$') {
      char s[8];
      int n = one ? 0 : snprintf(s, sizeof(s), ".%d%c", ty->array_len, " bh s   d"[ty->base->size]);
      buf_write(&b, s, n);
    } else {
      buf_write(&b, p, 1);
      if (*p == '%' && one && isdigit((unsigned char)p[1]))
        buf_write(&b, "d", 1);        // %0 becomes %d0
    }
  }
  buf_write(&b, "", 1);
  return (char *)b.data;
}

// Vectors of 32 bytes. AVX has instructions for them with lanes of floats, AVX2
// also with integers; most have the text of the one for 16 bytes, which new_insn
// changes. What there is no instruction for is done with the halves.
static bool avx2(void) { return opt_isa & ISA_AVX2; }
static bool by_halves(Type *ty) { return ty->size == 32 && is_integer(ty->base) && !avx2(); }
static Type *half_type(Type *ty) { return vector_of(ty->base, ty->array_len / 2, NULL); }

static Node *half(Node *a, int i) {
  Type *ty = half_type(a->ty);
  return i == 0 ? insn1(ty, "", a) : insn1(ty, avx2() ? "vextracti128 $1, %1, %0" : "vextractf128 $1, %1, %0", a);
}

static Node *join(Type *ty, Node *lo, Node *hi) {
  return insn2(ty, avx2() ? "{m} vinserti128 $1, %2, %t1, %0" : "{m} vinsertf128 $1, %2, %t1, %0", lo, hi);
}

static char lane_letter(int size) { return " bh s   d"[size]; }

// The vector with these bytes.
static Node *constant(Type *ty, char *bytes, Token *tok) {
  int n = ty->size;
  bool same = true;
  for (int i = 1; i < n; i++)
    same &= bytes[i] == bytes[0];
  if (x86()) {
    if (same && !bytes[0])
      return insn(ty, n == 32 ? "vpxor %x0, %x0, %x0" : "pxor %0, %0", NULL, NULL, NULL, tok);
    if (same && bytes[0] == -1 && (n < 32 || avx2()))
      return insn(ty, "pcmpeqd %0, %0", NULL, NULL, NULL, tok);
  } else {
    char *q = n == 16 ? "16b" : "8b";
    if (same)
      return insn(ty, bytes[0] ? format("movi %%0.%s, #%d", q, (uint8_t)bytes[0]) : "movi %0.2d, #0",
                  NULL, NULL, NULL, tok);
    bool same2 = true, same4 = true;
    for (int i = 0; i < n; i++) {
      same2 &= bytes[i] == bytes[i % 2];
      same4 &= bytes[i] == bytes[i % 4];
    }
    int w = same2 ? 2 : 4, at = -1, count = 0;
    for (int i = 0; i < w; i++)
      if (bytes[i])
        at = i, count++;
    if ((same2 || same4) && count == 1)
      return insn(ty, format("movi %%0.%d%c, #%d, lsl #%d", n / w, lane_letter(w), (uint8_t)bytes[at], 8 * at),
                  NULL, NULL, NULL, tok);
  }
  char *data = xcalloc(n, 1);
  memcpy(data, bytes, n);
  return cast(var(new_const_object(ty, data, fn, tok), tok), ty);
}

// Lanes of `size` bytes with the value v.
static Node *constant_splat(Type *ty, int size, uint64_t v, Token *tok) {
  char bytes[32];
  for (int i = 0; i < 32; i++)
    bytes[i] = (char)(v >> (8 * (i % size)));
  return constant(ty, bytes, tok);
}

static bool is_zero(Node *n) {
  while (n->kind == ND_CAST && is_vector(n->ty))
    n = n->lhs;
  return n->kind == ND_INSN && !n->args &&
         (!strcmp(nx(n)->insn->s.text, "pxor %0, %0") || !strcmp(nx(n)->insn->s.text, "movi %0.2d, #0") ||
          !strcmp(nx(n)->insn->s.text, "vpxor %x0, %x0, %x0"));
}

// Whether a and b, lowered or not, are the same value, which can be computed twice.
static bool same_value(Node *a, Node *b) {
  if (a->kind != b->kind || a->ty->kind != b->ty->kind || a->ty->size != b->ty->size)
    return false;
  switch (a->kind) {
  case ND_VAR: return a->var == b->var && !a->ty->is_volatile;
  case ND_NUM: return is_flonum(a->ty) ? !memcmp(&nxw(a)->fval, &nxw(b)->fval, 10) : a->val == b->val && !nx(a)->wide;
  case ND_CAST: return a->ty->is_unsigned == b->ty->is_unsigned && same_value(a->lhs, b->lhs);
  default: return false;
  }
}

static Node *vand(Node *a, Node *b);

// a OP b on all bits.
static Node *bitwise(NodeKind kind, Node *a, Node *b) {
  Type *ty = a->ty;
  char *t;
  if (by_halves(ty))
    t = kind == ND_BITAND ? "{m} andps %2, %0" : kind == ND_BITOR ? "{m} orps %2, %0" : "{m} xorps %2, %0";
  else if (x86())
    t = kind == ND_BITAND ? "{m} pand %2, %0" : kind == ND_BITOR ? "{m} por %2, %0" : "{m} pxor %2, %0";
  else
    t = format("%s %%0.%s, %%1.%s, %%2.%s", kind == ND_BITAND ? "and" : kind == ND_BITOR ? "orr" : "eor",
               ty->size == 16 ? "16b" : "8b", ty->size == 16 ? "16b" : "8b", ty->size == 16 ? "16b" : "8b");
  return insn2(ty, t, a, cast(b, ty));
}

static Node *vand(Node *a, Node *b) { return bitwise(ND_BITAND, a, b); }
static Node *vor(Node *a, Node *b) { return bitwise(ND_BITOR, a, b); }
static Node *vxor(Node *a, Node *b) { return bitwise(ND_BITXOR, a, b); }

static Node *vnot(Node *a) {
  if (x86())
    return vxor(a, constant_splat(a->ty, 1, 0xff, a->tok));
  return insn1(a->ty, a->ty->size == 16 ? "mvn %0.16b, %1.16b" : "mvn %0.8b, %1.8b", a);
}

// x86: ~a & b.
static Node *andnot(Node *a, Node *b) {
  return insn2(a->ty, by_halves(a->ty) ? "{m} andnps %2, %0" : "{m} pandn %2, %0", a, b);
}

// The bits of a where mask has ones, else those of b.
static Node *select_bits(Node *mask, Node *a, Node *b) {
  if (!x86())
    return insn(a->ty, a->ty->size == 16 ? "bsl %0.16b, %2.16b, %3.16b" : "bsl %0.8b, %2.8b, %3.8b",
                cast(mask, a->ty), a, cast(b, a->ty), a->tok);
  mask = hold(cast(mask, a->ty));
  return vor(vand(a, mask), andnot(mask, cast(b, a->ty)));
}

// x86: a shift of whole lanes by a constant: shift(a, "psrlw", 8).
static Node *shift(Node *a, char *op, int n) {
  return insn2(a->ty, format("%s %%2, %%0", op), a, imm(n, a->tok));
}

static Type *wide(Type *base) { return vector_of(base, 16 / base->size, NULL); }

//
// Elements
//

// Memory of type ty at index idx in the object lv.
static Node *in_memory(Node *lv, Type *ty, Node *idx) {
  for (Node *v = lv; v; v = v->kind == ND_COMMA ? v->rhs : v->kind == ND_MEMBER ? v->lhs : NULL)
    if (v->kind == ND_VAR)
      v->var->addr_taken = true;
  Type *p = pointer_to(ty);
  Node *a = cast(mk(ND_ADDR, pointer_to(lv->ty), lv->tok, lv, NULL), p);
  if (idx->kind != ND_NUM || idx->val)
    a = mk(ND_ADD, p, lv->tok, a,
           idx->kind == ND_NUM ? num(idx->val * ty->size, ty_intptr, lv->tok)
                               : mk(ND_MUL, ty_intptr, lv->tok, cast(idx, ty_intptr), num(ty->size, ty_intptr, lv->tok)));
  return mk(ND_DEREF, ty, lv->tok, a, NULL);
}

// Element i of the value a.
static Node *element(Node *a, int i) {
  Type *base = a->ty->base;
  int size = base->size, n = a->ty->array_len;
  if (a->ty->size == 32 && size < 16)
    return element(half(a, i >= n / 2), i % (n / 2));
  if (size == 16)          // long double, __int128
    return in_memory(in_temp(a), base, num(i, ty_int, a->tok));
  if (is_flonum(base)) {
    if (i == 0)
      return insn1(base, "", a);
    if (!x86())
      return insn1(base, format("dup %%%c0, %%1.%c[%d]", lane_letter(size), lane_letter(size), i), a);
    return size == 8 ? insn1(base, "unpckhpd %0, %0", a)
                     : insn2(base, "{m} pshufd %2, %1, %0", a, imm(i, a->tok));
  }
  if (!x86()) {
    if (i == 0 && size >= 4)
      return insn1(base, size == 8 ? "fmov %x0, %d1" : "fmov %w0, %s1", a);
    char *op = size < 4 && !base->is_unsigned ? "smov" : "umov";
    return insn1(base, format("%s %%%c0, %%1.%c[%d]", op, size == 8 ? 'x' : 'w', lane_letter(size), i), a);
  }
  switch (size) {
  case 8:
    return insn1(base, "movq %1, %q0", i ? insn2(a->ty, "{m} pshufd %2, %1, %0", a, imm(0xee, a->tok)) : a);
  case 4:
    return insn1(base, "movd %1, %k0", i ? insn2(a->ty, "{m} pshufd %2, %1, %0", a, imm(i, a->tok)) : a);
  case 2:
    return cast(insn2(ty_uint, "pextrw %2, %1, %k0", a, imm(i, a->tok)), base);
  default: {
    Node *w = insn2(ty_uint, "pextrw %2, %1, %k0", a, imm(i / 2, a->tok));
    if (i % 2)
      w = mk(ND_SHR, ty_uint, a->tok, w, num(8, ty_int, a->tok));
    return cast(w, base);
  }
  }
}

// The number e in element 0 of a vector of 16 bytes; the others have any value, or are 0.
static Node *in_lane0(Node *e, bool zero) {
  Type *base = unqualified(e->ty), *ty = wide(base);
  if (base->size == 16)
    return in_memory(in_temp(e), ty, num(0, ty_int, e->tok));
  if (base->kind == TY_FLOAT) {
    if (!zero)
      return insn1(ty, "", e);
    while (e->kind == ND_CAST && e->lhs->ty->kind == TY_FLOAT)
      e = e->lhs;
    if (e->kind == ND_DEREF && !e->ty->is_volatile) {   // a load leaves zeros in the rest
      Node *n = mk(ND_INSN, ty, e->tok, NULL, NULL);
      n->args = xcalloc(1, sizeof(Node));
      copy_node(n->args, e->lhs);
      n->args->next = NULL;
      nxw(n)->insn = new_insn(INSN_LOAD, x86() ? "movss %1, %0" : "ldr %s0, %1", ty, &n->args, e->tok);
      return n;
    }
    Node *z = constant_splat(ty, 1, 0, e->tok);
    return insn2(ty, x86() ? "movss %2, %0" : "ins %0.s[0], %2.s[0]", z, e);
  }
  if (base->kind == TY_DOUBLE)
    return insn1(ty, !zero ? "" : x86() ? "{m8} movq %1, %0" : "fmov %d0, %d1", e);
  if (base->size < 4)
    e = cast(e, zero ? int_of(base->size, true) : base);
  if (base->size < 4)
    e = cast(e, ty_int);
  if (x86())
    return insn1(ty, base->size == 8 ? "{m8} movq %q1, %0" : "{m4} movd %k1, %0", e);
  return insn1(ty, base->size == 8 ? "fmov %d0, %x1" : "fmov %s0, %w1", e);
}

static Node *shuffle(Type *ty, Node *a, Node *b, int8_t *lanes);
static Node *splat(Type *ty, Node *e);

// a with e as element i.
static Node *insert(Node *a, int i, Node *e) {
  Type *ty = a->ty, *base = ty->base;
  Token *tok = a->tok;
  if (ty->array_len == 1)
    return resize(in_lane0(e, false), ty);
  if (ty->size == 32) {
    int n = ty->array_len / 2;
    a = hold(a);
    Node *h = n == 1 ? in_lane0(e, false) : insert(half(a, i >= n), i % n, e);
    if (i >= n)
      return join(ty, a, h);
    return insn2(ty, avx2() ? "{m} vinserti128 $0, %2, %1, %0" : "{m} vinsertf128 $0, %2, %1, %0", a, h);
  }
  if (!x86()) {
    char c = lane_letter(base->size);
    if (is_flonum(base))
      return insn2(ty, format("ins %%0.%c[%d], %%2.%c[0]", c, i, c), a, e);
    return insn2(ty, format("ins %%0.%c[%d], %%%c2", c, i, base->size == 8 ? 'x' : 'w'), a, base->size < 4 ? cast(e, ty_int) : e);
  }
  if (base->size == 1) {
    a = hold(a);
    Node *w = insn2(ty_uint, "pextrw %2, %1, %k0", a, imm(i / 2, tok));
    e = cast(cast(e, ty_uchar), ty_uint);
    if (i % 2)
      w = mk(ND_BITOR, ty_uint, tok, mk(ND_BITAND, ty_uint, tok, w, num(0xff, ty_uint, tok)),
             mk(ND_SHL, ty_uint, tok, e, num(8, ty_int, tok)));
    else
      w = mk(ND_BITOR, ty_uint, tok, mk(ND_BITAND, ty_uint, tok, w, num(0xff00, ty_uint, tok)), e);
    return insn(ty, "pinsrw %3, %k2, %0", a, w, imm(i / 2, tok), tok);
  }
  if (base->size == 2)
    return insn(ty, "pinsrw %3, %k2, %0", a, cast(e, ty_int), imm(i, tok), tok);
  if (is_integer(base) && (opt_isa & ISA_SSE41))
    return insn(ty, base->size == 8 ? "pinsrq %3, %q2, %0" : "pinsrd %3, %k2, %0", a, e, imm(i, tok), tok);
  int8_t lanes[16];
  int n = ty->array_len;
  for (int k = 0; k < n; k++)
    lanes[k] = (int8_t)(k == i ? n : k);
  return shuffle(ty, a, resize(in_lane0(e, false), ty), lanes);
}

// The vector of the elements e[], not lowered.
static Node *build(Type *ty, Node **e, Token *tok) {
  Type *base = ty->base, *ty16 = wide(base);
  int n = ty->array_len, nvar = 0, last = 0;
  bool same = true;
  char bytes[32] = {0};
  if (base->size == 16 && n == 2) {
    Node *lo = in_lane0(cast(lower(e[0]), base), false), *hi = in_lane0(cast(lower(e[1]), base), false);
    return join(ty, lo, hi);
  }
  if (base->size == 16)
    return in_lane0(cast(lower(e[0]), base), false);
  for (int i = 0; i < n; i++) {
    if (is_const_node(e[i]) && quiet_constant(e[i]))
      scalar_constant(e[i], base, bytes + i * base->size);
    else
      nvar++, last = i;
    same &= same_value(e[i], e[0]);
  }
  if (!nvar)
    return constant(ty, bytes, tok);
  if (n == 1)
    return resize(in_lane0(lower(e[0]), false), ty);
  if (same)
    return splat(ty, lower(e[0]));
  bool zeros = nvar == 1 && last == 0;
  for (int i = 0; i < 32; i++)
    zeros &= !bytes[i];
  if (zeros && ty->size == 32)     // clears the upper half
    return insn1(ty, "vmovaps %1, %x0", in_lane0(lower(e[0]), true));
  if (zeros)
    return resize(in_lane0(lower(e[0]), true), ty);
  if (nvar <= n / 4 || (nvar == 1 && base->size == 4)) {
    Node *r = constant(ty, bytes, tok);
    for (int i = 0; i < n; i++)
      if (!is_const_node(e[i]) || !quiet_constant(e[i]))
        r = insert(r, i, lower(e[i]));
    return r;
  }
  if (ty->size == 32) {
    Node *lo = build(half_type(ty), e, tok);
    return join(ty, lo, build(half_type(ty), e + n / 2, tok));
  }
  Node *v[16];
  for (int i = 0; i < n; i++)
    v[i] = lower(e[i]);
  if (!x86()) {
    Node *r = resize(in_lane0(v[0], false), ty);
    for (int i = 1; i < n; i++)
      r = insert(r, i, v[i]);
    return r;
  }
  if (base->size == 1) {   // pairs
    for (int i = 0; i < n; i += 2)
      v[i / 2] = mk(ND_BITOR, ty_uint, tok, cast(cast(v[i], ty_uchar), ty_uint),
                    mk(ND_SHL, ty_uint, tok, cast(cast(v[i + 1], ty_uchar), ty_uint), num(8, ty_int, tok)));
    ty16 = wide(ty_ushort);
    n /= 2;
  }
  if (base->size <= 2) {
    Node *r = insn1(ty16, "movd %k1, %0", base->size == 1 ? v[0] : cast(v[0], ty_int));
    for (int i = 1; i < n; i++)
      r = insn(ty16, "pinsrw %3, %k2, %0", r, base->size == 1 ? v[i] : cast(v[i], ty_int), imm(i, tok), tok);
    return resize(r, ty);
  }
  for (int i = 0; i < n; i++)
    v[i] = in_lane0(v[i], false);
  bool fp = is_flonum(base);
  if (base->size == 8)
    return insn2(ty, fp ? "unpcklpd %2, %0" : "punpcklqdq %2, %0", v[0], v[1]);
  char *pair = fp ? "unpcklps %2, %0" : "punpckldq %2, %0";
  Node *lo = insn2(ty16, pair, v[0], v[1]);
  if (n == 2)
    return resize(lo, ty);
  return insn2(ty, fp ? "movlhps %2, %0" : "punpcklqdq %2, %0", lo, insn2(ty16, pair, v[2], v[3]));
}

static Node *splat(Type *ty, Node *e) {
  Type *base = ty->base;
  if (ty->array_len == 1)
    return resize(in_lane0(e, false), ty);
  if (!x86()) {
    if (is_flonum(base))
      return insn1(ty, arm_text(base->size == 8 ? "dup %0$, %1.d[0]" : "dup %0$, %1.s[0]", ty), e);
    return insn1(ty, arm_text(base->size == 8 ? "dup %0$, %x1" : "dup %0$, %w1", ty), base->size < 4 ? cast(e, ty_int) : e);
  }
  if (ty->size == 32 && (base->size == 16 || !avx2())) {
    Node *lo = hold(base->size == 16 ? in_lane0(e, false) : splat(half_type(ty), e));
    return join(ty, lo, lo);
  }
  if (avx2() && base->kind == TY_FLOAT)
    return insn1(ty, "{m4} vbroadcastss %1, %0", e);
  if (ty->size == 32 && is_flonum(base))
    return insn1(ty, "{m8} vbroadcastsd %1, %0", e);
  Node *v = in_lane0(e, false);
  Token *tok = e->tok;
  if (avx2() && !is_flonum(base))
    return insn1(ty, format("vpbroadcast%c %%1, %%0", " bw d   q"[base->size]), v);
  if (base->size == 1)
    v = insn1(v->ty, "punpcklbw %0, %0", v);
  if (base->size <= 2)
    v = insn2(v->ty, "pshuflw %2, %1, %0", v, imm(0, tok));
  if (base->size == 8)
    return insn1(ty, is_flonum(base) ? "unpcklpd %0, %0" : "punpcklqdq %0, %0", v);
  if (is_flonum(base))
    v = insn2(v->ty, "shufps %2, %0, %0", v, imm(0, tok));
  else if (base->size == 4 || ty->size == 16)
    v = insn2(v->ty, "pshufd %2, %1, %0", v, imm(0, tok));
  return resize(v, ty);
}

//
// Shuffles
//

// Whether the n lanes are those of pat where they matter.
static bool like(int *d, int n, int *pat) {
  for (int i = 0; i < n; i++)
    if (d[i] >= 0 && d[i] != pat[i])
      return false;
  return true;
}

// The lanes of g bytes that the bytes s[0..n) are, if they are whole ones.
static bool as_lanes(int8_t *s, int n, int g, int *d) {
  for (int i = 0; i < n / g; i++) {
    d[i] = -1;
    for (int k = 0; k < g; k++) {
      int v = s[i * g + k];
      if (v < 0)
        continue;
      if (v % g != k || (d[i] >= 0 && d[i] != v / g))
        return false;
      d[i] = v / g;
    }
  }
  return true;
}

static int pick(int *d) {   // the immediate of pshufd and its like
  int v = 0;
  for (int i = 0; i < 4; i++)
    v |= (d[i] < 0 ? i : d[i] & 3) << (2 * i);
  return v;
}

// Four lanes of 32 bits. a and b are held.
static Node *shuffle_dwords(Node *a, Node *b, int *d, bool fp) {
  Token *tok = a->tok;
  Type *ty = a->ty;
  int na = 0, nb = 0;
  for (int i = 0; i < 4; i++) {
    na += d[i] >= 0 && d[i] < 4;
    nb += d[i] >= 4;
  }
  if (!nb) {
    if (ty->size == 32 && fp && like(d, 4, (int[]){0, 1, 0, 1}))
      return insn2(ty, "{m} unpcklpd %2, %0", a, a);
    if (fp && like(d, 4, (int[]){0, 1, 0, 1}))
      return insn2(ty, "movlhps %2, %0", a, a);
    if (!fp && like(d, 4, (int[]){0, 1, 0, 1}))
      return insn2(ty, "punpcklqdq %2, %0", a, a);
    return fp ? insn2(ty, "shufps %2, %0, %0", a, imm(pick(d), tok))
              : insn2(ty, "{m} pshufd %2, %1, %0", a, imm(pick(d), tok));
  }
  if (ty->size == 32) {
    if (fp && like(d, 4, (int[]){0, 1, 4, 5}))
      return insn2(ty, "{m} unpcklpd %2, %0", a, b);
    if (fp && like(d, 4, (int[]){4, 5, 0, 1}))
      return insn2(ty, "{m} unpcklpd %2, %0", b, a);
    bool in_place = true;
    for (int i = 0; i < 4; i++)
      in_place &= d[i] < 0 || d[i] % 4 == i;
    if (in_place) {
      int m = 0;
      for (int i = 0; i < 4; i++)
        m |= (d[i] >= 4) * (0x11 << i);
      return insn(ty, fp ? "{m} vblendps %3, %2, %1, %0" : "{m} vpblendd %3, %2, %1, %0", a, b, imm(m, tok), tok);
    }
  }
  static struct { int d[4]; char *i, *f; } two[] = {
      {{0, 4, 1, 5}, "{m} punpckldq %2, %0", "{m} unpcklps %2, %0"},
      {{2, 6, 3, 7}, "{m} punpckhdq %2, %0", "{m} unpckhps %2, %0"},
      {{0, 1, 4, 5}, "{m} punpcklqdq %2, %0", "movlhps %2, %0"},
      {{2, 3, 6, 7}, "{m} punpckhqdq %2, %0", "{m} unpckhpd %2, %0"},
      {{4, 1, 2, 3}, "movss %2, %0", "movss %2, %0"},
      {{4, 5, 2, 3}, "movsd %2, %0", "movsd %2, %0"},
  };
  int e[4];
  for (int i = 0; i < 4; i++)
    e[i] = d[i] < 0 ? -1 : d[i] ^ 4;
  for (int k = 0; k < 6; k++) {
    char *text = fp ? two[k].f : two[k].i;
    if (like(d, 4, two[k].d))
      return insn2(ty, text, a, b);
    if (like(e, 4, two[k].d))
      return insn2(ty, text, b, a);
  }
  // shufps takes its first two lanes from one operand and the others from the other.
  char *shufps = "{m} shufps %3, %2, %0";
  for (int swap = 0; swap < 2; swap++) {
    int *v = swap ? e : d;
    if (v[0] < 4 && v[1] < 4 && (v[2] < 0 || v[2] >= 4) && (v[3] < 0 || v[3] >= 4))
      return insn(ty, shufps, swap ? b : a, swap ? a : b, imm(pick(v), tok), tok);
  }
  if (na <= 2 && nb <= 2) {   // all that is needed into one, then in order
    int from[4] = {-1, -1, -1, -1}, to[4], ia = 0, ib = 2;
    for (int i = 0; i < 4; i++) {
      to[i] = -1;
      if (d[i] < 0)
        continue;
      int at = d[i] < 4 ? ia++ : ib++;
      from[at] = d[i];
      to[i] = at;
    }
    return shuffle_dwords(insn(ty, shufps, a, b, imm(pick(from), tok), tok), b, to, fp);
  }
  if (nb > na) {
    Node *t = a;
    a = b;
    b = t;
    d = e;
  }
  int at = d[0] >= 4 ? 0 : d[1] >= 4 ? 1 : d[2] >= 4 ? 2 : 3;   // the one that is from b
  int half = at & 2, mate = d[at ^ 1], other = 2 - half;
  int m[4] = {d[at], d[at], mate, mate};
  Node *t = insn(ty, shufps, b, a, imm(pick(m), tok), tok);     // {b, b, mate, mate}
  int here0 = at & 1 ? 2 : 0, here1 = at & 1 ? 0 : 2;
  if (half) {
    int v[4] = {d[other], d[other + 1], here0, here1};
    return insn(ty, shufps, a, t, imm(pick(v), tok), tok);
  }
  int v[4] = {here0, here1, d[other], d[other + 1]};
  return insn(ty, shufps, t, a, imm(pick(v), tok), tok);
}

// 16 bytes from a and b, by the indices s. a and b are held and of one type. If they
// have 32 bytes, both halves are shuffled in the same way.
static Node *shuffle_x86(Node *a, Node *b, int8_t *s) {
  Type *ty = a->ty;
  Token *tok = a->tok;
  bool fp = is_flonum(ty->base), one = true;
  int d[16];
  for (int i = 0; i < 16; i++)
    one &= s[i] < 16;
  if (as_lanes(s, 16, 8, d)) {
    if (like(d, 2, (int[]){0, 1}))
      return a;
    if (like(d, 2, (int[]){2, 3}))
      return b;
    if (ty->base->kind == TY_DOUBLE) {
      if (like(d, 2, (int[]){0, 0}))
        return insn1(ty, "unpcklpd %0, %0", a);
      if (like(d, 2, (int[]){0, 2}))
        return insn2(ty, "{m} unpcklpd %2, %0", a, b);
      if (like(d, 2, (int[]){2, 0}))
        return insn2(ty, "{m} unpcklpd %2, %0", b, a);
      if (ty->size == 32 && (like(d, 2, (int[]){2, 1}) || like(d, 2, (int[]){0, 3})))
        return insn(ty, "{m} vblendpd %3, %2, %1, %0", a, b, imm(d[0] == 2 ? 5 : 10, tok), tok);
      if (like(d, 2, (int[]){2, 1}))
        return insn2(ty, "movsd %2, %0", a, b);
      if (like(d, 2, (int[]){0, 3}))
        return insn2(ty, "movsd %2, %0", b, a);
      int v = (d[0] < 0 ? 0 : d[0] & 1) | (d[1] < 0 ? 1 : d[1] & 1) << 1;
      if (ty->size == 32)
        v *= 5;
      return insn(ty, "{m} shufpd %3, %2, %0", d[0] >= 2 ? b : a, d[1] >= 2 ? b : a, imm(v, tok), tok);
    }
  }
  if (as_lanes(s, 16, 4, d))
    return shuffle_dwords(a, b, d, fp);
  for (int g = 1; g <= 2; g++) {
    if (!as_lanes(s, 16, g, d))
      continue;
    int n = 16 / g;
    for (int hi = 0; hi < 2; hi++) {
      char *text = g == 1 ? (hi ? "{m} punpckhbw %2, %0" : "{m} punpcklbw %2, %0")
                          : (hi ? "{m} punpckhwd %2, %0" : "{m} punpcklwd %2, %0");
      int ab[16], ba[16], aa[16];
      for (int i = 0; i < n; i++) {
        int k = i / 2 + hi * n / 2;
        ab[i] = k + (i % 2 ? n : 0);
        ba[i] = k + (i % 2 ? 0 : n);
        aa[i] = k;
      }
      if (like(d, n, aa))
        return insn2(ty, text, a, a);
      if (like(d, n, ab))
        return insn2(ty, text, a, b);
      if (like(d, n, ba))
        return insn2(ty, text, b, a);
    }
    int even[16];
    for (int i = 0; i < n; i++)
      even[i] = 2 * i;
    for (int odd = 0; odd < 2; odd++) {   // every second lane: narrowing
      if (like(d, n, even)) {
        Node *v[2] = {a, b};
        for (int k = 0; k < 2; k++) {
          if (g == 1)
            v[k] = odd ? shift(v[k], "psrlw", 8) : vand(v[k], constant_splat(ty, 2, 0xff, tok));
          else
            v[k] = shift(odd ? v[k] : shift(v[k], "pslld", 16), "psrad", 16);
        }
        return insn2(ty, g == 1 ? "{m} packuswb %2, %0" : "{m} packssdw %2, %0", v[0], one ? v[0] : v[1]);
      }
      for (int i = 0; i < n; i++)
        even[i]++;
    }
  }
  if (as_lanes(s, 16, 2, d) && one) {
    bool halves = true, lo = false, hi = false;
    int v[4], w[4];
    for (int i = 0; i < 8; i++) {
      halves &= d[i] < 0 || d[i] / 4 == i / 4;
      if (d[i] >= 0 && d[i] != i)
        *(i < 4 ? &lo : &hi) = true;
      (i < 4 ? v : w)[i % 4] = d[i] < 0 ? -1 : d[i] % 4;
    }
    if (halves) {
      if (lo)
        a = insn2(ty, "{m} pshuflw %2, %1, %0", a, imm(pick(v), tok));
      return hi ? insn2(ty, "{m} pshufhw %2, %1, %0", a, imm(pick(w), tok)) : a;
    }
  }
  // Whole bytes moved up or down, with zeros or the other vector behind.
  for (int k = 1; k < 16; k++) {
    bool right = true, left = true, rest_r = true, rest_l = true, align = true;
    for (int i = 0; i < 16; i++) {
      if (s[i] < 0)
        continue;
      align &= s[i] == i + k;
      if (i < 16 - k)
        right &= s[i] == i + k;
      else
        rest_r &= s[i] >= 16;
      if (i >= k)
        left &= s[i] == i - k;
      else
        rest_l &= s[i] >= 16;
    }
    if (right && rest_r && (one || is_zero(b)))
      return shift(a, "psrldq", k);
    if (left && rest_l && (one || is_zero(b)))
      return shift(a, "pslldq", k);
    if (align)
      return (opt_isa & ISA_SSSE3) ? insn(ty, "{m} palignr %3, %2, %0", b, a, imm(k, tok), tok)
                                   : vor(shift(a, "psrldq", k), shift(b, "pslldq", 16 - k));
  }
  bool in_place = true;
  char mask[32], ma[32], mb[32];
  for (int i = 0; i < 16; i++) {
    in_place &= s[i] < 0 || s[i] % 16 == i;
    mask[i] = s[i] >= 16 ? 0 : -1;
    ma[i] = s[i] >= 0 && s[i] < 16 ? s[i] : -128;
    mb[i] = s[i] >= 16 ? s[i] - 16 : -128;
  }
  memcpy(mask + 16, mask, 16);
  memcpy(ma + 16, ma, 16);
  memcpy(mb + 16, mb, 16);
  if (in_place)
    return select_bits(constant(ty, mask, tok), a, b);
  if (opt_isa & ISA_SSSE3) {
    Node *r = insn2(ty, "{m} pshufb %2, %0", a, constant(ty, ma, tok));
    return one ? r : vor(r, insn2(ty, "{m} pshufb %2, %0", b, constant(ty, mb, tok)));
  }
  int g = as_lanes(s, 16, 2, d) ? 2 : 1;
  as_lanes(s, 16, g, d);
  Type *lanes = wide(g == 2 ? ty_short : ty_schar);
  Node *e[16];
  a = cast(a, lanes);
  b = cast(b, lanes);
  for (int i = 0; i < 16 / g; i++)
    e[i] = d[i] < 0 ? num(0, lanes->base, tok) : element(d[i] * g >= 16 ? b : a, d[i] % (16 / g));
  return cast(build(lanes, e, tok), ty);
}

// Bytes of a, which has 32, by the indices m[0..32); a negative one gives zero. AVX2.
static Node *permute_bytes(Node *a, int *m) {
  Type *ty = a->ty;
  Token *tok = a->tok;
  Node *r = NULL;
  for (int cross = 0; cross < 2; cross++) {    // pshufb stays in its half
    char mask[32];
    bool any = false;
    for (int i = 0; i < 32; i++) {
      bool here = m[i] >= 0 && (m[i] / 16 != i / 16) == cross;
      mask[i] = here ? m[i] % 16 : -128;
      any |= here;
    }
    if (!any)
      continue;
    Node *v = insn2(ty, "{m} pshufb %2, %0", cross ? insn2(ty, "{m} vpermq %2, %1, %0", a, imm(0x4e, tok)) : a,
                    constant(ty, mask, tok));
    r = r ? vor(r, v) : v;
  }
  return r ? r : constant_splat(ty, 1, 0, tok);
}

static Node *shuffle_halves(Node *a, Node *b, int8_t *s);

// 32 bytes of a and b, which have as many, are held and of one type, by the indices s.
static Node *shuffle_wide(Node *a, Node *b, int8_t *s) {
  Type *ty = a->ty;
  Token *tok = a->tok;
  bool one = true, in_half = true, alike = true;
  int8_t in16[32];
  int d[32];
  for (int i = 0; i < 32; i++) {
    one &= s[i] < 32;
    in_half &= s[i] < 0 || s[i] / 16 % 2 == i / 16;
    in16[i] = s[i] < 0 ? -1 : s[i] % 16 + s[i] / 32 * 16;
  }
  for (int i = 0; i < 16; i++) {
    if (in16[i] < 0)
      in16[i] = in16[i + 16];
    alike &= in16[i + 16] < 0 || in16[i] == in16[i + 16];
  }
  bool dwords = as_lanes(s, 32, 4, d);
  int half128[2];
  if (in_half && alike && (avx2() || dwords)) {
    if (avx2() || is_flonum(ty->base))
      return shuffle_x86(a, b, in16);
    Type *fl = vector_of(ty_float, 8, NULL);
    return cast(shuffle_x86(cast(a, fl), one ? cast(a, fl) : cast(b, fl), in16), ty);
  }
  if (as_lanes(s, 32, 16, half128)) {
    int v = (half128[0] < 0 ? 8 : half128[0]) | (half128[1] < 0 ? 8 : half128[1]) << 4;
    if (like(half128, 2, (int[]){0, 2}))
      return join(ty, half(a, 0), half(b, 0));
    return insn(ty, avx2() ? "{m} vperm2i128 %3, %2, %1, %0" : "{m} vperm2f128 %3, %2, %1, %0", a, b, imm(v, tok), tok);
  }
  if (dwords) {
    bool in_place = true;
    int m = 0;
    for (int i = 0; i < 8; i++) {
      in_place &= d[i] < 0 || d[i] % 8 == i;
      m |= (d[i] >= 8) << i;
    }
    if (in_place)
      return insn(ty, avx2() && !is_flonum(ty->base) ? "{m} vpblendd %3, %2, %1, %0" : "{m} vblendps %3, %2, %1, %0",
                  a, b, imm(m, tok), tok);
  }
  if (avx2()) {
    int q[4], m[32];
    if (one && as_lanes(s, 32, 8, q))
      return insn2(ty, is_flonum(ty->base) ? "{m} vpermpd %2, %1, %0" : "{m} vpermq %2, %1, %0", a, imm(pick(q), tok));
    if (one && dwords) {
      int32_t index[8];
      for (int i = 0; i < 8; i++)
        index[i] = d[i] < 0 ? 0 : d[i];
      Type *ti = vector_of(ty_int, 8, NULL);
      return insn2(ty, is_flonum(ty->base) ? "{m} vpermps %2, %1, %0" : "{m} vpermd %2, %1, %0",
                   constant(ti, (char *)index, tok), a);
    }
    for (int i = 0; i < 32; i++)
      m[i] = s[i] >= 32 ? -1 : s[i];
    Node *r = permute_bytes(a, m);
    if (one)
      return r;
    for (int i = 0; i < 32; i++)
      m[i] = s[i] >= 32 ? s[i] - 32 : -1;
    return vor(r, permute_bytes(b, m));
  }
  Node *lo = shuffle_halves(a, b, s), *hi = shuffle_halves(a, b, s + 16);
  return join(ty, lo, hi);
}

// 16 bytes of a and b, which have 32.
static Node *shuffle_halves(Node *a, Node *b, int8_t *s) {
  Node *v[2] = {NULL, NULL};
  int8_t m[2][16], take[16];
  memset(m, -1, 32);
  for (int k = 0; k < 2; k++) {
    bool lo = false, hi = false;
    for (int i = 0; i < 16; i++)
      if (s[i] >= 0 && s[i] / 32 == k) {
        m[k][i] = s[i] % 32;
        *(s[i] % 32 < 16 ? &lo : &hi) = true;
      }
    Node *x = k ? b : a;
    if (lo && hi) {
      Node *l = hold(half(x, 0)), *h = hold(half(x, 1));
      v[k] = shuffle_x86(l, h, m[k]);
    } else if (lo || hi) {
      for (int i = 0; hi && i < 16; i++)
        if (m[k][i] >= 0)
          m[k][i] -= 16;
      Node *h = hold(half(x, hi));
      v[k] = shuffle_x86(h, h, m[k]);
    }
  }
  if (!v[0] && !v[1])
    return half(a, 0);
  if (!v[0] || !v[1])
    return v[0] ? v[0] : v[1];
  for (int i = 0; i < 16; i++)
    take[i] = s[i] < 0 ? -1 : s[i] >= 32 ? i + 16 : i;
  Node *l = hold(v[0]), *h = hold(v[1]);
  return shuffle_x86(l, h, take);
}

// n bytes (8 or 16) of a and b, which have n bytes each.
static Node *shuffle_arm(Node *a, Node *b, int8_t *s, int n) {
  Type *ty = a->ty;
  Token *tok = a->tok;
  int d[16], e[16], f[16];
  for (int g = 8; g; g /= 2) {
    if (!as_lanes(s, n, g, d))
      continue;
    int len = n / g;
    if (len == 1)
      return d[0] == 1 ? b : a;
    Type *lanes = vector_of(int_of(g, true), len, NULL);
    int id[16], id2[16], first = -1;
    bool same = true;
    for (int i = 0; i < len; i++) {
      id[i] = i;
      id2[i] = i + len;
      if (first < 0)
        first = d[i];
      same &= d[i] < 0 || d[i] == first;
    }
    if (like(d, len, id) || first < 0)
      return a;
    if (like(d, len, id2))
      return b;
    if (same)
      return insn1(ty, arm_text(format("dup %%0$, %%1.%c[%d]", lane_letter(g), first % len), lanes), first >= len ? b : a);
    // The operands may be (a, b), (b, a) or one twice.
    for (int k = 0; k < 3; k++) {
      Node *x = k == 1 ? b : a, *y = k == 0 ? b : a;
      bool fits = true;
      for (int i = 0; i < len; i++) {
        f[i] = d[i] < 0 ? -1 : k == 1 ? (d[i] + len) % (2 * len) : d[i];
        fits &= k != 2 || d[i] < len;
      }
      if (!fits)
        continue;
      static char *names[] = {"zip1", "zip2", "uzp1", "uzp2", "trn1", "trn2"};
      for (int op = 0; op < 6; op++) {
        for (int i = 0; i < len; i++) {
          int v = op < 2 ? i / 2 + op * len / 2 + (i % 2) * len : op < 4 ? 2 * i + op - 2 : i / 2 * 2 + op - 4 + (i % 2) * len;
          e[i] = k == 2 ? v % len : v;
        }
        if (like(f, len, e))
          return insn2(ty, arm_text(format("%s %%0$, %%1$, %%2$", names[op]), lanes), x, y);
      }
      for (int by = 1; by < len; by++) {
        for (int i = 0; i < len; i++)
          e[i] = k == 2 ? (i + by) % len : i + by;
        if (like(f, len, e))
          return insn2(ty, n == 16 ? format("ext %%0.16b, %%1.16b, %%2.16b, #%d", by * g)
                                   : format("ext %%0.8b, %%1.8b, %%2.8b, #%d", by * g), x, y);
      }
    }
    for (int w = 2 * g; w <= 8; w *= 2) {
      for (int i = 0; i < len; i++)
        e[i] = i ^ (w / g - 1);
      if (like(d, len, e))
        return insn1(ty, arm_text(format("rev%d %%0$, %%1$", 8 * w), lanes), a);
    }
    for (int k = 0; k < 2; k++) {   // all in place but one
      int at = -1, bad = 0;
      for (int i = 0; i < len; i++)
        if (d[i] >= 0 && d[i] != (k ? id2 : id)[i])
          at = i, bad++;
      if (bad == 1)
        return insn2(ty, format("ins %%0.%c[%d], %%2.%c[%d]", lane_letter(g), at, lane_letter(g), d[at] % len),
                     k ? b : a, d[at] >= len ? b : a);
    }
  }
  char ma[16], mb[16];
  bool one = true;
  for (int i = 0; i < 16; i++) {
    int v = i < n ? s[i] : -1;
    ma[i] = v >= 0 && v < n ? v : -1;
    mb[i] = v >= n ? v - n : -1;
    one &= v < n;
  }
  char *q = n == 16 ? "16b" : "8b";
  Node *r = insn2(ty, format("tbl %%0.%s, {%%1.16b}, %%2.%s", q, q), a, constant(ty, ma, tok));
  return one ? r : insn(ty, format("tbx %%0.%s, {%%2.16b}, %%3.%s", q, q), r, b, constant(ty, mb, tok), tok);
}

// The elements `lanes` of a and b, which have one type.
static Node *shuffle(Type *ty, Node *a, Node *b, int8_t *lanes) {
  int size = ty->base->size, in = a->ty->size;
  if (ty->size == 32 && in < 32) {
    int n = ty->array_len / 2;
    bool one = same_value(a, b);
    a = hold(a);
    b = one ? a : hold(b);
    Node *lo = shuffle(half_type(ty), a, b, lanes);
    return join(ty, lo, shuffle(half_type(ty), a, b, lanes + n));
  }
  int8_t s[32];
  memset(s, -1, 32);
  bool only_b = true, one = same_value(a, b);
  for (int i = 0; i < ty->array_len; i++)
    for (int k = 0; k < size && lanes[i] >= 0; k++) {
      s[i * size + k] = (int8_t)(lanes[i] * size + k);
      if (one)
        s[i * size + k] %= in;
      only_b &= s[i * size + k] >= in;
    }
  bool use_a = false, use_b = false;
  for (int i = 0; i < 32; i++) {
    use_a |= s[i] >= 0 && s[i] < in;
    use_b |= s[i] >= in;
  }
  if (!use_b && use_a) {
    if (!one)
      pre = seq(pre, is_held(b) || b->kind == ND_VAR ? NULL : cast(b, ty_void));
    a = b = hold(a);
  } else if (use_b && !use_a) {
    pre = seq(pre, is_held(a) || a->kind == ND_VAR ? NULL : cast(a, ty_void));
    a = b = hold(b);
    for (int i = 0; i < 32; i++)
      if (s[i] >= 0)
        s[i] = (int8_t)(s[i] - in);
  } else {
    a = hold(a);
    b = hold(b);
  }
  if (in == 8 && ty->size == 8 && !x86())
    return cast(shuffle_arm(a, b, s, 8), ty);
  Type *ty16 = wide(a->ty->base);
  if (in == 8) {
    if (use_b && use_a && ty->size == 16) {   // both into one register, a then b
      Node *w = insn2(ty16, x86() ? "punpcklqdq %2, %0" : "ins %0.d[1], %2.d[0]", resize(a, ty16), b);
      a = b = hold(w);
    } else {
      bool same = a == b;
      a = hold(resize(a, ty16));
      b = same ? a : hold(resize(b, ty16));
      for (int i = 0; i < 16; i++)
        if (s[i] >= 8)
          s[i] += 8;
    }
  }
  if (in == 32)
    return resize(ty->size == 32 ? shuffle_wide(a, b, s) : shuffle_halves(a, b, s), ty);
  Node *r = x86() ? shuffle_x86(a, b, s) : shuffle_arm(a, b, s, 16);
  return resize(r, ty);
}

//
// Operators
//

// Every lane computed on its own, in general registers.
static Node *by_lanes(Node *n, Node *a, Node *b) {
  Node *e[32];
  a = hold(a);
  b = b ? hold(b) : NULL;
  Token *tok = n->tok;
  for (int i = 0; i < n->ty->array_len; i++) {
    Node *x = element(a, i), *y = b ? element(b, i) : NULL;
    e[i] = n->kind == ND_VCONV ? new_cast(x, n->ty->base) : lane_operator(n, x, y, tok);
  }
  return build(n->ty, e, tok);
}

// The operator n on the halves of vectors, by f.
static Node *with_halves(Node *n, Node *a, Node *b, Node *(*f)(Node *, Node *, Node *)) {
  Node h = *n;
  h.vec = NULL;
  h.ty = half_type(n->ty);
  a = hold(a);
  b = hold(b);
  Node *lo = hold(f(&h, half(a, 0), half(b, 0)));
  return join(n->ty, lo, f(&h, half(a, 1), half(b, 1)));
}

// a == b, a > b in lanes of integers on x86; NULL if there is no instruction.
static Node *x86_compare(Node *a, Node *b, bool gt) {
  Type *ty = a->ty, *base = ty->base;
  Token *tok = a->tok;
  if (!gt && base->size == 8 && !(opt_isa & ISA_SSE41)) {
    Node *t = hold(insn2(ty, "{m} pcmpeqd %2, %0", a, b));
    return vand(t, insn2(ty, "pshufd %2, %1, %0", t, imm(0xb1, tok)));
  }
  if (gt && base->size == 8 && !(opt_isa & ISA_SSE42))
    return NULL;
  if (gt && base->is_unsigned) {
    uint64_t sign = 1ULL << (8 * base->size - 1);
    a = vxor(a, constant_splat(ty, base->size, sign, tok));
    b = vxor(b, constant_splat(ty, base->size, sign, tok));
  }
  char c = " bw d   q"[base->size];
  return insn2(ty, format("{m} pcmp%s%c %%2, %%0", gt ? "gt" : "eq", c), a, b);
}

static Node *compare(Node *n, Node *a, Node *b) {
  Type *ty = a->ty, *base = ty->base;
  NodeKind k = n->kind;
  bool fp = is_flonum(base);
  if (base->size == 16)
    return by_lanes(n, a, b);
  if (by_halves(ty))
    return with_halves(n, a, b, compare);
  if (!x86()) {
    if (k == ND_LT || k == ND_LE) {   // cmgt, cmge with the operands swapped
      char *op = fp ? (k == ND_LT ? "fcmgt" : "fcmge") : base->is_unsigned ? (k == ND_LT ? "cmhi" : "cmhs")
                                                                          : (k == ND_LT ? "cmgt" : "cmge");
      return cast(insn2(ty, arm_text(format("%s %%0$, %%2$, %%1$", op), ty), a, b), n->ty);
    }
    Node *r = insn2(ty, arm_text(format("%s %%0$, %%1$, %%2$", fp ? "fcmeq" : "cmeq"), ty), a, b);
    return cast(k == ND_NE ? vnot(r) : r, n->ty);
  }
  if (fp) {
    char *op = k == ND_EQ ? "eq" : k == ND_NE ? "neq" : k == ND_LT ? "lt" : "le";
    return cast(insn2(ty, format("{m} cmp%sp%c %%2, %%0", op, base->size == 4 ? 's' : 'd'), a, b), n->ty);
  }
  bool gt = k == ND_LT || k == ND_LE;
  Node *r = k == ND_LT ? x86_compare(b, a, true) : x86_compare(a, b, gt);
  if (!r)
    return by_lanes(n, a, b);
  return cast(k == ND_NE || k == ND_LE ? vnot(r) : r, n->ty);
}

static Node *multiply_x86(Node *n, Node *a, Node *b) {
  Type *ty = a->ty;
  Token *tok = n->tok;
  int size = ty->base->size;
  if (size == 2)
    return insn2(ty, "{m} pmullw %2, %0", a, b);
  if (size == 4 && (opt_isa & ISA_SSE41))
    return insn2(ty, "{m} pmulld %2, %0", a, b);
  a = hold(a);
  b = hold(b);
  if (size == 1) {
    Node *even = vand(insn2(ty, "{m} pmullw %2, %0", a, b), constant_splat(ty, 2, 0xff, tok));
    Node *odd = insn2(ty, "{m} pmullw %2, %0", shift(a, "psrlw", 8), shift(b, "psrlw", 8));
    return vor(even, shift(odd, "psllw", 8));
  }
  char *mul = "{m} pmuludq %2, %0", *mv = "pshufd %2, %1, %0";
  if (size == 4) {
    if (ty->size == 8) {
      Type *t = wide(ty->base);
      Node *w = insn2(t, mul, insn2(t, mv, a, imm(0x10, tok)), insn2(t, mv, b, imm(0x10, tok)));
      return insn2(ty, mv, w, imm(8, tok));
    }
    Node *even = insn2(ty, mul, a, b), *odd = insn2(ty, mul, shift(a, "psrlq", 32), shift(b, "psrlq", 32));
    return insn2(ty, "punpckldq %2, %0", insn2(ty, mv, even, imm(8, tok)), insn2(ty, mv, odd, imm(8, tok)));
  }
  Node *cross = insn2(ty, "{m} paddq %2, %0", insn2(ty, mul, shift(a, "psrlq", 32), b),
                      insn2(ty, mul, shift(b, "psrlq", 32), a));
  return insn2(ty, "{m} paddq %2, %0", shift(cross, "psllq", 32), insn2(ty, mul, a, b));
}

// The number by which every lane is shifted, not lowered; NULL if they differ.
static Node *shift_count(Node *b) {
  while (b->kind == ND_CAST && is_vector(b->lhs->ty) && b->lhs->ty->base->size == b->ty->base->size)
    b = b->lhs;
  if (b->kind == ND_VSPLAT)
    return b->lhs;
  if (!is_const_node(b) || !quiet_constant(b))
    return NULL;
  Type *ty = b->ty;
  char bytes[32];
  int size = ty->base->size;
  vector_constant(b, bytes);
  if (memcmp(bytes, bytes + size, ty->size - size))
    return NULL;
  return constant_at(ty->base, bytes, b->tok);
}

// x86: a shifted by a constant or by the low half of a register.
static Node *shift_x86(Node *n, Node *a, Node *by) {
  Type *ty = a->ty, *base = ty->base;
  Token *tok = n->tok;
  int size = base->size;
  bool left = n->kind == ND_SHL, arith = !left && !base->is_unsigned;
  if (by_halves(ty)) {
    a = hold(a);
    by = hold(by);
    Node *lo = hold(shift_x86(n, half(a, 0), by));
    return join(ty, lo, shift_x86(n, half(a, 1), by));
  }
  if (size == 1) {
    int c = (int)by->val;
    uint8_t mask = left ? (uint8_t)(0xff << c) : (uint8_t)(0xff >> c);
    Node *r = vand(insn2(ty, left ? "psllw %2, %0" : "psrlw %2, %0", a, by), constant_splat(ty, 1, mask, tok));
    if (!arith)
      return r;
    Node *sign = hold(constant_splat(ty, 1, 0x80 >> c, tok));
    return insn2(ty, "{m} psubb %2, %0", vxor(r, sign), sign);
  }
  if (arith && size == 8) {
    by = hold(by);
    Node *sign = hold(insn2(ty, "psrlq %2, %0", constant_splat(ty, 8, 1ULL << 63, tok), by));
    return insn2(ty, "{m} psubq %2, %0", vxor(insn2(ty, "psrlq %2, %0", a, by), sign), sign);
  }
  return insn2(ty, format("ps%s%c %%2, %%0", left ? "ll" : arith ? "ra" : "rl", " bw d   q"[size]), a, by);
}

// n->lhs is lowered as a, n->rhs is not lowered yet.
static Node *shift_operator(Node *n, Node *a) {
  Type *ty = n->ty, *base = ty->base;
  Token *tok = n->tok;
  int size = base->size, bits = 8 * size;
  if (size == 16)
    return by_lanes(n, a, lower(n->rhs));
  bool left = n->kind == ND_SHL, arith = !left && !base->is_unsigned;
  Node *count = shift_count(n->rhs);
  bool known = count && is_const_node(count) && quiet_constant(count);
  int64_t c = known ? eval(count) : 0;
  if (known && c == 0)
    return a;
  if (known && (c < 0 || c >= bits)) {
    if (!arith)
      return seq(cast(a, ty_void), constant_splat(ty, 1, 0, tok));
    c = bits - 1;
  }
  if (!x86()) {
    if (known)
      return insn2(ty, arm_text(format("%s %%0$, %%1$, #%%2", left ? "shl" : arith ? "sshr" : "ushr"), ty), a, imm(c, tok));
    Node *by = lower(n->rhs);
    if (!left)
      by = insn1(ty, arm_text("neg %0$, %1$", ty), by);
    return insn2(ty, arm_text(base->is_unsigned || (left && size == 8) ? "ushl %0$, %1$, %2$" : "sshl %0$, %1$, %2$", ty), a, by);
  }
  if (!count && avx2() && (size == 4 || (size == 8 && !arith)))
    return insn2(ty, format("{m} vps%sv%c %%2, %%1, %%0", left ? "ll" : arith ? "ra" : "rl", size == 4 ? 'd' : 'q'), a,
                 cast(lower(n->rhs), ty));
  if (!count || (size == 1 && !known))
    return by_lanes(n, a, lower(n->rhs));
  Node *by = known ? imm(c, tok) : insn1(wide(ty_int), "movd %k1, %0", cast(cast(lower(count), int_of(size, true)), ty_int));
  return shift_x86(n, a, by);
}

static Node *arithmetic(Node *n, Node *a, Node *b) {
  Type *ty = n->ty, *base = ty->base;
  bool fp = is_flonum(base);
  if (base->size == 16)
    return by_lanes(n, a, b);
  char *op = n->kind == ND_ADD ? "add" : n->kind == ND_SUB ? "sub" : n->kind == ND_MUL ? "mul" : "div";
  if (fp)
    return insn2(ty, x86() ? format("{m} %sp%c %%2, %%0", op, base->size == 4 ? 's' : 'd')
                           : arm_text(format("f%s %%0$, %%1$, %%2$", op), ty), a, b);
  if (n->kind == ND_DIV || n->kind == ND_MOD || (n->kind == ND_MUL && base->size == 8 && !x86()))
    return by_lanes(n, a, b);
  if (!x86())
    return insn2(ty, arm_text(format("%s %%0$, %%1$, %%2$", op), ty), a, b);
  if (by_halves(ty))
    return with_halves(n, a, b, arithmetic);
  if (n->kind == ND_MUL)
    return multiply_x86(n, a, b);
  return insn2(ty, format("{m} p%s%c %%2, %%0", op, " bw d   q"[base->size]), a, b);
}

static Node *negate(Node *n, Node *a) {
  Type *ty = n->ty, *base = ty->base;
  if (base->size == 16)
    return by_lanes(n, a, NULL);
  if (!x86())
    return insn1(ty, arm_text(is_flonum(base) ? "fneg %0$, %1$" : "neg %0$, %1$", ty), a);
  if (is_flonum(base))
    return vxor(a, constant_splat(ty, base->size, 1ULL << (8 * base->size - 1), n->tok));
  Node *zero = constant_splat(ty, 1, 0, n->tok);
  if (by_halves(ty)) {
    Node sub = *n;
    sub.kind = ND_SUB;
    return with_halves(&sub, zero, a, arithmetic);
  }
  return insn2(ty, format("{m} psub%c %%2, %%0", " bw d   q"[base->size]), zero, a);
}

static Node *convert(Node *n, Node *a) {
  Type *to = n->ty, *from = a->ty, *t = to->base, *f = from->base;
  bool tf = is_flonum(t), ff = is_flonum(f);
  if (to->size == from->size && tf == ff)
    return cast(a, to);
  if (t->size == 16 || f->size == 16)
    return by_lanes(n, a, NULL);
  if (x86()) {
    if (f->size == 4 && t->size == 4 && tf && !f->is_unsigned)
      return insn1(to, "{m} cvtdq2ps %1, %0", a);
    if (f->size == 4 && t->size == 4 && ff && !t->is_unsigned)
      return insn1(to, "{m} cvttps2dq %1, %0", a);
    if (from->array_len == 2 || (from->array_len == 4 && (from->size == 32 || to->size == 32))) {
      bool wide = to->size == 32;
      char *text = f->size == 4 && t->size == 8 && tf ? (ff ? (wide ? "{m} cvtps2pd %1, %0" : "{m8} cvtps2pd %1, %0") : f->is_unsigned ? NULL : wide ? "{m} cvtdq2pd %1, %0" : "{m8} cvtdq2pd %1, %0")
                   : f->size == 8 && t->size == 4 && ff ? (tf ? "{m} cvtpd2ps %1, %0" : t->is_unsigned ? NULL : "{m} cvttpd2dq %1, %0")
                                                        : NULL;
      if (text)
        return insn1(to, text, a);
    }
    if (!tf && !ff && to->size == 32 && avx2() && t->size > f->size)
      return insn1(to, format("vpmov%cx%c%c %%x1, %%0", f->is_unsigned ? 'z' : 's', " bw d   q"[f->size], " bw d   q"[t->size]),
                   a);
    if (!tf && !ff && t->size == 2 * f->size && to->size < 32) {   // interleave with the high halves
      a = hold(a);
      Node *zero = constant_splat(from, 1, 0, n->tok);
      Node *high = f->is_unsigned ? zero : x86_compare(zero, a, true);
      return insn2(to, format("punpckl%s %%2, %%0", f->size == 1 ? "bw" : f->size == 2 ? "wd" : "dq"), a, high);
    }
  } else {
    if (t->size == f->size)
      return insn1(to, arm_text(tf ? (f->is_unsigned ? "ucvtf %0$, %1$" : "scvtf %0$, %1$")
                                   : (t->is_unsigned ? "fcvtzu %0$, %1$" : "fcvtzs %0$, %1$"), to), a);
    if (tf == ff && from->array_len > 1 && (t->size == 2 * f->size || f->size == 2 * t->size)) {
      bool up = t->size > f->size;
      char *op = up ? (ff ? "fcvtl" : f->is_unsigned ? "uxtl" : "sxtl") : ff ? "fcvtn" : "xtn";
      return insn1(to, format("%s %%0.%d%c, %%1.%d%c", op, to->array_len, lane_letter(t->size), to->array_len, lane_letter(f->size)), a);
    }
  }
  if (!tf && !ff && f->size > t->size && x86()) {   // the low part of every lane
    int8_t lanes[32];
    int r = f->size / t->size;
    for (int i = 0; i < to->array_len; i++)
      lanes[i] = (int8_t)(i * r);
    return shuffle(to, cast(a, vector_of(t, from->size / t->size, NULL)),
                   constant_splat(vector_of(t, from->size / t->size, NULL), 1, 0, n->tok), lanes);
  }
  return by_lanes(n, a, NULL);
}

// The vectors a and b (or NULL) with the variable mask m.
static Node *shuffle_variable(Node *n, Node *a, Node *b, Node *m) {
  Type *ty = n->ty, *base = ty->base;
  Token *tok = n->tok;
  int len = ty->array_len;
  if (base->size == 4 && !b && ty->size == 32 && avx2())
    return insn2(ty, is_flonum(base) ? "{m} vpermps %2, %1, %0" : "{m} vpermd %2, %1, %0", cast(m, int_vector(ty, false)), a);
  if (base->size == 1 && !b && ty->size < 32 && (!x86() || (opt_isa & ISA_SSSE3))) {
    m = vand(cast(m, ty), constant_splat(ty, 1, len - 1, tok));
    return insn2(ty, x86() ? "{m} pshufb %2, %0" : len == 16 ? "tbl %0.16b, {%1.16b}, %2.16b" : "tbl %0.8b, {%1.16b}, %2.8b", a, m);
  }
  Obj *tab = new_local_in(fn, array_of(ty, 2), tok);   // in memory
  tab->name = temp_name;
  Node *t = var(tab, tok);
  pre = seq(pre, assign(in_memory(t, ty, num(0, ty_int, tok)), a));
  if (b)
    pre = seq(pre, assign(in_memory(t, ty, num(1, ty_int, tok)), b));
  m = hold(m);
  Node *e[32];
  for (int i = 0; i < len; i++) {
    Node *idx = mk(ND_BITAND, ty_intptr, tok, cast(element(m, i), ty_intptr), num((b ? 2 : 1) * len - 1, ty_intptr, tok));
    e[i] = in_memory(var(tab, tok), base, idx);
  }
  return build(ty, e, tok);
}

//
// The pass
//

static void check_size(Type *ty, Token *tok) {
  if (ty->size == 32 && x86()) {
    if (!(fn->isa & ISA_AVX) && !fn->avx_tok)
      fn->avx_tok = tok;       // an error if the function is used
    return;
  }
  if (ty->size != 8 && ty->size != 16)
    error_tok(tok, "values of '%s' are not supported: vectors have 8 or 16 bytes%s", type_str(ty), x86() ? ", or 32 with AVX" : "");
}

// Whether the object lv is one that will not be in registers anyway.
static bool is_memory(Node *lv) {
  while (lv->kind == ND_COMMA)
    lv = lv->rhs;
  return lv->kind != ND_VAR || !lv->var->is_local || lv->var->addr_taken || lv->ty->is_volatile || lv->var->is_static;
}

static bool is_object(Node *n) {
  return n->kind == ND_VAR || n->kind == ND_DEREF || (n->kind == ND_COMMA && n->is_literal) ||
         ((n->kind == ND_MEMBER || n->kind == ND_VELEM) && is_object(n->lhs));
}

static Node *lower_lvalue(Node *n) {
  if (n->vec)
    return n->vec;
  Node *r = n;
  switch (n->kind) {
  case ND_VAR: case ND_VLA_PTR:
    break;
  case ND_MEMBER:
    n->lhs = is_object(n->lhs) ? lower_lvalue(n->lhs) : lower(n->lhs);
    break;
  case ND_DEREF:
    n->lhs = lower(n->lhs);
    break;
  case ND_COMMA:
    n->lhs = lower(n->lhs);
    n->rhs = lower_lvalue(n->rhs);
    break;
  case ND_VELEM: {
    Node *lv = lower_lvalue(n->lhs);
    r = in_memory(lv, n->ty, lower(n->rhs));
    break;
  }
  default:
    return lower(n);
  }
  n->vec = r;
  r->vec = r;
  return r;
}

static void lower_list(Node **pp) {
  for (; *pp; pp = &(*pp)->next) {
    Node *next = (*pp)->next, *r = lower(*pp);
    if (r != *pp) {   // the replacement may be shared: link a copy
      Node *c = xcalloc(1, sizeof(Node));
      copy_node(c, r);
      c->vec = c;
      c->next = next;
      *pp = c;
    }
  }
}

static void lower_children(Node *n) {
  if (n->kind == ND_ASSIGN || n->kind == ND_ADDR)
    n->lhs = lower_lvalue(n->lhs);
  else if (n->lhs)
    n->lhs = lower(n->lhs);
  Node **child[] = {&n->rhs, &nxw(n)->init, &nxw(n)->cond, &nxw(n)->inc, &nxw(n)->then, &nxw(n)->els, &nxw(n)->cas_addr, &nxw(n)->cas_old, &nxw(n)->cas_new};
  for (int i = 0; i < (int)(sizeof(child) / sizeof(child[0])); i++)
    if (*child[i])
      *child[i] = lower(*child[i]);
  Node **list[] = {&n->body, &n->args, &nxw(n)->asm_outputs, &nxw(n)->asm_inputs};
  for (int i = 0; i < 4; i++)
    if (*list[i])
      lower_list(list[i]);
}

// An expression with a vector in it.
static Node *lower_value(Node *n) {
  Type *ty = n->ty;
  Token *tok = n->tok;
  if (ty && is_vector(ty)) {
    check_size(ty, tok);
    bool operation = n->kind != ND_VAR && n->kind != ND_MEMBER && n->kind != ND_DEREF && n->kind != ND_INSN;
    if (operation && ty->base->size < 16 && is_const_node(n) && quiet_constant(n)) {
      char bytes[32] = {0};
      vector_constant(n, bytes);
      return constant(unqualified(ty), bytes, tok);
    }
  }
  if (n->kind == ND_VELEM || n->kind == ND_CAST || n->kind == ND_VCONV)
    if (is_vector(n->lhs->ty))
      check_size(n->lhs->ty, tok);
  switch (n->kind) {
  case ND_INSN:
    if ((nx(n)->insn->wide || nx(n)->insn->s.text[0] == 'v') && x86() && !(fn->isa & ISA_AVX)) {
      Insn *sse = insn_sse(nx(n)->insn);
      if (sse)
        nxw(n)->insn = sse;
      else if (!fn->avx_tok)
        fn->avx_tok = tok;
    }
    return NULL;
  case ND_VSPLAT:
    return splat(ty, lower(n->lhs));
  case ND_VLANES: {
    Node *e[32], *a = n->args;
    for (int i = 0; i < ty->array_len; i++, a = a->next)
      e[i] = a;
    return build(ty, e, tok);
  }
  case ND_VELEM: {
    bool constant = n->rhs->kind == ND_NUM;
    if (is_object(n->lhs)) {
      Node *lv = lower_lvalue(n->lhs);
      if (!constant || is_memory(lv) || n->rhs->val < 0 || n->rhs->val >= n->lhs->ty->array_len)
        return in_memory(lv, n->ty, lower(n->rhs));
      return element(lv, (int)n->rhs->val);
    }
    Node *a = lower(n->lhs);
    if (constant && n->rhs->val >= 0 && n->rhs->val < a->ty->array_len)
      return element(a, (int)n->rhs->val);
    a = hold(a);
    return in_memory(a, n->ty, lower(n->rhs));
  }
  case ND_VSHUF: {
    Node *a = lower(n->lhs);
    return shuffle(ty, a, n->rhs == n->lhs ? a : cast(lower(n->rhs), a->ty), nx(n)->lanes);
  }
  case ND_VSHUFV: {
    Node *a = lower(n->lhs), *b = n->rhs ? lower(n->rhs) : NULL;
    return shuffle_variable(n, a, b, lower(nx(n)->cond));
  }
  case ND_VCONV:
    return convert(n, lower(n->lhs));
  case ND_SHL: case ND_SHR:
    return shift_operator(n, lower(n->lhs));
  case ND_EQ: case ND_NE: case ND_LT: case ND_LE: {
    Node *a = lower(n->lhs);
    return compare(n, a, lower(n->rhs));
  }
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD: {
    Node *a = lower(n->lhs);
    return arithmetic(n, a, lower(n->rhs));
  }
  case ND_BITAND: case ND_BITOR: case ND_BITXOR: {
    if (n->kind == ND_BITAND && n->lhs->kind == ND_BITNOT) {
      Node *a = lower(n->lhs->lhs), *b = lower(n->rhs);
      return x86() ? andnot(a, b)
                   : insn2(ty, ty->size == 16 ? "bic %0.16b, %2.16b, %1.16b" : "bic %0.8b, %2.8b, %1.8b", a, b);
    }
    Node *a = lower(n->lhs);
    return bitwise(n->kind, a, lower(n->rhs));
  }
  case ND_NEG:
    return negate(n, lower(n->lhs));
  case ND_BITNOT:
    return vnot(lower(n->lhs));
  case ND_COND: {
    if (!is_vector(nx(n)->cond->ty))
      return NULL;
    NodeKind k = nx(n)->cond->kind;
    Node *c = nx(n)->cond;
    if (k != ND_EQ && k != ND_NE && k != ND_LT && k != ND_LE)
      c = not_zero(c);
    Node *mask = lower(c), *a = hold(lower(nx(n)->then));
    return select_bits(mask, a, hold(lower(nx(n)->els)));
  }
  case ND_CAST: {
    Node *a = lower(n->lhs);
    if (is_vector(ty) && is_vector(a->ty))
      return cast(a, ty);
    if (ty->kind == TY_VOID)
      return NULL;
    if (is_vector(ty)) {
      if (ty->size == 8)
        return insn1(ty, x86() ? "movq %q1, %0" : "fmov %d0, %x1", a);
      return in_memory(in_temp(a), ty, num(0, ty_int, tok));
    }
    if (ty->size == 8)
      return insn1(ty, x86() ? "movq %1, %q0" : "fmov %x0, %d1", a);
    return in_memory(hold(a), ty, num(0, ty_int, tok));
  }
  case ND_ASSIGN:
    if (n->lhs->kind == ND_VELEM && n->lhs->rhs->kind == ND_NUM && is_object(n->lhs->lhs)) {
      Node *lv = lower_lvalue(n->lhs->lhs);
      int64_t i = n->lhs->rhs->val;
      if (is_memory(lv) || i < 0 || i >= lv->ty->array_len)
        return NULL;
      Node *e = hold(cast(lower(n->rhs), n->ty));
      Node *v = insert(lv, (int)i, e);   // (may add to pre)
      pre = seq(pre, assign(lv, v));
      return e;
    }
    return NULL;
  default:
    return NULL;
  }
}

static bool touches_vector(Node *n) {
  return (n->ty && is_vector(n->ty)) || n->kind == ND_VELEM || n->kind == ND_INSN || (n->kind == ND_ASSIGN && n->lhs->kind == ND_VELEM) ||
         (n->kind == ND_CAST && n->lhs->ty && is_vector(n->lhs->ty));
}

static bool has_label(Node *n) {
  for (; n; n = n->next)
    if (n->kind == ND_LABEL || n->kind == ND_CASE || has_label(n->lhs) || has_label(n->rhs) || has_label(nx(n)->cond) ||
        has_label(nx(n)->then) || has_label(nx(n)->els) || has_label(nx(n)->init) || has_label(nx(n)->inc) || has_label(n->body) ||
        has_label(n->args))
      return true;
  return false;
}

// 1 or 0 if the condition n is always true or false, else -1.
static int truth(Node *n) {
  if (n->kind == ND_LOGAND || n->kind == ND_LOGOR) {
    int over = n->kind == ND_LOGOR, a = truth(n->lhs), b = a == !over ? truth(n->rhs) : -1;
    return a == over ? over : b;
  }
  if (n->kind == ND_NOT && truth(n->lhs) >= 0)
    return !truth(n->lhs);
  return n->ty && is_integer(n->ty) && is_const_node(n) && quiet_constant(n) ? eval_int(n) != 0 : -1;
}

// Drops what a constant condition keeps from running, so that an operand which
// an instruction cannot have is no error there: macros choose between
// instructions by a constant in this way. Returns what is left of n.
static Node *without_dead(Node *n) {
  bool logical = n->kind == ND_LOGAND || n->kind == ND_LOGOR;
  Node *c = logical ? n->lhs : n->kind == ND_COND || n->kind == ND_IF ? nx(n)->cond : NULL;
  int on = c ? truth(c) : -1;
  if (on < 0)
    return n;
  if (logical)
    return on != (n->kind == ND_LOGOR) || has_label(n->rhs) ? n : num(on, ty_int, n->tok);
  Node *dead = on ? nx(n)->els : nx(n)->then;
  if (!dead || has_label(dead))
    return n;
  if (n->kind == ND_IF) {
    if (on)
      nxw(n)->els = NULL;
    else
      nxw(n)->then = mk(ND_BLOCK, NULL, n->tok, NULL, NULL);
    return n;
  }
  Node *live = on ? nx(n)->then : nx(n)->els;
  return live->ty == n->ty || (is_vector(n->ty) && is_vector(live->ty)) || n->ty->kind == TY_VOID ? live : n;
}

static Node *lower(Node *n) {
  if (n->vec)
    return n->vec;
  Node *whole = n;
  n = without_dead(n);
  if (n != whole)
    return whole->vec = lower(n);
  Node *r = NULL;
  if (touches_vector(n)) {
    Node *saved = pre;
    pre = NULL;
    r = lower_value(n);
    if (r)
      r = seq(pre, r);
    pre = saved;
  }
  if (!r) {
    if (n->kind == ND_VAR || n->kind == ND_DEREF || n->kind == ND_MEMBER)
      return lower_lvalue(n);
    lower_children(n);
    r = n;
  }
  n->vec = r;
  r->vec = r;
  return r;
}

// Whether the tree at n has a vector; marks the locals whose address is used and
// clears what other passes left in `vec`.
static bool scan(Node *n) {
  bool found = false;
  for (; n; n = n->next) {
    n->vec = NULL;
    if (n->kind == ND_ADDR)
      for (Node *v = n->lhs; v; v = v->kind == ND_COMMA ? v->rhs : v->kind == ND_MEMBER || v->kind == ND_VELEM ? v->lhs : NULL)
        if (v->kind == ND_VAR)
          v->var->addr_taken = true;
    found |= n->kind == ND_INSN || (n->ty && is_vector(n->ty));
    found |= scan(n->lhs) | scan(n->rhs) | scan(nx(n)->cond) | scan(nx(n)->then) | scan(nx(n)->els);
    found |= scan(nx(n)->init) | scan(nx(n)->inc) | scan(n->body) | scan(n->args);
    found |= scan(nx(n)->cas_addr) | scan(nx(n)->cas_old) | scan(nx(n)->cas_new);
    found |= scan(nx(n)->asm_outputs) | scan(nx(n)->asm_inputs);
  }
  return found;
}

void lower_vectors(Obj *prog) {
  unsigned isa = opt_isa;
  for (Obj *o = prog; o; o = o->next)
    if (o->is_function && o->is_definition && o->body && scan(o->body)) {
      fn = o;
      opt_isa = o->isa;
      pre = NULL;
      for (Obj *p = o->params; p; p = p->next)
        if (is_vector(p->ty))
          check_size(p->ty, p->tok);
      lower_children(o->body);
    }
  opt_isa = isa;
}
