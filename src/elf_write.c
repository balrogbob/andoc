// elf_write.c - writes an ObjFile as an ELF64 little-endian relocatable
// object (ET_REL) for x86_64 or aarch64.
//
// The ELF constants are defined here by hand (values from the System V gABI
// and the x86_64 / AArch64 psABIs); <elf.h> is deliberately not used.
#include "andoc.h"
#include <fcntl.h>

enum {
  W_ET_REL = 1,
  W_SHT_PROGBITS = 1,
  W_SHT_SYMTAB = 2,
  W_SHT_STRTAB = 3,
  W_SHT_RELA = 4,
  W_SHT_NOTE = 7,
  W_SHT_NOBITS = 8,
  W_SHT_INIT_ARRAY = 14,
  W_SHT_FINI_ARRAY = 15,
  W_SHT_GROUP = 17,
  W_SHF_INFO_LINK = 0x40,
  W_SHF_GROUP = 0x200,
  W_GRP_COMDAT = 1,
  W_SHN_ABS = 0xfff1,
  W_SHN_COMMON = 0xfff2,
  W_STB_LOCAL = 0,
  W_STB_GLOBAL = 1,
  W_STB_WEAK = 2,
  W_STB_GNU_UNIQUE = 10,
  W_STT_NOTYPE = 0,
  W_STT_OBJECT = 1,
  W_STT_FUNC = 2,
  W_STT_SECTION = 3,
  W_STT_FILE = 4,
  W_STT_TLS = 6,
  W_STT_GNU_IFUNC = 10,
  W_ELFOSABI_NONE = 0,
  W_ELFOSABI_GNU = 3,  // set when IFUNC or UNIQUE symbols are present, as gas does
  W_EHDR_SIZE = 64,
  W_SHDR_SIZE = 64,
  W_SYM_SIZE = 24,
  W_RELA_SIZE = 24,
};

// Writes v as an n-byte little-endian integer at p.
static void put_le(uint8_t *p, uint64_t v, int n) {
  for (int i = 0; i < n; i++)
    p[i] = (uint8_t)(v >> (8 * i));
}

static uint32_t shdr_type(SecKind k) {
  switch (k) {
  case SEC_PROGBITS: return W_SHT_PROGBITS;
  case SEC_NOBITS: return W_SHT_NOBITS;
  case SEC_INIT_ARRAY: return W_SHT_INIT_ARRAY;
  case SEC_FINI_ARRAY: return W_SHT_FINI_ARRAY;
  case SEC_NOTE: return W_SHT_NOTE;
  }
  unreachable();
}

static uint8_t sym_bind(SymBind b) {
  switch (b) {
  case SB_LOCAL: return W_STB_LOCAL;
  case SB_GLOBAL: return W_STB_GLOBAL;
  case SB_WEAK: return W_STB_WEAK;
  case SB_GNU_UNIQUE: return W_STB_GNU_UNIQUE;
  }
  unreachable();
}

static uint8_t sym_type(SymType t) {
  switch (t) {
  case ST_NOTYPE: return W_STT_NOTYPE;
  case ST_OBJECT: return W_STT_OBJECT;
  case ST_FUNC: return W_STT_FUNC;
  case ST_SECTION: return W_STT_SECTION;
  case ST_FILE: return W_STT_FILE;
  case ST_TLS: return W_STT_TLS;
  case ST_GNU_IFUNC: return W_STT_GNU_IFUNC;
  }
  unreachable();
}

// Appends a string to a string table, reusing an earlier copy of the same
// name. `map` maps name -> offset+1 (so that offset 0 is never a NULL value).
static uint32_t add_str(ByteBuf *tab, HashMap *map, char *s) {
  if (!s || !*s)
    return 0;
  void *v = hashmap_get(map, s);
  if (v)
    return (uint32_t)(uintptr_t)v - 1;
  uint32_t off = tab->len;
  buf_write(tab, s, strlen(s) + 1);
  hashmap_put(map, s, (void *)(uintptr_t)(off + 1));
  return off;
}

static void put_sym(ByteBuf *b, uint32_t name, uint8_t info, uint8_t other,
                    uint16_t shndx, uint64_t value, uint64_t size) {
  buf_u32(b, name);
  buf_u8(b, info);
  buf_u8(b, other);
  buf_u16(b, shndx);
  buf_u64(b, value);
  buf_u64(b, size);
}

static void put_shdr(ByteBuf *b, uint32_t name, uint32_t type, uint64_t flags,
                     uint64_t offset, uint64_t size, uint32_t link, uint32_t info,
                     uint64_t align, uint64_t entsize) {
  buf_u32(b, name);
  buf_u32(b, type);
  buf_u64(b, flags);
  buf_u64(b, 0);  // sh_addr: relocatable objects have no addresses
  buf_u64(b, offset);
  buf_u64(b, size);
  buf_u32(b, link);
  buf_u32(b, info);
  buf_u64(b, align);
  buf_u64(b, entsize);
}

// Maps each section to its position in secs[]. A linear search per symbol
// made large objects quadratic, so this is an open-addressing table keyed by
// the section pointer.
typedef struct {
  ObjSection **keys;
  int *pos;
  size_t mask;
} SecPos;

static size_t secpos_slot(SecPos *m, ObjSection *s) {
  size_t k = ((uintptr_t)s >> 4) * 0x9E3779B1u & m->mask;
  while (m->keys[k] && m->keys[k] != s)
    k = (k + 1) & m->mask;
  return k;
}

static void secpos_init(SecPos *m, ObjSection **secs, int n) {
  size_t cap = 16;
  while (cap < 2 * (size_t)n + 2)
    cap *= 2;
  m->keys = xcalloc(cap, sizeof(ObjSection *));
  m->pos = xcalloc(cap, sizeof(int));
  m->mask = cap - 1;
  for (int i = 0; i < n; i++) {
    size_t k = secpos_slot(m, secs[i]);
    m->keys[k] = secs[i];
    m->pos[k] = i;
  }
}

// Position of s in secs[], or -1 if s is not one of them (or is NULL).
static int secpos_get(SecPos *m, ObjSection *s) {
  if (!s)
    return -1;
  size_t k = secpos_slot(m, s);
  return m->keys[k] ? m->pos[k] : -1;
}

// Writes the finished file to path ("-" = stdout) through a temporary file
// that is renamed into place, so an interrupted run never leaves a
// truncated object behind.
static void write_output(ByteBuf *out, char *path) {
  if (!strcmp(path, "-")) {
    if (fwrite(out->data, 1, out->len, stdout) != out->len)
      error("cannot write to stdout");
    fflush(stdout);
    return;
  }
  char *tmp = format("%s.tmp%d", path, (int)getpid());
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0666);
  if (fd < 0)
    error("cannot open '%s': %s", tmp, strerror(errno));
  size_t done = 0;
  while (done < out->len) {
    ssize_t n = write(fd, out->data + done, out->len - done);
    if (n <= 0) {
      close(fd);
      unlink(tmp);
      error("cannot write '%s'", tmp);
    }
    done += n;
  }
  if (close(fd) != 0) {
    unlink(tmp);
    error("cannot write '%s'", tmp);
  }
  if (replace_file(tmp, path) != 0) {
    unlink(tmp);
    error("cannot rename '%s' to '%s': %s", tmp, path, strerror(errno));
  }
}

void elf_write_object(ObjFile *o, char *path) {
  if (o->machine != EM_X86_64 && o->machine != EM_AARCH64)
    error("internal error: cannot write ELF for machine %d", o->machine);

  // Windows: __declspec(dllexport) names, NUL-terminated, in a non-alloc
  // section the PE linker reads when it builds a DLL.
  if (dll_exports.len > 0 && target.os == OS_WINDOWS) {
    ObjSection *ex = obj_section(o, ".andoc.exports", SEC_PROGBITS, 0, 1);
    for (int i = 0; i < dll_exports.len; i++)
      buf_write(&ex->data, dll_exports.data[i], strlen(dll_exports.data[i]) + 1);
  }

  // 1. Sections to write. A stale .note.GNU-stack from the caller is dropped;
  //    we always emit our own, empty one.
  ObjSection **secs = xcalloc(o->nsecs + 1, sizeof(ObjSection *));
  int nsecs = 0;
  for (int i = 0; i < o->nsecs; i++)
    if (strcmp(o->secs[i]->name, ".note.GNU-stack"))
      secs[nsecs++] = o->secs[i];

  SecPos spos;
  secpos_init(&spos, secs, nsecs);

  // COMDAT groups: sections whose comdat_sig is set are grouped by signature,
  // one SHT_GROUP section per distinct signature (numbered in order of first
  // use). secgroup[i] is the group of secs[i], or -1.
  char **sigs = NULL;
  int nsigs = 0, cap_sigs = 0;
  HashMap sigmap = {0};  // signature -> group number + 1
  int *secgroup = xcalloc(nsecs + 1, sizeof(int));
  for (int i = 0; i < nsecs; i++) {
    char *sig = secs[i]->comdat_sig;
    secgroup[i] = -1;
    if (!sig)
      continue;
    uintptr_t g = (uintptr_t)hashmap_get(&sigmap, sig);
    if (!g) {
      if (nsigs == cap_sigs) {
        cap_sigs = cap_sigs ? cap_sigs * 2 : 4;
        sigs = realloc(sigs, sizeof(char *) * cap_sigs);
      }
      sigs[nsigs++] = sig;
      g = (uintptr_t)nsigs;
      hashmap_put(&sigmap, sig, (void *)g);
    }
    secgroup[i] = (int)g - 1;
  }

  // 2. Section header indices: null, groups, object sections, relocation
  //    sections, .symtab, .strtab, .shstrtab, .note.GNU-stack.
  int first_sec = 1 + nsigs;
  for (int i = 0; i < nsecs; i++)
    secs[i]->index = first_sec + i;
  int next_sh = first_sec + nsecs;
  for (int i = 0; i < nsecs; i++)
    if (secs[i]->nrelocs)
      next_sh++;  // one .rela section per section with relocations
  int symtab_index = next_sh++;
  int strtab_index = next_sh++;
  int shstrtab_index = next_sh++;
  next_sh++;  // .note.GNU-stack
  int shnum = next_sh;
  if (shnum >= 0xff00)
    error("%s: too many sections for ELF output", o->name);

  // 3. Symbols. Every symbol of the object, plus any that only relocations
  //    refer to. Index markers: -2 = referenced but not in o->syms (not yet
  //    seen), -1 = known symbol, not yet numbered.
  int nreloc = 0;
  for (int i = 0; i < nsecs; i++)
    nreloc += secs[i]->nrelocs;
  for (int i = 0; i < nsecs; i++)
    for (int r = 0; r < secs[i]->nrelocs; r++)
      if (secs[i]->relocs[r].sym)
        secs[i]->relocs[r].sym->index = -2;
  ObjSymbol **all = xcalloc(o->nsyms + nreloc + 1, sizeof(ObjSymbol *));
  int nall = 0;
  for (int i = 0; i < o->nsyms; i++) {
    o->syms[i]->index = -1;
    all[nall++] = o->syms[i];
  }
  for (int i = 0; i < nsecs; i++)
    for (int r = 0; r < secs[i]->nrelocs; r++) {
      ObjSymbol *s = secs[i]->relocs[r].sym;
      if (s && s->index == -2) {
        s->index = -1;
        all[nall++] = s;
      }
    }

  // Local symbols. STT_FILE and STT_SECTION symbols in o->syms are not
  // emitted from the list: the writer makes its own FILE symbol and one
  // section symbol per section, and maps the others onto those.
  ObjSymbol **emit = xcalloc(nall + 1, sizeof(ObjSymbol *));
  int nemit = 0;
  int next = 2 + nsecs;  // symbols 0 (null), 1 (FILE), 2.. (sections)
  for (int i = 0; i < nall; i++) {
    ObjSymbol *s = all[i];
    if (s->type == ST_SECTION) {
      int k = secpos_get(&spos, s->sec);
      if (k < 0)
        error("internal error: section symbol '%s' names a section not in %s", s->name ? s->name : "", o->name);
      s->index = 2 + k;
      continue;
    }
    if (s->type == ST_FILE || s->bind != SB_LOCAL)
      continue;
    s->index = next++;
    emit[nemit++] = s;
  }
  int first_global = next;

  // Non-local symbols: one per name. The symbol registered in o->symtab wins;
  // other ObjSymbols with the same name become aliases of it.
  HashMap chosen = {0};
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < nall; i++) {
      ObjSymbol *s = all[i];
      if (s->bind == SB_LOCAL || s->type == ST_FILE || s->type == ST_SECTION)
        continue;
      if (pass == 0 && hashmap_get(&o->symtab, s->name) != s)
        continue;
      if (s->index != -1 || hashmap_get(&chosen, s->name))
        continue;
      hashmap_put(&chosen, s->name, s);
      s->index = next++;
      emit[nemit++] = s;
    }
  for (int i = 0; i < nall; i++) {
    ObjSymbol *s = all[i];
    if (s->bind == SB_LOCAL || s->type == ST_FILE || s->type == ST_SECTION)
      continue;
    if (s->index == -1) {
      ObjSymbol *c = hashmap_get(&chosen, s->name);
      if (!c)
        error("internal error: symbol '%s' not numbered", s->name);
      s->index = c->index;
    }
  }

  // Sanity: every symbol a section or relocation refers to must be in this
  // object. Relocations against a FILE symbol are rejected here.
  for (int i = 0; i < nemit; i++) {
    ObjSymbol *s = emit[i];
    if (s->sec && !s->is_abs && !s->is_common && secpos_get(&spos, s->sec) < 0)
      error("internal error: symbol '%s' is in a section that is not part of %s",
            s->name, o->name);
  }
  for (int i = 0; i < nsecs; i++)
    for (int r = 0; r < secs[i]->nrelocs; r++) {
      ObjSymbol *s = secs[i]->relocs[r].sym;
      if (s && s->index < 0)
        error("internal error: relocation in %s refers to a file symbol or a symbol outside the object",
              o->name);
    }

  // GNU-only symbol kinds need ELFOSABI_GNU for tools (readelf, objdump) to
  // name them; plain objects keep ELFOSABI_NONE.
  bool gnu_abi = false;
  for (int i = 0; i < nemit; i++)
    if (emit[i]->type == ST_GNU_IFUNC || emit[i]->bind == SB_GNU_UNIQUE)
      gnu_abi = true;

  // 4. String table for symbol names. The file symbol comes first.
  HashMap strmap = {0};
  ByteBuf strtab = {0};
  buf_u8(&strtab, 0);
  uint32_t file_name = add_str(&strtab, &strmap, o->name ? o->name : "");
  uint32_t *name_off = xcalloc(nemit + 1, sizeof(uint32_t));
  for (int i = 0; i < nemit; i++)
    name_off[i] = add_str(&strtab, &strmap, emit[i]->name ? emit[i]->name : "");

  // 5. Symbol table contents.
  ByteBuf symtab = {0};
  buf_zero(&symtab, W_SYM_SIZE);  // null symbol
  put_sym(&symtab, file_name, (W_STB_LOCAL << 4) | W_STT_FILE, 0, W_SHN_ABS, 0, 0);
  for (int i = 0; i < nsecs; i++)
    put_sym(&symtab, 0, (W_STB_LOCAL << 4) | W_STT_SECTION, 0, secs[i]->index, 0, 0);
  for (int i = 0; i < nemit; i++) {
    ObjSymbol *s = emit[i];
    uint16_t shndx;
    uint64_t value = s->value, size = s->size;
    if (s->is_abs) {
      shndx = W_SHN_ABS;
    } else if (s->is_common) {
      shndx = W_SHN_COMMON;  // value holds the alignment
    } else if (s->sec) {
      shndx = secs[secpos_get(&spos, s->sec)]->index;
    } else {
      shndx = 0;  // undefined
      value = 0;
      size = 0;
    }
    // st_other: the visibility (authoritative in s->vis) plus any other bits
    // kept from the file (e.g. STO_AARCH64_VARIANT_PCS).
    uint8_t other = (uint8_t)((s->st_other & ~3u) | ((unsigned)s->vis & 3u));
    put_sym(&symtab, name_off[i], (sym_bind(s->bind) << 4) | sym_type(s->type), other, shndx,
            value, size);
  }
  if (symtab.len != (size_t)next * W_SYM_SIZE)
    error("internal error: symbol count mismatch in %s", o->name);

  // COMDAT group contents: flags word, then the member section indices. The
  // signature symbol is the one that names the group in .symtab.
  // The signature symbol is the chosen symbol of that name, else the first
  // emitted symbol with that name.
  HashMap byname = {0};
  for (int i = 0; i < nemit; i++)
    if (emit[i]->name && !hashmap_get(&byname, emit[i]->name))
      hashmap_put(&byname, emit[i]->name, emit[i]);
  ByteBuf *gdata = xcalloc(nsigs + 1, sizeof(ByteBuf));
  uint32_t *gsym = xcalloc(nsigs + 1, sizeof(uint32_t));
  for (int g = 0; g < nsigs; g++) {
    ObjSymbol *sig = hashmap_get(&chosen, sigs[g]);
    if (!sig)
      sig = hashmap_get(&byname, sigs[g]);
    if (!sig)
      error("%s: COMDAT group signature '%s' has no symbol", o->name, sigs[g]);
    gsym[g] = sig->index;
    buf_u32(&gdata[g], W_GRP_COMDAT);
  }
  for (int i = 0; i < nsecs; i++)
    if (secgroup[i] >= 0)
      buf_u32(&gdata[secgroup[i]], secs[i]->index);

  // 6. Section names.
  HashMap shmap = {0};
  ByteBuf shstrtab = {0};
  buf_u8(&shstrtab, 0);
  uint32_t group_name = add_str(&shstrtab, &shmap, ".group");
  uint32_t *sec_name = xcalloc(nsecs + 1, sizeof(uint32_t));
  uint32_t *rela_name = xcalloc(nsecs + 1, sizeof(uint32_t));
  for (int i = 0; i < nsecs; i++) {
    sec_name[i] = add_str(&shstrtab, &shmap, secs[i]->name);
    if (secs[i]->nrelocs)
      rela_name[i] = add_str(&shstrtab, &shmap, format(".rela%s", secs[i]->name));
  }
  uint32_t symtab_name = add_str(&shstrtab, &shmap, ".symtab");
  uint32_t strtab_name = add_str(&shstrtab, &shmap, ".strtab");
  uint32_t shstrtab_name = add_str(&shstrtab, &shmap, ".shstrtab");
  uint32_t note_name = add_str(&shstrtab, &shmap, ".note.GNU-stack");

  // 7. Lay out the file: header, group sections, object sections, relocation
  //    sections, .symtab, .strtab, .shstrtab, .note.GNU-stack, then the
  //    section header table. Section header order matches the indices above.
  ByteBuf out = {0};
  ByteBuf sh = {0};
  buf_zero(&out, W_EHDR_SIZE);
  buf_zero(&sh, W_SHDR_SIZE);  // null section header

  for (int g = 0; g < nsigs; g++) {
    buf_align(&out, 4);
    uint64_t off = out.len;
    buf_write(&out, gdata[g].data, gdata[g].len);
    put_shdr(&sh, group_name, W_SHT_GROUP, 0, off, gdata[g].len, symtab_index,
             gsym[g], 4, 4);
  }
  for (int i = 0; i < nsecs; i++) {
    ObjSection *s = secs[i];
    uint64_t align = s->align > 1 ? s->align : 1;
    buf_align(&out, align);
    uint64_t off = out.len;
    if (s->kind != SEC_NOBITS)
      buf_write(&out, s->data.data, s->data.len);
    // COMDAT members carry SHF_GROUP, as GNU ld and bfd expect.
    uint64_t flags = s->flags | (s->comdat_sig ? W_SHF_GROUP : 0);
    // A section read from a file keeps its original sh_type.
    uint32_t type = s->sh_type ? s->sh_type : shdr_type(s->kind);
    put_shdr(&sh, sec_name[i], type, flags, off, obj_sec_size(s), 0, 0, align, s->entsize);
  }
  for (int i = 0; i < nsecs; i++) {
    ObjSection *s = secs[i];
    if (!s->nrelocs)
      continue;
    buf_align(&out, 8);
    uint64_t off = out.len;
    for (int r = 0; r < s->nrelocs; r++) {
      ObjReloc *rel = &s->relocs[r];
      uint64_t si = rel->sym ? (uint64_t)rel->sym->index : 0;
      buf_u64(&out, rel->offset);
      buf_u64(&out, (si << 32) | (uint32_t)rel->type);
      buf_u64(&out, (uint64_t)rel->addend);
    }
    put_shdr(&sh, rela_name[i], W_SHT_RELA, W_SHF_INFO_LINK, off,
             (uint64_t)s->nrelocs * W_RELA_SIZE, symtab_index, s->index, 8,
             W_RELA_SIZE);
  }
  buf_align(&out, 8);
  uint64_t symtab_off = out.len;
  buf_write(&out, symtab.data, symtab.len);
  put_shdr(&sh, symtab_name, W_SHT_SYMTAB, 0, symtab_off, symtab.len,
           strtab_index, first_global, 8, W_SYM_SIZE);

  uint64_t strtab_off = out.len;
  buf_write(&out, strtab.data, strtab.len);
  put_shdr(&sh, strtab_name, W_SHT_STRTAB, 0, strtab_off, strtab.len, 0, 0, 1, 0);

  uint64_t shstrtab_off = out.len;
  buf_write(&out, shstrtab.data, shstrtab.len);
  put_shdr(&sh, shstrtab_name, W_SHT_STRTAB, 0, shstrtab_off, shstrtab.len, 0, 0,
           1, 0);

  put_shdr(&sh, note_name, W_SHT_PROGBITS, 0, out.len, 0, 0, 0, 1, 0);

  if ((int)(sh.len / W_SHDR_SIZE) != shnum)
    error("internal error: section count mismatch in %s", o->name);

  buf_align(&out, 8);
  uint64_t shoff = out.len;
  buf_write(&out, sh.data, sh.len);

  // ELF header (written last, in place at offset 0).
  uint8_t *h = out.data;
  memcpy(h, "\177ELF", 4);
  h[4] = 2;  // ELFCLASS64
  h[5] = 1;  // ELFDATA2LSB
  h[6] = 1;  // EV_CURRENT
  h[7] = gnu_abi ? W_ELFOSABI_GNU : W_ELFOSABI_NONE;
  put_le(h + 16, W_ET_REL, 2);
  put_le(h + 18, o->machine, 2);
  put_le(h + 20, 1, 4);      // e_version
  put_le(h + 40, shoff, 8);  // e_shoff
  put_le(h + 52, W_EHDR_SIZE, 2);
  put_le(h + 58, W_SHDR_SIZE, 2);
  put_le(h + 60, shnum, 2);
  put_le(h + 62, shstrtab_index, 2);

  write_output(&out, path);
}
