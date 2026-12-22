// asm_arm64.c - the A64 encoder of the built-in assembler (see asm.h).
//
// An instruction is first split into operands (registers, vectors, lists,
// memory operands, shifts; anything else stays text). Then the rows of insns[]
// with its mnemonic are tried in order. A row holds the opcode and a pattern of
// two characters per operand: what it must be, and where it is encoded. Families
// whose names are regular (atomics, structure loads, system instructions) have a
// function instead of rows.
#include "asm.h"

// Vector arrangements, numbered log2(element size) * 2 + (128 bits ? 1 : 0).
enum {
  A_8B, A_16B, A_4H, A_8H, A_2S, A_4S, A_1D, A_2D,
  A_1Q = 9,
  A_2H, A_4B,                       // only of dot products and widening operations
  A_B = 16, A_H = 18, A_S = 20, A_D = 22,   // of an element: v0.s[1]
};

typedef enum {
  K_TEXT,    // an immediate, a symbol or a name; s is the text without '#'
  K_REG,     // cls and n
  K_VEC,     // v<n>.<arr>, and [idx] if idx >= 0
  K_LIST,    // {v<n>.<arr>, ...}, count registers; idx as above
  K_MEM,     // [in[0], in[1], in[2]]
  K_SHIFT,   // sh and, if has_amount, amount
  K_NONE,    // after the last one
} Kind;

enum { SH_LSL, SH_LSR, SH_ASR, SH_ROR, SH_MSL, SH_EXT = 8, SH_UXTW = 10, SH_UXTX = 11, SH_SXTW = 14, SH_SXTX = 15 };

typedef struct Op Op;
struct Op {
  Kind kind;
  char *s;
  char cls;           // w x b h s d q
  bool sp;            // number 31 is the stack pointer
  bool bang;          // '!' follows
  bool evaluated;
  bool has_amount;
  int n, arr, idx, count, sh, nin;
  int64_t amount;
  Op *in;
  AsmExpr e;
};

// The relocation types used here (ELF for the Arm 64-bit Architecture). An
// instruction field or byte with a plain number that is only known later has
// R_NUMBER or R_BYTE, which never reach the object file.
enum {
  R_ABS64 = 257, R_ABS32, R_ABS16, R_PREL64, R_PREL32, R_PREL16,
  R_MOVW_G0 = 263, R_MOVW_G3 = 269,
  R_LD_LO19 = 273, R_ADR_LO21, R_ADR_PAGE, R_ADR_PAGE_NC, R_ADD_LO12,
  R_TSTBR14 = 279, R_CONDBR19 = 280, R_JUMP26 = 282, R_CALL26,
  R_PLT32 = 314, R_GOTPCREL32,
  R_TLSDESC_CALL = 569,
  R_NUMBER = ASM_OWN_RELOC, R_BYTE,
};

#define MAX_OPS 8

// The instruction being assembled.
static struct {
  Asm *as;
  Op ops[MAX_OPS + 1];
  int nops, i;        // i: the next operand to match
  uint32_t op;
  int sf;             // 0 or 1: width of the general registers; -1: not known
  int ft;             // FP type field, or -1
  int e, q;           // main arrangement: log2 of the element size, 128 bits; -1: not known
  AsmExpr fix_expr;
  int fix_reloc;      // 0: none
  int rank;           // how far the best row came, and why it failed there
  char *why;
} st;

static Asm *cur;              // the assembler to which the following belong
static HashMap reg_aliases;   // .req, by names in lower case
static AsmExpr tlsdesc_call;  // of .tlsdesccall, for the next instruction
typedef struct Literal Literal;
static Literal *literals;     // not yet in a section; in order of use

// ---- Reading operands ------------------------------------------------------

static char *skip_blanks(char *p) {
  while (*p == ' ' || *p == '\t')
    p++;
  return p;
}

static char *lower(char *s) {
  char *r = xstrndup(s, strlen(s));
  for (char *p = r; *p; p++)
    *p = tolower((unsigned char)*p);
  return r;
}

static bool is_name_char(char c) {
  return isalnum((unsigned char)c) || c == '_' || c == '$' || c == '.';
}

// A decimal number without sign or leading zeros that is all of s; or -1.
static int small_number(char *s) {
  if (!isdigit((unsigned char)*s) || (*s == '0' && s[1]))
    return -1;
  int v = 0;
  for (; isdigit((unsigned char)*s); s++)
    if ((v = v * 10 + *s - '0') > 99)
      return -1;
  return *s ? -1 : v;
}

static int find_arr(char *s) {
  static const struct { char s[4]; char arr; } tab[] = {
    {"8b", A_8B}, {"16b", A_16B}, {"4h", A_4H}, {"8h", A_8H}, {"2s", A_2S}, {"4s", A_4S},
    {"1d", A_1D}, {"2d", A_2D}, {"1q", A_1Q}, {"2h", A_2H}, {"4b", A_4B},
    {"b", A_B}, {"h", A_H}, {"s", A_S}, {"d", A_D},
  };
  for (int i = 0; i < sizeof tab / sizeof *tab; i++)
    if (!strcmp(tab[i].s, s))
      return tab[i].arr;
  return -1;
}

// Reads the len characters at p as a register; false if they are none.
static bool read_reg(Op *o, char *p, int len) {
  if (len > 63)
    return false;
  char buf[64];
  memcpy(buf, p, len);
  buf[len] = '\0';
  for (char *c = buf; *c; c++)
    *c = tolower((unsigned char)*c);
  char *dot = strchr(buf, '.');
  if (reg_aliases.used) {
    if (dot)
      *dot = '\0';
    char *to = hashmap_get(&reg_aliases, buf);
    if (dot)
      *dot = '.';
    if (to) {
      char *s = dot ? format("%s%s", to, dot) : to;
      if (strlen(s) > 63)
        return false;
      strcpy(buf, s);
      dot = strchr(buf, '.');
    }
  }
  if (strlen(buf) > 7)
    return false;
  o->idx = -1;
  if (dot) {
    *dot = '\0';
    int n = buf[0] == 'v' ? small_number(buf + 1) : -1;
    o->arr = find_arr(dot + 1);
    if (n < 0 || n > 31 || o->arr < 0)
      return false;
    o->kind = K_VEC;
    o->n = n;
    return true;
  }
  static const struct { char s[4]; char cls, n; bool sp; } named[] = {
    {"sp", 'x', 31, true}, {"wsp", 'w', 31, true}, {"xzr", 'x', 31}, {"wzr", 'w', 31},
    {"lr", 'x', 30}, {"fp", 'x', 29}, {"ip0", 'x', 16}, {"ip1", 'x', 17},
  };
  o->kind = K_REG;
  for (int i = 0; i < sizeof named / sizeof *named; i++)
    if (!strcmp(named[i].s, buf)) {
      o->cls = named[i].cls;
      o->n = named[i].n;
      o->sp = named[i].sp;
      return true;
    }
  int n = buf[0] && strchr("wxbhsdq", buf[0]) ? small_number(buf + 1) : -1;
  if (n >= 0 && n <= (buf[0] == 'w' || buf[0] == 'x' ? 30 : 31)) {
    o->cls = buf[0];
    o->n = n;
    return true;
  }
  o->kind = K_TEXT;
  return false;
}

// The value of a K_TEXT operand.
static AsmExpr *op_expr(Op *o) {
  if (!o->evaluated) {
    char *p = o->s, *mod = NULL;
    if (*p == ':') {
      char *end = strchr(p + 1, ':');
      if (!end)
        asm_error(st.as, "missing ':' after the relocation modifier");
      mod = lower(xstrndup(p + 1, end - p - 1));
      p = end + 1;
    }
    p = skip_blanks(p);
    if (!*p)
      asm_error(st.as, "missing expression");
    o->e = asm_expr(st.as, &p);
    if (*skip_blanks(p))
      asm_error(st.as, "junk after an operand: '%s'", p);
    if (mod)
      o->e.modifier = mod;
    o->evaluated = true;
  }
  return &o->e;
}

static int64_t const_text(char *s) {
  char *p = s;
  AsmExpr e = asm_expr(st.as, &p);
  int64_t v;
  if (*skip_blanks(p) || e.modifier || !asm_is_const(&e, &v))
    asm_error(st.as, "'%s' is not a constant", s);
  return v;
}

static int split(Op *ops, char *p);

// Reads "[i]" after a vector register or list.
static char *read_index(Op *o, char *p) {
  p = skip_blanks(p);
  if (*p != '[')
    return p;
  char *end = strchr(p, ']');
  if (!end)
    asm_error(st.as, "missing ']'");
  int64_t v = const_text(xstrndup(p + 1, end - p - 1));
  if (v < 0 || v > 15)
    asm_error(st.as, "the element number %lld is out of range", (long long)v);
  o->idx = v;
  return skip_blanks(end + 1);
}

static bool read_shift(Op *o, char *s, char *end) {
  static const char names[][5] = {
    "lsl", "lsr", "asr", "ror", "msl", "", "", "",
    "uxtb", "uxth", "uxtw", "uxtx", "sxtb", "sxth", "sxtw", "sxtx",
  };
  if (end - s < 3 || end - s > 4)
    return false;
  char *name = lower(xstrndup(s, end - s));
  for (int i = 0; i < 16; i++)
    if (!strcmp(names[i], name)) {
      o->kind = K_SHIFT;
      o->sh = i;
      end = skip_blanks(end);
      if (*end == '#')
        end++;
      if (*skip_blanks(end)) {
        o->has_amount = true;
        o->amount = const_text(end);
      }
      return true;
    }
  return false;
}

// Reads the operand s, which has neither leading nor trailing blanks.
static void read_op(Op *o, char *s) {
  *o = (Op){.s = s, .idx = -1};
  size_t len = strlen(s);
  if (!len)
    asm_error(st.as, "missing operand");
  if (*s == '#') {
    o->s = skip_blanks(s + 1);
    return;
  }
  if (*s == '[' || *s == '{') {
    char close = *s == '[' ? ']' : '}';
    char *end = *s == '[' ? strrchr(s, close) : strchr(s, close);
    if (!end)
      asm_error(st.as, "missing '%c'", close);
    char *rest = skip_blanks(end + 1);
    char *inner = xstrndup(s + 1, end - s - 1);
    o->in = xcalloc(MAX_OPS + 1, sizeof(Op));
    if (close == ']') {
      o->kind = K_MEM;
      o->nin = split(o->in, inner);
      if (*rest == '!') {
        o->bang = true;
        rest = skip_blanks(rest + 1);
      }
    } else {
      o->kind = K_LIST;
      char *dash = strchr(inner, '-');
      if (dash) {
        *dash = ',';
        if (strchr(inner, ',') != dash)
          asm_error(st.as, "bad register list");
      }
      o->nin = split(o->in, inner);
      if (!o->nin || o->nin > 4 || (dash && o->nin != 2))
        asm_error(st.as, "bad register list");
      Op *r = o->in;
      o->count = dash ? ((r[1].n - r[0].n) & 31) + 1 : o->nin;
      for (int i = 0; i < o->nin; i++)
        if (r[i].kind != K_VEC || r[i].arr != r[0].arr || r[i].idx >= 0 ||
            (!dash && r[i].n != ((r[0].n + i) & 31)))
          asm_error(st.as, "the registers of a list must be consecutive and of one kind");
      if (o->count > 4)
        asm_error(st.as, "too many registers in a list");
      o->n = r[0].n;
      o->arr = r[0].arr;
      rest = read_index(o, rest);
    }
    if (*rest)
      asm_error(st.as, "junk after an operand: '%s'", rest);
    return;
  }
  char *end = s;
  while (is_name_char(*end))
    end++;
  if (end == s || isdigit((unsigned char)*s))
    return;
  if (read_reg(o, s, end - s)) {
    end = skip_blanks(end);
    if (o->kind == K_VEC)
      end = read_index(o, end);
    else if (*end == '!') {
      o->bang = true;
      end = skip_blanks(end + 1);
    }
    if (*end)
      asm_error(st.as, "junk after an operand: '%s'", end);
  } else if (!*end || strchr(" \t#(", *end)) {
    read_shift(o, s, end);
  }
}

// Splits text at the commas outside of brackets and character constants.
static int split(Op *ops, char *text) {
  char *p = skip_blanks(xstrndup(text, strlen(text)));
  int n = 0;
  if (!*p)
    return 0;
  for (;;) {
    char *start = p;
    int depth = 0;
    for (; *p && (depth || *p != ','); p++) {
      if (*p == '[' || *p == '{' || *p == '(')
        depth++;
      else if (*p == ']' || *p == '}' || *p == ')')
        depth--;
      else if (*p == '\'' && p[1]) {
        p += p[1] == '\\' && p[2] ? 2 : 1;
        if (p[1] == '\'')
          p++;
      }
    }
    bool more = *p;
    char *end = p;
    while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
      end--;
    *end = '\0';
    if (n == MAX_OPS)
      asm_error(st.as, "too many operands");
    read_op(&ops[n++], start);
    if (!more)
      return n;
    p = skip_blanks(p + 1);
  }
}

// ---- Matching --------------------------------------------------------------

// Remembers why a row does not match. Of all rows the one that came furthest
// explains the error; a value out of range (exact) says more than a wrong kind.
static bool no_match(bool exact, char *why) {
  int rank = st.i * 2 + exact + 1;
  if (rank > st.rank) {
    st.rank = rank;
    st.why = format("operand %d: %s", st.i + 1, why);
  }
  return false;
}

static bool wrong(char *what) {
  return no_match(false, st.i < st.nops ? format("%s expected", what) : format("missing, %s expected", what));
}

// The value of an operand that must be a constant; false if it is something else.
static bool op_const(Op *o, int64_t *v) {
  if (o->kind != K_TEXT || *o->s == ':' || *o->s == '=')
    return wrong("a constant");
  if (!asm_is_const(op_expr(o), v))
    return no_match(true, "not a constant");
  return true;
}

static bool in_range(int64_t v, int64_t lo, int64_t hi) {
  if (v >= lo && v <= hi)
    return true;
  return no_match(true, format("%lld is not in the range %lld to %lld", (long long)v, (long long)lo, (long long)hi));
}

// The next operand is a constant between lo and hi.
static bool take_const(int64_t lo, int64_t hi, int64_t *v) {
  if (!op_const(&st.ops[st.i], v) || !in_range(*v, lo, hi))
    return false;
  st.i++;
  return true;
}

static bool set_or_same(int *var, int v) {
  if (*var < 0)
    *var = v;
  return *var == v;
}

static void add_fixup(int reloc, AsmExpr e) {
  if (reloc < 300)       // others need the symbol itself, not its section
    e.modifier = NULL;
  st.fix_reloc = reloc;
  st.fix_expr = e;
}

static uint32_t rd32(uint8_t *p) {
  return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static void wr32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++)
    p[i] = v >> 8 * i;
}

static bool fits_signed(int64_t v, int bits) {
  return v >= -((int64_t)1 << (bits - 1)) && v < (int64_t)1 << (bits - 1);
}

// log2 of the access size of a load or store of one register, or of a pair.
static int access_scale(uint32_t op) {
  if ((op & 0x3a000000) == 0x28000000) {
    if (op >> 26 & 1)
      return 2 + (op >> 30);
    return op >> 22 == 0x69000000u >> 22 || op >> 22 == 0x68800000u >> 22 || op >> 22 == 0x69800000u >> 22
             ? 4 : op >> 31 ? 3 : 2;   // stgp has a scale of its own
  }
  return op >> 26 & op >> 23 & 1 ? 4 : op >> 30;
}

// Puts a plain number into the immediate field of an instruction.
static bool put_number(uint32_t *op, int64_t v) {
  uint32_t o = *op;
  if ((o & 0x1f000000) == 0x11000000) {          // add, sub
    if (v < 0) {
      v = -(uint64_t)v;
      o ^= 1u << 30;
    }
    if (v > 0xfff && !(v & 0xfff) && !(o >> 22 & 1)) {
      v >>= 12;
      o |= 1 << 22;
    }
    if (v < 0 || v > 0xfff)
      return false;
    o |= v << 10;
  } else if ((o & 0x1f800000) == 0x12800000) {   // movz, movn, movk
    if (v < 0 || v > 0xffff)
      return false;
    o |= v << 5;
  } else if ((o & 0x3b000000) == 0x39000000) {   // load, store
    int scale = access_scale(o);
    if (v >= 0 && !(v & ((1 << scale) - 1)) && v >> scale <= 0xfff)
      o |= v >> scale << 10;
    else if (fits_signed(v, 9))
      o = (o & ~(1u << 24)) | (v & 0x1ff) << 12;
    else
      return false;
  } else if ((o & 0x3b200000) == 0x38000000 || (o & 0x3b200000) == 0x19000000) {   // the same, not scaled
    if (!fits_signed(v, 9))
      return false;
    o |= (v & 0x1ff) << 12;
  } else if ((o & 0x3a000000) == 0x28000000) {   // pair
    int scale = access_scale(o);
    if (v & ((1 << scale) - 1) || !fits_signed(v >> scale, 7))
      return false;
    o |= (v >> scale & 0x7f) << 15;
  } else {
    return false;
  }
  *op = o;
  return true;
}

// Sets *op's field for a jump or an address at distance d.
static bool put_distance(uint32_t *op, int reloc, int64_t d) {
  switch (reloc) {
  case R_JUMP26:
  case R_CALL26:
    if (d & 3 || !fits_signed(d, 28))
      return false;
    *op |= d >> 2 & 0x3ffffff;
    return true;
  case R_CONDBR19:
  case R_LD_LO19:
    if (d & 3 || !fits_signed(d, 21))
      return false;
    *op |= (d >> 2 & 0x7ffff) << 5;
    return true;
  case R_TSTBR14:
    if (d & 3 || !fits_signed(d, 16))
      return false;
    *op |= (d >> 2 & 0x3fff) << 5;
    return true;
  case R_ADR_LO21:
    if (!fits_signed(d, 21))
      return false;
    *op |= (d & 3) << 29 | (d >> 2 & 0x7ffff) << 5;
    return true;
  }
  return false;
}

static int pcrel(int reloc);

static bool patch(uint8_t *p, int reloc, uint64_t value, uint64_t pc) {
  int64_t v = value, d = value - pc;
  int size = 0;
  switch (reloc) {
  case R_ABS64: size = 8; break;
  case R_ABS32: size = 4; break;
  case R_ABS16: size = 2; break;
  case R_BYTE: size = 1; break;
  case R_PREL64: size = 8; v = d; break;
  case R_PREL32: size = 4; v = d; break;
  case R_PREL16: size = 2; v = d; break;
  }
  if (size) {
    if (size < 8 && (v < -((int64_t)1 << (size * 8 - 1)) || v >= (int64_t)1 << size * 8))
      return false;
    for (int i = 0; i < size; i++)
      p[i] = (uint64_t)v >> 8 * i;
    return true;
  }
  uint32_t op = rd32(p);
  if (reloc == R_NUMBER ? !put_number(&op, v) : !put_distance(&op, reloc, d)) {
    if (reloc != R_NUMBER && pcrel(reloc) == reloc && reloc != R_ADR_PAGE && reloc != R_ADR_PAGE_NC)
      asm_error(cur, "the distance %lld is out of the reach of this instruction", (long long)d);
    return false;
  }
  wr32(p, op);
  return true;
}

// Relocation modifiers. where: the instruction they go with: p adrp, a adr,
// l literal load, + add, m 8-byte load, M load or store of any size (reloc is
// that of 1 byte; the others follow from ldst_relocs), 0-3 movz/movn/movk.
static const struct { char s[17]; char where; uint16_t reloc; } modifiers[] = {
  {"lo12", '+', 277}, {"lo12", 'M', 278}, {"pg_hi21", 'p', 275}, {"pg_hi21_nc", 'p', 276},
  {"got", 'p', 311}, {"got", 'l', 309}, {"got_lo12", 'm', 312}, {"gotpage_lo15", 'm', 313},
  {"abs_g0", '0', 263}, {"abs_g0_nc", '0', 264}, {"abs_g1", '1', 265}, {"abs_g1_nc", '1', 266},
  {"abs_g2", '2', 267}, {"abs_g2_nc", '2', 268}, {"abs_g3", '3', 269},
  {"abs_g0_s", '0', 270}, {"abs_g1_s", '1', 271}, {"abs_g2_s", '2', 272},
  {"prel_g0", '0', 287}, {"prel_g0_nc", '0', 288}, {"prel_g1", '1', 289}, {"prel_g1_nc", '1', 290},
  {"prel_g2", '2', 291}, {"prel_g2_nc", '2', 292}, {"prel_g3", '3', 293},
  {"tlsgd", 'a', 512}, {"tlsgd", 'p', 513}, {"tlsgd_lo12", '+', 514},
  {"tlsgd_g1", '1', 515}, {"tlsgd_g0_nc", '0', 516},
  {"tlsldm", 'a', 517}, {"tlsldm", 'p', 518}, {"tlsldm_lo12_nc", '+', 519},
  {"dtprel_g2", '2', 523}, {"dtprel_g1", '1', 524}, {"dtprel_g1_nc", '1', 525},
  {"dtprel_g0", '0', 526}, {"dtprel_g0_nc", '0', 527}, {"dtprel_hi12", '+', 528},
  {"dtprel_lo12", '+', 529}, {"dtprel_lo12_nc", '+', 530},
  {"dtprel_lo12", 'M', 531}, {"dtprel_lo12_nc", 'M', 532},
  {"gottprel_g1", '1', 539}, {"gottprel_g0_nc", '0', 540}, {"gottprel", 'p', 541},
  {"gottprel_lo12", 'm', 542}, {"gottprel", 'l', 543},
  {"tprel_g2", '2', 544}, {"tprel_g1", '1', 545}, {"tprel_g1_nc", '1', 546},
  {"tprel_g0", '0', 547}, {"tprel_g0_nc", '0', 548}, {"tprel_hi12", '+', 549},
  {"tprel_lo12", '+', 550}, {"tprel_lo12_nc", '+', 551},
  {"tprel_lo12", 'M', 552}, {"tprel_lo12_nc", 'M', 553},
  {"tlsdesc", 'l', 560}, {"tlsdesc", 'a', 561}, {"tlsdesc", 'p', 562},
  {"tlsdesc_lo12", 'm', 563}, {"tlsdesc_lo12", '+', 564},
  {"tlsdesc_off_g1", '1', 565}, {"tlsdesc_off_g0_nc", '0', 566},
};

static int ldst_reloc(int reloc, int scale) {
  static const uint16_t lo12[] = {278, 284, 285, 286, 299};
  if (reloc == 278)
    return lo12[scale];
  if (scale < 4)
    return reloc + 2 * scale;
  return reloc < 552 ? reloc + 572 - 531 : reloc + 570 - 552;
}

// The relocation of a modifier with an instruction of kind where; 0 is a
// mismatch. For '0' the 16-bit part goes to *part.
static int modifier_reloc(char *mod, char where, int scale, int *part) {
  for (int i = 0; i < sizeof modifiers / sizeof *modifiers; i++) {
    char w = modifiers[i].where;
    if (strcmp(modifiers[i].s, mod))
      continue;
    if (where == '0' && isdigit((unsigned char)w)) {
      *part = w - '0';
      return modifiers[i].reloc;
    }
    if (where == 'M' && w == 'M')
      return ldst_reloc(modifiers[i].reloc, scale);
    if (where == w || (where == 'M' && w == 'm' && scale == 3))
      return modifiers[i].reloc;
  }
  no_match(true, format("the modifier :%s: does not go with this instruction", mod));
  return 0;
}

// The next operand is a place in the program.
static bool take_label(char where, int reloc) {
  Op *o = &st.ops[st.i];
  if (o->kind != K_TEXT || *o->s == '=')
    return wrong("a label");
  AsmExpr e = *op_expr(o);
  int64_t v;
  if (e.modifier && !(reloc = modifier_reloc(e.modifier, where, 0, NULL)))
    return false;
  if (!e.modifier && asm_is_const(&e, &v)) {     // a distance from here
    if (reloc == R_ADR_PAGE) {
      if (v & 0xfff || !fits_signed(v, 33))
        return no_match(true, "not a distance in pages");
      st.op |= (v >> 12 & 3) << 29 | (v >> 14 & 0x7ffff) << 5;
    } else if (!put_distance(&st.op, reloc, v)) {
      return no_match(true, "the distance is out of range");
    }
  } else {
    add_fixup(reloc, e);
  }
  st.i++;
  return true;
}

// Encodes v, a pattern of width bits, as the immediate of a logical
// instruction (N:immr:imms): a run of ones, rotated, in elements of 2 to 64 bits.
static bool logical_imm(uint64_t v, int width, uint32_t *enc) {
  if (width == 32) {
    v &= 0xffffffff;
    v |= v << 32;
  }
  if (!v || !~v)
    return false;
  int size = 64;
  while (size > 2 && (v & (((uint64_t)1 << size / 2) - 1)) == (v >> size / 2 & (((uint64_t)1 << size / 2) - 1)))
    size /= 2;
  uint64_t mask = ~(uint64_t)0 >> (64 - size);
  v &= mask;
  int rot = 0;         // to the left, until the run starts at bit 0
  while (!(v & 1) || v >> (size - 1) & 1) {
    v = (v >> 1 | v << (size - 1)) & mask;
    rot++;
  }
  if (v & (v + 1))
    return false;
  int ones = 0;
  for (; v; v >>= 1)
    ones++;
  int immr = -rot & (size - 1);
  // The loop turned right rot times: the value is the run turned left by rot.
  *enc = (uint32_t)(size == 64) << 12 | immr << 6 | ((-2 * size & 0x3f) | (ones - 1));
  return true;
}

// A number for a W register may be given with its upper half zero or all ones.
static bool w_value(int64_t *v) {
  if (st.sf)
    return true;
  if (*v < -((int64_t)1 << 32) || *v > 0xffffffff)
    return no_match(true, "the constant does not fit in 32 bits");
  *v &= 0xffffffff;
  return true;
}

// mov rd, #any
static bool mov_imm(void) {
  int64_t s;
  if (!op_const(&st.ops[st.i], &s) || !w_value(&s))
    return false;
  uint64_t v = s, all = st.sf ? ~(uint64_t)0 : 0xffffffff;
  uint32_t enc;
  for (int inv = 1; inv >= 0; inv--) {
    uint64_t x = inv ? v : ~v & all;
    for (int i = 0; i < (st.sf ? 4 : 2); i++)
      if (!(x & ~((uint64_t)0xffff << 16 * i))) {
        st.op |= (inv ? 0x52800000 : 0x12800000) | i << 21 | (uint32_t)(x >> 16 * i) << 5;
        st.i++;
        return true;
      }
  }
  if (!logical_imm(v, st.sf ? 64 : 32, &enc))
    return no_match(true, "one instruction cannot load this constant");
  st.op |= 0x320003e0 | enc << 10;
  st.i++;
  return true;
}

// The value of a floating-point constant; the bits of type ft after 0x.
static bool float_const(Op *o, int ft, double *v) {
  if (o->kind != K_TEXT)
    return wrong("a floating-point constant");
  char *end;
  bool hex = o->s[0] == '0' && (o->s[1] == 'x' || o->s[1] == 'X');
  if (hex) {
    uint64_t bits = strtoull(o->s, &end, 16);
    if (!*end) {
      int ebits = ft == 1 ? 5 : ft == 2 ? 8 : 11, mbits = ft == 1 ? 10 : ft == 2 ? 23 : 52;
      int e = (int)(bits >> mbits & ((1 << ebits) - 1)) - ((1 << (ebits - 1)) - 1);
      double m = 1 + (double)(int64_t)(bits & (((uint64_t)1 << mbits) - 1)) / (double)((int64_t)1 << mbits);
      if (!(bits & ~((uint64_t)1 << (ebits + mbits)))) {
        *v = 0;
        return true;
      }
      if (e < -8 || e > 8)
        return no_match(true, "this constant cannot be encoded");
      for (; e > 0; e--)
        m *= 2;
      for (; e < 0; e++)
        m /= 2;
      *v = bits >> (ebits + mbits) & 1 ? -m : m;
      return true;
    }
  }
  *v = strtod(o->s, &end);
  if (end != o->s && !*skip_blanks(end))
    return true;
  int64_t i;
  if (!op_const(o, &i))
    return false;
  *v = i;
  return true;
}

// The next operand is a constant that has the 8-bit form: +-n/16 * 2^r.
static bool take_fp8(int ft, uint32_t *imm) {
  double v;
  if (!float_const(&st.ops[st.i], ft, &v))
    return false;
  uint32_t sign = v < 0 ? 0x80 : 0;
  if (v < 0)
    v = -v;
  int e = 0;
  if (v >= 0.125 && v < 32) {
    for (; v >= 2; e++)
      v /= 2;
    for (; v < 1; e--)
      v *= 2;
    double m = (v - 1) * 16;
    if (m == (int)m) {
      *imm = sign | (e >= 1 ? (e - 1) << 4 : 0x40 | (e + 3) << 4) | (int)m;
      st.i++;
      return true;
    }
  }
  return no_match(true, "this constant cannot be encoded");
}

// movi, mvni, orr, bic, fmov: a vector and the 8-bit immediate forms. st.op has
// the bit that inverts (mvni, bic) and the bit of orr and bic.
static bool modified_imm(char *name) {
  Op *d = &st.ops[st.i];
  bool movi = !strcmp(name, "movi"), bits = !strcmp(name, "orr") || !strcmp(name, "bic");
  uint32_t imm;
  int64_t v;
  if (d->kind == K_VEC && d->idx < 0 && d->arr <= A_2D && d->arr != A_1D) {
    st.op |= (d->arr & 1) << 30 | d->n;
  } else if (movi && d->kind == K_REG && d->cls == 'd') {
    st.op |= d->n;
  } else {
    return wrong("a vector");
  }
  int e = d->kind == K_VEC ? d->arr >> 1 : 3;
  st.i++;
  if (!strcmp(name, "fmov")) {
    if (e == 0)
      return no_match(true, "vector of bytes");
    if (!take_fp8(e, &imm))
      return false;
    st.op |= e == 1 ? 0x0f00fc00 : e == 2 ? 0x0f00f400 : 0x2f00f400;
    st.op |= imm >> 5 << 16 | (imm & 31) << 5;
    return true;
  }
  if ((e == 0 || e == 3) && !movi)
    return no_match(true, "this kind of vector does not go with a constant");
  if (e == 3) {                                  // each byte is 0 or 255
    if (!op_const(&st.ops[st.i], &v))
      return false;
    imm = 0;
    for (int i = 0; i < 8; i++) {
      int byte = (uint64_t)v >> 8 * i & 0xff;
      if (byte && byte != 0xff)
        return no_match(true, "the bytes of the constant must be 0 or 0xff");
      imm |= (byte & 1) << i;
    }
    st.op |= 0x2f00e400;
    st.i++;
  } else {
    if (!take_const(-128, 255, &v))
      return false;
    imm = v & 0xff;
    int sh = SH_LSL, amount = 0;
    Op *o = &st.ops[st.i];
    if (o->kind == K_SHIFT && st.i < st.nops) {
      sh = o->sh;
      amount = o->amount;
      if (!o->has_amount || amount != o->amount ||
          !(sh == SH_LSL ? !(amount & 7) && amount >= 0 && amount < 8 << e
                         : sh == SH_MSL && !bits && e == 2 && (amount == 8 || amount == 16)))
        return no_match(true, "bad shift");
      st.i++;
    }
    if (sh == SH_MSL)
      st.op |= 0x0f00c400 | (amount == 16) << 12;
    else
      st.op |= (e == 0 ? 0x0f00e400 : e == 1 ? 0x0f008400 : 0x0f000400) | amount / 8 << 13;
  }
  st.op |= imm >> 5 << 16 | (imm & 31) << 5;
  return true;
}

// ---- Memory operands -------------------------------------------------------

static bool mem_base(Op *m) {
  Op *b = &m->in[0];
  if (m->kind != K_MEM || !m->nin)
    return wrong("a memory operand");
  if (b->kind != K_REG || b->cls != 'x' || (b->n == 31 && !b->sp))
    return no_match(true, "the base must be an X register or sp");
  st.op |= b->n << 5;
  return true;
}

// The immediate after the base, or behind the brackets (post-index).
static bool put_offset(Op *o) {
  if (o->kind != K_TEXT)
    return no_match(true, "this addressing mode does not exist");
  AsmExpr *e = op_expr(o);
  int64_t v;
  if (e->modifier) {
    int r = modifier_reloc(e->modifier, 'M', access_scale(st.op), NULL);
    if (!r)
      return false;
    if ((st.op & 0x3b000000) != 0x39000000)
      return no_match(true, "no modifier is possible here");
    add_fixup(r, *e);
  } else if (!asm_is_const(e, &v)) {
    if (e->sym && !e->sub)
      return no_match(true, "not a constant");
    add_fixup(R_NUMBER, *e);
  } else if (!put_number(&st.op, v)) {
    return no_match(true, format("the offset %lld is out of range", (long long)v));
  }
  return true;
}

// Offset, pre-index and post-index. The opcode of the row is that of the first;
// without a write-back form pre and post are 0.
static bool mem_imm(uint32_t pre, uint32_t post) {
  Op *m = &st.ops[st.i];
  if (!mem_base(m))
    return false;
  if (st.i + 1 < st.nops) {
    if (m->nin != 1 || m->bang || !post)
      return no_match(true, "this addressing mode does not exist");
    st.op ^= post;
    st.i++;
    if (!put_offset(&st.ops[st.i]))
      return false;
  } else if (m->bang) {
    if (m->nin != 2 || !pre)
      return no_match(true, "this addressing mode does not exist");
    st.op ^= pre;
    if (!put_offset(&m->in[1]))
      return false;
  } else if (m->nin > 2) {
    return no_match(true, "this addressing mode does not exist");
  } else if (m->nin == 2 && !put_offset(&m->in[1])) {
    return false;
  }
  st.i++;
  return true;
}

// Any address of ldr and str.
static bool mem_any(void) {
  Op *m = &st.ops[st.i];
  bool prfm = st.op >> 22 == 0xf9800000 >> 22;
  if (m->kind != K_MEM || m->nin < 2 || m->in[1].kind != K_REG)
    return mem_imm(prfm ? 0 : 0x01000c00, prfm ? 0 : 0x01000400);
  Op *x = &m->in[1], *ext = m->nin > 2 ? &m->in[2] : NULL;
  int scale = access_scale(st.op), option = 3;
  if (!mem_base(m))
    return false;
  if (m->bang || m->nin > 3 || (ext && ext->kind != K_SHIFT) || x->sp || !strchr("wx", x->cls))
    return no_match(true, "this addressing mode does not exist");
  st.op = (st.op & ~(1u << 24)) | 0x00200800 | x->n << 16;
  if (ext) {
    bool ok = x->cls == 'x' ? ext->sh == SH_LSL || ext->sh == SH_SXTX : ext->sh == SH_UXTW || ext->sh == SH_SXTW;
    if (!ok || (ext->sh == SH_LSL && !ext->has_amount))
      return no_match(true, "bad extension of the index register");
    if (ext->sh != SH_LSL)
      option = ext->sh - SH_EXT;
    if (ext->has_amount && ext->amount != 0 && ext->amount != scale)
      return no_match(true, format("the shift must be 0 or %d", scale));
    if (ext->has_amount && ext->amount == scale)
      st.op |= 1 << 12;
  } else if (x->cls == 'w') {
    return no_match(true, "a W index register needs uxtw or sxtw");
  }
  st.op |= option << 13;
  st.i++;
  return true;
}

static bool mem_op(char p) {
  Op *m = &st.ops[st.i];
  int64_t v;
  switch (p) {
  case 'u': return mem_any();
  case '9': return mem_imm(0, 0);                      // not scaled, 9 bits
  case 'p': return mem_imm(0x00800000, 0x01800000);    // pair
  case '0':                                            // [xn] or [xn, #0]
    if (!mem_base(m))
      return false;
    if (m->bang || m->nin > 2 || (m->nin == 2 && (!op_const(&m->in[1], &v) || v)))
      return no_match(true, "only a base register is possible here");
    st.i++;
    return true;
  case '!':                                            // [xn]!
    if (!mem_base(m))
      return false;
    if (!m->bang || m->nin != 1)
      return no_match(true, "[xn]! expected");
    st.i++;
    return true;
  case 't': case 'g': case 'k': {                      // tags: 9 bits, 16 bytes; ldraa: 10 bits, 8 bytes
    Op *o = NULL;
    int scale = p == 'k' ? 3 : 4, bits = p == 'k' ? 10 : 9;
    if (!mem_base(m))
      return false;
    if (m->nin == 2) {
      o = &m->in[1];
      if (m->bang)
        st.op |= p == 'k' ? 0x800 : 0x400;
    } else if (p == 't' && !m->bang && st.i + 1 < st.nops) {
      o = &st.ops[++st.i];
      st.op ^= 0xc00;
    }
    if (m->nin > 2 || (m->bang && (p == 'g' || m->nin != 2)))
      return no_match(true, "this addressing mode does not exist");
    if (o) {
      if (!op_const(o, &v))
        return false;
      if (v & ((1 << scale) - 1) || !fits_signed(v >> scale, bits))
        return no_match(true, "the offset is out of range");
      v >>= scale;
      st.op |= (v & 0x1ff) << 12;
      if (p == 'k')
        st.op |= (v >> 9 & 1) << 22;
    }
    st.i++;
    return true;
  }
  }
  unreachable();
}

// ---- Names -----------------------------------------------------------------

static const char conds[][3] = {
  "eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le", "al", "nv",
};

static int find_cond(char *s) {
  static const struct { char s[6]; char n; } others[] = {
    {"hs", 2}, {"lo", 3}, {"none", 0}, {"any", 1}, {"nlast", 2}, {"last", 3}, {"first", 4}, {"nfrst", 5}, {"pmore", 8},
    {"plast", 9}, {"tcont", 10}, {"tstop", 11}, {"ul", 3},
  };
  for (int i = 0; i < 16; i++)
    if (!strcasecmp(conds[i], s))
      return i;
  for (int i = 0; i < sizeof others / sizeof *others; i++)
    if (!strcasecmp(others[i].s, s))
      return others[i].n;
  return -1;
}

static int find_barrier(char *s) {
  static const char names[][6] = {
    "", "oshld", "oshst", "osh", "", "nshld", "nshst", "nsh", "", "ishld", "ishst", "ish", "", "ld", "st", "sy",
  };
  for (int i = 1; i < 16; i++)
    if (*names[i] && !strcasecmp(names[i], s))
      return i;
  return -1;
}

static int find_prefetch(char *s) {
  static const char types[][4] = {"pld", "pli", "pst"};
  s = lower(s);
  for (int i = 0; i < 3; i++)
    if (startswith(s, types[i])) {
      int level = startswith(s + 3, "slc") ? 4 : s[3] == 'l' && s[4] >= '1' && s[4] <= '3' ? s[4] - '0' : 0;
      if (level)
        s += level == 4 ? 6 : 5;
      if (level && (!strcmp(s, "keep") || !strcmp(s, "strm")))
        return i << 3 | (level - 1) << 1 | (*s == 's');
    }
  return -1;
}

// A name from one of the lists above, or its number.
static bool take_name(int (*find)(char *), int64_t max, char *what, int64_t *v) {
  Op *o = &st.ops[st.i];
  if (o->kind != K_TEXT || st.i >= st.nops)
    return wrong(what);
  if (isalpha((unsigned char)*o->s)) {
    int n = find(o->s);
    if (n < 0)
      return no_match(true, format("unknown name '%s'", o->s));
    *v = n;
    st.i++;
    return true;
  }
  return take_const(0, max, v);
}

// ---- Patterns --------------------------------------------------------------

static int position(char p) {
  switch (p) {
  case 'd': case 't': return 0;
  case 'n': return 5;
  case 'a': case '2': return 10;
  case 'm': case 's': return 16;
  }
  unreachable();
}

static bool reg_operand(char c, char p) {
  static const char scalars[] = "bhsdq";
  Op *o = &st.ops[st.i];
  if (o->kind != K_REG)
    return wrong("a register");
  if (o->bang != (p == '!'))
    return no_match(true, o->bang ? "'!' is not possible here" : "'!' expected");
  if (strchr("0123456fEe", c)) {
    char *s = strchr(scalars, o->cls);
    if (!s)
      return wrong("a floating-point register");
    int e = s - scalars;
    if (c == 'f') {
      if (e < 1 || e > 3 || !set_or_same(&st.ft, e == 1 ? 3 : e - 2))
        return no_match(true, "wrong size of the register");
    } else if (c == 'e' || c == 'E') {
      e -= c == 'E';
      if (e < 0 || e > 3 || !set_or_same(&st.e, e))
        return no_match(true, "wrong size of the register");
    } else if (e != c - '0') {
      return no_match(true, format("a %c register expected", scalars[c - '0']));
    }
  } else {
    bool sp = isupper((unsigned char)c);
    if (o->cls != 'w' && o->cls != 'x')
      return wrong("a general register");
    if (o->n == 31 && o->sp != sp)
      return no_match(true, sp ? "the zero register is not possible here" : "the stack pointer is not possible here");
    c = tolower((unsigned char)c);
    if (c == 'k')
      c = st.e == 3 ? 'x' : 'w';
    if (c == 'r' || c == 'z' || c == 'y') {
      int sf = o->cls == 'x';
      if (!set_or_same(&st.sf, sf))
        return no_match(true, "W and X registers cannot be mixed here");
      if (c == 'r')
        st.op |= (uint32_t)sf << 31;
      if (c == 'y')
        st.op |= sf << 30;
    } else if (o->cls != c) {
      return no_match(true, format("%s %c register expected", c == 'x' ? "an" : "a", toupper(c)));
    }
  }
  if (p == 'b')
    st.op |= o->n << 5 | o->n << 16;
  else if (p == '!')
    st.op |= o->n << 5;
  else
    st.op |= (uint32_t)o->n << position(p);
  st.i++;
  return true;
}

// Whole vectors. The classes relate the arrangement to the main one:
// v the same; V double-size elements in 128 bits; U double-size elements in as
// many bits; D half-size, % quarter-size elements in as many bits; G half-size
// elements in half as many bits (2h, 4h).
static bool vector_operand(char c, char p) {
  Op *o = &st.ops[st.i];
  if (o->kind != K_VEC || o->idx >= 0)
    return wrong("a vector");
  int e = o->arr >> 1, q = o->arr & 1;
  if (c == 'G') {
    if (o->arr != A_2H && o->arr != A_4H)
      return no_match(true, "wrong arrangement of the vector");
    q = o->arr == A_4H;
    e = 2;
  } else if (o->arr > A_1Q || (o->arr == A_1Q && c != 'V')) {
    return no_match(true, "wrong arrangement of the vector");
  } else if (c == 'V') {
    if (!q)
      return no_match(true, "wrong arrangement of the vector");
    q = -1;
    e--;
  } else {
    e += c == 'D' ? 1 : c == '%' ? 2 : c == 'U' ? -1 : 0;
  }
  if (e < 0 || !set_or_same(&st.e, e) || (q >= 0 && !set_or_same(&st.q, q)))
    return no_match(true, "wrong arrangement of the vector");
  st.op |= p == 'b' ? o->n << 5 | o->n << 16 : o->n << position(p);
  st.i++;
  return true;
}

// One element of a vector. l: Vm.T[i] of the instructions "by element"; o, p,
// P, C: Vm.4b[i], Vm.2h[i], Vm.h[i] with main elements of 32 bits, and complex
// numbers; i, j: of dup and ins, $: of sm3tt, @: d[1] of fmov.
static bool element_operand(char c, char p) {
  Op *o = &st.ops[st.i];
  if (o->kind != K_VEC || o->idx < 0)
    return wrong("an element of a vector");
  int e = o->arr == A_4B || o->arr == A_2H ? -1 : o->arr >= A_B ? (o->arr - A_B) >> 1 : o->arr >> 1;
  int i = o->idx, n = o->n, bits;
  if (c == 'o' || c == 'p' || c == 'P') {
    if (c == 'P' ? e != 1 : o->arr != (c == 'o' ? A_4B : A_2H))
      return no_match(true, "wrong kind of element");
  } else if (e < 0 || e > 3 || !set_or_same(&st.e, e)) {
    return no_match(true, "wrong kind of element");
  }
  if (c == 'i' || c == 'j') {
    if (i >= 16 >> e)
      return no_match(true, "the element number is out of range");
    st.op |= (c == 'i' ? (i << (e + 1) | 1 << e) << 16 : i << (e + 11)) | n << position(p);
    st.i++;
    return true;
  }
  if (c == '@') {
    if (e != 3 || i != 1)
      return no_match(true, "only .d[1] is possible here");
    st.op |= n << position(p);
    st.i++;
    return true;
  }
  if (c == '$') {
    if (i > 3)
      return no_match(true, "the element number is out of range");
    st.op |= n << 16 | i << 12;
    st.i++;
    return true;
  }
  if (c == 'P' || (c == 'l' && e == 1)) {
    bits = (i & 1) << 20 | (i >> 1 & 1) << 21 | (i >> 2 & 1) << 11;
    if (n > 15)
      return no_match(true, "only v0 to v15 are possible here");
    if (i > 7)
      return no_match(true, "the element number is out of range");
  } else if (c == 'o' || c == 'p' || (c == 'l' && e == 2) || (c == 'C' && e == 1)) {
    bits = (i & 1) << 21 | (i >> 1 & 1) << 11;
    if (i > (c == 'C' && st.q == 0 ? 1 : 3))
      return no_match(true, "the element number is out of range");
  } else {
    bits = i << 11;
    if (i > 1 || e < 2)
      return no_match(true, "the element number is out of range");
  }
  st.op |= bits | n << 16;
  st.i++;
  return true;
}

// A register with a shift or, for class T, an extension.
static bool shifted_reg(char c) {
  Op *o = &st.ops[st.i], *sh = st.i + 1 < st.nops ? o + 1 : NULL;
  if (c != 'T') {
    if (!reg_operand('r', 'm'))
      return false;
    if (sh) {
      if (sh->kind != K_SHIFT)
        return wrong("a shift");
      if (sh->sh > (c == 's' ? SH_ROR : SH_ASR) || !sh->has_amount)
        return no_match(true, "bad shift");
      if (!in_range(sh->amount, 0, st.sf ? 63 : 31))
        return false;
      st.op |= sh->sh << 22 | (int)sh->amount << 10;
      st.i++;
    }
    return true;
  }
  if (o->kind != K_REG || (o->cls != 'w' && o->cls != 'x'))
    return wrong("a general register");
  if ((o->n == 31 && o->sp) || (o->cls == 'x' && !st.sf))
    return no_match(true, "this register is not possible here");
  int option = st.sf ? 3 : 2, amount = 0;
  if (sh) {
    if (sh->kind != K_SHIFT)
      return wrong("an extension");
    if (sh->sh != SH_LSL ? sh->sh < SH_EXT : !sh->has_amount)
      return no_match(true, "bad extension");
    if (sh->sh != SH_LSL)
      option = sh->sh - SH_EXT;
    if (sh->has_amount && !in_range(sh->amount, 0, 4))
      return false;
    amount = sh->amount;
  }
  if (st.sf && o->cls == 'w' && (!sh || sh->sh == SH_LSL))
    return no_match(true, "a W register needs an extension here");
  st.op |= o->n << 16 | option << 13 | amount << 10;
  st.i += sh ? 2 : 1;
  return true;
}

static bool immediate(char p) {
  Op *o = &st.ops[st.i], *sh = st.i + 1 < st.nops ? o + 1 : NULL;
  int64_t v;
  uint32_t enc;
  int part = 0;
  switch (p) {
  case 'a':                                      // add, sub
    if (o->kind != K_TEXT)
      return wrong("a constant");
    if (sh) {
      if (sh->kind != K_SHIFT)
        return wrong("a shift");
      if (sh->sh != SH_LSL || (sh->amount != 0 && sh->amount != 12))
        return no_match(true, "the shift must be lsl #0 or lsl #12");
      st.op |= (sh->amount == 12) << 22;
    }
    if (*o->s == ':') {
      int r = modifier_reloc(op_expr(o)->modifier, '+', 0, NULL);
      if (!r)
        return false;
      if (endswith(o->e.modifier, "_hi12"))
        st.op |= 1 << 22;
      add_fixup(r, o->e);
    } else if (!asm_is_const(op_expr(o), &v)) {
      if (o->e.sym && !o->e.sub)
        return no_match(true, "not a constant");
      add_fixup(R_NUMBER, o->e);
    } else if (!put_number(&st.op, v)) {
      return no_match(true, format("the constant %lld cannot be encoded", (long long)v));
    }
    st.i += sh ? 2 : 1;
    return true;
  case 'l': case '~':                            // and, orr, ...; ~ of the inverse
    if (!op_const(o, &v) || !w_value(&v))
      return false;
    if (!logical_imm(p == '~' ? ~v : v, st.sf ? 64 : 32, &enc))
      return no_match(true, "this constant is no bit mask that can be encoded");
    st.op |= enc << 10;
    st.i++;
    return true;
  case 'w':                                      // movz, movn, movk
    if (o->kind != K_TEXT)
      return wrong("a constant");
    if (*o->s == ':') {
      int r = modifier_reloc(op_expr(o)->modifier, '0', 0, &part);
      if (!r)
        return false;
      add_fixup(r, o->e);
    } else if (!asm_is_const(op_expr(o), &v)) {
      if (o->e.sym && !o->e.sub)
        return no_match(true, "not a constant");
      add_fixup(R_NUMBER, o->e);
    } else {
      if (!in_range(v, 0, 0xffff))
        return false;
      st.op |= v << 5;
    }
    if (sh) {
      if (sh->kind != K_SHIFT)
        return wrong("a shift");
      if (*o->s == ':' || sh->sh != SH_LSL || sh->amount & 15 || sh->amount < 0 || sh->amount > (st.sf ? 48 : 16))
        return no_match(true, "bad shift");
      part = sh->amount / 16;
    }
    st.op |= part << 21;
    st.i += sh ? 2 : 1;
    return true;
  case 'm':
    return mov_imm();
  }
  unreachable();
}

// Bit fields and the shifts and extracts made of them. N is the width bit.
static bool bitfield(char p) {
  int width = st.sf ? 64 : 32, immr, imms;
  int64_t a, b;
  st.op |= st.sf << 22;
  if (!take_const(0, width - 1, &a))
    return false;
  switch (p) {
  case '<': immr = -a & (width - 1); imms = width - 1 - a; break;
  case '>': immr = a; imms = width - 1; break;
  case '^':                                      // extr
    immr = 0;
    imms = a;
    break;
  default:
    if (!take_const(p == 'f' ? 0 : 1, p == 'f' ? width - 1 : width - a, &b))
      return false;
    immr = p == 'z' ? -a & (width - 1) : a;
    imms = p == 'f' ? b : p == 'z' ? b - 1 : a + b - 1;
  }
  st.op |= (p == '^' ? 0 : immr << 16) | imms << 10;
  return true;
}

// Small constants with a place of their own.
static bool small_const(char p) {
  int64_t v;
  int esize = 8 << (st.e < 0 ? 0 : st.e);
  static const struct { char p; uint32_t max; char pos; } plain[] = {
    {'a', 0xffff, 5}, {'b', 31, 16}, {'c', 15, 0}, {'d', 127, 5}, {'e', 15, 8}, {'f', 0xffff, 0},
    {'h', 63, 10}, {'j', 63, 15}, {'k', 15, 10}, {'o', 7, 16}, {'p', 7, 5},
  };
  for (int i = 0; i < sizeof plain / sizeof *plain; i++)
    if (plain[i].p == p) {
      if (!take_const(0, plain[i].max, &v))
        return false;
      st.op |= v << plain[i].pos;
      return true;
    }
  switch (p) {
  case 'l':                                      // addg
    if (!take_const(0, 1008, &v))
      return false;
    if (v & 15)
      return no_match(true, "the constant must be a multiple of 16");
    st.op |= v << 12;
    return true;
  case 'm':                                      // tbz
    if (!take_const(0, st.sf ? 63 : 31, &v))
      return false;
    st.op |= (v & 31) << 19 | (uint32_t)(v >> 5) << 31;
    return true;
  case 'i':                                      // ext
    if (!take_const(0, st.q ? 15 : 7, &v))
      return false;
    st.op |= v << 11;
    return true;
  case '<':                                      // shl
    if (!take_const(0, esize - 1, &v))
      return false;
    st.op |= (esize + v) << 16;
    return true;
  case '>':                                      // sshr; fraction bits
    if (!take_const(1, esize, &v))
      return false;
    st.op |= (2 * esize - v) << 16;
    return true;
  case '=':                                      // shll
    return take_const(esize, esize, &v);
  case '6':                                      // fraction bits with a general register
    if (!take_const(1, st.sf ? 64 : 32, &v))
      return false;
    st.op |= (64 - v) << 10;
    return true;
  case 'M': case 'N':                            // abs, smax: 8 bits, signed or not
    if (!take_const(p == 'M' ? -128 : 0, p == 'M' ? 127 : 255, &v))
      return false;
    st.op |= (v & 255) << 10;
    return true;
  case 'x': case 'y': case 'r':                  // rotations of fcmla and fcadd
    if (!take_const(0, 270, &v))
      return false;
    if (v % 90 || (p == 'r' && v != 90 && v != 270))
      return no_match(true, "bad rotation");
    st.op |= p == 'r' ? (v == 270) << 12 : v / 90 << (p == 'x' ? 11 : 13);
    return true;
  }
  unreachable();
}

static bool take_zero(bool fp) {
  Op *o = &st.ops[st.i];
  double v = 1;
  int64_t i = 1;
  if (fp ? !float_const(o, 2, &v) || v != 0 : !op_const(o, &i) || i)
    return no_match(true, "only zero is possible here");
  st.i++;
  return true;
}

// ldr r, =value: the value goes to a literal pool.
static bool literal(void);

static bool operand(char c, char p, char *name) {
  int64_t v;
  uint32_t imm;
  Op *o = &st.ops[st.i];
  switch (c) {
  case 'v': case 'V': case 'U': case 'D': case '%': case 'G':
    return vector_operand(c, p);
  case 'l': case 'o': case 'p': case 'P': case 'C': case 'i': case 'j': case '$': case '@':
    return element_operand(c, p);
  case 'g':                                      // like K; dup also has the size there
    st.op |= st.e < 0 ? 0 : 1 << (16 + st.e);
    return reg_operand('k', p);
  case 'S': case 's': case 'T':
    return shifted_reg(c);
  case 'I':
    return immediate(p);
  case 'B':
    return bitfield(p);
  case 'u':
    return small_const(p);
  case 'M':
    return modified_imm(name);
  case 'A':
    return mem_op(p);
  case 'J':
    switch (p) {
    case 'b': return take_label(0, R_JUMP26);
    case 'c': return take_label(0, R_CALL26);
    case 'j': return take_label(0, R_CONDBR19);
    case 't': return take_label(0, R_TSTBR14);
    case 'a': return take_label('a', R_ADR_LO21);
    case 'p': return take_label('p', R_ADR_PAGE);
    }
    return o->kind == K_TEXT && *o->s == '=' ? literal() : take_label('l', R_LD_LO19);
  case 'c':                                      // conditions; i: the inverse is encoded
    if (o->kind != K_TEXT || (v = find_cond(o->s)) < 0)
      return wrong("a condition");
    if (p == 'i' && v >= 14)
      return no_match(true, "al and nv are not possible here");
    st.op |= (p == 'i' ? v ^ 1 : v) << 12;
    st.i++;
    return true;
  case 'F':                                      // 8-bit floating-point constant
    if (!take_fp8(st.ft == 3 ? 1 : st.ft + 2, &imm))
      return false;
    st.op |= imm << 13;
    return true;
  case 'N':
    return take_zero(p == 'f');
  case 'L':                                      // list of tbl
    if (o->kind != K_LIST || o->idx >= 0)
      return wrong("a register list");
    if (o->arr != A_16B)
      return no_match(true, "the list must hold 16b vectors");
    st.op |= o->n << 5 | (o->count - 1) << 13;
    st.i++;
    return true;
  case 'O':
    if (p == 'p') {
      if (!take_name(find_prefetch, 31, "a prefetch operation", &v))
        return false;
      st.op |= v;
      return true;
    }
    if (!take_name(find_barrier, 15, "a barrier option", &v))
      return false;
    st.op |= v << 8;
    return true;
  }
  return reg_operand(c, p);
}

// How the main arrangement is encoded.
enum {
  M_NONE,
  M_Q,        // only the 128-bit bit
  M_SIZE,     // element size at bit 22
  M_FP,       // s or d at bit 22; the half-precision form has another opcode
  M_FPEL,     // the same, by element
  M_NARROW,   // h or s (or b) at bit 22
  M_2 = 8,    // the name with a 2 at the end handles the upper half
};

typedef struct {
  uint32_t op;
  uint8_t mode, set;   // set: allowed arrangements, by number
  char s[22];          // mnemonic, blank, pattern
} Insn;

static const Insn insns[] = {
#include "asm_arm64_insns.h"
};
#define NINSNS (int)(sizeof insns / sizeof *insns)

static bool set_arrangement(const Insn *in, bool upper) {
  int e = st.e, q = st.q < 0 ? 0 : st.q;
  if (e >= 0 && !(in->set >> (e * 2) & (st.q < 0 ? 3 : 1 << q)))
    return no_match(true, "this arrangement or size does not exist here");
  if (in->mode & M_2) {
    if (st.q >= 0 && st.q != upper)
      return no_match(true, upper ? "the upper half needs a 128-bit vector" : "a 64-bit vector expected");
    q = upper;
  }
  switch (in->mode & ~M_2) {
  case M_NONE: return true;
  case M_SIZE: st.op |= e << 22; break;
  case M_NARROW: st.op |= (e - 1) << 22; break;
  case M_FPEL:
    if (e == 1)
      st.op &= ~(1u << 23);
    st.op |= (e == 3) << 22;
    break;
  case M_FP:
    st.op |= (e == 3) << 22;
    if (e == 1) {
      if (st.op >> 10 & 1)                       // three operands
        st.op = (st.op & ~0x0020c000u) | 1 << 22;
      else                                       // two
        st.op |= 0x00580000;
    }
    break;
  }
  st.op |= (uint32_t)q << 30;
  return true;
}

static bool try_row(const Insn *in, char *pat, bool upper) {
  st.op = in->op;
  st.i = 0;
  st.sf = st.ft = st.e = st.q = -1;
  st.fix_reloc = 0;
  char *name = (char *)in->s;
  if (*pat == 'M')
    name = xstrndup(name, pat - name - 1);
  for (; *pat; pat += 2) {
    if (*pat == '_') {                           // sxtl: a shift by 0
      st.op |= 1 << (19 + st.e);
      continue;
    }
    if (st.i >= st.nops)
      return no_match(true, "missing operand");
    if (!operand(pat[0], pat[1], name))
      return false;
  }
  if (st.i < st.nops)
    return no_match(true, "too many operands");
  if (st.ft > 0)
    st.op |= st.ft << 22;
  return set_arrangement(in, upper);
}

static void emit(void) {
  ObjSection *sec = asm_section(st.as);
  if (sec->align < 4)
    sec->align = 4;
  asm_u32(st.as, st.op);
  if (st.fix_reloc)
    asm_fixup(st.as, 0, st.fix_reloc, st.fix_expr);
  if (tlsdesc_call.sym)
    asm_fixup(st.as, 0, R_TLSDESC_CALL, tlsdesc_call);
  tlsdesc_call.sym = NULL;
}

// ---- Families with regular names -------------------------------------------

// Scalable vectors: a better message than one about the operands.
static void no_sve(void) {
  for (int i = 0; i < st.nops; i++) {
    char *s = st.ops[i].s;
    s += *s == '{';
    s = skip_blanks(s);
    size_t len = strcspn(s, "./");
    if ((*s == 'z' || *s == 'p') && s[len] && len > 1 && small_number(xstrndup(s + 1, len - 1)) >= 0)
      asm_error(st.as, "SVE and SME instructions are not supported");
  }
}

static noreturn void bad_operands(char *name) {
  no_sve();
  asm_error(st.as, "bad operands of '%s'%s%s", name, st.why ? ": " : "", st.why ? st.why : "");
}

// Cuts s off the start of *p.
static bool cut(char **p, char *s) {
  if (!startswith(*p, s))
    return false;
  *p += strlen(s);
  return true;
}

// Matches all operands against a pattern.
static void need(char *name, char *pat) {
  for (; *pat; pat += 2)
    if (st.i >= st.nops || !operand(pat[0], pat[1], name))
      bad_operands(name);
  if (st.i < st.nops)
    asm_error(st.as, "too many operands of '%s'", name);
}

// Atomics: <operation>[a][l][b|h]
static bool atomic(char *name) {
  static const char ops[][5] = {"add", "clr", "eor", "set", "smax", "smin", "umax", "umin"};
  char *p = name;
  bool st_form = false, cas = false, pair = false;
  uint32_t op;
  if (cut(&p, "casp")) {
    pair = true;
    op = 0x08207c00;
  } else if (cut(&p, "cas")) {
    cas = true;
    op = 0x08a07c00;
  } else if (cut(&p, "swpp") || cut(&p, "ldclrp") || cut(&p, "ldsetp")) {   // 128 bits
    op = name[1] == 'w' ? 0x19208000 : name[2] == 'c' ? 0x19201000 : 0x19203000;
    op |= cut(&p, "a") << 23;
    st.op = op | cut(&p, "l") << 22;
    if (!*p)
      need(name, "xdxsA0");
    return !*p;
  } else if (cut(&p, "swp")) {
    op = 0x38208000;
  } else {
    st_form = name[0] == 's';
    if (!cut(&p, "ld") && !cut(&p, "st"))
      return false;
    int i = 0;
    while (i < 8 && !cut(&p, (char *)ops[i]))
      i++;
    if (i == 8)
      return false;
    op = 0x38200000 | i << 12;
  }
  bool a = !st_form && cut(&p, "a"), l = cut(&p, "l");
  if (cas || pair)
    op |= a << 22 | l << 15;
  else
    op |= a << 23 | l << 22;
  bool b = !pair && cut(&p, "b"), h = !pair && !b && cut(&p, "h");
  if (*p)
    return false;
  st.op = op;
  if (pair) {
    for (int i = 0; i < 4; i += 2) {
      Op *o = &st.ops[i];
      if (st.nops != 5 || o->kind != K_REG || o[1].kind != K_REG || o->n & 1 || o->n == 31 ||
          (o[1].n != o->n + 1) || o->cls != o[1].cls)
        asm_error(st.as, "'%s' needs two pairs of registers, each starting with an even one", name);
    }
    st.ops[1] = st.ops[2];
    st.ops[2] = st.ops[4];
    st.nops = 3;
    need(name, "ysydA0");
    return true;
  }
  st.op |= b ? 0 : h ? 1u << 30 : 2u << 30;
  if (st_form)
    st.op |= 31;
  char width = b || h ? 'w' : 'y';
  char pat[] = {width, 's', width, 'd', 'A', '0', 0};
  need(name, st_form ? (char[]){width, 's', 'A', '0', 0} : pat);
  return true;
}

// Memory copy and set: cpy[f]{p,m,e}, set[g]{p,m,e} and options.
static bool memcopy(char *name) {
  char *p = name;
  bool cpy = cut(&p, "cpy");
  if (!cpy && !cut(&p, "set"))
    return false;
  uint32_t op = cpy ? cut(&p, "f") ? 0x19000400 : 0x1d000400 : cut(&p, "g") ? 0x1dc00400 : 0x19c00400;
  int stage = *p == 'p' ? 0 : *p == 'm' ? 1 : *p == 'e' ? 2 : -1;
  if (stage < 0)
    return false;
  p++;
  op |= stage << (cpy ? 22 : 14);
  // t and n, or (copies only) for reading and writing apart.
  if (!strcmp(p, "n") || !strcmp(p, "t") || !strcmp(p, "tn")) {
    int o = (*p == 't') | (p[strlen(p) - 1] == 'n') << 1;
    op |= cpy ? ((o & 1) * 3 | (o >> 1) * 12) << 12 : (uint32_t)o << 12;
  } else if (cpy) {
    int o = cut(&p, "wt") ? 1 : cut(&p, "rt") ? 2 : cut(&p, "t") ? 3 : 0;
    o |= cut(&p, "wn") ? 4 : cut(&p, "rn") ? 8 : cut(&p, "n") ? 12 : 0;
    op |= o << 12;
    if (*p)
      return false;
  } else if (*p) {
    return false;
  }
  st.op = op;
  // The operands are [xd]!, [xs]!, xn! or [xd]!, xn!, xs.
  Op *o = st.ops;
  if (st.nops != 3 || o[0].kind != K_MEM || !o[0].bang || o[0].nin != 1 || o[0].in[0].kind != K_REG ||
      o[0].in[0].cls != 'x' || o[0].in[0].n == 31)
    asm_error(st.as, "'%s' needs [xd]! and two more operands", name);
  st.op |= o[0].in[0].n;
  st.i = 1;
  if (!cpy) {
    need(name, "x!xs");
    return true;
  }
  if (o[1].kind != K_MEM || !o[1].bang || o[1].nin != 1 || o[1].in[0].kind != K_REG || o[1].in[0].cls != 'x' ||
      o[1].in[0].n == 31)
    asm_error(st.as, "'%s' needs [xd]!, [xs]!, xn!", name);
  st.op |= o[1].in[0].n << 16;
  st.i = 2;
  need(name, "x!");
  return true;
}

// ld1 to ld4, st1 to st4, ld1r to ld4r
static bool structure(char *name) {
  bool load = startswith(name, "ld");
  if (!load && !startswith(name, "st"))
    return false;
  int n = name[2] - '0';
  if (n < 1 || n > 4 || (name[3] && !(load && !strcmp(name + 3, "r"))))
    return false;
  bool rep = name[3];
  Op *l = &st.ops[0], *m = &st.ops[1];
  if (st.nops < 2 || l->kind != K_LIST)
    asm_error(st.as, "'%s' needs a register list and a memory operand", name);
  bool one = l->idx >= 0;
  int e = l->arr >= A_B ? (l->arr - A_B) >> 1 : l->arr >> 1, q = l->arr & 1, size;
  if (one ? l->arr < A_B || rep : l->arr > A_2D || (l->arr == A_1D && n > 1 && !rep))
    asm_error(st.as, "wrong arrangement of the vectors of '%s'", name);
  if (l->count != n && (n != 1 || one || rep))
    asm_error(st.as, "'%s' needs a list of %d register%s", name, n, n > 1 ? "s" : "");
  if (one || rep) {
    size = n << e;
    st.op = 0x0d000000 | ((n - 1) & 1) << 21 | ((n - 1) >> 1) << 13;
    if (rep) {
      st.op |= 0xc000 | e << 10 | (uint32_t)q << 30;
    } else {
      int i = l->idx << e;                       // Q:S:size, from the byte number
      if (i > 15)
        asm_error(st.as, "the element number is out of range");
      if (e == 3)
        i |= 1;
      st.op |= (e == 0 ? 0 : e == 1 ? 2 : 4) << 13 | (i & 7) << 10 | (uint32_t)(i >> 3) << 30;
    }
  } else {
    static const uint8_t opcode[2][5] = {{0, 7, 10, 6, 2}, {0, 0, 8, 4, 0}};
    size = l->count * (q ? 16 : 8);
    st.op = 0x0c000000 | opcode[n > 1][l->count] << 12 | e << 10 | (uint32_t)q << 30;
  }
  st.op |= load << 22 | l->n;
  st.i = 1;
  if (!mem_base(m))
    bad_operands(name);
  if (m->nin != 1 || m->bang)
    asm_error(st.as, "'%s' has no such addressing mode", name);
  if (st.nops == 3) {
    Op *o = &st.ops[2];
    int64_t v;
    st.op |= 1 << 23;
    if (o->kind == K_REG && o->cls == 'x' && o->n != 31) {
      st.op |= o->n << 16;
    } else {
      st.i = 2;
      if (!op_const(o, &v))
        bad_operands(name);
      if (v != size)
        asm_error(st.as, "the increment must be %d or a register", size);
      st.op |= 31 << 16;
    }
  } else if (st.nops > 3) {
    asm_error(st.as, "too many operands of '%s'", name);
  }
  return true;
}

// ---- System instructions ---------------------------------------------------

#define SYSREG(op0, op1, crn, crm, op2) ((op0) << 14 | (op1) << 11 | (crn) << 7 | (crm) << 3 | (op2))

static const struct { uint16_t enc; char s[18]; } sysregs[] = {
#include "asm_arm64_sys.h"
};

// Names with a number: the place of the number in the encoding follows from the
// kind: 'm' the register (CRm), 'p' CRm<1:0> and op2, 'h' CRm<0> and op2.
static const struct { char s[14]; char tail[5]; char kind; uint8_t max; uint16_t enc; } sysreg_groups[] = {
  {"dbgbvr", "_el1", 'm', 15, SYSREG(2, 0, 0, 0, 4)}, {"dbgbcr", "_el1", 'm', 15, SYSREG(2, 0, 0, 0, 5)},
  {"dbgwvr", "_el1", 'm', 15, SYSREG(2, 0, 0, 0, 6)}, {"dbgwcr", "_el1", 'm', 15, SYSREG(2, 0, 0, 0, 7)},
  {"pmevcntr", "_el0", 'p', 30, SYSREG(3, 3, 14, 8, 0)}, {"pmevtyper", "_el0", 'p', 30, SYSREG(3, 3, 14, 12, 0)},
  {"ich_lr", "_el2", 'h', 15, SYSREG(3, 4, 12, 12, 0)},
  {"ich_ap0r", "_el2", 'h', 3, SYSREG(3, 4, 12, 8, 0)}, {"ich_ap1r", "_el2", 'h', 3, SYSREG(3, 4, 12, 9, 0)},
  {"icc_ap0r", "_el1", 'h', 3, SYSREG(3, 0, 12, 8, 4)}, {"icc_ap1r", "_el1", 'h', 3, SYSREG(3, 0, 12, 9, 0)},
  {"amevcntr0", "_el0", 'h', 3, SYSREG(3, 3, 13, 4, 0)}, {"amevtyper0", "_el0", 'h', 3, SYSREG(3, 3, 13, 6, 0)},
  {"amevcntr1", "_el0", 'h', 15, SYSREG(3, 3, 13, 12, 0)}, {"amevtyper1", "_el0", 'h', 15, SYSREG(3, 3, 13, 14, 0)},
};

// The number of a system register, from its name or s<op0>_<op1>_c<n>_c<m>_<op2>.
static int find_sysreg(char *name) {
  int f[5], len = 0;
  char *s = lower(name);
  for (int i = 0; i < sizeof sysregs / sizeof *sysregs; i++)
    if (!strcmp(sysregs[i].s, s))
      return sysregs[i].enc;
  if (sscanf(s, "s%1d_%1d_c%2d_c%2d_%1d%n", &f[0], &f[1], &f[2], &f[3], &f[4], &len) == 5 && !s[len])
    return f[0] < 4 && f[1] < 8 && f[2] < 16 && f[3] < 16 && f[4] < 8 ? SYSREG(f[0], f[1], f[2], f[3], f[4]) : -1;
  for (int i = 0; i < sizeof sysreg_groups / sizeof *sysreg_groups; i++) {
    char *p = s;
    if (!cut(&p, (char *)sysreg_groups[i].s) || !endswith(p, sysreg_groups[i].tail))
      continue;
    int n = small_number(xstrndup(p, strlen(p) - strlen(sysreg_groups[i].tail)));
    if (n >= 0 && n <= sysreg_groups[i].max)
      return sysreg_groups[i].enc + (sysreg_groups[i].kind == 'm' ? n << 3 : n);
  }
  return -1;
}

// Operations of dc, ic, at and tlbi: op1, CRm and op2; CRn is that of the
// instruction. Those with reg take an address.
#define SYSOP(op1, crm, op2) ((op1) << 7 | (crm) << 3 | (op2))
static const struct { char insn, reg; uint16_t enc; char s[13]; } sysops[] = {
  {'d', 1, SYSOP(0, 6, 1), "ivac"}, {'d', 1, SYSOP(0, 6, 2), "isw"}, {'d', 1, SYSOP(0, 10, 2), "csw"},
  {'d', 1, SYSOP(0, 14, 2), "cisw"}, {'d', 1, SYSOP(3, 4, 1), "zva"}, {'d', 1, SYSOP(3, 10, 1), "cvac"},
  {'d', 1, SYSOP(3, 11, 1), "cvau"}, {'d', 1, SYSOP(3, 14, 1), "civac"}, {'d', 1, SYSOP(3, 12, 1), "cvap"},
  {'d', 1, SYSOP(3, 13, 1), "cvadp"}, {'d', 1, SYSOP(0, 6, 3), "igvac"}, {'d', 1, SYSOP(0, 6, 4), "igsw"},
  {'d', 1, SYSOP(0, 6, 5), "igdvac"}, {'d', 1, SYSOP(0, 6, 6), "igdsw"}, {'d', 1, SYSOP(0, 10, 4), "cgsw"},
  {'d', 1, SYSOP(0, 10, 6), "cgdsw"}, {'d', 1, SYSOP(0, 14, 4), "cigsw"}, {'d', 1, SYSOP(0, 14, 6), "cigdsw"},
  {'d', 1, SYSOP(3, 10, 3), "cgvac"}, {'d', 1, SYSOP(3, 10, 5), "cgdvac"}, {'d', 1, SYSOP(3, 12, 3), "cgvap"},
  {'d', 1, SYSOP(3, 12, 5), "cgdvap"}, {'d', 1, SYSOP(3, 13, 3), "cgvadp"}, {'d', 1, SYSOP(3, 13, 5), "cgdvadp"},
  {'d', 1, SYSOP(3, 14, 3), "cigvac"}, {'d', 1, SYSOP(3, 14, 5), "cigdvac"}, {'d', 1, SYSOP(3, 4, 3), "gva"},
  {'d', 1, SYSOP(3, 4, 4), "gzva"},
  {'i', 0, SYSOP(0, 1, 0), "ialluis"}, {'i', 0, SYSOP(0, 5, 0), "iallu"}, {'i', 1, SYSOP(3, 5, 1), "ivau"},
  {'a', 1, SYSOP(0, 8, 0), "s1e1r"}, {'a', 1, SYSOP(0, 8, 1), "s1e1w"}, {'a', 1, SYSOP(0, 8, 2), "s1e0r"},
  {'a', 1, SYSOP(0, 8, 3), "s1e0w"}, {'a', 1, SYSOP(0, 9, 0), "s1e1rp"}, {'a', 1, SYSOP(0, 9, 1), "s1e1wp"},
  {'a', 1, SYSOP(4, 8, 0), "s1e2r"}, {'a', 1, SYSOP(4, 8, 1), "s1e2w"}, {'a', 1, SYSOP(4, 8, 4), "s12e1r"},
  {'a', 1, SYSOP(4, 8, 5), "s12e1w"}, {'a', 1, SYSOP(4, 8, 6), "s12e0r"}, {'a', 1, SYSOP(4, 8, 7), "s12e0w"},
  {'a', 1, SYSOP(6, 8, 0), "s1e3r"}, {'a', 1, SYSOP(6, 8, 1), "s1e3w"},
  // tlbi: the forms without a suffix; "is" and "os" have other values of CRm.
  {'t', 0, SYSOP(0, 7, 0), "vmalle1"}, {'t', 1, SYSOP(0, 7, 1), "vae1"}, {'t', 1, SYSOP(0, 7, 2), "aside1"},
  {'t', 1, SYSOP(0, 7, 3), "vaae1"}, {'t', 1, SYSOP(0, 7, 5), "vale1"}, {'t', 1, SYSOP(0, 7, 7), "vaale1"},
  {'t', 0, SYSOP(4, 7, 0), "alle2"}, {'t', 1, SYSOP(4, 7, 1), "vae2"}, {'t', 0, SYSOP(4, 7, 4), "alle1"},
  {'t', 1, SYSOP(4, 7, 5), "vale2"}, {'t', 0, SYSOP(4, 7, 6), "vmalls12e1"},
  {'t', 0, SYSOP(6, 7, 0), "alle3"}, {'t', 1, SYSOP(6, 7, 1), "vae3"}, {'t', 1, SYSOP(6, 7, 5), "vale3"},
  {'r', 1, SYSOP(0, 6, 1), "rvae1"}, {'r', 1, SYSOP(0, 6, 3), "rvaae1"}, {'r', 1, SYSOP(0, 6, 5), "rvale1"},
  {'r', 1, SYSOP(0, 6, 7), "rvaale1"}, {'r', 1, SYSOP(4, 6, 1), "rvae2"}, {'r', 1, SYSOP(4, 6, 5), "rvale2"},
  {'r', 1, SYSOP(6, 6, 1), "rvae3"}, {'r', 1, SYSOP(6, 6, 5), "rvale3"},
  {'2', 1, SYSOP(4, 4, 1), "ipas2e1"}, {'2', 1, SYSOP(4, 4, 5), "ipas2le1"},
  {'2', 1, SYSOP(4, 4, 2), "ripas2e1"}, {'2', 1, SYSOP(4, 4, 6), "ripas2le1"},
};

static bool system_op(char *name) {
  int crn;
  if (!strcmp(name, "dc") || !strcmp(name, "ic") || !strcmp(name, "at"))
    crn = 7;
  else if (!strcmp(name, "tlbi"))
    crn = 8;
  else
    return false;
  if (!st.nops || st.ops[0].kind != K_TEXT)
    asm_error(st.as, "'%s' needs the name of an operation", name);
  char *s = lower(st.ops[0].s), share = 0;
  if (*name == 't') {
    size_t len = strlen(s);
    if (len > 3 && !strcmp(s + len - 3, "nxs")) {
      crn = 9;
      s[len -= 3] = '\0';
    }
    if (len > 2 && s[len - 1] == 's' && (s[len - 2] == 'i' || s[len - 2] == 'o')) {
      share = s[len - 2];
      s[len - 2] = '\0';
    }
  }
  for (int i = 0; i < sizeof sysops / sizeof *sysops; i++) {
    char kind = sysops[i].insn;
    if (strcmp(sysops[i].s, s) || (kind != *name && !(*name == 't' && (kind == 'r' || kind == '2'))))
      continue;
    int crm = sysops[i].enc >> 3 & 15, op2 = sysops[i].enc & 7;
    if (share && kind == 't')
      crm = share == 'i' ? 3 : 1;
    else if (share && kind == 'r')
      crm = share == 'i' ? 2 : 5;
    else if (share == 'i')
      crm = 0;
    else if (share)                              // ipas2e1os 0, ipas2le1os 4, ripas2e1os 3, ripas2le1os 7
      op2 += *s == 'r' ? 1 : -1;
    st.op = 0xd5080000 | (sysops[i].enc >> 7) << 16 | crn << 12 | crm << 8 | op2 << 5;
    st.i = 1;
    if (!sysops[i].reg) {
      st.op |= 31;
      need(name, "");
    } else {
      need(name, "xd");
    }
    return true;
  }
  asm_error(st.as, "unknown operation '%s' of '%s'", st.ops[0].s, name);
}

// msr, mrs, sys, sysl and the instructions with optional operands of their own
static bool system_insn(char *name) {
  static const struct { char s[8]; uint8_t op1, op2, max; } fields[] = {   // msr field, #n
    {"spsel", 0, 5, 1}, {"daifset", 3, 6, 15}, {"daifclr", 3, 7, 15}, {"uao", 0, 3, 1},
    {"pan", 0, 4, 1}, {"dit", 3, 2, 1}, {"ssbs", 3, 1, 1}, {"tco", 3, 4, 1}, {"allint", 1, 0, 1},
  };
  Op *o = st.ops;
  int64_t v;
  if (!strcmp(name, "mrs") || !strcmp(name, "msr")) {
    bool read = name[1] == 'r';
    Op *r = &o[read];
    if (st.nops != 2 || r->kind != K_TEXT)
      asm_error(st.as, "'%s' needs a system register and a register", name);
    if (!read && o[1].kind == K_TEXT) {
      char *s = lower(r->s);
      for (int i = 0; i < sizeof fields / sizeof *fields; i++)
        if (!strcmp(fields[i].s, s)) {
          st.i = 1;
          if (!take_const(0, fields[i].max, &v))
            bad_operands(name);
          st.op = 0xd500401f | fields[i].op1 << 16 | (uint32_t)v << 8 | fields[i].op2 << 5;
          return true;
        }
    }
    int enc = find_sysreg(r->s);
    if (enc < 0)
      asm_error(st.as, "unknown system register '%s'", r->s);
    st.op = (read ? 0xd5200000 : 0xd5000000) | enc << 5;
    st.i = !read;
    st.nops = read ? 1 : 2;
    need(name, "xd");
    return true;
  }
  if (!strcmp(name, "sys") || !strcmp(name, "sysl")) {
    bool l = name[3];
    Op *f = &o[l];
    st.op = l ? 0xd5280000 : 0xd508001f;
    if (st.nops < 4 + l)
      asm_error(st.as, "'%s' needs #op1, Cn, Cm, #op2", name);
    for (int i = 0; i < 4; i++) {
      static const uint8_t pos[] = {16, 12, 8, 5};
      bool c = i == 1 || i == 2;
      st.i = i + l;
      v = c && (f[i].s[0] | 32) == 'c' ? small_number(f[i].s + 1) : -1;
      if (c ? v < 0 || v > 15 : !take_const(0, 7, &v))
        asm_error(st.as, "'%s' needs #op1, Cn, Cm, #op2", name);
      st.op |= (uint32_t)v << pos[i];
    }
    st.i = l ? 0 : 4;
    if (l) {
      if (st.nops > 5)
        asm_error(st.as, "too many operands of '%s'", name);
      st.nops = 1;
    }
    if (st.nops > st.i) {
      st.op &= ~31u;
      need(name, "xd");
    }
    return true;
  }
  if (!strcmp(name, "bti")) {
    static const char targets[][3] = {"", "c", "j", "jc"};
    int i = 0;
    if (st.nops)
      for (i = 1; i < 4 && strcasecmp(o->s, targets[i]); i++)
        ;
    if (i == 4 || st.nops > 1)
      asm_error(st.as, "the operand of 'bti' must be c, j or jc");
    st.op = 0xd503241f | i << 6;
    return true;
  }
  if (!strcmp(name, "chkfeat")) {
    if (st.nops != 1 || o->kind != K_REG || o->cls != 'x' || o->n != 16)
      asm_error(st.as, "the operand of 'chkfeat' must be x16");
    st.op = 0xd503251f;
    return true;
  }
  if (!strcmp(name, "dsb") && st.nops == 1 && o->kind == K_TEXT) {
    static const char nxs[][7] = {"oshnxs", "nshnxs", "ishnxs", "synxs"};
    for (int i = 0; i < 4; i++)
      if (!strcasecmp(nxs[i], o->s)) {
        st.op = 0xd503323f | i << 10;
        return true;
      }
  }
  if ((!strcmp(name, "psb") || !strcmp(name, "tsb")) && st.nops == 1 && !strcasecmp(o->s, "csync")) {
    st.op = *name == 'p' ? 0xd503223f : 0xd503225f;
    return true;
  }
  return system_op(name);
}

// ---- Instructions ----------------------------------------------------------

static int16_t row_heads[256], row_next[NINSNS];   // rows + 1, by the hash of their names

static unsigned name_hash(const char *s, size_t len) {
  unsigned h = 0;
  for (size_t i = 0; i < len; i++)
    h = h * 31 + (uint8_t)s[i];
  return (h ^ h >> 8) & 255;
}

static void hash_rows(void) {
  for (int i = NINSNS - 1; i >= 0; i--) {
    unsigned h = name_hash(insns[i].s, strcspn(insns[i].s, " "));
    row_next[i] = row_heads[h];
    row_heads[h] = i + 1;
  }
}

// Tries the rows of the first len characters of name.
static bool try_rows(char *name, size_t len, bool upper, bool *known) {
  for (int i = row_heads[name_hash(name, len)]; i; i = row_next[i - 1]) {
    const Insn *in = &insns[i - 1];
    if (strncmp(in->s, name, len) || (in->s[len] && in->s[len] != ' ') || (upper && !(in->mode & M_2)))
      continue;
    *known = true;
    if (try_row(in, (char *)in->s + len + (in->s[len] == ' '), upper))
      return true;
  }
  return false;
}

// b.eq, beq, bc.eq: the condition, or -1.
static int branch_cond(char *name) {
  if (name[0] != 'b')
    return -1;
  if (startswith(name, "bc."))
    return find_cond(name + 3);
  if (name[1] == '.')
    return find_cond(name + 2);
  int c = strlen(name) == 3 ? find_cond(name + 1) : -1;
  return c >= 14 ? -1 : c;
}

static void use(Asm *as) {
  if (cur != as) {
    cur = as;
    reg_aliases = (HashMap){0};
    tlsdesc_call.sym = NULL;
    literals = NULL;
    if (!row_heads[name_hash("add", 3)])
      hash_rows();
  }
  st.as = as;
  st.rank = 0;
  st.why = NULL;
  st.fix_reloc = 0;
  st.i = 0;
}

static void insn(Asm *as, char *mnemonic, char *ops) {
  use(as);
  ops = skip_blanks(ops);
  if (!strncasecmp(ops, ".req", 4) && !is_name_char(ops[4])) {
    Op o = {0};
    char *s = skip_blanks(ops + 4);
    size_t len = strcspn(s, " \t");
    char *to = lower(xstrndup(s, len));
    bool vec = *to == 'v' && small_number(to + 1) >= 0 && small_number(to + 1) < 32;
    if (*skip_blanks(s + len) || (!vec && !read_reg(&o, to, len)))
      asm_error(as, "'%s' is not a register", s);
    char *old = hashmap_get(&reg_aliases, to);
    hashmap_put(&reg_aliases, lower(mnemonic), old ? old : to);
    return;
  }
  st.nops = split(st.ops, ops);
  st.ops[st.nops].kind = K_NONE;
  char *name = lower(mnemonic);
  size_t len = strlen(name);
  bool known = false;
  int cond = branch_cond(name);
  if (cond >= 0) {
    st.op = 0x54000000 | (name[1] == 'c' && name[2] == '.') << 4 | cond;
    need(name, "Jj");
  } else if (!try_rows(name, len, false, &known) &&
             !(len > 1 && name[len - 1] == '2' && try_rows(name, len - 1, true, &known))) {
    st.i = 0;
    st.sf = st.ft = st.e = st.q = -1;
    if (known && strcmp(name, "dsb"))
      bad_operands(name);
    if (!system_insn(name) && !atomic(name) && !structure(name) && !memcopy(name)) {
      if (known)
        bad_operands(name);
      no_sve();
      asm_error(as, "unknown instruction '%s'", mnemonic);
    }
  }
  emit();
}

// ---- Literal pools ---------------------------------------------------------

struct Literal {
  Literal *next;
  ObjSection *sec;
  int size;
  AsmExpr e;
  AsmSym *label;
};

static bool literal(void) {
  uint32_t op = st.op;
  int size = op >> 26 & 1 ? 4 << (op >> 30) : op >> 30 == 1 ? 8 : 4;
  Op *o = &st.ops[st.i];
  if (!o->evaluated) {
    o->s++;
    op_expr(o);
    o->s--;
  }
  Literal **p = &literals;
  for (; *p; p = &(*p)->next) {
    Literal *l = *p;
    if (l->sec == asm_section(st.as) && l->size == size && l->e.sym == o->e.sym && l->e.sub == o->e.sub &&
        l->e.add == o->e.add && !l->e.modifier && !o->e.modifier)
      break;
  }
  if (!*p) {
    *p = xcalloc(1, sizeof(Literal));
    **p = (Literal){NULL, asm_section(st.as), size, o->e, asm_temp(st.as)};
  }
  st.fix_reloc = R_LD_LO19;
  st.fix_expr = (AsmExpr){.sym = (*p)->label};
  st.i++;
  return true;
}

// Writes the literals of a section (NULL: of all) to its end.
static void write_literals(Asm *as, ObjSection *sec) {
  if (cur != as)
    return;
  while (literals && !sec) {
    asm_set_section(as, literals->sec);
    write_literals(as, literals->sec);
  }
  for (int size = 4; size <= 16; size *= 2) {
    bool first = true;
    for (Literal **p = &literals; *p;) {
      Literal *l = *p;
      if (l->sec != sec || l->size != size) {
        p = &l->next;
        continue;
      }
      if (first)
        asm_align(as, size);
      first = false;
      asm_define(as, l->label);
      asm_data(as, size, l->e);
      *p = l->next;
    }
  }
}

static void finish(Asm *as) { write_literals(as, NULL); }

// ---- Directives and the rest of the interface ------------------------------

static bool directive(Asm *as, char *name, char *ops) {
  int size = !strcmp(name, ".word") ? 4 : !strcmp(name, ".xword") || !strcmp(name, ".dword") ? 8 : 0;
  if (size) {
    do
      asm_data(as, size, asm_expr(as, &ops));
    while (asm_eat(&ops, ","));
  } else if (!strcmp(name, ".inst")) {
    do {
      AsmExpr e = asm_expr(as, &ops);
      int64_t v;
      if (!asm_is_const(&e, &v) || v < INT32_MIN || v > UINT32_MAX)
        asm_error(as, ".inst needs 32-bit constants");
      asm_u32(as, v);
    } while (asm_eat(&ops, ","));
  } else if (!strcmp(name, ".ltorg") || !strcmp(name, ".pool")) {
    write_literals(as, asm_section(as));
  } else if (!strcmp(name, ".unreq")) {
    use(as);
    char *s = asm_ident(&ops);
    if (!s || !hashmap_get(&reg_aliases, lower(s)))
      asm_error(as, "'%s' is not a name given with .req", s ? s : "");
    hashmap_delete(&reg_aliases, lower(s));
  } else if (!strcmp(name, ".tlsdesccall")) {
    use(as);
    tlsdesc_call = asm_expr(as, &ops);
    tlsdesc_call.modifier = "tlsdesc";
  } else if (!strcmp(name, ".arch") || !strcmp(name, ".cpu") || !strcmp(name, ".arch_extension") ||
             !strcmp(name, ".variant_pcs")) {
    return true;   // every instruction is always available
  } else {
    return false;
  }
  if (*skip_blanks(ops))
    asm_error(as, "junk after '%s': '%s'", name, ops);
  return true;
}

static int pcrel(int reloc) {
  switch (reloc) {
  case R_ABS64: case R_ABS32: case R_ABS16:
    return reloc - R_ABS64 + R_PREL64;
  case R_ADR_PAGE: case R_ADR_PAGE_NC: case R_PLT32: case R_GOTPCREL32:
    return reloc;
  }
  return (reloc >= R_PREL64 && reloc <= R_PREL16) || (reloc >= R_LD_LO19 && reloc <= R_ADR_LO21) ||
         (reloc >= R_TSTBR14 && reloc <= R_CALL26) ? reloc : -1;
}

static int data_reloc(int size, bool pcrel, char *modifier) {
  if (modifier)
    return size != 4 ? -1 : !strcasecmp(modifier, "plt") ? R_PLT32 : !strcasecmp(modifier, "gotpcrel") ? R_GOTPCREL32 : -1;
  int r = size == 8 ? R_ABS64 : size == 4 ? R_ABS32 : size == 2 ? R_ABS16 : size == 1 && !pcrel ? R_BYTE : -1;
  return r < 0 || !pcrel ? r : r - R_ABS64 + R_PREL64;
}

static void fill_nops(uint8_t *p, size_t n) {
  for (; n & 3; n--)
    *p++ = 0;
  for (; n; n -= 4, p += 4)
    wr32(p, 0xd503201f);
}

const AsmTarget asm_arm64 = {insn, directive, patch, pcrel, data_reloc, fill_nops, finish, "//"};
