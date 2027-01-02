// codegen_common.c - backend dispatch and global-data emission shared by
// codegen_x86_64.c and codegen_arm64.c.
#include "andoc.h"

void codegen(Obj *prog, ObjFile *out) {
  char *env = getenv("ANDOC_OPT_LEVEL");
  if (env && *env)
    opt_level = MIN(atoi(env), 3);
  if (target.arch == ARCH_X86_64)
    codegen_x86_64(prog, out);
  else
    codegen_arm64(prog, out);
}

static void set_binding(ObjSymbol *sym, Obj *var) {
  if (var->is_static)
    sym->bind = SB_LOCAL;
  else if (var->is_weak)
    sym->bind = SB_WEAK;
  else
    sym->bind = SB_GLOBAL;
  if (!var->is_static) {
    if (var->is_hidden)
      sym->vis = SV_HIDDEN;
    else if (var->is_protected)
      sym->vis = SV_PROTECTED;
  }
}

// C++'s inline functions, templates, vtables and so on, which every file that
// uses them defines: each gets a section of its own in a COMDAT group, and the
// linker keeps one of them. The ELF writer has at most 65279 section headers,
// and a function takes up to five.
static bool in_group(ObjFile *out, Obj *o) {
  return opt_cxx_version && o->is_weak && !o->is_weak_attr && !o->is_static && !o->section &&
         !o->alias_target && out->nsecs < 24000;
}

static ObjSection *group_section(ObjFile *out, Obj *o, char *name, SecKind kind, uint64_t flags, int align) {
  char *sym = obj_symbol_name(o);
  ObjSection *s = obj_section(out, format("%s.%s", name, sym), kind, flags, align);
  s->comdat_sig = sym;
  return s;
}

// The section for the code of fn.
ObjSection *text_section(ObjFile *out, Obj *fn) {
  if (in_group(out, fn))
    return group_section(out, fn, ".text", SEC_PROGBITS, SECF_ALLOC | SECF_EXEC, 16);
  return obj_section(out, fn->section ? fn->section : ".text", SEC_PROGBITS, SECF_ALLOC | SECF_EXEC, 16);
}

static bool has_nonzero(char *p, int n) {
  for (int i = 0; i < n; i++)
    if (p[i])
      return true;
  return false;
}

// Choose the output section for a global variable.
static ObjSection *data_section(ObjFile *out, Obj *var) {
#define SECTION(name, kind, flags) (in_group(out, var) ? group_section(out, var, name, kind, flags, align) \
                                                       : obj_section(out, name, kind, flags, align))
  int align = var->align ? var->align : 1;
  if (var->section) {
    bool bss = !var->init_data;
    uint64_t flags = SECF_ALLOC | SECF_WRITE;
    if (startswith(var->section, ".text"))
      flags = SECF_ALLOC | SECF_EXEC;
    else if (startswith(var->section, ".rodata"))
      flags = SECF_ALLOC;
    ObjSection *s = obj_section(out, var->section,
                                (bss && startswith(var->section, ".bss")) ? SEC_NOBITS : SEC_PROGBITS,
                                flags, align);
    return s;
  }
  // The linker may keep one of equal strings (link_str.c).
  int size = var->ty->size;
  if (var->is_string && align == 1 && size > 0 && strnlen(var->init_data, size) == (size_t)size - 1) {
    ObjSection *s = obj_section(out, ".rodata.str1.1", SEC_PROGBITS, SECF_ALLOC | SECF_MERGE | SECF_STRINGS, 1);
    s->entsize = 1;
    return s;
  }
  if (var->is_tls) {
    if (var->init_data && (var->rel || has_nonzero(var->init_data, var->ty->size)))
      return SECTION(".tdata", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE | SECF_TLS);
    return SECTION(".tbss", SEC_NOBITS, SECF_ALLOC | SECF_WRITE | SECF_TLS);
  }
  if (!var->init_data || (!var->rel && !has_nonzero(var->init_data, var->ty->size)))
    return SECTION(".bss", SEC_NOBITS, SECF_ALLOC | SECF_WRITE);
  Type *elem = var->ty;
  while (elem->kind == TY_ARRAY)
    elem = elem->base;           // an array is const when its elements are
  if (elem->is_const && !var->rel)
    return SECTION(".rodata", SEC_PROGBITS, SECF_ALLOC);
  // Initialised data with pointers stays writable: dynamic relocations
  // are applied there (no text relocations on Android).
  return SECTION(".data", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE);
#undef SECTION
}

static void emit_array_entry(ObjFile *out, char *secname, SecKind kind, Obj *fn, int prio) {
  char *name = secname;
  if (prio != 65535)
    name = format("%s.%05d", secname, prio);
  ObjSection *s = obj_section(out, name, kind, SECF_ALLOC | SECF_WRITE, 8);
  ObjSymbol *sym = obj_symbol(out, obj_symbol_name(fn));
  uint64_t off = s->data.len;
  buf_u64(&s->data, 0);
  obj_reloc(s, off, data_reloc_type(), sym, 0);
}

void emit_global_data(Obj *prog, ObjFile *out) {
  for (Obj *var = prog; var; var = var->next) {
    if (var->is_function) {
      if (!var->is_definition || !var->is_live)
        continue;
      if (var->constructor_prio)
        emit_array_entry(out, ".init_array", SEC_INIT_ARRAY, var, var->constructor_prio);
      if (var->destructor_prio)
        emit_array_entry(out, ".fini_array", SEC_FINI_ARRAY, var, var->destructor_prio);
      continue;
    }

    char *name = obj_symbol_name(var);

    // Aliases are resolved below, after every definition exists.
    if (var->alias_target)
      continue;

    // Declarations only: handled after all definitions (below), and only
    // for symbols the code actually references.
    if (!var->is_definition)
      continue;

    ObjSymbol *sym = obj_symbol(out, name);
    set_binding(sym, var);
    int align = var->align ? var->align : 1;
    int size = var->ty->size < 0 ? 0 : var->ty->size;

    if (var->is_common && !var->is_static && !var->is_tls && !var->init_data) {
      sym->is_common = true;
      sym->sec = NULL;
      sym->value = align;
      sym->size = size;
      sym->type = ST_OBJECT;
      continue;
    }

    ObjSection *sec = data_section(out, var);
    SymType type = var->is_tls ? ST_TLS : ST_OBJECT;
    if (sec->kind == SEC_NOBITS) {
      sec->size = align_to(sec->size, align);
      obj_define(sym, sec, sec->size, size, type);
      obj_sec_reserve_bss(sec, size, align);
      continue;
    }

    buf_align(&sec->data, align);
    uint64_t off = sec->data.len;
    obj_define(sym, sec, off, size, type);
    if (var->init_data)
      buf_write(&sec->data, var->init_data, size);
    else
      buf_zero(&sec->data, size);
    for (Relocation *rel = var->rel; rel; rel = rel->next) {
      Obj *t = find_global(*rel->label);
      if (t && t->is_definition && t->is_function && !t->is_live)
        error("internal error: '%s' refers to '%s', which was not emitted", var->name, t->name);
      char *tname = t ? obj_symbol_name(t) : *rel->label;
      obj_reloc(sec, off + rel->offset, data_reloc_type(), obj_symbol(out, tname), rel->addend);
      // The pointed-to bytes hold the addend in RELA; keep them zero.
      memset(sec->data.data + off + rel->offset, 0, 8);
    }
  }

  // External declarations: an undefined symbol exists only if something
  // referenced it; give it the declaration's weak/TLS attributes.
  for (Obj *var = prog; var; var = var->next) {
    if (var->is_definition || var->alias_target)
      continue;
    ObjSymbol *sym = hashmap_get(&out->symtab, obj_symbol_name(var));
    if (!sym || sym->sec || sym->is_common)
      continue;
    // A template's function that is not defined here has to be elsewhere.
    if (opt_cxx_version ? var->is_weak_attr : var->is_weak)
      sym->bind = SB_WEAK;
    if (var->is_tls)
      sym->type = ST_TLS;
  }

  // Aliases: copy the target's location.
  for (Obj *var = prog; var; var = var->next) {
    if (!var->alias_target || (var->is_function && var->is_static && !var->is_live))
      continue;                        // the target may be gone too
    Obj *t = find_global(var->alias_target);
    char *tname = t ? obj_symbol_name(t) : var->alias_target;
    ObjSymbol *ts = obj_symbol(out, tname);
    ObjSymbol *sym = obj_symbol(out, obj_symbol_name(var));
    if (!ts->sec)
      error("alias '%s' refers to undefined symbol '%s'", var->name, var->alias_target);
    obj_define(sym, ts->sec, ts->value, ts->size, var->is_ifunc ? ST_GNU_IFUNC : ts->type);
    set_binding(sym, var);
  }
}

// ---------------------------------------------------------------------------
// Windows x64 unwind information (target.ms_abi)
//
// UNWIND_INFO (in .xdata, 4-byte aligned): version 1 and flags (0, or with a
// handler; never chained), SizeOfProlog, CountOfCodes, FrameRegister |
// FrameOffset/16 << 4, then the unwind codes in reverse prologue order, padded to
// an even count. A function with C++ handlers has after that the RVA of
// __andoc_seh_handler (runtime/cxx/frames_win.h), the number WIN_EH_MAGIC and the
// RVA of its .gcc_except_table.
// RUNTIME_FUNCTION (in .pdata): begin, end and unwind-info RVAs, each an
// R_X86_64_32 relocation that the PE linker resolves image-relative.
// ---------------------------------------------------------------------------

enum {
  UWOP_PUSH_NONVOL = 0, UWOP_ALLOC_LARGE = 1, UWOP_ALLOC_SMALL = 2, UWOP_SET_FPREG = 3,
  UWOP_SAVE_NONVOL = 4, UWOP_SAVE_NONVOL_FAR = 5, UWOP_SAVE_XMM128 = 8, UWOP_SAVE_XMM128_FAR = 9,
};
#define WIN_EH_MAGIC 0x2b2b4341u   // "AC++"

void win_unwind_op(WinUnwind *u, int op, int end, int reg, uint32_t val) {
  if (u->nops == (int)(sizeof(u->ops) / sizeof(u->ops[0])))
    error("internal error: too many unwind operations");
  u->ops[u->nops++] = (WinUnwOp){op, end, reg, val};
}

// Section symbols used as relocation targets: one per section of the
// current object (a section's own symbol, so a weak or interposed function
// symbol never redirects its unwind entry).
static ObjFile *uw_obj;
static ObjSection **uw_secs;
static ObjSymbol **uw_syms;
static int uw_n, uw_cap;

static ObjSymbol *uw_sec_sym(ObjFile *o, ObjSection *sec) {
  if (o != uw_obj) {
    uw_obj = o;
    uw_n = 0;
  }
  for (int i = 0; i < uw_n; i++)
    if (uw_secs[i] == sec)
      return uw_syms[i];
  if (uw_n == uw_cap) {
    uw_cap = uw_cap ? uw_cap * 2 : 8;
    uw_secs = realloc(uw_secs, sizeof(*uw_secs) * uw_cap);
    uw_syms = realloc(uw_syms, sizeof(*uw_syms) * uw_cap);
  }
  ObjSymbol *s = obj_local_symbol(o, sec->name, sec, 0);
  s->type = ST_SECTION;
  uw_secs[uw_n] = sec;
  uw_syms[uw_n++] = s;
  return s;
}

static void uw_slot(uint16_t *codes, int *n, int off, int op, int info) {
  codes[(*n)++] = (uint16_t)((off & 0xFF) | (op << 8) | (info << 12));
}

void win_unwind_emit(ObjFile *o, ObjSection *text, uint64_t begin, uint64_t end, WinUnwind *u, EhFunc *eh) {
  if (u->nops == 0)
    return;   // leaf: rsp and the nonvolatile registers stay untouched
  uint16_t codes[3 * 40];
  int n = 0;
  int prolog = u->ops[u->nops - 1].end;
  if (prolog > 255)
    error("internal error: prologue of %d bytes is too long for unwind info", prolog);
  for (int i = u->nops - 1; i >= 0; i--) {
    WinUnwOp *op = &u->ops[i];
    if (i > 0 && op->end < u->ops[i - 1].end)
      error("internal error: unwind operations out of order");
    switch (op->op) {
    case WU_PUSH:
      uw_slot(codes, &n, op->end, UWOP_PUSH_NONVOL, op->reg);
      break;
    case WU_ALLOC:
      if (op->val == 0 || op->val % 8)
        error("internal error: unwind allocation of %u bytes", op->val);
      if (op->val <= 128) {
        uw_slot(codes, &n, op->end, UWOP_ALLOC_SMALL, (int)(op->val / 8 - 1));
      } else if (op->val <= 512 * 1024 - 8) {
        uw_slot(codes, &n, op->end, UWOP_ALLOC_LARGE, 0);
        codes[n++] = (uint16_t)(op->val / 8);
      } else {
        uw_slot(codes, &n, op->end, UWOP_ALLOC_LARGE, 1);
        codes[n++] = (uint16_t)(op->val & 0xFFFF);
        codes[n++] = (uint16_t)(op->val >> 16);
      }
      break;
    case WU_SET_FPREG:
      uw_slot(codes, &n, op->end, UWOP_SET_FPREG, 0);
      break;
    case WU_SAVE:
    case WU_SAVE_XMM: {
      bool x = op->op == WU_SAVE_XMM;
      uint32_t scale = x ? 16 : 8;
      if (op->val % scale)
        error("internal error: misaligned unwind save offset %u", op->val);
      if (op->val / scale <= 0xFFFF) {
        uw_slot(codes, &n, op->end, x ? UWOP_SAVE_XMM128 : UWOP_SAVE_NONVOL, op->reg);
        codes[n++] = (uint16_t)(op->val / scale);
      } else {
        uw_slot(codes, &n, op->end, x ? UWOP_SAVE_XMM128_FAR : UWOP_SAVE_NONVOL_FAR, op->reg);
        codes[n++] = (uint16_t)(op->val & 0xFFFF);
        codes[n++] = (uint16_t)(op->val >> 16);
      }
      break;
    }
    }
  }
  if (u->frame_reg && (u->frame_off % 16 || u->frame_off < 0 || u->frame_off > 240))
    error("internal error: frame register offset %d", u->frame_off);

  ObjSection *xdata = obj_section(o, ".xdata", SEC_PROGBITS, SECF_ALLOC, 4);
  ObjSection *pdata = obj_section(o, ".pdata", SEC_PROGBITS, SECF_ALLOC, 4);
  ByteBuf *x = &xdata->data;
  buf_align(x, 4);
  size_t info = x->len;
  uint64_t lsda_off = 0;
  ObjSymbol *lsda = eh ? eh_win_table(o, text, eh, &lsda_off) : NULL;
  buf_u8(x, lsda ? 1 | 3 << 3 : 1);   // version 1; for exceptions and unwinding
  buf_u8(x, (uint8_t)prolog);
  buf_u8(x, (uint8_t)n);
  buf_u8(x, (uint8_t)(u->frame_reg ? (u->frame_reg | (u->frame_off / 16) << 4) : 0));
  for (int i = 0; i < n; i++)
    buf_u16(x, codes[i]);
  if (n % 2)
    buf_u16(x, 0);
  if (lsda) {
    obj_reloc(xdata, x->len, R_X86_64_32, obj_symbol(o, "__andoc_seh_handler"), 0);
    buf_u32(x, 0);
    buf_u32(x, WIN_EH_MAGIC);
    obj_reloc(xdata, x->len, R_X86_64_32, lsda, (int64_t)lsda_off);
    buf_u32(x, 0);
  }

  ByteBuf *p = &pdata->data;
  size_t at = p->len;
  buf_u32(p, 0);
  buf_u32(p, 0);
  buf_u32(p, 0);
  ObjSymbol *ts = uw_sec_sym(o, text);
  obj_reloc(pdata, at, R_X86_64_32, ts, (int64_t)begin);
  obj_reloc(pdata, at + 4, R_X86_64_32, ts, (int64_t)end);
  obj_reloc(pdata, at + 8, R_X86_64_32, uw_sec_sym(o, xdata), (int64_t)info);
}
