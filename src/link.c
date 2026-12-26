// link.c - static linker producing ELF64 ET_DYN files: shared objects
// (-shared) and position-independent executables, for x86_64 and aarch64.
//
// Part 1 of 3: constants, global state, input loading, archives and linker
// scripts. Symbol resolution, layout and output follow in this file.
#include "andoc.h"
#include "link_priv.h"
#include <sys/stat.h>

// ---------------------------------------------------------------------------
// ELF constants (defined here; <elf.h> is not used)
// ---------------------------------------------------------------------------

#define LK_PT_LOAD 1
#define LK_PT_DYNAMIC 2
#define LK_PT_INTERP 3
#define LK_PT_PHDR 6
#define LK_PT_TLS 7
#define LK_PT_GNU_EH_FRAME 0x6474e550
#define LK_PT_GNU_RELRO 0x6474e552
#define LK_PT_GNU_STACK 0x6474e551

#define LK_PF_X 1
#define LK_PF_W 2
#define LK_PF_R 4

#define LK_SHT_PROGBITS 1
#define LK_SHT_SYMTAB 2
#define LK_SHT_STRTAB 3
#define LK_SHT_RELA 4
#define LK_SHT_HASH 5
#define LK_SHT_DYNAMIC 6
#define LK_SHT_NOBITS 8
#define LK_SHT_DYNSYM 11
#define LK_SHT_INIT_ARRAY 14
#define LK_SHT_FINI_ARRAY 15
#define LK_SHT_GNU_HASH 0x6ffffff6

#define LK_SHF_WRITE 0x1
#define LK_SHF_ALLOC 0x2
#define LK_SHF_EXEC 0x4
#define LK_SHF_INFO_LINK 0x40
#define LK_SHF_TLS 0x400

#define LK_DT_NULL 0
#define LK_DT_NEEDED 1
#define LK_DT_PLTRELSZ 2
#define LK_DT_PLTGOT 3
#define LK_DT_HASH 4
#define LK_DT_STRTAB 5
#define LK_DT_SYMTAB 6
#define LK_DT_RELA 7
#define LK_DT_RELASZ 8
#define LK_DT_RELAENT 9
#define LK_DT_STRSZ 10
#define LK_DT_SYMENT 11
#define LK_DT_INIT 12
#define LK_DT_FINI 13
#define LK_DT_SONAME 14
#define LK_DT_SYMBOLIC 16
#define LK_DT_PLTREL 20
#define LK_DT_DEBUG 21
#define LK_DT_JMPREL 23
#define LK_DT_INIT_ARRAY 25
#define LK_DT_FINI_ARRAY 26
#define LK_DT_INIT_ARRAYSZ 27
#define LK_DT_FINI_ARRAYSZ 28
#define LK_DT_RUNPATH 29
#define LK_DT_FLAGS 30
#define LK_DT_RELACOUNT 0x6ffffff9
#define LK_DT_GNU_HASH 0x6ffffef5
#define LK_DT_FLAGS_1 0x6ffffffb

#define LK_DF_SYMBOLIC 0x2
#define LK_DF_1_PIE 0x08000000

#define LK_STT_NOTYPE 0
#define LK_STT_OBJECT 1
#define LK_STT_FUNC 2
#define LK_STT_SECTION 3
#define LK_STT_FILE 4
#define LK_STT_TLS 6
#define LK_STB_LOCAL 0
#define LK_STB_GLOBAL 1
#define LK_STB_WEAK 2

#define LK_SHN_ABS 0xfff1

// Segments: R, RX, RW holding RELRO data, RW holding the rest (lazy PLT GOT,
// .data, .bss). The RELRO end is rounded up to a page before segment 3 starts.
#define LK_SEG_RELRO 2
#define LK_SEG_RW 3
#define LK_NSEG 4
#define LK_COMMON_PAGE 0x1000

#define LK_ET_DYN 3
#define LK_ET_REL 1

// Relocation types that are not in andoc.h.
#define LK_R_AARCH64_MOVW_UABS_G0 263       // ... G3 269, and the signed ones to 272
#define LK_R_AARCH64_MOVW_SABS_G2 272
#define LK_R_AARCH64_LD_PREL_LO19 273
#define LK_R_AARCH64_ADR_PREL_LO21 274
#define LK_R_AARCH64_ADR_PREL_PG_HI21_NC 276
#define LK_R_AARCH64_TSTBR14 279
#define LK_R_AARCH64_GOT_LD_PREL19 309
#define LK_R_AARCH64_LD64_GOTPAGE_LO15 313
#define LK_R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21 541
#define LK_R_AARCH64_TLSIE_LD64_GOTTPREL_LO12_NC 542
#define LK_R_AARCH64_TLSLE_ADD_TPREL_HI12 549
#define LK_R_AARCH64_TLSLE_ADD_TPREL_LO12 550
#define LK_R_AARCH64_TLSLE_ADD_TPREL_LO12_NC 551
#define LK_R_AARCH64_TLSLE_MOVW_TPREL_G2 544   // G1, G1_NC, G0, G0_NC follow
#define LK_R_AARCH64_TLSLE_MOVW_TPREL_G0_NC 548
#define LK_R_AARCH64_TLSLE_LDST8_TPREL_LO12 552    // 8_NC, 16, 16_NC ... 64_NC follow
#define LK_R_AARCH64_TLSLE_LDST64_TPREL_LO12_NC 559
#define LK_R_AARCH64_TLSLE_LDST128_TPREL_LO12 570
#define LK_R_AARCH64_TLSLE_LDST128_TPREL_LO12_NC 571

// Dynamic relocation types for the target (resolved by arch at use).
enum {
  DR_ABS64,      // R_X86_64_64 / R_AARCH64_ABS64
  DR_GLOB_DAT,   // R_X86_64_GLOB_DAT / R_AARCH64_GLOB_DAT
  DR_JUMP_SLOT,  // R_X86_64_JUMP_SLOT / R_AARCH64_JUMP_SLOT
  DR_RELATIVE,   // R_X86_64_RELATIVE / R_AARCH64_RELATIVE
  DR_DTPMOD64,
  DR_DTPOFF64,
  DR_TPOFF64,
  DR_TLSDESC,    // aarch64 only
};

// Symbol-index / addend modes for dynamic relocations.
enum { SM_SYMIDX, SM_ZERO, SM_ADDR, SM_TLSOFF };

// Places of dynamic relocations.
enum { PL_ISEC, PL_GOT, PL_GOTPLT };


// Linker-defined symbol kinds.
enum {
  LK_NONE,
  LK_GOTPLT,     // _GLOBAL_OFFSET_TABLE_
  LK_DYNAMIC,    // _DYNAMIC
  LK_EHDR,       // __ehdr_start
  LK_END,        // _end, end
  LK_EDATA,      // _edata, edata
  LK_BSS,        // __bss_start
  LK_ETEXT,      // _etext, etext, __etext
  LK_SEC_START,  // __start_SEC, __init_array_start, ...
  LK_SEC_STOP,   // __stop_SEC, __init_array_end, ...
};

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------


// Dynamic relocation to be written into .rela.dyn or .rela.plt.
typedef struct {
  int type;            // DR_*
  int mode;            // SM_*
  int place;           // PL_*
  ISec *is;            // for PL_ISEC
  uint64_t off;        // place offset (section or GOT/GOT.PLT)
  Sym *sym;
  int64_t addend;
} DynRel;

// Slot in .got that must receive the symbol's address (non-dynamic cases).
typedef struct {
  uint64_t off;
  Sym *sym;
} GotEnt;

// Entry of the output .dynamic section.
typedef struct {
  int64_t tag;
  int kind;            // 0 = constant, 1 = address of os, 2 = size of os
  OSec *os;
  uint64_t val;
} DynEnt;

#define DE_VAL 0
#define DE_ADDR 1
#define DE_SIZE 2

// ---------------------------------------------------------------------------
// Global state
// ---------------------------------------------------------------------------

LinkOptions *opts;
static bool is_shared;
int out_machine;
static bool is_arm;
static uint64_t page_size = 0x10000;

LFile **files;
int nfiles;
static int capfiles;
ISec **isecs;
int nisecs;
static int capisecs;
Sym **allsyms;
int nallsyms;
static int capallsyms;
HashMap symtab;
static HashMap comdats;          // group signature -> LFile
static ISec **eh_isecs;          // the inputs' .eh_frame
static int neh_isecs, capeh_isecs;
static ISec *eh_frame;           // the output's, or NULL
static Archive **archives;
static int narchives, caparchives;
static bool cur_as_needed;
static OSec **osecs;
static int nosecs, caposecs;
static char *interp_str;

#define VEC_PUSH(arr, n, cap, x)                                             \
  do {                                                                       \
    if ((n) == (cap)) {                                                      \
      (cap) = (cap) ? (cap) * 2 : 64;                                        \
      (arr) = realloc((arr), sizeof((arr)[0]) * (cap));                      \
      if (!(arr))                                                            \
        error("out of memory");                                              \
    }                                                                        \
    (arr)[(n)++] = (x);                                                      \
  } while (0)

static void *zalloc(size_t n) { return xcalloc(1, n); }

static void add_isec(ISec *is) { VEC_PUSH(isecs, nisecs, capisecs, is); }

static LFile *new_lfile(char *name) {
  LFile *f = zalloc(sizeof(LFile));
  f->name = name;
  VEC_PUSH(files, nfiles, capfiles, f);
  return f;
}

static Sym *new_sym(char *name) {
  Sym *y = zalloc(sizeof(Sym));
  y->name = name;
  for (int i = 0; i < GK_COUNT; i++)
    y->gotoff[i] = -1;
  y->plt_idx = -1;
  y->dynidx = -1;
  VEC_PUSH(allsyms, nallsyms, capallsyms, y);
  return y;
}

Sym *get_sym(char *name) {
  Sym *y = hashmap_get(&symtab, name);
  if (!y) {
    y = new_sym(name);
    hashmap_put(&symtab, name, y);
  }
  return y;
}

static int elf_machine_of(uint8_t *d, size_t len) {
  if (len < 20)
    return 0;
  return d[18] | d[19] << 8;
}

static void check_machine(LFile *f, int m) {
  if (m != EM_X86_64 && m != EM_AARCH64)
    error("%s: unsupported ELF machine %d", f->name, m);
  if (!out_machine)
    out_machine = m;
  else if (out_machine != m)
    error("%s: incompatible machine type (expected %s)", f->name,
          out_machine == EM_AARCH64 ? "aarch64" : "x86_64");
}

static bool name_matches(char *n, const char *p) {
  size_t len = strlen(p);
  return !strncmp(n, p, len) && (n[len] == '\0' || n[len] == '.');
}

// ---------------------------------------------------------------------------
// Object registration and symbol binding
// ---------------------------------------------------------------------------

// Defines a global symbol from an object, applying strong/weak rules.
static void define_global(Sym *y, LFile *f, ObjSymbol *s) {
  if (!y->def) {
    y->def = s;
    y->def_file = f;
    return;
  }
  bool old_weak = y->def->bind == SB_WEAK;
  bool new_weak = s->bind == SB_WEAK;
  if (old_weak && !new_weak) {
    y->def = s;
    y->def_file = f;
    return;
  }
  if (!old_weak && !new_weak)
    error("%s: multiple definition of '%s' (first defined in %s)", f->name,
          y->name, y->def_file ? y->def_file->name : "<linker>");
}

static Sym *bind_symbol(LFile *f, ObjSymbol *s) {
  if (s->link_data)
    return s->link_data;
  bool global = s->bind != SB_LOCAL && s->name && *s->name;
  Sym *y;
  if (global) {
    y = get_sym(s->name);
  } else {
    y = new_sym(s->name ? s->name : "");
    y->local = true;
  }
  s->link_data = y;
  if (global) {
    // The strictest visibility counts, also that of a copy that is discarded:
    // that file's code may reach the symbol without the GOT.
    static const uint8_t rank[] = {[SV_DEFAULT] = 0, [SV_PROTECTED] = 1, [SV_HIDDEN] = 2, [SV_INTERNAL] = 3};
    uint8_t vis = f->hidden && (s->sec || s->is_abs || s->is_common) ? SV_HIDDEN : s->vis;
    if (rank[vis & 3] > rank[y->in_vis])
      y->in_vis = vis & 3;
  }

  if (s->is_common && global) {
    y->common = true;
    if (s->size > y->csize)
      y->csize = s->size;
    if (s->value > y->calign)
      y->calign = s->value;
    if (!y->ref_type)
      y->ref_type = ST_OBJECT;
    return y;
  }
  if (s->sec || s->is_abs) {
    if (s->sec) {
      ISec *is = s->sec->link_data;
      if (!is || !is->alive)
        return y; // discarded COMDAT copy
    }
    if (global)
      define_global(y, f, s);
    else {
      y->def = s;
      y->def_file = f;
    }
    return y;
  }
  // undefined reference
  if (global) {
    y->undef = true;
    if (!y->ref_file) {
      y->ref_file = f;
      y->ref_type = s->type;
    }
    if (s->bind != SB_WEAK)
      y->strong_undef = true;
  }
  return y;
}

static void register_object(LFile *f) {
  ObjFile *o = f->obj;
  for (int i = 0; i < o->nsecs; i++) {
    ObjSection *s = o->secs[i];
    ISec *is = zalloc(sizeof(ISec));
    is->sec = s;
    is->file = f;
    is->alive = (s->flags & SECF_ALLOC) != 0;
    // Unwind tables do not go into the output as they are (see link_eh.c).
    if (!strcmp(s->name, ".eh_frame")) {
      is->alive = false;
      VEC_PUSH(eh_isecs, neh_isecs, capeh_isecs, is);
    }
    // COMDAT group signature (ObjSection.comdat_sig); link_data is ours.
    char *sig = s->comdat_sig;
    if (is->alive && sig) {
      LFile *owner = hashmap_get(&comdats, sig);
      if (owner && owner != f)
        is->alive = false;
      else if (!owner)
        hashmap_put(&comdats, sig, f);
    }
    s->link_data = is;
    if (is->alive)
      add_isec(is);
  }
  for (int i = 0; i < o->nsyms; i++)
    bind_symbol(f, o->syms[i]);
}

static void register_shared(LFile *f) {
  SharedLib *so = f->so;
  for (int i = 0; i < so->defined.len; i++) {
    Sym *y = get_sym(so->defined.data[i]);
    if (!y->so_def)
      y->so_def = f;
  }
}

static LFile *load_object_file(char *name, ObjFile *o, bool hidden) {
  LFile *f = new_lfile(name);
  f->hidden = hidden;
  f->obj = o;
  check_machine(f, o->machine);
  register_object(f);
  return f;
}

static LFile *load_shared_file(char *name, SharedLib *so, int machine) {
  LFile *f = new_lfile(name);
  f->so = so;
  f->as_needed = cur_as_needed || opts->as_needed;
  f->machine = machine;
  check_machine(f, machine);
  register_shared(f);
  return f;
}

// ---------------------------------------------------------------------------
// Archives
// ---------------------------------------------------------------------------

static void add_archive(char *path, uint8_t *data, size_t len) {
  Archive *a = zalloc(sizeof(Archive));
  a->path = path;
  a->n = ar_read_any(data, len, &a->mem);
  char *slash = last_path_sep(path), *name = slash ? slash + 1 : path;
  for (int i = 0; i < opts->hidden_libs.len; i++) {
    char *lib = opts->hidden_libs.data[i];
    if (!strcmp(lib, "ALL") || !strcmp(lib, path) || !strcmp(lib, name))
      a->hidden = true;
  }
  if (a->n < 0)
    error("%s: invalid archive", path);
  a->parsed = zalloc(sizeof(ObjFile *) * (a->n ? a->n : 1));
  a->loaded = zalloc(sizeof(bool) * (a->n ? a->n : 1));
  VEC_PUSH(archives, narchives, caparchives, a);
}

static ObjFile *archive_member(Archive *a, int i) {
  if (!a->parsed[i]) {
    char *name = format("%s(%s)", a->path, a->mem[i].name);
    if (!a->mem[i].data) {   // of a thin archive
      char *file = a->mem[i].name, *slash = last_path_sep(a->path);
      if (!is_absolute_path(file) && slash)
        file = format("%.*s%s", (int)(slash + 1 - a->path), a->path, file);
      a->mem[i].data = (uint8_t *)read_file_contents(file, &a->mem[i].len);
      if (!a->mem[i].data)
        error("%s: cannot open '%s'", name, file);
    }
    a->parsed[i] = elf_read_object(name, a->mem[i].data, a->mem[i].len);
    if (!a->parsed[i])
      error("%s: not an ELF object", name);
  }
  return a->parsed[i];
}

// True if the object defines a symbol that is currently undefined.
static bool member_defines_undef(ObjFile *o) {
  for (int i = 0; i < o->nsyms; i++) {
    ObjSymbol *s = o->syms[i];
    if (s->bind == SB_LOCAL || !s->name || !(s->sec || s->is_abs) || s->is_common)
      continue;
    Sym *y = hashmap_get(&symtab, s->name);
    if (y && y->strong_undef && !y->def && !y->so_def && !y->common)
      return true;
  }
  return false;
}

// True if some archive has a member that defines `name`.
bool link_archive_has(char *name) {
  for (int a = 0; a < narchives; a++)
    for (int i = 0; i < archives[a]->n; i++) {
      ObjFile *o = archive_member(archives[a], i);
      for (int k = 0; k < o->nsyms; k++) {
        ObjSymbol *y = o->syms[k];
        if (y->bind != SB_LOCAL && y->name && !strcmp(y->name, name) && (y->sec || y->is_abs) &&
            !y->is_common)
          return true;
      }
    }
  return false;
}

// Pulls archive members that satisfy undefined symbols, to a fixed point.
void pull_archives(void) {
  bool changed = true;
  while (changed) {
    changed = false;
    for (int a = 0; a < narchives; a++) {
      Archive *ar = archives[a];
      for (int i = 0; i < ar->n; i++) {
        if (ar->loaded[i])
          continue;
        ObjFile *o = archive_member(ar, i);
        if (!member_defines_undef(o))
          continue;
        ar->loaded[i] = true;
        load_object_file(format("%s(%s)", ar->path, ar->mem[i].name), o, ar->hidden);
        changed = true;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Input parsing: files, -l, linker scripts
// ---------------------------------------------------------------------------

static void add_input_arg(char *arg, int depth, bool as_needed);
static void add_script(char *path, char *text, int depth);

static bool cur_from_lib;  // the file in add_file came from -lNAME

static void add_file(char *path, int depth, bool as_needed) {
  if (depth > 16)
    error("%s: linker script nesting too deep", path);
  size_t len = 0;
  char *contents = read_file_contents(path, &len);
  if (!contents)
    error("cannot open %s", path);
  uint8_t *d = (uint8_t *)contents;

  // Windows: a .def file names the exports of a DLL we link against (or, for
  // a DLL being built, the exports it provides).
  if (target.os == OS_WINDOWS && len > 4 && !strcmp(path + strlen(path) - 4, ".def")) {
    pe_add_def(path, contents, cur_from_lib);
    return;
  }

  if (len >= 20 && !memcmp(d, "\x7f" "ELF", 4)) {
    int type = d[16] | d[17] << 8;
    if (type == LK_ET_REL) {
      ObjFile *o = elf_read_object(path, d, len);
      if (!o)
        error("%s: invalid object file", path);
      load_object_file(path, o, false);
    } else if (type == LK_ET_DYN) {
      SharedLib *so = elf_read_shared(path, d, len);
      if (!so)
        error("%s: invalid shared library", path);
      cur_as_needed = as_needed;
      load_shared_file(path, so, elf_machine_of(d, len));
      cur_as_needed = false;
    } else {
      error("%s: unsupported ELF file type", path);
    }
    return;
  }
  if ((len >= 8 && !memcmp(d, "!<arch>\n", 8)) || ar_is_thin(d, len)) {
    add_archive(path, d, len);
    return;
  }
  if (strstr(contents, "GROUP") || strstr(contents, "INPUT(") ||
      strstr(contents, "INPUT (")) {
    add_script(path, contents, depth);
    return;
  }
  error("%s: unknown file format", path);
}

static char *find_lib(char *name) {
  if (target.os == OS_WINDOWS) {
    // libNAME.a, then NAME.def (an import list for a DLL), per directory.
    for (int i = 0; i < opts->lib_paths.len; i++) {
      char *p = format("%s/lib%s.a", opts->lib_paths.data[i], name);
      if (file_exists(p))
        return p;
      p = format("%s/%s.def", opts->lib_paths.data[i], name);
      if (file_exists(p))
        return p;
    }
    // The C and math libraries are ucrtbase.dll, and there is no separate
    // pthread or compiler-support library: such -l options are accepted.
    static const char *builtin[] = {"m", "c", "pthread", "gcc", "gcc_s", "gcc_eh", "mingw32",
                                    "mingwex", "moldname", NULL};
    for (int i = 0; builtin[i]; i++)
      if (!strcmp(name, builtin[i]))
        return NULL;
    error("cannot find -l%s", name);
  }
  for (int i = 0; i < opts->lib_paths.len; i++) {
    char *p = format("%s/lib%s.so", opts->lib_paths.data[i], name);
    if (file_exists(p))
      return p;
  }
  for (int i = 0; i < opts->lib_paths.len; i++) {
    char *p = format("%s/lib%s.a", opts->lib_paths.data[i], name);
    if (file_exists(p))
      return p;
  }
  error("cannot find -l%s", name);
}

static char *resolve_script_word(char *word, int depth) {
  if (file_exists(word))
    return word;
  for (int i = 0; i < opts->lib_paths.len; i++) {
    char *p = format("%s/%s", opts->lib_paths.data[i], word);
    if (file_exists(p))
      return p;
  }
  if (depth > 0)
    error("cannot find %s (named in linker script)", word);
  error("%s: No such file or directory", word);
}

static void add_input_arg(char *arg, int depth, bool as_needed) {
  if (startswith(arg, "-l")) {
    char *path = find_lib(arg + 2);
    if (!path)
      return;
    cur_from_lib = true;
    add_file(path, depth, as_needed);
    cur_from_lib = false;
    return;
  }
  add_file(resolve_script_word(arg, depth), depth, as_needed);
}

// Splits a linker script into words, dropping /* */ comments.
static StringArray script_tokens(char *text) {
  StringArray toks = {0};
  char *p = text;
  while (*p) {
    if (startswith(p, "/*")) {
      char *e = strstr(p + 2, "*/");
      p = e ? e + 2 : p + strlen(p);
      continue;
    }
    if (isspace((unsigned char)*p) || *p == ',') {
      p++;
      continue;
    }
    if (*p == '(' || *p == ')') {
      strarray_push(&toks, xstrndup(p, 1));
      p++;
      continue;
    }
    char *s = p;
    while (*p && !isspace((unsigned char)*p) && *p != '(' && *p != ')' && *p != ',')
      p++;
    strarray_push(&toks, xstrndup(s, p - s));
  }
  return toks;
}

// Processes the words of a GROUP/INPUT/AS_NEEDED list starting after '('.
static int script_group(StringArray *t, int i, int depth, bool as_needed) {
  while (i < t->len && strcmp(t->data[i], ")")) {
    char *w = t->data[i];
    if (!strcmp(w, "AS_NEEDED") && i + 1 < t->len && !strcmp(t->data[i + 1], "(")) {
      i = script_group(t, i + 2, depth, true);
      i++;
      continue;
    }
    add_input_arg(w, depth + 1, as_needed);
    i++;
  }
  return i;
}

static void add_script(char *path, char *text, int depth) {
  StringArray t = script_tokens(text);
  for (int i = 0; i < t.len; i++) {
    char *w = t.data[i];
    if ((!strcmp(w, "GROUP") || !strcmp(w, "INPUT") || !strcmp(w, "AS_NEEDED")) &&
        i + 1 < t.len && !strcmp(t.data[i + 1], "(")) {
      i = script_group(&t, i + 2, depth, !strcmp(w, "AS_NEEDED"));
      continue;
    }
    if (i + 1 < t.len && !strcmp(t.data[i + 1], "(")) {
      // other commands such as OUTPUT_FORMAT(...): skip to ')'
      while (i < t.len && strcmp(t.data[i], ")"))
        i++;
    }
  }
  (void)path;
}

// ---------------------------------------------------------------------------
// Version script: "global:" / "local:" patterns decide which defined symbols
// are exported. Exact names take precedence over wildcards; a name matching no
// pattern is exported. Version node names and extern "C" blocks are accepted.
// ---------------------------------------------------------------------------

typedef struct {
  char *pat;
  bool global;   // true: "global:" (export), false: "local:" (hide)
  bool wild;     // pattern has *, ? or [
} VsRule;

static VsRule *vs_rules;
static int nvs_rules, capvs_rules;

// Splits a version script into words; comments are dropped, quoted words
// lose their quotes ("C++" becomes C++).
static StringArray vs_tokens(char *text) {
  StringArray t = {0};
  char *p = text;
  while (*p) {
    if (startswith(p, "/*")) {
      char *e = strstr(p + 2, "*/");
      p = e ? e + 2 : p + strlen(p);
    } else if (*p == '#') {
      while (*p && *p != '\n')
        p++;
    } else if (isspace((unsigned char)*p)) {
      p++;
    } else if (strchr("{};:", *p)) {
      strarray_push(&t, xstrndup(p, 1));
      p++;
    } else if (*p == '"') {
      char *e = strchr(p + 1, '"');
      size_t n = e ? (size_t)(e - p - 1) : strlen(p + 1);
      strarray_push(&t, xstrndup(p + 1, n));
      p = e ? e + 1 : p + strlen(p);
    } else {
      char *s = p;
      while (*p && !isspace((unsigned char)*p) && !strchr("{};:\"", *p))
        p++;
      strarray_push(&t, xstrndup(s, p - s));
    }
  }
  return t;
}

static void vs_add_rule(char *pat, bool global) {
  VsRule r = {pat, global, strpbrk(pat, "*?[") != NULL};
  VEC_PUSH(vs_rules, nvs_rules, capvs_rules, r);
}

// Parses the entries of one version node (or of an extern block) starting at
// t[i], up to and including the closing '}'. Returns the index after it.
// Entries without a label are global.
static int vs_body(StringArray *t, int i, bool global) {
  while (i < t->len && strcmp(t->data[i], "}")) {
    char *w = t->data[i];
    if (!strcmp(w, ";")) {
      i++;
      continue;
    }
    if (i + 1 < t->len && !strcmp(t->data[i + 1], ":") &&
        (!strcmp(w, "global") || !strcmp(w, "local"))) {
      global = !strcmp(w, "global");
      i += 2;
      continue;
    }
    if (!strcmp(w, "extern") || !strcmp(w, "{")) {
      // extern "C" { ... }: the language name is ignored
      while (i < t->len && strcmp(t->data[i], "{"))
        i++;
      if (i >= t->len)
        break;
      i = vs_body(t, i + 1, global);
      continue;
    }
    vs_add_rule(w, global);
    i++;
  }
  return i < t->len ? i + 1 : i;
}

static void parse_version_script(char *path) {
  size_t len = 0;
  char *text = read_file_contents(path, &len);
  if (!text)
    error("cannot open version script %s", path);
  StringArray t = vs_tokens(text);
  int i = 0;
  while (i < t.len) {
    // A node is [name [: parent]] { body } [;]; the names are not needed.
    if (strcmp(t.data[i], "{")) {
      i++;
      continue;
    }
    i = vs_body(&t, i + 1, true);
  }
}

// 1 = exported by a "global:" rule, 0 = hidden by a "local:" rule,
// -1 = no rule matches (the default applies).
static int vs_lookup(char *name) {
  for (int i = 0; i < nvs_rules; i++)
    if (!vs_rules[i].wild && !strcmp(vs_rules[i].pat, name))
      return vs_rules[i].global;
  for (int i = 0; i < nvs_rules; i++)
    if (vs_rules[i].wild && vs_rules[i].global && glob_match(vs_rules[i].pat, name))
      return 1;
  for (int i = 0; i < nvs_rules; i++)
    if (vs_rules[i].wild && !vs_rules[i].global && glob_match(vs_rules[i].pat, name))
      return 0;
  return -1;
}

static bool version_hidden(char *name) { return vs_lookup(name) == 0; }

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Symbol definitions that the linker creates
// ---------------------------------------------------------------------------

// Allocates common symbols in one synthetic .bss input section.
void alloc_commons(void) {
  ObjSection *bss = zalloc(sizeof(ObjSection));
  bss->name = ".bss";
  bss->kind = SEC_NOBITS;
  bss->flags = SECF_WRITE | SECF_ALLOC;
  bss->align = 1;
  ISec *is = zalloc(sizeof(ISec));
  is->sec = bss;
  is->alive = true;
  bss->link_data = is;
  uint64_t off = 0;
  bool any = false;
  for (int i = 0; i < nallsyms; i++) {
    Sym *y = allsyms[i];
    if (y->local || !y->common || y->def)
      continue;
    uint64_t al = y->calign > 1 ? y->calign : 1;
    if (al > bss->align)
      bss->align = al;
    off = align_to(off, al);
    ObjSymbol *cs = zalloc(sizeof(ObjSymbol));
    cs->name = y->name;
    cs->sec = bss;
    cs->value = off;
    cs->size = y->csize;
    cs->bind = SB_GLOBAL;
    cs->type = ST_OBJECT;
    cs->vis = SV_DEFAULT;
    y->def = cs;
    y->def_file = NULL;
    y->common = false;
    off += y->csize;
    any = true;
  }
  bss->size = off;
  if (any)
    add_isec(is);
}

// __dso_handle is defined here (hidden, in .data) when referenced.
void define_dso_handle(void) {
  Sym *y = hashmap_get(&symtab, "__dso_handle");
  if (!y || !y->undef || y->def || y->common || y->so_def)
    return;
  ObjSection *ds = zalloc(sizeof(ObjSection));
  ds->name = ".data";
  ds->kind = SEC_PROGBITS;
  ds->flags = SECF_WRITE | SECF_ALLOC;
  ds->align = 8;
  buf_zero(&ds->data, 8);
  ISec *is = zalloc(sizeof(ISec));
  is->sec = ds;
  is->alive = true;
  ds->link_data = is;
  add_isec(is);
  ObjSymbol *cs = zalloc(sizeof(ObjSymbol));
  cs->name = y->name;
  cs->sec = ds;
  cs->size = 8;
  cs->bind = SB_GLOBAL;
  cs->type = ST_OBJECT;
  cs->vis = SV_HIDDEN;
  y->def = cs;
  y->def_file = NULL;
  y->in_vis = SV_HIDDEN;
}

// ---------------------------------------------------------------------------
// Output sections
// ---------------------------------------------------------------------------

// Ordering of output sections; also determines segment membership.
static const struct {
  char *name;
  int rank;
} known_ranks[] = {
    {".interp", 0},      {".hash", 1},        {".gnu.hash", 2},   {".dynsym", 3},
    {".dynstr", 4},      {".rela.dyn", 5},    {".rela.plt", 6},   {".rodata", 7},
    {".eh_frame_hdr", 8}, {".eh_frame", 8},   {".init", 10},       {".plt", 11},       {".text", 12},
    {".fini", 14},       {".tdata", 20},      {".tbss", 21},      {".init_array", 22},
    {".fini_array", 23}, {".data.rel.ro", 24}, {".dynamic", 25},   {".got", 26},
    {".got.plt", 27},    {".data", 28},       {".bss", 30},
};

static int rank_of(char *name, ObjSection *s) {
  for (unsigned i = 0; i < sizeof(known_ranks) / sizeof(known_ranks[0]); i++)
    if (!strcmp(known_ranks[i].name, name))
      return known_ranks[i].rank;
  if (s && (s->flags & SECF_EXEC))
    return 13;
  if (s && (s->flags & SECF_WRITE))
    return s->kind == SEC_NOBITS ? 31 : 29;
  return 9;
}

static OSec *os_find(char *name) {
  for (int i = 0; i < nosecs; i++)
    if (!strcmp(osecs[i]->name, name))
      return osecs[i];
  return NULL;
}

static OSec *os_new(char *name, int rank, uint64_t flags, uint32_t type) {
  OSec *os = zalloc(sizeof(OSec));
  os->name = name;
  os->rank = rank;
  os->seg = rank < 10 ? 0 : rank < 20 ? 1 : rank <= 26 ? LK_SEG_RELRO : LK_SEG_RW;
  os->align = 1;
  os->flags = LK_SHF_ALLOC | flags;
  if (os->seg == 1)
    os->flags |= LK_SHF_EXEC;
  if (os->seg >= LK_SEG_RELRO)
    os->flags |= LK_SHF_WRITE;
  os->type = type;
  os->nobits = type == LK_SHT_NOBITS;
  os->tls_nobits = os->nobits && !strcmp(name, ".tbss");
  if (!strcmp(name, ".tdata") || !strcmp(name, ".tbss"))
    os->flags |= LK_SHF_TLS;
  VEC_PUSH(osecs, nosecs, caposecs, os);
  return os;
}

static char *out_name_of(ObjSection *s) {
  static const char *pfx[] = {".text",         ".rodata",    ".data.rel.ro", ".data",
                              ".bss",          ".tdata",     ".tbss",        ".init_array",
                              ".fini_array",   ".init",      ".fini",        ".gcc_except_table",
                              NULL};
  for (int i = 0; pfx[i]; i++)
    if (name_matches(s->name, pfx[i]))
      return (char *)pfx[i];
  if (s->kind == SEC_INIT_ARRAY)
    return ".init_array";
  if (s->kind == SEC_FINI_ARRAY)
    return ".fini_array";
  return s->name;
}

// Assigns every alive input section to an output section, by name.
static void collect_output_sections(void) {
  for (int i = 0; i < nisecs; i++) {
    ISec *is = isecs[i];
    char *oname = out_name_of(is->sec);
    OSec *os = os_find(oname);
    if (!os) {
      int rank = rank_of(oname, is->sec);
      uint32_t type;
      if (!strcmp(oname, ".init_array") || is->sec->kind == SEC_INIT_ARRAY)
        type = LK_SHT_INIT_ARRAY;
      else if (!strcmp(oname, ".fini_array") || is->sec->kind == SEC_FINI_ARRAY)
        type = LK_SHT_FINI_ARRAY;
      else if (is->sec->kind == SEC_NOBITS)
        type = LK_SHT_NOBITS;
      else
        type = LK_SHT_PROGBITS;
      uint64_t flags = (is->sec->flags & SECF_TLS) ? LK_SHF_TLS : 0;
      os = os_new(oname, rank, flags, type);
    }
    is->out = os;
    VEC_PUSH(os->isecs, os->nisecs, os->capisecs, is);
  }
}

// ---------------------------------------------------------------------------
// Linker-defined symbols
// ---------------------------------------------------------------------------

static void set_linker_syms(void) {
  for (int i = 0; i < nallsyms; i++) {
    Sym *y = allsyms[i];
    if (y->local || y->def || y->common || y->so_def || !y->undef)
      continue;
    char *n = y->name;
    if (!strcmp(n, "_GLOBAL_OFFSET_TABLE_"))
      y->lkind = LK_GOTPLT;
    else if (!strcmp(n, "_DYNAMIC"))
      y->lkind = LK_DYNAMIC;
    else if (!strcmp(n, "__ehdr_start"))
      y->lkind = LK_EHDR;
    else if (!strcmp(n, "_end") || !strcmp(n, "end"))
      y->lkind = LK_END;
    else if (!strcmp(n, "_edata") || !strcmp(n, "edata"))
      y->lkind = LK_EDATA;
    else if (!strcmp(n, "__bss_start"))
      y->lkind = LK_BSS;
    else if (!strcmp(n, "_etext") || !strcmp(n, "etext") || !strcmp(n, "__etext"))
      y->lkind = LK_ETEXT;
    else if (startswith(n, "__start_") && os_find(n + 8)) {
      y->lkind = LK_SEC_START;
      y->lsec = n + 8;
    } else if (startswith(n, "__stop_") && os_find(n + 7)) {
      y->lkind = LK_SEC_STOP;
      y->lsec = n + 7;
    } else if (!strcmp(n, "__init_array_start") || !strcmp(n, "__preinit_array_start")) {
      y->lkind = LK_SEC_START;
      y->lsec = strstr(n, "preinit") ? ".preinit_array" : ".init_array";
    } else if (!strcmp(n, "__init_array_end") || !strcmp(n, "__preinit_array_end")) {
      y->lkind = LK_SEC_STOP;
      y->lsec = strstr(n, "preinit") ? ".preinit_array" : ".init_array";
    } else if (!strcmp(n, "__fini_array_start")) {
      y->lkind = LK_SEC_START;
      y->lsec = ".fini_array";
    } else if (!strcmp(n, "__fini_array_end")) {
      y->lkind = LK_SEC_STOP;
      y->lsec = ".fini_array";
    }
  }
}

// ---------------------------------------------------------------------------
// Export and preemption decisions
// ---------------------------------------------------------------------------

static void compute_preempt(void) {
  for (int i = 0; i < nfiles; i++)
    for (int k = 0; files[i]->so && k < files[i]->so->undefined.len; k++) {
      Sym *y = hashmap_get(&symtab, files[i]->so->undefined.data[k]);
      if (y)
        y->so_undef = true;
    }
  for (int i = 0; i < nallsyms; i++) {
    Sym *y = allsyms[i];
    if (y->local)
      continue;
    if (y->def || y->common) {
      y->vis = y->in_vis;
      bool abs = y->def && y->def->is_abs;
      bool hidden = version_hidden(y->name);
      y->exported = !abs && !hidden && (y->vis == SV_DEFAULT || y->vis == SV_PROTECTED) &&
                    (is_shared || opts->export_dynamic || y->so_def || y->so_undef);
      y->preempt = is_shared && y->vis == SV_DEFAULT && !opts->bsymbolic && y->exported;
    } else if (y->lkind) {
      y->preempt = false;
    } else {
      y->preempt = y->so_def != NULL || is_shared;
    }
  }
}

// ---------------------------------------------------------------------------
// GOT / PLT / dynamic relocation allocation (done by scanning relocations)
// ---------------------------------------------------------------------------

static DynRel *dynrels;      // .rela.dyn
static int ndynrels, capdynrels;
static DynRel *pltrels;      // .rela.plt
static int npltrels, cappltrels;
static Sym **plt_syms;
static int nplt, capplt;
static GotEnt *gotents;
static int ngotents, capgotents;
static uint64_t got_size;
static int tlsld_off = -1;

static void add_dyn(int type, int mode, int place, ISec *is, uint64_t off, Sym *y,
                    int64_t addend) {
  DynRel d = {type, mode, place, is, off, y, addend};
  if (type == DR_JUMP_SLOT)
    VEC_PUSH(pltrels, npltrels, cappltrels, d);
  else
    VEC_PUSH(dynrels, ndynrels, capdynrels, d);
}

static uint64_t got_alloc(int size) {
  uint64_t off = got_size;
  got_size += size;
  return off;
}

static bool is_absolute(Sym *y) { return y->def && y->def->is_abs; }

static bool is_undefined(Sym *y) {
  return !(y->def || y->common || y->so_def || y->lkind);
}

// Address-valued symbols (not undefined, not absolute).
static bool is_address(Sym *y) {
  return !is_absolute(y) && (y->def || y->common || y->lkind);
}

static void alloc_got(Sym *y) {
  if (y->gotoff[GK_GOT] >= 0)
    return;
  uint64_t off = got_alloc(8);
  y->gotoff[GK_GOT] = off;
  GotEnt g = {off, y};
  VEC_PUSH(gotents, ngotents, capgotents, g);
  if (y->preempt)
    add_dyn(DR_GLOB_DAT, SM_SYMIDX, PL_GOT, NULL, off, y, 0);
  else if (is_address(y))
    add_dyn(DR_RELATIVE, SM_ADDR, PL_GOT, NULL, off, y, 0);
}

static void alloc_tlsgd(Sym *y) {
  if (y->gotoff[GK_TLSGD] >= 0)
    return;
  uint64_t off = got_alloc(16);
  y->gotoff[GK_TLSGD] = off;
  if (y->preempt) {
    add_dyn(DR_DTPMOD64, SM_SYMIDX, PL_GOT, NULL, off, y, 0);
    add_dyn(DR_DTPOFF64, SM_SYMIDX, PL_GOT, NULL, off + 8, y, 0);
  } else {
    add_dyn(DR_DTPMOD64, SM_ZERO, PL_GOT, NULL, off, NULL, 0);
    add_dyn(DR_DTPOFF64, SM_TLSOFF, PL_GOT, NULL, off + 8, y, 0);
  }
}

static void alloc_tlsld(void) {
  if (tlsld_off >= 0)
    return;
  tlsld_off = got_alloc(16);
  add_dyn(DR_DTPMOD64, SM_ZERO, PL_GOT, NULL, tlsld_off, NULL, 0);
}

static void alloc_gottp(Sym *y) {
  if (y->gotoff[GK_GOTTP] >= 0)
    return;
  uint64_t off = got_alloc(8);
  y->gotoff[GK_GOTTP] = off;
  if (y->preempt)
    add_dyn(DR_TPOFF64, SM_SYMIDX, PL_GOT, NULL, off, y, 0);
  else
    add_dyn(DR_TPOFF64, SM_TLSOFF, PL_GOT, NULL, off, y, 0);
}

static void alloc_tlsdesc(Sym *y) {
  if (y->gotoff[GK_TLSDESC] >= 0)
    return;
  uint64_t off = got_alloc(16);
  y->gotoff[GK_TLSDESC] = off;
  if (y->preempt)
    add_dyn(DR_TLSDESC, SM_SYMIDX, PL_GOT, NULL, off, y, 0);
  else
    add_dyn(DR_TLSDESC, SM_TLSOFF, PL_GOT, NULL, off, y, 0);
}

static void alloc_plt(Sym *y) {
  if (y->plt_idx >= 0)
    return;
  y->plt_idx = nplt;
  VEC_PUSH(plt_syms, nplt, capplt, y);
  add_dyn(DR_JUMP_SLOT, SM_SYMIDX, PL_GOTPLT, NULL, 8 * (3 + y->plt_idx), y, 0);
}

static void error_textrel(ISec *is, ObjReloc *r, Sym *y) {
  error("%s: relocation type %d against '%s' in read-only section '%s' cannot be "
        "used in a shared object or PIE; recompile with -fPIC",
        is->file ? is->file->name : "<linker>", r->type, y->name, is->sec->name);
}

static void error_pic(ISec *is, ObjReloc *r, Sym *y) {
  error("%s: relocation type %d against '%s' cannot be used when making a "
        "position-independent output; recompile with -fPIC",
        is->file ? is->file->name : "<linker>", r->type, y->name);
}

// R_*_64 / ABS64 in a data section: a dynamic relocation, or nothing.
static void scan_abs64(ISec *is, ObjReloc *r, Sym *y) {
  bool writable = is->sec->flags & SECF_WRITE;
  if (is_absolute(y) || (is_undefined(y) && !y->preempt))
    return;
  if (!writable)
    error_textrel(is, r, y);
  if (y->preempt)
    add_dyn(DR_ABS64, SM_SYMIDX, PL_ISEC, is, r->offset, y, r->addend);
  else
    add_dyn(DR_RELATIVE, SM_ADDR, PL_ISEC, is, r->offset, y, r->addend);
}

// The load, store and movz relocations of the local-exec TLS model.
static bool is_tprel_field(int t) {
  return (t >= LK_R_AARCH64_TLSLE_MOVW_TPREL_G2 && t <= LK_R_AARCH64_TLSLE_MOVW_TPREL_G0_NC) ||
         (t >= LK_R_AARCH64_TLSLE_LDST8_TPREL_LO12 && t <= LK_R_AARCH64_TLSLE_LDST64_TPREL_LO12_NC) ||
         t == LK_R_AARCH64_TLSLE_LDST128_TPREL_LO12 || t == LK_R_AARCH64_TLSLE_LDST128_TPREL_LO12_NC;
}

static void scan_reloc(LFile *f, ISec *is, ObjReloc *r) {
  if (r->type == R_X86_64_NONE || !r->sym)   // ld -r leaves some, without a symbol
    return;
  Sym *y = r->sym->link_data;
  if (!y)
    y = bind_symbol(f, r->sym);
  y->referenced = true;
  // IRELATIVE/IFUNC resolution is not implemented: linking one would silently
  // treat the resolver as the function.
  if (y->def && y->def->type == ST_GNU_IFUNC)
    error("%s: GNU IFUNC symbol '%s' is not supported", y->def_file ? y->def_file->name : f->name,
          y->name);
  bool exec = is->sec->flags & SECF_EXEC;
  // Local symbols that are undefined here belong to discarded COMDAT groups
  // and resolve to 0.
  if (is_undefined(y) && !y->local && r->sym->bind != SB_WEAK &&
      (!is_shared || opts->no_undefined))
    error("%s: undefined reference to '%s'", f->name, y->name);

  switch (r->type) {
  case R_X86_64_64:
  case R_AARCH64_ABS64:
    scan_abs64(is, r, y);
    break;
  case R_X86_64_PC32:
  case R_X86_64_PC64:
  case R_AARCH64_PREL32:
  case R_AARCH64_PREL64:
    if (y->preempt) {
      if (exec && (y->def == NULL || (y->def && y->def->type == ST_FUNC)))
        alloc_plt(y);   // a call-like reference from code
      else
        error_pic(is, r, y);
    }
    break;
  case R_AARCH64_ADR_PREL_PG_HI21:
  case LK_R_AARCH64_ADR_PREL_PG_HI21_NC:
  case LK_R_AARCH64_ADR_PREL_LO21:
  case LK_R_AARCH64_LD_PREL_LO19:
    if (y->preempt)
      error_pic(is, r, y);
    break;
  case R_X86_64_PLT32:
  case R_AARCH64_CALL26:
  case R_AARCH64_JUMP26:
  case R_AARCH64_CONDBR19:
  case LK_R_AARCH64_TSTBR14:
    // Undefined (weak) targets get a PLT entry too: the loader fills its
    // JUMP_SLOT with 0 when nothing defines the symbol.
    if (y->preempt || is_undefined(y))
      alloc_plt(y);
    break;
  case R_X86_64_GOTPCREL:
  case R_X86_64_GOTPCRELX:
  case R_X86_64_REX_GOTPCRELX:
  case R_X86_64_GOT32:
  case R_AARCH64_ADR_GOT_PAGE:
  case R_AARCH64_LD64_GOT_LO12_NC:
  case LK_R_AARCH64_GOT_LD_PREL19:
  case LK_R_AARCH64_LD64_GOTPAGE_LO15:
    alloc_got(y);
    break;
  case R_X86_64_TLSGD:
    alloc_tlsgd(y);
    break;
  case R_X86_64_TLSLD:
    alloc_tlsld();
    break;
  case R_X86_64_GOTTPOFF:
    alloc_gottp(y);
    break;
  case R_AARCH64_TLSDESC_ADR_PAGE21:
  case R_AARCH64_TLSDESC_LD64_LO12:
  case R_AARCH64_TLSDESC_ADD_LO12:
    alloc_tlsdesc(y);
    break;
  case LK_R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21:
  case LK_R_AARCH64_TLSIE_LD64_GOTTPREL_LO12_NC:
    alloc_gottp(y);
    break;
  case LK_R_AARCH64_TLSLE_ADD_TPREL_HI12:
  case LK_R_AARCH64_TLSLE_ADD_TPREL_LO12:
  case LK_R_AARCH64_TLSLE_ADD_TPREL_LO12_NC:
  tpoff:
    if (is_shared)
      error("%s: local-exec TLS relocation type %d against '%s' cannot be used in a "
            "shared object; use -ftls-model=global-dynamic or initial-exec",
            f->name, r->type, y->name);
    break;
  case R_X86_64_TPOFF32:
    if (is_shared)
      error("%s: relocation R_X86_64_TPOFF32 cannot be used in a shared object; "
            "recompile with -fPIC",
            f->name);
    break;
  case R_X86_64_32:
  case R_X86_64_32S:
  case R_X86_64_16:
  case R_X86_64_PC16:
  case R_X86_64_8:
  case R_X86_64_PC8:
  case R_AARCH64_ABS32:
  case R_AARCH64_ABS16:
    error("%s: relocation type %d against '%s' cannot be used when making a "
          "position-independent output; recompile with -fPIC",
          f->name, r->type, y->name);
  default:
    // Only assembly files have these.
    if (is_arm && is_tprel_field(r->type))
      goto tpoff;
    if (is_arm && r->type >= LK_R_AARCH64_MOVW_UABS_G0 && r->type <= LK_R_AARCH64_MOVW_SABS_G2)
      error("%s: the address of '%s' in movz or movk instructions (relocation type %d) cannot be used when "
            "making a position-independent output", f->name, y->name, r->type);
    break;
  }
}

static void scan_relocations(void) {
  for (int i = 0; i < nfiles; i++) {
    LFile *f = files[i];
    if (!f->obj)
      continue;
    for (int j = 0; j < f->obj->nsecs; j++) {
      ObjSection *s = f->obj->secs[j];
      ISec *is = s->link_data;
      if (!is || !is->alive || !is->out)
        continue;
      for (int k = 0; k < s->nrelocs; k++) {
        ObjReloc *r = &s->relocs[k];
        if (!r->sym)
          continue;
        scan_reloc(f, is, r);
      }
    }
  }
  for (int k = 0; eh_frame && k < eh_frame->sec->nrelocs; k++)
    scan_reloc(eh_frame->file, eh_frame, &eh_frame->sec->relocs[k]);
}

// ---------------------------------------------------------------------------
// Dynamic symbols, hashes and DT_NEEDED
// ---------------------------------------------------------------------------

static ByteBuf dynstr;
static HashMap dynstr_map;
static Sym **dynsyms;        // index = dynidx (index 0 = NULL)
static int ndynsyms;
static int nexports, nimports;
static Sym **exports;
static uint32_t nbucket_sysv, nbucket_gnu;

static uint32_t dynstr_add(char *s) {
  void *v = hashmap_get(&dynstr_map, s);
  if (v)
    return (uint32_t)(uintptr_t)v;
  uint32_t off = dynstr.len;
  buf_write(&dynstr, s, strlen(s) + 1);
  hashmap_put(&dynstr_map, s, (void *)(uintptr_t)off);
  return off;
}

static uint32_t elf_hash_of(char *s) {
  uint32_t h = 0, g;
  for (; *s; s++) {
    h = (h << 4) + (uint8_t)*s;
    if ((g = h & 0xf0000000))
      h ^= g >> 24;
    h &= ~g;
  }
  return h;
}

static uint32_t gnu_hash_of(char *s) {
  uint32_t h = 5381;
  for (; *s; s++)
    h = h * 33 + (uint8_t)*s;
  return h;
}

static int cmp_export_bucket(const void *a, const void *b) {
  const Sym *x = *(Sym *const *)a, *y = *(Sym *const *)b;
  uint32_t bx = x->gh % nbucket_gnu, by = y->gh % nbucket_gnu;
  return bx < by ? -1 : bx > by;
}

// Builds the dynamic symbol table and hash inputs; sets dynidx.
static void build_dynsym(void) {
  hashmap_put(&dynstr_map, "", (void *)0);
  buf_u8(&dynstr, 0);

  Sym **imp = zalloc(sizeof(Sym *) * (nallsyms + 1));
  Sym **exp = zalloc(sizeof(Sym *) * (nallsyms + 1));
  for (int i = 0; i < nallsyms; i++) {
    Sym *y = allsyms[i];
    if (y->local)
      continue;
    if (y->def || y->common) {
      if (y->exported)
        exp[nexports++] = y;
    } else if (!y->lkind && y->referenced &&
               (y->so_def || is_shared || y->plt_idx >= 0)) {
      y->imported = true;
      imp[nimports++] = y;
    }
  }
  nbucket_gnu = nexports / 2 + 1;
  nbucket_sysv = (nimports + nexports + 2) / 2;
  if (nbucket_sysv < 1)
    nbucket_sysv = 1;
  for (int i = 0; i < nexports; i++) {
    exp[i]->gh = gnu_hash_of(exp[i]->name);
  }
  qsort(exp, nexports, sizeof(Sym *), cmp_export_bucket);
  exports = exp;

  ndynsyms = 1 + nimports + nexports;
  dynsyms = zalloc(sizeof(Sym *) * ndynsyms);
  int idx = 1;
  for (int i = 0; i < nimports; i++) {
    imp[i]->dynidx = idx;
    dynsyms[idx++] = imp[i];
  }
  for (int i = 0; i < nexports; i++) {
    exp[i]->dynidx = idx;
    dynsyms[idx++] = exp[i];
  }
  for (int i = 0; i < ndynsyms; i++) {
    Sym *y = dynsyms[i];
    if (!y)
      continue;
    y->dyn_name = dynstr_add(y->name);
    y->sh = elf_hash_of(y->name);
  }
}

// Returns the ELF symbol type for a dynamic symbol.
static int elf_stt_of(Sym *y) {
  int t = y->def ? y->def->type : (y->common ? ST_OBJECT : y->ref_type);
  switch (t) {
  case ST_OBJECT: return LK_STT_OBJECT;
  case ST_FUNC: return LK_STT_FUNC;
  case ST_TLS: return LK_STT_TLS;
  case ST_SECTION: return LK_STT_SECTION;
  case ST_FILE: return LK_STT_FILE;
  default: return LK_STT_NOTYPE;
  }
}

// Marks the shared libraries that provide referenced symbols.
static void mark_needed_libs(void) {
  for (int i = 0; i < ndynsyms; i++) {
    Sym *y = dynsyms[i];
    if (y && y->imported && y->so_def)
      y->so_def->used = true;
  }
}

// ---------------------------------------------------------------------------
// Output sections for the linker's own data, and .dynamic contents
// ---------------------------------------------------------------------------

static char *interp_path(void) {
  if (opts->dynamic_linker)
    return opts->dynamic_linker;
  if (target.os == OS_ANDROID)
    return "/system/bin/linker64";
  return is_arm ? "/lib/ld-linux-aarch64.so.1" : "/lib64/ld-linux-x86-64.so.2";
}

static OSec *os_ehhdr, *os_plt, *os_got, *os_gotplt, *os_dynamic, *os_dynsym, *os_dynstr;
static OSec *os_hash, *os_gnuhash, *os_reladyn, *os_relplt, *os_interp;
static DynEnt *dynents;
static int ndynents, capdynents;

static void add_dynent(int64_t tag, int kind, OSec *os, uint64_t val) {
  DynEnt e = {tag, kind, os, val};
  VEC_PUSH(dynents, ndynents, capdynents, e);
}

static OSec *os_internal(char *name, uint32_t type, uint64_t flags, uint64_t align,
                         uint64_t entsize) {
  OSec *os = os_new(name, rank_of(name, NULL), flags, type);
  os->internal = true;
  os->align = align;
  os->entsize = entsize;
  return os;
}

static uint64_t plt_header_size(void) { return is_arm ? 32 : 16; }
static uint64_t plt_entry_size(void) { return 16; }

// Creates the internal output sections and records their sizes.
static void create_internal_sections(void) {
  if (is_shared == false)
    os_interp = os_internal(".interp", LK_SHT_PROGBITS, 0, 1, 0);
  os_hash = os_internal(".hash", LK_SHT_HASH, 0, 4, 4);
  os_gnuhash = os_internal(".gnu.hash", LK_SHT_GNU_HASH, 0, 8, 0);
  os_dynsym = os_internal(".dynsym", LK_SHT_DYNSYM, 0, 8, 24);
  os_dynstr = os_internal(".dynstr", LK_SHT_STRTAB, 0, 1, 0);
  if (ndynrels)
    os_reladyn = os_internal(".rela.dyn", LK_SHT_RELA, 0, 8, 24);
  if (npltrels) {
    os_relplt = os_internal(".rela.plt", LK_SHT_RELA, LK_SHF_INFO_LINK, 8, 24);
    os_plt = os_internal(".plt", LK_SHT_PROGBITS, LK_SHF_EXEC, 16, 0);
  }
  if (eh_frame)
    os_ehhdr = os_internal(".eh_frame_hdr", LK_SHT_PROGBITS, 0, 4, 0);
  if (got_size)
    os_got = os_internal(".got", LK_SHT_PROGBITS, LK_SHF_WRITE, 8, 8);
  os_gotplt = os_internal(".got.plt", LK_SHT_PROGBITS, LK_SHF_WRITE, 8, 8);
  os_dynamic = os_internal(".dynamic", LK_SHT_DYNAMIC, LK_SHF_WRITE, 8, 16);
}

static void set_internal_sizes(void) {
  if (os_interp)
    os_interp->size = strlen(interp_str) + 1;
  os_hash->size = 4 * (2 + nbucket_sysv + ndynsyms);
  os_gnuhash->size = 16 + 8 * 1 + 4 * nbucket_gnu + 4 * nexports;
  os_dynsym->size = 24 * ndynsyms;
  os_dynstr->size = dynstr.len;
  if (os_reladyn)
    os_reladyn->size = 24 * ndynrels;
  if (os_relplt)
    os_relplt->size = 24 * npltrels;
  if (os_plt)
    os_plt->size = plt_header_size() + plt_entry_size() * nplt;
  if (os_ehhdr) {
    os_ehhdr->size = eh_frame_hdr_size();
    buf_zero(&os_ehhdr->buf, os_ehhdr->size);   // written at the end
  }
  if (os_got)
    os_got->size = got_size;
  os_gotplt->size = 8 * (3 + nplt);
  os_dynamic->size = 16 * ndynents;
}

// Builds the list of .dynamic entries (values resolved after layout).
static char *base_name_of(char *path) {
  char *p = last_path_sep(path);
  return p ? p + 1 : path;
}

static void build_dynamic(void) {
  // DT_NEEDED, once also for a library that was given twice
  for (int i = 0; i < nfiles; i++) {
    LFile *f = files[i];
    if (!f->so || (f->as_needed && !f->used))
      continue;
    bool seen = false;
    for (int j = 0; j < i && !seen; j++)
      seen = files[j]->so && (!files[j]->as_needed || files[j]->used) && !strcmp(files[j]->so->soname, f->so->soname);
    if (!seen)
      add_dynent(LK_DT_NEEDED, DE_VAL, NULL, dynstr_add(f->so->soname));
  }
  if (opts->soname || is_shared)
    add_dynent(LK_DT_SONAME, DE_VAL, NULL,
               dynstr_add(opts->soname ? opts->soname : base_name_of(opts->output)));
  if (opts->rpaths.len) {
    char *joined = opts->rpaths.data[0];
    for (int i = 1; i < opts->rpaths.len; i++)
      joined = format("%s:%s", joined, opts->rpaths.data[i]);
    add_dynent(LK_DT_RUNPATH, DE_VAL, NULL, dynstr_add(joined));
  }
  add_dynent(LK_DT_HASH, DE_ADDR, os_hash, 0);
  add_dynent(LK_DT_GNU_HASH, DE_ADDR, os_gnuhash, 0);
  add_dynent(LK_DT_STRTAB, DE_ADDR, os_dynstr, 0);
  add_dynent(LK_DT_SYMTAB, DE_ADDR, os_dynsym, 0);
  add_dynent(LK_DT_STRSZ, DE_SIZE, os_dynstr, 0);
  add_dynent(LK_DT_SYMENT, DE_VAL, NULL, 24);
  if (ndynrels) {
    add_dynent(LK_DT_RELA, DE_ADDR, os_reladyn, 0);
    add_dynent(LK_DT_RELASZ, DE_SIZE, os_reladyn, 0);
    add_dynent(LK_DT_RELAENT, DE_VAL, NULL, 24);
    int nrel = 0;
    for (int i = 0; i < ndynrels; i++)
      if (dynrels[i].type == DR_RELATIVE)
        nrel++;
    add_dynent(LK_DT_RELACOUNT, DE_VAL, NULL, nrel);
  }
  if (npltrels) {
    add_dynent(LK_DT_JMPREL, DE_ADDR, os_relplt, 0);
    add_dynent(LK_DT_PLTRELSZ, DE_SIZE, os_relplt, 0);
    add_dynent(LK_DT_PLTREL, DE_VAL, NULL, LK_DT_RELA);
  }
  add_dynent(LK_DT_PLTGOT, DE_ADDR, os_gotplt, 0);
  if (opts->bsymbolic)
    add_dynent(LK_DT_FLAGS, DE_VAL, NULL, LK_DF_SYMBOLIC);
  if (!is_shared)
    add_dynent(LK_DT_FLAGS_1, DE_VAL, NULL, LK_DF_1_PIE);
  if (!is_shared)
    add_dynent(LK_DT_DEBUG, DE_VAL, NULL, 0);
  OSec *os = os_find(".init");
  if (os)
    add_dynent(LK_DT_INIT, DE_ADDR, os, 0);
  os = os_find(".fini");
  if (os)
    add_dynent(LK_DT_FINI, DE_ADDR, os, 0);
  os = os_find(".init_array");
  if (os) {
    add_dynent(LK_DT_INIT_ARRAY, DE_ADDR, os, 0);
    add_dynent(LK_DT_INIT_ARRAYSZ, DE_SIZE, os, 0);
  }
  os = os_find(".fini_array");
  if (os) {
    add_dynent(LK_DT_FINI_ARRAY, DE_ADDR, os, 0);
    add_dynent(LK_DT_FINI_ARRAYSZ, DE_SIZE, os, 0);
  }
  add_dynent(LK_DT_NULL, DE_VAL, NULL, 0);
}

// ---------------------------------------------------------------------------
// Layout: segments, addresses and file offsets
// ---------------------------------------------------------------------------

static uint64_t seg_first_off[LK_NSEG], seg_first_addr[LK_NSEG], seg_file_end[LK_NSEG],
    seg_mem_end[LK_NSEG], seg_delta[LK_NSEG];
static bool seg_present[LK_NSEG];
static int nphdr;
static uint64_t file_end;
static uint64_t tls_start, tls_mem, tls_align, tls_filesz;
static bool has_tls;
static uint64_t relro_start, relro_end; // RELRO = segment LK_SEG_RELRO, unrounded

static void count_phdrs(void) {
  bool tls = false;
  for (int s = 0; s < LK_NSEG; s++)
    seg_present[s] = false;
  seg_present[0] = true;
  for (int i = 0; i < nosecs; i++) {
    seg_present[osecs[i]->seg] = true;
    if (osecs[i]->flags & LK_SHF_TLS)
      tls = true;
  }
  nphdr = 0;
  if (!is_shared)
    nphdr += 2; // PHDR, INTERP
  for (int s = 0; s < LK_NSEG; s++)
    if (seg_present[s])
      nphdr++;
  nphdr += 1 + (tls ? 1 : 0) + (eh_frame ? 1 : 0) + 1 + 1; // DYNAMIC, TLS, EH_FRAME, RELRO, STACK
}

// Assigns addresses and file offsets. Within a segment, address - offset is
// constant; each new segment starts on a page boundary with matching offset.
static void layout(void) {
  uint64_t hdr_size = 64 + 56 * nphdr;
  uint64_t off = hdr_size, delta = 0, maxaddr = hdr_size;
  int cur = -1;
  // The TLS segment must start at a multiple of its alignment, which is that
  // of the strictest part: local-exec offsets are counted from there.
  OSec *tdata = os_find(".tdata"), *tbss = os_find(".tbss");
  if (tdata && tbss && tdata->align < tbss->align)
    tdata->align = tbss->align;
  for (int s = 0; s < LK_NSEG; s++)
    seg_present[s] = false;
  for (int i = 0; i < nosecs; i++)
    seg_present[osecs[i]->seg] = true;
  seg_present[0] = true; // the headers live in the first segment

  for (int i = 0; i < nosecs; i++) {
    OSec *os = osecs[i];
    if (os->seg != cur) {
      if (cur == -1) {
        seg_first_off[0] = 0;
        seg_first_addr[0] = 0;
        seg_delta[0] = 0;
        maxaddr = hdr_size;
        off = hdr_size;
        delta = 0;
      } else {
        uint64_t a0 = align_to(maxaddr, page_size);
        uint64_t want = off % page_size;
        uint64_t newaddr = a0 + ((want + page_size - (a0 % page_size)) % page_size);
        delta = newaddr - off;
        seg_first_off[os->seg] = off;
        seg_first_addr[os->seg] = newaddr;
      }
      cur = os->seg;
      if (cur != 0 && !seg_first_addr[cur])
        seg_first_addr[cur] = off + delta;
      seg_delta[cur] = delta;
      if (cur != 0)
        seg_first_off[cur] = off;
    }
    if (os->tls_nobits) {
      os->addr = align_to(off + delta, os->align);
      os->off = off;
      continue;
    }
    if (os->nobits) {
      uint64_t a = align_to(off + delta, os->align);
      delta = a - off;
      seg_delta[cur] = delta;
      os->addr = a;
      os->off = off;
      os->size = os->size; // sizes are already set for internal/bss
      if (a + os->size > maxaddr)
        maxaddr = a + os->size;
      continue;
    }
    off = align_to(off, os->align);
    os->off = off;
    os->addr = off + delta;
    off += os->size;
    if (os->addr + os->size > maxaddr)
      maxaddr = os->addr + os->size;
    seg_file_end[cur] = off;
    seg_mem_end[cur] = maxaddr;
  }
  if (cur >= 0 && !seg_file_end[cur])
    seg_file_end[cur] = off;
  seg_mem_end[cur] = maxaddr;
  for (int s = 0; s < LK_NSEG; s++) {
    if (!seg_present[s])
      continue;
    if (!seg_file_end[s])
      seg_file_end[s] = seg_first_off[s];
  }
  file_end = off;
  seg_file_end[0] = seg_file_end[0] ? seg_file_end[0] : file_end;
  seg_mem_end[0] = seg_mem_end[0] ? seg_mem_end[0] : hdr_size;
  // Segment 0 end and memsz: take the max over all sections of the segment.
  for (int s = 0; s < LK_NSEG; s++) {
    if (seg_present[s] && seg_mem_end[s] == 0)
      seg_mem_end[s] = seg_first_addr[s];
  }
}

// Finds TLS, RELRO ranges from the laid-out sections.
static void compute_tls_relro(void) {
  OSec *tdata = os_find(".tdata"), *tbss = os_find(".tbss");
  has_tls = tdata || tbss;
  if (has_tls) {
    OSec *first = tdata ? tdata : tbss;
    tls_start = first->addr;
    tls_filesz = tdata ? tdata->size : 0;
    tls_align = 1;
    uint64_t end = tdata ? tdata->addr + tdata->size : tbss->addr;
    if (tdata && tdata->align > tls_align)
      tls_align = tdata->align;
    if (tbss) {
      if (tbss->align > tls_align)
        tls_align = tbss->align;
      end = tbss->addr + tbss->size;
    }
    tls_mem = end - tls_start;
  }
  // RELRO is segment LK_SEG_RELRO: .tdata/.tbss, .init_array, .fini_array,
  // .data.rel.ro, .dynamic and .got (contiguous, see collect/rank).
  relro_start = seg_first_addr[LK_SEG_RELRO];
  relro_end = seg_mem_end[LK_SEG_RELRO];
}

// Addresses and values of the linker-defined symbols.
static uint64_t data_end_addr(void) {
  for (int i = 0; i < nosecs; i++) {
    OSec *os = osecs[i];
    if (os->seg >= LK_SEG_RELRO && os->nobits && !os->tls_nobits)
      return os->addr;
  }
  return seg_mem_end[2] ? seg_mem_end[2] : file_end;
}

static uint64_t lkind_value(Sym *y) {
  OSec *os;
  switch (y->lkind) {
  case LK_GOTPLT: return os_gotplt->addr;
  case LK_DYNAMIC: return os_dynamic->addr;
  case LK_EHDR: return 0;
  case LK_END: {
    uint64_t m = 0;
    for (int s = 0; s < LK_NSEG; s++)
      if (seg_present[s] && seg_mem_end[s] > m)
        m = seg_mem_end[s];
    return m;
  }
  case LK_EDATA:
  case LK_BSS: return data_end_addr();
  case LK_ETEXT: return seg_present[1] ? seg_mem_end[1] : 0;
  case LK_SEC_START:
    os = os_find(y->lsec);
    return os ? os->addr : 0;
  case LK_SEC_STOP:
    os = os_find(y->lsec);
    return os ? os->addr + os->size : 0;
  }
  return 0;
}

static uint64_t objsym_addr(ObjSymbol *s) {
  if (s->is_abs)
    return s->value;
  ISec *is = s->sec ? s->sec->link_data : NULL;
  if (!is || !is->out)
    return 0;
  return is->out->addr + is->off + s->value;
}

// Final value of a symbol: its address, absolute value, or 0 if undefined.
static uint64_t sym_value(Sym *y) {
  if (y->def)
    return y->def->is_abs ? y->def->value : objsym_addr(y->def);
  if (y->lkind)
    return lkind_value(y);
  return 0;
}

static void compute_values(void) {
  for (int i = 0; i < nallsyms; i++)
    allsyms[i]->value = sym_value(allsyms[i]);
}

// ---------------------------------------------------------------------------
// Contents of linker-generated sections
// ---------------------------------------------------------------------------

static uint64_t plt_entry_addr(int idx) {
  return os_plt->addr + plt_header_size() + plt_entry_size() * idx;
}

// Writes an 8-byte-aligned pointer into a buffer already sized to hold it.
static void put_u64_at(ByteBuf *b, uint64_t off, uint64_t v) { buf_patch_u64(b, off, v); }

static uint64_t dynrel_place(DynRel *d) {
  switch (d->place) {
  case PL_ISEC: return d->is->out->addr + d->is->off + d->off;
  case PL_GOT: return os_got->addr + d->off;
  default: return os_gotplt->addr + d->off;
  }
}

static uint32_t dynrel_symidx(DynRel *d) {
  if (d->mode == SM_SYMIDX && d->sym)
    return d->sym->dynidx < 0 ? 0 : d->sym->dynidx;
  return 0;
}

static int64_t dynrel_addend(DynRel *d) {
  int64_t a = d->addend;
  if (d->sym && d->mode == SM_ADDR)
    a += (int64_t)sym_value(d->sym);
  if (d->sym && d->mode == SM_TLSOFF)
    a += (int64_t)(sym_value(d->sym) - tls_start);
  return a;
}

static uint32_t dyn_type_code(int t) {
  if (is_arm) {
    switch (t) {
    case DR_ABS64: return R_AARCH64_ABS64;
    case DR_GLOB_DAT: return R_AARCH64_GLOB_DAT;
    case DR_JUMP_SLOT: return R_AARCH64_JUMP_SLOT;
    case DR_RELATIVE: return R_AARCH64_RELATIVE;
    case DR_DTPMOD64: return R_AARCH64_TLS_DTPMOD64;
    case DR_DTPOFF64: return R_AARCH64_TLS_DTPREL64;
    case DR_TPOFF64: return R_AARCH64_TLS_TPREL64;
    case DR_TLSDESC: return R_AARCH64_TLSDESC;
    }
  } else {
    switch (t) {
    case DR_ABS64: return R_X86_64_64;
    case DR_GLOB_DAT: return R_X86_64_GLOB_DAT;
    case DR_JUMP_SLOT: return R_X86_64_JUMP_SLOT;
    case DR_RELATIVE: return R_X86_64_RELATIVE;
    case DR_DTPMOD64: return R_X86_64_DTPMOD64;
    case DR_DTPOFF64: return R_X86_64_DTPOFF64;
    case DR_TPOFF64: return R_X86_64_TPOFF64;
    }
  }
  error("internal error: no dynamic relocation type %d", t);
}

static void write_dyn_rela(ByteBuf *b, DynRel *d) {
  buf_u64(b, dynrel_place(d));
  buf_u64(b, ((uint64_t)dynrel_symidx(d) << 32) | dyn_type_code(d->type));
  buf_u64(b, (uint64_t)dynrel_addend(d));
}

// st_value of a symbol: TLS symbols hold their offset in the TLS segment.
static uint64_t sym_st_value(Sym *y) {
  if (y->def && y->def->type == ST_TLS)
    return y->value - tls_start;
  return y->value;
}

// .dynsym, .dynstr, .hash, .gnu.hash
static void fill_dynsym(void) {
  ByteBuf *b = &os_dynsym->buf;
  for (int i = 0; i < ndynsyms; i++) {
    Sym *y = dynsyms[i];
    if (!y) {
      buf_zero(b, 24);
      continue;
    }
    if (y->def && y->def->type == ST_GNU_IFUNC)
      error("%s: GNU IFUNC symbol '%s' is not supported", y->def_file ? y->def_file->name : "<linker>",
            y->name);
    int bind = y->def && y->def->bind == SB_WEAK ? LK_STB_WEAK : LK_STB_GLOBAL;
    if (y->imported)
      bind = (y->strong_undef ? LK_STB_GLOBAL : LK_STB_WEAK);
    buf_u32(b, (uint32_t)y->dyn_name);
    buf_u8(b, (bind << 4) | elf_stt_of(y));
    buf_u8(b, y->vis);
    if (y->imported) {
      buf_u16(b, 0);
      buf_u64(b, 0);
      buf_u64(b, 0);
    } else {
      uint16_t shndx = LK_SHN_ABS;
      if (y->def && !y->def->is_abs) {
        ISec *is = y->def->sec->link_data;
        shndx = is->out ? is->out->shndx : 0;
      }
      buf_u16(b, shndx);
      buf_u64(b, sym_st_value(y));
      buf_u64(b, y->def ? y->def->size : 0);
    }
  }

  // SysV hash
  b = &os_hash->buf;
  uint32_t *bucket = zalloc(sizeof(uint32_t) * nbucket_sysv);
  uint32_t *chain = zalloc(sizeof(uint32_t) * ndynsyms);
  for (int i = 1; i < ndynsyms; i++) {
    uint32_t h = dynsyms[i]->sh % nbucket_sysv;
    chain[i] = bucket[h];
    bucket[h] = i;
  }
  buf_u32(b, nbucket_sysv);
  buf_u32(b, ndynsyms);
  for (uint32_t i = 0; i < nbucket_sysv; i++)
    buf_u32(b, bucket[i]);
  for (int i = 0; i < ndynsyms; i++)
    buf_u32(b, chain[i]);

  // GNU hash (exports only; symbols are sorted by bucket already)
  b = &os_gnuhash->buf;
  uint32_t symoffset = 1 + nimports;
  uint64_t bloom = 0;
  for (int i = 0; i < nexports; i++) {
    uint32_t h = exports[i]->gh;
    bloom |= (uint64_t)1 << (h % 64);
    bloom |= (uint64_t)1 << ((h >> 6) % 64);
  }
  uint32_t *gb = zalloc(sizeof(uint32_t) * nbucket_gnu);
  for (int i = nexports - 1; i >= 0; i--)
    gb[exports[i]->gh % nbucket_gnu] = symoffset + i;
  buf_u32(b, nbucket_gnu);
  buf_u32(b, symoffset);
  buf_u32(b, 1);
  buf_u32(b, 6);
  buf_u64(b, bloom);
  for (uint32_t i = 0; i < nbucket_gnu; i++)
    buf_u32(b, gb[i]);
  for (int i = 0; i < nexports; i++) {
    uint32_t h = exports[i]->gh;
    bool last = i + 1 == nexports || exports[i + 1]->gh % nbucket_gnu != h % nbucket_gnu;
    buf_u32(b, (h & ~1u) | (last ? 1 : 0));
  }
  buf_write(&os_dynstr->buf, dynstr.data, dynstr.len);
}

static void fill_rela_and_plt(void) {
  if (os_reladyn) {
    ByteBuf *b = &os_reladyn->buf;
    for (int i = 0; i < ndynrels; i++)
      if (dynrels[i].type == DR_RELATIVE)
        write_dyn_rela(b, &dynrels[i]);
    for (int i = 0; i < ndynrels; i++)
      if (dynrels[i].type != DR_RELATIVE)
        write_dyn_rela(b, &dynrels[i]);
  }
  if (os_relplt) {
    ByteBuf *b = &os_relplt->buf;
    for (int i = 0; i < npltrels; i++)
      write_dyn_rela(b, &pltrels[i]);
  }
}

static void fill_got_and_plt(void) {
  if (os_got) {
    buf_zero(&os_got->buf, got_size);
    for (int i = 0; i < ngotents; i++)
      put_u64_at(&os_got->buf, gotents[i].off, sym_value(gotents[i].sym));
  }
  // .got.plt: GOT[0] = _DYNAMIC, GOT[1..2] reserved, then one per PLT entry
  buf_zero(&os_gotplt->buf, os_gotplt->size);
  put_u64_at(&os_gotplt->buf, 0, os_dynamic->addr);
  for (int i = 0; i < nplt; i++) {
    uint64_t init = is_arm ? os_plt->addr : plt_entry_addr(i) + 6;
    put_u64_at(&os_gotplt->buf, 8 * (3 + i), init);
  }
  if (!os_plt)
    return;
  ByteBuf *b = &os_plt->buf;
  buf_zero(b, os_plt->size);
  uint64_t base = os_plt->addr;
  if (!is_arm) {
    // PLT0: push GOT[1]; jmp *GOT[2]
    uint8_t *p = b->data;
    uint64_t g = os_gotplt->addr;
    uint32_t d1 = (uint32_t)((int64_t)(g + 8) - (int64_t)(base + 6));
    uint32_t d2 = (uint32_t)((int64_t)(g + 16) - (int64_t)(base + 12));
    p[0] = 0xff; p[1] = 0x35; buf_patch_u32(b, 2, d1);
    p[6] = 0xff; p[7] = 0x25; buf_patch_u32(b, 8, d2);
    p[12] = 0x0f; p[13] = 0x1f; p[14] = 0x40; p[15] = 0x00;
    for (int i = 0; i < nplt; i++) {
      uint64_t pe = plt_entry_addr(i);
      uint64_t slot = os_gotplt->addr + 8 * (3 + i);
      uint32_t off = (uint32_t)(i * 16 + 16);
      uint8_t *q = b->data + off;
      q[0] = 0xff; q[1] = 0x25;
      buf_patch_u32(b, off + 2, (uint32_t)((int64_t)slot - (int64_t)(pe + 6)));
      q[6] = 0x68;
      buf_patch_u32(b, off + 7, i);
      q[11] = 0xe9;
      buf_patch_u32(b, off + 12, (uint32_t)((int64_t)base - (int64_t)(pe + 16)));
    }
  } else {
    // aarch64 PLT0: stp x16,x30,[sp,#-16]!; adrp x16,GOT+16; ldr x17,[x16,#lo]; add x16,x16,#lo; br x17
    uint64_t g16 = os_gotplt->addr + 16;
    uint32_t words[8];
    words[0] = 0xa9bf7bf0;
    words[1] = 0x90000010;
    words[2] = 0xf9400211 | (uint32_t)(((g16 & 0xfff) >> 3) << 10);
    words[3] = 0x91000210 | (uint32_t)((g16 & 0xfff) << 10);
    words[4] = 0xd61f0220;
    words[5] = words[6] = words[7] = 0xd503201f;
    // adrp imm: page(GOT+16) - page(PLT+4)
    int64_t pv = ((int64_t)(g16 & ~0xfffULL) - (int64_t)((base + 4) & ~0xfffULL)) >> 12;
    words[1] |= (uint32_t)((pv & 3) << 29) | (uint32_t)(((pv >> 2) & 0x7ffff) << 5);
    for (int i = 0; i < 8; i++)
      buf_patch_u32(b, 4 * i, words[i]);
    for (int i = 0; i < nplt; i++) {
      uint64_t pe = base + 32 + 16 * i;
      uint64_t slot = os_gotplt->addr + 8 * (3 + i);
      uint32_t w[4];
      int64_t av = ((int64_t)(slot & ~0xfffULL) - (int64_t)(pe & ~0xfffULL)) >> 12;
      w[0] = 0x90000010 | (uint32_t)((av & 3) << 29) | (uint32_t)(((av >> 2) & 0x7ffff) << 5);
      w[1] = 0xf9400211 | (uint32_t)(((slot & 0xfff) >> 3) << 10);
      w[2] = 0x91000210 | (uint32_t)((slot & 0xfff) << 10);
      w[3] = 0xd61f0220;
      for (int k = 0; k < 4; k++)
        buf_patch_u32(b, 32 + 16 * i + 4 * k, w[k]);
    }
  }
}

static void fill_dynamic_and_interp(void) {
  ByteBuf *b = &os_dynamic->buf;
  for (int i = 0; i < ndynents; i++) {
    DynEnt *e = &dynents[i];
    uint64_t v = e->val;
    if (e->kind == DE_ADDR)
      v = e->os ? e->os->addr : 0;
    else if (e->kind == DE_SIZE)
      v = e->os ? e->os->size : 0;
    buf_u64(b, (uint64_t)e->tag);
    buf_u64(b, v);
  }
  if (os_interp)
    buf_write(&os_interp->buf, interp_str, strlen(interp_str) + 1);
}

// ---------------------------------------------------------------------------
// Relocation application
// ---------------------------------------------------------------------------

static uint32_t rd32(uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) {
  p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}
static void wr64(uint8_t *p, uint64_t v) {
  wr32(p, (uint32_t)v);
  wr32(p + 4, (uint32_t)(v >> 32));
}

static void check_range32(ISec *is, int type, int64_t v) {
  if (v != (int32_t)v)
    error("%s: relocation type %d out of range (value %lld)",
          is->file ? is->file->name : "<linker>", type, (long long)v);
}

// Patches the imm12 field (bits 10..21) of an AArch64 instruction.
static void patch_imm12(uint8_t *p, uint32_t imm) {
  uint32_t insn = rd32(p);
  insn &= ~(0xfffu << 10);
  insn |= (imm & 0xfff) << 10;
  wr32(p, insn);
}

// Patches an ADRP / ADR immediate (page offset in units given by v); the
// value is truncated to 21 bits (the _NC relocations do not check it).
static void patch_adr_raw(uint8_t *p, int64_t v) {
  uint32_t insn = rd32(p);
  insn &= ~((3u << 29) | (0x7ffffu << 5));
  insn |= ((uint32_t)(v & 3) << 29) | ((uint32_t)((v >> 2) & 0x7ffff) << 5);
  wr32(p, insn);
}

static void patch_adr(ISec *is, uint8_t *p, int64_t v) {
  if (v != ((v << 43) >> 43))
    error("%s: aarch64 ADR/ADRP relocation out of range", is->file ? is->file->name : "<linker>");
  patch_adr_raw(p, v);
}

// Local-exec TLS offset of a symbol at address S, relative to the thread
// pointer (variant I on aarch64: a 16-byte TCB, then the TLS block).
static int64_t aarch64_tpoff(ISec *is, uint64_t S, int64_t A) {
  if (!has_tls)
    error("%s: TLS relocation without a TLS segment", is->file ? is->file->name : "<linker>");
  return (int64_t)align_to(16, tls_align) + (int64_t)(S - tls_start) + A;
}

static uint64_t got_slot_addr(Sym *y, int kind) { return os_got->addr + y->gotoff[kind]; }

static bool is_call_type(int t) {
  return t == R_X86_64_PLT32 || t == R_AARCH64_CALL26 || t == R_AARCH64_JUMP26 || t == R_AARCH64_CONDBR19 ||
         t == LK_R_AARCH64_TSTBR14;
}

// Puts the offset v from the thread pointer into a load, a store or a movz.
static void apply_tprel(ISec *is, int type, int64_t v, Sym *y, uint8_t *loc) {
  bool ok = v >= 0;
  if (type <= LK_R_AARCH64_TLSLE_MOVW_TPREL_G0_NC) {
    // The types in order: G2, G1, G1_NC, G0, G0_NC.
    int k = type - LK_R_AARCH64_TLSLE_MOVW_TPREL_G2, part = k == 0 ? 2 : k < 3 ? 1 : 0;
    ok = ok && (k == 2 || k == 4 || v >> (16 * part + 16) == 0);
    wr32(loc, (rd32(loc) & ~(0xffffu << 5)) | (uint32_t)(v >> 16 * part & 0xffff) << 5);
  } else {
    int k = type >= LK_R_AARCH64_TLSLE_LDST128_TPREL_LO12 ? 8 + type - LK_R_AARCH64_TLSLE_LDST128_TPREL_LO12
                                                         : type - LK_R_AARCH64_TLSLE_LDST8_TPREL_LO12;
    ok = ok && !(v & ((1 << k / 2) - 1)) && (k & 1 || v < 4096);
    patch_imm12(loc, (uint32_t)((v & 0xfff) >> k / 2));
  }
  if (!ok)
    error("%s: aarch64 TLS offset %lld of '%s' out of range", is->file ? is->file->name : "<linker>",
          (long long)v, y->name);
}

// Applies one relocation at place P (virtual address) stored at loc.
static void apply_one(ISec *is, ObjReloc *r, Sym *y, uint64_t P, uint8_t *loc) {
  int64_t A = r->addend;
  uint64_t S = y->value;
  uint64_t gotplt = os_gotplt->addr;
  if (y->plt_idx >= 0 && is_call_type(r->type))
    S = plt_entry_addr(y->plt_idx);
  else if (y->plt_idx >= 0 && (r->type == R_X86_64_PC32 || r->type == R_AARCH64_PREL32))
    S = plt_entry_addr(y->plt_idx);
  // Call to an undefined symbol without a PLT entry (not reached: such
  // calls always get one): branch to the next instruction.
  if (is_call_type(r->type) && is_undefined(y) && y->plt_idx < 0)
    S = is_arm ? P + 4 - A : P - A;
  int64_t v;
  switch (r->type) {
  case R_X86_64_64:
  case R_AARCH64_ABS64:
    wr64(loc, S + A);
    break;
  case R_X86_64_PC32:
  case R_X86_64_PLT32:
    v = (int64_t)(S + A - P);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_AARCH64_PREL32:
    v = (int64_t)(S + A - P);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_X86_64_PC64:
  case R_AARCH64_PREL64:
    wr64(loc, S + A - P);
    break;
  case R_X86_64_GOTPCREL:
  case R_X86_64_GOTPCRELX:
  case R_X86_64_REX_GOTPCRELX:
    v = (int64_t)(got_slot_addr(y, GK_GOT) + A - P);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_X86_64_GOT32:
    v = (int64_t)(got_slot_addr(y, GK_GOT) - gotplt + A);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_X86_64_GOTPC32:
    v = (int64_t)(gotplt + A - P);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_X86_64_GOTOFF64:
    wr64(loc, S + A - gotplt);
    break;
  case R_X86_64_SIZE32:
    wr32(loc, (uint32_t)(((y->def ? y->def->size : 0)) + A));
    break;
  case R_X86_64_SIZE64:
    wr64(loc, (y->def ? y->def->size : 0) + A);
    break;
  case R_X86_64_TLSGD:
    v = (int64_t)(got_slot_addr(y, GK_TLSGD) + A - P);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_X86_64_TLSLD:
    v = (int64_t)(os_got->addr + tlsld_off + A - P);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_X86_64_DTPOFF32:
    wr32(loc, (uint32_t)((int64_t)(S - tls_start) + A));
    break;
  case R_X86_64_DTPOFF64:
    wr64(loc, (uint64_t)((int64_t)(S - tls_start) + A));
    break;
  case R_X86_64_GOTTPOFF:
    v = (int64_t)(got_slot_addr(y, GK_GOTTP) + A - P);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_X86_64_TPOFF32:
    v = (int64_t)(S - tls_start) + A - (int64_t)align_to(tls_mem, tls_align);
    check_range32(is, r->type, v);
    wr32(loc, (uint32_t)v);
    break;
  case R_X86_64_TPOFF64:
    wr64(loc, (uint64_t)((int64_t)(S - tls_start) + A - (int64_t)align_to(tls_mem, tls_align)));
    break;
  case LK_R_AARCH64_ADR_PREL_LO21:
    v = (int64_t)(S + A - P);
    patch_adr(is, loc, v);
    break;
  case R_AARCH64_ADR_PREL_PG_HI21: {
    int64_t pv = ((int64_t)((S + A) & ~0xfffULL) - (int64_t)(P & ~0xfffULL)) >> 12;
    patch_adr(is, loc, pv);
    break;
  }
  case LK_R_AARCH64_ADR_PREL_PG_HI21_NC: {
    int64_t pv = ((int64_t)((S + A) & ~0xfffULL) - (int64_t)(P & ~0xfffULL)) >> 12;
    patch_adr_raw(loc, pv);
    break;
  }
  case LK_R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21: {
    uint64_t G = got_slot_addr(y, GK_GOTTP);
    int64_t pv = ((int64_t)(G & ~0xfffULL) - (int64_t)(P & ~0xfffULL)) >> 12;
    patch_adr(is, loc, pv);
    break;
  }
  case LK_R_AARCH64_TLSIE_LD64_GOTTPREL_LO12_NC:
    patch_imm12(loc, (uint32_t)((got_slot_addr(y, GK_GOTTP) & 0xfff) >> 3));
    break;
  case LK_R_AARCH64_TLSLE_ADD_TPREL_HI12:
    v = aarch64_tpoff(is, S, A);
    if (v < 0 || v >= (1LL << 24))
      error("%s: aarch64 TLS offset %lld of '%s' out of range", is->file ? is->file->name : "<linker>",
            (long long)v, y->name);
    patch_imm12(loc, (uint32_t)((v >> 12) & 0xfff));
    break;
  case LK_R_AARCH64_TLSLE_ADD_TPREL_LO12:
  case LK_R_AARCH64_TLSLE_ADD_TPREL_LO12_NC:
    v = aarch64_tpoff(is, S, A);
    if (r->type == LK_R_AARCH64_TLSLE_ADD_TPREL_LO12 && v >> 12)
      error("%s: aarch64 TLS offset %lld of '%s' out of range", is->file ? is->file->name : "<linker>",
            (long long)v, y->name);
    patch_imm12(loc, (uint32_t)(v & 0xfff));
    break;
  case R_AARCH64_ADD_ABS_LO12_NC:
  case R_AARCH64_LDST8_ABS_LO12_NC:
    patch_imm12(loc, (uint32_t)((S + A) & 0xfff));
    break;
  case R_AARCH64_LDST16_ABS_LO12_NC:
    patch_imm12(loc, (uint32_t)(((S + A) & 0xfff) >> 1));
    break;
  case R_AARCH64_LDST32_ABS_LO12_NC:
    patch_imm12(loc, (uint32_t)(((S + A) & 0xfff) >> 2));
    break;
  case R_AARCH64_LDST64_ABS_LO12_NC:
    patch_imm12(loc, (uint32_t)(((S + A) & 0xfff) >> 3));
    break;
  case R_AARCH64_LDST128_ABS_LO12_NC:
    patch_imm12(loc, (uint32_t)(((S + A) & 0xfff) >> 4));
    break;
  case R_AARCH64_CONDBR19: {
    v = (int64_t)(S + A - P);
    if (v < -(1LL << 20) || v >= (1LL << 20))
      error("%s: aarch64 conditional branch out of range to '%s' (distance %lld, "
            "limit +-1 MiB)",
            is->file ? is->file->name : "<linker>", y->name, (long long)v);
    uint32_t insn = rd32(loc);
    insn &= ~(0x7ffffu << 5);
    insn |= ((uint32_t)((v >> 2) & 0x7ffff)) << 5;
    wr32(loc, insn);
    break;
  }
  case LK_R_AARCH64_LD_PREL_LO19:
  case LK_R_AARCH64_GOT_LD_PREL19:
    v = (int64_t)((r->type == LK_R_AARCH64_LD_PREL_LO19 ? S + A : got_slot_addr(y, GK_GOT)) - P);
    if (v < -(1LL << 20) || v >= (1LL << 20) || v & 3)
      error("%s: aarch64 literal load out of range to '%s' (distance %lld, limit +-1 MiB)",
            is->file ? is->file->name : "<linker>", y->name, (long long)v);
    wr32(loc, (rd32(loc) & ~(0x7ffffu << 5)) | (uint32_t)(v >> 2 & 0x7ffff) << 5);
    break;
  case LK_R_AARCH64_LD64_GOTPAGE_LO15:
    v = (int64_t)(got_slot_addr(y, GK_GOT) - (os_got->addr & ~0xfffULL));
    if (v < 0 || v >= 1 << 15)
      error("%s: GOT entry of '%s' out of range", is->file ? is->file->name : "<linker>", y->name);
    patch_imm12(loc, (uint32_t)(v >> 3));
    break;
  case LK_R_AARCH64_TSTBR14: {
    v = (int64_t)(S + A - P);
    if (v < -(1LL << 15) || v >= (1LL << 15))
      error("%s: aarch64 test-bit branch out of range to '%s' (distance %lld, "
            "limit +-32 KiB)",
            is->file ? is->file->name : "<linker>", y->name, (long long)v);
    uint32_t insn = rd32(loc);
    insn &= ~(0x3fffu << 5);
    insn |= ((uint32_t)((v >> 2) & 0x3fff)) << 5;
    wr32(loc, insn);
    break;
  }
  case R_AARCH64_JUMP26:
  case R_AARCH64_CALL26: {
    v = (int64_t)(S + A - P);
    if (v < -(1LL << 27) || v >= (1LL << 27))
      error("%s: aarch64 branch out of range to '%s' (distance %lld, limit +-128 MiB)",
            is->file ? is->file->name : "<linker>", y->name, (long long)v);
    uint32_t insn = rd32(loc);
    insn &= ~0x3ffffffu;
    insn |= (uint32_t)((v >> 2) & 0x3ffffff);
    wr32(loc, insn);
    break;
  }
  case R_AARCH64_ADR_GOT_PAGE: {
    uint64_t G = got_slot_addr(y, GK_GOT);
    int64_t pv = ((int64_t)(G & ~0xfffULL) - (int64_t)(P & ~0xfffULL)) >> 12;
    patch_adr(is, loc, pv);
    break;
  }
  case R_AARCH64_LD64_GOT_LO12_NC:
    patch_imm12(loc, (uint32_t)((got_slot_addr(y, GK_GOT) & 0xfff) >> 3));
    break;
  case R_AARCH64_TLSDESC_ADR_PAGE21: {
    uint64_t G = got_slot_addr(y, GK_TLSDESC);
    int64_t pv = ((int64_t)(G & ~0xfffULL) - (int64_t)(P & ~0xfffULL)) >> 12;
    patch_adr(is, loc, pv);
    break;
  }
  case R_AARCH64_TLSDESC_LD64_LO12:
    patch_imm12(loc, (uint32_t)((got_slot_addr(y, GK_TLSDESC) & 0xfff) >> 3));
    break;
  case R_AARCH64_TLSDESC_ADD_LO12:
    patch_imm12(loc, (uint32_t)(got_slot_addr(y, GK_TLSDESC) & 0xfff));
    break;
  case R_AARCH64_TLSDESC_CALL:
    break;
  default:
    if (is_arm && is_tprel_field(r->type)) {
      apply_tprel(is, r->type, aarch64_tpoff(is, S, A), y, loc);
      break;
    }
    error("%s: unsupported relocation type %d against '%s'",
          is->file ? is->file->name : "<linker>", r->type, y->name);
  }
}

static void apply_relocs_of(ISec *is, uint8_t *img) {
  ObjSection *s = is->sec;
  for (int i = 0; i < s->nrelocs; i++) {
    ObjReloc *r = &s->relocs[i];
    if (r->type == R_X86_64_NONE || !r->sym)
      continue;
    Sym *y = r->sym->link_data;
    if (!y)
      continue;
    uint64_t P = is->out->addr + is->off + r->offset;
    uint8_t *loc = img + is->out->off + is->off + r->offset;
    apply_one(is, r, y, P, loc);
  }
}

// ---------------------------------------------------------------------------
// Input section placement inside output sections
// ---------------------------------------------------------------------------

static int cmp_init_prio(const void *a, const void *b) {
  // Ordered by the numeric suffix (.init_array.N); unsuffixed sections last.
  ISec *x = *(ISec *const *)a, *y = *(ISec *const *)b;
  long px = 1L << 30, py = 1L << 30;
  char *nx = x->sec->name, *ny = y->sec->name;
  char *dx = strrchr(nx, '.'), *dy = strrchr(ny, '.');
  if (dx && dx > nx && isdigit((unsigned char)dx[1]) && strchr(nx, '_'))
    px = atol(dx + 1);
  if (dy && dy > ny && isdigit((unsigned char)dy[1]) && strchr(ny, '_'))
    py = atol(dy + 1);
  return px < py ? -1 : px > py;
}

// Stable bottom-up merge sort by priority; equal priorities keep input order.
void link_sort_init_isecs(ISec **a, int n) {
  ISec **tmp = zalloc(sizeof(ISec *) * (n ? n : 1));
  for (int w = 1; w < n; w *= 2) {
    for (int lo = 0; lo < n; lo += 2 * w) {
      int mid = lo + w < n ? lo + w : n;
      int hi = lo + 2 * w < n ? lo + 2 * w : n;
      int i = lo, j = mid, k = lo;
      while (i < mid && j < hi) {
        if (cmp_init_prio(&a[j], &a[i]) < 0)
          tmp[k++] = a[j++];
        else
          tmp[k++] = a[i++];
      }
      while (i < mid)
        tmp[k++] = a[i++];
      while (j < hi)
        tmp[k++] = a[j++];
    }
    memcpy(a, tmp, sizeof(ISec *) * n);
  }
}

// Computes offsets of input sections inside each output section and sizes.
static void size_input_sections(void) {
  for (int i = 0; i < nosecs; i++) {
    OSec *os = osecs[i];
    if (os->internal)
      continue;
    if (os->type == LK_SHT_INIT_ARRAY || os->type == LK_SHT_FINI_ARRAY)
      link_sort_init_isecs(os->isecs, os->nisecs);
    uint64_t off = 0;
    for (int j = 0; j < os->nisecs; j++) {
      ISec *is = os->isecs[j];
      uint64_t al = is->sec->align ? is->sec->align : 1;
      if (al > os->align)
        os->align = al;
      off = align_to(off, al);
      is->off = off;
      off += obj_sec_size(is->sec);
    }
    os->size = off;
  }
}

// Sorts output sections by rank and assigns section header indices.
static void order_output_sections(void) {
  for (int i = 1; i < nosecs; i++) {
    OSec *x = osecs[i];
    int j = i - 1;
    while (j >= 0 && osecs[j]->rank > x->rank) {
      osecs[j + 1] = osecs[j];
      j--;
    }
    osecs[j + 1] = x;
  }
  for (int i = 0; i < nosecs; i++)
    osecs[i]->shndx = i + 1;
}

// ---------------------------------------------------------------------------
// Output file
// ---------------------------------------------------------------------------

static uint32_t strtab_add(ByteBuf *str, char *name) {
  uint32_t off = str->len;
  buf_write(str, name, strlen(name) + 1);
  return off;
}

static void build_symtab(ByteBuf *sym, ByteBuf *str, int *nlocal_out) {
  buf_zero(sym, 24);
  buf_u8(str, 0);
  int nlocal = 1;
  for (int i = 0; i < nallsyms; i++) {
    Sym *y = allsyms[i];
    if (!y->local || !y->name || !*y->name || !y->def)
      continue;
    if (y->def->type == ST_SECTION || y->def->type == ST_FILE)
      continue;
    ISec *is = y->def->sec ? y->def->sec->link_data : NULL;
    uint16_t shndx = y->def->is_abs ? LK_SHN_ABS : (is && is->out ? is->out->shndx : 0);
    if (!y->def->is_abs && !shndx)
      continue;
    buf_u32(sym, (uint32_t)strtab_add(str, y->name));
    buf_u8(sym, (LK_STB_LOCAL << 4) | elf_stt_of(y));
    buf_u8(sym, 0);
    buf_u16(sym, shndx);
    buf_u64(sym, y->value);
    buf_u64(sym, y->def->size);
    nlocal++;
  }
  for (int i = 0; i < nallsyms; i++) {
    Sym *y = allsyms[i];
    if (y->local || !y->name || !*y->name)
      continue;
    if (!(y->def || y->lkind || y->imported))
      continue;
    uint16_t shndx = 0;
    if (y->def) {
      if (y->def->is_abs)
        shndx = LK_SHN_ABS;
      else {
        ISec *is = y->def->sec->link_data;
        shndx = is && is->out ? is->out->shndx : 0;
      }
    } else if (y->lkind) {
      shndx = LK_SHN_ABS;
    }
    int bind = (y->def && y->def->bind == SB_WEAK) ? LK_STB_WEAK : LK_STB_GLOBAL;
    buf_u32(sym, (uint32_t)strtab_add(str, y->name));
    buf_u8(sym, (bind << 4) | elf_stt_of(y));
    buf_u8(sym, y->vis);
    buf_u16(sym, shndx);
    buf_u64(sym, sym_st_value(y));
    buf_u64(sym, y->def ? y->def->size : 0);
  }
  *nlocal_out = nlocal;
}

// ---------------------------------------------------------------------------
// Output writing
// ---------------------------------------------------------------------------

static void wr16(uint8_t *p, uint16_t v) {
  p[0] = v;
  p[1] = v >> 8;
}

static void emit_phdr(uint8_t **pp, uint32_t type, uint32_t flags, uint64_t off,
                      uint64_t vaddr, uint64_t filesz, uint64_t memsz, uint64_t align) {
  uint8_t *p = *pp;
  wr32(p, type);
  wr32(p + 4, flags);
  wr64(p + 8, off);
  wr64(p + 16, vaddr);
  wr64(p + 24, vaddr);
  wr64(p + 32, filesz);
  wr64(p + 40, memsz);
  wr64(p + 48, align);
  *pp = p + 56;
}

static void write_phdrs(uint8_t *img) {
  uint8_t *p = img + 64;
  if (!is_shared) {
    emit_phdr(&p, LK_PT_PHDR, LK_PF_R, 64, 64, 56 * nphdr, 56 * nphdr, 8);
    emit_phdr(&p, LK_PT_INTERP, LK_PF_R, os_interp->off, os_interp->addr,
              os_interp->size, os_interp->size, 1);
  }
  static const uint32_t segflags[LK_NSEG] = {LK_PF_R, LK_PF_R | LK_PF_X, LK_PF_R | LK_PF_W,
                                             LK_PF_R | LK_PF_W};
  for (int s = 0; s < LK_NSEG; s++) {
    if (!seg_present[s])
      continue;
    uint64_t vaddr = s == 0 ? 0 : seg_first_addr[s];
    uint64_t off = s == 0 ? 0 : seg_first_off[s];
    emit_phdr(&p, LK_PT_LOAD, segflags[s], off, vaddr, seg_file_end[s] - off,
              seg_mem_end[s] - vaddr, page_size);
  }
  emit_phdr(&p, LK_PT_DYNAMIC, LK_PF_R | LK_PF_W, os_dynamic->off, os_dynamic->addr,
            os_dynamic->size, os_dynamic->size, 8);
  if (has_tls) {
    OSec *first = os_find(".tdata") ? os_find(".tdata") : os_find(".tbss");
    emit_phdr(&p, LK_PT_TLS, LK_PF_R, first->off, tls_start, tls_filesz, tls_mem, tls_align);
  }
  if (os_ehhdr)
    emit_phdr(&p, LK_PT_GNU_EH_FRAME, LK_PF_R, os_ehhdr->off, os_ehhdr->addr, os_ehhdr->size,
              os_ehhdr->size, 4);
  // RELRO covers the whole of segment 2. Its end is rounded up to the common
  // page size (4 KiB, as lld does), not to page_size: the address range between
  // the two would have no mapping and mprotect() would fail. Bionic rounds to
  // its runtime page (4 KiB or 16 KiB), which is covered by this rounding and
  // ends before segment 3 (which starts on a page_size boundary, see layout).
  uint64_t relro_size = align_to(relro_end, LK_COMMON_PAGE) - relro_start;
  emit_phdr(&p, LK_PT_GNU_RELRO, LK_PF_R, seg_first_off[LK_SEG_RELRO], relro_start,
            relro_size, relro_size, 1);
  emit_phdr(&p, LK_PT_GNU_STACK, LK_PF_R | LK_PF_W, 0, 0, 0, 0, 16);
}

static void write_output(void) {
  ByteBuf symtab_b = {0}, strtab = {0}, shstr = {0};
  int nlocal = 1;
  bool strip = opts->strip_all;
  if (!strip) {
    buf_u8(&strtab, 0);
    build_symtab(&symtab_b, &strtab, &nlocal);
  }
  // Section name table
  buf_u8(&shstr, 0);
  for (int i = 0; i < nosecs; i++) {
    osecs[i]->name_off = shstr.len;
    buf_write(&shstr, osecs[i]->name, strlen(osecs[i]->name) + 1);
  }
  uint32_t symtab_name = shstr.len, strtab_name = 0, shstr_name = 0;
  if (!strip) {
    buf_write(&shstr, ".symtab", 8);
    strtab_name = shstr.len;
    buf_write(&shstr, ".strtab", 8);
  }
  shstr_name = shstr.len;
  buf_write(&shstr, ".shstrtab", 10);

  // Links between dynamic sections
  os_dynsym->link = os_dynstr->shndx;
  os_dynsym->info = 1; // first non-local symbol index
  os_hash->link = os_dynsym->shndx;
  os_gnuhash->link = os_dynsym->shndx;
  os_dynamic->link = os_dynstr->shndx;
  if (os_reladyn)
    os_reladyn->link = os_dynsym->shndx;
  if (os_relplt) {
    os_relplt->link = os_dynsym->shndx;
    os_relplt->info = os_gotplt->shndx;
  }

  int nsec = 1 + nosecs + (strip ? 0 : 2) + 1;
  int symtab_idx = nosecs + 1, strtab_idx = nosecs + 2;
  int shstr_idx = strip ? nosecs + 1 : nosecs + 3;

  uint64_t symtab_off = align_to(file_end, 8);
  uint64_t strtab_off = symtab_off + symtab_b.len;
  uint64_t shstr_off = strtab_off + strtab.len;
  uint64_t shoff = align_to(shstr_off + shstr.len, 8);
  uint64_t total = shoff + 64 * (uint64_t)nsec;
  uint8_t *img = xcalloc(1, total);

  // ELF header
  memcpy(img, "\x7f" "ELF", 4);
  img[4] = 2; // ELFCLASS64
  img[5] = 1; // little endian
  img[6] = 1; // EV_CURRENT
  wr16(img + 16, LK_ET_DYN);
  wr16(img + 18, out_machine);
  wr32(img + 20, 1);
  uint64_t entry = 0;
  if (!is_shared) {
    char *en = opts->entry ? opts->entry : "_start";
    Sym *e = hashmap_get(&symtab, en);
    if (e && (e->def || e->lkind))
      entry = e->value;
    else
      fprintf(stderr, "andoc: warning: entry symbol '%s' not found\n", en);
  }
  wr64(img + 24, entry);
  wr64(img + 32, 64);
  wr64(img + 40, shoff);
  wr32(img + 48, 0);
  wr16(img + 52, 64);
  wr16(img + 54, 56);
  wr16(img + 56, nphdr);
  wr16(img + 58, 64);
  wr16(img + 60, nsec);
  wr16(img + 62, shstr_idx);

  write_phdrs(img);

  // Section contents
  for (int i = 0; i < nosecs; i++) {
    OSec *os = osecs[i];
    if (os->nobits)
      continue;
    if (os->internal) {
      if (os->buf.len != os->size)
        error("internal error: section %s has %zu bytes, expected %llu", os->name,
              os->buf.len, (unsigned long long)os->size);
      memcpy(img + os->off, os->buf.data, os->size);
      continue;
    }
    for (int j = 0; j < os->nisecs; j++) {
      ISec *is = os->isecs[j];
      size_t n = obj_sec_size(is->sec);
      if (n)
        memcpy(img + os->off + is->off, is->sec->data.data, n);
    }
  }
  // Relocations of input sections
  for (int i = 0; i < nosecs; i++) {
    OSec *os = osecs[i];
    if (os->internal || os->nobits)
      continue;
    for (int j = 0; j < os->nisecs; j++)
      apply_relocs_of(os->isecs[j], img);
  }
  if (eh_frame)
    eh_frame_hdr_write(img + os_ehhdr->off, os_ehhdr->addr, img + eh_frame->out->off + eh_frame->off,
                       eh_frame->out->addr + eh_frame->off, eh_frame->sec->data.len);

  // Non-alloc tables
  if (!strip) {
    memcpy(img + symtab_off, symtab_b.data, symtab_b.len);
    memcpy(img + strtab_off, strtab.data, strtab.len);
  }
  memcpy(img + shstr_off, shstr.data, shstr.len);

  // Section headers
  for (int i = 0; i < nosecs; i++) {
    OSec *os = osecs[i];
    uint8_t *h = img + shoff + 64 * (uint64_t)(i + 1);
    wr32(h, (uint32_t)os->name_off);
    wr32(h + 4, os->type);
    wr64(h + 8, os->flags);
    wr64(h + 16, os->addr);
    wr64(h + 24, os->off);
    wr64(h + 32, os->size);
    wr32(h + 40, os->link);
    wr32(h + 44, os->info);
    wr64(h + 48, os->align);
    wr64(h + 56, os->entsize);
  }
  if (!strip) {
    uint8_t *h = img + shoff + 64 * (uint64_t)symtab_idx;
    wr32(h, symtab_name);
    wr32(h + 4, LK_SHT_SYMTAB);
    wr64(h + 24, symtab_off);
    wr64(h + 32, symtab_b.len);
    wr32(h + 40, strtab_idx);
    wr32(h + 44, nlocal);
    wr64(h + 48, 8);
    wr64(h + 56, 24);
    h = img + shoff + 64 * (uint64_t)strtab_idx;
    wr32(h, strtab_name);
    wr32(h + 4, LK_SHT_STRTAB);
    wr64(h + 24, strtab_off);
    wr64(h + 32, strtab.len);
    wr64(h + 48, 1);
  }
  uint8_t *h = img + shoff + 64 * (uint64_t)shstr_idx;
  wr32(h, shstr_name);
  wr32(h + 4, LK_SHT_STRTAB);
  wr64(h + 24, shstr_off);
  wr64(h + 32, shstr.len);
  wr64(h + 48, 1);

  write_output_file(opts->output, img, total, true);
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

int link_main(LinkOptions *o) {
  opts = o;
  is_shared = o->shared;
  if (!o->output)
    error("no output file specified");
  if (o->version_script)
    parse_version_script(o->version_script);
  for (int i = 0; i < o->inputs.len; i++)
    add_input_arg(o->inputs.data[i], 0, false);
  if (!out_machine)
    error("no input files");
  is_arm = out_machine == EM_AARCH64;
  if (target.os == OS_WINDOWS) {
    pe_prepare_entry(o);
    pull_archives();
    alloc_commons();
    define_dso_handle();
    merge_strings();
    return pe_link(o);
  }
  if (o->page_size)
    page_size = o->page_size;
  if (!is_shared)
    interp_str = interp_path();

  pull_archives();
  alloc_commons();
  define_dso_handle();
  merge_strings();
  eh_frame = eh_frame_merge(eh_isecs, neh_isecs);
  if (eh_frame)
    add_isec(eh_frame);
  collect_output_sections();
  set_linker_syms();
  compute_preempt();
  scan_relocations();
  build_dynsym();
  mark_needed_libs();
  create_internal_sections();
  build_dynamic();
  size_input_sections();
  order_output_sections();
  set_internal_sizes();
  count_phdrs();
  layout();
  compute_tls_relro();
  compute_values();
  fill_dynsym();
  fill_rela_and_plt();
  fill_got_and_plt();
  fill_dynamic_and_interp();
  write_output();
  return 0;
}
