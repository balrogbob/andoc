// elf_read.c - reads ELF64 little-endian relocatable objects, System V / GNU
// ar archives, and the dynamic symbols of ELF shared objects.
//
// The ELF constants are defined here by hand (values from the System V gABI
// and the x86_64 / AArch64 psABIs); <elf.h> is deliberately not used.
#include "andoc.h"
#include <fcntl.h>

enum {
  R_ET_REL = 1,
  R_ET_DYN = 3,

  R_SHT_NULL = 0,
  R_SHT_PROGBITS = 1,
  R_SHT_SYMTAB = 2,
  R_SHT_STRTAB = 3,
  R_SHT_RELA = 4,
  R_SHT_HASH = 5,
  R_SHT_DYNAMIC = 6,
  R_SHT_NOTE = 7,
  R_SHT_NOBITS = 8,
  R_SHT_REL = 9,
  R_SHT_DYNSYM = 11,
  R_SHT_INIT_ARRAY = 14,
  R_SHT_FINI_ARRAY = 15,
  R_SHT_PREINIT_ARRAY = 16,
  R_SHT_GROUP = 17,
  R_SHT_SYMTAB_SHNDX = 18,
  R_SHT_GNU_HASH = 0x6ffffff6,
  R_SHT_LLVM_ADDRSIG = 0x6fff4c03,

  R_SHF_WRITE = 0x1,
  R_SHF_ALLOC = 0x2,
  R_SHF_EXEC = 0x4,
  R_SHF_MERGE = 0x10,
  R_SHF_STRINGS = 0x20,
  R_SHF_TLS = 0x400,
  R_SHF_COMPRESSED = 0x800,
  R_SHF_X86_64_LARGE = 0x10000000,
  R_SHF_KEPT_FLAGS = R_SHF_WRITE | R_SHF_ALLOC | R_SHF_EXEC | R_SHF_MERGE |
                     R_SHF_STRINGS | R_SHF_TLS | R_SHF_X86_64_LARGE,

  R_GRP_COMDAT = 1,

  R_SHN_UNDEF = 0,
  R_SHN_LORESERVE = 0xff00,
  R_SHN_X86_64_LCOMMON = 0xff02,  // large common symbol (x86_64 medium/large model)
  R_SHN_ABS = 0xfff1,
  R_SHN_COMMON = 0xfff2,
  R_SHN_XINDEX = 0xffff,

  R_STB_LOCAL = 0,
  R_STB_GLOBAL = 1,
  R_STB_WEAK = 2,
  R_STB_GNU_UNIQUE = 10,

  // Largest sh_addralign accepted from a file, and largest section size
  // accepted for SHT_NOBITS (no real object comes close to either).
  R_MAX_ADDRALIGN = 1 << 28,
  R_MAX_NOBITS_SIZE = (uint64_t)1 << 40,

  R_STT_NOTYPE = 0,
  R_STT_OBJECT = 1,
  R_STT_FUNC = 2,
  R_STT_SECTION = 3,
  R_STT_FILE = 4,
  R_STT_COMMON = 5,
  R_STT_TLS = 6,
  R_STT_GNU_IFUNC = 10,

  // Relocations against a symbol that is not in the object (file symbols,
  // symbols in dropped sections) are skipped only where this is harmless.
  R_SKIP_NONE = 0,
  R_SKIP_FILE = 1,      // STT_FILE symbol
  R_SKIP_DROPPED = 2,   // in .comment, .note.GNU-stack or SHT_LLVM_ADDRSIG
  R_SKIP_OTHER = 3,     // in some other dropped section

  R_PT_LOAD = 1,
  R_PT_DYNAMIC = 2,

  R_DT_NULL = 0,
  R_DT_HASH = 4,
  R_DT_STRTAB = 5,
  R_DT_SYMTAB = 6,
  R_DT_STRSZ = 10,
  R_DT_SONAME = 14,
  R_DT_GNU_HASH = 0x6ffffef5,

  R_EHDR_SIZE = 64,
  R_SHDR_SIZE = 64,
  R_PHDR_SIZE = 56,
  R_SYM_SIZE = 24,
  R_RELA_SIZE = 24,
};

// A section header, decoded.
typedef struct {
  uint32_t name, type, link, info;
  uint64_t flags, offset, size, addralign, entsize;
} Shdr;

static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t rd64(const uint8_t *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }

// True if [off, off+size) lies inside a buffer of length len.
static bool in_range(size_t len, uint64_t off, uint64_t size) {
  return off <= len && size <= len - off;
}

static bool is_elf64le(const uint8_t *d, size_t len) {
  return len >= R_EHDR_SIZE && !memcmp(d, "\177ELF", 4) && d[4] == 2 && d[5] == 1 &&
         d[6] == 1;
}

// Returns the NUL-terminated string at off in a string table at [tab, tab+len),
// copied to memory that is never freed; NULL if it is out of range.
static char *table_str(const uint8_t *tab, size_t len, uint64_t off) {
  if (off >= len)
    return NULL;
  const uint8_t *end = memchr(tab + off, '\0', len - off);
  if (!end)
    return NULL;
  return xstrndup((const char *)tab + off, (size_t)(end - (tab + off)));
}

// Reads the section header table. Returns NULL (after a message) on error.
static Shdr *read_shdrs(char *name, const uint8_t *d, size_t len, uint32_t *countp,
                        uint32_t *shstrndxp) {
  uint64_t shoff = rd64(d + 40);
  uint16_t shentsize = rd16(d + 58);
  uint64_t count = rd16(d + 60);
  uint64_t shstrndx = rd16(d + 62);
  if (count == 0 && shoff != 0) {
    if (!in_range(len, shoff, R_SHDR_SIZE))
      goto bad;
    count = rd64(d + shoff + 32);  // sh_size of section 0
  }
  if (shstrndx == R_SHN_XINDEX && count > 0) {
    if (!in_range(len, shoff, R_SHDR_SIZE))
      goto bad;
    shstrndx = rd32(d + shoff + 40);  // sh_link of section 0
  }
  *countp = (uint32_t)count;
  *shstrndxp = (uint32_t)shstrndx;
  if (count == 0)
    return xcalloc(1, sizeof(Shdr));
  if (shentsize < R_SHDR_SIZE || count > 0xffff00 || !in_range(len, shoff, count * shentsize))
    goto bad;
  Shdr *sh = xcalloc(count, sizeof(Shdr));
  for (uint64_t i = 0; i < count; i++) {
    const uint8_t *p = d + shoff + i * shentsize;
    sh[i].name = rd32(p);
    sh[i].type = rd32(p + 4);
    sh[i].flags = rd64(p + 8);
    sh[i].offset = rd64(p + 24);
    sh[i].size = rd64(p + 32);
    sh[i].link = rd32(p + 40);
    sh[i].info = rd32(p + 44);
    sh[i].addralign = rd64(p + 48);
    sh[i].entsize = rd64(p + 56);
  }
  return sh;
bad:
  fprintf(stderr, "andoc: error: %s: invalid section header table\n", name);
  return NULL;
}

// Name of section s, or "" if there is no section name table.
static char *shdr_name(const uint8_t *d, size_t len, Shdr *shs, uint32_t count,
                       uint32_t shstrndx, Shdr *s) {
  if (shstrndx == 0 || shstrndx >= count || !in_range(len, shs[shstrndx].offset, shs[shstrndx].size))
    return "";
  char *n = table_str(d + shs[shstrndx].offset, shs[shstrndx].size, s->name);
  return n ? n : "";
}

// Adds a section to o without merging it with an existing one of the same
// name (obj_section() would merge them; object files may repeat names).
static ObjSection *add_section(ObjFile *o, char *name) {
  ObjSection *s = xcalloc(1, sizeof(ObjSection));
  s->name = name;
  if (o->nsecs == o->cap_secs) {
    o->cap_secs = o->cap_secs ? o->cap_secs * 2 : 16;
    o->secs = realloc(o->secs, sizeof(ObjSection *) * o->cap_secs);
  }
  o->secs[o->nsecs++] = s;
  return s;
}

// The shared body of elf_read_object(); `verbose` = report rejections on stderr.
static ObjFile *read_object(char *name, uint8_t *d, size_t len, bool verbose) {
#define REJECT(...)                               \
  do {                                            \
    if (verbose) {                                \
      fprintf(stderr, "andoc: error: %s: ", name); \
      fprintf(stderr, __VA_ARGS__);               \
      fprintf(stderr, "\n");                      \
    }                                             \
    return NULL;                                  \
  } while (0)

  if (!is_elf64le(d, len))
    REJECT("not an ELF64 little-endian file");
  if (rd16(d + 16) != R_ET_REL)
    REJECT("not a relocatable object (ET_REL)");
  uint16_t machine = rd16(d + 18);
  if (machine != EM_X86_64 && machine != EM_AARCH64)
    REJECT("unsupported machine %d (only x86_64 and aarch64 objects are accepted)", machine);

  uint32_t count, shstrndx;
  Shdr *shs = read_shdrs(name, d, len, &count, &shstrndx);
  if (!shs)
    return NULL;

  // Locate the symbol table, its string table and the extended section
  // index table (for st_shndx == SHN_XINDEX).
  int symtab = -1, shndx_tab = -1;
  for (uint32_t i = 1; i < count; i++) {
    if (shs[i].type == R_SHT_SYMTAB && symtab < 0)
      symtab = i;
    else if (shs[i].type == R_SHT_SYMTAB_SHNDX)
      shndx_tab = i;
  }
  uint8_t *symdata = NULL;
  uint64_t nsyms = 0;
  const uint8_t *strdata = NULL;
  size_t strlen_ = 0;
  if (symtab >= 0) {
    Shdr *st = &shs[symtab];
    if (st->link == 0 || st->link >= count || shs[st->link].type != R_SHT_STRTAB)
      REJECT("symbol table has no string table");
    if (!in_range(len, st->offset, st->size) || !in_range(len, shs[st->link].offset, shs[st->link].size))
      REJECT("symbol table out of range");
    symdata = d + st->offset;
    nsyms = st->size / R_SYM_SIZE;
    strdata = d + shs[st->link].offset;
    strlen_ = shs[st->link].size;
  }

  ObjFile *o = obj_new(machine, name);

  // Sections. secmap[i] is the ObjSection for ELF section i, or NULL for the
  // sections that are dropped (or are read separately).
  ObjSection **secmap = xcalloc(count + 1, sizeof(ObjSection *));
  for (uint32_t i = 1; i < count; i++) {
    Shdr *s = &shs[i];
    if (s->type == R_SHT_NULL || s->type == R_SHT_SYMTAB || s->type == R_SHT_STRTAB ||
        s->type == R_SHT_RELA || s->type == R_SHT_GROUP || s->type == R_SHT_SYMTAB_SHNDX ||
        s->type == R_SHT_LLVM_ADDRSIG)
      continue;
    if (s->type == R_SHT_REL)
      REJECT("section %u uses SHT_REL relocations, which are not supported on this target", i);
    char *sname = shdr_name(d, len, shs, count, shstrndx, s);
    if (!strcmp(sname, ".note.GNU-stack") || !strcmp(sname, ".comment"))
      continue;
    if (s->flags & R_SHF_COMPRESSED)
      REJECT("compressed section '%s' is not supported", sname);

    ObjSection *sec = add_section(o, sname);
    switch (s->type) {
    case R_SHT_NOBITS: sec->kind = SEC_NOBITS; break;
    case R_SHT_INIT_ARRAY: sec->kind = SEC_INIT_ARRAY; break;
    case R_SHT_FINI_ARRAY: sec->kind = SEC_FINI_ARRAY; break;
    case R_SHT_NOTE: sec->kind = SEC_NOTE; break;
    // Other types (SHT_PREINIT_ARRAY, target-specific unwind tables, ...) are
    // PROGBITS here; their original sh_type is kept in sec->sh_type.
    default: sec->kind = SEC_PROGBITS; break;
    }
    // Alignments and sizes come straight from the file: check them before
    // they reach the linker or the writer (which pad and allocate by them).
    if (s->addralign > R_MAX_ADDRALIGN || (s->addralign & (s->addralign - 1)))
      REJECT("section '%s' has invalid alignment %llu (must be 0 or a power of two <= 2^28)",
             sname, (unsigned long long)s->addralign);
    if (sec->kind == SEC_NOBITS && s->size > R_MAX_NOBITS_SIZE)
      REJECT("section '%s' is too large (%llu bytes)", sname, (unsigned long long)s->size);
    sec->flags = s->flags & R_SHF_KEPT_FLAGS;
    sec->align = s->addralign ? s->addralign : 1;
    sec->entsize = s->entsize;
    sec->size = s->size;
    sec->sh_type = s->type;
    if (sec->kind != SEC_NOBITS) {
      if (!in_range(len, s->offset, s->size))
        REJECT("section '%s' extends past the end of the file", sname);
      buf_write(&sec->data, d + s->offset, s->size);
    }
    secmap[i] = sec;
  }

  // COMDAT groups: the member sections get the group's signature (the name of
  // the symbol in sh_info) in comdat_sig. Only GRP_COMDAT groups are
  // recorded; the SHT_GROUP sections themselves are not kept.
  for (uint32_t i = 1; i < count; i++) {
    Shdr *g = &shs[i];
    if (g->type != R_SHT_GROUP)
      continue;
    if (g->size < 4 || !in_range(len, g->offset, g->size) || g->size % 4 != 0)
      REJECT("invalid SHT_GROUP section %u", i);
    // Only COMDAT groups matter to us. Any other group kind is dropped
    // without checking its signature, so such a file still loads.
    if (rd32(d + g->offset) != R_GRP_COMDAT)
      continue;
    if (symtab < 0 || g->link != (uint32_t)symtab || g->info >= nsyms)
      REJECT("SHT_GROUP section %u has no valid signature symbol", i);
    const uint8_t *sym = symdata + (uint64_t)g->info * R_SYM_SIZE;
    char *sig = table_str(strdata, strlen_, rd32(sym));
    if (!sig)
      REJECT("invalid COMDAT signature name in group %u", i);
    for (uint64_t k = 1; k < g->size / 4; k++) {
      uint32_t m = rd32(d + g->offset + k * 4);
      if (m < count && secmap[m])
        secmap[m]->comdat_sig = sig;
    }
  }

  // Symbols. symmap[i] is the ObjSymbol for symbol-table entry i, or NULL for
  // the entry 0 and for STT_FILE entries (which carry no information we use).
  ObjSymbol **symmap = xcalloc(nsyms + 1, sizeof(ObjSymbol *));
  // Why symmap[i] is NULL for a symbol that is still in the file: one of the
  // R_SKIP_* values, and the name of the dropped section (for messages).
  uint8_t *symskip = xcalloc(nsyms + 1, 1);
  char **symskip_sec = xcalloc(nsyms + 1, sizeof(char *));
  for (uint64_t i = 1; i < nsyms; i++) {
    const uint8_t *p = symdata + i * R_SYM_SIZE;
    uint8_t info = p[4];
    int bind = info >> 4, type = info & 0xf;
    if (type == R_STT_FILE) {
      symskip[i] = R_SKIP_FILE;
      continue;
    }
    uint32_t shndx = rd16(p + 6);
    if (shndx == R_SHN_XINDEX) {
      if (shndx_tab < 0 || (i + 1) * 4 > shs[shndx_tab].size ||
          !in_range(len, shs[shndx_tab].offset, shs[shndx_tab].size))
        REJECT("symbol %llu uses an extended section index but there is no table",
               (unsigned long long)i);
      shndx = rd32(d + shs[shndx_tab].offset + i * 4);
    }
    // SHN_X86_64_LCOMMON is a common symbol too (only in x86_64 objects).
    bool common = shndx == R_SHN_COMMON ||
                  (shndx == R_SHN_X86_64_LCOMMON && machine == EM_X86_64);
    uint64_t value = rd64(p + 8), size = rd64(p + 16);
    char *name = table_str(strdata, strlen_, rd32(p));
    if (!name)
      REJECT("symbol %llu has an invalid name", (unsigned long long)i);

    ObjSection *sec = NULL;
    if (shndx != R_SHN_UNDEF && shndx != R_SHN_ABS && !common) {
      if (shndx >= count || shndx >= R_SHN_LORESERVE)
        REJECT("symbol '%s' has an invalid section index %u", name, shndx);
      sec = secmap[shndx];
      if (!sec) {
        // Defined in a dropped section (.comment, .note.GNU-stack, ...). The
        // symbol is left out; a relocation against it is handled where used.
        Shdr *ds = &shs[shndx];
        char *dname = shdr_name(d, len, shs, count, shstrndx, ds);
        bool harmless = ds->type == R_SHT_LLVM_ADDRSIG || !strcmp(dname, ".comment") ||
                        !strcmp(dname, ".note.GNU-stack");
        symskip[i] = harmless ? R_SKIP_DROPPED : R_SKIP_OTHER;
        symskip_sec[i] = dname;
        continue;
      }
    }

    SymBind sb = bind == R_STB_LOCAL   ? SB_LOCAL
                 : bind == R_STB_WEAK  ? SB_WEAK
                 : bind == R_STB_GNU_UNIQUE ? SB_GNU_UNIQUE
                                       : SB_GLOBAL;
    SymType st;
    switch (type) {
    case R_STT_OBJECT: st = ST_OBJECT; break;
    case R_STT_FUNC: st = ST_FUNC; break;
    case R_STT_GNU_IFUNC: st = ST_GNU_IFUNC; break;
    case R_STT_SECTION: st = ST_SECTION; break;
    case R_STT_TLS: st = ST_TLS; break;
    default: st = ST_NOTYPE; break;
    }
    SymVis vis = (SymVis)(p[5] & 3);

    ObjSymbol *s;
    if (sb == SB_LOCAL) {
      if (shndx == R_SHN_UNDEF)
        REJECT("local symbol '%s' is undefined", name);
      s = obj_local_symbol(o, name, NULL, 0);  // appends to o->syms itself
    } else {
      s = obj_symbol(o, name);
      s->bind = sb;
      if (shndx == R_SHN_UNDEF) {
        s->type = st;
        s->vis = vis;
        s->st_other = p[5];
        symmap[i] = s;
        continue;
      }
    }
    s->vis = vis;
    s->st_other = p[5];
    s->type = st;
    s->size = size;
    if (shndx == R_SHN_ABS) {
      s->is_abs = true;
      s->value = value;
    } else if (common) {
      s->is_common = true;
      s->value = value;  // alignment
    } else {
      s->sec = sec;
      s->value = value;
    }
    symmap[i] = s;
  }

  // Relocations: each SHT_RELA section applies to the section in sh_info.
  for (uint32_t i = 1; i < count; i++) {
    Shdr *r = &shs[i];
    if (r->type == R_SHT_REL)
      REJECT("section %u uses SHT_REL relocations, which are not supported on this target", i);
    if (r->type != R_SHT_RELA)
      continue;
    ObjSection *target = r->info < count ? secmap[r->info] : NULL;
    if (!target)
      continue;  // relocations for a section we dropped (e.g. .llvm_addrsig)
    if (r->entsize && r->entsize != R_RELA_SIZE)
      REJECT("unexpected relocation entry size %llu", (unsigned long long)r->entsize);
    if (!in_range(len, r->offset, r->size))
      REJECT("relocation section %u extends past the end of the file", i);
    uint64_t n = r->size / R_RELA_SIZE;
    for (uint64_t k = 0; k < n; k++) {
      const uint8_t *p = d + r->offset + k * R_RELA_SIZE;
      uint64_t off = rd64(p), info = rd64(p + 8);
      int64_t addend = (int64_t)rd64(p + 16);
      uint64_t si = info >> 32;
      int type = (int)(uint32_t)info;
      ObjSymbol *sym = NULL;
      if (si) {
        if (si >= nsyms)
          REJECT("relocation refers to symbol %llu, which does not exist", (unsigned long long)si);
        sym = symmap[si];
        if (!sym) {
          // A file symbol or a symbol in a dropped section. Its relocation is
          // dropped if that is harmless: the relocation is in a non-alloc
          // section (debug info, ...), or the symbol is in .comment and friends.
          uint8_t why = symskip[si];
          bool alloc_rel = target->flags & SECF_ALLOC;
          if (why == R_SKIP_NONE || (alloc_rel && why != R_SKIP_DROPPED))
            REJECT("relocation in section '%s' refers to symbol %llu, which andoc cannot represent",
                   target->name, (unsigned long long)si);
          if (verbose)
            fprintf(stderr, "andoc: warning: %s: skipping a relocation in section '%s' against %s\n",
                    name, target->name,
                    why == R_SKIP_FILE ? "a file symbol" : symskip_sec[si]);
          continue;
        }
      }
      if (off >= obj_sec_size(target))
        REJECT("relocation offset 0x%llx is outside section '%s'", (unsigned long long)off, target->name);
      obj_reloc(target, off, type, sym, addend);
    }
  }
  return o;
#undef REJECT
}

ObjFile *elf_read_object(char *name, uint8_t *data, size_t len) {
  return read_object(name, data, len, true);
}

//
// ar archives
//

// Parses a decimal field (with trailing spaces allowed); -1 if malformed.
static int64_t parse_dec(const uint8_t *p, int n) {
  int64_t v = 0;
  int i = 0;
  while (i < n && p[i] == ' ')
    i++;
  if (i == n)
    return -1;
  for (; i < n && p[i] != ' '; i++) {
    if (p[i] < '0' || p[i] > '9')
      return -1;
    v = v * 10 + (p[i] - '0');
  }
  for (; i < n; i++)
    if (p[i] != ' ')
      return -1;
  return v;
}

// Copies a 16-byte name field, minus trailing spaces.
static char *trim_name(const uint8_t *p, int n) {
  while (n > 0 && p[n - 1] == ' ')
    n--;
  return xstrndup((const char *)p, n);
}

int ar_read(uint8_t *data, size_t len, ArchiveMember **members) {
  *members = NULL;
  if (len >= 8 && !memcmp(data, "!<thin>\n", 8)) {
    fprintf(stderr, "andoc: error: thin archives are not supported\n");
    return -1;
  }
  if (len < 8 || memcmp(data, "!<arch>\n", 8)) {
    fprintf(stderr, "andoc: error: not an ar archive\n");
    return -1;
  }

  uint8_t *longnames = NULL;
  size_t longlen = 0;
  ArchiveMember *arr = NULL;
  int n = 0, cap = 0;
  size_t pos = 8;
  while (pos < len) {
    if (len - pos < 60) {
      fprintf(stderr, "andoc: error: truncated archive member header\n");
      return -1;
    }
    const uint8_t *h = data + pos;
    if (h[58] != '`' || h[59] != '\n') {
      fprintf(stderr, "andoc: error: bad archive member header at offset %zu\n", pos);
      return -1;
    }
    int64_t size = parse_dec(h + 48, 10);
    if (size < 0 || (uint64_t)size > len - (pos + 60)) {
      fprintf(stderr, "andoc: error: bad archive member size at offset %zu\n", pos);
      return -1;
    }
    uint8_t *mdata = data + pos + 60;
    size_t mlen = (size_t)size;
    size_t next = pos + 60 + mlen + (mlen & 1);

    char *name = NULL;
    bool skip = false;
    char *raw = trim_name(h, 16);
    if (!strcmp(raw, "/") || !strcmp(raw, "/SYM64/")) {
      skip = true;  // symbol index
    } else if (!strcmp(raw, "//")) {
      longnames = mdata;  // GNU long-name table
      longlen = mlen;
      skip = true;
    } else if (raw[0] == '/' && raw[1] >= '0' && raw[1] <= '9') {
      // GNU long name: "/NNN" is an offset into the long-name table.
      int64_t off = parse_dec((const uint8_t *)raw + 1, (int)strlen(raw + 1));
      if (!longnames || off < 0 || (size_t)off >= longlen) {
        fprintf(stderr, "andoc: error: bad archive long name reference\n");
        return -1;
      }
      // Entries end with "/\n": scan to the newline, then drop the slash.
      size_t e = off;
      while (e < longlen && longnames[e] != '\n')
        e++;
      if (e > (size_t)off && longnames[e - 1] == '/')
        e--;
      name = xstrndup((const char *)longnames + off, e - (size_t)off);
    } else if (!strncmp(raw, "#1/", 3) && parse_dec((const uint8_t *)raw + 3, (int)strlen(raw + 3)) >= 0) {
      // BSD long name: the name is the first N bytes of the member data.
      int64_t nlen = parse_dec((const uint8_t *)raw + 3, (int)strlen(raw + 3));
      if ((size_t)nlen > mlen) {
        fprintf(stderr, "andoc: error: bad archive BSD long name\n");
        return -1;
      }
      size_t l = 0;
      while (l < (size_t)nlen && mdata[l])
        l++;
      name = xstrndup((const char *)mdata, l);
      mdata += nlen;
      mlen -= nlen;
    } else {
      name = raw;
      size_t l = strlen(name);
      if (l && name[l - 1] == '/')
        name[l - 1] = '\0';  // SysV form "name/"
    }

    if (!skip && name && strcmp(name, "__.SYMDEF") && strcmp(name, "__.SYMDEF SORTED")) {
      if (n == cap) {
        cap = cap ? cap * 2 : 16;
        arr = realloc(arr, sizeof(ArchiveMember) * cap);
      }
      arr[n].name = name;
      arr[n].data = mdata;
      arr[n].len = mlen;
      n++;
    }
    pos = next;
  }
  *members = arr;
  return n;
}

// Appends a 60-byte member header. name16 is the (already encoded) name
// field; mtime, uid, gid are 0 and the mode is 644.
static void put_ar_header(ByteBuf *b, const char *name16, size_t size) {
  char h[60];
  memset(h, ' ', sizeof h);
  memcpy(h, name16, strlen(name16));
  h[16] = '0';  // mtime
  h[28] = '0';  // uid
  h[34] = '0';  // gid
  memcpy(h + 40, "644", 3);
  char num[32];
  snprintf(num, sizeof num, "%-10zu", size);
  memcpy(h + 48, num, 10);
  h[58] = '`';
  h[59] = '\n';
  buf_write(b, h, 60);
}

// Symbols of one archive member that the GNU index lists: non-local defined
// symbols. Returns the count; names are stored in *names.
static int index_names(ObjFile *o, char ***names) {
  int n = 0, cap = 0;
  char **arr = NULL;
  for (int i = 0; i < o->nsyms; i++) {
    ObjSymbol *s = o->syms[i];
    if (s->bind == SB_LOCAL || !s->name || !*s->name)
      continue;
    if (!(s->sec || s->is_abs || s->is_common))
      continue;
    if (n == cap) {
      cap = cap ? cap * 2 : 16;
      arr = realloc(arr, sizeof(char *) * cap);
    }
    arr[n++] = s->name;
  }
  *names = arr;
  return n;
}

// Writes `out` to path ("-" = stdout) through a temporary file.
static void write_file_atomic(ByteBuf *out, char *path) {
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

void ar_write(char *path, ArchiveMember *members, int n) {
  // Which members are ELF objects, and what each one defines.
  ObjFile **objs = xcalloc(n + 1, sizeof(ObjFile *));
  char ***defs = xcalloc(n + 1, sizeof(char **));
  int *ndefs = xcalloc(n + 1, sizeof(int));
  int nsyms = 0;
  for (int i = 0; i < n; i++) {
    objs[i] = read_object(members[i].name, members[i].data, members[i].len, false);
    if (objs[i]) {
      ndefs[i] = index_names(objs[i], &defs[i]);
      nsyms += ndefs[i];
    }
  }

  // Long names (names of 16 or more bytes, GNU style) go into a "//" table.
  ByteBuf longtab = {0};
  uint64_t *long_off = xcalloc(n + 1, sizeof(uint64_t));
  bool *is_long = xcalloc(n + 1, sizeof(bool));
  for (int i = 0; i < n; i++)
    if (strlen(members[i].name) + 1 > 16) {
      is_long[i] = true;
      long_off[i] = longtab.len;
      buf_write(&longtab, members[i].name, strlen(members[i].name));
      buf_write(&longtab, "/\n", 2);
    }

  // Symbol index: count, big-endian member offsets, NUL-terminated names.
  // The offsets are filled in once the layout is known.
  ByteBuf index = {0};
  buf_zero(&index, 4 + 4 * (size_t)nsyms);
  size_t strbytes = 0;
  for (int i = 0; i < n; i++)
    for (int k = 0; k < ndefs[i]; k++)
      strbytes += strlen(defs[i][k]) + 1;
  buf_zero(&index, strbytes);
  size_t idx_size = index.len;
  size_t idx_padded = align_to(idx_size, 2);

  // Layout: global header, index member, long-name table, then the members.
  size_t pos = 8 + 60 + idx_padded;
  size_t longtab_size = longtab.len;
  if (longtab_size) {
    pos += 60 + align_to(longtab_size, 2);
  }
  uint64_t *member_pos = xcalloc(n + 1, sizeof(uint64_t));
  for (int i = 0; i < n; i++) {
    member_pos[i] = pos;
    pos += 60 + align_to(members[i].len, 2);
  }
  // The GNU symbol index stores 32-bit member offsets. (The /SYM64/ index is
  // not written.) Refuse before any member data is copied.
  for (int i = 0; i < n; i++)
    if (member_pos[i] > UINT32_MAX)
      error("%s: archive too large: member '%s' starts beyond 4 GiB, which the 32-bit symbol index cannot hold",
            path, members[i].name);

  // Fill in the index.
  uint8_t *ix = index.data;
  size_t w = 0;
  uint32_t cnt = (uint32_t)nsyms;
  for (int k = 3; k >= 0; k--)
    ix[w++] = (uint8_t)(cnt >> (8 * k));
  size_t off_at = 4, str_at = 4 + 4 * (size_t)nsyms;
  for (int i = 0; i < n; i++)
    for (int k = 0; k < ndefs[i]; k++) {
      uint32_t mo = (uint32_t)member_pos[i];
      for (int b = 3; b >= 0; b--)
        ix[off_at++] = (uint8_t)(mo >> (8 * b));
      size_t l = strlen(defs[i][k]);
      memcpy(ix + str_at, defs[i][k], l + 1);
      str_at += l + 1;
    }

  ByteBuf out = {0};
  buf_write(&out, "!<arch>\n", 8);
  put_ar_header(&out, "/", idx_size);
  buf_write(&out, index.data, index.len);
  if (idx_size & 1)
    buf_u8(&out, '\n');
  if (longtab_size) {
    put_ar_header(&out, "//", longtab_size);
    buf_write(&out, longtab.data, longtab.len);
    if (longtab_size & 1)
      buf_u8(&out, '\n');
  }
  for (int i = 0; i < n; i++) {
    char name16[17];
    if (is_long[i])
      snprintf(name16, sizeof name16, "/%llu", (unsigned long long)long_off[i]);
    else
      snprintf(name16, sizeof name16, "%s/", members[i].name);
    put_ar_header(&out, name16, members[i].len);
    buf_write(&out, members[i].data, members[i].len);
    if (members[i].len & 1)
      buf_u8(&out, '\n');
  }
  write_file_atomic(&out, path);
}

//
// Shared libraries
//

// Maps a virtual address to a file offset using the PT_LOAD segments.
static bool vaddr_to_off(const uint8_t *d, size_t len, uint16_t phnum, uint64_t phoff,
                         uint64_t v, uint64_t *off) {
  for (uint16_t i = 0; i < phnum; i++) {
    const uint8_t *p = d + phoff + (uint64_t)i * R_PHDR_SIZE;
    if (rd32(p) != R_PT_LOAD)
      continue;
    uint64_t poff = rd64(p + 8), pvaddr = rd64(p + 16), pfilesz = rd64(p + 32);
    if (v >= pvaddr && v - pvaddr < pfilesz && in_range(len, poff + (v - pvaddr), 0)) {
      *off = poff + (v - pvaddr);
      return true;
    }
  }
  return false;
}

// Number of dynamic symbols, from DT_HASH or DT_GNU_HASH. 0 if unknown.
static uint64_t dynsym_count_from_hash(const uint8_t *d, size_t len, uint64_t hash_off,
                                       bool gnu) {
  if (!gnu) {
    if (!in_range(len, hash_off, 8))
      return 0;
    return rd32(d + hash_off + 4);  // nchain
  }
  if (!in_range(len, hash_off, 16))
    return 0;
  const uint8_t *h = d + hash_off;
  uint32_t nbuckets = rd32(h), symoffset = rd32(h + 4), bloom_size = rd32(h + 8);
  uint64_t buckets = hash_off + 16 + (uint64_t)bloom_size * 8;
  uint64_t chains = buckets + (uint64_t)nbuckets * 4;
  if (!in_range(len, buckets, (uint64_t)nbuckets * 4))
    return 0;
  uint32_t maxb = 0;
  for (uint32_t i = 0; i < nbuckets; i++) {
    uint32_t b = rd32(d + buckets + (uint64_t)i * 4);
    if (b > maxb)
      maxb = b;
  }
  if (maxb < symoffset)
    return symoffset;
  // Walk the chain of the last non-empty bucket to its terminating entry
  // (the low bit of a chain value marks the end of a bucket's chain).
  uint64_t i = maxb;
  for (;;) {
    if (!in_range(len, chains + (i - symoffset) * 4, 4))
      return 0;
    if (rd32(d + chains + (i - symoffset) * 4) & 1)
      break;
    i++;
  }
  return i + 1;
}

SharedLib *elf_read_shared(char *path, uint8_t *d, size_t len) {
  if (!is_elf64le(d, len) || rd16(d + 16) != R_ET_DYN)
    return NULL;
  uint16_t machine = rd16(d + 18);
  if (machine != EM_X86_64 && machine != EM_AARCH64) {
    fprintf(stderr, "andoc: error: %s: unsupported machine %d in shared library\n", path, machine);
    return NULL;
  }

  uint64_t phoff = rd64(d + 32), shoff = rd64(d + 40);
  uint16_t phentsize = rd16(d + 54), phnum = rd16(d + 56);
  // Program headers are only used when they have the ELF64 layout.
  if (phentsize != R_PHDR_SIZE || !in_range(len, phoff, (uint64_t)phnum * R_PHDR_SIZE))
    phnum = 0;
  uint64_t dyn_off = 0, dyn_size = 0;
  bool have_dyn = false;
  for (uint16_t i = 0; i < phnum; i++) {
    const uint8_t *p = d + phoff + (uint64_t)i * R_PHDR_SIZE;
    if (rd32(p) == R_PT_DYNAMIC) {
      dyn_off = rd64(p + 8);
      dyn_size = rd64(p + 32);
      have_dyn = in_range(len, dyn_off, dyn_size);
    }
  }
  // Dynamic-section values, if a PT_DYNAMIC is present.
  uint64_t soname_off = UINT64_MAX, strtab_v = 0, symtab_v = 0, hash_v = 0, gnu_hash_v = 0,
           strsz = 0;
  bool have_strtab = false, have_symtab = false;
  if (have_dyn) {
    for (uint64_t off = dyn_off; off + 16 <= dyn_off + dyn_size; off += 16) {
      uint64_t tag = rd64(d + off), val = rd64(d + off + 8);
      if (tag == R_DT_NULL)
        break;
      switch (tag) {
      case R_DT_SONAME: soname_off = val; break;
      case R_DT_STRTAB: strtab_v = val; have_strtab = true; break;
      case R_DT_SYMTAB: symtab_v = val; have_symtab = true; break;
      case R_DT_HASH: hash_v = val; break;
      case R_DT_GNU_HASH: gnu_hash_v = val; break;
      case R_DT_STRSZ: strsz = val; break;
      }
    }
  }

  // Dynamic string table and symbol table, from the section headers if there
  // are any, else from the dynamic segment.
  const uint8_t *strdata = NULL;
  uint64_t strdata_len = 0;
  uint64_t symoff = 0, nsyms = 0;
  bool have_syms = false;
  if (shoff && shoff < len) {
    uint32_t count, shstrndx;
    Shdr *shs = read_shdrs(path, d, len, &count, &shstrndx);
    if (shs) {
      for (uint32_t i = 1; i < count; i++) {
        if (shs[i].type != R_SHT_DYNSYM)
          continue;
        uint32_t l = shs[i].link;
        if (l == 0 || l >= count || shs[l].type != R_SHT_STRTAB)
          break;
        if (!in_range(len, shs[i].offset, shs[i].size) ||
            !in_range(len, shs[l].offset, shs[l].size))
          break;
        symoff = shs[i].offset;
        nsyms = shs[i].size / R_SYM_SIZE;
        strdata = d + shs[l].offset;
        strdata_len = shs[l].size;
        have_syms = true;
        break;
      }
    }
  }
  if (!have_syms && have_dyn && have_symtab && have_strtab && phnum) {
    uint64_t soff, stroff;
    if (vaddr_to_off(d, len, phnum, phoff, symtab_v, &soff) &&
        vaddr_to_off(d, len, phnum, phoff, strtab_v, &stroff) && stroff < len) {
      symoff = soff;
      strdata = d + stroff;
      strdata_len = strsz ? strsz : len - stroff;
      if (strdata_len > len - stroff)
        strdata_len = len - stroff;
      uint64_t cnt = 0;
      uint64_t hoff = 0;
      if (hash_v && vaddr_to_off(d, len, phnum, phoff, hash_v, &hoff))
        cnt = dynsym_count_from_hash(d, len, hoff, false);
      else if (gnu_hash_v && vaddr_to_off(d, len, phnum, phoff, gnu_hash_v, &hoff))
        cnt = dynsym_count_from_hash(d, len, hoff, true);
      if (cnt && in_range(len, soff, cnt * R_SYM_SIZE)) {
        nsyms = cnt;
        have_syms = true;
      }
    }
  }

  SharedLib *lib = xcalloc(1, sizeof(SharedLib));
  lib->path = xstrndup(path, strlen(path));
  lib->soname = NULL;
  if (soname_off != UINT64_MAX && strtab_v && phnum) {
    uint64_t so;
    if (vaddr_to_off(d, len, phnum, phoff, strtab_v, &so) && so < len)
      lib->soname = table_str(d + so, len - so, soname_off);
  }
  if (!lib->soname && strdata)
    lib->soname = table_str(strdata, strdata_len, soname_off);
  if (!lib->soname) {
    // No SONAME: use the basename of the path.
    char *slash = strrchr(path, '/');
    lib->soname = xstrndup(slash ? slash + 1 : path, strlen(slash ? slash + 1 : path));
  }

  if (!have_syms)
    return lib;

  // Defined, global or weak dynamic symbols. Versioned names keep only the
  // bare name ("foo@VER" -> "foo").
  HashMap seen = {0};
  for (uint64_t i = 1; i < nsyms; i++) {
    const uint8_t *p = d + symoff + i * R_SYM_SIZE;
    int bind = p[4] >> 4, type = p[4] & 0xf;
    uint16_t shndx = rd16(p + 6);
    if (shndx == R_SHN_UNDEF || bind == R_STB_LOCAL)
      continue;
    if (type == R_STT_SECTION || type == R_STT_FILE)
      continue;
    char *name = table_str(strdata, strdata_len, rd32(p));
    if (!name || !*name)
      continue;
    char *at = strchr(name, '@');
    if (at) {
      if (at == name)
        continue;
      *at = '\0';
    }
    if (hashmap_get(&seen, name))
      continue;
    hashmap_put(&seen, name, name);
    strarray_push(&lib->defined, name);
  }
  return lib;
}
