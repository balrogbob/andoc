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

char *obj_symbol_name(Obj *var) {
  return var->asm_name ? var->asm_name : var->name;
}

int data_reloc_type(void) {
  return target.arch == ARCH_X86_64 ? R_X86_64_64 : R_AARCH64_ABS64;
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

static bool has_nonzero(char *p, int n) {
  for (int i = 0; i < n; i++)
    if (p[i])
      return true;
  return false;
}

// Choose the output section for a global variable.
static ObjSection *data_section(ObjFile *out, Obj *var) {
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
  if (var->is_tls) {
    if (var->init_data && (var->rel || has_nonzero(var->init_data, var->ty->size)))
      return obj_section(out, ".tdata", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE | SECF_TLS, align);
    return obj_section(out, ".tbss", SEC_NOBITS, SECF_ALLOC | SECF_WRITE | SECF_TLS, align);
  }
  if (!var->init_data || (!var->rel && !has_nonzero(var->init_data, var->ty->size)))
    return obj_section(out, ".bss", SEC_NOBITS, SECF_ALLOC | SECF_WRITE, align);
  if (var->ty->is_const && !var->rel)
    return obj_section(out, ".rodata", SEC_PROGBITS, SECF_ALLOC, align);
  // Initialised data with pointers stays writable: dynamic relocations
  // are applied there (no text relocations on Android).
  return obj_section(out, ".data", SEC_PROGBITS, SECF_ALLOC | SECF_WRITE, align);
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
    if (var->is_weak)
      sym->bind = SB_WEAK;
    if (var->is_tls)
      sym->type = ST_TLS;
  }

  // Aliases: copy the target's location.
  for (Obj *var = prog; var; var = var->next) {
    if (!var->alias_target)
      continue;
    Obj *t = find_global(var->alias_target);
    char *tname = t ? obj_symbol_name(t) : var->alias_target;
    ObjSymbol *ts = obj_symbol(out, tname);
    ObjSymbol *sym = obj_symbol(out, obj_symbol_name(var));
    if (!ts->sec)
      error("alias '%s' refers to undefined symbol '%s'", var->name, var->alias_target);
    obj_define(sym, ts->sec, ts->value, ts->size, ts->type);
    set_binding(sym, var);
  }
}
