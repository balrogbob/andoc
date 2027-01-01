// eh_frame.c - unwind tables: .eh_frame (but on Windows, which has .pdata and
// .xdata, see win_unwind_emit) and, for functions with handlers,
// .gcc_except_table (see "Exceptions" in docs/CXX.md).
//
// A back end records what its prologue does to the stack (eh_cfa, eh_saved)
// and which calls can throw (eh_call); eh_emit then writes the function's
// tables. The formats are those of the Itanium C++ ABI and of GCC:
//
//  - .eh_frame has one CIE for functions without handlers and one with the
//    personality __gxx_personality_v0; every address is relative to its field.
//  - The LSDA is a header, the call sites, the actions and the type table.
//    All functions of a section share one type table at its end, so a type has
//    the same selector value in the whole file (eh_type_id).
//  - The personality and the type_info objects are reached through pointers
//    (DW.ref.*, one per linked file), so the tables need no dynamic relocations.
#include "andoc.h"

bool opt_unwind_tables;

enum {
  PE_ULEB = 0x01, PE_PCREL_S4 = 0x1b, PE_INDIRECT_PCREL_S4 = 0x9b, PE_OMIT = 0xff,
  CFA_ADVANCE = 0x40, CFA_OFFSET = 0x80, CFA_ADVANCE1 = 2, CFA_ADVANCE2 = 3, CFA_ADVANCE4 = 4,
  CFA_OFFSET_EXTENDED = 5, CFA_DEF_CFA = 0x0c, CFA_DEF_CFA_REGISTER = 0x0d, CFA_DEF_CFA_OFFSET = 0x0e, CFA_DEF_CFA_EXPRESSION = 0x0f,
};

// A .gcc_except_table section and the type table offsets to fill in.
typedef struct {
  ObjSection *sec;
  size_t *fix;
  int nfix, cap;
  int max_type;
  bool *used;       // by selector value: whether a function of the section catches it
  int cap_used;
} LsdaSec;

static ObjFile *obj;            // the object that the state below belongs to
static ObjSection *eh_sec;
static int64_t cie_off[2];      // of the CIE without and with a personality, or -1
static ObjSymbol *text_sym, *lsda_sym;   // section symbols
static LsdaSec *lsdas;
static int nlsdas;

static Obj **eh_types;          // by selector value - 1; NULL: catch (...)
static int neh_types, cap_eh_types;

int eh_type_id(Obj *type) {
  for (int i = 0; i < neh_types; i++)
    if (eh_types[i] == type)
      return i + 1;
  if (neh_types == cap_eh_types) {
    cap_eh_types = cap_eh_types ? 2 * cap_eh_types : 16;
    eh_types = realloc(eh_types, sizeof(Obj *) * cap_eh_types);
  }
  eh_types[neh_types++] = type;
  return neh_types;
}

Obj *eh_type_obj(int id) {
  return eh_types[id - 1];
}

static void use_type(LsdaSec *l, int id) {
  if (id >= l->cap_used) {
    int cap = MAX(2 * l->cap_used, id + 16);
    l->used = realloc(l->used, cap);
    memset(l->used + l->cap_used, 0, cap - l->cap_used);
    l->cap_used = cap;
  }
  l->used[id] = true;
  l->max_type = MAX(l->max_type, id);
}

bool eh_catches_all(EhPad *p) {
  return p->ntypes && !eh_types[p->types[p->ntypes - 1] - 1];
}

void eh_pad_types(EhPad *p, Obj **types, int n) {
  int *ids = xcalloc(n, sizeof(int));
  for (int i = 0; i < n; i++)
    ids[i] = eh_type_id(types[i]);
  eh_pad_add(p, &(EhPad){.types = ids, .ntypes = n});
  free(ids);
}

void eh_pad_add(EhPad *p, EhPad *outer) {
  if (eh_catches_all(p))
    return;
  p->cleanup |= outer->cleanup;
  int *types = xcalloc(p->ntypes + outer->ntypes, sizeof(int));
  int n = p->ntypes;
  if (n)
    memcpy(types, p->types, sizeof(int) * n);
  for (int i = 0; i < outer->ntypes; i++) {
    bool seen = false;
    for (int k = 0; k < n; k++)
      seen |= types[k] == outer->types[i];
    if (seen)
      continue;
    types[n++] = outer->types[i];
    if (!eh_types[outer->types[i] - 1])
      break;   // nothing gets past catch (...)
  }
  p->types = types;
  p->ntypes = n;
}

static int dwarf_reg(int reg, bool fp) {
  static const uint8_t x86[] = {0, 2, 1, 3, 7, 6, 4, 5, 8, 9, 10, 11, 12, 13, 14, 15};
  if (target.arch == ARCH_X86_64)
    return x86[reg];
  return fp ? 64 + reg : reg;
}

void eh_start(EhFunc *f, uint64_t begin) {
  f->begin = begin;
  f->ncfi = f->ncalls = 0;
  f->has_pads = f->apart = false;
  f->on = opt_unwind_tables;
}

static void add_cfi(EhFunc *f, uint64_t at, int op, int reg, int64_t off) {
  if (!f->on || target.os == OS_WINDOWS)
    return;
  if (f->ncfi == f->cap_cfi) {
    f->cap_cfi = f->cap_cfi ? 2 * f->cap_cfi : 16;
    f->cfi = realloc(f->cfi, sizeof(EhCfi) * f->cap_cfi);
  }
  f->cfi[f->ncfi++] = (EhCfi){at, op, reg, off};
}

void eh_cfa(EhFunc *f, uint64_t at, int reg, int64_t off) {
  add_cfi(f, at, CFA_DEF_CFA, dwarf_reg(reg, false), off);
}

void eh_cfa_kept(EhFunc *f, uint64_t at, int reg, int64_t slot, int64_t off) {
  add_cfi(f, at, CFA_DEF_CFA_EXPRESSION, dwarf_reg(reg, false), off);
  if (f->ncfi)
    f->cfi[f->ncfi - 1].slot = slot;
}

void eh_saved(EhFunc *f, uint64_t at, int reg, bool fp, int64_t off) {
  add_cfi(f, at, CFA_OFFSET, dwarf_reg(reg, fp), off);
}

void eh_call(EhFunc *f, uint64_t begin, uint64_t end, EhPad *pad) {
  if (!f->on)
    return;
  f->has_pads |= pad != NULL;
  EhCall *last = f->ncalls ? &f->calls[f->ncalls - 1] : NULL;
  bool apart = f->apart;
  f->apart = false;
  if (last && last->pad == pad && !apart) {   // nothing throws between the two
    last->end = end;
    return;
  }
  if (f->ncalls == f->cap_calls) {
    f->cap_calls = f->cap_calls ? 2 * f->cap_calls : 16;
    f->calls = realloc(f->calls, sizeof(EhCall) * f->cap_calls);
  }
  f->calls[f->ncalls++] = (EhCall){begin, end, pad};
}

// The personality calls std::terminate for a call that a table leaves out.
void eh_no_entry(EhFunc *f) {
  f->has_pads = f->apart = true;
}

static void uleb(ByteBuf *b, uint64_t v) {
  do {
    uint8_t c = v & 0x7f;
    v >>= 7;
    buf_u8(b, v ? c | 0x80 : c);
  } while (v);
}

static void sleb(ByteBuf *b, int64_t v) {
  for (;;) {
    uint8_t c = v & 0x7f;
    v >>= 7;
    if ((v == 0 && !(c & 0x40)) || (v == -1 && (c & 0x40))) {
      buf_u8(b, c);
      return;
    }
    buf_u8(b, c | 0x80);
  }
}

// A 4-byte field with the address of sym + addend, relative to the field.
static void put_pcrel(ObjSection *s, ObjSymbol *sym, int64_t addend) {
  obj_reloc(s, s->data.len, target.arch == ARCH_X86_64 ? R_X86_64_PC32 : R_AARCH64_PREL32, sym, addend);
  buf_u32(&s->data, 0);
}

// The section symbol of s; *last is the one the caller got before.
static ObjSymbol *sec_sym(ObjSection *s, ObjSymbol **last) {
  if (!*last || (*last)->sec != s) {
    *last = obj_local_symbol(obj, s->name, s, 0);   // the ELF writer merges those of a section
    (*last)->type = ST_SECTION;
  }
  return *last;
}

// The pointer variable that holds the address of symbol `name`.
static ObjSymbol *indirect(char *name, bool local) {
  ObjSection *s;
  ObjSymbol *ptr;
  char *ref = format("DW.ref.%s", name);
  if (local) {
    s = obj_section(obj, ".data", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE, 8);
    buf_align(&s->data, 8);
    ptr = obj_local_symbol(obj, ref, s, s->data.len);
    ptr->type = ST_OBJECT;
    ptr->size = 8;
  } else {
    ptr = obj_symbol(obj, ref);
    if (ptr->sec)
      return ptr;
    s = obj_section(obj, format(".data.rel.local.%s", ref), SEC_PROGBITS, SECF_ALLOC | SECF_WRITE, 8);
    s->comdat_sig = ref;
    obj_define(ptr, s, 0, 8, ST_OBJECT);
    ptr->bind = SB_WEAK;
    ptr->vis = SV_HIDDEN;
  }
  obj_reloc(s, s->data.len, data_reloc_type(), obj_symbol(obj, name), 0);
  buf_u64(&s->data, 0);
  return ptr;
}

static void begin_object(ObjFile *o) {
  if (obj == o)
    return;
  obj = o;
  eh_sec = target.os == OS_WINDOWS ? NULL : obj_section(o, ".eh_frame", SEC_PROGBITS, SECF_ALLOC, 8);
  cie_off[0] = cie_off[1] = -1;
  text_sym = lsda_sym = NULL;
}

static void end_entry(size_t at) {
  while ((eh_sec->data.len - at) % 8 != 4)
    buf_u8(&eh_sec->data, 0);   // DW_CFA_nop
  buf_patch_u32(&eh_sec->data, at, (uint32_t)(eh_sec->data.len - at - 4));
}

static void put_cie(bool pers) {
  bool x86 = target.arch == ARCH_X86_64;
  ByteBuf *b = &eh_sec->data;
  size_t at = b->len;
  cie_off[pers] = (int64_t)at;
  buf_u32(b, 0);                  // length
  buf_u32(b, 0);                  // a CIE
  buf_u8(b, 1);                   // version
  if (pers)
    buf_write(b, "zPLR", 5);
  else
    buf_write(b, "zR", 3);
  uleb(b, x86 ? 1 : 4);           // code alignment factor
  sleb(b, -8);                    // data alignment factor
  uleb(b, x86 ? 16 : 30);         // return address register
  if (pers) {
    uleb(b, 7);
    buf_u8(b, PE_INDIRECT_PCREL_S4);
    put_pcrel(eh_sec, indirect("__gxx_personality_v0", false), 0);
    buf_u8(b, PE_PCREL_S4);       // of the LSDA
  } else {
    uleb(b, 1);
  }
  buf_u8(b, PE_PCREL_S4);         // of the function
  buf_u8(b, CFA_DEF_CFA);
  uleb(b, x86 ? 7 : 31);          // the stack pointer
  uleb(b, x86 ? 8 : 0);
  if (x86) {
    buf_u8(b, CFA_OFFSET | 16);   // the return address
    uleb(b, 1);
  }
  end_entry(at);
}

// The call frame instructions of f.
static void put_cfi(ByteBuf *b, EhFunc *f) {
  int align = target.arch == ARCH_X86_64 ? 1 : 4;
  uint64_t at = f->begin;
  int cfa_reg = target.arch == ARCH_X86_64 ? 7 : 31;
  int64_t cfa_off = target.arch == ARCH_X86_64 ? 8 : 0;
  for (int i = 0; i < f->ncfi; i++) {
    EhCfi *c = &f->cfi[i];
    uint64_t d = (c->at - at) / align;
    at = c->at;
    if (d == 0) {
    } else if (d < 64) {
      buf_u8(b, (uint8_t)(CFA_ADVANCE | d));
    } else if (d < 256) {
      buf_u8(b, CFA_ADVANCE1);
      buf_u8(b, (uint8_t)d);
    } else if (d < 65536) {
      buf_u8(b, CFA_ADVANCE2);
      buf_u16(b, (uint16_t)d);
    } else {
      buf_u8(b, CFA_ADVANCE4);
      buf_u32(b, (uint32_t)d);
    }
    if (c->op == CFA_DEF_CFA_EXPRESSION) {
      ByteBuf e = {0};
      buf_u8(&e, (uint8_t)(0x70 + c->reg));   // DW_OP_breg
      sleb(&e, c->slot);
      buf_u8(&e, 0x06);                       // DW_OP_deref
      buf_u8(&e, 0x23);                       // DW_OP_plus_uconst
      uleb(&e, c->off);
      buf_u8(b, CFA_DEF_CFA_EXPRESSION);
      uleb(b, e.len);
      buf_write(b, e.data, e.len);
      free(e.data);
    } else if (c->op == CFA_DEF_CFA) {
      if (c->reg == cfa_reg) {
        buf_u8(b, CFA_DEF_CFA_OFFSET);
        uleb(b, c->off);
      } else if (c->off == cfa_off) {
        buf_u8(b, CFA_DEF_CFA_REGISTER);
        uleb(b, c->reg);
      } else {
        buf_u8(b, CFA_DEF_CFA);
        uleb(b, c->reg);
        uleb(b, c->off);
      }
      cfa_reg = c->reg;
      cfa_off = c->off;
    } else {
      if (c->off % 8 || c->off > 0)
        error("internal error: register saved at CFA%+ld", (long)c->off);
      if (c->reg < 64) {
        buf_u8(b, (uint8_t)(CFA_OFFSET | c->reg));
      } else {
        buf_u8(b, CFA_OFFSET_EXTENDED);
        uleb(b, c->reg);
      }
      uleb(b, -c->off / 8);
    }
  }
}

// The .gcc_except_table section for functions of text section `text`.
static LsdaSec *lsda_section(ObjSection *text) {
  char *name = ".gcc_except_table";
  if (text->comdat_sig)
    name = format(".gcc_except_table.%s", text->comdat_sig);
  ObjSection *s = obj_section(obj, name, SEC_PROGBITS, SECF_ALLOC, 4);
  s->comdat_sig = text->comdat_sig;
  for (int i = s->comdat_sig && nlsdas ? nlsdas - 1 : 0; i < nlsdas; i++)   // a group has one function
    if (lsdas[i].sec == s)
      return &lsdas[i];
  lsdas = realloc(lsdas, sizeof(LsdaSec) * (nlsdas + 1));
  lsdas[nlsdas] = (LsdaSec){.sec = s};
  return &lsdas[nlsdas++];
}

// An action: go on with action `next` (or stop, -1) if the exception does not
// match filter.
typedef struct {
  int filter, next;
  size_t off;
} Action;

static Action *actions;
static int nactions, cap_actions;

static int action(ByteBuf *b, int filter, int next) {
  for (int i = 0; i < nactions; i++)
    if (actions[i].filter == filter && actions[i].next == next)
      return i;
  if (nactions == cap_actions) {
    cap_actions = cap_actions ? 2 * cap_actions : 16;
    actions = realloc(actions, sizeof(Action) * cap_actions);
  }
  actions[nactions] = (Action){filter, next, b->len};
  sleb(b, filter);
  sleb(b, next < 0 ? 0 : (int64_t)actions[next].off - (int64_t)b->len);
  return nactions++;
}

// Writes the LSDA of f and returns its offset in l->sec.
static uint64_t put_lsda(LsdaSec *l, EhFunc *f) {
  ByteBuf sites = {0}, acts = {0};
  nactions = 0;
  for (int i = 0; i < f->ncalls; i++) {
    EhCall *c = &f->calls[i];
    int first = -1;
    if (c->pad) {
      if (c->pad->cleanup && c->pad->ntypes && !eh_catches_all(c->pad))
        first = action(&acts, 0, -1);
      for (int k = c->pad->ntypes - 1; k >= 0; k--) {
        first = action(&acts, c->pad->types[k], first);
        use_type(l, c->pad->types[k]);
      }
    }
    uleb(&sites, c->begin - f->begin);
    uleb(&sites, c->end - c->begin);
    uleb(&sites, c->pad ? c->pad->pos - f->begin : 0);
    uleb(&sites, first < 0 ? 0 : actions[first].off + 1);
  }

  ByteBuf *b = &l->sec->data;
  buf_align(b, 4);
  uint64_t at = b->len;
  buf_u8(b, PE_OMIT);             // landing pads are relative to the function
  if (acts.len) {
    buf_u8(b, PE_INDIRECT_PCREL_S4);
    if (l->nfix == l->cap) {
      l->cap = l->cap ? 2 * l->cap : 16;
      l->fix = realloc(l->fix, sizeof(size_t) * l->cap);
    }
    l->fix[l->nfix++] = b->len;
    buf_u32(b, 0);
  } else {
    buf_u8(b, PE_OMIT);
  }
  buf_u8(b, PE_ULEB);
  uleb(b, sites.len);
  buf_write(b, sites.data, sites.len);
  if (acts.len)
    buf_write(b, acts.data, acts.len);
  free(sites.data);
  free(acts.data);
  return at;
}

ObjSymbol *eh_win_table(ObjFile *o, ObjSection *text, EhFunc *f, uint64_t *off) {
  if (!f->on || !f->has_pads)
    return NULL;
  begin_object(o);
  LsdaSec *l = lsda_section(text);
  *off = put_lsda(l, f);
  return sec_sym(l->sec, &lsda_sym);
}

void eh_emit(ObjFile *o, ObjSection *text, EhFunc *f, uint64_t end) {
  if (!f->on || target.os == OS_WINDOWS)
    return;
  begin_object(o);
  uint64_t lsda = 0;
  LsdaSec *l = NULL;
  if (f->has_pads) {
    l = lsda_section(text);
    lsda = put_lsda(l, f);
  }
  bool pers = l != NULL;
  if (cie_off[pers] < 0)
    put_cie(pers);
  ByteBuf *b = &eh_sec->data;
  size_t at = b->len;
  buf_u32(b, 0);
  buf_u32(b, (uint32_t)(b->len - cie_off[pers]));
  put_pcrel(eh_sec, sec_sym(text, &text_sym), (int64_t)f->begin);
  buf_u32(b, (uint32_t)(end - f->begin));
  if (pers) {
    uleb(b, 4);
    put_pcrel(eh_sec, sec_sym(l->sec, &lsda_sym), (int64_t)lsda);
  } else {
    uleb(b, 0);
  }
  put_cfi(b, f);
  end_entry(at);
}

void eh_finish(void) {
  ObjSymbol **refs = xcalloc(neh_types + 1, sizeof(ObjSymbol *));
  for (int i = 0; i < nlsdas; i++) {
    LsdaSec *l = &lsdas[i];
    ByteBuf *b = &l->sec->data;
    buf_align(b, 4);
    size_t end = b->len + 4 * (size_t)l->max_type;
    for (int id = l->max_type; id > 0; id--) {
      Obj *t = eh_types[id - 1];
      if (!t || !l->used[id]) {
        buf_u32(b, 0);
        continue;
      }
      if (!refs[id])
        refs[id] = indirect(obj_symbol_name(t), t->is_static);
      put_pcrel(l->sec, refs[id], 0);
    }
    for (int k = 0; k < l->nfix; k++) {
      uint32_t v = (uint32_t)(end - (l->fix[k] + 4));   // as a ULEB128 of 4 bytes
      if (v >> 28)
        error("%s is too large", l->sec->name);
      buf_patch_u32(b, l->fix[k], (v & 0x7f) | (v & 0x3f80) << 1 | (v & 0x1fc000) << 2 | (v & 0xfe00000) << 3 |
                                    0x808080);
    }
    free(l->fix);
    free(l->used);
  }
  free(refs);
  nlsdas = 0;
  neh_types = 0;
  obj = NULL;
}
