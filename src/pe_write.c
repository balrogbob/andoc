// pe_write.c - PE32+ output of the linker for the Windows x86_64 target.
//
// link.c loads the ELF64 objects and archives, binds symbols and pulls archive
// members (the same code as for ELF output); pe_link() then lays the alive
// input sections out as a PE image:
//
//   .text    code (and the import thunks)
//   .rdata   read-only data, then .preinit_array/.init_array/.fini_array
//   .pdata   RUNTIME_FUNCTION table (exception directory), sorted by address
//   .data    initialised writable data
//   .bss     uninitialised data (virtual size only)
//   .idata   import directory, lookup tables and the IAT (read/write)
//   .edata   export directory (DLLs, when something is exported)
//   .reloc   base relocations (always present: the image is ASLR-capable)
//
// Imports come from .def files (see pe_add_def): an undefined symbol that a
// .def names becomes an import. A function gets a linker-made thunk
// `foo: jmp *__imp_foo(%rip)`; `__imp_foo` is the IAT slot itself.
//
// Checksum: the standard PE image checksum is computed and stored.
#include "link_priv.h"
#include <sys/stat.h>

#define PE_FILE_ALIGN 0x200
#define PE_SEC_ALIGN 0x1000
#define PE_DOS_SIZE 0x80
#define PE_OPT_SIZE 240

#define IMAGE_SCN_CNT_CODE 0x00000020
#define IMAGE_SCN_CNT_INIT 0x00000040
#define IMAGE_SCN_CNT_UNINIT 0x00000080
#define IMAGE_SCN_MEM_DISCARDABLE 0x02000000
#define IMAGE_SCN_MEM_EXECUTE 0x20000000
#define IMAGE_SCN_MEM_READ 0x40000000
#define IMAGE_SCN_MEM_WRITE 0x80000000u

#define IMAGE_REL_BASED_ABSOLUTE 0
#define IMAGE_REL_BASED_HIGHLOW 3
#define IMAGE_REL_BASED_DIR64 10

// Linker-defined symbol kinds (Sym.lkind in the PE flow).
enum {
  PL_NONE,
  PL_IMAGEBASE,
  PL_INIT_START, PL_INIT_END,
  PL_FINI_START, PL_FINI_END,
  PL_PREINIT_START, PL_PREINIT_END,
  PL_ETEXT, PL_EDATA, PL_BSS_START, PL_END,
  PL_IAT,         // __imp_NAME: the import slot
  PL_THUNK,       // NAME: jmp *__imp_NAME(%rip)
};

// ---------------------------------------------------------------------------
// .def files
// ---------------------------------------------------------------------------

typedef struct {
  char *name;       // exported name
  char *internal;   // symbol that implements it (exports only), else == name
  bool data;
} DefEnt;

typedef struct ImpDll ImpDll;

typedef struct {
  char *name;
  bool data;
  ImpDll *dll;
  bool used;
  int slot;         // index in the IAT of its DLL
  uint64_t iat_va;
  uint64_t thunk_va;
  bool thunk;
} ImpSym;

struct ImpDll {
  char *name;       // "ucrtbase.dll"
  ImpSym **used;
  int nused, cap;
  int first_slot;   // index of its first entry in the combined tables
};

static ImpDll **imp_dlls;
static int nimp_dlls, capimp_dlls;
static HashMap imp_by_name;   // import name -> ImpSym
static HashMap imp_dll_map;   // lower-case dll name -> ImpDll
static DefEnt *exp_defs;      // EXPORTS of a .def given for the DLL being built
static int nexp_defs, capexp_defs;

static void *zalloc(size_t n) { return xcalloc(1, n); }

static char *lower(char *s) {
  char *r = xstrndup(s, strlen(s));
  for (char *p = r; *p; p++)
    *p = tolower((unsigned char)*p);
  return r;
}

static char *base_of(char *path) {
  char *s = last_path_sep(path);
  return s ? s + 1 : path;
}

// Splits a line into whitespace-separated words; '=' separates words too
// when it stands alone, and quotes are removed.
static int def_words(char *line, char **w, int max) {
  int n = 0;
  char *p = line;
  while (*p && n < max) {
    while (*p == ' ' || *p == '\t' || *p == '\r')
      p++;
    if (!*p || *p == ';')
      break;
    char *s = p;
    if (*p == '"') {
      s = ++p;
      while (*p && *p != '"')
        p++;
      w[n++] = xstrndup(s, p - s);
      if (*p)
        p++;
      continue;
    }
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != ';')
      p++;
    w[n++] = xstrndup(s, p - s);
  }
  return n;
}

// Keywords are upper case (as in GNU ld): "HeapSize" is an export, not HEAPSIZE.
static bool kw(char *w, const char *k) { return !strcmp(w, k); }

static ImpDll *get_imp_dll(char *name) {
  char *key = lower(name);
  ImpDll *d = hashmap_get(&imp_dll_map, key);
  if (!d) {
    d = zalloc(sizeof(ImpDll));
    d->name = name;
    hashmap_put(&imp_dll_map, key, d);
    if (nimp_dlls == capimp_dlls) {
      capimp_dlls = capimp_dlls ? capimp_dlls * 2 : 8;
      imp_dlls = realloc(imp_dlls, sizeof(ImpDll *) * capimp_dlls);
    }
    imp_dlls[nimp_dlls++] = d;
  }
  return d;
}

static char *dll_name_with_ext(char *lib) {
  if (strchr(base_of(lib), '.'))
    return lib;
  return format("%s.dll", lib);
}

// Parses a .def file. Returns the entries and sets *lib (NULL if the file has
// no LIBRARY/NAME line).
static DefEnt *parse_def(char *path, char *text, int *count, char **lib) {
  DefEnt *ents = NULL;
  int n = 0, cap = 0;
  bool in_exports = false;
  *lib = NULL;
  char *copy = xstrndup(text, strlen(text));
  for (char *line = copy; line;) {
    char *nl = strchr(line, '\n');
    if (nl)
      *nl = 0;
    char *w[16];
    int nw = def_words(line, w, 16);
    line = nl ? nl + 1 : NULL;
    if (!nw)
      continue;
    int first = 0;
    if (kw(w[0], "LIBRARY") || kw(w[0], "NAME")) {
      if (nw > 1 && !*lib && kw(w[0], "LIBRARY"))
        *lib = w[1];
      in_exports = false;
      continue;
    }
    if (kw(w[0], "EXPORTS")) {
      in_exports = true;
      first = 1;
    } else if (kw(w[0], "DESCRIPTION") || kw(w[0], "STACKSIZE") || kw(w[0], "HEAPSIZE") ||
               kw(w[0], "VERSION") || kw(w[0], "SECTIONS") || kw(w[0], "IMPORTS") ||
               kw(w[0], "CODE") || kw(w[0], "STUB")) {
      in_exports = false;
      continue;
    }
    if (!in_exports)
      continue;
    if (first >= nw)
      continue;
    char *name = w[first], *internal = NULL;
    int i = first + 1;
    char *eq = strchr(name, '=');
    if (eq && eq != name) {
      *eq = 0;
      internal = eq + 1;
      if (*internal == '=')
        internal++;
      if (!*internal) {
        internal = NULL;
        if (i < nw)
          internal = w[i++];
      }
    } else if (i < nw && (!strcmp(w[i], "=") || !strcmp(w[i], "=="))) {
      i++;
      if (i < nw)
        internal = w[i++];
    }
    bool data = false;
    for (; i < nw; i++)
      if (!strcmp(w[i], "DATA") || !strcmp(w[i], "CONSTANT"))
        data = true;
    if (n == cap) {
      cap = cap ? cap * 2 : 256;
      ents = realloc(ents, sizeof(DefEnt) * cap);
      if (!ents)
        error("out of memory");
    }
    ents[n].name = name;
    ents[n].internal = internal ? internal : name;
    ents[n].data = data;
    n++;
  }
  (void)path;
  *count = n;
  return ents;
}

static bool same_dll_name(char *a, char *b) {
  char *x = lower(base_of(a)), *y = lower(base_of(b));
  size_t lx = strlen(x), ly = strlen(y);
  if (lx > 4 && !strcmp(x + lx - 4, ".dll"))
    x[lx - 4] = 0;
  if (ly > 4 && !strcmp(y + ly - 4, ".dll"))
    y[ly - 4] = 0;
  return !strcmp(x, y);
}

// Registers a .def file. as_library: it came from -lNAME, so it lists the
// exports of a DLL to import from. A .def given directly while a DLL is being
// built, with no LIBRARY line or one naming the output, lists the exports of
// that DLL; any other .def given directly is an import list as well.
bool pe_add_def(char *path, char *text, bool as_library) {
  int n;
  char *lib;
  DefEnt *ents = parse_def(path, text, &n, &lib);
  if (!as_library && opts->shared && (!lib || same_dll_name(lib, opts->output))) {
    for (int i = 0; i < n; i++) {
      if (nexp_defs == capexp_defs) {
        capexp_defs = capexp_defs ? capexp_defs * 2 : 64;
        exp_defs = realloc(exp_defs, sizeof(DefEnt) * capexp_defs);
      }
      exp_defs[nexp_defs++] = ents[i];
    }
    return true;
  }
  char *dll;
  if (lib) {
    dll = dll_name_with_ext(lib);
  } else {
    char *b = xstrndup(base_of(path), strlen(base_of(path)));
    char *dot = strrchr(b, '.');
    if (dot)
      *dot = 0;
    dll = format("%s.dll", b);
  }
  ImpDll *d = get_imp_dll(dll);
  for (int i = 0; i < n; i++) {
    if (hashmap_get(&imp_by_name, ents[i].name))
      continue;  // the first .def naming it wins
    ImpSym *s = zalloc(sizeof(ImpSym));
    s->name = ents[i].name;
    s->data = ents[i].data;
    s->dll = d;
    hashmap_put(&imp_by_name, s->name, s);
  }
  return true;
}

// ---------------------------------------------------------------------------
// Little-endian helpers
// ---------------------------------------------------------------------------

static void wr16(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; }
static void wr32(uint8_t *p, uint32_t v) { wr16(p, v); wr16(p + 2, v >> 16); }
static void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }

static bool name_is(char *n, const char *p) {
  size_t len = strlen(p);
  return !strncmp(n, p, len) && (n[len] == '\0' || n[len] == '.');
}

// ---------------------------------------------------------------------------
// Section classification and layout
// ---------------------------------------------------------------------------

typedef struct {
  ISec **v;
  int n, cap;
} ISecList;

static void list_push(ISecList *l, ISec *is) {
  if (l->n == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 64;
    l->v = realloc(l->v, sizeof(ISec *) * l->cap);
    if (!l->v)
      error("out of memory");
  }
  l->v[l->n++] = is;
}

static ISecList L_text, L_ro, L_preinit, L_init, L_fini, L_data, L_bss, L_pdata;

static void classify(void) {
  for (int i = 0; i < nisecs; i++) {
    ISec *is = isecs[i];
    ObjSection *s = is->sec;
    char *file = is->file ? is->file->name : "<linker>";
    if ((s->flags & SECF_TLS) || name_is(s->name, ".tdata") || name_is(s->name, ".tbss"))
      error("%s: thread-local storage section '%s' is not supported on Windows "
            "(thread-local variables use emulated TLS)", file, s->name);
    if (s->align > PE_SEC_ALIGN)
      error("%s: section '%s' needs alignment %llu, more than the PE section alignment",
            file, s->name, (unsigned long long)s->align);
    if (s->kind == SEC_NOTE) {
      is->alive = false;
      continue;
    }
    if (s->kind == SEC_INIT_ARRAY || name_is(s->name, ".init_array"))
      list_push(&L_init, is);
    else if (s->kind == SEC_FINI_ARRAY || name_is(s->name, ".fini_array"))
      list_push(&L_fini, is);
    else if (name_is(s->name, ".preinit_array"))
      list_push(&L_preinit, is);
    else if (name_is(s->name, ".pdata") && !(s->flags & (SECF_EXEC | SECF_WRITE)) &&
             s->kind == SEC_PROGBITS)
      list_push(&L_pdata, is);
    else if (s->flags & SECF_EXEC)
      list_push(&L_text, is);
    else if (s->kind == SEC_NOBITS)
      list_push(&L_bss, is);
    else if (s->flags & SECF_WRITE)
      list_push(&L_data, is);
    else
      list_push(&L_ro, is);
  }
  link_sort_init_isecs(L_init.v, L_init.n);
  link_sort_init_isecs(L_fini.v, L_fini.n);
}

// Places the sections of a list at increasing offsets in `os`; returns the end.
static uint64_t place(ISecList *l, OSec *os, uint64_t off) {
  for (int i = 0; i < l->n; i++) {
    ISec *is = l->v[i];
    uint64_t al = is->sec->align ? is->sec->align : 1;
    off = align_to(off, al);
    is->out = os;
    is->off = off;
    off += obj_sec_size(is->sec);
  }
  return off;
}

// ---------------------------------------------------------------------------
// Exports
// ---------------------------------------------------------------------------

typedef struct {
  char *name;   // exported name
  Sym *sym;
  bool data;
} Export;

static Export *exports;
static int nexports, capexports;

static void add_export(char *name, char *internal, bool force_data, bool is_def) {
  Sym *y = hashmap_get(&symtab, internal);
  if (!y || !y->def || y->def->is_abs)
    error("cannot export '%s': %s is not defined by the input files", name, internal);
  for (int i = 0; i < nexports; i++)
    if (!strcmp(exports[i].name, name)) {
      if (exports[i].sym != y)
        error("export '%s' is defined by two different symbols", name);
      return;
    }
  if (nexports == capexports) {
    capexports = capexports ? capexports * 2 : 64;
    exports = realloc(exports, sizeof(Export) * capexports);
    if (!exports)
      error("out of memory");
  }
  bool data = force_data;
  if (!is_def && y->def && y->def->sec)
    data = !(y->def->sec->flags & SECF_EXEC);
  exports[nexports].name = name;
  exports[nexports].sym = y;
  exports[nexports].data = data;
  nexports++;
}

static int cmp_export(const void *a, const void *b) {
  return strcmp(((const Export *)a)->name, ((const Export *)b)->name);
}

static bool export_all_skip(Sym *y) {
  char *n = y->name;
  if (startswith(n, "__imp_") || !strcmp(n, "__ImageBase") || !strcmp(n, "DllMain") ||
      !strcmp(n, "_DllMainCRTStartup") || !strcmp(n, "DllMainCRTStartup") ||
      !strcmp(n, "mainCRTStartup") || !strcmp(n, "WinMainCRTStartup") ||
      !strcmp(n, "__dso_handle"))
    return true;
  if (y->def->vis == SV_HIDDEN || y->def->vis == SV_INTERNAL)
    return true;
  // Only what the user's own objects define, not archive members.
  if (!y->def_file || strchr(y->def_file->name, '('))
    return true;
  return false;
}

static void collect_exports(void) {
  // 1. __declspec(dllexport): NUL-separated names in .andoc.exports.
  for (int i = 0; i < nfiles; i++) {
    if (!files[i]->obj)
      continue;
    ObjFile *o = files[i]->obj;
    for (int j = 0; j < o->nsecs; j++) {
      ObjSection *s = o->secs[j];
      if (strcmp(s->name, ".andoc.exports"))
        continue;
      char *d = (char *)s->data.data;
      size_t len = s->data.len;
      for (size_t k = 0; k < len;) {
        char *n = d + k;
        size_t l = strnlen(n, len - k);
        if (l)
          add_export(xstrndup(n, l), xstrndup(n, l), false, false);
        k += l + 1;
      }
    }
  }
  // 2. --export-all-symbols
  if (opts->export_all) {
    for (int i = 0; i < nallsyms; i++) {
      Sym *y = allsyms[i];
      if (y->local || !y->def || !y->def->sec || y->def->is_abs || export_all_skip(y))
        continue;
      add_export(y->name, y->name, false, false);
    }
  }
  // 3. .def given on the command line
  for (int i = 0; i < nexp_defs; i++) {
    DefEnt *e = &exp_defs[i];
    if (strchr(e->internal, '.') && strcmp(e->internal, e->name))
      error("forwarded export '%s=%s' is not supported", e->name, e->internal);
    add_export(e->name, e->internal, e->data, true);
  }
  qsort(exports, nexports, sizeof(Export), cmp_export);
}

// ---------------------------------------------------------------------------
// The link
// ---------------------------------------------------------------------------

typedef struct {
  char name[9];
  uint32_t rva, vsize, rawoff, rawsize, chars;
  uint8_t *data;   // rawsize bytes (NULL for .bss)
} PSec;

static PSec psecs[10];
static int npsecs;

static PSec *new_psec(char *name, uint32_t chars) {
  PSec *s = &psecs[npsecs++];
  strncpy(s->name, name, 8);
  s->chars = chars;
  return s;
}

static uint64_t image_base;
static OSec *os_text, *os_rdata, *os_data, *os_bss, *os_pdata;
static uint64_t text_end, rdata_ro_end, preinit_s, preinit_e, init_s, init_e, fini_s, fini_e;
static uint64_t data_end_off, bss_size;

typedef struct {
  uint32_t rva;
  uint32_t type;
} BaseReloc;
static BaseReloc *brelocs;
static int nbrelocs, capbrelocs;

static void add_base_reloc(uint64_t va, int type) {
  if (nbrelocs == capbrelocs) {
    capbrelocs = capbrelocs ? capbrelocs * 2 : 1024;
    brelocs = realloc(brelocs, sizeof(BaseReloc) * capbrelocs);
    if (!brelocs)
      error("out of memory");
  }
  brelocs[nbrelocs].rva = (uint32_t)(va - image_base);
  brelocs[nbrelocs].type = type;
  nbrelocs++;
}

static int cmp_brel(const void *a, const void *b) {
  const BaseReloc *x = a, *y = b;
  return x->rva < y->rva ? -1 : x->rva > y->rva;
}

// Marks every symbol that an alive section's relocations refer to.
static void mark_referenced(void) {
  for (int i = 0; i < nisecs; i++) {
    ISec *is = isecs[i];
    if (!is->alive)
      continue;
    ObjSection *s = is->sec;
    for (int k = 0; k < s->nrelocs; k++) {
      ObjReloc *r = &s->relocs[k];
      if (r->type == R_X86_64_NONE || !r->sym)
        continue;
      Sym *y = r->sym->link_data;
      if (y)
        y->referenced = true;
    }
  }
}

static bool has_def(Sym *y) { return y->def || y->common; }

// The startup object (crt0.o) calls main, wmain, WinMain, wWinMain and DllMain
// from the startup function for each kind of program; only one of those
// functions exists in any program. A reference to one of them that comes only
// from crt0.o is therefore treated as weak (the value is 0).
static bool crt0_weak_ref(Sym *y) {
  static const char *names[] = {"main", "wmain", "WinMain", "wWinMain", "DllMain", NULL};
  bool listed = false;
  for (int i = 0; names[i]; i++)
    if (!strcmp(y->name, names[i]))
      listed = true;
  if (!listed)
    return false;
  bool any = false;
  for (int i = 0; i < nisecs; i++) {
    ISec *is = isecs[i];
    if (!is->alive)
      continue;
    ObjSection *s = is->sec;
    for (int k = 0; k < s->nrelocs; k++) {
      ObjReloc *r = &s->relocs[k];
      if (!r->sym || r->sym->link_data != y)
        continue;
      char *f = is->file ? is->file->name : "";
      size_t n = strlen(f);
      if (n < 6 || strcmp(f + n - 6, "crt0.o") || (n > 6 && !is_path_sep(f[n - 7])))
        return false;
      any = true;
    }
  }
  return any;
}

// Gives linker-defined and imported symbols their kind; reports undefined
// references.
static void resolve_special(void) {
  for (int i = 0; i < nallsyms; i++) {
    Sym *y = allsyms[i];
    if (y->local || has_def(y) || !y->referenced)
      continue;
    char *n = y->name;
    if (!strcmp(n, "__ImageBase") || !strcmp(n, "__dso_handle"))
      y->lkind = PL_IMAGEBASE;
    else if (!strcmp(n, "__init_array_start"))
      y->lkind = PL_INIT_START;
    else if (!strcmp(n, "__init_array_end"))
      y->lkind = PL_INIT_END;
    else if (!strcmp(n, "__fini_array_start"))
      y->lkind = PL_FINI_START;
    else if (!strcmp(n, "__fini_array_end"))
      y->lkind = PL_FINI_END;
    else if (!strcmp(n, "__preinit_array_start"))
      y->lkind = PL_PREINIT_START;
    else if (!strcmp(n, "__preinit_array_end"))
      y->lkind = PL_PREINIT_END;
    else if (!strcmp(n, "_etext") || !strcmp(n, "etext") || !strcmp(n, "__etext"))
      y->lkind = PL_ETEXT;
    else if (!strcmp(n, "_edata") || !strcmp(n, "edata"))
      y->lkind = PL_EDATA;
    else if (!strcmp(n, "__bss_start"))
      y->lkind = PL_BSS_START;
    else if (!strcmp(n, "_end") || !strcmp(n, "end"))
      y->lkind = PL_END;
    if (y->lkind)
      continue;

    ImpSym *im = NULL;
    bool via_imp = startswith(n, "__imp_");
    im = hashmap_get(&imp_by_name, via_imp ? n + 6 : n);
    if (im) {
      if (!via_imp && im->data)
        error("%s: '%s' is data exported by %s; refer to it through __imp_%s "
              "(declare it __declspec(dllimport))",
              y->ref_file ? y->ref_file->name : "<unknown>", n, im->dll->name, n);
      y->pe = im;
      y->lkind = via_imp ? PL_IAT : PL_THUNK;
      if (!im->used) {
        im->used = true;
        ImpDll *d = im->dll;
        if (d->nused == d->cap) {
          d->cap = d->cap ? d->cap * 2 : 16;
          d->used = realloc(d->used, sizeof(ImpSym *) * d->cap);
        }
        d->used[d->nused++] = im;
      }
      if (!via_imp)
        im->thunk = true;
      continue;
    }
    if (y->strong_undef && !crt0_weak_ref(y))
      error("%s: undefined reference to '%s'", y->ref_file ? y->ref_file->name : "<unknown>", n);
    // weak and unresolved: its value is 0
  }
}

static uint64_t sym_va(Sym *y) {
  if (y->def)
    goto def;
  if (y->pe) {
    ImpSym *im = y->pe;
    return y->lkind == PL_IAT ? im->iat_va : im->thunk_va;
  }
  switch (y->lkind) {
  case PL_IMAGEBASE: return image_base;
  case PL_INIT_START: return os_rdata ? os_rdata->addr + init_s : 0;
  case PL_INIT_END: return os_rdata ? os_rdata->addr + init_e : 0;
  case PL_FINI_START: return os_rdata ? os_rdata->addr + fini_s : 0;
  case PL_FINI_END: return os_rdata ? os_rdata->addr + fini_e : 0;
  case PL_PREINIT_START: return os_rdata ? os_rdata->addr + preinit_s : 0;
  case PL_PREINIT_END: return os_rdata ? os_rdata->addr + preinit_e : 0;
  case PL_ETEXT: return os_text ? os_text->addr + text_end : 0;
  case PL_EDATA: return os_data ? os_data->addr + data_end_off : (os_rdata ? os_rdata->addr + os_rdata->size : 0);
  case PL_BSS_START: return os_bss ? os_bss->addr : (os_data ? os_data->addr + data_end_off : 0);
  case PL_END: return os_bss ? os_bss->addr + bss_size : (os_data ? os_data->addr + data_end_off : 0);
  }
  return 0;
def:
  if (y->def->is_abs)
    return y->def->value;
  ISec *is = y->def->sec ? y->def->sec->link_data : NULL;
  if (!is || !is->out)
    return 0;
  return is->out->addr + is->off + y->def->value;
}

static uint64_t objsym_va(ObjSymbol *s) {
  if (s->is_abs)
    return s->value;
  ISec *is = s->sec ? s->sec->link_data : NULL;
  if (!is || !is->out)
    return 0;
  return is->out->addr + is->off + s->value;
}

static const char *reloc_name(int t) {
  switch (t) {
  case R_X86_64_GOT32: return "R_X86_64_GOT32";
  case R_X86_64_GOTPCREL: return "R_X86_64_GOTPCREL";
  case R_X86_64_GOTPCRELX: return "R_X86_64_GOTPCRELX";
  case R_X86_64_REX_GOTPCRELX: return "R_X86_64_REX_GOTPCRELX";
  case R_X86_64_GOTPC32: return "R_X86_64_GOTPC32";
  case R_X86_64_GOTOFF64: return "R_X86_64_GOTOFF64";
  case 27: return "R_X86_64_GOT64";
  case 28: return "R_X86_64_GOTPCREL64";
  case 29: return "R_X86_64_GOTPC64";
  case 30: return "R_X86_64_GOTPLT64";
  case 31: return "R_X86_64_PLTOFF64";
  case R_X86_64_TLSGD: return "R_X86_64_TLSGD";
  case R_X86_64_TLSLD: return "R_X86_64_TLSLD";
  case R_X86_64_DTPOFF32: return "R_X86_64_DTPOFF32";
  case R_X86_64_GOTTPOFF: return "R_X86_64_GOTTPOFF";
  case R_X86_64_TPOFF32: return "R_X86_64_TPOFF32";
  case R_X86_64_DTPOFF64: return "R_X86_64_DTPOFF64";
  case R_X86_64_TPOFF64: return "R_X86_64_TPOFF64";
  }
  return NULL;
}

// Sections whose R_X86_64_32 relocations are image-relative
// (IMAGE_REL_AMD64_ADDR32NB): the Windows unwind tables that the compiler
// emits as ELF (see win_unwind_emit and docs/DESIGN.md).
static bool is_unwind_sec(ObjSection *s) {
  return name_is(s->name, ".pdata") || name_is(s->name, ".xdata");
}

static int cmp_pdata(const void *a, const void *b) {
  const uint8_t *x = a, *y = b;
  uint32_t u = x[0] | x[1] << 8 | x[2] << 16 | (uint32_t)x[3] << 24;
  uint32_t v = y[0] | y[1] << 8 | y[2] << 16 | (uint32_t)y[3] << 24;
  return u < v ? -1 : u > v;
}

// The address of a weak symbol that nothing defines is 0, which no rip-relative
// operand reaches: lea foo(%rip),%reg becomes mov $0,%reg, of the same size.
static bool relax_null(uint8_t *loc, uint64_t at, uint8_t opcode) {
  if (at < 3 || (loc[-3] & 0xfb) != 0x48 || loc[-2] != opcode || (loc[-1] & 0xc7) != 0x05)
    return false;
  loc[-1] = (uint8_t)(0xc0 | (loc[-1] >> 3 & 7));
  loc[-2] = 0xc7;
  loc[-3] = (uint8_t)(0x48 | (loc[-3] >> 2 & 1));
  wr32(loc, 0);
  return true;
}

static void apply_relocs(ISec *is, uint8_t *img, uint64_t file_of_sec) {
  ObjSection *s = is->sec;
  char *file = is->file ? is->file->name : "<linker>";
  for (int i = 0; i < s->nrelocs; i++) {
    ObjReloc *r = &s->relocs[i];
    if (r->type == R_X86_64_NONE || !r->sym)
      continue;
    Sym *y = r->sym->link_data;
    if (!y)
      continue;
    uint64_t P = is->out->addr + is->off + r->offset;
    uint8_t *loc = img + file_of_sec + is->off + r->offset;
    int64_t A = r->addend;
    uint64_t S = sym_va(y);
    bool unresolved = !y->def && !y->pe && !y->lkind;   // weak undefined: 0
    bool is_abs = y->def && y->def->is_abs;
    int64_t v;
    switch (r->type) {
    case R_X86_64_64:
      wr64(loc, S + A);
      if (!unresolved && !is_abs)
        add_base_reloc(P, IMAGE_REL_BASED_DIR64);
      break;
    case R_X86_64_PC32:
    case R_X86_64_PLT32:
      if (unresolved && A == -4 && relax_null(loc, r->offset, 0x8d))
        break;
      if (unresolved)
        S = P - A;  // a call to a missing weak function falls through
      v = (int64_t)(S + A - P);
      if (v != (int32_t)v)
        error("%s: relocation R_X86_64_PC32 against '%s' is out of range", file, y->name);
      wr32(loc, (uint32_t)v);
      break;
    case R_X86_64_PC64:
      wr64(loc, S + A - P);
      break;
    case R_X86_64_32:
      if (is_unwind_sec(s)) {
        // .pdata/.xdata: R_X86_64_32 means IMAGE_REL_AMD64_ADDR32NB, an
        // image-relative address (RVA); no base relocation. A reference to
        // a discarded section writes 0 (pe_link drops such .pdata entries).
        ISec *ts = y->def && y->def->sec ? y->def->sec->link_data : NULL;
        if (!y->def || y->def->is_abs || !ts || !ts->out || !ts->alive) {
          wr32(loc, 0);
          break;
        }
        uint64_t rva = S + A - image_base;
        if (rva > 0xffffffffu)
          error("%s: image-relative relocation against '%s' is out of range", file, y->name);
        wr32(loc, (uint32_t)rva);
        break;
      }
      // fallthrough
    case R_X86_64_32S: {
      int64_t val = (int64_t)(S + A);
      bool ok = r->type == R_X86_64_32 ? (uint64_t)val <= 0xffffffffu : val == (int32_t)val;
      if (!ok)
        error("%s: relocation %s against '%s' needs a 32-bit absolute address, but the "
              "image is based at 0x%llx (Windows code must be position-independent of "
              "absolute 32-bit addresses; use --image-base below 2 GiB if unavoidable)",
              file, r->type == R_X86_64_32 ? "R_X86_64_32" : "R_X86_64_32S", y->name,
              (unsigned long long)image_base);
      wr32(loc, (uint32_t)val);
      if (!unresolved && !is_abs)
        add_base_reloc(P, IMAGE_REL_BASED_HIGHLOW);
      break;
    }
    case R_X86_64_GOTPCREL:
    case R_X86_64_GOTPCRELX:
    case R_X86_64_REX_GOTPCRELX:
      // There is no GOT on Windows. The usual linker relaxation applies: a
      // load of the GOT slot (mov foo@GOTPCREL(%rip),%reg) becomes the
      // address itself (lea foo(%rip),%reg), and a call through it a direct
      // call. Code generated without -fPIC (target.pic is false) has none of
      // these; anything else is an error.
      if (unresolved && relax_null(loc, r->offset, 0x8b))
        break;
      if (loc - 2 >= img && loc[-2] == 0x8b && !unresolved) {
        loc[-2] = 0x8d;
      } else if (loc - 2 >= img && loc[-2] == 0xff && loc[-1] == 0x15 && !unresolved &&
                 r->type != R_X86_64_GOTPCREL) {
        loc[-2] = 0x67;
        loc[-1] = 0xe8;
      } else {
        error("%s: relocation %s against '%s': GOT and TLS relocations are not "
              "supported on Windows (compile without -fPIC)", file,
              reloc_name(r->type), y->name);
      }
      v = (int64_t)(S + A - P);
      if (v != (int32_t)v)
        error("%s: relocation against '%s' is out of range", file, y->name);
      wr32(loc, (uint32_t)v);
      break;
    case R_X86_64_SIZE32:
      wr32(loc, (uint32_t)((y->def ? y->def->size : 0) + A));
      break;
    case R_X86_64_SIZE64:
      wr64(loc, (y->def ? y->def->size : 0) + A);
      break;
    default: {
      const char *rn = reloc_name(r->type);
      if (rn)
        error("%s: relocation %s against '%s': GOT and TLS relocations are not "
              "supported on Windows (compile without -fPIC; thread-local variables use "
              "emulated TLS)", file, rn, y->name);
      error("%s: unsupported relocation type %d against '%s'", file, r->type, y->name);
    }
    }
  }
}

static uint32_t compute_checksum(uint8_t *img, size_t len, size_t cksum_off) {
  uint64_t sum = 0;
  for (size_t i = 0; i < len; i += 2) {
    if (i >= cksum_off && i < cksum_off + 4)
      continue;
    uint32_t w = img[i];
    if (i + 1 < len)
      w |= (uint32_t)img[i + 1] << 8;
    sum += w;
    sum = (sum & 0xffff) + (sum >> 16);
  }
  sum = (sum & 0xffff) + (sum >> 16);
  sum &= 0xffff;
  return (uint32_t)(sum + len);
}

static char *def_path_for(char *spec) {
  size_t n = strlen(spec);
  if (n > 4 && !strcmp(spec + n - 4, ".def"))
    return spec;
  // libfoo.dll.a / libfoo.a / anything else: write foo.def next to it.
  char *dir = xstrndup(spec, strlen(spec));
  char *slash = last_path_sep(dir);
  char *b = slash ? slash + 1 : dir;
  char *name = xstrndup(b, strlen(b));
  if (startswith(name, "lib"))
    name += 3;
  size_t l = strlen(name);
  if (l > 6 && !strcmp(name + l - 6, ".dll.a"))
    name[l - 6] = 0;
  else if (l > 2 && !strcmp(name + l - 2, ".a"))
    name[l - 2] = 0;
  if (slash)
    *slash = 0;
  return slash ? format("%s/%s.def", dir, name) : format("%s.def", name);
}

static void write_def_file(char *path, char *dllname) {
  FILE *fp = fopen(path, "w");
  if (!fp)
    error("cannot open %s for writing", path);
  fprintf(fp, "LIBRARY %s\nEXPORTS\n", dllname);
  for (int i = 0; i < nexports; i++)
    fprintf(fp, "    %s%s\n", exports[i].name, exports[i].data ? " DATA" : "");
  fclose(fp);
}

static Sym *defined_sym(char *name) {
  Sym *y = hashmap_get(&symtab, name);
  return y && y->def && !y->def->is_abs ? y : NULL;
}

static char *pick_entry(LinkOptions *o, bool dll) {
  if (o->entry)
    return o->entry;
  if (dll) {
    if (defined_sym("_DllMainCRTStartup"))
      return "_DllMainCRTStartup";
    if (defined_sym("DllMainCRTStartup"))
      return "DllMainCRTStartup";
    if (defined_sym("DllMain"))
      return "DllMain";   // no CRT: DllMain has the entry point's signature
    return NULL;
  }
  if (defined_sym("WinMain") && defined_sym("WinMainCRTStartup"))
    return "WinMainCRTStartup";
  if (defined_sym("wWinMain") && defined_sym("wWinMainCRTStartup"))
    return "wWinMainCRTStartup";
  if (defined_sym("wmain") && defined_sym("wmainCRTStartup"))
    return "wmainCRTStartup";
  return "mainCRTStartup";
}

// Makes the entry symbol an undefined reference before archives are pulled, so
// the startup function (mainCRTStartup, WinMainCRTStartup, _DllMainCRTStartup)
// brings in its own archive member of the runtime.
void pe_prepare_entry(LinkOptions *o) {
  char *name = NULL;
  if (o->entry)
    name = o->entry;
  else if (o->shared) {
    if (link_archive_has("_DllMainCRTStartup"))
      name = "_DllMainCRTStartup";
  } else if (!o->no_startfiles) {
    name = "mainCRTStartup";
    if (defined_sym("WinMain"))
      name = "WinMainCRTStartup";
    else if (defined_sym("wWinMain"))
      name = "wWinMainCRTStartup";
    else if (defined_sym("wmain"))
      name = "wmainCRTStartup";
  }
  if (!name)
    return;
  Sym *y = get_sym(name);
  if (!y->def && !y->common) {
    y->undef = true;
    y->strong_undef = true;
  }
}

int pe_link(LinkOptions *o) {
  if (out_machine != EM_X86_64)
    error("Windows output supports x86_64 objects only");
  bool dll = o->shared;
  image_base = o->image_base ? o->image_base : dll ? 0x180000000ull : 0x140000000ull;
  if (image_base & 0xffff)
    error("image base 0x%llx is not a multiple of 64 KiB", (unsigned long long)image_base);

  classify();
  mark_referenced();
  resolve_special();
  if (dll)
    collect_exports();

  // ---- section layout (RVAs) ----
  int nthunks = 0;
  for (int i = 0; i < nimp_dlls; i++)
    for (int k = 0; k < imp_dlls[i]->nused; k++)
      if (imp_dlls[i]->used[k]->thunk)
        nthunks++;

  uint64_t text_sz = place(&L_text, os_text = zalloc(sizeof(OSec)), 0);
  text_end = text_sz;
  uint64_t thunk_off = align_to(text_sz, 8);
  text_sz = thunk_off + (uint64_t)nthunks * 8;

  os_rdata = zalloc(sizeof(OSec));
  uint64_t ro = place(&L_ro, os_rdata, 0);
  rdata_ro_end = ro;
  ro = align_to(ro, 8);
  preinit_s = ro;
  ro = place(&L_preinit, os_rdata, ro);
  preinit_e = ro;
  ro = align_to(ro, 8);
  init_s = ro;
  ro = place(&L_init, os_rdata, ro);
  init_e = ro;
  ro = align_to(ro, 8);
  fini_s = ro;
  ro = place(&L_fini, os_rdata, ro);
  fini_e = ro;
  uint64_t rdata_sz = ro ? ro : 8;   // never empty: __init_array_start etc. point into it

  // .pdata: RUNTIME_FUNCTION entries (12 bytes, 4-byte aligned).
  os_pdata = zalloc(sizeof(OSec));
  uint64_t pdata_sz = place(&L_pdata, os_pdata, 0);

  os_data = zalloc(sizeof(OSec));
  uint64_t data_sz = place(&L_data, os_data, 0);
  data_end_off = data_sz;
  os_bss = zalloc(sizeof(OSec));
  bss_size = place(&L_bss, os_bss, 0);

  // Imports: used symbols of each DLL, in order.
  int ndlls = 0, nslots = 0;
  uint64_t hn_total = 0, dn_total = 0;
  for (int i = 0; i < nimp_dlls; i++) {
    ImpDll *d = imp_dlls[i];
    if (!d->nused)
      continue;
    ndlls++;
    d->first_slot = nslots;
    for (int k = 0; k < d->nused; k++) {
      d->used[k]->slot = nslots + k;
      hn_total += align_to(2 + strlen(d->used[k]->name) + 1, 2);
    }
    nslots += d->nused + 1;
    dn_total += strlen(d->name) + 1;
  }
  uint64_t idata_desc = 0, idata_ilt = (uint64_t)(ndlls + 1) * 20;
  uint64_t idata_iat = idata_ilt + (uint64_t)nslots * 8;
  uint64_t idata_hn = idata_iat + (uint64_t)nslots * 8;
  uint64_t idata_dn = idata_hn + hn_total;
  uint64_t idata_sz = ndlls ? idata_dn + dn_total : 0;

  // Exports
  char *dll_base_name = base_of(o->output);
  uint64_t edata_sz = 0;
  if (nexports) {
    edata_sz = 40 + (uint64_t)nexports * 10 + strlen(dll_base_name) + 1;
    for (int i = 0; i < nexports; i++)
      edata_sz += strlen(exports[i].name) + 1;
  }

  // Section table
  PSec *s_text = NULL, *s_rdata = NULL, *s_data = NULL, *s_bss = NULL, *s_idata = NULL,
       *s_edata = NULL, *s_reloc, *s_pdata = NULL;
  if (text_sz)
    s_text = new_psec(".text", IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ);
  if (rdata_sz)
    s_rdata = new_psec(".rdata", IMAGE_SCN_CNT_INIT | IMAGE_SCN_MEM_READ);
  if (pdata_sz)
    s_pdata = new_psec(".pdata", IMAGE_SCN_CNT_INIT | IMAGE_SCN_MEM_READ);
  if (data_sz)
    s_data = new_psec(".data", IMAGE_SCN_CNT_INIT | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE);
  if (bss_size)
    s_bss = new_psec(".bss", IMAGE_SCN_CNT_UNINIT | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE);
  if (idata_sz)
    s_idata = new_psec(".idata", IMAGE_SCN_CNT_INIT | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE);
  if (edata_sz)
    s_edata = new_psec(".edata", IMAGE_SCN_CNT_INIT | IMAGE_SCN_MEM_READ);
  s_reloc = new_psec(".reloc", IMAGE_SCN_CNT_INIT | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_DISCARDABLE);

  uint64_t hdr_size = align_to(PE_DOS_SIZE + 4 + 20 + PE_OPT_SIZE + 40 * npsecs, PE_FILE_ALIGN);
  uint32_t rva = PE_SEC_ALIGN, raw = (uint32_t)hdr_size;
  struct { PSec *s; uint64_t size; bool nobits; } lay[] = {
      {s_text, text_sz, false}, {s_rdata, rdata_sz, false}, {s_pdata, pdata_sz, false},
      {s_data, data_sz, false},
      {s_bss, bss_size, true},  {s_idata, idata_sz, false}, {s_edata, edata_sz, false},
  };
  for (unsigned i = 0; i < sizeof(lay) / sizeof(lay[0]); i++) {
    PSec *s = lay[i].s;
    if (!s)
      continue;
    s->rva = rva;
    s->vsize = (uint32_t)lay[i].size;
    rva = (uint32_t)align_to(rva + s->vsize, PE_SEC_ALIGN);
    if (!lay[i].nobits) {
      s->rawoff = raw;
      s->rawsize = (uint32_t)align_to(s->vsize, PE_FILE_ALIGN);
      raw += s->rawsize;
      s->data = zalloc(s->rawsize ? s->rawsize : 1);
    }
  }
  s_reloc->rva = rva;  // size is set once the relocations are known

  if (s_text) {
    os_text->addr = image_base + s_text->rva;
    os_text->off = s_text->rawoff;
  }
  if (s_rdata) { os_rdata->addr = image_base + s_rdata->rva; os_rdata->off = s_rdata->rawoff; os_rdata->size = rdata_sz; }
  if (s_data) { os_data->addr = image_base + s_data->rva; os_data->off = s_data->rawoff; }
  if (s_pdata) { os_pdata->addr = image_base + s_pdata->rva; os_pdata->off = s_pdata->rawoff; }
  if (s_bss) os_bss->addr = image_base + s_bss->rva;

  // Import symbol addresses
  for (int i = 0; i < nimp_dlls; i++) {
    ImpDll *d = imp_dlls[i];
    uint64_t th = 0;
    (void)th;
    for (int k = 0; k < d->nused; k++)
      d->used[k]->iat_va = image_base + s_idata->rva + idata_iat + 8 * (uint64_t)d->used[k]->slot;
  }
  {
    uint64_t t = thunk_off;
    for (int i = 0; i < nimp_dlls; i++)
      for (int k = 0; k < imp_dlls[i]->nused; k++) {
        ImpSym *im = imp_dlls[i]->used[k];
        if (im->thunk) {
          im->thunk_va = image_base + s_text->rva + t;
          t += 8;
        }
      }
  }

  // ---- contents ----
  struct { OSec *os; PSec *ps; ISecList *lists[5]; } groups[] = {
      {os_text, s_text, {&L_text}},
      {os_rdata, s_rdata, {&L_ro, &L_preinit, &L_init, &L_fini}},
      {os_data, s_data, {&L_data}},
      {os_pdata, s_pdata, {&L_pdata}},
  };
  for (unsigned g = 0; g < 4; g++) {
    if (!groups[g].ps)
      continue;
    for (int li = 0; li < 5 && groups[g].lists[li]; li++) {
      ISecList *l = groups[g].lists[li];
      for (int i = 0; i < l->n; i++) {
        ISec *is = l->v[i];
        size_t n = obj_sec_size(is->sec);
        if (n)
          memcpy(groups[g].ps->data + is->off, is->sec->data.data, n);
      }
    }
  }
  // Thunks: jmp *[rip+disp32]
  if (nthunks) {
    uint64_t t = thunk_off;
    for (int i = 0; i < nimp_dlls; i++)
      for (int k = 0; k < imp_dlls[i]->nused; k++) {
        ImpSym *im = imp_dlls[i]->used[k];
        if (!im->thunk)
          continue;
        uint8_t *p = s_text->data + t;
        p[0] = 0xff;
        p[1] = 0x25;
        wr32(p + 2, (uint32_t)(int32_t)(im->iat_va - (im->thunk_va + 6)));
        p[6] = p[7] = 0xcc;
        t += 8;
      }
  }
  for (uint64_t t = text_end; t < thunk_off && s_text; t++)
    s_text->data[t] = 0xcc;

  // Relocations
  for (unsigned g = 0; g < 4; g++) {
    if (!groups[g].ps)
      continue;
    for (int li = 0; li < 5 && groups[g].lists[li]; li++) {
      ISecList *l = groups[g].lists[li];
      for (int i = 0; i < l->n; i++) {
        ISec *is = l->v[i];
        // data pointer: the section buffer; offsets inside are is->off + r->offset
        apply_relocs(is, groups[g].ps->data, 0);
      }
    }
  }

  // ---- .pdata ----
  // Entries of discarded functions (begin and end 0) are dropped; the rest
  // are sorted by begin RVA, as the exception directory requires, and must
  // not overlap.
  uint32_t pdata_used = 0;
  if (s_pdata) {
    uint8_t *b = s_pdata->data;
    uint64_t n = 0;
    for (int i = 0; i < L_pdata.n; i++) {
      ISec *is = L_pdata.v[i];
      uint64_t sz = obj_sec_size(is->sec);
      if (sz % 12 || is->off % 4)
        error("%s: section .pdata is not a table of 12-byte entries",
              is->file ? is->file->name : "<linker>");
      for (uint64_t k = 0; k < sz; k += 12) {
        uint8_t *e = b + is->off + k;
        uint32_t beg = e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24;
        uint32_t end = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
        if (!beg && !end)
          continue;
        memmove(b + 12 * n, e, 12);
        n++;
      }
    }
    qsort(b, n, 12, cmp_pdata);
    for (uint64_t k = 1; k < n; k++) {
      uint8_t *e = b + 12 * (k - 1);
      uint32_t end = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
      uint32_t beg = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
      if (end > beg)
        error("overlapping .pdata entries at RVA 0x%x", beg);
    }
    memset(b + 12 * n, 0, s_pdata->rawsize - 12 * n);
    pdata_used = (uint32_t)(12 * n);
  }

  // ---- .idata ----
  if (s_idata) {
    uint8_t *b = s_idata->data;
    uint32_t base_rva = s_idata->rva;
    uint64_t hn = idata_hn, dn = idata_dn;
    int di = 0;
    for (int i = 0; i < nimp_dlls; i++) {
      ImpDll *d = imp_dlls[i];
      if (!d->nused)
        continue;
      uint8_t *desc = b + idata_desc + 20 * (uint64_t)di++;
      wr32(desc, base_rva + idata_ilt + 8 * (uint64_t)d->first_slot);
      wr32(desc + 12, base_rva + (uint32_t)dn);
      wr32(desc + 16, base_rva + idata_iat + 8 * (uint64_t)d->first_slot);
      strcpy((char *)b + dn, d->name);
      dn += strlen(d->name) + 1;
      for (int k = 0; k < d->nused; k++) {
        ImpSym *im = d->used[k];
        wr16(b + hn, 0);
        strcpy((char *)b + hn + 2, im->name);
        uint64_t slot = 8 * (uint64_t)im->slot;
        wr64(b + idata_ilt + slot, base_rva + hn);
        wr64(b + idata_iat + slot, base_rva + hn);
        hn += align_to(2 + strlen(im->name) + 1, 2);
      }
    }
  }

  // ---- .edata ----
  if (s_edata) {
    uint8_t *b = s_edata->data;
    uint32_t base_rva = s_edata->rva;
    uint64_t eat = 40, npt = eat + 4 * (uint64_t)nexports, ot = npt + 4 * (uint64_t)nexports;
    uint64_t str = ot + 2 * (uint64_t)nexports;
    wr32(b + 12, base_rva + (uint32_t)str);   // name of the DLL
    strcpy((char *)b + str, dll_base_name);
    str += strlen(dll_base_name) + 1;
    wr32(b + 16, 1);                           // ordinal base
    wr32(b + 20, nexports);
    wr32(b + 24, nexports);
    wr32(b + 28, base_rva + (uint32_t)eat);
    wr32(b + 32, base_rva + (uint32_t)npt);
    wr32(b + 36, base_rva + (uint32_t)ot);
    for (int i = 0; i < nexports; i++) {
      uint64_t va = sym_va(exports[i].sym);
      wr32(b + eat + 4 * (uint64_t)i, (uint32_t)(va - image_base));
      wr32(b + npt + 4 * (uint64_t)i, base_rva + (uint32_t)str);
      wr16(b + ot + 2 * (uint64_t)i, i);
      strcpy((char *)b + str, exports[i].name);
      str += strlen(exports[i].name) + 1;
    }
  }

  // ---- .reloc ----
  qsort(brelocs, nbrelocs, sizeof(BaseReloc), cmp_brel);
  ByteBuf rb = {0};
  for (int i = 0; i < nbrelocs;) {
    uint32_t page = brelocs[i].rva & ~0xfffu;
    int j = i;
    while (j < nbrelocs && (brelocs[j].rva & ~0xfffu) == page)
      j++;
    uint32_t cnt = j - i;
    uint32_t size = 8 + 2 * cnt;
    if (size % 4)
      size += 2;
    buf_u32(&rb, page);
    buf_u32(&rb, size);
    for (int k = i; k < j; k++)
      buf_u16(&rb, (brelocs[k].type << 12) | (brelocs[k].rva & 0xfff));
    if ((8 + 2 * cnt) % 4)
      buf_u16(&rb, 0);
    i = j;
  }
  if (!rb.len) {
    // No relocations: an empty block keeps the image rebasable for ASLR.
    buf_u32(&rb, s_reloc->rva);
    buf_u32(&rb, 12);
    buf_u32(&rb, 0);
  }
  s_reloc->vsize = (uint32_t)rb.len;
  s_reloc->rawoff = raw;
  s_reloc->rawsize = (uint32_t)align_to(rb.len, PE_FILE_ALIGN);
  s_reloc->data = zalloc(s_reloc->rawsize);
  memcpy(s_reloc->data, rb.data, rb.len);
  raw += s_reloc->rawsize;
  uint32_t image_size = (uint32_t)align_to(s_reloc->rva + s_reloc->vsize, PE_SEC_ALIGN);

  // ---- entry point ----
  char *entry_name = pick_entry(o, dll);
  uint32_t entry_rva = 0;
  if (entry_name) {
    Sym *e = hashmap_get(&symtab, entry_name);
    if (!e || !e->def || e->def->is_abs) {
      if (!dll || o->entry)
        error("entry symbol '%s' is not defined (link the startup object or use -e)",
              entry_name);
    } else {
      entry_rva = (uint32_t)(sym_va(e) - image_base);
    }
  } else if (!dll) {
    error("no entry point");
  }

  // ---- headers ----
  uint64_t total = raw;
  uint8_t *img = zalloc(total);
  static const uint8_t dos_stub[] = {
      0x0e, 0x1f, 0xba, 0x0e, 0x00, 0xb4, 0x09, 0xcd, 0x21, 0xb8, 0x01, 0x4c, 0xcd, 0x21};
  memcpy(img, "MZ", 2);
  wr16(img + 2, 0x80);   // bytes in the last page
  wr16(img + 4, 1);      // pages
  wr16(img + 8, 4);      // header paragraphs
  wr16(img + 0x10, 0xb8);   // initial SP
  wr16(img + 0x18, 0x40);   // relocation table offset
  wr32(img + 0x3c, PE_DOS_SIZE);
  memcpy(img + 0x40, dos_stub, sizeof(dos_stub));
  memcpy(img + 0x40 + sizeof(dos_stub), "This program cannot be run in DOS mode.\r\r\n$", 43);

  uint8_t *pe = img + PE_DOS_SIZE;
  memcpy(pe, "PE\0\0", 4);
  uint8_t *coff = pe + 4;
  wr16(coff, 0x8664);
  wr16(coff + 2, npsecs);
  wr32(coff + 4, 0);   // TimeDateStamp: 0 keeps the output reproducible
  wr16(coff + 16, PE_OPT_SIZE);
  uint32_t characteristics = 0x0002 | 0x0020;   // EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE
  if (dll)
    characteristics |= 0x2000;
  wr16(coff + 18, characteristics);

  uint32_t size_code = 0, size_idata = 0, size_udata = 0;
  for (int i = 0; i < npsecs; i++) {
    PSec *s = &psecs[i];
    if (s->chars & IMAGE_SCN_CNT_CODE)
      size_code += s->rawsize;
    else if (s->chars & IMAGE_SCN_CNT_UNINIT)
      size_udata += (uint32_t)align_to(s->vsize, PE_FILE_ALIGN);
    else
      size_idata += s->rawsize;
  }
  uint8_t *opt = coff + 20;
  wr16(opt, 0x20b);
  opt[2] = 2;
  opt[3] = 40;
  wr32(opt + 4, size_code);
  wr32(opt + 8, size_idata);
  wr32(opt + 12, size_udata);
  wr32(opt + 16, entry_rva);
  wr32(opt + 20, s_text ? s_text->rva : 0);
  wr64(opt + 24, image_base);
  wr32(opt + 32, PE_SEC_ALIGN);
  wr32(opt + 36, PE_FILE_ALIGN);
  wr16(opt + 40, 6);   // MajorOperatingSystemVersion
  wr16(opt + 48, 6);   // MajorSubsystemVersion
  wr32(opt + 56, image_size);
  wr32(opt + 60, (uint32_t)hdr_size);
  int subsys = o->subsystem ? o->subsystem : 3;
  wr16(opt + 68, subsys);
  uint32_t dllchar = 0x0100;   // NX_COMPAT
  if (!o->no_dynamic_base) {
    dllchar |= 0x0040;         // DYNAMIC_BASE
    if (image_base > 0xffffffffull)
      dllchar |= 0x0020;       // HIGH_ENTROPY_VA
  }
  if (!dll)
    dllchar |= 0x8000;         // TERMINAL_SERVER_AWARE
  wr16(opt + 70, dllchar);
  wr64(opt + 72, o->stack_reserve ? o->stack_reserve : 0x100000);
  wr64(opt + 80, o->stack_commit ? o->stack_commit : 0x1000);
  wr64(opt + 88, o->heap_reserve ? o->heap_reserve : 0x100000);
  wr64(opt + 96, o->heap_commit ? o->heap_commit : 0x1000);
  wr32(opt + 108, 16);
  uint8_t *dd = opt + 112;
  if (s_edata) { wr32(dd, s_edata->rva); wr32(dd + 4, (uint32_t)edata_sz); }
  if (s_idata) {
    wr32(dd + 8, s_idata->rva);
    wr32(dd + 12, (uint32_t)idata_ilt);
    wr32(dd + 12 * 8, s_idata->rva + (uint32_t)idata_iat);
    wr32(dd + 12 * 8 + 4, (uint32_t)nslots * 8);
  }
  if (s_pdata && pdata_used) {   // IMAGE_DIRECTORY_ENTRY_EXCEPTION
    wr32(dd + 3 * 8, s_pdata->rva);
    wr32(dd + 3 * 8 + 4, pdata_used);
  }
  wr32(dd + 5 * 8, s_reloc->rva);
  wr32(dd + 5 * 8 + 4, s_reloc->vsize);

  uint8_t *sh = opt + PE_OPT_SIZE;
  for (int i = 0; i < npsecs; i++) {
    PSec *s = &psecs[i];
    memcpy(sh, s->name, 8);
    wr32(sh + 8, s->vsize);
    wr32(sh + 12, s->rva);
    wr32(sh + 16, s->rawsize);
    wr32(sh + 20, s->rawsize ? s->rawoff : 0);
    wr32(sh + 36, s->chars);
    if (s->data && s->rawsize)
      memcpy(img + s->rawoff, s->data, s->rawsize);
    sh += 40;
  }
  wr32(opt + 64, compute_checksum(img, total, (size_t)(opt + 64 - img)));

  // ---- .def for the DLL ----
  if (dll && o->out_def)
    write_def_file(def_path_for(o->out_def), dll_base_name);

  // ---- write ----
  write_output_file(o->output, img, total, true);
  (void)objsym_va;
  return 0;
}
