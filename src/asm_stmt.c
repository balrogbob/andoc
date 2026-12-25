// asm_stmt.c - asm statements of C functions (see asm_stmt.h).
//
// parse.c reads the statement and fills in the operands; asm_constraints then
// decides for each one, from its constraint and its type, whether it goes in a
// register, in memory, is a constant or a condition. The back ends choose the
// registers with asm_pick, put the values there and give the places to
// asm_emit, which writes them into the template and has the built-in assembler
// append the machine code to the function.
//
// The moves of values from and to the frame are assembler text too: there is
// one implementation of them for each machine, whatever the register class.
#include "asm_stmt.h"
#include <ctype.h>

static bool is_arm(void) { return target.arch == ARCH_ARM64; }

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI };
#define B(r) ((uint32_t)1 << (r))

int asm_sp(void) { return is_arm() ? 31 : RSP; }

void asm_outf(ByteBuf *b, char *fmt, ...) {
  char tmp[512];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
  va_end(ap);
  if (n < (int)sizeof tmp) {
    buf_write(b, tmp, n);
    return;
  }
  char *big = xcalloc(1, n + 1);
  va_start(ap, fmt);
  vsnprintf(big, n + 1, fmt, ap);
  va_end(ap);
  buf_write(b, big, n);
  free(big);
}

// --- Registers -------------------------------------------------------------

static char *x86_name64[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                               "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};

// Register reg of an x86 class for an access of size bytes ('h': bits 8 to 15).
static char *x86_reg(int cls, int reg, int size) {
  if (cls == AC_X87)
    return reg ? format("st(%d)", reg) : "st";
  if (cls == AC_MMX)
    return format("mm%d", reg);
  if (cls == AC_FP)
    return format("%s%d", size == 64 ? "zmm" : size == 32 ? "ymm" : "xmm", reg);
  if (reg >= 8)
    return format("r%d%s", reg, size == 1 ? "b" : size == 2 ? "w" : size == 4 ? "d" : "");
  char *n = x86_name64[reg] + 1;      // "ax", "si"
  if (size == 'h')
    return format("%ch", n[0]);
  if (size == 1)
    return reg < 4 ? format("%cl", n[0]) : format("%sl", n);
  return size == 2 ? n : format("%c%s", size == 4 ? 'e' : 'r', n);
}

static int decimal(char *s) {
  if (!isdigit((unsigned char)*s) || (*s == '0' && s[1]))
    return -1;
  int v = 0;
  for (; isdigit((unsigned char)*s) && v < 1000; s++)
    v = v * 10 + *s - '0';
  return *s ? -1 : v;
}

static bool one_of(char *name, char *list) {   // blank-separated list
  size_t n = strlen(name);
  for (char *p = list; (p = strstr(p, name)); p += n)
    if ((p == list || p[-1] == ' ') && (p[n] == ' ' || !p[n]))
      return n > 0;
  return false;
}

bool asm_register(char *name, int *cls, int *reg) {
  if (*name == '%' || *name == '#')
    name++;
  *cls = AC_NUM;
  *reg = 0;
  if (one_of(name, "cc memory redzone"))
    return true;
  if (is_arm()) {
    if (one_of(name, "nzcv fpsr fpcr ffr"))
      return true;
    *cls = AC_INT;
    static struct { char *name; int reg; } alias[] = {
      {"sp", 31}, {"wsp", 31}, {"lr", 30}, {"fp", 29}, {"ip0", 16}, {"ip1", 17},
    };
    for (int i = 0; i < 6; i++)
      if (!strcmp(name, alias[i].name)) {
        *reg = alias[i].reg;
        return true;
      }
    int n = *name ? decimal(name + 1) : -1;
    if (n < 0 || n > 31)
      return false;
    *reg = n;
    if (strchr("xw", *name))
      return n <= 30;
    *cls = *name == 'p' ? AC_NUM : AC_FP;    // SVE predicates: never used here
    return strchr("vqdshbzp", *name) != NULL;
  }
  if (one_of(name, "flags eflags rflags fpsr fpcr dirflag mxcsr"))
    return true;
  *cls = AC_INT;
  for (int r = 0; r < 16; r++)
    for (int size = 1; size <= 8; size *= 2)
      if (!strcmp(name, x86_reg(AC_INT, r, size)) || (r < 4 && !strcmp(name, x86_reg(AC_INT, r, 'h')))) {
        *reg = r;
        return true;
      }
  int n;
  if (startswith(name, "xmm") || startswith(name, "ymm") || startswith(name, "zmm")) {
    n = decimal(name + 3);
    *reg = n;
    *cls = n < 16 ? AC_FP : AC_NUM;    // zmm16 to zmm31: never used here
    return n >= 0 && n < 32;
  }
  if (!strcmp(name, "st")) {
    *cls = AC_X87;
    return true;
  }
  if (startswith(name, "st(") && name[3] >= '0' && name[3] < '8' && !strcmp(name + 4, ")")) {
    *cls = AC_X87;
    *reg = name[3] - '0';
    return true;
  }
  if (startswith(name, "mm") && (n = decimal(name + 2)) >= 0 && n < 8) {
    *cls = AC_MMX;
    *reg = n;
    return true;
  }
  if (*name == 'k' && (n = decimal(name + 1)) >= 0 && n < 8) {
    *cls = AC_NUM;
    return true;
  }
  return false;
}

bool asm_callee_saved(int cls, int reg) {
  if (is_arm())
    return cls == AC_INT ? reg >= 19 && reg <= 30 : cls == AC_FP && reg >= 8 && reg <= 15;
  if (target.ms_abi)
    return cls == AC_INT ? reg == RBX || (reg >= RBP && reg <= RDI) || reg >= 12 : cls == AC_FP && reg >= 6;
  return cls == AC_INT && (reg == RBX || reg == RBP || reg >= 12);
}

// All registers of a class that an operand may be given.
static uint32_t class_regs(int cls) {
  if (is_arm())
    // Not x18 (the platform's), x29 (frame pointer), x30 and sp.
    return cls == AC_INT ? 0x1FFBFFFF : cls == AC_FP ? 0xFFFFFFFF : 0;
  return cls == AC_INT ? 0xFFFF & ~B(RSP) : cls == AC_FP ? 0xFFFF : 0xFF;
}

// --- Constraints -----------------------------------------------------------

// What one alternative of a constraint allows.
typedef struct {
  uint32_t regs[AC_NUM];
  bool mem, base_only;
  char imm[24];
  int match;       // -1: none
  bool any;        // letters were read
} Alt;

static void add_imm(Alt *a, char c) {
  size_t n = strlen(a->imm);
  if (n + 1 < sizeof a->imm && !strchr(a->imm, c))
    a->imm[n] = c;
}

// Reads one letter (or more, for constraints of several letters) at p.
static char *read_letter(AsmStmt *s, AsmOperand *op, Alt *a, char *p) {
  char c = *p;
  a->any = true;
  switch (c) {
  case 'r':
    a->regs[AC_INT] |= class_regs(AC_INT);
    return p + 1;
  case 'm': case 'o': case 'V': case '<': case '>':
    a->mem = true;
    return p + 1;
  case 'g': case 'X':
    a->regs[AC_INT] |= class_regs(AC_INT);
    if (c == 'X')
      a->regs[AC_FP] |= class_regs(AC_FP);
    a->mem = true;
    add_imm(a, 'i');
    return p + 1;
  case 'p':                        // an address: a register holds it
    a->regs[AC_INT] |= class_regs(AC_INT);
    return p + 1;
  case 'i': case 'n': case 's':
    add_imm(a, c);
    return p + 1;
  case 'E': case 'F':              // floating constants go in a register or memory
    return p + 1;
  }
  if (c >= 'I' && c <= 'O') {
    add_imm(a, c);
    return p + 1;
  }
  if (is_arm()) {
    switch (c) {
    case 'w': a->regs[AC_FP] |= 0xFFFFFFFF; return p + 1;
    case 'x': a->regs[AC_FP] |= 0xFFFF; return p + 1;
    case 'y': a->regs[AC_FP] |= 0xFF; return p + 1;
    case 'k': a->regs[AC_INT] |= B(31); return p + 1;
    case 'Q': a->mem = a->base_only = true; return p + 1;
    case 'S': add_imm(a, 's'); return p + 1;
    case 'Z': case 'Y': add_imm(a, c); return p + 1;
    case 'U':
      if (p[1] == 'm' && p[2]) {    // Ump, Umq: memory for pairs
        a->mem = true;
        return p + 3;
      }
      if (p[1] == 'c' && p[2]) {    // Ucr and the like: a register
        a->regs[AC_INT] |= class_regs(AC_INT);
        return p + 3;
      }
      if (p[1] == 't' && p[2]) {    // Utv: a vector in memory, base register alone
        a->mem = a->base_only = true;
        return p + 3;
      }
    }
  } else {
    switch (c) {
    case 'q': case 'R': case 'l':
      a->regs[AC_INT] |= c == 'R' ? 0xFF & ~B(RSP) : class_regs(AC_INT);
      return p + 1;
    case 'Q': a->regs[AC_INT] |= B(RAX) | B(RBX) | B(RCX) | B(RDX); return p + 1;
    case 'a': a->regs[AC_INT] |= B(RAX); return p + 1;
    case 'b': a->regs[AC_INT] |= B(RBX); return p + 1;
    case 'c': a->regs[AC_INT] |= B(RCX); return p + 1;
    case 'd': a->regs[AC_INT] |= B(RDX); return p + 1;
    case 'S': a->regs[AC_INT] |= B(RSI); return p + 1;
    case 'D': a->regs[AC_INT] |= B(RDI); return p + 1;
    case 'A': a->regs[AC_INT] |= B(RAX) | B(RDX); return p + 1;
    case 'U': a->regs[AC_INT] |= target.ms_abi ? 0x0F07 : 0x0FC7; return p + 1;
    case 'x': case 'v': a->regs[AC_FP] |= class_regs(AC_FP); return p + 1;
    case 'f': a->regs[AC_X87] |= 0xFF; return p + 1;
    case 't': a->regs[AC_X87] |= 1; return p + 1;
    case 'u': a->regs[AC_X87] |= 2; return p + 1;
    case 'y': a->regs[AC_MMX] |= 0xFF; return p + 1;
    case 'e': case 'Z': add_imm(a, c); return p + 1;
    case 'G': case 'C': return p + 1;   // floating constants, as E
    case 'W':                       // We, Wz: a 32-bit constant that is extended; Wd, Wf...
      add_imm(a, p[1] == 'e' || p[1] == 'd' ? 'e' : 'Z');
      return p[1] ? p + 2 : p + 1;
    case 'Y':
      a->regs[AC_FP] |= p[1] == 'z' ? 1 : class_regs(AC_FP);
      return p[1] ? p + 2 : p + 1;
    }
  }
  error_tok(op->tok, c == 'k' ? "mask registers are not supported in 'asm' operands"
                              : "invalid letter '%c' in the constraint \"%s\" of an 'asm' operand", c, op->constraint);
  (void)s;
}

// Reads alternative k of op's constraint, false if there is none.
static bool read_alt(AsmStmt *s, AsmOperand *op, int k, Alt *a) {
  char *p = op->constraint;
  memset(a, 0, sizeof *a);
  a->match = -1;
  for (; k > 0; k--) {
    p = strchr(p, ',');
    if (!p)
      return false;
    p++;
  }
  while (*p && *p != ',') {
    if (strchr("=+&%?!^$ \t*", *p)) {
      p++;
    } else if (*p == '#') {          // the rest only guides register preference
      while (*p && *p != ',')
        p++;
    } else if (isdigit((unsigned char)*p) || *p == '[') {
      int n = -1;
      if (*p == '[') {
        char *end = strchr(p, ']');
        if (!end)
          error_tok(op->tok, "missing close brace for named operand");
        for (int i = 0; i < s->nops; i++)
          if (s->ops[i].name && !strncmp(s->ops[i].name, p + 1, end - p - 1) && !s->ops[i].name[end - p - 1])
            n = i;
        if (n < 0)
          error_tok(op->tok, "undefined named operand '%.*s'", (int)(end - p - 1), p + 1);
        p = end + 1;
      } else {
        n = (int)strtol(p, &p, 10);
      }
      if (op->is_out)
        error_tok(op->tok, "matching constraint not valid in output operand");
      if (n >= s->nout)
        error_tok(op->tok, "matching constraint references invalid operand number");
      a->match = n;
      a->any = true;
    } else {
      p = read_letter(s, op, a, p);
    }
  }
  return true;
}

static bool is_fp_type(Type *t) {
  return t->kind == TY_FLOAT || t->kind == TY_DOUBLE || t->kind == TY_LDOUBLE || t->kind == TY_VECTOR;
}

static bool logical_imm(uint64_t v, int bits) {
  if (bits == 32) {
    if (v >> 32 && v >> 31 != 0x1FFFFFFFF)
      return false;
    v = (v & 0xFFFFFFFF) | v << 32;
  }
  // A repeated element of 2 to 64 bits that is a rotated run of ones.
  if (v == 0 || ~v == 0)
    return false;
  // (clang 18 -O2 computes a loop that tries n = 2, 4... with rotations wrongly.)
  int n = 64;
  for (int h = 32; h >= 2; h /= 2) {
    uint64_t low = ((uint64_t)1 << h) - 1;
    if ((v & low) != (v >> h & low))
      break;
    n = h;
  }
  uint64_t mask = n == 64 ? ~(uint64_t)0 : ((uint64_t)1 << n) - 1, e = v & mask;
  uint64_t edges = e ^ ((e >> 1 | e << (n - 1)) & mask);
  edges &= edges - 1;
  return edges && !(edges & (edges - 1));
}

static bool mov_imm(uint64_t v, int bits) {
  if (bits == 32)
    v &= 0xFFFFFFFF;
  uint64_t inv = bits == 32 ? ~v & 0xFFFFFFFF : ~v;
  for (int sh = 0; sh < bits; sh += 16)
    if (!(v & ~((uint64_t)0xFFFF << sh)) || !(inv & ~((uint64_t)0xFFFF << sh)))
      return true;
  return logical_imm(v, bits);
}

static bool add_sub_imm(int64_t v) { return v >= 0 && (v < 4096 || (v < 4096 << 12 && !(v & 4095))); }

bool asm_imm_ok(AsmOperand *op, Obj *sym, int64_t v) {
  for (char *p = op->imm; p && *p; p++) {
    if (*p == 'i')
      return true;
    if (sym) {
      if (*p == 's' || (*p == 'e' && !target.pic))
        return true;
      continue;
    }
    if (*p == 'n')
      return true;
    if (is_arm()) {
      switch (*p) {
      case 'I': if (add_sub_imm(v)) return true; break;
      case 'J': if (v != INT64_MIN && add_sub_imm(-v)) return true; break;
      case 'K': if (logical_imm((uint64_t)v, 32)) return true; break;
      case 'L': if (logical_imm((uint64_t)v, 64)) return true; break;
      case 'M': if (mov_imm((uint64_t)v, 32)) return true; break;
      case 'N': if (mov_imm((uint64_t)v, 64)) return true; break;
      case 'Z': case 'Y': if (v == 0) return true; break;
      }
      continue;
    }
    switch (*p) {
    case 'I': if (v >= 0 && v < 32) return true; break;
    case 'J': if (v >= 0 && v < 64) return true; break;
    case 'K': if (v == (int8_t)v) return true; break;
    case 'L': if (v == 0xFF || v == 0xFFFF || v == 0xFFFFFFFF) return true; break;
    case 'M': if (v >= 0 && v < 4) return true; break;
    case 'N': if (v >= 0 && v < 256) return true; break;
    case 'O': if (v >= 0 && v < 128) return true; break;
    case 'e': if (v == (int32_t)v) return true; break;
    case 'Z': if (v == (uint32_t)v) return true; break;
    }
  }
  return false;
}

int vector_regs(Type *ty, int *size) {
  if (ty->kind == TY_VECTOR) {
    *size = ty->size;
    return 1;
  }
  int n = 0;
  if (ty->kind == TY_ARRAY) {
    n = ty->array_len > 0 && ty->array_len <= 4 ? ty->array_len * vector_regs(ty->base, size) : 0;
  } else if (ty->kind == TY_STRUCT) {
    for (Member *m = ty->members; m; m = m->next) {
      int one = 0, k = vector_regs(m->ty, &one);
      if (!k || (n && one != *size) || m->offset != n * one)
        return 0;
      n += k;
      *size = one;
    }
  }
  return n <= 4 && n * *size == ty->size ? n : 0;
}

// Settles op as a register of alternative a, if one can hold its type.
static bool take_reg(AsmOperand *op, Alt *a) {
  int size = op->size;
  bool scalar = size == 1 || size == 2 || size == 4 || size == 8;
  bool fp = is_fp_type(op->ty);
  bool x87 = op->ty->kind == TY_LDOUBLE && !target.long_double_is_quad && !target.long_double_is_double;
  int part = 0, nvec = is_arm() ? vector_regs(op->ty, &part) : 0;
  if (nvec > 1 && a->regs[AC_FP]) {
    // A list of registers, for the template's %S0 to %V0.
    op->kind = AO_REG;
    op->cls = AC_FP;
    op->regs = a->regs[AC_FP];
    for (int i = 1; i < nvec; i++)
      op->regs &= a->regs[AC_FP] >> i;
    op->pair = op->mem_ok = false;
    op->list = nvec;
    return op->regs != 0;
  }
  static const int order[2][AC_NUM] = {{AC_INT, AC_FP, AC_MMX, AC_X87}, {AC_FP, AC_X87, AC_INT, AC_MMX}};
  for (int i = 0; i < AC_NUM; i++) {
    int c = order[fp][i];
    uint32_t regs = a->regs[c];
    bool pair = false;
    if (!regs)
      continue;
    if (c == AC_INT) {
      if (size == 16 && !x87) {
        pair = true;
        regs &= is_arm() ? 0x05505555 : (regs & (B(RAX) | B(RDX))) == (B(RAX) | B(RDX)) ? B(RAX) : 0;
      } else if (!scalar) {
        continue;
      }
      if (!is_arm() && regs == (B(RAX) | B(RDX)))   // "A" of a value that needs one register
        regs = B(RAX);
    } else if (c == AC_FP) {
      if (x87 || !(scalar || size == 16 || (size == 32 && !is_arm() && op->ty->kind == TY_VECTOR)))
        continue;
    } else if (c == AC_X87) {
      if (!fp || op->ty->kind == TY_VECTOR || (size == 16 && !x87))   // a binary128 does not fit an x87 register
        continue;
    } else if (size != 8) {
      continue;
    }
    if (!regs)
      continue;
    op->kind = AO_REG;
    op->cls = c;
    op->regs = regs;
    op->pair = pair;
    op->mem_ok = a->mem && !a->base_only;
    return true;
  }
  return false;
}

// Cost of alternative a for op, -1 if it cannot be used.
static int alt_cost(AsmStmt *s, AsmOperand *op, Alt *a) {
  AsmOperand t = *op;
  t.imm = a->imm;
  if (op->has_imm && *a->imm && asm_imm_ok(&t, op->imm_sym, op->imm_val))
    return 0;
  if (a->match >= 0)
    return s->ops[a->match].is_out ? 0 : -1;
  if (take_reg(&t, a))
    return op->has_imm && *a->imm ? 1 : 0;
  if (a->mem)
    return 2;
  return -1;
}

static void settle(AsmStmt *s, AsmOperand *op, Alt *a) {
  op->imm = *a->imm ? xstrndup(a->imm, strlen(a->imm)) : NULL;
  op->match = a->match;
  if (a->match >= 0) {
    AsmOperand *o = &s->ops[a->match];
    op->imm = NULL;
    op->kind = o->kind;
    op->cls = o->cls;
    op->regs = o->regs;
    op->pair = o->pair;
    op->list = o->list;
    if (o->kind == AO_FLAG)
      error_tok(op->tok, "a flag output cannot be matched");
    return;
  }
  if (take_reg(op, a))
    return;
  if (a->mem) {
    op->kind = AO_MEM;
    op->base_only = a->base_only;
    // "g" of a constant that is no lvalue stays a constant.
    if (op->has_imm && op->imm)
      op->kind = AO_IMM;
    return;
  }
  if (op->imm && !op->is_out && op->size <= 8 && !is_fp_type(op->ty)) {
    op->kind = AO_IMM;
    return;
  }
  error_tok(op->tok, "impossible constraint in 'asm'");
}

static bool flag_name(char *c) {
  if (is_arm())
    return one_of(c, "eq ne cs hs cc lo mi pl vs vc hi ls ge lt gt le");
  return one_of(c, "a ae b be c e g ge l le na nae nb nbe nc ne ng nge nl nle no np ns nz o p s z");
}

void asm_constraints(AsmStmt *s) {
  if (s->nops > 30)
    error_tok(s->tok, "more than 30 operands in 'asm'");
  int nalt = 0;
  for (int i = 0; i < s->nops; i++) {
    AsmOperand *op = &s->ops[i];
    op->match = -1;
    char *c = op->constraint;
    for (int j = 0; j < i && op->name; j++)
      if (s->ops[j].name && !strcmp(s->ops[j].name, op->name))
        error_tok(op->tok, "duplicate 'asm' operand name '%s'", op->name);
    op->early = strchr(c, '&') != NULL;
    if (op->is_out && startswith(c, "=@cc")) {
      op->kind = AO_FLAG;
      op->flag = c + 4;
      op->regs = class_regs(AC_INT);
      if (!flag_name(op->flag))
        error_tok(op->tok, "unknown 'asm' flag output '%s'", op->flag);
      continue;
    }
    if (op->is_out && *c != '=' && *c != '+' && !strchr(c, '=') && !strchr(c, '+'))
      error_tok(op->tok, "output operand constraint lacks '='");
    if (op->is_out)
      op->is_in = strchr(c, '+') != NULL;
    else if (strchr(c, '=') || strchr(c, '+'))
      error_tok(op->tok, "input operand constraint contains '%c'", strchr(c, '=') ? '=' : '+');
    int n = 1;
    for (char *p = c; *p; p++)
      n += *p == ',';
    if (nalt && n != nalt)
      error_tok(op->tok, "operand constraints for 'asm' differ in number of alternatives");
    nalt = n;
  }

  // The first alternative with the lowest cost, for all operands together.
  int best = 0, best_cost = -1;
  for (int k = 0; k < nalt; k++) {
    int cost = 0;
    for (int i = 0; i < s->nops && cost >= 0; i++) {
      Alt a;
      if (s->ops[i].kind == AO_FLAG || !read_alt(s, &s->ops[i], k, &a))
        continue;
      int c = alt_cost(s, &s->ops[i], &a);
      cost = c < 0 ? -1 : cost + c;
    }
    if (cost >= 0 && (best_cost < 0 || cost < best_cost)) {
      best = k;
      best_cost = cost;
    }
  }
  for (int i = 0; i < s->nops; i++) {
    AsmOperand *op = &s->ops[i];
    Alt a;
    if (op->kind == AO_FLAG || !read_alt(s, op, best, &a))
      continue;
    if (!a.any)
      error_tok(op->tok, "impossible constraint in 'asm'");
    settle(s, op, &a);
  }
}

// --- The template ----------------------------------------------------------

int asm_new_id(void) {
  static int id;
  return ++id;
}

char *asm_label_name(int id, int label) { return format(".Lasm.%d.%d", id, label); }

// The assembler reads other names than C's in quotes.
static char *sym_text(Obj *sym) {
  char *n = obj_symbol_name(sym);
  for (char *p = n; *p; p++)
    if (!isalnum((unsigned char)*p) && !strchr("_.$", *p))
      return format("\"%s\"", n);
  return n;
}

static void put_const(ByteBuf *b, AsmLoc *l) {
  if (!l->sym)
    asm_outf(b, "%lld", (long long)l->val);
  else if (l->val)
    asm_outf(b, "%s%+lld", sym_text(l->sym), (long long)l->val);
  else
    asm_outf(b, "%s", sym_text(l->sym));
}

static noreturn void bad_modifier(AsmStmt *s, char m) {
  if (m)
    error_tok(s->tok, "invalid 'asm': invalid operand for code '%c'", m);
  error_tok(s->tok, "invalid 'asm': invalid operand");
}

static void put_x86(AsmStmt *s, ByteBuf *b, AsmOperand *op, AsmLoc *l, char m) {
  if (m && !strchr("bhwkqxtgcnPpalzHVA", m))
    error_tok(s->tok, "invalid 'asm': invalid operand code '%c'", m);
  if (m == 'z') {
    if (l->kind == AO_REG && op->cls == AC_X87)
      asm_outf(b, "%s", op->size == 4 ? "s" : op->size == 8 ? "l" : "t");
    else
      asm_outf(b, "%s", op->size == 1 ? "b" : op->size == 2 ? "w" : op->size == 4 ? "l" : "q");
    return;
  }
  if (l->kind == AO_IMM) {
    if (m == 'n') {
      if (l->sym)
        bad_modifier(s, m);
      asm_outf(b, "%lld", (long long)(0 - (uint64_t)l->val));
      return;
    }
    if (m == 'a') {
      put_const(b, l);
      if (l->sym)
        asm_outf(b, "(%%rip)");
      return;
    }
    if (!m || !strchr("cPpl", m))
      asm_outf(b, "$");
    put_const(b, l);
    return;
  }
  if (l->kind == AO_MEM) {
    AsmLoc d = *l;
    if (m == 'H')
      d.val += 8;
    if (m == 'A')
      asm_outf(b, "*");
    if (d.sym || d.val || d.base < 0)
      put_const(b, &d);
    if (d.sym) {
      asm_outf(b, "(%%rip)");
      return;
    }
    asm_outf(b, "(");
    if (d.base >= 0)
      asm_outf(b, "%%%s", x86_name64[d.base]);
    if (d.index >= 0)
      asm_outf(b, ",%%%s,%d", x86_name64[d.index], d.scale);
    asm_outf(b, ")");
    return;
  }
  int size = op->size;
  switch (m) {
  case 'b': size = 1; break;
  case 'w': size = 2; break;
  case 'k': size = 4; break;
  case 'q': case 'a': case 'A': case 'p': case 'P': size = 8; break;
  case 'x': size = 16; break;
  case 't': size = 32; break;
  case 'g': size = 64; break;
  case 'h':
    if (op->cls != AC_INT || l->reg > RBX)
      error_tok(s->tok, "extended registers have no high halves");
    size = 'h';
    break;
  }
  if (op->cls == AC_INT && size == 16) {      // __int128: the low half, or with H the high one
    asm_outf(b, "%%%s", x86_name64[m == 'H' ? RDX : l->reg]);
    return;
  }
  if (m && strchr("xtg", m) && op->cls != AC_FP)
    bad_modifier(s, m);
  char *n = x86_reg(op->cls, l->reg, size);
  asm_outf(b, m == 'a' ? "(%%%s)" : m == 'A' ? "*%%%s" : m == 'V' ? "%s" : "%%%s", n);
}

static void put_arm64(AsmStmt *s, ByteBuf *b, AsmOperand *op, AsmLoc *l, char m) {
  if (m && !strchr("wxbhsdqacZHnLASTUV", m))
    error_tok(s->tok, "invalid 'asm': invalid operand prefix '%%%c'", m);
  if (l->kind == AO_IMM) {
    if (m && strchr("wx", m) && !l->sym && !l->val) {
      asm_outf(b, "%czr", m);
      return;
    }
    if (m == 'n') {
      asm_outf(b, "%lld", (long long)(0 - (uint64_t)l->val));
      return;
    }
    if (m == 'L')
      asm_outf(b, ":lo12:");
    put_const(b, l);
    return;
  }
  if (l->kind == AO_MEM) {
    asm_outf(b, l->base == 31 ? "[sp" : "[x%d", l->base);
    if (l->index >= 0)
      asm_outf(b, l->scale > 1 ? ", x%d, lsl %d" : ", x%d", l->index, __builtin_ctz(l->scale));
    else if (l->val)
      asm_outf(b, ", %lld", (long long)l->val);
    asm_outf(b, "]");
    return;
  }
  if (op->cls == AC_FP) {
    if (m >= 'S' && m <= 'V') {   // one of consecutive registers
      asm_outf(b, "v%d", l->reg + m - 'S');
      return;
    }
    if (m && !strchr("bhsdqZ", m))
      bad_modifier(s, m);
    asm_outf(b, "%c%d", m == 'Z' ? 'z' : m ? m : 'v', l->reg);
    return;
  }
  if (m && !strchr("wxaHc", m))
    bad_modifier(s, m);
  char *f = m == 'a' ? "[%c%d]" : "%c%d";
  int r = l->reg + (m == 'H');
  if (r == 31)
    asm_outf(b, m == 'w' ? "wsp" : m == 'a' ? "[sp]" : "sp");
  else
    asm_outf(b, f, m == 'w' ? 'w' : 'x', r);
}

// Writes the template with the operands at loc to b; without b, only checks it.
static void expand(AsmStmt *s, AsmLoc *loc, int id, ByteBuf *b) {
  static int unique;
  bool counted = false;
  int nplus = 0, in_braces = 0;
  for (int i = 0; i < s->nout; i++)
    nplus += s->ops[i].is_in;
  for (char *p = s->text; *p; p++) {
    if (!is_arm()) {
      // {att|intel}: the first one.
      if (*p == '{') {
        in_braces = 1;
        continue;
      }
      if (*p == '|' && in_braces) {
        while (p[1] && p[1] != '}')
          p += *p == '%' && p[1] ? 2 : 1;
        continue;
      }
      if (*p == '}' && in_braces) {
        in_braces = 0;
        continue;
      }
    }
    if (*p != '%') {
      if (b)
        buf_u8(b, *p);
      continue;
    }
    p++;
    if (*p == '%' || (!is_arm() && *p && strchr("{|}*", *p))) {
      if (b)
        buf_u8(b, *p);
      continue;
    }
    if (*p == '=') {                 // a number that no other statement has
      if (b) {
        if (!counted)
          unique++;
        counted = true;
        asm_outf(b, "%d", unique);
      }
      continue;
    }
    char m = 0;
    if (isalpha((unsigned char)*p))
      m = *p++;
    int n = -1;
    if (*p == '[') {
      char *end = strchr(p, ']');
      if (!end)
        error_tok(s->tok, "missing close brace for named operand");
      int len = (int)(end - p - 1);
      for (int i = 0; i < s->nops; i++)
        if (s->ops[i].name && !strncmp(s->ops[i].name, p + 1, len) && !s->ops[i].name[len])
          n = i;
      for (int i = 0; n < 0 && i < s->nlabels; i++)
        if (!strncmp(s->labels[i], p + 1, len) && !s->labels[i][len])
          n = s->nops + nplus + i;
      if (n < 0)
        error_tok(s->tok, "undefined named operand '%.*s'", len, p + 1);
      p = end;
    } else if (isdigit((unsigned char)*p)) {
      n = (int)strtol(p, &p, 10);
      p--;
    } else if (m) {
      error_tok(s->tok, "invalid 'asm': operand number missing after %%-letter");
    } else {
      error_tok(s->tok, "invalid 'asm': invalid %%-code");
    }
    if (n >= s->nops) {
      n -= s->nops + nplus;
      if (n < 0 || n >= s->nlabels)
        error_tok(s->tok, "invalid 'asm': operand number out of range");
      if (m && m != 'l')
        bad_modifier(s, m);
      if (b)
        asm_outf(b, "%s", asm_label_name(id, n));
      continue;
    }
    AsmOperand op = s->ops[n];
    if (op.kind == AO_FLAG)
      error_tok(s->tok, "invalid 'asm': invalid use of flag output");
    if (!b)
      continue;
    if (is_arm())
      put_arm64(s, b, &op, &loc[n], m);
    else
      put_x86(s, b, &op, &loc[n], m);
  }
}

void asm_check_template(AsmStmt *s) {
  if (!s->basic)
    expand(s, NULL, 0, NULL);
}

char *asm_text_of(AsmStmt *s, AsmLoc *loc, int id) {
  if (s->basic)
    return s->text;
  ByteBuf b = {0};
  expand(s, loc, id, &b);
  buf_u8(&b, 0);
  return (char *)b.data;
}

// --- Choosing registers ----------------------------------------------------

// The registers of p when it starts at reg.
static uint32_t reg_mask(const AsmPick *p, int reg) {
  uint32_t m = B(reg);
  for (int i = 1; i < p->list; i++)
    m |= B(reg + i);
  if (p->pair)
    m |= is_arm() ? B(reg + 1) : B(RDX);
  return m;
}

// Whether p and q, which has its register, cannot both use the registers m.
static bool picks_clash(const AsmPick *p, uint32_t m, const AsmPick *q) {
  if (p->cls != q->cls || !(m & reg_mask(q, q->reg)))
    return false;
  if (p->in && q->in && !(p->in_id >= 0 && p->in_id == q->in_id && !p->out && !q->out))
    return true;
  if (p->out && q->out)
    return true;
  return (p->out && p->early && q->in) || (q->out && q->early && p->in);
}

bool asm_pick(AsmPick *p, int n, const uint32_t *clobber, const uint32_t *busy,
              const uint32_t *owned, uint32_t *save) {
  for (int i = 0; i < n; i++)
    p[i].reg = -1;
  for (int c = 0; c < AC_NUM; c++)
    save[c] = 0;
  for (int done = 0; done < n; done++) {
    // The operand with the fewest choices comes first, then one that has a place.
    int i = -1, few = 0;
    for (int j = 0; j < n; j++) {
      if (p[j].reg >= 0)
        continue;
      int k = 4 * __builtin_popcount(p[j].allowed & ~clobber[p[j].cls]) + 2 * (p[j].in_reg < 0) + (p[j].out_reg < 0);
      if (i < 0 || k < few) {
        i = j;
        few = k;
      }
    }
    AsmPick *q = &p[i];
    int best = -1, best_cost = 0;
    for (int r = 0; r < 32; r++) {
      if (!(q->allowed >> r & 1))
        continue;
      uint32_t m = reg_mask(q, r);
      if (m & clobber[q->cls])
        continue;
      bool clash = false;
      for (int j = 0; j < n && !clash; j++)
        clash = p[j].reg >= 0 && picks_clash(q, m, &p[j]);
      if (clash)
        continue;
      int cost = 0;
      if (m & busy[q->cls] && !(q->in_reg == r && !q->out))
        cost += 1000;
      for (int k = 0; k < 32; k++)
        if (m >> k & 1 && asm_callee_saved(q->cls, k) && !(owned[q->cls] >> k & 1))
          cost += 100;
      if (q->in_reg == r && (q->in_dies || !q->out))
        cost -= 40;
      if (q->out_reg == r)
        cost -= 40;
      for (int j = 0; j < n; j++)
        if (j != i && p[j].cls == q->cls && (p[j].in_reg == r || p[j].out_reg == r))
          cost += 8;
      if (is_arm() && q->cls == AC_INT && r == 17)
        cost += 16;    // the last scratch register, for frame offsets out of reach
      if (best < 0 || cost < best_cost) {
        best = r;
        best_cost = cost;
      }
    }
    if (best < 0)
      return false;
    q->reg = best;
    if (!(q->in_reg == best && !q->out))
      save[q->cls] |= reg_mask(q, best) & busy[q->cls];
  }
  return true;
}

void asm_check_fixed(AsmStmt *s) {
  AsmPick *p = xcalloc(s->nops + 1, sizeof(AsmPick));
  uint32_t none[AC_NUM] = {0}, save[AC_NUM];
  int n = 0;
  for (int i = 0; i < s->nops; i++) {
    AsmOperand *op = &s->ops[i];
    if (op->kind != AO_REG || op->match >= 0 || op->mem_ok || op->imm || op->cls > AC_FP ||
        __builtin_popcount(op->regs) != 1 || (op->cls == AC_INT && op->regs == B(asm_sp())))
      continue;
    AsmPick q = {.cls = op->cls, .allowed = op->regs, .pair = op->pair, .list = op->list, .in = op->is_in, .out = op->is_out,
                 .early = op->early, .in_reg = -1, .out_reg = -1, .in_id = -1};
    for (int j = s->nout; j < s->nops; j++)
      q.in |= s->ops[j].match == i;
    p[n++] = q;
  }
  if (!asm_pick(p, n, s->clobber, none, none, save))
    error_tok(s->tok, "'asm' operand has impossible constraints");
  free(p);
}

// --- Moves -----------------------------------------------------------------

// Whether moves are those of AVX: of whole ymm registers.
static bool avx(void) { return !is_arm() && (opt_isa & ISA_AVX); }

static void one_move(ByteBuf *b, int cls, int d, int s) {
  if (is_arm())
    asm_outf(b, cls == AC_INT ? "mov x%d, x%d\n" : "mov v%d.16b, v%d.16b\n", d, s);
  else if (cls == AC_INT)
    asm_outf(b, "movq %%%s, %%%s\n", x86_name64[s], x86_name64[d]);
  else
    asm_outf(b, avx() ? "vmovaps %%ymm%d, %%ymm%d\n" : "movaps %%xmm%d, %%xmm%d\n", s, d);
}

static void swap(ByteBuf *b, int cls, int r, int s) {
  if (!is_arm() && cls == AC_INT) {
    asm_outf(b, "xchgq %%%s, %%%s\n", x86_name64[r], x86_name64[s]);
    return;
  }
  for (int i = 0; i < 3; i++) {
    int d = i == 1 ? s : r, o = i == 1 ? r : s;
    if (avx())
      asm_outf(b, "vxorps %%ymm%d, %%ymm%d, %%ymm%d\n", o, d, d);
    else if (!is_arm())
      asm_outf(b, "xorps %%xmm%d, %%xmm%d\n", o, d);
    else if (cls == AC_INT)
      asm_outf(b, "eor x%d, x%d, x%d\n", d, d, o);
    else
      asm_outf(b, "eor v%d.16b, v%d.16b, v%d.16b\n", d, d, o);
  }
}

void asm_moves(ByteBuf *b, AsmMove *m, int n) {
  int left = 0;
  for (int i = 0; i < n; i++)
    if (m[i].dst == m[i].src)
      m[i].dst = -1;
    else
      left++;
  while (left > 0) {
    bool progress = false;
    for (int i = 0; i < n; i++) {
      if (m[i].dst < 0)
        continue;
      bool blocked = false;
      for (int j = 0; j < n; j++)
        blocked |= j != i && m[j].dst >= 0 && m[j].cls == m[i].cls && m[j].src == m[i].dst;
      if (blocked)
        continue;
      one_move(b, m[i].cls, m[i].dst, m[i].src);
      m[i].dst = -1;
      left--;
      progress = true;
    }
    if (progress)
      continue;
    // Only cycles are left: a swap settles one move of the cycle.
    int i = 0;
    while (m[i].dst < 0)
      i++;
    int cls = m[i].cls, d = m[i].dst, s = m[i].src;
    swap(b, cls, d, s);
    for (int j = 0; j < n; j++) {
      if (m[j].dst < 0 || m[j].cls != cls)
        continue;
      if (m[j].src == s)
        m[j].src = d;
      else if (m[j].src == d)
        m[j].src = s;
      if (m[j].src == m[j].dst) {
        m[j].dst = -1;
        left--;
      }
    }
  }
}

// Register reg = v
void asm_const(ByteBuf *b, int reg, int64_t v) {
  if (!is_arm()) {
    if (v >= 0 && v == (uint32_t)v)
      asm_outf(b, "movl $%lld, %%%s\n", (long long)v, x86_reg(AC_INT, reg, 4));
    else
      asm_outf(b, v == (int32_t)v ? "movq $%lld, %%%s\n" : "movabsq $%lld, %%%s\n", (long long)v, x86_name64[reg]);
    return;
  }
  asm_outf(b, v < 0 ? "movn x%d, #%lld\n" : "movz x%d, #%lld\n", reg, (long long)((v < 0 ? ~v : v) & 0xFFFF));
  for (int sh = 16; sh < 64; sh += 16)
    if ((v >> sh & 0xFFFF) != (v < 0 ? 0xFFFF : 0))
      asm_outf(b, "movk x%d, #%lld, lsl #%d\n", reg, (long long)(v >> sh & 0xFFFF), sh);
}

// The aarch64 address base + disp for an access of size bytes, with x<tmp> for
// an offset out of reach.
static char *arm_addr(ByteBuf *b, int size, int base, int64_t disp, int tmp) {
  char *bn = base == 31 ? "sp" : format("x%d", base);
  if ((disp >= -256 && disp < 256) || (disp >= 0 && disp % size == 0 && disp / size < 4096))
    return format("[%s, #%lld]", bn, (long long)disp);
  asm_const(b, tmp, disp);
  return format("[%s, x%d]", bn, tmp);
}

static char arm_letter(int cls, int size) {
  return cls == AC_INT ? (size == 8 ? 'x' : 'w') : size == 16 ? 'q' : size == 8 ? 'd' : 's';
}

static void load_tmp(ByteBuf *b, int cls, int reg, int size, int base, int64_t disp, int tmp) {
  if (cls == AC_INT)
    size = 8;                 // values in the frame are extended
  if (is_arm()) {
    char *a = arm_addr(b, size, base, disp, cls == AC_INT ? reg : tmp);
    asm_outf(b, "ldr %c%d, %s\n", arm_letter(cls, size), reg, a);
    return;
  }
  char *bn = x86_name64[base];
  if (cls == AC_X87)
    asm_outf(b, "fld%s %lld(%%%s)\n", size == 4 ? "s" : size == 8 ? "l" : "t", (long long)disp, bn);
  else
    asm_outf(b, "%s%s %lld(%%%s), %%%s\n", cls == AC_FP && avx() ? "v" : "", size >= 16 ? "movups" : "movq", (long long)disp, bn, x86_reg(cls, reg, size));
}

static void store_tmp(ByteBuf *b, int cls, int reg, int size, int base, int64_t disp, int tmp) {
  if (is_arm()) {
    char *a = arm_addr(b, size, base, disp, tmp);
    char *op = cls == AC_INT && size == 1 ? "strb" : cls == AC_INT && size == 2 ? "strh" : "str";
    asm_outf(b, "%s %c%d, %s\n", op, arm_letter(cls, size), reg, a);
    return;
  }
  char *bn = x86_name64[base];
  if (cls == AC_X87) {
    asm_outf(b, "fstp%s %lld(%%%s)\n", size == 4 ? "s" : size == 8 ? "l" : "t", (long long)disp, bn);
    return;
  }
  char *op = cls == AC_MMX ? "movq"
             : cls == AC_FP ? (size >= 16 ? "movups" : size == 8 ? "movsd" : size == 4 ? "movss" : "pextrw $0,")
             : size == 1 ? "movb" : size == 2 ? "movw" : size == 4 ? "movl" : "movq";
  asm_outf(b, "%s%s %%%s, %lld(%%%s)\n", cls == AC_FP && avx() ? "v" : "", op, x86_reg(cls, reg, size), (long long)disp, bn);
}

void asm_load(ByteBuf *b, int cls, int reg, int size, int base, int64_t disp) {
  load_tmp(b, cls, reg, size, base, disp, 17);
}

void asm_store(ByteBuf *b, int cls, int reg, int size, int base, int64_t disp) {
  store_tmp(b, cls, reg, size, base, disp, cls == AC_INT && reg == 17 ? 16 : 17);
}

void asm_flag(ByteBuf *b, AsmOperand *op, int reg) {
  if (is_arm())
    asm_outf(b, "cset w%d, %s\n", reg, op->flag);
  else
    asm_outf(b, "set%s %%%s\n", op->flag, x86_reg(AC_INT, reg, 1));
}

void asm_extend8(ByteBuf *b, int reg) {
  asm_outf(b, "movzbl %%%s, %%%s\n", x86_reg(AC_INT, reg, 1), x86_reg(AC_INT, reg, 4));
}

void asm_emit_buf(ObjFile *o, ObjSection *sec, ByteBuf *b, Token *tok) {
  if (!b->len)
    return;
  buf_u8(b, 0);
  asm_statement(asm_of(o), sec, (char *)b->data, (AsmWhere){.tok = tok}, NULL);
  b->len = 0;
}

// --- The statement and its goto labels ---------------------------------------

typedef struct {
  AsmRefs *refs;
  int id, nlabels;
} LabelCtx;

static int label_index(LabelCtx *c, char *name) {
  int id, k;
  if (c->nlabels && startswith(name, ".Lasm.") && sscanf(name + 6, "%d.%d", &id, &k) == 2 && id == c->id)
    return k;
  return -1;
}

static bool is_goto_label(void *ctx, char *name) { return label_index(ctx, name) >= 0; }

static void refer_label(void *ctx, ObjSection *sec, uint64_t offset, int reloc, char *name, int64_t addend) {
  LabelCtx *c = ctx;
  AsmRefs *r = c->refs;
  if (r->n == r->cap) {
    r->cap = r->cap ? 2 * r->cap : 8;
    r->ref = realloc(r->ref, sizeof(AsmRef) * r->cap);
  }
  r->ref[r->n++] = (AsmRef){sec, offset, reloc, c->id, label_index(c, name), addend};
}

static bool blank(char *s) { return !s[strspn(s, " \t\n;")]; }

void asm_emit(ObjFile *o, ObjSection *sec, AsmStmt *s, AsmLoc *loc, AsmRefs *refs, int id) {
  if (blank(s->text))
    return;
  LabelCtx c = {refs, id, s->nlabels};
  AsmLabels l = {&c, is_goto_label, refer_label};
  asm_statement(asm_of(o), sec, asm_text_of(s, loc, id), (AsmWhere){.tok = s->tok}, s->nlabels ? &l : NULL);
}

void asm_bind_label(ObjFile *o, AsmRefs *refs, int id, int label, ObjSection *sec, uint64_t pos) {
  const AsmTarget *t = is_arm() ? &asm_arm64 : &asm_x86_64;
  ObjSymbol *sym = NULL;
  for (int i = 0; i < refs->n; i++) {
    AsmRef *r = &refs->ref[i];
    if (r->id != id || r->label != label)
      continue;
    // Offsets stand for addresses: only their difference matters.
    if (r->sec == sec && t->pcrel(r->reloc) == r->reloc &&
        t->patch(sec->data.data + r->offset, r->reloc, pos + r->addend, r->offset))
      continue;
    if (!sym)
      sym = obj_local_symbol(o, asm_label_name(id, label), sec, pos);
    obj_reloc(r->sec, r->offset, r->reloc, sym, r->addend);
  }
}

// --- Statements in functions of the direct back ends -------------------------
//
// Between statements nothing is in registers, so all are free; the callee-saved
// ones of operands are saved around the statement, those of the clobber lists
// for the whole function. The frame pointer stays the
// base of all places in the frame. When it is in the clobber list it is pushed.

static int frame_reg(void) { return is_arm() ? 29 : RBP; }

// The local variable (and the offset in it) whose address n is, if the frame
// register reaches it; else NULL.
static Obj *local_place(Node *n, int64_t *off) {
  *off = 0;
  if (n->kind != ND_ADDR)
    return NULL;
  for (n = n->lhs; n->kind == ND_MEMBER; n = n->lhs)
    *off += n->member->offset;
  if (is_arm() || n->kind != ND_VAR || !n->var->is_local || n->ty->kind == TY_VLA || MAX(n->var->align, n->var->ty->align) > 16)
    return NULL;
  return n->var;
}

bool asm_in_frame(AsmPlan *p, AsmStmt *s, int i) {
  return s->ops[i].kind == AO_MEM && s->ops[i].match < 0 && p->loc[i].base == frame_reg();
}

// Which registers of used a function must save; returns how many.
static int callee_saved(const uint32_t used[2], uint32_t save[2]) {
  int n = 0;
  for (int c = 0; c < 2; c++) {
    save[c] = 0;
    for (int r = 0; r < 32; r++)
      if (used[c] >> r & 1 && asm_callee_saved(c, r) && !(c == AC_INT && r == frame_reg())) {
        save[c] |= B(r);
        n++;
      }
  }
  return n;
}

AsmPlan asm_direct_plan(AsmStmt *s, Node *inputs) {
  AsmPlan p = {0};
  int n = s->nops;
  p.pick = xcalloc(n + 1, sizeof(AsmPick));
  p.loc = xcalloc(n + 1, sizeof(AsmLoc));
  int fp = frame_reg();
  uint32_t clobber[AC_NUM], none[AC_NUM] = {0}, owned[AC_NUM], save[AC_NUM];
  memcpy(clobber, s->clobber, sizeof clobber);
  bool fp_lost = clobber[AC_INT] >> fp & 1;
  clobber[AC_INT] |= B(fp);
  clobber[AC_X87] = 0;                   // popped, not reserved
  memset(owned, 0, sizeof owned);
  for (int tries = 0;; tries++) {
    AsmPick *q = xcalloc(n + 1, sizeof(AsmPick));
    int *at = xcalloc(n + 1, sizeof(int)), nq = 0;
    Node *in = NULL;
    for (int i = 0; i < n; i++) {
      AsmOperand *op = &s->ops[i];
      AsmLoc *l = &p.loc[i];
      l->base = l->index = -1;
      l->kind = op->kind;
      at[i] = -1;
      if (op->has_imm && op->imm && asm_imm_ok(op, op->imm_sym, op->imm_val)) {
        l->kind = AO_IMM;
        l->sym = op->imm_sym;
        l->val = op->imm_val;
        continue;
      }
      if (op->kind == AO_IMM)
        error_tok(op->tok, "impossible constraint in 'asm': the operand is not a constant");
      AsmPick k = {.cls = op->kind == AO_REG ? op->cls : AC_INT, .allowed = op->regs, .pair = op->pair,
                   .list = op->list, .in = op->is_in, .out = op->is_out, .early = op->early,
                   .in_reg = -1, .out_reg = -1, .in_id = -1};
      if (op->kind == AO_MEM) {
        if (op->match >= 0)
          continue;
        in = inputs;
        for (int j = 0; j < op->input; j++)
          in = in->next;
        if (!fp_lost && local_place(in, &l->val)) {
          l->base = fp;                 // asm_direct adds the variable's offset
          continue;
        }
        l->val = 0;
        k.allowed = class_regs(AC_INT);
        k.in = true;
        k.out = k.early = false;
      } else if (op->match >= 0) {
        continue;
      } else if (op->kind == AO_REG && k.allowed == B(asm_sp()) && k.cls == AC_INT) {
        l->reg = asm_sp();
        continue;
      } else if (tries && op->mem_ok) {
        l->kind = AO_MEM;               // too many registers: use the place in the frame
        l->base = fp;
        continue;
      }
      for (int j = i + 1; j < n; j++)
        k.in |= s->ops[j].match == i;
      at[i] = nq;
      q[nq++] = k;
    }
    if (asm_pick(q, nq, clobber, none, owned, save)) {
      for (int i = 0; i < n; i++) {
        p.pick[i].reg = at[i] < 0 ? -1 : q[at[i]].reg;
        if (at[i] >= 0) {
          p.pick[i] = q[at[i]];
          p.loc[i].reg = p.pick[i].reg;
          if (s->ops[i].kind == AO_MEM)
            p.loc[i].base = p.pick[i].reg;
        }
      }
      for (int i = 0; i < n; i++)
        if (s->ops[i].match >= 0)
          p.loc[i] = p.loc[s->ops[i].match];
      break;
    }
    if (tries || fp_lost)
      error_tok(s->tok, "'asm' operand has impossible constraints or there are not enough registers");
  }
  uint32_t used[2] = {0};
  for (int i = 0; i < n; i++)
    if (p.pick[i].reg >= 0 && p.pick[i].cls <= AC_FP)
      used[p.pick[i].cls] |= reg_mask(&p.pick[i], p.pick[i].reg);
  p.nsave = callee_saved(used, p.save);
  return p;
}

static void save_regs(ByteBuf *b, uint32_t mask[2], int64_t *save, bool restore) {
  for (int c = 0; c < 2; c++)
    for (int r = 0; r < 32; r++)
      if (mask[c] >> r & 1) {
        int size = c == AC_INT ? 8 : 16;
        if (restore)
          asm_load(b, c, r, size, frame_reg(), *save++);
        else
          asm_store(b, c, r, size, frame_reg(), *save++);
      }
}

int asm_fn_saves(Obj *fn) {
  uint32_t save[2];
  return callee_saved(fn->asm_clobber, save);
}

void asm_fn_save(ObjFile *o, ObjSection *sec, Obj *fn, int64_t *save, bool restore) {
  uint32_t mask[2];
  callee_saved(fn->asm_clobber, mask);
  ByteBuf b = {0};
  save_regs(&b, mask, save, restore);
  asm_emit_buf(o, sec, &b, NULL);
}

void asm_fn_unwind(EhFunc *f, uint64_t at, Obj *fn, int64_t *save) {
  uint32_t mask[2];
  callee_saved(fn->asm_clobber, mask);
  for (int c = 0; c < 2; c++)
    for (int r = 0; r < 32; r++)
      if (mask[c] >> r & 1)
        eh_saved(f, at, r, c == AC_FP, *save++ - 16);   // the CFA is the frame register + 16
}

void asm_direct(ObjFile *o, ObjSection *sec, AsmStmt *s, AsmPlan *p, int64_t *in, int64_t *save,
                AsmRefs *refs, int id) {
  ByteBuf b = {0};
  int fp = frame_reg(), n = s->nops;
  save_regs(&b, p->save, save, false);
  // Places in the frame, now that the offsets are known.
  for (int i = 0; i < n; i++) {
    AsmOperand *op = &s->ops[i];
    AsmLoc *l = &p->loc[i];
    if (l->kind != AO_MEM || l->base != fp)
      continue;
    if (op->match >= 0) {
      *l = p->loc[op->match];
      for (int k = 0; op->kind == AO_REG && k < op->size; k += 8) {   // the value goes to the output's place
        asm_load(&b, AC_INT, RAX, 8, fp, in[op->input] + k);
        asm_store(&b, AC_INT, RAX, MIN(s->ops[op->match].size - k, 8), fp, l->val + k);
      }
    } else if (op->kind == AO_REG) {
      l->val = op->is_out ? op->var->offset : in[op->input];
    } else {
      l->val += in[op->input];
    }
  }
  // Values into registers: first those that may need x17 for their address.
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < n; i++) {
      AsmOperand *op = &s->ops[i];
      AsmLoc *l = &p->loc[i];
      int reg = p->pick[op->match >= 0 ? op->match : i].reg;
      int cls = p->pick[op->match >= 0 ? op->match : i].cls;
      if (reg < 0 || op->input < 0 || l->kind == AO_IMM || (op->kind == AO_MEM && op->match >= 0) ||
          cls == AC_X87 || (cls == AC_INT) != pass)
        continue;
      if (op->kind == AO_REG && op->list) {
        int size = op->size / op->list;
        for (int k = 0; k < op->list; k++)
          asm_load(&b, cls, reg + k, size, fp, in[op->input] + k * size);
        continue;
      }
      asm_load(&b, cls, reg, cls == AC_FP && op->size < 8 ? 8 : op->size, fp, in[op->input]);
      if (op->pair && op->kind == AO_REG)
        asm_load(&b, cls, is_arm() ? reg + 1 : RDX, 8, fp, in[op->input] + 8);
    }
  // The x87 stack: the deepest value first.
  for (int r = 7; r >= 0; r--)
    for (int i = 0; i < n; i++) {
      AsmOperand *op = &s->ops[i];
      AsmPick *q = &p->pick[op->match >= 0 ? op->match : i];
      if (op->kind == AO_REG && q->cls == AC_X87 && q->reg == r && op->input >= 0)
        asm_load(&b, AC_X87, r, is_fp_type(op->ty) ? op->size : 16, fp, in[op->input]);
    }
  bool fp_lost = s->clobber[AC_INT] >> fp & 1;
  if (fp_lost)
    asm_outf(&b, is_arm() ? "str x29, [sp, #-16]!\n" : "pushq %%rbp\n");
  asm_emit_buf(o, sec, &b, s->tok);
  asm_emit(o, sec, s, p->loc, refs, id);
}

// After the statement (on each way out of an asm goto): results to their
// variables, and the saved registers back.
void asm_direct_after(ObjFile *o, ObjSection *sec, AsmStmt *s, AsmPlan *p, int64_t *save) {
  ByteBuf b = {0};
  int fp = frame_reg(), n = s->nops;
  for (int i = 0; i < n; i++)
    if (s->ops[i].kind == AO_FLAG)
      asm_flag(&b, &s->ops[i], p->pick[i].reg);
  if (s->clobber[AC_INT] >> fp & 1)
    asm_outf(&b, is_arm() ? "ldr x29, [sp], #16\n" : "popq %%rbp\n");
  // The x87 stack holds the outputs on top, then the inputs that were not popped.
  int nin = 0;
  uint32_t popped = s->clobber[AC_X87];
  for (int i = 0; i < n; i++)
    if (s->ops[i].kind == AO_REG && p->pick[i].reg >= 0 && p->pick[i].cls == AC_X87) {
      if (p->pick[i].in && !p->pick[i].out)
        nin += !(popped >> p->pick[i].reg & 1);
    }
  for (int r = 0; r < 8; r++)
    for (int i = 0; i < n; i++) {
      AsmOperand *op = &s->ops[i];
      if (op->is_out && p->pick[i].reg == r && p->pick[i].cls == AC_X87)
        asm_store(&b, AC_X87, r, op->size, fp, op->var->offset);
    }
  for (; nin > 0; nin--)
    asm_outf(&b, "fstp %%st(0)\n");
  // A register without a result holds offsets that are out of reach.
  uint32_t results = 0;
  for (int i = 0; i < n; i++)
    if (s->ops[i].is_out && p->pick[i].reg >= 0 && p->pick[i].cls == AC_INT)
      results |= reg_mask(&p->pick[i], p->pick[i].reg);
  int tmp = 17;
  while (is_arm() && results >> tmp & 1)
    tmp--;
  for (int i = 0; i < n; i++) {
    AsmOperand *op = &s->ops[i];
    AsmPick *q = &p->pick[i];
    if (!op->is_out || !op->var || q->reg < 0 || q->cls == AC_X87)
      continue;
    int reg = q->reg;
    if (op->kind == AO_FLAG && !is_arm())
      asm_extend8(&b, reg);
    if (op->list) {
      int size = op->size / op->list;
      for (int k = 0; k < op->list; k++)
        store_tmp(&b, q->cls, reg + k, size, fp, op->var->offset + k * size, tmp);
      continue;
    }
    store_tmp(&b, q->cls, reg, op->pair ? 8 : op->size, fp, op->var->offset, tmp);
    if (op->pair)
      store_tmp(&b, q->cls, is_arm() ? reg + 1 : RDX, 8, fp, op->var->offset + 8, tmp);
  }
  save_regs(&b, p->save, save, true);
  asm_emit_buf(o, sec, &b, s->tok);
}
