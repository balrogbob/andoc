// cxx_const.c - constant evaluation: runs the lowered form of an expression,
// and of the constexpr functions it calls, on objects of its own. Whatever it
// does not know makes the expression not constant.
#include "cxx.h"
#include <float.h>

typedef struct Block Block;
typedef struct Frame Frame;
typedef struct Run Run;

typedef struct {           // an address stored in an object, at a multiple of 8
  Block *to;
  int64_t off;
} Slot;

struct Block {             // an object
  Block *next;             // in Frame.vars or Run.statics
  Obj *var;                // NULL: a value on its way, or memory from new
  Block *outer;            // what Obj.eval was before
  Frame *frame;
  Run *run;
  char *data;
  char *known;             // per byte: has been written; NULL: all are
  Slot *slots;             // or NULL
  CxxClass *vtable;        // the variable is the vtable of this class
  int64_t size;
  int refs;                // addresses of it that are stored in others
  int8_t size_class;
  bool is_const;           // may not be written
  bool is_changed;
  bool is_dead;            // its lifetime is over
  bool is_heap;
  bool is_array;           // from new[]
};

typedef enum { V_VOID, V_INT, V_WIDE, V_FP, V_PTR, V_OBJECT } ValueKind;

typedef struct {
  ValueKind kind;
  bool is_quad;            // V_FP: w has the bits of a binary128 long double, f the nearest host number
  Block *b;                // V_PTR and V_OBJECT: where, at offset i
  union {
    int64_t i;
    __int128 w;            // V_WIDE: of a type with 128 bits
  };
  long double f;           // not in the union: a copy of it as an 80-bit number loses bits of w
} Value;

struct Frame {
  Frame *up;
  Block *vars;
  Value result;
  char *jump;              // label that control is on the way to
  bool returning;
  Node *seek;              // the ND_CASE that a switch has chosen
};

typedef struct Chunk Chunk;
struct Chunk {             // memory for the objects of evaluations
  Chunk *next;
  size_t used, cap;
  _Alignas(16) char data[];
};

struct Run {
  Run *outer;
  jmp_buf jb;
  Frame *frame;
  Block *statics;
  Block *spare[16];        // by size
  Frame *spare_frames;
  Chunk *chunk;            // where the memory was when it began
  size_t used;
  int64_t steps;
  int calls;
  int nheap;               // objects of new that are alive
  Token *heap_tok;
  bool is_manifest;        // the language asks for a constant here
  SavedState state;
};

static Run *run;
static Frame *frame;       // run->frame
static Chunk *chunk;

// Why the last expression was not constant.
static char *why, *why_arg;
static Token *why_tok;

static Obj *evaluated_flag;

#define MAX_STEPS 200000000
#define MAX_CALLS 512

static noreturn void fail_with(Token *tok, char *msg, char *arg) {
  why = msg;
  why_arg = arg;
  why_tok = tok;
  longjmp(run->jb, 1);
}

static noreturn void fail(Token *tok, char *msg) {
  fail_with(tok, msg, NULL);
}

static Value eval_node(Node *n);
static Value eval_other(Node *n) __attribute__((noinline));
static bool truth_of(Node *n);
static void exec(Node *n);

static inline int64_t cut_int(int64_t v, Type *ty) {
  if (ty->size == 4 && ty->kind != TY_BITINT)
    return ty->is_unsigned ? (int64_t)(uint32_t)v : (int64_t)(int32_t)v;
  return ty->size == 8 ? v : truncate_int(v, ty);
}

//
// Memory
//

static void *get_memory(size_t n) {
  n = (n + 15) & ~(size_t)15;
  if (!chunk || chunk->cap - chunk->used < n) {
    size_t cap = MAX(n, (size_t)1 << 20);
    Chunk *c = malloc(sizeof(Chunk) + cap);
    if (!c)
      error("out of memory");
    c->next = chunk;
    c->used = 0;
    c->cap = cap;
    chunk = c;
  }
  void *p = chunk->data + chunk->used;
  chunk->used += n;
  return memset(p, 0, n);
}

static Block *new_block_of(Obj *var, int64_t size, Token *tok) {
  if (size < 0 || size > (1 << 28))
    fail(tok, "it needs an object that is too large");
  int class = 0;
  while (class < 15 && ((int64_t)8 << class) < size)
    class++;
  Block *b = run->spare[class];
  if (class < 15 && b) {
    run->spare[class] = b->next;
    char *data = b->data;
    int room = 8 << class;
    memset(b, 0, sizeof(Block));
    memset(data, 0, room);
    b->data = data;
    b->known = data + room;
    memset(b->known, 0, size);
  } else {
    int64_t room = class < 15 ? 8 << class : size;
    b = get_memory(sizeof(Block) + 2 * room);
    b->data = (char *)(b + 1);
    b->known = b->data + room;
  }
  b->size_class = class;
  b->var = var;
  b->run = run;
  b->size = size;
  return b;
}

static void forget_ptrs(Block *b, int64_t at, int64_t size) {
  if (!b->slots || size <= 0)
    return;
  for (int64_t i = at / 8; i <= (at + size - 1) / 8 && i <= b->size / 8; i++)
    if (b->slots[i].to) {
      b->slots[i].to->refs--;
      b->slots[i].to = NULL;
    }
}

static void set_ptr(Block *b, int64_t at, Block *to, int64_t off, Token *tok) {
  if (at % 8)
    fail(tok, "it stores an address in an object that is not aligned");
  if (!b->slots)
    b->slots = get_memory((b->size / 8 + 1) * sizeof(Slot));
  b->slots[at / 8] = (Slot){to, off};
  to->refs++;
}

static void enter(Block *b) {
  b->outer = b->var->eval;
  b->var->eval = b;
}

// The lifetime of the frame's objects ends. Their memory is used again unless
// an address of them is left.
static void leave_frame(Frame *f) {
  Block *keep = f->result.b;
  for (Block *b = f->vars; b; b = b->next) {
    if (b->var)
      b->var->eval = b->outer;
    forget_ptrs(b, 0, b->size);
  }
  for (Block *b = f->vars, *next; b; b = next) {
    next = b->next;
    if (b == keep || b->refs || b->size_class == 15) {
      b->is_dead = true;
    } else {
      b->next = run->spare[b->size_class];
      run->spare[b->size_class] = b;
    }
  }
  f->up = run->spare_frames;
  run->spare_frames = f;
}

static Block *static_block(Obj *var) {
  Block *b = get_memory(sizeof(Block));
  b->var = var;
  b->run = run;
  b->is_const = true;
  b->next = run->statics;
  run->statics = b;
  enter(b);
  if (var->is_function)
    return b;
  b->size = MAX(var->ty->size, 0);
  b->vtable = vtable_class(var);
  if (b->vtable)
    return b;
  bool is_string = var->init_data && var->ty->kind == TY_ARRAY && (var->is_string || !var->name[0]);
  if (var->is_constant || is_string || (var->tok && var->tok->kind == TK_STR)) {
    b->data = var->init_data ? var->init_data : get_memory(b->size + 1);
    for (Relocation *r = var->rel; r; r = r->next) {
      Obj *to = find_global_obj(*r->label);
      if (!to)
        fail(var->tok, "it uses an unknown object");
      set_ptr(b, r->offset, to->eval && ((Block *)to->eval)->run == run ? to->eval : static_block(to), r->addend, var->tok);
    }
  } else if (startswith(var->name, "_ZGR") && !var->init_data) {
    b->data = get_memory(b->size + 1);
    b->known = get_memory(b->size + 1);
    b->is_const = false;
  }
  return b;
}

static Block *block_of(Obj *var) {
  Block *b = var->eval;
  if (var->is_local && !var->is_constant) {
    if (b && b->frame == frame)
      return b;
    b = new_block_of(var, var->ty->size, var->tok);
    b->frame = frame;
    b->next = frame->vars;
    frame->vars = b;
    enter(b);
    return b;
  }
  return b && b->run == run ? b : static_block(var);
}

// A variable's name in the source.
static char *shown_name(Obj *var) {
  return var->tok && var->tok->kind == TK_IDENT ? xstrndup(var->tok->loc, var->tok->len) : var->name;
}

static void check_range(Block *b, int64_t at, int64_t size, Token *tok) {
  if (!b)
    fail(tok, "it dereferences a null pointer");
  if (b->is_dead)
    fail(tok, b->is_heap ? "it uses memory that was freed" : "it uses an object whose lifetime is over");
  if (!b->data)
    fail_with(tok, b->var && !b->var->is_function ? "the value of '%s' is not known" : "it reads a function", b->var ? shown_name(b->var) : NULL);
  if (at < 0 || at + size > b->size)
    fail(tok, "it uses memory outside of an object");
}

// Returns false for a constant of a function, which has its value already.
static bool check_write(Block *b, int64_t at, int64_t size, Token *tok) {
  bool has_value = b && b->is_const && b->var && b->var->is_local;
  if (b && b->is_const && !has_value)
    fail(tok, "it changes an object that is not its own");
  check_range(b, at, size, tok);
  if (has_value)
    return false;
  return b->is_changed = true;
}

static bool is_known(Block *b, int64_t at, int64_t size) {
  if (!b->known)
    return true;
  for (int64_t i = 0; i < size; i++)
    if (!b->known[at + i])
      return false;
  return true;
}

static noreturn void not_known(Block *b, Token *tok) {
  if (b->var && b->var->is_local && !b->is_changed && b->var->name[0])
    fail_with(tok, "the value of '%s' is not known", shown_name(b->var));
  fail(tok, "it reads an object without a value");
}

static Value int_value(int64_t v) {
  Value r;
  r.kind = V_INT;
  r.b = NULL;
  r.i = v;
  return r;
}

static Value fp_value(long double f) {
  Value r;
  r.kind = V_FP;
  r.is_quad = false;
  r.b = NULL;
  r.f = f;
  return r;
}

static bool is_quad_type(Type *ty) { return ty->kind == TY_LDOUBLE && target.long_double_is_quad; }

static __attribute__((noinline)) Value quad_value(unsigned __int128 bits, Type *ty) {
  Value r = fp_value(fp_of_quad_bits(bits, ty));
  r.is_quad = true;
  r.w = bits;
  return r;
}

static unsigned __int128 quad_of(Value *v) { return v->is_quad ? (unsigned __int128)v->w : quad_of_fp(v->f); }

static Value negated(Value v) {
  v.f = -v.f;
  if (v.is_quad)
    v.w ^= (__int128)((unsigned __int128)1 << 127);
  return v;
}

static Value place(ValueKind kind, Block *b, int64_t at) {
  Value r;
  r.kind = kind;
  r.b = b;
  r.i = at;
  return r;
}

static bool is_wide_type(Type *ty) {
  return ty->size == 16 && ty->kind == TY_INT128;
}

// An integer of the type.
static Value wide_value(__int128 v, Type *ty) {
  if (!is_wide_type(ty))
    return int_value(cut_int((int64_t)v, ty));
  Value r;
  r.kind = V_WIDE;
  r.b = NULL;
  r.w = v;
  return r;
}

static __int128 to_wide(Value v, Type *ty) {
  return v.kind == V_WIDE ? v.w : ty->is_unsigned || ty->kind == TY_PTR ? (__int128)(uint64_t)v.i : v.i;
}

static Value read_vtable(Block *b, int64_t at, Type *ty, Token *tok) {
  Obj *to;
  int64_t val;
  if (!vtable_entry(b->vtable, at, &to, &val))
    fail(tok, "it uses memory outside of an object");
  if (to)
    return place(V_PTR, block_of(to), 0);
  return int_value(val);
}

// The common case of read_at: an integer of an object that is all right.
static bool read_int(Block *b, int64_t at, Type *ty, int64_t *out) {
  if (!b || !b->data || b->is_dead || b->slots || at < 0 || at + ty->size > b->size || is_flonum(ty) || is_struct_or_union(ty) || ty->kind == TY_ARRAY)
    return false;
  char *p = b->data + at, *known = b->known ? b->known + at : NULL;
#define READ(S, U, ONES) { \
    U v; \
    if (known && (memcpy(&v, known, sizeof(v)), v != (U)ONES)) \
      return false; \
    memcpy(&v, p, sizeof(v)); \
    *out = ty->is_unsigned ? (int64_t)v : (int64_t)(S)v; \
    return true; \
  }
  switch (ty->size) {
  case 1: READ(int8_t, uint8_t, 1)
  case 2: READ(int16_t, uint16_t, 0x101)
  case 4: READ(int32_t, uint32_t, 0x1010101)
  case 8: READ(int64_t, uint64_t, 0x101010101010101)
  }
#undef READ
  return false;
}

static Value read_at(Block *b, int64_t at, Type *ty, Token *tok) {
  int64_t x;
  if (read_int(b, at, ty, &x))
    return place(ty->kind == TY_PTR ? V_PTR : V_INT, NULL, x);
  if (b && b->vtable)
    return read_vtable(b, at, ty, tok);
  int size = ty->size;
  if (ty->kind == TY_STRUCT || ty->kind == TY_UNION || ty->kind == TY_ARRAY) {
    if (ty->size)
      check_range(b, at, ty->size, tok);
    return place(V_OBJECT, b, at);
  }
  check_range(b, at, size, tok);
  if (size > 8 && ty->kind != TY_LDOUBLE && !is_wide_type(ty))
    fail_with(tok, "a value of the type '%s' is not supported", cxx_type_str(ty));
  if (!is_known(b, at, ty->kind == TY_LDOUBLE && size == 16 && !target.long_double_is_quad ? 10 : size))
    not_known(b, tok);
  if (b->slots)
    for (int64_t i = at / 8; i <= (at + size - 1) / 8; i++)
      if (b->slots[i].to) {
        if (at % 8 || size != 8)
          fail(tok, "it reads a part of an address");
        return place(V_PTR, b->slots[i].to, b->slots[i].off);
      }
  char *p = b->data + at;
  if (is_quad_type(ty)) {
    unsigned __int128 w;
    memcpy(&w, p, 16);
    return quad_value(w, ty);
  }
  if (is_flonum(ty))
    return fp_value(fp_at(ty, p));
  if (size == 16) {
    Value r;
    r.kind = V_WIDE;
    r.b = NULL;
    memcpy(&r.w, p, 16);
    return r;
  }
  uint64_t v = 0;
  for (int i = size - 1; i >= 0; i--)
    v = v << 8 | (uint8_t)p[i];
  if (size < 8 && !ty->is_unsigned && ty->kind != TY_BOOL && size && (v >> (size * 8 - 1) & 1))
    v |= ~0ULL << (size * 8);
  Value r = int_value(v);
  if (ty->kind == TY_PTR)
    r.kind = V_PTR;
  return r;
}

static void copy_bytes(Block *to, int64_t at, Block *from, int64_t off, int64_t size, Token *tok) {
  if (!size)
    return;
  if (!check_write(to, at, size, tok))
    return;
  check_range(from, off, size, tok);
  Slot *moved = NULL;
  int64_t first = off / 8, n = (off + size - 1) / 8 - first + 1;
  for (int64_t i = 0; from->slots && i < n; i++)
    if (from->slots[first + i].to) {
      int64_t p = (first + i) * 8;
      if (p < off || p + 8 > off + size || (off - at) % 8)
        fail(tok, "it copies a part of an address");
      if (!moved)
        moved = xcalloc(n, sizeof(Slot));
      moved[i] = from->slots[first + i];
    }
  memmove(to->data + at, from->data + off, size);
  if (from->known)
    memmove(to->known + at, from->known + off, size);
  else
    memset(to->known + at, 1, size);
  forget_ptrs(to, at, size);
  for (int64_t i = 0; moved && i < n; i++)
    if (moved[i].to)
      set_ptr(to, at + (first + i) * 8 - off, moved[i].to, moved[i].off, tok);
  free(moved);
}

static void write_at(Block *b, int64_t at, Type *ty, Value v, Token *tok) {
  int64_t size = ty->size;
  if (v.kind == V_OBJECT) {
    copy_bytes(b, at, v.b, v.i, size, tok);
    return;
  }
  if (!check_write(b, at, size, tok))
    return;
  if (b->slots)
    forget_ptrs(b, at, size);
  if (size == 4 && v.kind == V_INT && !is_flonum(ty)) {
    uint32_t x = v.i;
    memcpy(b->data + at, &x, 4);
    memset(b->known + at, 1, 4);
    return;
  }
  memset(b->known + at, 1, size);
  if (v.kind == V_FP) {
    if (!is_flonum(ty))
      fail(tok, "it uses a type that is not supported");
    if (is_quad_type(ty)) {
      unsigned __int128 w = quad_of(&v);
      memcpy(b->data + at, &w, 16);
      return;
    }
    char *saved = gbuf;
    gbuf = b->data;
    write_scalar(new_float_node(v.f, ty, NULL), ty, at);
    gbuf = saved;
    return;
  }
  if (v.kind == V_VOID || is_flonum(ty) || (size > 8 && v.kind != V_WIDE))
    fail(tok, "it uses a type that is not supported");
  if (v.kind == V_WIDE) {
    memcpy(b->data + at, &v.w, size);
    return;
  }
  if (v.b) {
    if (size != 8)
      fail(tok, "it stores a part of an address");
    memset(b->data + at, 0, size);
    set_ptr(b, at, v.b, v.i, tok);
    return;
  }
  char *p = b->data + at;
  for (int i = 0; i < size; i++)
    p[i] = (char)((uint64_t)v.i >> (8 * i));
}

//
// Expressions
//

// The object that a glvalue names.
static Value locate(Node *n) {
  switch (n->kind) {
  case ND_VAR:
    if (!n->var)
      break;
    return place(V_OBJECT, block_of(n->var), 0);
  case ND_MEMBER: {
    Value v = locate(n->lhs);
    v.i += n->member->offset;
    return v;
  }
  case ND_DEREF: {
    Value v = eval_node(n->lhs);
    if (!v.b)
      fail(n->tok, v.i ? "it dereferences an address that is a number" : "it dereferences a null pointer");
    v.kind = V_OBJECT;
    return v;
  }
  case ND_COMMA:
    eval_node(n->lhs);
    return locate(n->rhs);
  case ND_ASSIGN:
    eval_node(n);
    return locate(n->lhs);
  case ND_CAST:
    if (is_struct_or_union(n->ty))
      return locate(n->lhs);
    break;
  case ND_COND:
    return locate(truth_of(nx(n)->cond) ? nx(n)->then : nx(n)->els);
  case ND_FUNCALL:
  case ND_STMT_EXPR: {
    Value v = eval_node(n);
    if (v.kind != V_OBJECT)
      break;
    return v;
  }
  }
  fail(n->tok, "it is an expression that is not allowed there");
}

static bool truth_of(Node *n) {
  Value v = eval_node(n);
  switch (v.kind) {
  case V_INT: return v.i != 0;
  case V_WIDE: return v.w != 0;
  case V_FP: return v.f != 0;
  case V_PTR: return v.b || v.i;
  default: fail(n->tok, "it uses a type that is not supported");
  }
}

// Two functions of libm, which the compiler is not linked with.
static bool is_minus(long double x) {
  return x < 0 || (x == 0 && 1 / x < 0);
}

static long double absolute(long double x) {
  return is_minus(x) ? -x : x;
}

// Conversions of 128-bit integers, by halves: this compiler has them only for
// 64 bits.
static long double fp_of_wide(__int128 v, bool is_unsigned) {
  bool minus = v < 0 && !is_unsigned;
  unsigned __int128 u = minus ? -(unsigned __int128)v : (unsigned __int128)v;
  long double x = (long double)(uint64_t)(u >> 64) * 0x1p64L + (long double)(uint64_t)u;
  return minus ? -x : x;
}

static __int128 wide_of_fp(long double x) {
  bool minus = x < 0;
  x = absolute(x);
  uint64_t high = (uint64_t)(x / 0x1p64L);
  unsigned __int128 u = (unsigned __int128)high << 64 | (uint64_t)(x - (long double)high * 0x1p64L);
  return minus ? -(__int128)u : (__int128)u;
}

static Value convert_to(Value v, Type *from, Type *ty, Token *tok) {
  if (ty->kind == TY_VOID)
    return place(V_VOID, NULL, 0);
  if (v.kind == V_OBJECT || v.kind == V_VOID) {
    if (is_struct_or_union(ty))
      return v;
    fail(tok, "it uses a type that is not supported");
  }
  if (is_flonum(ty)) {
    if (v.b)
      fail(tok, "it converts an address");
    if (v.kind == V_FP && v.is_quad)
      return is_quad_type(ty) ? v : fp_value(fp_of_quad_bits(v.w, ty));
    long double x = v.kind == V_FP ? v.f
                    : v.kind == V_WIDE ? fp_of_wide(v.w, from->is_unsigned)
                    : from->is_unsigned ? (long double)(uint64_t)v.i : (long double)v.i;
    return fp_value(round_fp(x, ty));
  }
  if (ty->kind == TY_BOOL)
    return int_value(v.kind == V_FP ? v.f != 0 : v.kind == V_WIDE ? v.w != 0 : v.b || v.i);
  if (is_wide_type(ty)) {
    if (v.b || (v.kind == V_FP && !(absolute(v.f) < (ty->is_unsigned ? 0x1p128L : 0x1p127L))))
      fail(tok, "it converts a value that does not fit");
    return wide_value(v.kind == V_FP ? wide_of_fp(v.f) : to_wide(v, from), ty);
  }
  if (ty->size > 8 || ty->kind == TY_COMPLEX || ty->kind == TY_BITINT)
    fail_with(tok, "a value of the type '%s' is not supported", cxx_type_str(ty));
  if (v.kind == V_FP) {
    if (ty->kind == TY_PTR || !(v.f > -9.3e18L && v.f < 1.85e19L))
      fail(tok, "it converts a value that does not fit");
    int64_t i = v.f < 0 ? (int64_t)v.f : (int64_t)(uint64_t)v.f;
    if (cut_int(i, ty) != i)
      fail(tok, "it converts a value that does not fit");
    return int_value(i);
  }
  if (v.kind == V_WIDE)
    return int_value(cut_int((int64_t)v.w, ty));
  if (v.b) {
    if (ty->size != ty_uintptr->size)
      fail(tok, "it converts an address to a small integer");
    v.kind = V_PTR;
    return v;
  }
  if (ty->kind != TY_PTR)
    v.i = cut_int(v.i, ty);
  v.kind = ty->kind == TY_PTR ? V_PTR : V_INT;
  return v;
}

static __attribute__((noinline)) Value fp_binary(Node *n, Value a, Value b) {
  long double x = a.f, y = b.f, r;
  if (is_quad_type(n->lhs->ty) && (n->kind != ND_DIV || y != 0)) {
    if (n->kind != ND_ADD && n->kind != ND_SUB && n->kind != ND_MUL && n->kind != ND_DIV && n->kind != ND_EQ &&
        n->kind != ND_NE && n->kind != ND_LT && n->kind != ND_LE)
      fail(n->tok, "it uses a type that is not supported");
    unsigned __int128 q = quad_binary(n->kind, quad_of(&a), quad_of(&b));
    return is_flonum(n->ty) ? quad_value(q, n->ty) : int_value((int64_t)q);
  }
  switch (n->kind) {
  case ND_ADD: r = x + y; break;
  case ND_SUB: r = x - y; break;
  case ND_MUL: r = x * y; break;
  case ND_DIV:
    if (y == 0)
      fail(n->tok, "it divides by zero");
    r = x / y;
    break;
  case ND_EQ: return int_value(x == y);
  case ND_NE: return int_value(x != y);
  case ND_LT: return int_value(x < y);
  case ND_LE: return int_value(x <= y);
  default: fail(n->tok, "it uses a type that is not supported");
  }
  return fp_value(round_fp(r, n->ty));
}

static __attribute__((noinline)) Value ptr_binary(Node *n, Value a, Value b) {
  switch (n->kind) {
  case ND_ADD:
    if (a.b && b.b)
      break;
    if (b.b)
      a.b = b.b;
    a.i += b.i;
    a.kind = V_PTR;
    if (a.b->data && (a.i < 0 || a.i > a.b->size))
      fail(n->tok, "it makes an address outside of an object");
    return a;
  case ND_SUB:
    if (b.b) {
      if (a.b != b.b)
        fail(n->tok, "it subtracts addresses of different objects");
      return int_value(a.i - b.i);
    }
    a.i -= b.i;
    if (a.b->data && (a.i < 0 || a.i > a.b->size))
      fail(n->tok, "it makes an address outside of an object");
    return a;
  case ND_EQ:
  case ND_NE: {
    if (a.b && b.b && a.b != b.b && a.b->var && b.b->var && (a.b->var->is_weak || b.b->var->is_weak) &&
        (a.b->var->is_extern || b.b->var->is_extern))
      break;
    if ((!a.b || !b.b) && (a.b ? a.b : b.b)->var && (a.b ? a.b : b.b)->var->is_weak && (a.b ? a.b : b.b)->var->is_extern)
      break;
    bool eq = a.b == b.b && a.i == b.i;
    return int_value(eq == (n->kind == ND_EQ));
  }
  case ND_LT:
  case ND_LE:
    if (a.b != b.b)
      fail(n->tok, "it compares addresses of different objects");
    return int_value(n->kind == ND_LT ? a.i < b.i : a.i <= b.i);
  }
  fail(n->tok, "it calculates with an address");
}

// *r = x * y; true if that overflows.
static bool wide_mul_overflow(__int128 x, __int128 y, __int128 *r) {
  unsigned __int128 a = x < 0 ? -(unsigned __int128)x : (unsigned __int128)x;
  unsigned __int128 b = y < 0 ? -(unsigned __int128)y : (unsigned __int128)y;
  unsigned __int128 most = ((unsigned __int128)1 << 127) - ((x < 0) == (y < 0));
  *r = (unsigned __int128)x * (unsigned __int128)y;
  return a && b > most / a;
}

static __attribute__((noinline)) Value wide_binary(Node *n, Value a, Value b) {
  Type *ty = n->ty, *ot = n->lhs->ty;
  __int128 x = to_wide(a, ot), y = to_wide(b, n->rhs->ty), r = 0;
  unsigned __int128 ux = x, uy = y;
  bool u = ot->is_unsigned, bad = false;
  switch (n->kind) {
  case ND_ADD: r = ux + uy; bad = ((x ^ r) & (y ^ r)) < 0; break;
  case ND_SUB: r = ux - uy; bad = ((x ^ y) & (x ^ r)) < 0; break;
  case ND_MUL: bad = wide_mul_overflow(x, y, &r); break;
  case ND_DIV:
  case ND_MOD:
    if (!y)
      fail(n->tok, "it divides by zero");
    if (!u && y == -1) {
      r = n->kind == ND_DIV ? -ux : 0;
      bad = r && r == x;
      break;
    }
    r = n->kind == ND_DIV ? (u ? (__int128)(ux / uy) : x / y) : (u ? (__int128)(ux % uy) : x % y);
    break;
  case ND_BITAND: r = x & y; break;
  case ND_BITOR: r = x | y; break;
  case ND_BITXOR: r = x ^ y; break;
  case ND_SHL:
  case ND_SHR:
    if (y < 0 || y >= ty->size * 8)
      fail(n->tok, "it shifts by a count that is out of range");
    r = n->kind == ND_SHL ? (__int128)(ux << y) : u ? (__int128)(ux >> y) : x >> y;
    break;
  case ND_EQ: return int_value(x == y);
  case ND_NE: return int_value(x != y);
  case ND_LT: return int_value(u ? ux < uy : x < y);
  case ND_LE: return int_value(u ? ux <= uy : x <= y);
  default: fail(n->tok, "it uses a type that is not supported");
  }
  if (bad && !u)
    fail(n->tok, "a signed integer overflows");
  if (bad)
    r = n->kind == ND_ADD ? (__int128)(ux + uy) : n->kind == ND_SUB ? (__int128)(ux - uy) : (__int128)(ux * uy);
  return wide_value(r, ty);
}

static Value binary(Node *n) {
  Value a = eval_node(n->lhs), b = eval_node(n->rhs);
  Type *ty = n->ty, *ot = n->lhs->ty;
  if (a.kind == V_FP || b.kind == V_FP) {
    if (a.kind != b.kind)
      fail(n->tok, "it uses a type that is not supported");
    return fp_binary(n, a, b);
  }
  if (a.b || b.b) {
    if (a.kind == V_OBJECT || b.kind == V_OBJECT)
      fail(n->tok, "it uses a type that is not supported");
    return ptr_binary(n, a, b);
  }
  if (a.kind == V_WIDE || b.kind == V_WIDE)
    return wide_binary(n, a, b);
  if (a.kind == V_VOID || b.kind == V_VOID || ot->size > 8 || ty->size > 8)
    fail(n->tok, "it uses a type that is not supported");
  int64_t x = a.i, y = b.i, r;
  switch (n->kind) {
  case ND_EQ: return int_value(x == y);
  case ND_NE: return int_value(x != y);
  case ND_LT: return int_value(ot->is_unsigned || ot->kind == TY_PTR ? (uint64_t)x < (uint64_t)y : x < y);
  case ND_LE: return int_value(ot->is_unsigned || ot->kind == TY_PTR ? (uint64_t)x <= (uint64_t)y : x <= y);
  case ND_BITAND: return int_value(cut_int(x & y, ty));
  case ND_BITOR: return int_value(cut_int(x | y, ty));
  case ND_BITXOR: return int_value(cut_int(x ^ y, ty));
  case ND_SHL:
  case ND_SHR:
    if (y < 0 || y >= ty->size * 8)
      fail(n->tok, "it shifts by a count that is out of range");
    if (n->kind == ND_SHL) {
      if (!ty->is_unsigned && opt_cxx_version < 202002 &&
          (x < 0 || (x && (__int128)x << y > (((__int128)1 << (ty->size * 8)) - 1))))
        fail(n->tok, x < 0 ? "it shifts a negative value to the left" : "a signed integer overflows");
      return int_value(cut_int((int64_t)((uint64_t)x << y), ty));
    }
    return int_value(cut_int(ty->is_unsigned ? (int64_t)((ty->size == 4 ? (uint64_t)(uint32_t)x : (uint64_t)x) >> y) : x >> y, ty));
  }
  bool bad = false;
  if (ty->is_unsigned || ty->kind == TY_PTR) {
    uint64_t ux = x, uy = y;
    if ((n->kind == ND_DIV || n->kind == ND_MOD) && !uy)
      fail(n->tok, "it divides by zero");
    r = n->kind == ND_ADD ? ux + uy : n->kind == ND_SUB ? ux - uy : n->kind == ND_MUL ? ux * uy
        : n->kind == ND_DIV ? ux / uy : ux % uy;
  } else {
    switch (n->kind) {
    case ND_ADD: bad = __builtin_add_overflow(x, y, &r); break;
    case ND_SUB: bad = __builtin_sub_overflow(x, y, &r); break;
    case ND_MUL: bad = __builtin_mul_overflow(x, y, &r); break;
    default:
      if (!y)
        fail(n->tok, "it divides by zero");
      bad = y == -1 && (ty->size == 8 ? x == INT64_MIN : x == -((int64_t)1 << (ty->size * 8 - 1)));
      r = y == -1 ? (n->kind == ND_DIV ? (int64_t)-(uint64_t)x : 0) : n->kind == ND_DIV ? x / y : x % y;
    }
    if (bad || cut_int(r, ty) != r)
      fail(n->tok, "a signed integer overflows");
  }
  Value v = int_value(ty->kind == TY_PTR ? r : cut_int(r, ty));
  if (ty->kind == TY_PTR)
    v.kind = V_PTR;
  return v;
}

static uint64_t get_bits(Block *b, int64_t at, Member *m, Token *tok) {
  uint64_t v = 0;
  for (int i = 0; i < m->bit_width; i++) {
    int64_t bit = at * 8 + m->bit_offset + i;
    check_range(b, bit / 8, 1, tok);
    if (!is_known(b, bit / 8, 1))
      not_known(b, tok);
    v |= (uint64_t)(b->data[bit / 8] >> (bit % 8) & 1) << i;
  }
  if (!m->ty->is_unsigned && m->ty->kind != TY_BOOL && m->bit_width < 64 && (v >> (m->bit_width - 1) & 1))
    v |= ~0ULL << m->bit_width;
  return v;
}

static __attribute__((noinline)) Value builtin(Node *n) {
  if (n->builtin == BI_UNREACHABLE || n->builtin == BI_TRAP)
    fail(n->tok, "it gets to a place that is not reachable");
  if (n->builtin == BI_PREFETCH)
    return place(V_VOID, NULL, 0);
  Value a = n->lhs ? eval_node(n->lhs) : int_value(0);
  Value b = n->rhs ? eval_node(n->rhs) : int_value(0);
  if ((a.kind != V_INT && a.kind != V_WIDE) || (b.kind != V_INT && b.kind != V_WIDE))
    fail(n->tok, "it uses a type that is not supported");
  Type *ty = n->lhs ? n->lhs->ty : ty_int;
  int bits = ty->size * 8;
  uint64_t x = bits == 64 ? (uint64_t)a.i : (uint64_t)a.i & ((1ULL << bits) - 1);
  switch (n->builtin) {
  case BI_CLZ:
  case BI_CTZ:
    if (!x)
      fail(n->tok, "it counts the bits before the first one of zero");
    return int_value(n->builtin == BI_CTZ ? __builtin_ctzll(x) : __builtin_clzll(x) - (64 - bits));
  case BI_POPCOUNT: return int_value(__builtin_popcountll(x));
  case BI_PARITY: return int_value(__builtin_parityll(x));
  case BI_FFS: return int_value(__builtin_ffsll(x));
  case BI_CLRSB: return int_value(__builtin_clrsbll(a.i) - (64 - bits));
  case BI_BSWAP16: return int_value(__builtin_bswap16(x));
  case BI_BSWAP32: return int_value(__builtin_bswap32(x));
  case BI_BSWAP64: return int_value(__builtin_bswap64(x));
  case BI_UMULH: return int_value((uint64_t)((unsigned __int128)(uint64_t)a.i * (uint64_t)b.i >> 64));
  case BI_ADD_OVERFLOW:
  case BI_SUB_OVERFLOW:
  case BI_MUL_OVERFLOW: {
    Value p = eval_node(nx(n)->cond);
    Type *to = nx(n)->cond->ty->base;
    if (a.kind == V_WIDE || b.kind == V_WIDE || to->size > 8)
      fail(n->tok, "it uses a type that is not supported");
    __int128 v = to_wide(a, ty), w = to_wide(b, n->rhs->ty);
    __int128 r = n->builtin == BI_ADD_OVERFLOW ? v + w : n->builtin == BI_SUB_OVERFLOW ? v - w : 0;
    bool over = n->builtin == BI_MUL_OVERFLOW && wide_mul_overflow(v, w, &r);
    Value kept = int_value(cut_int((int64_t)r, to));
    over |= to_wide(kept, to) != r;
    if (!p.b)
      fail(n->tok, "it dereferences a null pointer");
    write_at(p.b, p.i, to, kept, n->tok);
    return int_value(over);
  }
  default:
    fail(n->tok, "it uses a built-in function that is not constant");
  }
}

//
// Functions
//

typedef enum {
  F_OTHER, F_MEMSET, F_MEMCPY, F_MEMCMP, F_STRLEN, F_STRCMP, F_STRNCMP, F_MEMCHR, F_STRCHR, F_FABS, F_COPYSIGN, F_ABS, F_SQRT, F_EMUTLS,
  F_DYNAMIC_CAST, F_THROW,
} LibFn;

static LibFn library_function(char *s) {
  static struct { char *name; LibFn id; } fns[] = {
    {"memset", F_MEMSET}, {"memcpy", F_MEMCPY}, {"memmove", F_MEMCPY}, {"memcmp", F_MEMCMP}, {"__builtin_memcmp", F_MEMCMP},
    {"strlen", F_STRLEN}, {"strcmp", F_STRCMP}, {"strncmp", F_STRNCMP}, {"memchr", F_MEMCHR}, {"strchr", F_STRCHR},
    {"fabs", F_FABS}, {"fabsf", F_FABS}, {"fabsl", F_FABS}, {"copysign", F_COPYSIGN}, {"copysignf", F_COPYSIGN},
    {"copysignl", F_COPYSIGN}, {"abs", F_ABS}, {"labs", F_ABS}, {"llabs", F_ABS}, {"sqrt", F_SQRT}, {"sqrtf", F_SQRT}, {"__emutls_get_address", F_EMUTLS}, {"__dynamic_cast", F_DYNAMIC_CAST},
    {"__cxa_allocate_exception", F_THROW}, {"__cxa_rethrow", F_THROW}, {"__cxa_bad_cast", F_THROW},
    {"__cxa_throw_bad_array_new_length", F_THROW},
  };
  for (int i = 0; i < (int)(sizeof(fns) / sizeof(*fns)); i++)
    if (!strcmp(fns[i].name, s))
      return fns[i].id;
  return F_OTHER;
}

static int byte_at(Value p, int64_t i, Token *tok) {
  check_range(p.b, p.i + i, 1, tok);
  if (!is_known(p.b, p.i + i, 1))
    not_known(p.b, tok);
  return (uint8_t)p.b->data[p.i + i];
}

// The square root of a double, as a number that rounds to the right double:
// the root of its digits as an integer, one bit more than a double has, with
// another bit for what is left. Without libm, which nothing else here needs.
static long double square_root(long double x) {
  if (x == 0 || x != x || x > DBL_MAX)
    return x;
  long double scale = 1;
  for (; x < 0x1p106L; x *= 4)
    scale /= 2;
  for (; x >= 0x1p108L; x /= 4)
    scale *= 2;
  unsigned __int128 v = wide_of_fp(x), r = 0;
  for (unsigned __int128 bit = (unsigned __int128)1 << 53; bit; bit >>= 1)
    if ((r | bit) * (r | bit) <= v)
      r |= bit;
  return ((long double)(uint64_t)(r * 2) + (r * r != v)) * scale / 2;
}

static Value library_call(LibFn id, Value *a, int k, Node *n) {
  Token *tok = n->tok;
  int count = id == F_MEMSET || id == F_MEMCPY || id == F_MEMCMP || id == F_STRNCMP || id == F_MEMCHR ? 3
              : id == F_STRLEN || id == F_FABS || id == F_ABS || id == F_SQRT || id == F_EMUTLS ? 1 : id == F_DYNAMIC_CAST ? 4 : 2;
  if (id == F_THROW)
    fail(tok, "it throws an exception");
  if (k != count)
    fail(tok, "it calls a function that is not constexpr");
  if (count == 3 && (a[2].kind != V_INT || a[2].i < 0))
    fail(tok, "it calls a function that is not constexpr");
  switch (id) {
  case F_MEMSET:
    if (!a[2].i)
      return a[0];
    if (!check_write(a[0].b, a[0].i, a[2].i, tok))
      return a[0];
    forget_ptrs(a[0].b, a[0].i, a[2].i);
    memset(a[0].b->data + a[0].i, a[1].i, a[2].i);
    memset(a[0].b->known + a[0].i, 1, a[2].i);
    return a[0];
  case F_MEMCPY:
    if (a[2].i)
      copy_bytes(a[0].b, a[0].i, a[1].b, a[1].i, a[2].i, tok);
    return a[0];
  case F_MEMCMP:
  case F_STRCMP:
  case F_STRNCMP:
    for (int64_t i = 0; id == F_STRCMP || i < a[2].i; i++) {
      int x = byte_at(a[0], i, tok), y = byte_at(a[1], i, tok);
      if (x != y)
        return int_value(x < y ? -1 : 1);
      if (id != F_MEMCMP && !x)
        break;
    }
    return int_value(0);
  case F_STRLEN: {
    int64_t i = 0;
    while (byte_at(a[0], i, tok))
      i++;
    return int_value(i);
  }
  case F_MEMCHR:
  case F_STRCHR:
    for (int64_t i = 0; id == F_STRCHR || i < a[2].i; i++) {
      int x = byte_at(a[0], i, tok);
      if (x == (uint8_t)a[1].i)
        return place(V_PTR, a[0].b, a[0].i + i);
      if (id == F_STRCHR && !x)
        break;
    }
    return place(V_PTR, NULL, 0);
  case F_FABS:
    return is_minus(a[0].f) ? negated(a[0]) : a[0];
  case F_ABS:
    if (a[0].i < 0 && cut_int(-(uint64_t)a[0].i, n->ty) < 0)
      fail(tok, "a signed integer overflows");
    return int_value(a[0].i < 0 ? -a[0].i : a[0].i);
  case F_SQRT:
    if (a[0].f < 0)
      fail(tok, "it calculates the square root of a negative number");
    if (n->ty->size > 8)
      fail(tok, "it calculates a square root of the type 'long double'");
    return fp_value(round_fp(square_root(a[0].f), n->ty));
  case F_COPYSIGN:
    return is_minus(a[0].f) == is_minus(a[1].f) ? a[0] : negated(a[0]);
  case F_EMUTLS:
    return a[0];
  case F_DYNAMIC_CAST: {
    // The vtable tells the class of the whole object and where this is in it.
    Value vptr = read_at(a[0].b, a[0].i, pointer_to(ty_void), tok);
    if (!vptr.b || !vptr.b->vtable || !a[1].b || !a[2].b)
      fail(tok, "it uses an object without a vtable");
    Value top = read_vtable(vptr.b, vptr.i - 2 * 8, ty_intptr, tok);
    int64_t at;
    if (!find_dynamic_cast(vptr.b->vtable, -top.i, a[1].b->var, a[2].b->var, &at))
      return place(V_PTR, NULL, 0);
    return place(V_PTR, a[0].b, a[0].i + top.i + at);
  }
  default:
    fail(tok, "it calls a function that is not constexpr");
  }
}

// operator new and operator delete of the global namespace, also those that
// the program replaces.
static Value memory_call(CxxFunc *fn, Value *a, int k, Node *n) {
  bool is_new = fn->name->op == T_NEW || fn->name->op == T_NEW_ARRAY;
  bool array = fn->name->op == T_NEW_ARRAY || fn->name->op == T_DELETE_ARRAY;
  if (is_new && k == 2 && a[1].kind == V_PTR && fn->params[1].ty->kind == TY_PTR && !is_ref(fn->params[1].ty))
    return a[1];                         // the memory is given
  if (opt_cxx_version < 202002)
    fail(n->tok, is_new ? "it uses new" : "it uses delete");
  if (is_new) {
    if (a[0].kind != V_INT)
      fail(n->tok, "it uses new with an unknown size");
    Block *b = new_block_of(NULL, a[0].i, n->tok);
    b->is_heap = true;
    b->is_array = array;
    if (!run->nheap++)
      run->heap_tok = n->tok;
    return place(V_PTR, b, 0);
  }
  if (!a[0].b && !a[0].i)
    return place(V_VOID, NULL, 0);
  Block *b = a[0].b;
  if (!b || !b->is_heap || a[0].i)
    fail(n->tok, "it deletes something that is not from new");
  if (b->is_dead)
    fail(n->tok, "it deletes an object twice");
  if (b->is_array != array)
    fail(n->tok, "it uses delete for an array, or delete[] for an object");
  forget_ptrs(b, 0, b->size);
  b->is_dead = true;
  run->nheap--;
  return place(V_VOID, NULL, 0);
}

static Obj *called_function(Node *n) {
  Node *f = n->lhs;
  if (f->kind == ND_ADDR)
    f = f->lhs;
  if (f->kind == ND_VAR && f->var && f->var->is_function)
    return f->var;
  Value v = eval_node(n->lhs);
  if (!v.b || v.i || !v.b->var || !v.b->var->is_function)
    fail(n->tok, v.b || v.i ? "it calls something that is not a function" : "it calls a null pointer");
  return v.b->var;
}

static __attribute__((noinline)) Value call(Node *n) {
  Obj *o = called_function(n);
  CxxFunc *fn = o->fn;
  int k = 0;
  for (Node *a = n->args; a; a = a->next)
    k++;
  Value small[8], *args = k <= 8 ? small : get_memory(k * sizeof(Value));
  k = 0;
  for (Node *a = n->args; a; a = a->next)
    args[k++] = eval_node(a);
  LibFn id = !fn || fn->is_extern_c ? library_function(o->name) : F_OTHER;
  if (id)
    return library_call(id, args, k, n);
  if (fn && !fn->cls && k && (fn->name->op == T_NEW || fn->name->op == T_NEW_ARRAY || fn->name->op == T_DELETE ||
                              fn->name->op == T_DELETE_ARRAY))
    return memory_call(fn, args, k, n);
  bool is_thunk = !fn && o->is_definition && o->body && !o->is_extern;
  if (!is_thunk) {
    if (!fn)
      fail_with(n->tok, "it calls '%s', which is not constexpr", o->name);
    if (!fn->is_defined && fn->in_template)
      complete_function(fn);
    if (!fn->is_constexpr && !(fn->is_dtor && (fn->is_implicit || fn->is_defaulted)))
      fail_with(n->tok, "it calls '%s', which is not constexpr", func_str(fn));
    if (!fn->is_defined)
      fail_with(n->tok, "it calls '%s', which is not defined yet", func_str(fn));
    ensure_body(fn);
  }
  if (run->calls >= MAX_CALLS)
    fail(n->tok, "the calls are nested too deeply");
  if (o->alias_target && !o->is_ifunc)
    o = find_global_obj(o->alias_target);
  if (!o || !o->body)
    fail_with(n->tok, "it calls '%s' before the end of its definition", fn ? func_str(fn) : "a function");
  Frame *f = run->spare_frames;
  if (f)
    run->spare_frames = f->up;
  else
    f = get_memory(sizeof(Frame));
  memset(f, 0, sizeof(Frame));
  f->up = frame;
  frame = run->frame = f;
  int i = 0;
  for (Obj *p = o->params; p; p = p->next, i++) {
    if (i >= k || args[i].kind == V_VOID)
      fail(n->tok, "it calls a function with other parameters");
    write_at(block_of(p), 0, p->ty, args[i], n->tok);
  }
  if (i < k && !o->ty->is_variadic)
    fail(n->tok, "it calls a function with other parameters");
  run->calls++;
  exec(o->body);
  run->calls--;
  if (f->jump)
    fail(n->tok, "it uses goto");
  Value result = f->result;
  if (n->ty->kind != TY_VOID && !f->returning)
    fail_with(n->tok, "'%s' ends without a value", fn ? func_str(fn) : o->name);
  Frame *up = f->up;
  leave_frame(f);
  frame = run->frame = up;
  if (n->ty->kind == TY_VOID)
    return place(V_VOID, NULL, 0);
  if (result.kind == V_OBJECT) {         // lives as long as the caller
    result.b->is_dead = false;
    result.b->next = frame->vars;
    frame->vars = result.b;
  }
  return result;
}

static bool is_plain_int(Type *ty) {
  return ty->kind == TY_INT || ty->kind == TY_LONG || ty->kind == TY_CHAR || ty->kind == TY_SHORT;
}

// The kinds that loops consist of come first, without the large frame that the
// others need.
static Value eval_node(Node *n) {
  if (++run->steps > MAX_STEPS)
    fail(n->tok, "it takes too long");
  Type *ty = n->ty;
  int64_t x;
  switch (n->kind) {
  case ND_NUM:
    if (is_plain_int(ty) && !nx(n)->wide)
      return int_value(n->val);
    break;
  case ND_VAR:
    if (n->var && n->var->is_local && !n->var->cval && !ty->is_volatile && is_plain_int(ty) &&
        read_int(block_of(n->var), 0, ty, &x))
      return int_value(x);
    break;
  case ND_DEREF:
    if (!ty->is_volatile && is_plain_int(ty)) {
      Value v = eval_node(n->lhs);
      if (!v.b)
        fail(n->tok, v.i ? "it dereferences an address that is a number" : "it dereferences a null pointer");
      return read_at(v.b, v.i, ty, n->tok);
    }
    break;
  case ND_COMMA:
    eval_node(n->lhs);
    return eval_node(n->rhs);
  case ND_CAST:
    if (is_plain_int(ty) && is_plain_int(n->lhs->ty))
      return int_value(cut_int(eval_node(n->lhs).i, ty));
    break;
  case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD: case ND_BITAND: case ND_BITOR: case ND_BITXOR:
  case ND_SHL: case ND_SHR: case ND_EQ: case ND_NE: case ND_LT: case ND_LE:
    return binary(n);
  }
  return eval_other(n);
}

static Value eval_other(Node *n) {
  Type *ty = n->ty;
  switch (n->kind) {
  case ND_NULL_EXPR:
    return place(V_VOID, NULL, 0);
  case ND_NUM:
    if (is_flonum(ty))
      return is_quad_type(ty) ? quad_value(quad_of_number(n), ty) : fp_value(nx(n)->fval);
    if (is_wide_type(ty) && !nx(n)->wide)
      return wide_value(ty->is_unsigned ? (__int128)(uint64_t)n->val : n->val, ty);
    if (nx(n)->wide || ty->size > 8)
      fail_with(n->tok, "a value of the type '%s' is not supported", cxx_type_str(ty));
    return place(ty->kind == TY_PTR ? V_PTR : V_INT, NULL, n->val);
  case ND_VAR:
    if (n->var && n->var->cval)
      return eval_node(n->var->cval);
    if (n->var && n->var == evaluated_flag)
      return int_value(run->is_manifest);
    /* fallthrough */
  case ND_DEREF: {
    if (ty->is_volatile)
      fail(n->tok, "it reads a volatile object");
    Value v = n->kind == ND_VAR && n->var ? place(V_OBJECT, block_of(n->var), 0) : locate(n);
    if (ty->kind == TY_FUNC)
      return place(V_PTR, v.b, v.i);
    return read_at(v.b, v.i, ty, n->tok);
  }
  case ND_MEMBER: {
    if (ty->is_volatile)
      fail(n->tok, "it reads a volatile object");
    Value v = locate(n);
    if (n->member->is_bitfield)
      return int_value(get_bits(v.b, v.i, n->member, n->tok));
    return read_at(v.b, v.i, ty, n->tok);
  }
  case ND_ADDR: {
    Node *e = n->lhs;
    if (e->kind == ND_DEREF)             // also of a null pointer
      return eval_node(e->lhs);
    Value v = locate(e);
    v.kind = V_PTR;
    return v;
  }
  case ND_ASSIGN: {
    Value v = eval_node(n->rhs);
    Value to = locate(n->lhs);
    if (n->lhs->kind == ND_MEMBER && n->lhs->member->is_bitfield) {
      Member *m = n->lhs->member;
      if (v.kind != V_INT)
        fail(n->tok, "it uses a type that is not supported");
      int64_t first = to.i * 8 + m->bit_offset;
      if (!check_write(to.b, first / 8, (first + m->bit_width - 1) / 8 - first / 8 + 1, n->tok))
        return v;
      put_bits(to.b->data, first, m->bit_width, v.i);
      for (int i = 0; i < m->bit_width; i++)
        to.b->known[(first + i) / 8] = 1;
      return int_value(get_bits(to.b, to.i, m, n->tok));
    }
    write_at(to.b, to.i, n->lhs->ty, v, n->tok);
    return v;
  }
  case ND_COND:
    return eval_node(truth_of(nx(n)->cond) ? nx(n)->then : nx(n)->els);
  case ND_NOT:
    return int_value(!truth_of(n->lhs));
  case ND_LOGAND:
    return int_value(truth_of(n->lhs) && truth_of(n->rhs));
  case ND_LOGOR:
    return int_value(truth_of(n->lhs) || truth_of(n->rhs));
  case ND_NEG:
  case ND_BITNOT: {
    Value v = eval_node(n->lhs);
    if (v.kind == V_FP)
      return negated(v);
    if (v.kind == V_WIDE) {
      if (n->kind == ND_NEG && !ty->is_unsigned && v.w < 0 && (__int128)-(unsigned __int128)v.w == v.w)
        fail(n->tok, "a signed integer overflows");
      return wide_value(n->kind == ND_NEG ? (__int128)-(unsigned __int128)v.w : ~v.w, ty);
    }
    if (v.kind != V_INT || ty->size > 8)
      fail(n->tok, "it uses a type that is not supported");
    int64_t r = cut_int(n->kind == ND_NEG ? (int64_t)-(uint64_t)v.i : ~v.i, ty);
    if (n->kind == ND_NEG && !ty->is_unsigned && v.i < 0 && r < 0)
      fail(n->tok, "a signed integer overflows");
    return int_value(r);
  }
  case ND_CAST:
    if (ty->kind == TY_VOID) {
      eval_node(n->lhs);
      return place(V_VOID, NULL, 0);
    }
    return convert_to(eval_node(n->lhs), n->lhs->ty, ty, n->tok);
  case ND_MEMZERO: {
    Block *b = block_of(n->var);
    if (!check_write(b, 0, b->size, n->tok))
      return place(V_VOID, NULL, 0);
    forget_ptrs(b, 0, b->size);
    memset(b->data, 0, b->size);
    memset(b->known, 1, b->size);
    return place(V_VOID, NULL, 0);
  }
  case ND_STMT_EXPR: {
    Value v = place(V_VOID, NULL, 0);
    for (Node *s = n->body->body; s; s = s->next) {
      if (!s->next && s->kind == ND_EXPR_STMT)
        v = eval_node(s->lhs);
      else
        exec(s);
      if (frame->returning || frame->jump)
        fail(n->tok, "it jumps out of an expression");
    }
    return v;
  }
  case ND_FUNCALL:
    return call(n);
  case ND_BUILTIN:
    return builtin(n);
  default:
    fail(n->tok, "it is an expression that is not allowed there");
  }
}

//
// Statements
//

static bool stopped(void) {
  return frame->returning || frame->jump;
}

// Whether a jump on its way ends at the label.
static bool arrives(char *label) {
  if (frame->jump && label && !strcmp(frame->jump, label)) {
    frame->jump = NULL;
    return true;
  }
  return false;
}

static void exec_list(Node *first) {
  for (Node *s = first; s;) {
    exec(s);
    s = s->next;
    if (frame->returning)
      return;
    if (frame->jump) {                   // to a label of this block?
      for (s = first; s; s = s->next)
        if (s->kind == ND_LABEL && arrives(nx(s)->unique_label))
          break;
      if (!s)
        return;
    }
  }
}

static void exec(Node *n) {
  if (++run->steps > MAX_STEPS)
    fail(n->tok, "it takes too long");
  switch (n->kind) {
  case ND_NULL_EXPR:
    return;
  case ND_BLOCK:
    exec_list(n->body);
    return;
  case ND_TRY:
    exec(nx(n)->then);
    return;
  case ND_EXPR_STMT:
    if (!frame->seek)
      eval_node(n->lhs);
    return;
  case ND_IF:
    if (nx(n)->init && run->is_manifest) {      // if consteval
      exec(nx(n)->init);
    } else if (frame->seek) {
      exec(nx(n)->then);
      if (nx(n)->els && frame->seek)
        exec(nx(n)->els);
    } else if (truth_of(nx(n)->cond)) {
      exec(nx(n)->then);
    } else if (nx(n)->els) {
      exec(nx(n)->els);
    }
    return;
  case ND_FOR:
    if (nx(n)->init && !frame->seek)
      exec(nx(n)->init);
    for (;;) {
      if (!frame->seek && nx(n)->cond && !truth_of(nx(n)->cond))
        return;
      exec(nx(n)->then);
      if (frame->seek)
        return;
      if (stopped()) {
        if (arrives(nx(n)->brk_label))
          return;
        arrives(nx(n)->cont_label);
        if (stopped())
          return;
      }
      if (nx(n)->inc)
        eval_node(nx(n)->inc);
    }
  case ND_DO:
    do {
      exec(nx(n)->then);
      if (frame->seek || arrives(nx(n)->brk_label))
        return;
      arrives(nx(n)->cont_label);
      if (stopped())
        return;
    } while (truth_of(nx(n)->cond));
    return;
  case ND_SWITCH: {
    if (frame->seek)
      return;
    Value v = eval_node(nx(n)->cond);
    if (v.kind != V_INT)
      fail(n->tok, "it uses a type that is not supported");
    Node *to = nx(n)->default_case;
    bool u = nx(n)->cond->ty->is_unsigned;
    for (Node *c = nx(n)->case_next; c; c = nx(c)->case_next)
      if (u ? (uint64_t)v.i >= (uint64_t)nx(c)->begin && (uint64_t)v.i <= (uint64_t)nx(c)->end : v.i >= nx(c)->begin && v.i <= nx(c)->end)
        to = c;
    if (!to)
      return;
    frame->seek = to;
    exec(nx(n)->then);
    if (frame->seek)
      fail(n->tok, "it jumps into a statement");
    arrives(nx(n)->brk_label);
    return;
  }
  case ND_CASE:
    if (frame->seek == n)
      frame->seek = NULL;
    if (n->lhs)
      exec(n->lhs);
    return;
  case ND_LABEL:
    if (n->lhs)
      exec(n->lhs);
    return;
  case ND_GOTO:
    if (!frame->seek) {
      if (!nx(n)->unique_label)
        fail(n->tok, "it uses goto");
      frame->jump = nx(n)->unique_label;
    }
    return;
  case ND_RETURN:
    if (frame->seek)
      return;
    if (n->lhs) {
      Value v = eval_node(n->lhs);
      if (v.kind == V_OBJECT) {        // the object may be one of the function's
        Block *b = new_block_of(NULL, n->lhs->ty->size, n->tok);
        if (b->size)
          copy_bytes(b, 0, v.b, v.i, b->size, n->tok);
        v.b = b;
        v.i = 0;
      }
      frame->result = v;
    }
    frame->returning = true;
    return;
  default:
    fail(n->tok, "it has a statement that is not allowed there");
  }
}

//
// Entry points
//

// What __builtin_is_constant_evaluated() reads: 0 when the program runs.
Node *is_constant_evaluated(Token *tok) {
  if (!evaluated_flag) {
    evaluated_flag = new_obj("__constant_evaluated", cv_type(ty_bool, true, false), tok);
    evaluated_flag->is_static = evaluated_flag->emit_on_use = true;
    add_global(evaluated_flag);
  }
  return set_cat(var_node(evaluated_flag, tok), CAT_PRVALUE);
}

// Tells why the last evaluation failed, for the end of a message.
char *const_failure(Token *at) {
  if (!why)
    return "";
  char *msg = why_arg ? format(why, why_arg) : why;
  if (why_tok && at && why_tok->line_no != at->line_no)
    return format(": %s (line %d)", msg, why_tok->line_no);
  return format(": %s", msg);
}

static void begin_run(Run *r, bool is_manifest) {
  memset(r, 0, offsetof(Run, state));
  r->outer = run;
  r->chunk = chunk;
  r->used = chunk ? chunk->used : 0;
  r->is_manifest = is_manifest;
  save_state(&r->state);
  run = r;
  why = why_arg = NULL;
  frame = r->frame = get_memory(sizeof(Frame));
}

static void end_run(Run *r) {
  for (Frame *f = r->frame; f; f = f->up)
    for (Block *b = f->vars; b; b = b->next)
      if (b->var)
        b->var->eval = b->outer;
  for (Block *b = r->statics; b; b = b->next)
    b->var->eval = b->outer;
  while (chunk != r->chunk) {
    Chunk *next = chunk->next;
    free(chunk);
    chunk = next;
  }
  if (chunk)
    chunk->used = r->used;
  run = r->outer;
  frame = run ? run->frame : NULL;
  restore_state(&r->state);
}

void *constant_run(void) { return run; }

void end_constant_runs(void *until) {
  while (run && run != until)
    end_run(run);
}

static bool is_static_block(Block *b) {
  return b->var && !b->var->is_local && !b->var->is_tls;
}

static void check_heap(void) {
  if (run->nheap)
    fail(run->heap_tok, "it does not free the memory that it gets from new");
}

// The temporaries that a call has made and that nothing needs afterwards.
static void forget_temps(void) {
  for (Block *b = frame->vars; b; b = b->next)
    for (Temp **t = &cx.temps; *t && b->var && b->is_changed;)
      if ((*t)->var == b->var)
        *t = (*t)->up;
      else
        t = &(*t)->up;
}

static Node *new_op(NodeKind kind, Node *a, Node *b, Type *ty) {
  Node *n = new_node(kind, a->tok);
  n->lhs = a;
  n->rhs = b;
  n->ty = ty;
  return n;
}

static Node *value_node(Value v, Type *ty, Token *tok) {
  ty = uncv(ty);
  if (v.kind == V_FP)
    return v.is_quad && is_quad_type(ty) ? quad_node(v.w, ty, tok) : new_float_node(v.f, ty, tok);
  if (v.kind == V_WIDE) {
    Node *hi = cast(num((int64_t)(v.w >> 64), ty_llong, tok), ty);
    return new_op(ND_BITOR, new_op(ND_SHL, hi, num(64, ty_int, tok), ty), cast(num((int64_t)v.w, ty_ullong, tok), ty), ty);
  }
  if (!v.b)
    return num(ty->kind == TY_PTR || ty->mclass ? v.i : cut_int(v.i, ty), ty, tok);
  Node *n = new_node(ND_ADDR, tok);
  n->lhs = new_node(ND_VAR, tok);
  n->lhs->var = v.b->var;
  n->lhs->ty = v.b->var->ty;
  n->ty = ty;
  if (v.i)
    n = new_op(ND_ADD, n, num(v.i, ty_intptr, tok), ty);
  return n;
}

static bool scalar_value(Node *n, Node **out, bool is_manifest, bool is_call) {
  Run r;
  begin_run(&r, is_manifest);
  bool ok = false;
  if (!setjmp(r.jb)) {
    Value v = eval_node(n);
    if (n->ty->kind == TY_VOID) {
      check_heap();
      *out = NULL;
    } else {
      if (v.kind == V_VOID || v.kind == V_OBJECT)
        fail(n->tok, "it has no value");
      if (v.b && !is_static_block(v.b))
        fail(n->tok, "it is the address of an object that does not last");
      check_heap();
      Node *res = value_node(v, n->ty, n->tok);
      if (v.b && !cx.uneval && cur_ref_owner)
        add_ref(v.b->var);
      *out = res;
    }
    if (is_call)
      forget_temps();
    ok = true;
  }
  Temp *temps = cx.temps;
  end_run(&r);
  if (ok && is_call)
    cx.temps = temps;
  return ok;
}

// The value of a scalar expression, which is left as it is.
bool const_value(Node *n, Node **out) {
  if (n->kind == ND_NUM) {
    *out = n;
    return true;
  }
  why = NULL;
  if (n->kind == ND_CXX_SET || n->kind == ND_CXX_LIST || n->kind == ND_CXX_PRV || is_struct_or_union(n->ty) ||
      n->ty->kind == TY_VOID)
    return false;
  return scalar_value(n, out, cx.const_ctx > 0, false);
}

int64_t const_int(Node *n, char *what) {
  Node *v;
  why = NULL;
  if (n->kind == ND_NUM)
    v = n;
  else if (!scalar_value(has_destroyed_temps() ? full_expr_value(n) : n, &v, true, false) || v->kind != ND_NUM ||
           is_flonum(v->ty))
    error_tok(n->tok, "%s is not an integer constant%s", what, const_failure(n->tok));
  return v->val;
}

// Writes the object's bytes into its Obj.
static void store_block(Block *b) {
  Obj *o = b->var;
  Relocation head = {0}, *last = &head;
  for (int64_t i = 0; b->slots && i < b->size / 8; i++) {
    Slot *p = &b->slots[i];
    if (!p->to)
      continue;
    Relocation *r = xcalloc(1, sizeof(Relocation));
    r->offset = i * 8;
    r->label = &p->to->var->name;
    r->addend = p->off;
    last = last->next = r;
    strarray_push(&o->refs, p->to->var->name);
  }
  o->init_data = xcalloc(1, b->size + 1);
  memcpy(o->init_data, b->data, b->size);
  o->rel = head.next;
  o->is_constant = true;
}

static void check_block(Block *b) {
  for (int64_t i = 0; b->slots && i < b->size / 8; i++)
    if (b->slots[i].to && !is_static_block(b->slots[i].to))
      fail(b->var->tok, "it has the address of an object that does not last");
}

// The parts of a C constant that the interpreter does not know: complex
// numbers, vectors and _BitInt.
static bool c_constant(Obj *var, Type *ty, Node *init) {
  if (!init || init->kind != ND_ASSIGN || init->lhs->kind != ND_VAR || init->lhs->var != var ||
      (ty->kind != TY_COMPLEX && ty->kind != TY_BITINT && ty->kind != TY_VECTOR) || !is_const_node(init->rhs))
    return false;
  char *saved = gbuf;
  gbuf = xcalloc(1, ty->size);
  write_scalar(init->rhs, uncv(ty), 0);
  var->init_data = gbuf;
  gbuf = saved;
  return true;
}

static bool object_value(Obj *var, Type *ty, Node *init, bool is_call) {
  Run r;
  begin_run(&r, true);
  Node *volatile value = NULL;
  volatile bool ok = false;
  if (!setjmp(r.jb)) {
    Block *b = new_block_of(var, ty->size, var->tok);
    enter(b);
    if (var->is_local) {
      b->frame = frame;
      frame->vars = b;
    } else {
      r.statics = b;
    }
    eval_node(init);
    check_heap();
    check_block(b);
    for (Block *g = r.statics; g; g = g->next)
      if (g->is_changed)
        check_block(g);
    ok = true;
    if ((is_numeric(ty) || ty->kind == TY_PTR) && (ty->size <= 8 || ty->kind == TY_LDOUBLE))
      value = value_node(read_at(b, 0, uncv(ty), var->tok), ty, var->tok);
    if (!var->is_local && cur_ref_owner == var)
      var->refs.len = 0;                 // of functions that have done their work
    store_block(b);
    for (Block *g = r.statics; g; g = g->next)
      if (g->is_changed && g != b)
        store_block(g);
    if (is_call)
      forget_temps();
  }
  Temp *temps = cx.temps;
  end_run(&r);
  if (ok && is_call)
    cx.temps = temps;
  if (ok && value)
    var->cval = value;
  return ok;
}

// Runs init, which initializes var, and leaves the object's bytes in it.
// Returns false if it is not constant.
bool const_object(Obj *var, Type *ty, Node *init) {
  why = NULL;
  if (!init) {
    if (is_const_type(ty) && !is_class(elem_type(ty)))
      var->is_constant = true;
    return true;
  }
  if (c_constant(var, ty, init))
    return true;
  return ty->size >= 0 && object_value(var, ty, init, false);
}

// The value of a call of a consteval function: a call of a class, or a
// constructor's, initializes the object var instead.
bool const_call(Node *call, Obj *var, Node **out) {
  if (var)
    return object_value(var, var->ty, call, true);
  return scalar_value(call, out, true, true);
}
