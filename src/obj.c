// obj.c - the in-memory object file shared by codegen, ELF I/O and the linker.
#include "andoc.h"

StringArray dll_exports;   // see andoc.h

ObjFile *obj_new(int machine, char *name) {
  ObjFile *o = xcalloc(1, sizeof(ObjFile));
  o->machine = machine;
  o->name = name;
  return o;
}

ObjSection *obj_section(ObjFile *o, char *name, SecKind kind, uint64_t flags, uint64_t align) {
  ObjSection *s = hashmap_get(&o->sectab, name);
  if (s) {
    s->align = MAX(s->align, align);
    return s;
  }
  return obj_section_new(o, name, kind, flags, align);
}

ObjSection *obj_section_new(ObjFile *o, char *name, SecKind kind, uint64_t flags, uint64_t align) {
  ObjSection *s = xcalloc(1, sizeof(ObjSection));
  s->name = name;
  s->kind = kind;
  s->flags = flags;
  s->align = align ? align : 1;
  if (o->nsecs == o->cap_secs) {
    o->cap_secs = o->cap_secs ? o->cap_secs * 2 : 16;
    o->secs = realloc(o->secs, sizeof(ObjSection *) * o->cap_secs);
  }
  o->secs[o->nsecs++] = s;
  if (!hashmap_get(&o->sectab, name))
    hashmap_put(&o->sectab, name, s);
  return s;
}

static void push_sym(ObjFile *o, ObjSymbol *s) {
  if (o->nsyms == o->cap_syms) {
    o->cap_syms = o->cap_syms ? o->cap_syms * 2 : 64;
    o->syms = realloc(o->syms, sizeof(ObjSymbol *) * o->cap_syms);
  }
  o->syms[o->nsyms++] = s;
}

ObjSymbol *obj_symbol(ObjFile *o, char *name) {
  ObjSymbol *s = hashmap_get(&o->symtab, name);
  if (s)
    return s;
  s = xcalloc(1, sizeof(ObjSymbol));
  s->name = name;
  s->bind = SB_GLOBAL;
  s->type = ST_NOTYPE;
  hashmap_put(&o->symtab, name, s);
  push_sym(o, s);
  return s;
}

ObjSymbol *obj_local_symbol(ObjFile *o, char *name, ObjSection *sec, uint64_t value) {
  ObjSymbol *s = xcalloc(1, sizeof(ObjSymbol));
  s->name = name;
  s->sec = sec;
  s->value = value;
  s->bind = SB_LOCAL;
  s->type = ST_NOTYPE;
  push_sym(o, s);
  return s;
}

uint64_t obj_sec_size(ObjSection *sec) {
  return sec->kind == SEC_NOBITS ? sec->size : sec->data.len;
}

void obj_define(ObjSymbol *sym, ObjSection *sec, uint64_t value, uint64_t size, SymType type) {
  sym->sec = sec;
  sym->value = value;
  sym->size = size;
  sym->type = type;
  sym->is_common = false;
}

void obj_reloc(ObjSection *sec, uint64_t offset, int type, ObjSymbol *sym, int64_t addend) {
  if (sec->nrelocs == sec->cap_relocs) {
    sec->cap_relocs = sec->cap_relocs ? sec->cap_relocs * 2 : 64;
    sec->relocs = realloc(sec->relocs, sizeof(ObjReloc) * sec->cap_relocs);
  }
  sec->relocs[sec->nrelocs++] = (ObjReloc){offset, type, sym, addend};
}

int data_reloc_type(void) {
  return target.arch == ARCH_X86_64 ? R_X86_64_64 : R_AARCH64_ABS64;
}

void obj_sec_reserve_bss(ObjSection *sec, uint64_t size, uint64_t align) {
  assert(sec->kind == SEC_NOBITS);
  if (sec->align < align)
    sec->align = align;
  sec->size = align_to(sec->size, align) + size;
}

// The name of a variable or function in the object file.
char *obj_symbol_name(Obj *var) {
  return var->asm_name ? var->asm_name : var->name;
}
