// asm_cfi.c - the .cfi_* directives of the assembler. They are collected with
// labels for their places; asm_cfi_finish writes .eh_frame when all addresses
// are known. A function with a directive that is accepted but has no
// implementation here gets no entry.
#include "asm.h"

enum {
  CFA_ADVANCE1 = 2, CFA_ADVANCE2 = 3, CFA_ADVANCE4 = 4, CFA_OFFSET_EXTENDED = 5, CFA_RESTORE_EXTENDED = 6,
  CFA_UNDEFINED = 7, CFA_SAME_VALUE = 8, CFA_REGISTER = 9, CFA_REMEMBER_STATE = 0x0a,
  CFA_RESTORE_STATE = 0x0b, CFA_DEF_CFA = 0x0c, CFA_DEF_CFA_REGISTER = 0x0d, CFA_DEF_CFA_OFFSET = 0x0e,
  CFA_OFFSET_EXTENDED_SF = 0x11, CFA_VAL_OFFSET = 0x14, CFA_VAL_OFFSET_SF = 0x15, CFA_NEGATE_RA_STATE = 0x2d,
  CFA_ADVANCE = 0x40, CFA_OFFSET = 0x80, CFA_RESTORE = 0xc0,
  PE_PCREL_S4 = 0x1b, PE_OMIT = 0xff,
};

// The instructions at one place.
typedef struct {
  AsmSym *at;
  ByteBuf code;
} Step;

typedef struct {
  AsmSym *begin, *end;
  Step *steps;
  int nsteps, cap;
  uint8_t pers_enc, lsda_enc;     // or PE_OMIT
  AsmExpr pers, lsda;
  int ra;                         // the return address register
  bool simple, signal, b_key;
  bool skip;                      // not to be written
} Proc;

typedef struct {
  Proc *p;                        // the first function with it
  uint64_t at;
} Cie;

struct AsmCfi {
  Proc **procs;
  int n, cap;
  Proc *cur;                      // between .cfi_startproc and .cfi_endproc
  int64_t cfa;                    // the offset of the CFA now
  int64_t *saved;                 // .cfi_remember_state
  int nsaved;
  bool off;                       // .cfi_sections without .eh_frame
};

static AsmCfi *cfi(Asm *as) { return *asm_cfi_data(as); }
static bool x86(Asm *as) { return asm_obj(as)->machine == EM_X86_64; }

static void uleb(ByteBuf *b, uint64_t v) {
  do {
    uint8_t c = v & 0x7f;
    v >>= 7;
    buf_u8(b, v ? c | 0x80 : c);
  } while (v);
}

static void sleb(ByteBuf *b, int64_t v) {
  for (;; v >>= 7) {
    uint8_t c = v & 0x7f;
    bool last = v >> 6 == 0 || v >> 6 == -1;
    buf_u8(b, last ? c : c | 0x80);
    if (last)
      return;
  }
}

static int64_t number(Asm *as, char **p) {
  AsmExpr e = asm_expr(as, p);
  int64_t v;
  if (!asm_is_const(&e, &v))
    asm_error(as, "the expression must be a constant");
  return v;
}

static void comma(Asm *as, char **p) {
  if (!asm_eat(p, ","))
    asm_error(as, "expected ','");
}

// A DWARF register number, or the name of a register.
static int reg(Asm *as, char **p) {
  static char *const names[] = {"rax", "rdx", "rcx", "rbx", "rsi", "rdi", "rbp", "rsp", "r8",
                                "r9",  "r10", "r11", "r12", "r13", "r14", "r15", "rip"};
  bool percent = asm_eat(p, "%");
  char *q = *p;
  char *s = asm_ident(&q);
  if (!s) {
    if (percent)
      asm_error(as, "expected a register");
    return (int)number(as, p);
  }
  *p = q;
  if (x86(as)) {
    for (int i = 0; i < (int)(sizeof(names) / sizeof(*names)); i++)
      if (!strcasecmp(s, names[i]))
        return i;
    if (!strncasecmp(s, "xmm", 3) && isdigit((unsigned char)s[3])) {
      int n = atoi(s + 3);
      if (n < 32)
        return n < 16 ? 17 + n : 67 + n - 16;
    }
  } else {
    if (!strcasecmp(s, "sp") || !strcasecmp(s, "wsp"))
      return 31;
    if (!strcasecmp(s, "lr"))
      return 30;
    if (!strcasecmp(s, "fp"))
      return 29;
    if (s[1] && s[1 + strspn(s + 1, "0123456789")] == '\0') {
      int n = atoi(s + 1);
      if (strchr("xwXW", s[0]) && n < 31)
        return n;
      if (strchr("bhsdqvBHSDQV", s[0]) && n < 32)
        return 64 + n;
    }
  }
  asm_error(as, "unknown register '%s'", s);
}

// Where the next instruction goes.
static ByteBuf *code(Asm *as, Proc *f) {
  if (f->nsteps == f->cap) {
    f->cap = f->cap ? 2 * f->cap : 8;
    f->steps = realloc(f->steps, sizeof(Step) * f->cap);
  }
  Step *s = &f->steps[f->nsteps++];
  *s = (Step){.at = asm_temp(as)};
  asm_define(as, s->at);
  return &s->code;
}

static void op_reg(Asm *as, int short_op, int op, int r) {
  ByteBuf *b = code(as, cfi(as)->cur);
  if (short_op && r < 64) {
    buf_u8(b, (uint8_t)(short_op | r));
  } else {
    buf_u8(b, (uint8_t)op);
    uleb(b, r);
  }
}

// Register r is saved at (val: is) the CFA + off.
static void saved(Asm *as, int r, int64_t off, bool val) {
  if (off % 8)
    asm_error(as, "the offset must be a multiple of 8");
  int64_t n = off / -8;
  op_reg(as, !val && n >= 0 ? CFA_OFFSET : 0,
         val ? (n < 0 ? CFA_VAL_OFFSET_SF : CFA_VAL_OFFSET) : n < 0 ? CFA_OFFSET_EXTENDED_SF : CFA_OFFSET_EXTENDED,
         r);
  ByteBuf *b = &cfi(as)->cur->steps[cfi(as)->cur->nsteps - 1].code;
  if (n < 0)
    sleb(b, n);
  else
    uleb(b, n);
}

static void start(Asm *as, char **p) {
  AsmCfi *c = cfi(as);
  Proc *f = xcalloc(1, sizeof(Proc));
  char *q = *p, *s = asm_ident(&q);
  if (s && !strcmp(s, "simple")) {
    f->simple = true;
    *p = q;
  }
  f->pers_enc = f->lsda_enc = PE_OMIT;
  f->ra = x86(as) ? 16 : 30;
  f->begin = asm_temp(as);
  asm_define(as, f->begin);
  // Of C only with tables for C's functions too; Windows has its own.
  f->skip = c->off || (asm_in_c(as) && !opt_unwind_tables) || target.os == OS_WINDOWS;
  if (c->n == c->cap) {
    c->cap = c->cap ? 2 * c->cap : 16;
    c->procs = realloc(c->procs, sizeof(Proc *) * c->cap);
  }
  c->procs[c->n++] = c->cur = f;
  c->cfa = x86(as) ? 8 : 0;
  c->nsaved = 0;
}

static void def_offset(Asm *as, int64_t off) {
  if (off < 0)
    asm_error(as, "the CFA cannot be below the register");
  cfi(as)->cfa = off;
  ByteBuf *b = code(as, cfi(as)->cur);
  buf_u8(b, CFA_DEF_CFA_OFFSET);
  uleb(b, off);
}

// The operands of .cfi_personality and .cfi_lsda.
static void address(Asm *as, char **p, uint8_t *enc, AsmExpr *e) {
  *enc = (uint8_t)number(as, p);
  if (*enc == PE_OMIT)
    return;
  comma(as, p);
  *e = asm_expr(as, p);
  int form = *enc & 15, how = *enc & 0x70;
  if ((form != 0 && form != 3 && form != 4 && form != 11 && form != 12) || (how != 0 && how != 0x10))
    asm_error(as, "unsupported encoding 0x%x", *enc);
  if (!e->sym || e->sub || e->modifier)
    asm_error(as, "expected a symbol");
}

bool asm_cfi(Asm *as, char *name, char *p) {
  enum {
    STARTPROC, ENDPROC, SECTIONS, PERSONALITY, LSDA, DEF_CFA, DEF_CFA_REGISTER, DEF_CFA_OFFSET,
    ADJUST_CFA_OFFSET, OFFSET, REL_OFFSET, REGISTER, RESTORE, UNDEFINED, SAME_VALUE, REMEMBER_STATE,
    RESTORE_STATE, RETURN_COLUMN, SIGNAL_FRAME, NEGATE_RA_STATE, WINDOW_SAVE, B_KEY_FRAME, ESCAPE,
    VAL_OFFSET, OTHER
  };
  static char *const names[] = {
    "startproc", "endproc", "sections", "personality", "lsda", "def_cfa", "def_cfa_register", "def_cfa_offset",
    "adjust_cfa_offset", "offset", "rel_offset", "register", "restore", "undefined", "same_value",
    "remember_state", "restore_state", "return_column", "signal_frame", "negate_ra_state", "window_save",
    "b_key_frame", "escape", "val_offset", "personality_id", "val_encoded_addr", "llvm_def_aspace_cfa",
    "mte_tagged_frame", "fde_data", "inline_lsda", "label",
  };
  int i = 0, n = sizeof(names) / sizeof(*names), r;
  while (i < n && strcmp(names[i], name + 5))
    i++;
  if (i == n)
    return false;
  if (!cfi(as))
    *asm_cfi_data(as) = xcalloc(1, sizeof(AsmCfi));
  AsmCfi *c = cfi(as);
  Proc *f = c->cur;
  ByteBuf *b;
  if (i == STARTPROC && f)
    asm_error(as, "the last .cfi_startproc has no .cfi_endproc");
  if (i != STARTPROC && i != SECTIONS && !f)
    asm_error(as, "%s without .cfi_startproc", name);
  switch (i) {
  case STARTPROC:
    start(as, &p);
    break;
  case ENDPROC:
    f->end = asm_temp(as);
    asm_define(as, f->end);
    c->cur = NULL;
    break;
  case SECTIONS:
    c->off = !strstr(p, ".eh_frame");
    return true;
  case PERSONALITY:
    address(as, &p, &f->pers_enc, &f->pers);
    break;
  case LSDA:
    address(as, &p, &f->lsda_enc, &f->lsda);
    break;
  case DEF_CFA:
    r = reg(as, &p);
    comma(as, &p);
    c->cfa = number(as, &p);
    b = code(as, f);
    buf_u8(b, CFA_DEF_CFA);
    uleb(b, r);
    uleb(b, c->cfa);
    break;
  case DEF_CFA_REGISTER:
    op_reg(as, 0, CFA_DEF_CFA_REGISTER, reg(as, &p));
    break;
  case DEF_CFA_OFFSET:
    def_offset(as, number(as, &p));
    break;
  case ADJUST_CFA_OFFSET:
    def_offset(as, c->cfa + number(as, &p));
    break;
  case OFFSET:
  case REL_OFFSET:
  case VAL_OFFSET:
    r = reg(as, &p);
    comma(as, &p);
    saved(as, r, number(as, &p) - (i == REL_OFFSET ? c->cfa : 0), i == VAL_OFFSET);
    break;
  case REGISTER:
    r = reg(as, &p);
    comma(as, &p);
    op_reg(as, 0, CFA_REGISTER, r);
    uleb(&f->steps[f->nsteps - 1].code, reg(as, &p));
    break;
  case RESTORE:
  case UNDEFINED:
  case SAME_VALUE:
    do
      op_reg(as, i == RESTORE ? CFA_RESTORE : 0,
             i == RESTORE ? CFA_RESTORE_EXTENDED : i == UNDEFINED ? CFA_UNDEFINED : CFA_SAME_VALUE, reg(as, &p));
    while (asm_eat(&p, ","));
    break;
  case REMEMBER_STATE:
    c->saved = realloc(c->saved, sizeof(int64_t) * (c->nsaved + 1));
    c->saved[c->nsaved++] = c->cfa;
    buf_u8(code(as, f), CFA_REMEMBER_STATE);
    break;
  case RESTORE_STATE:
    if (!c->nsaved)
      asm_error(as, ".cfi_restore_state without .cfi_remember_state");
    c->cfa = c->saved[--c->nsaved];
    buf_u8(code(as, f), CFA_RESTORE_STATE);
    break;
  case RETURN_COLUMN:
    f->ra = reg(as, &p);
    break;
  case SIGNAL_FRAME:
    f->signal = true;
    break;
  case NEGATE_RA_STATE:
  case WINDOW_SAVE:
    buf_u8(code(as, f), CFA_NEGATE_RA_STATE);
    break;
  case B_KEY_FRAME:
    f->b_key = true;
    break;
  case ESCAPE:
    b = code(as, f);
    do
      buf_u8(b, (uint8_t)number(as, &p));
    while (asm_eat(&p, ","));
    break;
  default:
    f->skip = true;
    return true;
  }
  p += strspn(p, " \t");
  if (*p)
    asm_error(as, "unexpected '%s'", p);
  return true;
}

//
// Output
//

static void put_address(Asm *as, ObjSection *s, uint8_t enc, AsmExpr e) {
  int form = enc & 15, size = form == 3 || form == 11 ? 4 : 8;
  int type = asm_target(as)->data_reloc(size, (enc & 0x70) != 0, NULL);
  ObjSymbol *sym = asm_reference(as, e.sym, &e.add);
  obj_reloc(s, s->data.len, type, sym, e.add);
  buf_zero(&s->data, size);
}

static bool same_cie(Proc *a, Proc *b) {
  return a->pers_enc == b->pers_enc && a->lsda_enc == b->lsda_enc && a->ra == b->ra &&
         a->simple == b->simple && a->signal == b->signal && a->b_key == b->b_key &&
         (a->pers_enc == PE_OMIT || (a->pers.sym == b->pers.sym && a->pers.add == b->pers.add));
}

static void end_entry(ByteBuf *b, uint64_t at) {
  while ((b->len - at) % 8 != 4)
    buf_u8(b, 0);        // DW_CFA_nop
  buf_patch_u32(b, at, (uint32_t)(b->len - at - 4));
}

static void put_cie(Asm *as, ObjSection *s, Proc *f) {
  ByteBuf *b = &s->data;
  uint64_t at = b->len;
  buf_u32(b, 0);         // length
  buf_u32(b, 0);         // a CIE
  buf_u8(b, 1);          // version
  char aug[8];
  snprintf(aug, sizeof(aug), "z%s%sR%s%s", f->pers_enc == PE_OMIT ? "" : "P", f->lsda_enc == PE_OMIT ? "" : "L",
           f->signal ? "S" : "", f->b_key ? "B" : "");
  buf_write(b, aug, strlen(aug) + 1);
  uleb(b, x86(as) ? 1 : 4);   // code alignment factor
  sleb(b, -8);                // data alignment factor
  uleb(b, f->ra);
  size_t len = b->len;
  buf_u8(b, 0);               // length of the data
  if (f->pers_enc != PE_OMIT) {
    buf_u8(b, f->pers_enc);
    put_address(as, s, f->pers_enc, f->pers);
  }
  if (f->lsda_enc != PE_OMIT)
    buf_u8(b, f->lsda_enc);
  buf_u8(b, PE_PCREL_S4);
  b->data[len] = (uint8_t)(b->len - len - 1);
  if (!f->simple) {
    buf_u8(b, CFA_DEF_CFA);
    uleb(b, x86(as) ? 7 : 31);
    uleb(b, x86(as) ? 8 : 0);
    if (x86(as)) {
      buf_u8(b, CFA_OFFSET | 16);
      uleb(b, 1);
    }
  }
  end_entry(b, at);
}

static void put_fde(Asm *as, ObjSection *s, Proc *f, uint64_t cie) {
  ByteBuf *b = &s->data;
  uint64_t at = b->len, pc = asm_address(f->begin);
  buf_u32(b, 0);
  buf_u32(b, (uint32_t)(b->len - cie));
  put_address(as, s, PE_PCREL_S4, (AsmExpr){.sym = f->begin});
  buf_u32(b, (uint32_t)(asm_address(f->end) - pc));
  if (f->lsda_enc == PE_OMIT) {
    buf_u8(b, 0);
  } else {
    int form = f->lsda_enc & 15;
    buf_u8(b, form == 3 || form == 11 ? 4 : 8);
    put_address(as, s, f->lsda_enc, f->lsda);
  }
  int align = x86(as) ? 1 : 4;
  for (int i = 0; i < f->nsteps; i++) {
    uint64_t to = asm_address(f->steps[i].at), d = (to - pc) / align;
    pc = to;
    if (d >= 65536) {
      buf_u8(b, CFA_ADVANCE4);
      buf_u32(b, (uint32_t)d);
    } else if (d >= 256) {
      buf_u8(b, CFA_ADVANCE2);
      buf_u16(b, (uint16_t)d);
    } else if (d >= 64) {
      buf_u8(b, CFA_ADVANCE1);
      buf_u8(b, (uint8_t)d);
    } else if (d) {
      buf_u8(b, (uint8_t)(CFA_ADVANCE | d));
    }
    buf_write(b, f->steps[i].code.data, f->steps[i].code.len);
  }
  end_entry(b, at);
}

void asm_cfi_finish(Asm *as) {
  AsmCfi *c = cfi(as);
  if (!c)
    return;
  Cie *cies = NULL;
  int ncies = 0;
  for (int i = 0; i < c->n; i++) {
    Proc *f = c->procs[i];
    if (f->skip)
      continue;
    ObjSection *s = obj_section(asm_obj(as), ".eh_frame", SEC_PROGBITS, SECF_ALLOC, 8);
    int k = 0;
    while (k < ncies && !same_cie(cies[k].p, f))
      k++;
    if (k == ncies) {
      cies = realloc(cies, sizeof(Cie) * ++ncies);
      cies[k] = (Cie){f, s->data.len};
      put_cie(as, s, f);
    }
    put_fde(as, s, f, cies[k].at);
  }
  free(cies);
}

// Whether a function has no .cfi_endproc yet.
bool asm_cfi_open(Asm *as) { return cfi(as) && cfi(as)->cur; }
