// asm.c - the core of the built-in assembler: statements, symbols,
// expressions, sections, macros and directives. The instruction encoders are
// asm_x86_64.c and asm_arm64.c, see asm.h.
//
// Text goes through three steps, once for each call of asm_text and
// asm_statement:
//   1. Statements are read one after the other. Bytes are collected in
//      fragments: known bytes, then at most one part whose size is not known
//      yet (a jump, an alignment, a LEB128 number). Places that hold the value
//      of an expression are fixups.
//   2. layout() gives every fragment its address. Jumps start out short and
//      grow until each reaches its target.
//   3. The bytes go to the ObjSections and the fixups are applied or become
//      relocations. What refers to undefined symbols waits for asm_finish.
#include "asm.h"
#include <setjmp.h>

typedef struct Frag Frag;
typedef struct Sub Sub;
typedef struct Sec Sec;
typedef struct Src Src;
typedef struct Expr Expr;

// Where something was written, for messages.
typedef struct {
  char *file;
  int line;
  char *text;      // the line in the source, ends in '\n' or '\0'
  Token *tok;      // the asm statement in C, or NULL
  Src *src;        // the macro it comes from, or NULL
} Loc;

typedef enum { FR_NONE, FR_ALIGN, FR_ORG, FR_FILL, FR_JUMP, FR_LEB } FragKind;

struct Frag {
  Frag *next;
  Sec *sec;
  uint64_t start, len;   // the known bytes, in the buffer of the subsection
  uint64_t addr;         // offset in the section
  int pass, region;      // see layout
  uint32_t run;          // fragments of one run have a known distance; 0: addr is final
  uint64_t run_off;      // offset in the run
  // The part after the known bytes
  FragKind kind;
  uint64_t size;
  AsmExpr e;             // target, count, number
  uint64_t align, max, fill;
  int fill_size;         // of the value; 0: nops
  bool is_signed;        // FR_LEB
  bool big;              // FR_JUMP: the long form; FR_ORG: goes backwards
  bool lead;             // FR_ALIGN with nops after data: the first is one byte
  uint8_t nsmall, nbig;
  uint8_t bytes[24];     // FR_JUMP: small form at 0, big form at 8
  int reloc;
  Loc loc;
};

// A section is laid out as its subsections one after the other.
struct Sub {
  Sub *next;
  int num;
  ByteBuf buf;
  Frag *first, *last;
};

struct Sec {
  ObjSection *obj;
  Frag *base;            // at address 0: symbols that others defined in this section
  Sub *subs;             // with contents since the last layout
  ObjSymbol *sym;        // the section symbol
  bool touched;
  bool after_data;       // no instruction since the last data (as gas: see asm_align)
};

typedef enum { SY_UNDEF, SY_LABEL, SY_CONST, SY_EXPR, SY_GOTO } SymKind;

typedef struct {
  char *name;
  bool is_default;
} Version;

struct AsmSym {
  char *name;            // NULL: temporary
  SymKind kind;
  Frag *frag;            // SY_LABEL: at this offset in the known bytes
  uint64_t off;
  int64_t val;           // SY_CONST
  Expr *expr;            // SY_EXPR
  bool is_set;           // by .set, which may be repeated
  bool foreign;          // defined by the compiler, not by assembly
  bool busy;             // being evaluated
  bool used;             // something refers to it
  bool has_size, tls;
  bool weakref;          // a .weakref name refers to it
  AsmSym *alias_of;      // .set to this label: has its type and size
  int bind;              // SymBind, -1: not given
  int type, vis;         // SymType and SymVis, -1: not given
  AsmExpr size;
  bool local;            // .local, which matters for .comm
  bool group;            // the signature of a section group
  bool common;           // .comm
  Version versions[2];   // .symver
  int nversions;
  uint64_t csize, calign;
  ObjSymbol *obj;
  Loc loc;               // of the definition
};

// An expression whose value is not known yet and is no sym - sub + add.
struct Expr {
  int op;                // 0: leaf
  AsmExpr leaf;
  Expr *l, *r;
  Loc loc;
};

typedef struct {
  Frag *frag;
  uint64_t off;          // in the known bytes of the fragment (jumps: may be past them)
  int reloc;
  AsmExpr e;
  Loc loc;
  bool jump;             // by asm_jump
} Fixup;

typedef struct {
  Fixup *data;
  int len, cap;
} Fixups;

// Source text being read: the file, or below it the expansion of a macro.
struct Src {
  Src *up;
  char *p;
  char *line_start;
  char *file;
  int line;
  Token *tok;
  char *what;            // name of the macro, or NULL
  Loc from;              // where it was used
  bool is_macro;         // .exitm leaves it
  int nconds;            // open conditionals when it began
};

typedef struct {
  char *name, *def;
  bool req, vararg;
} Param;

typedef struct {
  char *name;
  Param *params;
  int nparams;
  char *body;
  char *file;
  int line;
} Macro;

typedef struct {
  bool active;           // statements are assembled
  bool taken;            // a branch was
  bool outer;            // the surrounding text is active
  bool in_else;
  Loc loc;
} Cond;

// A numeric label
typedef struct {
  uint64_t num;
  AsmSym *back, *fwd;
} NumLabel;

typedef struct {
  Sec *sec;
  int sub;
} Place;

struct Asm {
  ObjFile *obj;
  const AsmTarget *target;
  Loc loc;               // of the current statement
  Src *src;
  ByteBuf line;          // the current statement without comments
  Place cur, prev;
  Place text_cur;        // where asm_text goes on
  Place *stack;          // .pushsection: pairs of cur and prev
  int nstack, cap_stack;
  Sub *sub;              // of cur, NULL: not looked up yet
  Sec **touched;
  int ntouched, cap_touched;
  uint32_t nruns;
  uint64_t insn_off;     // of the current instruction in the last fragment
  Fixups fix, pend;
  HashMap syms;
  AsmSym **order;        // the named ones, in order of appearance
  int nsyms, cap_syms;
  AsmSym **later;        // .set to a symbol that was not defined yet
  int nlater;
  NumLabel *nums;
  int nnums, cap_nums;
  HashMap macros;
  long nexpand;          // "\@"
  Cond *conds;
  int nconds, cap_conds;
  AsmLabels *labels;
  bool ended;            // .end
  bool reading;          // an error does not end the program yet
  int nerrors;
  jmp_buf next_stmt;     // where it goes on
  bool altmacro;
  bool in_proc;          // .cfi_startproc
  char *def_name;        // .def ... .endef
};

// The assembler at work, and whether layout() has given the addresses.
static Asm *cur_as;
static bool laid_out;

static void parse_stmt(Asm *as, char *p);

//
// Messages
//

static char *line_text(char *p) {
  size_t n = p ? strcspn(p, "\n") : 0;
  while (n && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\r'))
    n--;
  return n ? xstrndup(p, n) : "";
}

static void report(Loc *l, char *kind, char *msg) {
  char *text = line_text(l->text);
  if (l->tok) {
    char *t = text + strspn(text, " \t");
    if (*t)
      msg = format("%s, in \"%s\"", msg, t);
    if (!strcmp(kind, "error"))
      error_tok(l->tok, "%s", msg);
    warn_tok(l->tok, "%s", msg);
    return;
  }
  fprintf(stderr, "%s:%d: %s: %s\n", l->file, l->line, kind, msg);
  if (*text)
    fprintf(stderr, "%s\n", text);
  for (Src *s = l->src; s && s->up; s = s->up)
    fprintf(stderr, "%s:%d: note: in the expansion of %s\n", s->from.file, s->from.line, s->what);
}

static char *vformat(char *fmt, va_list ap) {
  char buf[1000];
  vsnprintf(buf, sizeof(buf), fmt, ap);
  return format("%s", buf);
}

noreturn void asm_error(Asm *as, char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  char *msg = vformat(fmt, ap);
  va_end(ap);
  if (!as)
    as = cur_as;
  report(&as->loc, "error", msg);
  if (as->reading && ++as->nerrors < 1000)
    longjmp(as->next_stmt, 1);
  exit(1);
}

void asm_warn(Asm *as, char *fmt, ...) {
  if (opt_quiet_warnings)
    return;
  va_list ap;
  va_start(ap, fmt);
  char *msg = vformat(fmt, ap);
  va_end(ap);
  report(&(as ? as : cur_as)->loc, "warning", msg);
}

//
// Sections and fragments
//

static Sec *sec_of(ObjSection *obj) {
  if (!obj->asm_data) {
    Sec *s = xcalloc(1, sizeof(Sec));
    s->obj = obj;
    s->base = xcalloc(1, sizeof(Frag));
    s->base->sec = s;
    obj->asm_data = s;
  }
  return obj->asm_data;
}

static Frag *new_frag(Asm *as, Sub *sub, bool same_run) {
  Frag *f = xcalloc(1, sizeof(Frag));
  f->sec = as->cur.sec;
  f->start = sub->buf.len;
  if (same_run) {
    f->run = sub->last->run;
    f->run_off = sub->last->run_off + sub->last->len + sub->last->size;
  } else {
    f->run = ++as->nruns;
  }
  if (sub->last)
    sub->last->next = f;
  else
    sub->first = f;
  sub->last = f;
  return f;
}

// The current subsection, with a fragment to append to.
static Sub *cur_sub(Asm *as) {
  if (as->sub)
    return as->sub;
  Sec *sec = as->cur.sec;
  Sub **p = &sec->subs;
  while (*p && (*p)->num < as->cur.sub)
    p = &(*p)->next;
  if (!*p || (*p)->num != as->cur.sub) {
    Sub *s = xcalloc(1, sizeof(Sub));
    s->num = as->cur.sub;
    s->next = *p;
    *p = s;
    new_frag(as, s, false);
  }
  if (!sec->touched) {
    sec->touched = true;
    if (as->ntouched == as->cap_touched) {
      as->cap_touched = as->cap_touched ? as->cap_touched * 2 : 8;
      as->touched = realloc(as->touched, sizeof(Sec *) * as->cap_touched);
    }
    as->touched[as->ntouched++] = sec;
  }
  return as->sub = *p;
}

static void go_to(Asm *as, Place pl) {
  as->cur = pl;
  as->sub = NULL;
}

static void change_section(Asm *as, Sec *sec, int sub) {
  as->prev = as->cur;
  go_to(as, (Place){sec, sub});
}

ObjSection *asm_section(Asm *as) { return as->cur.sec->obj; }
ObjFile *asm_obj(Asm *as) { return as->obj; }

void asm_set_section(Asm *as, ObjSection *sec) {
  change_section(as, sec_of(sec), 0);
}

static void put(Asm *as, void *p, size_t n) {
  Sub *s = cur_sub(as);
  buf_write(&s->buf, p, n);
  s->last->len += n;
}

void asm_bytes(Asm *as, void *p, size_t n) { put(as, p, n); }
void asm_u8(Asm *as, uint8_t v) { put(as, &v, 1); }

void asm_u32(Asm *as, uint32_t v) {
  uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
  put(as, b, 4);
}

static void put_le(uint8_t *p, uint64_t v, int n) {
  for (int i = 0; i < n; i++)
    p[i] = i < 8 ? (uint8_t)(v >> (8 * i)) : 0;
}

// Ends the known bytes with a part of unknown size.
static Frag *end_frag(Asm *as, FragKind kind) {
  Sub *s = cur_sub(as);
  Frag *f = s->last;
  f->kind = kind;
  f->loc = as->loc;
  new_frag(as, s, false);
  return f;
}

static void add_fixup(Fixups *v, Fixup f) {
  if (v->len == v->cap) {
    v->cap = v->cap ? v->cap * 2 : 32;
    v->data = realloc(v->data, sizeof(Fixup) * v->cap);
  }
  v->data[v->len++] = f;
}

static bool has_word(char *s, char *upper) {
  size_t n = strlen(upper);
  for (; *s; s++)
    if (!strncasecmp(s, upper, n))
      return true;
  return false;
}

static void mark_used(AsmExpr *e, bool in_reloc) {
  if (e->sym) {
    e->sym->used = true;
    if (in_reloc && e->modifier &&
        (has_word(e->modifier, "TPOFF") || has_word(e->modifier, "TPREL") || has_word(e->modifier, "TLS")))
      e->sym->tls = true;
  }
  if (e->sub)
    e->sub->used = true;
}

static void fixup_at(Asm *as, uint64_t off, int reloc, AsmExpr e) {
  mark_used(&e, true);
  add_fixup(&as->fix, (Fixup){cur_sub(as)->last, off, reloc, e, as->loc, false});
}

void asm_fixup(Asm *as, int offset, int reloc, AsmExpr e) {
  fixup_at(as, as->insn_off + offset, reloc, e);
}

void asm_jump(Asm *as, uint8_t *small, int nsmall, uint8_t *big, int nbig, int big_reloc, AsmExpr target) {
  assert(nsmall <= 8 && nbig <= 16);
  mark_used(&target, true);
  Frag *f = end_frag(as, FR_JUMP);
  f->nsmall = nsmall;
  f->nbig = nbig;
  memcpy(f->bytes, small, nsmall);
  memcpy(f->bytes + 8, big, nbig);
  f->reloc = big_reloc;
  f->e = target;
}

static void align_to_(Asm *as, uint64_t align, int fill_size, uint64_t fill, uint64_t max) {
  if (align & (align - 1))
    asm_error(as, "alignment is not a power of 2");
  Sec *sec = as->cur.sec;
  cur_sub(as);
  if (sec->obj->align < align)
    sec->obj->align = align;
  if (align <= 1)
    return;
  // As gas: asking for one-byte nops gives long ones too.
  if (as->obj->machine == EM_X86_64 && (sec->obj->flags & SECF_EXEC) && fill_size == 1 && fill == 0x90)
    fill_size = 0;
  Frag *f = end_frag(as, FR_ALIGN);
  f->align = align;
  f->max = max;
  f->fill = fill;
  f->fill_size = fill_size;
  f->lead = sec->after_data;
  if (!(sec->obj->flags & SECF_EXEC) && !fill_size)
    f->fill_size = 1;
}

void asm_align(Asm *as, uint64_t align) { align_to_(as, align, 1, 0, 0); }

//
// Symbols
//

static Frag *here(Asm *as) { return cur_sub(as)->last; }

AsmSym *asm_temp(Asm *as) {
  (void)as;
  AsmSym *s = xcalloc(1, sizeof(AsmSym));
  s->bind = s->type = s->vis = -1;
  return s;
}

static bool is_local_name(char *name) {
  return !name || (name[0] == '.' && name[1] == 'L');
}

static AsmSym *add_sym(Asm *as, char *name) {
  AsmSym *s = asm_temp(as);
  s->name = name;
  if (as->nsyms == as->cap_syms) {
    as->cap_syms = as->cap_syms ? as->cap_syms * 2 : 64;
    as->order = realloc(as->order, sizeof(AsmSym *) * as->cap_syms);
  }
  as->order[as->nsyms++] = s;
  hashmap_put(&as->syms, name, s);
  return s;
}

static AsmSym *find_sym(Asm *as, char *name) {
  AsmSym *s = hashmap_get(&as->syms, name);
  return s ? s : add_sym(as, name);
}

static bool is_defined(AsmSym *s) {
  return s->kind != SY_UNDEF || s->common;
}

static void define_here(Asm *as, AsmSym *s) {
  if (is_defined(s))
    asm_error(as, "symbol '%s' is already defined", s->name ? s->name : "(temporary)");
  s->kind = SY_LABEL;
  s->frag = here(as);
  s->off = s->frag->len;
  s->loc = as->loc;
}

void asm_define(Asm *as, AsmSym *sym) { define_here(as, sym); }

static AsmSym *dot(Asm *as) {
  AsmSym *s = asm_temp(as);
  define_here(as, s);
  return s;
}

static NumLabel *num_label(Asm *as, uint64_t num) {
  for (int i = 0; i < as->nnums; i++)
    if (as->nums[i].num == num)
      return &as->nums[i];
  if (as->nnums == as->cap_nums) {
    as->cap_nums = as->cap_nums ? as->cap_nums * 2 : 16;
    as->nums = realloc(as->nums, sizeof(NumLabel) * as->cap_nums);
  }
  as->nums[as->nnums] = (NumLabel){num, NULL, NULL};
  return &as->nums[as->nnums++];
}

//
// Expressions
//

// a - b if it is known: the same place in a section, or a fixed distance.
static bool known_diff(AsmSym *a, AsmSym *b, int64_t *d) {
  if (a == b) {
    *d = 0;
    return true;
  }
  if (a->kind != SY_LABEL || b->kind != SY_LABEL || a->frag->sec != b->frag->sec)
    return false;
  if (laid_out || (!a->frag->run && !b->frag->run)) {
    *d = a->frag->addr + a->off - b->frag->addr - b->off;
    return true;
  }
  if (a->frag->run != b->frag->run)
    return false;
  *d = a->frag->run_off + a->off - b->frag->run_off - b->off;
  return true;
}

// a + b or a - b as an AsmExpr; false if it is none.
static bool combine(AsmExpr a, AsmExpr b, bool minus, AsmExpr *out) {
  if (a.modifier && b.modifier)
    return false;
  AsmSym *pos[2] = {a.sym, minus ? b.sub : b.sym};
  AsmSym *neg[2] = {a.sub, minus ? b.sym : b.sub};
  AsmExpr r = {.add = minus ? a.add - b.add : a.add + b.add, .modifier = a.modifier ? a.modifier : b.modifier};
  for (int i = 0; i < 2; i++)
    for (int j = 0; j < 2; j++) {
      int64_t d;
      if (pos[i] && neg[j] && !r.modifier && known_diff(pos[i], neg[j], &d)) {
        r.add += d;
        pos[i] = neg[j] = NULL;
      }
    }
  if ((pos[0] && pos[1]) || (neg[0] && neg[1]))
    return false;
  r.sym = pos[0] ? pos[0] : pos[1];
  r.sub = neg[0] ? neg[0] : neg[1];
  *out = r;
  return true;
}

bool asm_add(AsmExpr *a, AsmExpr b, bool minus) { return combine(*a, b, minus, a); }
char *asm_sym_name(AsmSym *sym) { return sym->name; }
uint64_t asm_address(AsmSym *label) { return label->frag->addr + label->off; }

static bool is_plain(AsmExpr *e) { return !e->sym && !e->sub && !e->modifier; }

enum { OP_LOR = 1, OP_LAND, OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE, OP_ADD, OP_SUB,
       OP_OR, OP_AND, OP_XOR, OP_ORN, OP_MUL, OP_DIV, OP_MOD, OP_SHL, OP_SHR, OP_NEG, OP_NOT, OP_LNOT };

static bool apply(int op, int64_t a, int64_t b, int64_t *r) {
  uint64_t x = a, y = b;
  switch (op) {
  case OP_LOR: *r = a || b; break;
  case OP_LAND: *r = a && b; break;
  case OP_EQ: *r = -(a == b); break;
  case OP_NE: *r = -(a != b); break;
  case OP_LT: *r = -(a < b); break;
  case OP_LE: *r = -(a <= b); break;
  case OP_GT: *r = -(a > b); break;
  case OP_GE: *r = -(a >= b); break;
  case OP_ADD: *r = x + y; break;
  case OP_SUB: *r = x - y; break;
  case OP_OR: *r = x | y; break;
  case OP_AND: *r = x & y; break;
  case OP_XOR: *r = x ^ y; break;
  case OP_ORN: *r = x | ~y; break;
  case OP_MUL: *r = x * y; break;
  case OP_DIV:
  case OP_MOD:
    if (!b)
      return false;
    if (b == -1)
      *r = op == OP_DIV ? (int64_t)-x : 0;
    else
      *r = op == OP_DIV ? a / b : a % b;
    break;
  case OP_SHL: *r = y > 63 ? 0 : x << y; break;
  case OP_SHR: *r = y > 63 ? 0 : x >> y; break;
  case OP_NEG: *r = -x; break;
  case OP_NOT: *r = ~x; break;
  case OP_LNOT: *r = !x; break;
  }
  return true;
}

static bool reduce(AsmExpr *e);

static bool eval_node(Expr *n, AsmExpr *out) {
  if (!n->op) {
    *out = n->leaf;
    return reduce(out);
  }
  AsmExpr l = {0}, r = {0};
  if (!eval_node(n->l, &l) || (n->r && !eval_node(n->r, &r)))
    return false;
  if (n->op == OP_ADD || n->op == OP_SUB)
    return combine(l, r, n->op == OP_SUB, out);
  *out = (AsmExpr){0};
  return is_plain(&l) && is_plain(&r) && apply(n->op, l.add, r.add, &out->add);
}

// Replaces symbols that stand for expressions by their values. False if the
// result is not of the form sym - sub + add (yet).
static bool reduce(AsmExpr *e) {
  AsmExpr parts[2] = {{0}, {0}};
  AsmSym *syms[2] = {e->sym, e->sub};
  for (int i = 0; i < 2; i++) {
    AsmSym *s = syms[i];
    if (!s)
      continue;
    if (s->kind == SY_CONST) {
      parts[i].add = s->val;
    } else if (s->kind == SY_EXPR) {
      if (s->busy)
        asm_error(NULL, "the value of '%s' depends on itself", s->name ? s->name : "an expression");
      s->busy = true;
      bool ok = eval_node(s->expr, &parts[i]);
      s->busy = false;
      if (!ok)
        return false;
    } else {
      parts[i].sym = s;
    }
  }
  AsmExpr r;
  if (!combine(parts[0], parts[1], true, &r))
    return false;
  r.add += e->add;
  r.modifier = e->modifier ? e->modifier : r.modifier;
  *e = r;
  return true;
}

bool asm_is_const(AsmExpr *e, int64_t *val) {
  if (e->modifier)
    return false;
  if (e->sym || e->sub) {
    AsmExpr r = *e;
    if (!reduce(&r) || !is_plain(&r))
      return false;
    *val = r.add;
    return true;
  }
  *val = e->add;
  return true;
}

static char *skip_blanks(char *p) {
  while (*p == ' ' || *p == '\t')
    p++;
  return p;
}

static bool is_name_start(int c) {
  return isalpha((unsigned char)c) || c == '_' || c == '.' || c == '$' || (unsigned char)c >= 0x80;
}

static bool is_name_char(int c) {
  return is_name_start(c) || isdigit((unsigned char)c);
}

bool asm_eat(char **p, char *punct) {
  char *q = skip_blanks(*p);
  size_t n = strlen(punct);
  if (strncmp(q, punct, n))
    return false;
  *p = q + n;
  return true;
}

// A string literal at *p, decoded. NULL if there is none.
static char *string_lit(Asm *as, char **p, size_t *len) {
  char *q = skip_blanks(*p);
  if (*q != '"')
    return NULL;
  q++;
  ByteBuf b = {0};
  while (*q != '"') {
    if (!*q)
      asm_error(as, "unterminated string");
    if (*q != '\\') {
      buf_u8(&b, *q++);
      continue;
    }
    q++;
    int c = *q ? *q++ : 0;
    switch (c) {
    case 'b': c = '\b'; break;
    case 'f': c = '\f'; break;
    case 'n': c = '\n'; break;
    case 'r': c = '\r'; break;
    case 't': c = '\t'; break;
    case 'v': c = '\v'; break;
    case 'x': case 'X':
      for (c = 0; isxdigit((unsigned char)*q); q++)
        c = c * 16 + (isdigit((unsigned char)*q) ? *q - '0' : (*q | 32) - 'a' + 10);
      break;
    default:
      if (c >= '0' && c <= '7') {
        c -= '0';
        for (int i = 0; i < 2 && *q >= '0' && *q <= '7'; i++)
          c = c * 8 + *q++ - '0';
      }
    }
    buf_u8(&b, c);
  }
  *p = q + 1;
  *len = b.len;
  buf_u8(&b, 0);
  return (char *)b.data;
}

char *asm_ident(char **p) {
  char *q = skip_blanks(*p);
  if (*q == '"') {
    size_t len;
    return string_lit(cur_as, p, &len);
  }
  if (!is_name_start(*q))
    return NULL;
  char *start = q;
  while (is_name_char(*q))
    q++;
  *p = q;
  return xstrndup(start, q - start);
}

static AsmExpr leaf_of(AsmSym *s) {
  return (AsmExpr){.sym = s};
}

// The expression for a name.
static AsmExpr name_value(Asm *as, char *name) {
  if (!strcmp(name, "."))
    return leaf_of(dot(as));
  if (as->labels && as->labels->label && as->labels->label(as->labels->ctx, name)) {
    AsmSym *s = asm_temp(as);
    s->name = name;
    s->kind = SY_GOTO;
    return leaf_of(s);
  }
  AsmSym *s = find_sym(as, name);
  if (s->kind == SY_CONST)   // the value of now: .set may give it another one
    return (AsmExpr){.add = s->val};
  return leaf_of(s);
}

// An integer at *p, which is a digit.
static uint64_t number(char **p) {
  char *q = *p;
  int base = 10;
  if (*q == '0') {
    int c = q[1] | 32;
    if (c == 'x' && isxdigit((unsigned char)q[2])) {
      base = 16;
      q += 2;
    } else if (c == 'b' && (q[2] == '0' || q[2] == '1')) {
      base = 2;
      q += 2;
    } else {
      base = 8;
    }
  }
  uint64_t v = 0;
  for (;; q++) {
    int c = (unsigned char)*q;
    int d = isdigit(c) ? c - '0' : isalpha(c) ? (c | 32) - 'a' + 10 : 99;
    if (d >= base)
      break;
    v = v * base + d;
  }
  *p = q;
  return v;
}

static AsmExpr binary(Asm *as, char **p, int minrank);

static AsmExpr make_node(Asm *as, int op, AsmExpr l, AsmExpr r) {
  Expr *n = xcalloc(1, sizeof(Expr));
  n->op = op;
  n->loc = as->loc;
  n->l = xcalloc(1, sizeof(Expr));
  n->l->leaf = l;
  mark_used(&l, false);
  if (op < OP_NEG) {
    n->r = xcalloc(1, sizeof(Expr));
    n->r->leaf = r;
    mark_used(&r, false);
  }
  AsmSym *s = asm_temp(as);
  s->kind = SY_EXPR;
  s->expr = n;
  return leaf_of(s);
}

static AsmExpr operate(Asm *as, int op, AsmExpr l, AsmExpr r) {
  if (is_plain(&l) && is_plain(&r)) {
    AsmExpr e = {0};
    if (!apply(op, l.add, r.add, &e.add))
      asm_error(as, "division by zero");
    return e;
  }
  AsmExpr e;
  if ((op == OP_ADD || op == OP_SUB) && combine(l, r, op == OP_SUB, &e))
    return e;
  if (l.modifier || r.modifier)
    asm_error(as, "invalid operation on a symbol with a relocation modifier");
  return make_node(as, op, l, r);
}

static AsmExpr primary(Asm *as, char **p) {
  char *q = *p = skip_blanks(*p);
  AsmExpr zero = {0};
  switch (*q) {
  case '(': {
    ++*p;
    AsmExpr e = binary(as, p, 1);
    if (!asm_eat(p, ")"))
      asm_error(as, "expected ')' in the expression");
    return e;
  }
  case '-': ++*p; return operate(as, OP_SUB, zero, primary(as, p));
  case '+': ++*p; return primary(as, p);
  case '~':
  case '!': {
    ++*p;
    int op = *q == '~' ? OP_NOT : OP_LNOT;
    AsmExpr e = primary(as, p);
    if (is_plain(&e)) {
      apply(op, e.add, 0, &e.add);
      return e;
    }
    return make_node(as, op, e, zero);
  }
  case '\'': {
    int c = (unsigned char)*++q;
    if (c == '\\' && q[1]) {
      static char from[] = "bfnrt0", to[] = "\b\f\n\r\t";
      char *k = strchr(from, *++q);
      c = k ? to[k - from] : (unsigned char)*q;
    }
    if (!*q)
      asm_error(as, "missing character after '");
    q++;
    if (*q == '\'')
      q++;
    *p = q;
    return (AsmExpr){.add = c};
  }
  case ':': {   // aarch64: a relocation modifier
    q++;
    char *start = q;
    while (is_name_char(*q))
      q++;
    if (*q != ':')
      asm_error(as, "expected ':' after the relocation modifier");
    char *mod = xstrndup(start, q - start);
    *p = q + 1;
    AsmExpr e = binary(as, p, 1);
    e.modifier = mod;
    return e;
  }
  }

  if (isdigit((unsigned char)*q)) {
    char *d = q;
    while (isdigit((unsigned char)*d))
      d++;
    if ((*d == 'f' || *d == 'b') && !is_name_char(d[1])) {
      NumLabel *n = num_label(as, strtoull(q, NULL, 10));
      *p = d + 1;
      if (*d == 'b') {
        if (!n->back)
          asm_error(as, "there is no label %.*s: before this", (int)(d - q), q);
        return leaf_of(n->back);
      }
      if (!n->fwd) {
        n->fwd = asm_temp(as);
        n->fwd->loc = as->loc;
        n->fwd->name = NULL;
      }
      return leaf_of(n->fwd);
    }
    AsmExpr e = {.add = number(p)};
    if (is_name_char(**p))
      asm_error(as, "invalid number '%.*s'", (int)(strcspn(q, " \t,()+-*/")), q);
    return e;
  }

  char *name = asm_ident(p);
  if (!name) {
    if (!*q)
      asm_error(as, "expected an expression");
    asm_error(as, "expected an expression at '%.*s'", (int)strcspn(q, "\n"), q);
  }
  AsmExpr e = name_value(as, name);
  if (**p == '@' && is_name_start((*p)[1])) {
    q = ++*p;
    while (is_name_char(*q))
      q++;
    e.modifier = xstrndup(*p, q - *p);
    *p = q;
  }
  return e;
}

// gas has these ranks, from low to high: ||; &&; comparisons; + -; | & ^ !;
// * / % << >>.
static const struct {
  char text[3];
  uint8_t rank, op;
} binary_ops[] = {
  {"||", 1, OP_LOR}, {"&&", 2, OP_LAND}, {"==", 3, OP_EQ}, {"!=", 3, OP_NE}, {"<>", 3, OP_NE}, {"<=", 3, OP_LE},
  {">=", 3, OP_GE},  {"<<", 6, OP_SHL},  {">>", 6, OP_SHR}, {"<", 3, OP_LT}, {">", 3, OP_GT},  {"+", 4, OP_ADD},
  {"-", 4, OP_SUB},  {"|", 5, OP_OR},    {"&", 5, OP_AND}, {"^", 5, OP_XOR}, {"!", 5, OP_ORN}, {"*", 6, OP_MUL},
  {"/", 6, OP_DIV},  {"%", 6, OP_MOD},
};

static AsmExpr binary(Asm *as, char **p, int minrank) {
  AsmExpr l = primary(as, p);
  for (;;) {
    char *q = skip_blanks(*p);
    size_t i = 0, n = sizeof(binary_ops) / sizeof(*binary_ops);
    while (i < n && !startswith(q, binary_ops[i].text))
      i++;
    if (i == n || binary_ops[i].rank < minrank)
      return l;
    *p = q + strlen(binary_ops[i].text);
    AsmExpr r = binary(as, p, binary_ops[i].rank + 1);
    l = operate(as, binary_ops[i].op, l, r);
  }
}

AsmExpr asm_expr(Asm *as, char **p) {
  return binary(as, p, 1);
}

static int64_t constant(Asm *as, char **p) {
  AsmExpr e = asm_expr(as, p);
  int64_t v;
  if (!asm_is_const(&e, &v))
    asm_error(as, "the expression must be a constant");
  return v;
}

//
// Layout
//

static int leb_size(int64_t v, bool is_signed) {
  int n = 1;
  if (is_signed) {
    for (; v < -64 || v > 63; n++)
      v >>= 7;
  } else {
    for (uint64_t u = v; u > 127; n++)
      u >>= 7;
  }
  return n;
}

static int64_t frag_value(Frag *f) {
  AsmExpr e = f->e;
  if (!reduce(&e) || !is_plain(&e)) {
    cur_as->loc = f->loc;
    asm_error(cur_as, "the expression has no constant value");
  }
  return e.add;
}

// A jump that may be short: to a place in this section. As in gas, jumps (not
// calls) to a global symbol go to the definition in this file.
// With @PLT they go where the linker says if other files can see the symbol.
static bool jump_is_near(Frag *f, AsmExpr *e) {
  *e = f->e;
  if (!reduce(e) || !e->sym)
    return false;
  if (e->modifier && !strcasecmp(e->modifier, "PLT") && (e->sym->bind != SB_GLOBAL || e->sym->vis > SV_DEFAULT))
    e->modifier = NULL;
  return !e->sub && !e->modifier && e->sym->kind == SY_LABEL &&
         e->sym->frag->sec == f->sec && e->sym->bind != SB_WEAK && e->sym->type != ST_GNU_IFUNC;
}

static void grow_frag(Frag *f, int64_t shift) {
  uint64_t at = f->addr + f->len;
  switch (f->kind) {
  case FR_NONE:
    break;
  case FR_ALIGN:
    f->size = -at & (f->align - 1);
    if (f->max && f->size > f->max)
      f->size = 0;
    break;
  case FR_ORG: {
    AsmExpr e = f->e;
    int64_t to = 0;
    bool ok = reduce(&e) && !e.sub && !e.modifier;
    if (ok && e.sym) {
      ok = e.sym->kind == SY_LABEL && e.sym->frag->sec == f->sec;
      to = ok ? e.sym->frag->addr + e.sym->off : 0;
    }
    if (!ok) {
      cur_as->loc = f->loc;
      asm_error(cur_as, "invalid target of .org");
    }
    to += e.add;
    f->big = to < (int64_t)at;
    f->size = f->big ? 0 : to - at;
    break;
  }
  case FR_FILL: {
    int64_t n = frag_value(f);
    f->size = n > 0 ? n * f->fill_size : 0;
    break;
  }
  case FR_LEB:
    f->size = leb_size(frag_value(f), f->is_signed);
    break;
  case FR_JUMP: {
    AsmExpr e;
    if (!f->big && jump_is_near(f, &e)) {
      Frag *to = e.sym->frag;
      int64_t d = to->addr + e.sym->off + e.add - (at + f->nsmall);
      bool ahead = shift && to->run && to->pass != f->pass;   // its address is of the last pass
      if (ahead && (shift < 0 || to->region == f->region))
        d += shift;
      else if (ahead && d < -f->nsmall)
        break;   // it only seems to be behind; the next pass knows
      f->big = d != (int8_t)d;
    } else {
      f->big = true;
    }
    f->size = f->big ? f->nbig : f->nsmall;
    break;
  }
  }
}

// Jumps start short and only grow. Each pass moves the pieces by what those
// before them have grown (shift). To get the same bytes as gas where paddings
// and jumps depend on each other, a jump forward counts the shift of the pass
// for its target only if no padding between them may take it up.
static void layout(Asm *as) {
  for (int i = 0; i < as->ntouched; i++) {
    Sec *sec = as->touched[i];
    uint64_t addr = obj_sec_size(sec->obj);
    int region = 0;
    for (Sub *s = sec->subs; s; s = s->next)
      for (Frag *f = s->first; f; f = f->next) {
        f->size = f->kind == FR_JUMP ? f->nsmall : f->kind == FR_LEB;
        f->addr = addr;
        f->pass = -1;
        f->region = region;
        if (f->kind == FR_ALIGN || f->kind == FR_ORG)
          region++;
        if (f->kind == FR_ALIGN)
          grow_frag(f, 0);
        addr += f->len + f->size;
      }
  }
  laid_out = true;
  bool again = true;
  for (int pass = 0; again; pass++) {
    again = false;
    for (int i = 0; i < as->ntouched; i++) {
      int64_t shift = 0;
      for (Sub *s = as->touched[i]->subs; s; s = s->next)
        for (Frag *f = s->first; f; f = f->next) {
          f->addr += shift;
          f->pass = pass;
          if (f->kind == FR_NONE)
            continue;
          uint64_t old = f->size;
          grow_frag(f, shift);
          shift += f->size - old;
          if (f->size != old) {
            again = true;
            as->loc = f->loc;
          }
        }
    }
    if (pass > 1000)
      asm_error(as, "the size of this depends on itself");
  }
}

static void write_fill(ByteBuf *b, uint64_t n, uint64_t v, int size) {
  uint8_t bytes[8];
  put_le(bytes, v, 8);
  buf_reserve(b, n);
  for (uint64_t i = 0; i < n; i++)
    b->data[b->len + i] = bytes[i % size];
  b->len += n;
}

// Writes the part of f after the known bytes; b holds all before it.
static void write_var(Asm *as, Frag *f, ByteBuf *b) {
  switch (f->kind) {
  case FR_NONE:
    break;
  case FR_ALIGN:
    if (f->fill_size) {
      // As gas: a tail that is no multiple of the value's size starts with zeros.
      uint64_t odd = f->size % f->fill_size;
      buf_zero(b, odd);
      write_fill(b, f->size - odd, f->fill, f->fill_size);
      break;
    }
    if (f->size) {
      buf_reserve(b, f->size);
      uint8_t *p = b->data + b->len;
      size_t n = f->size;
      if (f->lead && as->obj->machine == EM_X86_64) {
        // As gas: the data may end in a prefix byte that must not reach a long nop.
        as->target->fill_nops(p++, 1);
        n--;
      }
      as->target->fill_nops(p, n);
      b->len += f->size;
    }
    break;
  case FR_ORG:
    write_fill(b, f->size, f->fill, 1);
    break;
  case FR_FILL:
    write_fill(b, f->size, f->fill, f->fill_size);
    break;
  case FR_LEB: {
    uint64_t v = frag_value(f);
    for (uint64_t i = 0; i < f->size; i++) {
      buf_u8(b, (v & 127) | (i + 1 < f->size ? 128 : 0));
      v = f->is_signed ? (uint64_t)((int64_t)v >> 7) : v >> 7;
    }
    break;
  }
  case FR_JUMP:
    if (f->big) {
      buf_write(b, f->bytes + 8, f->nbig);
      AsmExpr e = f->e, near;
      e.add -= 4;
      add_fixup(&as->fix, (Fixup){f, f->len + f->nbig - 4, f->reloc, e, f->loc, jump_is_near(f, &near)});
    } else {
      buf_write(b, f->bytes, f->nsmall);
      AsmExpr e;
      jump_is_near(f, &e);
      b->data[b->len - 1] = e.sym->frag->addr + e.sym->off + e.add - b->len;
    }
    break;
  }
}

static void write_sections(Asm *as) {
  for (int i = 0; i < as->ntouched; i++) {
    Sec *sec = as->touched[i];
    ObjSection *o = sec->obj;
    for (Sub *s = sec->subs; s; s = s->next) {
      for (Frag *f = s->first; f; f = f->next) {
        if (f->kind == FR_ORG && f->big) {
          as->loc = f->loc;
          asm_error(as, ".org goes backwards");
        }
        if (o->kind == SEC_NOBITS) {
          bool zero = f->kind == FR_NONE || !f->size || (f->kind != FR_JUMP && f->kind != FR_LEB && !f->fill);
          for (uint64_t k = 0; k < f->len; k++)
            zero &= !s->buf.data[f->start + k];
          if (!zero) {
            if (f->kind != FR_NONE)
              as->loc = f->loc;
            asm_error(as, "section '%s' can only hold zeros", o->name);
          }
          o->size += f->len + f->size;
        } else {
          buf_write(&o->data, s->buf.data + f->start, f->len);
          write_var(as, f, &o->data);
        }
        f->run = 0;
      }
    }
    sec->subs = NULL;
    sec->touched = false;
  }
  as->ntouched = 0;
  as->sub = NULL;
}

//
// Relocations and symbols of the object file
//

static ObjSymbol *section_sym(Asm *as, Sec *sec) {
  if (!sec->sym) {
    sec->sym = obj_local_symbol(as->obj, "", sec->obj, 0);
    sec->sym->type = ST_SECTION;
  }
  return sec->sym;
}

static ObjSymbol *obj_sym(Asm *as, AsmSym *s) {
  if (!s->obj) {
    if (is_local_name(s->name)) {
      Sec *sec = s->frag->sec;
      s->obj = obj_local_symbol(as->obj, s->name ? s->name : "", sec->obj, s->frag->addr + s->off);
      if (sec->obj->flags & SECF_TLS)
        s->obj->type = ST_TLS;
    } else {
      s->obj = obj_symbol(as->obj, s->name);
    }
  }
  return s->obj;
}

// A symbol the assembler does not define may be one of the compiler's.
static void adopt(Asm *as, AsmSym *s) {
  if (!s || s->kind != SY_UNDEF || !s->name || s->common)
    return;
  ObjSymbol *o = hashmap_get(&as->obj->symtab, s->name);
  if (!o || !o->sec || o->is_abs || o->is_common)
    return;
  s->kind = SY_LABEL;
  s->foreign = true;
  s->frag = sec_of(o->sec)->base;
  s->off = o->value;
  s->obj = o;
  if (s->bind < 0)
    s->bind = o->bind;
}

static bool in_merge_section(AsmSym *s) {
  return s->kind == SY_LABEL && (s->frag->sec->obj->flags & SECF_MERGE);
}

// Applies one fixup, whose bytes are in their section. False if it depends on
// a symbol that may still be defined later.
static bool apply_fixup(Asm *as, Fixup *fx, bool last) {
  Sec *sec = fx->frag->sec;
  ObjSection *o = sec->obj;
  uint64_t at = fx->frag->addr + fx->off;
  AsmExpr e = fx->e;
  as->loc = fx->loc;
  bool ok = reduce(&e);
  if (last && ok) {
    adopt(as, e.sym);
    adopt(as, e.sub);
    ok = reduce(&e);
  }
  if (!ok || (e.sub && e.sub->kind == SY_UNDEF)) {
    if (!last)
      return false;
    AsmSym *u = ok ? e.sub : NULL;
    if (u && u->name)
      asm_error(as, "'%s' is undefined, a difference needs its address", u->name);
    asm_error(as, u ? "a label of this difference is undefined" : "the expression is too complex to be resolved");
  }

  int reloc = fx->reloc;
  int rel = as->target->pcrel(reloc);
  if (e.sub) {
    // GOT - label is what the relocations against the GOT give anyway
    bool got = e.sym && e.sym->name && !strcmp(e.sym->name, "_GLOBAL_OFFSET_TABLE_");
    if (e.sub->kind != SY_LABEL || e.sub->frag->sec != sec || rel < 0 || (rel == reloc && !got))
      asm_error(as, "the difference of these symbols cannot be put into the object file");
    e.add += at - (e.sub->frag->addr + e.sub->off);
    e.sub = NULL;
    reloc = rel;
  }
  if (!e.sym) {
    if (rel == reloc || !as->target->patch(o->data.data + at, reloc, e.add, 0)) {
      if (rel != reloc && !e.modifier)
        asm_error(as, "the value %lld does not fit", (long long)e.add);
      obj_reloc(o, at, reloc, NULL, e.add);
    }
    return true;
  }

  AsmSym *s = e.sym;
  if (s->kind == SY_GOTO) {
    as->labels->refer(as->labels->ctx, o, at, reloc, s->name, e.add);
    return true;
  }
  if (s->kind == SY_UNDEF && (!s->common || s->local)) {
    if (!last)
      return false;
    if (!s->name)
      asm_error(as, "the local label is not defined after this");
    if (is_local_name(s->name))
      asm_error(as, "the local symbol '%s' is not defined", s->name);
  }
  bool local = s->kind == SY_LABEL && s->bind != SB_GLOBAL && s->bind != SB_WEAK;
  if ((local || fx->jump) && s->frag->sec == sec && rel == reloc && s->type != ST_GNU_IFUNC) {
    uint64_t v = s->frag->addr + s->off + e.add;
    if (as->target->patch(o->data.data + at, reloc, v, at))
      return true;
  }
  if (reloc >= ASM_OWN_RELOC)
    asm_error(as, "a constant is needed here, not the address of '%s'", s->name ? s->name : "a label");
  // Relocations refer to the section where the name does not matter. It does
  // for GOT and TLS entries, and in sections whose parts the linker moves.
  bool keep = !local || s->type == ST_GNU_IFUNC || (e.modifier && strcasecmp(e.modifier, "PLT")) ||
              (in_merge_section(s) && (e.add || rel == reloc));
  if (local && as->obj->machine == EM_X86_64 && reloc == R_X86_64_PLT32)
    reloc = R_X86_64_PC32;
  if (keep)
    obj_reloc(o, at, reloc, obj_sym(as, s), e.add);
  else
    obj_reloc(o, at, reloc, section_sym(as, s->frag->sec), s->frag->addr + s->off + e.add);
  return true;
}

// Writes a symbol to the object file, at the end.
static void publish(Asm *as, AsmSym *s) {
  if (is_local_name(s->name) || s->kind == SY_GOTO)
    return;
  adopt(as, s);
  if (s->group && !is_defined(s) && !s->used) {   // the name of a group only
    int i = 0;
    while (!as->obj->secs[i]->comdat_sig || strcmp(as->obj->secs[i]->comdat_sig, s->name))
      i++;
    obj_local_symbol(as->obj, s->name, as->obj->secs[i], 0);
    return;
  }
  if (s->nversions && !is_defined(s)) {
    // Another name for the C library's function: its default version.
    ObjSymbol *o = obj_symbol(as->obj, s->name);
    o->name = s->versions[0].name;
    return;
  }
  bool attrs = s->bind >= 0 || s->type >= 0 || s->vis >= 0 || s->weakref;
  if (!is_defined(s) && !s->used && (!attrs || (s->bind == SB_WEAK && !s->weakref)))
    return;
  as->loc = s->loc;
  AsmExpr e = {.sym = s};
  if (s->kind == SY_EXPR) {
    bool ok = reduce(&e);
    if (ok) {
      adopt(as, e.sym);
      ok = reduce(&e);
    }
    if (!ok || e.sub)
      asm_error(as, "the value of '%s' cannot be put into the object file", s->name);
    if (e.sym && e.sym->kind != SY_LABEL)
      return;   // another name of an undefined symbol: references use that one
    s->alias_of = e.sym;
  }
  ObjSymbol *o = obj_symbol(as->obj, s->name);
  if (!s->foreign && is_defined(s) && (o->sec || o->is_abs || o->is_common))
    asm_error(as, "symbol '%s' is already defined", s->name);
  if (s->bind >= 0)
    o->bind = s->bind;
  else if (s->weakref && !s->used && !is_defined(s))
    o->bind = SB_WEAK;
  else if (is_defined(s) && !s->foreign)
    o->bind = SB_LOCAL;
  if (s->vis >= 0)
    o->vis = s->vis;

  if (is_defined(s) && !s->foreign) {
    if (s->common) {
      o->is_common = true;
      o->value = s->calign;
      o->size = s->csize;
      o->type = ST_OBJECT;
    } else if (!e.sym || e.sym->kind == SY_CONST) {
      o->is_abs = true;
      o->value = e.sym ? s->val : e.add;
    } else {
      o->sec = e.sym->frag->sec->obj;
      o->value = e.sym->frag->addr + e.sym->off + e.add;
      if (o->sec->flags & SECF_TLS)
        o->type = ST_TLS;
    }
  }
  if (s->tls)
    o->type = ST_TLS;
  AsmSym *a = s->alias_of;
  if (s->type >= 0)
    o->type = s->type;
  else if (a && (a->type >= 0 || a->foreign))
    o->type = a->foreign ? a->obj->type : (SymType)a->type;
  if (!s->has_size && a && a->foreign)
    o->size = a->obj->size;
  if (!s->has_size && a && a->has_size) {
    s->has_size = true;
    s->size = a->size;
  }
  if (s->has_size) {
    AsmExpr z = s->size;
    if (!reduce(&z) || !is_plain(&z))
      asm_error(as, "the size of '%s' is no constant", s->name);
    o->size = z.add;
  }
  for (int i = 0; i < s->nversions; i++)
    if (s->versions[i].is_default && strcmp(s->versions[i].name, s->name)) {
      ObjSymbol *v = obj_symbol(as->obj, s->versions[i].name);
      if (v->sec)
        asm_error(as, "symbol '%s' is already defined", v->name);
      v->sec = o->sec, v->value = o->value, v->size = o->size, v->bind = o->bind;
      v->type = o->type, v->vis = o->vis, v->is_abs = o->is_abs;
    }
}

// A name for a label is a label itself, also if the label was defined later.
static void resolve_names(Asm *as) {
  int n = 0;
  for (int i = 0; i < as->nlater; i++) {
    AsmSym *s = as->later[i];
    AsmExpr e = {.sym = s};
    if (s->kind == SY_EXPR && reduce(&e) && e.sym && !e.sub && e.sym->kind == SY_LABEL && !e.sym->foreign) {
      s->kind = SY_LABEL;
      s->frag = e.sym->frag;
      s->off = e.sym->off + e.add;
      s->alias_of = e.add ? NULL : e.sym;
    } else if (s->kind == SY_EXPR) {
      as->later[n++] = s;
    }
  }
  as->nlater = n;
}

static void flush(Asm *as, bool last) {
  resolve_names(as);
  layout(as);
  write_sections(as);
  Fixups todo = as->fix;
  as->fix = (Fixups){0};
  if (last) {
    Fixups all = as->pend;
    for (int i = 0; i < todo.len; i++)
      add_fixup(&all, todo.data[i]);
    todo = all;
    as->pend = (Fixups){0};
  }
  for (int i = 0; last && i < as->nsyms; i++)
    publish(as, as->order[i]);
  for (int i = 0; i < todo.len; i++)
    if (!apply_fixup(as, &todo.data[i], last))
      add_fixup(&as->pend, todo.data[i]);
  laid_out = false;
}

//
// Reading statements
//

static void push_src(Asm *as, char *text, char *file, int line, char *what, bool is_macro) {
  int depth = 0;
  for (Src *s = as->src; s; s = s->up)
    depth++;
  if (depth > 1000)
    asm_error(as, "macros or files are nested too deeply");
  Src *s = xcalloc(1, sizeof(Src));
  s->up = as->src;
  s->p = s->line_start = text;
  s->file = file;
  s->line = line;
  s->what = what;
  s->is_macro = is_macro;
  s->from = as->loc;
  s->nconds = as->nconds;
  s->tok = as->src ? as->src->tok : NULL;
  as->src = s;
}

static void next_line(Src *s) {
  s->line++;
  s->line_start = s->p;
}

// Skips the rest of a line, which is a comment.
static void skip_line(Src *s) {
  s->p += strcspn(s->p, "\n");
}

// A line that starts with '#': a comment, or `# 12 "file"`.
static void hash_line(Src *s) {
  char *q = s->p + 1;
  q = skip_blanks(q);
  if (startswith(q, "line"))
    q = skip_blanks(q + 4);
  if (isdigit((unsigned char)*q)) {
    long n = strtol(q, &q, 10);
    q = skip_blanks(q);
    char *end = *q == '"' ? strchr(q + 1, '"') : NULL;
    if (end && memchr(q, '\n', end - q) == NULL) {
      ByteBuf b = {0};
      for (char *c = q + 1; c < end; c++) {
        if (*c == '\\' && c + 1 < end)
          c++;
        buf_u8(&b, *c);
      }
      buf_u8(&b, 0);
      s->file = (char *)b.data;
      s->line = n - 1;
    }
  }
  skip_line(s);
}

// Reads one statement from s into b, without comments. False at the end of
// the text. *start is its first character in the source.
static bool read_stmt(Asm *as, Src *s, ByteBuf *b, char **start) {
  bool hash_comment = as->target->comment[0] == '#';
  bool bol = s->p == s->line_start;
  b->len = 0;
  *start = s->p;
  as->loc = (Loc){s->file, s->line, s->line_start, s->tok, s};
  for (;;) {
    char *p = s->p;
    int c = *p;
    if (!c)
      break;
    if (c == '\n' || c == ';') {
      s->p++;
      if (c == '\n')
        next_line(s);
      buf_u8(b, 0);
      return true;
    }
    if (c == '#' && (bol || hash_comment)) {
      if (bol)
        hash_line(s);
      else
        skip_line(s);
      continue;
    }
    if (c == '/' && (p[1] == '/' || (bol && hash_comment && p[1] != '*'))) {
      skip_line(s);
      continue;
    }
    if (c == '/' && p[1] == '*') {
      s->p += 2;
      while (*s->p && !(s->p[0] == '*' && s->p[1] == '/'))
        if (*s->p++ == '\n')
          next_line(s);
      if (!*s->p)
        asm_error(as, "unterminated comment");
      s->p += 2;
      buf_u8(b, ' ');
      continue;
    }
    if (c == '"') {
      do {
        if (*s->p == '\\' && s->p[1])
          buf_u8(b, *s->p++);
        if (*s->p == '\n') {
          buf_u8(b, *s->p++);
          next_line(s);
          continue;
        }
        if (!*s->p)
          asm_error(as, "unterminated string");
        buf_u8(b, *s->p++);
      } while (*s->p != '"');
      buf_u8(b, *s->p++);
      bol = false;
      continue;
    }
    if (c == '\'') {
      int n = p[1] == '\\' && p[2] && p[2] != '\n' ? 3 : p[1] && p[1] != '\n' ? 2 : 1;
      if (n > 1 && p[n] == '\'')
        n++;
      buf_write(b, p, n);
      s->p += n;
      bol = false;
      continue;
    }
    if (c != ' ' && c != '\t' && c != '\r' && c != '\f')
      bol = false;
    else
      c = ' ';
    buf_u8(b, c);
    s->p++;
  }
  bool any = b->len > 0;
  buf_u8(b, 0);
  return any;
}

// Assembles what has been read since src was `until`.
static void run(Asm *as, Src *until) {
  as->reading = !as->src->tok;
  setjmp(as->next_stmt);   // no local variable changes after this
  while (as->src != until) {
    char *start;
    if (!as->ended && read_stmt(as, as->src, &as->line, &start)) {
      parse_stmt(as, (char *)as->line.data);
      continue;
    }
    if (as->src->nconds != as->nconds) {
      as->loc = as->conds[as->nconds - 1].loc;
      as->nconds = as->src->nconds;
      if (!as->ended)
        asm_error(as, "this conditional has no .endif");
    }
    as->src = as->src->up;
  }
  as->reading = false;
  if (as->nerrors)
    exit(1);
}

static char *lower(char *s) {
  for (char *p = s; *p; p++)
    *p = tolower((unsigned char)*p);
  return s;
}

// The first word of a statement after its labels, in lower case.
static char *first_word(char *p) {
  for (;;) {
    p = skip_blanks(p);
    char *q = p;
    while (is_name_char(*q))
      q++;
    char *r = skip_blanks(q);
    if (q == p || *r != ':')
      return lower(xstrndup(p, q - p));
    p = r + 1;
  }
}

// The source text up to the statement with the word `close` that belongs to
// the current statement; words of `open` nest.
static char *read_body(Asm *as, char **open, char *close, char *close2) {
  Src *s = as->src;
  Loc loc = as->loc;
  char *begin = s->p, *start;
  int depth = 1;
  ByteBuf b = {0};
  while (read_stmt(as, s, &b, &start)) {
    char *w = first_word((char *)b.data);
    for (char **o = open; *o; o++)
      if (!strcmp(w, *o))
        depth++;
    if ((!strcmp(w, close) || (close2 && !strcmp(w, close2))) && --depth == 0) {
      as->loc = loc;
      return xstrndup(begin, start - begin);
    }
  }
  as->loc = loc;
  asm_error(as, "there is no %s for this", close);
}

//
// Macros
//

static void append(ByteBuf *b, char *s) { buf_write(b, s, strlen(s)); }

static char *finish_text(ByteBuf *b) {
  buf_u8(b, 0);
  return (char *)b->data;
}

// Replaces \name by the arguments in body.
static char *substitute(Asm *as, char *body, char **names, char **vals, int n, long count) {
  ByteBuf b = {0};
  for (char *p = body; *p;) {
    if (*p != '\\') {
      if (as->altmacro && is_name_start(*p)) {   // names stand for themselves
        char *q = p;
        while (is_name_char(*q))
          q++;
        int i = 0;
        while (i < n && (strlen(names[i]) != (size_t)(q - p) || strncmp(names[i], p, q - p)))
          i++;
        if (i < n) {
          append(&b, vals[i]);
          p = q + (*q == '&');
          continue;
        }
        buf_write(&b, p, q - p);
        p = q;
        continue;
      }
      if (as->altmacro && *p == '&' && is_name_start(p[1])) {
        p++;
        continue;
      }
      buf_u8(&b, *p++);
      continue;
    }
    if (p[1] == '@' && count >= 0) {
      append(&b, format("%ld", count));
      p += 2;
      continue;
    }
    if (p[1] == '(' && p[2] == ')') {
      p += 3;
      continue;
    }
    char *q = p + 1;
    while (is_name_char(*q))
      q++;
    // The longest name; "\reg.4s" may also be the argument reg.
    int len = q - p - 1, hit = -1;
    while (len > 0 && hit < 0) {
      for (int i = 0; i < n; i++)
        if (strlen(names[i]) == (size_t)len && !strncmp(names[i], p + 1, len))
          hit = i;
      if (hit < 0)
        do
          len--;
        while (len > 0 && p[1 + len] != '.');
    }
    if (hit < 0) {
      buf_u8(&b, *p++);
      if (*p == '\\')
        buf_u8(&b, *p++);
      continue;
    }
    append(&b, vals[hit]);
    p += 1 + len;
  }
  return finish_text(&b);
}

static bool part_of_word(int c) {
  return is_name_char(c) || c == '"' || c == '\'' || c == '\\' || c == '%' || c == '#' || c == '@' || c == ')' ||
         c == '(' || c == '[' || c == ']' || c == '{' || c == '}';
}

// One macro argument. It ends at a comma or at a blank between two words.
static char *macro_arg(Asm *as, char **pp) {
  char *p = skip_blanks(*pp);
  ByteBuf b = {0};
  if (as->altmacro && *p == '%') {
    p++;
    append(&b, format("%lld", (long long)constant(as, &p)));
    *pp = p;
    return finish_text(&b);
  }
  if (as->altmacro && *p == '<') {
    int depth = 1;
    for (p++; *p && depth; p++) {
      if (*p == '!' && p[1])
        p++;
      else if (*p == '<')
        depth++;
      else if (*p == '>' && --depth == 0)
        continue;
      buf_u8(&b, *p);
    }
    *pp = p;
    return finish_text(&b);
  }
  int depth = 0;
  while (*p) {
    if (*p == '"') {
      bool whole = b.len == 0;   // "..." alone loses its quotes
      char *q = p + 1;
      while (*q && *q != '"')
        q += *q == '\\' && q[1] ? 2 : 1;
      char *after = skip_blanks(q + 1);
      whole = whole && (!*after || *after == ',' || after > q + 1);
      if (whole)
        buf_write(&b, p + 1, q - p - 1);
      else
        buf_write(&b, p, q + 1 - p);
      p = q + 1;
      continue;
    }
    if (*p == '\'' && p[1]) {
      buf_write(&b, p, 2);
      p += 2;
      continue;
    }
    if (*p == '(' || *p == '[' || *p == '{')
      depth++;
    if (*p == ')' || *p == ']' || *p == '}')
      depth--;
    if (depth <= 0 && *p == ',')
      break;
    if (*p == ' ' || *p == '\t') {
      char *q = skip_blanks(p);
      if (!*q || *q == ',') {
        p = q;
        break;
      }
      if (depth <= 0 && part_of_word(p[-1]) && part_of_word(*q) && *q != '(' && *q != ')')
        break;
      if (part_of_word(p[-1]) && part_of_word(*q))
        buf_u8(&b, ' ');
      p = q;
      continue;
    }
    buf_u8(&b, *p++);
  }
  *pp = p;
  return finish_text(&b);
}

static char *rest_of(char *p) {
  p = skip_blanks(p);
  size_t n = strlen(p);
  while (n && p[n - 1] == ' ')
    n--;
  return xstrndup(p, n);
}

static void define_macro_(Asm *as, char *p, int arg) {
  (void)arg;
  Macro *m = xcalloc(1, sizeof(Macro));
  m->name = asm_ident(&p);
  if (!m->name)
    asm_error(as, "expected the name of the macro");
  asm_eat(&p, ",");
  bool parens = asm_eat(&p, "(");
  for (;;) {
    char *name = asm_ident(&p);
    if (!name)
      break;
    m->params = realloc(m->params, sizeof(Param) * (m->nparams + 1));
    Param *a = &m->params[m->nparams++];
    *a = (Param){.name = name};
    if (*p == ':') {
      p++;
      if (startswith(p, "req"))
        a->req = true;
      else if (startswith(p, "vararg"))
        a->vararg = true;
      else
        asm_error(as, "expected req or vararg after ':'");
      p += strspn(p, "reqvarg");
    }
    if (asm_eat(&p, "="))
      a->def = macro_arg(as, &p);
    asm_eat(&p, ",");
  }
  if (parens)
    asm_eat(&p, ")");
  if (*skip_blanks(p))
    asm_error(as, "invalid parameter of the macro at '%s'", p);
  m->file = as->src->file;
  m->line = as->src->line;
  char *key = lower(xstrndup(m->name, strlen(m->name)));
  if (hashmap_get(&as->macros, key))
    asm_error(as, "macro '%s' is already defined", m->name);
  static char *open[] = {".macro", NULL};
  m->body = read_body(as, open, ".endm", ".endmacro");
  hashmap_put(&as->macros, key, m);
}

static void expand_macro(Asm *as, Macro *m, char *p) {
  char **names = xcalloc(m->nparams + 1, sizeof(char *));
  char **vals = xcalloc(m->nparams + 1, sizeof(char *));
  for (int i = 0; i < m->nparams; i++)
    names[i] = m->params[i].name;
  int pos = 0;
  while (*(p = skip_blanks(p))) {
    char *q = p, *key = is_name_start(*p) ? asm_ident(&q) : NULL;
    q = skip_blanks(q);
    int i = m->nparams;
    if (key && *q == '=' && q[1] != '=')
      for (i = 0; i < m->nparams && strcmp(names[i], key); i++)
        ;
    if (i < m->nparams) {
      p = q + 1;
    } else {
      if (pos >= m->nparams)
        asm_error(as, "too many arguments for macro '%s'", m->name);
      i = pos++;
    }
    if (m->params[i].vararg) {
      vals[i] = rest_of(p);
      break;
    }
    vals[i] = macro_arg(as, &p);
    asm_eat(&p, ",");
  }
  for (int i = 0; i < m->nparams; i++)
    if (!vals[i] || !*vals[i]) {
      if (m->params[i].req)
        asm_error(as, "missing value for parameter '%s' of macro '%s'", names[i], m->name);
      vals[i] = m->params[i].def ? m->params[i].def : "";
    }
  char *body = m->body;
  if (as->altmacro) {   // LOCAL a, b: names of their own in each expansion
    char *t = body + strspn(body, " \t\n");
    while (!strncasecmp(t, "local", 5) && (t[5] == ' ' || t[5] == '\t')) {
      char *line = xstrndup(t + 5, strcspn(t, "\n") - 5);
      body = t + strcspn(t, "\n");
      for (char *id; (id = asm_ident(&line)); asm_eat(&line, ",")) {
        static int nlocal;
        names = realloc(names, sizeof(char *) * (m->nparams + 65));
        vals = realloc(vals, sizeof(char *) * (m->nparams + 65));
        if (pos < m->nparams)
          pos = m->nparams;
        if (pos == m->nparams + 64)
          asm_error(as, "too many LOCAL names");
        names[pos] = id;
        vals[pos++] = format(".LL%04x", nlocal++);
      }
      t = body + strspn(body, " \t\n");
    }
  }
  int n = MAX(pos, m->nparams);
  push_src(as, substitute(as, body, names, vals, n, as->nexpand++), m->file, m->line, format("macro %s", m->name),
           true);
}

static void purge_macro(Asm *as, char *p, int arg) {
  (void)arg;
  do {
    char *name = asm_ident(&p);
    if (!name || !hashmap_get(&as->macros, lower(name)))
      asm_error(as, "there is no macro '%s'", name ? name : p);
    hashmap_delete(&as->macros, name);
  } while (asm_eat(&p, ","));
}

static void exit_macro(Asm *as, char *p, int arg) {
  (void)p, (void)arg;
  Src *s = as->src;
  while (s && !s->is_macro)
    s = s->up;
  if (!s)
    asm_error(as, ".exitm outside of a macro");
  for (Src *t = as->src;; t = t->up) {
    t->p += strlen(t->p);
    as->nconds = t->nconds;
    if (t == s)
      break;
  }
}

static char *loops[] = {".rept", ".rep", ".irp", ".irpc", NULL};

static void repeat(Asm *as, char *p, int arg) {
  (void)arg;
  int64_t n = constant(as, &p);
  if (n < 0)
    asm_error(as, "the count is negative");
  char *file = as->src->file;
  int line = as->src->line;
  char *body = read_body(as, loops, ".endr", NULL);
  size_t len = strlen(body);
  if (len && (uint64_t)n > (1ull << 30) / len)
    asm_error(as, "the repeated text is too long");
  ByteBuf b = {0};
  for (int64_t i = 0; i < n; i++) {
    buf_write(&b, body, len);
    buf_u8(&b, '\n');
  }
  push_src(as, finish_text(&b), file, line, ".rept", false);
}

// arg: .irpc, which goes over characters
static void iterate(Asm *as, char *p, int arg) {
  char *name = asm_ident(&p);
  if (!name)
    asm_error(as, "expected a name");
  asm_eat(&p, ",");
  StringArray vals = {0};
  if (arg) {
    char *s = rest_of(p);
    size_t n = strlen(s);
    if (n > 1 && *s == '"' && s[n - 1] == '"')
      s++, n -= 2;
    for (size_t i = 0; i < n; i++)
      if (s[i] != ' ')
        strarray_push(&vals, xstrndup(s + i, 1));
  } else {
    while (*skip_blanks(p)) {
      strarray_push(&vals, macro_arg(as, &p));
      asm_eat(&p, ",");
    }
  }
  if (!vals.len)
    strarray_push(&vals, "");
  char *file = as->src->file;
  int line = as->src->line;
  char *body = read_body(as, loops, ".endr", NULL);
  ByteBuf b = {0};
  for (int i = 0; i < vals.len; i++) {
    append(&b, substitute(as, body, &name, &vals.data[i], 1, -1));
    buf_u8(&b, '\n');
  }
  push_src(as, finish_text(&b), file, line, arg ? ".irpc" : ".irp", false);
}

static void stray(Asm *as, char *p, int arg) {
  (void)p, (void)arg;
  asm_error(as, "there is nothing that this ends");
}

//
// Conditionals
//

enum { IF, IFE, IFNE, IFGE, IFGT, IFLE, IFLT, IFDEF, IFNDEF, IFB, IFNB, IFC, IFNC, IFEQS, IFNES,
       ELSEIF, ELSE, ENDIF };

static struct {
  char *name;
  int kind;
} cond_names[] = {
  {".if", IF},         {".ifeq", IFE},       {".ifne", IFNE},   {".ifge", IFGE},   {".ifgt", IFGT},
  {".ifle", IFLE},     {".iflt", IFLT},      {".ifdef", IFDEF}, {".ifndef", IFNDEF}, {".ifnotdef", IFNDEF},
  {".ifb", IFB},       {".ifnb", IFNB},      {".ifc", IFC},     {".ifnc", IFNC},   {".ifeqs", IFEQS},
  {".ifnes", IFNES},   {".elseif", ELSEIF},  {".else", ELSE},   {".endif", ENDIF}, {".endc", ENDIF},
};

static char *cond_string(char **p) {
  char *q = *p = skip_blanks(*p);
  if (*q == '\'' || *q == '"') {
    int c = *q++;
    char *s = q;
    while (*q && *q != c)
      q++;
    char *r = xstrndup(s, q - s);
    *p = *q ? q + 1 : q;
    return r;
  }
  while (*q && *q != ',')
    q++;
  char *s = xstrndup(*p, q - *p);
  *p = q;
  return rest_of(s);
}

static bool test_cond(Asm *as, int kind, char *p) {
  switch (kind) {
  case IFDEF:
  case IFNDEF: {
    char *name = asm_ident(&p);
    if (!name)
      asm_error(as, "expected a name");
    AsmSym *s = hashmap_get(&as->syms, name);
    return (s && is_defined(s)) == (kind == IFDEF);
  }
  case IFB:
  case IFNB:
    return !*skip_blanks(p) == (kind == IFB);
  case IFC:
  case IFNC: {
    char *a = cond_string(&p);
    if (!asm_eat(&p, ","))
      asm_error(as, "expected ','");
    char *b = cond_string(&p);
    return !strcmp(a, b) == (kind == IFC);
  }
  case IFEQS:
  case IFNES: {
    size_t n, m;
    char *a = string_lit(as, &p, &n);
    if (!a || !asm_eat(&p, ","))
      asm_error(as, "expected two strings");
    char *b = string_lit(as, &p, &m);
    if (!b)
      asm_error(as, "expected two strings");
    return (n == m && !memcmp(a, b, n)) == (kind == IFEQS);
  }
  }
  int64_t v = constant(as, &p);
  switch (kind) {
  case IFE: return v == 0;
  case IFGE: return v >= 0;
  case IFGT: return v > 0;
  case IFLE: return v <= 0;
  case IFLT: return v < 0;
  }
  return v != 0;
}

static bool is_active(Asm *as) {
  return !as->nconds || as->conds[as->nconds - 1].active;
}

static bool conditional(Asm *as, char *name, char *p) {
  int kind = -1;
  for (size_t i = 0; i < sizeof(cond_names) / sizeof(*cond_names); i++)
    if (!strcmp(cond_names[i].name, name))
      kind = cond_names[i].kind;
  if (kind < 0)
    return false;
  if (kind < ELSEIF) {
    bool outer = is_active(as);
    bool v = outer && test_cond(as, kind, p);
    if (as->nconds == as->cap_conds) {
      as->cap_conds = as->cap_conds ? as->cap_conds * 2 : 8;
      as->conds = realloc(as->conds, sizeof(Cond) * as->cap_conds);
    }
    as->conds[as->nconds++] = (Cond){v, v, outer, false, as->loc};
    return true;
  }
  if (as->nconds <= as->src->nconds)
    asm_error(as, "%s without .if", name);
  Cond *c = &as->conds[as->nconds - 1];
  if (kind == ENDIF) {
    as->nconds--;
    return true;
  }
  if (c->in_else)
    asm_error(as, "%s after .else", name);
  c->in_else = kind == ELSE;
  c->active = c->outer && !c->taken && (kind == ELSE || test_cond(as, IF, p));
  as->conds[as->nconds - 1].taken |= c->active;
  return true;
}

//
// Directives
//

static void ignore(Asm *as, char *p, int arg) { (void)as, (void)p, (void)arg; }

static void set_sym(Asm *as, AsmSym *s, AsmExpr e);

// Line numbers are not written; "view .LVU1" names a number that the debug
// information of gcc refers to.
static void d_loc(Asm *as, char *p, int arg) {
  (void)arg;
  char *v = strstr(p, " view ");
  char *name = v ? (v += 6, asm_ident(&v)) : NULL;
  if (name)
    set_sym(as, find_sym(as, name), (AsmExpr){0});
}

static void at_end(Asm *as, char *p) {
  if (*skip_blanks(p))
    asm_error(as, "unexpected '%s'", skip_blanks(p));
}

static char *need_name(Asm *as, char **p) {
  char *s = asm_ident(p);
  if (!s)
    asm_error(as, "expected a name");
  return s;
}

static void need_comma(Asm *as, char **p) {
  if (!asm_eat(p, ","))
    asm_error(as, "expected ','");
}

static AsmSym *own_sym(Asm *as, char **p) {
  return find_sym(as, need_name(as, p));
}

void asm_data(Asm *as, int size, AsmExpr e) {
  uint8_t b[16] = {0};
  int64_t v;
  as->cur.sec->after_data = true;
  if (asm_is_const(&e, &v)) {
    if (size < 8 && (v >= (1ll << (8 * size)) || v < -(1ll << (8 * size))))
      asm_warn(as, "the value 0x%llx is truncated to %d byte%s", (long long)v, size, size > 1 ? "s" : "");
    put_le(b, v, size);
    if (size == 16 && v < 0)
      memset(b + 8, 0xff, 8);
    asm_bytes(as, b, size);
    return;
  }
  int reloc = as->target->data_reloc(size, false, e.modifier);
  if (reloc < 0)
    asm_error(as, "there is no relocation for %d byte%s of this kind", size, size > 1 ? "s" : "");
  uint64_t off = cur_sub(as)->last->len;
  asm_bytes(as, b, size);
  fixup_at(as, off, reloc, e);
}

static void d_data(Asm *as, char *p, int size) {
  if (!size)   // .word
    size = as->obj->machine == EM_X86_64 ? 2 : 4;
  if (!*skip_blanks(p))
    return;
  do {
    char *q = skip_blanks(p);
    asm_data(as, size, *q && *q != ',' ? asm_expr(as, &p) : (AsmExpr){0});
  } while (asm_eat(&p, ","));
  at_end(as, p);
}

// Hexadecimal and decimal numbers of up to 128 bits
static void d_octa(Asm *as, char *p, int arg) {
  (void)arg;
  as->cur.sec->after_data = true;
  do {
    p = skip_blanks(p);
    char *q = p;
    int base = 10;
    if (*q == '0' && (q[1] | 32) == 'x')
      base = 16, q += 2;
    uint64_t w[4] = {0};
    char *d = q;
    for (; isxdigit((unsigned char)*d) && (base == 16 || isdigit((unsigned char)*d)); d++) {
      uint64_t c = isdigit((unsigned char)*d) ? *d - '0' : (*d | 32) - 'a' + 10;
      for (int i = 0; i < 4; i++) {
        c += w[i] * base;
        w[i] = c & 0xffffffff;
        c >>= 32;
      }
    }
    if (d == q || (*skip_blanks(d) && *skip_blanks(d) != ',')) {
      asm_data(as, 16, asm_expr(as, &p));
      continue;
    }
    p = d;
    for (int i = 0; i < 4; i++)
      asm_u32(as, w[i]);
  } while (asm_eat(&p, ","));
  at_end(as, p);
}

// Reads a number of size bytes (10: x87 extended).
bool asm_float(char **p, int size, uint8_t out[16]) {
  char *q = skip_blanks(*p);
  bool neg = *q == '-';
  if (*q == '-' || *q == '+')
    q++;
  memset(out, 0, 16);
  size_t w = 0;
  while (isalpha((unsigned char)q[w]))
    w++;
  int top = size == 10 ? 9 : size - 1;
  if ((w == 3 && (!strncasecmp(q, "inf", 3) || !strncasecmp(q, "nan", 3))) ||
      (w == 8 && !strncasecmp(q, "infinity", 8))) {
    bool nan = (*q | 32) == 'n';
    static const uint8_t exp[17][2] = {[2] = {0x7c, 0}, [4] = {0x7f, 0x80}, [8] = {0x7f, 0xf0},
                                       [10] = {0x7f, 0xff}, [16] = {0x7f, 0xff}};
    out[top] = exp[size][0];
    out[top - 1] = exp[size][1];
    if (size == 10)
      out[7] = nan ? 0xc0 : 0x80;
    else if (nan)   // the quiet bit
      *(size == 2 ? &out[1] : size == 16 ? &out[13] : &out[top - 1]) |= size == 2 ? 2 : size == 4 ? 0x40 : size == 8 ? 8 : 0x80;
    q += w;
  } else {
    if (!isdigit((unsigned char)*q) && *q != '.')
      return false;
    char *start = q;
    bool hex = *q == '0' && (q[1] | 32) == 'x';
    if (hex)
      q += 2;
    while (isdigit((unsigned char)*q) || *q == '.' || (hex && isxdigit((unsigned char)*q)))
      q++;
    if ((*q | 32) == (hex ? 'p' : 'e')) {
      char *d = q + 1 + (q[1] == '-' || q[1] == '+');
      if (!isdigit((unsigned char)*d))
        return false;
      for (q = d; isdigit((unsigned char)*q); q++)
        ;
    } else if (hex) {
      return false;
    }
    char *text = xstrndup(start, q - start);
    literal_bytes(text, strlen(text), size, out);
  }
  if (neg)
    out[top] |= 0x80;
  *p = q;
  return true;
}

static void d_float(Asm *as, char *p, int size) {
  as->cur.sec->after_data = true;
  if (!*skip_blanks(p))
    return;
  do {
    p = skip_blanks(p);
    if (*p == '0' && isalpha((unsigned char)p[1]) && (p[1] | 32) != 'x' && (p[1] | 32) != 'e')
      p += 2;            // 0f1.5, 0d1.5
    if (*p == ':') {     // the bits
      p++;
      asm_data(as, size, asm_expr(as, &p));
      continue;
    }
    uint8_t b[16];
    if (!asm_float(&p, size, b))
      asm_error(as, "invalid number '%s'", p);
    asm_bytes(as, b, size);
  } while (asm_eat(&p, ","));
  at_end(as, p);
}

static void d_leb(Asm *as, char *p, int is_signed) {
  as->cur.sec->after_data = true;
  do {
    AsmExpr e = asm_expr(as, &p);
    int64_t v;
    if (asm_is_const(&e, &v)) {
      for (int n = leb_size(v, is_signed); n > 0; n--) {
        asm_u8(as, (v & 127) | (n > 1 ? 128 : 0));
        v = is_signed ? v >> 7 : (int64_t)((uint64_t)v >> 7);
      }
      continue;
    }
    mark_used(&e, false);
    Frag *f = end_frag(as, FR_LEB);
    f->e = e;
    f->is_signed = is_signed;
  } while (asm_eat(&p, ","));
  at_end(as, p);
}

// arg: size of a character, +8: with a terminating zero
static void d_string(Asm *as, char *p, int arg) {
  int size = arg & 7;
  as->cur.sec->after_data = true;
  while (*skip_blanks(p)) {
    size_t n;
    char *s = string_lit(as, &p, &n);
    if (!s) {
      if (asm_eat(&p, "<")) {   // <13>: a character by its number
        asm_u8(as, constant(as, &p));
        asm_eat(&p, ">");
        continue;
      }
      asm_error(as, "expected a string");
    }
    if (arg & 8 && *skip_blanks(p) != '"')   // strings side by side are one
      n++;
    if (size == 1)
      asm_bytes(as, s, n);
    else
      for (size_t i = 0; i < n; i++) {
        uint8_t c[4] = {(uint8_t)s[i]};
        asm_bytes(as, c, size);
      }
    if (!asm_eat(&p, ",") && *skip_blanks(p) != '"' && *skip_blanks(p) != '<')
      break;
  }
  at_end(as, p);
}

static void fill(Asm *as, AsmExpr count, uint64_t v, int size) {
  Sec *sec = as->cur.sec;
  int64_t n;
  sec->after_data = true;
  if (asm_is_const(&count, &n)) {
    if (n < 0)
      asm_error(as, "the count is negative");
    if (sec->obj->kind != SEC_NOBITS && n * size < 1 << 16) {
      Sub *s = cur_sub(as);
      write_fill(&s->buf, n * size, v, size);
      s->last->len += n * size;
      return;
    }
  }
  if (!size)
    return;
  mark_used(&count, false);
  Frag *f = end_frag(as, FR_FILL);
  f->e = count;
  f->fill = v;
  f->fill_size = size;
}

static void d_skip(Asm *as, char *p, int arg) {
  (void)arg;
  AsmExpr n = asm_expr(as, &p);
  uint64_t v = asm_eat(&p, ",") ? constant(as, &p) : 0;
  at_end(as, p);
  fill(as, n, v & 255, 1);
}

static void d_fill(Asm *as, char *p, int arg) {
  (void)arg;
  AsmExpr n = asm_expr(as, &p);
  int64_t size = 1;
  uint64_t v = 0;
  if (asm_eat(&p, ",")) {
    if (*skip_blanks(p) != ',')
      size = constant(as, &p);
    if (asm_eat(&p, ","))
      v = (uint32_t)constant(as, &p);
  }
  at_end(as, p);
  if (size < 0)
    asm_error(as, "the size is negative");
  fill(as, n, v, MIN(size, 8));
}

static void d_org(Asm *as, char *p, int arg) {
  (void)arg;
  AsmExpr e = asm_expr(as, &p);
  uint64_t v = asm_eat(&p, ",") ? constant(as, &p) & 255 : 0;
  at_end(as, p);
  mark_used(&e, false);
  Frag *f = end_frag(as, FR_ORG);
  f->e = e;
  f->fill = v;
  as->cur.sec->after_data = true;
}

// arg: size of the fill value, +8: the alignment is given as a power of 2,
// +16: as .align does on this machine
static void d_align(Asm *as, char *p, int arg) {
  bool power = arg & 8 || (arg & 16 && as->obj->machine == EM_AARCH64);
  int64_t n = *skip_blanks(p) && *skip_blanks(p) != ',' ? constant(as, &p) : 0;
  if (n < 0 || (power && n > 31))
    asm_error(as, "invalid alignment %lld", (long long)n);
  uint64_t align = power ? 1ull << n : n ? (uint64_t)n : 1;
  int size = 0;
  uint64_t v = 0, max = 0;
  if (asm_eat(&p, ",")) {
    if (*skip_blanks(p) != ',') {
      v = constant(as, &p);
      size = arg & 7;
    }
    if (asm_eat(&p, ",")) {
      int64_t m = constant(as, &p);
      max = m > 0 ? m : 0;
    }
  }
  at_end(as, p);
  align_to_(as, align, size, v, max);
}

static void set_kind(ObjSection *s, char *type) {
  static struct { char *name; int sh_type; SecKind kind; } types[] = {
    {"progbits", 0, SEC_PROGBITS}, {"nobits", 0, SEC_NOBITS}, {"note", 0, SEC_NOTE},
    {"init_array", 0, SEC_INIT_ARRAY}, {"fini_array", 0, SEC_FINI_ARRAY},
    {"preinit_array", 16, SEC_PROGBITS}, {"unwind", 0x70000001, SEC_PROGBITS},
  };
  for (size_t i = 0; i < sizeof(types) / sizeof(*types); i++)
    if (!strcmp(types[i].name, type)) {
      s->kind = types[i].kind;
      s->sh_type = types[i].sh_type;
      return;
    }
  char *end;
  s->kind = SEC_PROGBITS;
  s->sh_type = strtoul(type, &end, 0);
  if (*end || !*type)
    asm_error(cur_as, "unknown section type '%s'", type);
}

// Flags and type that a name stands for. A prefix matches up to a '.' (or '$').
static void default_kind(char *name, ObjSection *s) {
  static struct { char *name; char *type; int flags; } names[] = {
    {".text", "progbits", SECF_ALLOC | SECF_EXEC},  {".rodata", "progbits", SECF_ALLOC},
    {".rdata", "progbits", SECF_ALLOC},             {".data", "progbits", SECF_ALLOC | SECF_WRITE},
    {".bss", "nobits", SECF_ALLOC | SECF_WRITE},    {".tdata", "progbits", SECF_ALLOC | SECF_WRITE | SECF_TLS},
    {".tbss", "nobits", SECF_ALLOC | SECF_WRITE | SECF_TLS},
    {".init_array", "init_array", SECF_ALLOC | SECF_WRITE},
    {".fini_array", "fini_array", SECF_ALLOC | SECF_WRITE},
    {".preinit_array", "preinit_array", SECF_ALLOC | SECF_WRITE},
    {".init", "progbits", SECF_ALLOC | SECF_EXEC},  {".fini", "progbits", SECF_ALLOC | SECF_EXEC},
    {".pdata", "progbits", SECF_ALLOC},             {".xdata", "progbits", SECF_ALLOC},
    {".eh_frame", "progbits", SECF_ALLOC},          {".note", "note", 0},
  };
  s->kind = SEC_PROGBITS;
  s->flags = target.os == OS_WINDOWS && name[0] != '.' ? SECF_ALLOC | SECF_WRITE : 0;
  for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++) {
    size_t n = strlen(names[i].name);
    if (!strncmp(name, names[i].name, n) && (!name[n] || name[n] == '.' || name[n] == '$')) {
      s->flags = names[i].flags;
      set_kind(s, names[i].type);
      if (s->flags & SECF_WRITE && startswith(name, ".data.rel.ro"))
        s->flags = SECF_ALLOC | SECF_WRITE;
      return;
    }
  }
}

static Sec *find_section(Asm *as, char *name, char *group, int64_t unique, bool *is_new) {
  *is_new = false;
  for (int i = 0; i < as->obj->nsecs; i++) {
    ObjSection *s = as->obj->secs[i];
    if (!strcmp(s->name, name) && !unique == !s->asm_unique && s->asm_unique == unique &&
        (group ? s->comdat_sig && !strcmp(s->comdat_sig, group) : !s->comdat_sig))
      return sec_of(s);
  }
  *is_new = true;
  ObjSection *s = obj_section_new(as->obj, name, SEC_PROGBITS, 0, 1);
  s->comdat_sig = group;
  s->asm_unique = unique;
  default_kind(name, s);
  return sec_of(s);
}

// The flags of the Windows assemblers: "dr", "xr", "b"
static uint64_t coff_flags(char *f, ObjSection *s) {
  uint64_t r = SECF_ALLOC;
  bool read_only = false;
  for (; *f; f++)
    switch (*f) {
    case 'b': s->kind = SEC_NOBITS; r |= SECF_WRITE; break;
    case 'w': case 'd': case 's': r |= SECF_WRITE; break;
    case 'x': r |= SECF_EXEC; break;
    case 'r': read_only = true; break;
    case 'n': case 'e': case 'y': r &= ~(uint64_t)SECF_ALLOC; break;
    default:
      if (!isdigit((unsigned char)*f) && *f != 'a' && *f != 'i')
        asm_error(cur_as, "unknown section flag '%c'", *f);
    }
  return read_only ? r & ~(uint64_t)SECF_WRITE : r;
}

static uint64_t elf_flags(char *f, bool *merge, bool *group, bool *link) {
  uint64_t r = 0;
  if (isdigit((unsigned char)*f))
    return strtoull(f, NULL, 0);
  for (; *f; f++)
    switch (*f) {
    case 'a': r |= SECF_ALLOC; break;
    case 'w': r |= SECF_WRITE; break;
    case 'x': r |= SECF_EXEC; break;
    case 'M': r |= SECF_MERGE; *merge = true; break;
    case 'S': r |= SECF_STRINGS; break;
    case 'T': r |= SECF_TLS; break;
    case 'G': *group = true; break;
    case 'o': *link = true; break;       // SHF_LINK_ORDER is not written
    case 'e': r |= 0x80000000; break;    // SHF_EXCLUDE
    case 'R': r |= 0x200000; break;      // SHF_GNU_RETAIN
    case '?': break;
    default: asm_error(cur_as, "unknown section flag '%c'", *f);
    }
  return r;
}

static char *section_name(Asm *as, char **p) {
  char *q = *p = skip_blanks(*p);
  if (*q == '"')
    return asm_ident(p);
  while (*q && *q != ',' && *q != ' ')
    q++;
  if (q == *p)
    asm_error(as, "expected the name of the section");
  char *name = xstrndup(*p, q - *p);
  *p = q;
  return name;
}

static void d_section(Asm *as, char *p, int push) {
  Place cur = as->cur, prev = as->prev;
  char *name = section_name(as, &p);
  char *flags = NULL, *type = NULL, *group = NULL;
  int64_t sub = 0, entsize = 0, unique = 0;
  bool merge = false, in_group = false, link = false;
  uint64_t fl = 0;
  bool coff = false;
  if (asm_eat(&p, ",")) {
    size_t n;
    p = skip_blanks(p);
    if (*p != '"') {
      sub = constant(as, &p);
      if (asm_eat(&p, ","))
        p = skip_blanks(p);
    }
    if (*p == '"')
      flags = string_lit(as, &p, &n);
    if (flags && target.os == OS_WINDOWS && *skip_blanks(p) != ',')
      coff = true;
    else if (flags)
      fl = elf_flags(flags, &merge, &in_group, &link);
    if (flags && asm_eat(&p, ",")) {
      if (asm_eat(&p, "@") || asm_eat(&p, "%") || *skip_blanks(p) == '"' || is_name_char(*skip_blanks(p))) {
        p = skip_blanks(p);
        char *q = p;
        if (*p == '"') {
          type = asm_ident(&p);
        } else {
          while (is_name_char(*q))
            q++;
          type = xstrndup(p, q - p);
          p = q;
        }
      }
      if (merge) {
        need_comma(as, &p);
        entsize = constant(as, &p);
      }
      if (link) {
        need_comma(as, &p);
        asm_ident(&p);
      }
      if (in_group) {
        need_comma(as, &p);
        group = section_name(as, &p);
        if (asm_eat(&p, ",")) {
          char *q = p;
          char *w = asm_ident(&p);
          if (w && !strcmp(w, "unique"))
            p = q - 1;
          else if (!w || strcmp(w, "comdat"))
            asm_error(as, "expected comdat");
        } else {
          group = NULL;   // a group that is only kept together
        }
      }
      if (asm_eat(&p, ",")) {
        char *w = asm_ident(&p);
        if (!w || strcmp(w, "unique") || !asm_eat(&p, ","))
          asm_error(as, "expected unique and a number");
        unique = constant(as, &p) + 1;
      }
    }
  }
  at_end(as, p);
  bool is_new;
  Sec *sec = find_section(as, name, group, unique, &is_new);
  if (is_new && flags) {
    if (coff) {
      sec->obj->kind = SEC_PROGBITS;
      sec->obj->flags = coff_flags(flags, sec->obj);
    } else {
      sec->obj->flags = fl;
    }
    if (type)
      set_kind(sec->obj, type);
    sec->obj->entsize = !entsize && strstr(name, "_array") ? 8 : entsize;
  }
  if (group)
    find_sym(as, group)->group = true;
  if (push) {
    if (as->nstack == as->cap_stack) {
      as->cap_stack = as->cap_stack ? as->cap_stack * 2 : 8;
      as->stack = realloc(as->stack, sizeof(Place) * 2 * as->cap_stack);
    }
    as->stack[2 * as->nstack] = cur;
    as->stack[2 * as->nstack++ + 1] = prev;
  }
  change_section(as, sec, sub);
}

static void d_popsection(Asm *as, char *p, int arg) {
  (void)arg;
  at_end(as, p);
  if (!as->nstack)
    asm_error(as, ".popsection without .pushsection");
  as->nstack--;
  as->prev = as->stack[2 * as->nstack + 1];
  go_to(as, as->stack[2 * as->nstack]);
}

static void d_previous(Asm *as, char *p, int arg) {
  (void)arg;
  at_end(as, p);
  if (!as->prev.sec)
    asm_error(as, "there is no previous section");
  change_section(as, as->prev.sec, as->prev.sub);
}

static char *plain_sections[] = {".text", ".data", ".bss", ".rodata"};

static void d_plain_section(Asm *as, char *p, int which) {
  int64_t sub = *skip_blanks(p) ? constant(as, &p) : 0;
  at_end(as, p);
  bool is_new;
  change_section(as, find_section(as, plain_sections[which], NULL, 0, &is_new), sub);
}

static void d_subsection(Asm *as, char *p, int arg) {
  (void)arg;
  change_section(as, as->cur.sec, constant(as, &p));
}

static void set_sym(Asm *as, AsmSym *s, AsmExpr e) {
  int64_t v;
  s->loc = as->loc;
  s->is_set = true;
  s->alias_of = NULL;
  if (asm_is_const(&e, &v)) {
    s->kind = SY_CONST;
    s->val = v;
    return;
  }
  if (e.modifier)
    asm_error(as, "a relocation modifier cannot be part of a value");
  mark_used(&e, false);
  if (e.sym && !e.sub && e.sym->kind == SY_LABEL && !e.sym->foreign) {
    s->kind = SY_LABEL;
    s->frag = e.sym->frag;
    s->off = e.sym->off + e.add;
    if (!e.add)
      s->alias_of = e.sym->alias_of ? e.sym->alias_of : e.sym;
    return;
  }
  s->kind = SY_EXPR;
  s->expr = xcalloc(1, sizeof(Expr));
  s->expr->leaf = e;
  as->later = realloc(as->later, sizeof(AsmSym *) * (as->nlater + 1));
  as->later[as->nlater++] = s;
}

// once: .equiv, which does not replace a value
static void assign(Asm *as, char *name, char *p, bool once) {
  if (!strcmp(name, ".")) {
    d_org(as, p, 0);
    return;
  }
  AsmExpr e = asm_expr(as, &p);
  at_end(as, p);
  AsmSym *s = find_sym(as, name);
  if (is_defined(s)) {
    if (once || !s->is_set)
      asm_error(as, "symbol '%s' is already defined", name);
    // What refers to the old value keeps it.
    AsmSym *old = asm_temp(as);
    *old = *s;
    int i = as->nsyms - 1;
    while (as->order[i] != s)
      i--;
    AsmSym *new = asm_temp(as);
    *new = *s;
    s->name = NULL;
    s = as->order[i] = new;
    hashmap_put(&as->syms, name, s);
  }
  set_sym(as, s, e);
}

static void d_set(Asm *as, char *p, int once) {
  char *name = need_name(as, &p);
  need_comma(as, &p);
  assign(as, name, p, once);
}

enum { A_GLOBAL, A_LOCAL, A_WEAK, A_HIDDEN, A_INTERNAL, A_PROTECTED };

static void d_attr(Asm *as, char *p, int attr) {
  do {
    AsmSym *s = own_sym(as, &p);
    if (!s->loc.file)
      s->loc = as->loc;
    switch (attr) {
    case A_GLOBAL: if (s->bind != SB_WEAK) s->bind = SB_GLOBAL; break;
    case A_LOCAL: s->local = true; break;
    case A_WEAK: s->bind = SB_WEAK; break;
    case A_HIDDEN: s->vis = SV_HIDDEN; break;
    case A_INTERNAL: s->vis = SV_INTERNAL; break;
    case A_PROTECTED: s->vis = SV_PROTECTED; break;
    }
  } while (asm_eat(&p, ","));
  at_end(as, p);
}

static void d_type(Asm *as, char *p, int arg) {
  (void)arg;
  if (as->def_name || isdigit((unsigned char)*skip_blanks(p)))
    return;   // .def name; .type 32; .endef
  AsmSym *s = own_sym(as, &p);
  if (!s->loc.file)
    s->loc = as->loc;
  asm_eat(&p, ",");
  if (!asm_eat(&p, "@") && !asm_eat(&p, "%"))
    asm_eat(&p, "#");
  char *t = need_name(as, &p);
  static struct { char *name; int type; } types[] = {
    {"function", ST_FUNC}, {"object", ST_OBJECT}, {"notype", ST_NOTYPE}, {"tls_object", ST_TLS},
    {"common", ST_OBJECT}, {"gnu_indirect_function", ST_GNU_IFUNC}, {"gnu_unique_object", ST_OBJECT},
    {"STT_FUNC", ST_FUNC}, {"STT_OBJECT", ST_OBJECT}, {"STT_NOTYPE", ST_NOTYPE}, {"STT_TLS", ST_TLS},
    {"STT_COMMON", ST_OBJECT}, {"STT_GNU_IFUNC", ST_GNU_IFUNC},
  };
  size_t i = 0, n = sizeof(types) / sizeof(*types);
  while (i < n && strcmp(types[i].name, t))
    i++;
  if (i == n)
    asm_error(as, "unknown symbol type '%s'", t);
  s->type = types[i].type;
  if (!strcmp(t, "gnu_unique_object"))
    s->bind = SB_GNU_UNIQUE;
  at_end(as, p);
}

static void d_size(Asm *as, char *p, int arg) {
  (void)arg;
  AsmSym *s = own_sym(as, &p);
  need_comma(as, &p);
  s->size = asm_expr(as, &p);
  s->has_size = true;
  if (!s->loc.file)
    s->loc = as->loc;
  mark_used(&s->size, false);
  at_end(as, p);
}

// These come after the rest of .bss, in subsection 1, as in gas.
static void put_in_bss(Asm *as, AsmSym *s, uint64_t size, uint64_t align) {
  Place cur = as->cur, prev = as->prev;
  bool is_new;
  change_section(as, find_section(as, ".bss", NULL, 0, &is_new), 1);
  align_to_(as, align, 1, 0, 0);
  s->common = false;
  define_here(as, s);
  if (s->type < 0)
    s->type = ST_OBJECT;
  s->has_size = true;
  s->size = (AsmExpr){.add = size};
  fill(as, s->size, 0, 1);
  as->prev = prev;
  go_to(as, cur);
}

static void d_comm(Asm *as, char *p, int lcomm) {
  AsmSym *s = own_sym(as, &p);
  need_comma(as, &p);
  int64_t size = constant(as, &p), align = 0;
  if (asm_eat(&p, ",")) {
    align = constant(as, &p);
    if (target.os == OS_WINDOWS && !lcomm)   // there it is a power of 2
      align = align >= 0 && align < 32 ? 1ll << align : -1;
  } else {
    for (align = 1; align < 16 && align * 2 <= size; align *= 2)
      ;
  }
  at_end(as, p);
  if (size < 0 || align < 0 || (align & (align - 1)))
    asm_error(as, "invalid size or alignment");
  if (s->common) {
    s->csize = MAX(s->csize, (uint64_t)size);
    s->calign = MAX(s->calign, (uint64_t)align);
    return;
  }
  if (is_defined(s))
    asm_error(as, "symbol '%s' is already defined", s->name);
  if (!lcomm && !s->local) {
    s->loc = as->loc;
    s->common = true;
    s->csize = size;
    s->calign = MAX(align, 1);
    if (s->bind < 0)
      s->bind = SB_GLOBAL;
    return;
  }
  put_in_bss(as, s, size, MAX(align, 1));
}

static void d_weakref(Asm *as, char *p, int arg) {
  (void)arg;
  AsmSym *s = own_sym(as, &p);
  need_comma(as, &p);
  AsmSym *t = own_sym(as, &p);
  at_end(as, p);
  t->weakref = true;
  s->kind = SY_EXPR;
  s->loc = as->loc;
  s->expr = xcalloc(1, sizeof(Expr));
  s->expr->leaf = leaf_of(t);
}

// .symver name, name2@VERSION: the object files and the linker of andoc know
// no versions. The default version (@@) is the plain name, an undefined symbol
// is the one that has the plain name; other versions cannot be reached.
static void d_symver(Asm *as, char *p, int arg) {
  (void)arg;
  AsmSym *s = own_sym(as, &p);
  need_comma(as, &p);
  char *to = need_name(as, &p);
  size_t n = strspn(p, "@");
  if (!n)
    asm_error(as, "expected '@' and a version");
  int i = s->nversions < 2 ? s->nversions++ : n > 1 ? 0 : 1;
  s->versions[i] = (Version){to, n > 1};
}

static void d_message(Asm *as, char *p, int kind) {
  size_t n;
  char *s = string_lit(as, &p, &n);
  if (kind == 0)
    printf("%s\n", s ? s : "");
  else if (kind == 1)
    asm_warn(as, "%s", s ? s : ".warning");
  else
    asm_error(as, "%s", s ? s : ".error");
}

StringArray asm_include_paths;

static char *find_file(char *name) {
  if (file_exists(name))
    return name;
  StringArray *lists[] = {&asm_include_paths, &include_paths};
  for (int k = 0; k < 2 && !is_absolute_path(name); k++)
    for (int i = 0; i < lists[k]->len; i++) {
      char *path = format("%s/%s", lists[k]->data[i], name);
      if (file_exists(path))
        return path;
    }
  return NULL;
}

// clang writes comments with '\0' in them.
char *asm_read_file(char *path) {
  size_t len = 0;
  char *s = read_file_contents(path, &len);
  for (size_t i = strnlen(s ? s : "", len); i < len; i++)
    if (!s[i])
      s[i] = ' ';
  return s;
}

static char *read_named_file(Asm *as, char **p, size_t *len, char **path) {
  size_t n;
  char *name = string_lit(as, p, &n);
  if (!name)
    name = rest_of(*p), *p += strlen(*p);
  *path = find_file(name);
  char *text = *path ? read_file_contents(*path, len) : NULL;
  if (!text)
    asm_error(as, "cannot read the file '%s'", name);
  strarray_push(&included_files, *path);
  return text;
}

static void d_include(Asm *as, char *p, int arg) {
  (void)arg;
  size_t len;
  char *path;
  read_named_file(as, &p, &len, &path);
  push_src(as, asm_read_file(path), path, 1, format("%s", path), false);
}

static void d_incbin(Asm *as, char *p, int arg) {
  (void)arg;
  size_t len;
  char *path;
  uint8_t *data = (uint8_t *)read_named_file(as, &p, &len, &path);
  int64_t skip = 0, count = -1;
  if (asm_eat(&p, ",")) {
    if (*skip_blanks(p) != ',')
      skip = constant(as, &p);
    if (asm_eat(&p, ","))
      count = constant(as, &p);
  }
  at_end(as, p);
  if (skip < 0 || (uint64_t)skip > len || (count >= 0 && (uint64_t)count > len - skip))
    asm_error(as, "'%s' has only %llu bytes", path, (unsigned long long)len);
  as->cur.sec->after_data = true;
  asm_bytes(as, data + skip, count < 0 ? len - skip : (size_t)count);
}

static void d_end(Asm *as, char *p, int arg) {
  (void)p, (void)arg;
  as->ended = true;
}

static void d_altmacro(Asm *as, char *p, int on) {
  (void)p;
  as->altmacro = on;
}

// .cfi_*: andoc's objects have no .eh_frame, see docs/DESIGN.md. The pairs are
// checked, as is the name.
static bool cfi(Asm *as, char *name) {
  static char *names[] = {
    "startproc", "endproc", "sections", "personality", "personality_id", "lsda", "def_cfa", "def_cfa_register",
    "def_cfa_offset", "adjust_cfa_offset", "offset", "rel_offset", "register", "restore", "undefined",
    "same_value", "remember_state", "restore_state", "return_column", "signal_frame", "window_save", "escape",
    "val_encoded_addr", "val_offset", "llvm_def_aspace_cfa", "negate_ra_state", "b_key_frame",
    "mte_tagged_frame", "fde_data", "inline_lsda", "label",
  };
  size_t i = 0, n = sizeof(names) / sizeof(*names);
  while (i < n && strcmp(names[i], name + 5))
    i++;
  if (i == n)
    return false;
  if (i == 0 && as->in_proc)
    asm_error(as, "the last .cfi_startproc has no .cfi_endproc");
  if (i != 0 && i != 2 && !as->in_proc)
    asm_error(as, "%s without .cfi_startproc", name);
  if (i < 2)
    as->in_proc = i == 0;
  return true;
}

static void d_def(Asm *as, char *p, int def) {
  as->def_name = def ? need_name(as, &p) : NULL;
}

// The current section is one of those of which the linker keeps one copy.
static void d_linkonce(Asm *as, char *p, int arg) {
  (void)p, (void)arg;
  ObjSection *s = as->cur.sec->obj;
  if (!s->comdat_sig) {
    s->comdat_sig = s->name;
    find_sym(as, s->name)->group = true;
  }
}

static const struct {
  char *name;
  void (*fn)(Asm *as, char *p, int arg);
  int arg;
} directives[] = {
  {".byte", d_data, 1},        {".2byte", d_data, 2},       {".short", d_data, 2},     {".hword", d_data, 2},
  {".word", d_data, 0},        {".value", d_data, 2},       {".long", d_data, 4},        {".int", d_data, 4},       {".4byte", d_data, 4},
  {".quad", d_data, 8},        {".8byte", d_data, 8},       {".octa", d_octa, 0},      {".16byte", d_octa, 0},
  {".float", d_float, 4},      {".single", d_float, 4},     {".double", d_float, 8},   {".tfloat", d_float, 10},
  {".float16", d_float, 2},
  {".uleb128", d_leb, 0},      {".sleb128", d_leb, 1},
  {".ascii", d_string, 1},     {".asciz", d_string, 9},     {".string", d_string, 9},  {".string8", d_string, 9},
  {".string16", d_string, 10}, {".string32", d_string, 12},
  {".skip", d_skip, 0},        {".space", d_skip, 0},       {".zero", d_skip, 0},      {".fill", d_fill, 0},
  {".org", d_org, 0},          {".align", d_align, 17},     {".balign", d_align, 1},   {".balignw", d_align, 2},
  {".balignl", d_align, 4},    {".p2align", d_align, 9},    {".p2alignw", d_align, 10}, {".p2alignl", d_align, 12},
  {".text", d_plain_section, 0}, {".data", d_plain_section, 1}, {".bss", d_plain_section, 2},
  {".rodata", d_plain_section, 3},
  {".section", d_section, 0},  {".pushsection", d_section, 1}, {".popsection", d_popsection, 0},
  {".previous", d_previous, 0}, {".subsection", d_subsection, 0},
  {".globl", d_attr, A_GLOBAL}, {".global", d_attr, A_GLOBAL}, {".local", d_attr, A_LOCAL}, {".weak", d_attr, A_WEAK},
  {".hidden", d_attr, A_HIDDEN}, {".internal", d_attr, A_INTERNAL}, {".protected", d_attr, A_PROTECTED},
  {".type", d_type, 0},        {".size", d_size, 0},        {".comm", d_comm, 0},      {".common", d_comm, 0},
  {".lcomm", d_comm, 1},       {".weakref", d_weakref, 0},  {".symver", d_symver, 0},
  {".set", d_set, 0},          {".equ", d_set, 0},          {".equiv", d_set, 1},
  {".macro", define_macro_, 0}, {".endm", stray, 0},        {".endmacro", stray, 0},   {".purgem", purge_macro, 0},
  {".exitm", exit_macro, 0},   {".rept", repeat, 0},        {".rep", repeat, 0},       {".irp", iterate, 0},
  {".irpc", iterate, 1},       {".endr", stray, 0},         {".altmacro", d_altmacro, 1}, {".noaltmacro", d_altmacro, 0},
  {".include", d_include, 0},  {".incbin", d_incbin, 0},    {".print", d_message, 0},  {".warning", d_message, 1},
  {".error", d_message, 2},    {".err", d_message, 2},      {".end", d_end, 0},
  {".def", d_def, 1},          {".endef", d_def, 0},        {".scl", ignore, 0},       {".linkonce", d_linkonce, 0},
  {".ident", ignore, 0},       {".file", ignore, 0},        {".loc", d_loc, 0},       {".loc_mark_labels", ignore, 0},
  {".line", ignore, 0},        {".ln", ignore, 0},          {".linefile", ignore, 0},  {".version", ignore, 0},
  {".stabs", ignore, 0},       {".stabn", ignore, 0},       {".stabd", ignore, 0},     {".title", ignore, 0},
  {".sbttl", ignore, 0},       {".list", ignore, 0},        {".nolist", ignore, 0},    {".psize", ignore, 0},
  {".eject", ignore, 0},       {".addrsig", ignore, 0},     {".addrsig_sym", ignore, 0},
  {".gnu_attribute", ignore, 0}, {".att_mnemonic", ignore, 0},
};

// .dc.w VALUES; .dcb.w COUNT, VALUE; .ds.w COUNT
static bool m68k_data(Asm *as, char *name, char *p) {
  static const struct { char c; uint8_t size; bool is_float; } sizes[] = {
    {'b', 1, false}, {'w', 2, false}, {'l', 4, false}, {'a', 8, false}, {'s', 4, true}, {'d', 8, true}, {'x', 10, true},
  };
  int size = 2;
  bool is_float = false;
  char *dot = strchr(name + 1, '.');
  if (dot) {
    size = 0;
    for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++)
      if (dot[1] == sizes[i].c && !dot[2])
        size = sizes[i].size, is_float = sizes[i].is_float;
  }
  int len = dot ? dot - name : (int)strlen(name);
  if (!size || is_float != (!strncmp(name, ".dc", len) && is_float))
    return false;
  if (!strncmp(name, ".dc", len) && len == 3) {
    (is_float ? d_float : d_data)(as, p, size);
    return true;
  }
  if (strncmp(name, ".ds", len) && strncmp(name, ".dcb", len))
    return false;
  AsmExpr n = asm_expr(as, &p);
  uint64_t v = asm_eat(&p, ",") ? constant(as, &p) : 0;
  at_end(as, p);
  fill(as, n, v, size);
  return true;
}

static void directive(Asm *as, char *name, char *p) {
  for (size_t i = 0; i < sizeof(directives) / sizeof(*directives); i++)
    if (!strcmp(directives[i].name, name)) {
      directives[i].fn(as, p, directives[i].arg);
      return;
    }
  if ((startswith(name, ".cfi_") && cfi(as, name)) || (startswith(name, ".d") && m68k_data(as, name, p)))
    return;
  if (!as->target->directive(as, name, p))
    asm_error(as, "unknown directive '%s'", name);
}

//
// Statements
//

static void define_label(Asm *as, char *name) {
  AsmSym *s = find_sym(as, name);
  define_here(as, s);
}

static void parse_stmt(Asm *as, char *p) {
  for (;;) {
    p = skip_blanks(p);
    if (!*p)
      return;
    if (isdigit((unsigned char)*p)) {
      char *q = p;
      uint64_t n = strtoull(p, &q, 10);
      q = skip_blanks(q);
      if (*q != ':')
        asm_error(as, "invalid statement");
      p = q + 1;
      if (!is_active(as))
        continue;
      NumLabel *l = num_label(as, n);
      AsmSym *s = l->fwd ? l->fwd : asm_temp(as);
      l->fwd = NULL;
      define_here(as, s);
      l->back = s;
      continue;
    }
    char *q = p;
    char *word = *p == '"' || is_name_start(*p) ? asm_ident(&q) : NULL;
    if (!word) {
      if (!is_active(as))
        return;
      if (*p != '{')
        asm_error(as, "invalid statement at '%s'", p);
      as->insn_off = cur_sub(as)->last->len;
      as->target->insn(as, "", p);
      return;
    }
    char *r = skip_blanks(q);
    bool active = is_active(as);
    if (*r == ':' && r[1] != ':') {
      p = r + 1;
      if (active)
        define_label(as, word);
      continue;
    }
    if (*r == '=' && active) {
      p = r + 1 + (r[1] == '=');
      assign(as, word, p, r[1] == '=');
      return;
    }
    lower(word);
    if (word[0] == '.' && conditional(as, word, q))
      return;
    if (!active)
      return;
    Macro *m = as->macros.used ? hashmap_get(&as->macros, word) : NULL;
    if (m) {
      expand_macro(as, m, q);
      return;
    }
    if (word[0] == '.') {
      directive(as, word, q);
      return;
    }
    as->insn_off = cur_sub(as)->last->len;
    as->target->insn(as, word, q);
    as->cur.sec->after_data = false;
    return;
  }
}

//
// Interface
//

Asm *asm_new(ObjFile *obj) {
  Asm *as = xcalloc(1, sizeof(Asm));
  as->obj = obj;
  as->target = obj->machine == EM_AARCH64 ? &asm_arm64 : &asm_x86_64;
  return as;
}

Asm *asm_of(ObjFile *obj) {
  if (!obj->as)
    obj->as = asm_new(obj);
  return obj->as;
}

bool asm_used(ObjFile *obj) { return obj->as != NULL; }

static void assemble(Asm *as, char *text, AsmWhere where) {
  cur_as = as;
  as->loc = (Loc){where.file, where.line, NULL, where.tok, NULL};
  as->ended = false;
  push_src(as, text, where.file, where.line, NULL, false);
  as->src->tok = where.tok;
  run(as, NULL);
}

void asm_text(Asm *as, char *text, AsmWhere where) {
  cur_as = as;
  if (!as->text_cur.sec) {
    bool is_new;
    as->text_cur.sec = find_section(as, ".text", NULL, 0, &is_new);
  }
  as->prev = (Place){0};
  go_to(as, as->text_cur);
  assemble(as, text, where);
  as->text_cur = as->cur;
  flush(as, false);
}

void asm_statement(Asm *as, ObjSection *sec, char *text, AsmWhere where, AsmLabels *labels) {
  as->prev = (Place){0};
  go_to(as, (Place){sec_of(sec), 0});
  as->labels = labels;
  assemble(as, text, where);
  flush(as, false);
  as->labels = NULL;
}

void asm_finish(Asm *as) {
  cur_as = as;
  if (as->target->finish)
    as->target->finish(as);
  if (as->in_proc)
    asm_error(as, "the last .cfi_startproc has no .cfi_endproc");
  for (int i = 0; i < as->nsyms; i++) {
    AsmSym *s = as->order[i];
    if (s->common && s->local)
      put_in_bss(as, s, s->csize, s->calign);
  }
  flush(as, true);
}
