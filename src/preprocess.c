// preprocess.c - the C preprocessor: directives, macro expansion (Prosser's
// hideset algorithm), #if evaluation, includes, pragmas and predefined macros.
//
// Overview. pp_run() walks a token list and emits the output list. A macro
// invocation is replaced in place: expand_macro() builds the replacement list
// (arguments are fully expanded unless next to # or ##), gives every token of
// it the invocation's hideset, and splices it in front of the rest of the
// stream, so the replacement is rescanned. Directives are handled when they
// start a line; conditional groups that are false are skipped at the token
// level (skip_group), so the main loop only ever sees live tokens.
#include "andoc.h"

// Forward declarations of functions defined later in this file.
typedef struct Macro Macro;
static Macro *define_from_tokens(Token *t);
static Token *pp_run_mode(Token *tok, bool directives);
static Token *pp_run_for_arg(Token *tok);
static void emit(Token **cur, Token *t);
static Token *directive(Token *hash, Token **cur);
static void expand_embed(Token *tok);
static Token *do_embed(Token *hash, Token *line, Token *rest);
static int has_embed(Token *line);
static int64_t c_attribute_version(Token *t);
static void check_macro(Macro *m, Token *name);

// Defined in tokenize.c (not part of andoc.h): tokenizes text that is not an
// input file, e.g. pasted or stringized text.

StringArray include_paths;
StringArray quote_include_paths;
StringArray system_include_paths;
StringArray included_files;
bool opt_preprocess_only;
char *andoc_resource_dir;
bool opt_pp_asm;

// Builtin function names for __has_builtin (the parser implements them).
const char *andoc_builtin_names[] = {
  "__builtin_memchr",
  "__builtin_expect", "__builtin_expect_with_probability", "__builtin_unreachable",
  "__builtin_LINE", "__builtin_COLUMN", "__builtin_FILE", "__builtin_FUNCTION",
  "__builtin_trap", "__builtin_constant_p", "__builtin_offsetof",
  "__builtin_types_compatible_p", "__builtin_choose_expr", "__builtin_va_start",
  "__builtin_va_end", "__builtin_va_arg", "__builtin_va_copy", "__builtin_va_list",
  "__builtin_alloca", "__builtin_alloca_with_align", "__builtin_assume_aligned", "__builtin_clz", "__builtin_clzl",
  "__builtin_clzll", "__builtin_clzg", "__builtin_ctzg", "__builtin_popcountg", "__builtin_ctz", "__builtin_ctzl", "__builtin_ctzll",
  "__builtin_popcount", "__builtin_popcountl", "__builtin_popcountll", "__builtin_ffs",
  "__builtin_ffsl", "__builtin_ffsll", "__builtin_parity", "__builtin_parityl",
  "__builtin_parityll", "__builtin_clrsb", "__builtin_clrsbl", "__builtin_clrsbll",
  "__builtin_bswap16", "__builtin_bswap32", "__builtin_bswap64",
  "__builtin_addcb", "__builtin_addcs", "__builtin_addc", "__builtin_addcl", "__builtin_addcll",
  "__builtin_subcb", "__builtin_subcs", "__builtin_subc", "__builtin_subcl", "__builtin_subcll",
  "__builtin_add_overflow", "__builtin_sub_overflow", "__builtin_mul_overflow",
  "__builtin_sadd_overflow", "__builtin_saddl_overflow", "__builtin_saddll_overflow",
  "__builtin_uadd_overflow", "__builtin_uaddl_overflow", "__builtin_uaddll_overflow",
  "__builtin_ssub_overflow", "__builtin_ssubl_overflow", "__builtin_ssubll_overflow",
  "__builtin_usub_overflow", "__builtin_usubl_overflow", "__builtin_usubll_overflow",
  "__builtin_smul_overflow", "__builtin_smull_overflow", "__builtin_smulll_overflow",
  "__builtin_umul_overflow", "__builtin_umull_overflow", "__builtin_umulll_overflow",
  "__builtin_andoc_umulh", "__builtin_andoc_insn", "__builtin_andoc_load_insn", "__builtin_andoc_store_insn",
  "__builtin_shuffle", "__builtin_shufflevector", "__builtin_convertvector",
  "__builtin_huge_val", "__builtin_huge_valf", "__builtin_huge_vall", "__builtin_inf",
  "__builtin_inff", "__builtin_infl", "__builtin_nan", "__builtin_nanf", "__builtin_nanl",
  "__builtin_nans", "__builtin_nansf", "__builtin_nansl",
  "__builtin_isnan", "__builtin_isinf", "__builtin_isfinite", "__builtin_isnormal",
  "__builtin_signbit", "__builtin_isinf_sign", "__builtin_fpclassify",
  "__builtin_isgreater", "__builtin_isgreaterequal", "__builtin_isless",
  "__builtin_islessequal", "__builtin_islessgreater", "__builtin_isunordered",
  "__builtin_fabs", "__builtin_fabsf", "__builtin_fabsl", "__builtin_copysign",
  "__builtin_copysignf", "__builtin_copysignl", "__builtin_sqrt", "__builtin_sqrtf",
  "__builtin_memcpy", "__builtin_memmove", "__builtin_memset", "__builtin_memcmp",
  "__builtin_strlen", "__builtin_strcmp", "__builtin_strncmp", "__builtin_strcpy",
  "__builtin_strchr", "__builtin_abort", "__builtin_exit", "__builtin_malloc",
  "__builtin_free", "__builtin_abs", "__builtin_labs", "__builtin_llabs",
  "__builtin_object_size", "__builtin_dynamic_object_size", "__builtin_frame_address",
  "__builtin_return_address", "__builtin___clear_cache", "__builtin_cpu_init", "__builtin_cpu_supports",
  "__builtin_cpu_is", "__builtin_prefetch", "__builtin_classify_type",
  "__atomic_load_n", "__atomic_load", "__atomic_store_n", "__atomic_store",
  "__atomic_exchange_n", "__atomic_exchange", "__atomic_compare_exchange_n",
  "__atomic_compare_exchange", "__atomic_fetch_add", "__atomic_fetch_sub",
  "__atomic_fetch_and", "__atomic_fetch_or", "__atomic_fetch_xor", "__atomic_fetch_nand",
  "__atomic_add_fetch", "__atomic_sub_fetch", "__atomic_and_fetch", "__atomic_or_fetch",
  "__atomic_xor_fetch", "__atomic_nand_fetch", "__atomic_thread_fence",
  "__atomic_signal_fence", "__atomic_always_lock_free", "__atomic_is_lock_free",
  "__atomic_test_and_set", "__atomic_clear", "__sync_synchronize",
  "__sync_fetch_and_add", "__sync_fetch_and_sub", "__sync_fetch_and_and",
  "__sync_fetch_and_or", "__sync_fetch_and_xor", "__sync_add_and_fetch",
  "__sync_sub_and_fetch", "__sync_and_and_fetch", "__sync_or_and_fetch",
  "__sync_xor_and_fetch", "__sync_bool_compare_and_swap",
  "__sync_val_compare_and_swap", "__sync_lock_test_and_set", "__sync_lock_release",
  "__c11_atomic_init", "__c11_atomic_load", "__c11_atomic_store",
  "__c11_atomic_exchange", "__c11_atomic_compare_exchange_strong",
  "__c11_atomic_compare_exchange_weak", "__c11_atomic_fetch_add",
  "__c11_atomic_fetch_sub", "__c11_atomic_fetch_and", "__c11_atomic_fetch_or",
  "__c11_atomic_fetch_xor", "__c11_atomic_thread_fence", "__c11_atomic_signal_fence",
  "__c11_atomic_is_lock_free",
  NULL,
};

// The functions of <math.h> on floating values alone, as __builtin_NAME: the
// number of arguments, or 0 if name is none of them. An f or l may follow.
int math_function(char *name) {
  static char *names[3][32] = {
    {"floor", "ceil", "trunc", "round", "rint", "nearbyint", "roundeven", "sin", "cos", "tan", "asin", "acos", "atan",
     "sinh", "cosh", "tanh", "asinh", "acosh", "atanh", "exp", "exp2", "expm1", "log", "log2", "log10", "log1p", "logb",
     "cbrt", "erf", "tgamma", NULL},
    {"pow", "fmod", "atan2", "nextafter", "fmin", "fmax", "hypot", "fdim", "remainder", NULL},
    {"fma", NULL}};
  for (int n = 0; n < 3; n++)
    for (char **p = names[n]; *p; p++) {
      int len = strlen(*p);
      if (!strncmp(name, *p, len) && (!name[len] || ((name[len] == 'f' || name[len] == 'l') && !name[len + 1])))
        return n + 1;
    }
  return 0;
}

// Attributes reported by __has_attribute.
static char *known_attributes[] = {
  "aligned", "packed", "unused", "used", "weak", "alias", "visibility", "section",
  "constructor", "destructor", "noreturn", "always_inline", "noinline", "cold", "hot",
  "format", "format_arg", "nonnull", "pure", "const", "malloc", "warn_unused_result",
  "deprecated", "unavailable", "availability", "diagnose_if", "nothrow", "returns_twice",
  "sentinel", "may_alias", "mode", "cleanup", "transparent_union", "fallthrough",
  "no_sanitize", "no_sanitize_address", "no_stack_protector", "noclone", "weakref",
  "externally_visible", "gnu_inline", "artificial", "alloc_size", "alloc_align",
  "assume_aligned", "error", "warning", "leaf", "noipa", "optimize", "optnone", "target",
  "gcc_struct", "ms_struct", NULL,
};

// Features reported by __has_feature / __has_extension.
static char *known_features[] = {
  "c_alignas", "c_alignof", "c_atomic", "c_generic_selections", "c_static_assert",
  "c_thread_local", "nullability", NULL,
};

// Names that behave as defined macros (they are operators inside #if).
static char *special_names[] = {
  "__has_include", "__has_include_next", "__has_embed", "__has_builtin", "__has_attribute",
  "__has_c_attribute", "__has_cpp_attribute", "__has_declspec_attribute",
  "__has_feature", "__has_extension", "__has_warning", "__is_identifier",
  "__building_module", NULL,
};

//
// Hidesets: sets of macro names that must not be expanded again.
//

// Macro names are interned: each spelling has one canonical char *, so a
// hideset is a sorted array of those pointers. Hidesets are immutable and
// shared; union and intersection are linear merges, and an empty set is NULL.
// (The earlier linked-list version was quadratic per operation.)
struct Hideset {
  int n;
  char **names;   // interned, sorted by address
};

static HashMap interned;   // spelling -> canonical char *

static char *intern(char *s, int len) {
  char *c = hashmap_get2(&interned, s, len);
  if (!c) {
    c = xstrndup(s, len);
    hashmap_put2(&interned, c, len, c);
  }
  return c;
}

static bool addr_less(char *a, char *b) {
  return (uintptr_t)a < (uintptr_t)b;
}

// Whether the interned name is in hs (binary search).
static bool hs_contains(Hideset *hs, char *name) {
  if (!hs)
    return false;
  int lo = 0, hi = hs->n;
  while (lo < hi) {
    int mid = lo + (hi - lo) / 2;
    if (hs->names[mid] == name)
      return true;
    if (addr_less(hs->names[mid], name))
      lo = mid + 1;
    else
      hi = mid;
  }
  return false;
}

static Hideset *hs_single(char *name) {
  Hideset *h = xcalloc(1, sizeof(Hideset));
  h->n = 1;
  h->names = xcalloc(1, sizeof(char *));
  h->names[0] = name;
  return h;
}

static Hideset *hs_union(Hideset *a, Hideset *b) {
  if (!a)
    return b;
  if (!b || a == b)
    return a;
  char **v = xcalloc(a->n + b->n, sizeof(char *));
  int i = 0, j = 0, n = 0;
  while (i < a->n || j < b->n) {
    if (j == b->n)
      v[n++] = a->names[i++];
    else if (i == a->n)
      v[n++] = b->names[j++];
    else if (a->names[i] == b->names[j]) {
      v[n++] = a->names[i++];
      j++;
    } else if (addr_less(a->names[i], b->names[j]))
      v[n++] = a->names[i++];
    else
      v[n++] = b->names[j++];
  }
  if (n == a->n)
    return a;
  if (n == b->n)
    return b;
  Hideset *h = xcalloc(1, sizeof(Hideset));
  h->n = n;
  h->names = v;
  return h;
}

static Hideset *hs_intersection(Hideset *a, Hideset *b) {
  if (!a || !b)
    return NULL;
  if (a == b)
    return a;
  int cap = MIN(a->n, b->n);
  char **v = xcalloc(cap + 1, sizeof(char *));
  int i = 0, j = 0, n = 0;
  while (i < a->n && j < b->n) {
    if (a->names[i] == b->names[j]) {
      v[n++] = a->names[i++];
      j++;
    } else if (addr_less(a->names[i], b->names[j]))
      i++;
    else
      j++;
  }
  if (n == 0)
    return NULL;
  if (n == a->n)
    return a;
  if (n == b->n)
    return b;
  Hideset *h = xcalloc(1, sizeof(Hideset));
  h->n = n;
  h->names = v;
  return h;
}

//
// Token helpers
//

// Positions a token: tokens from input files carry their own line and name
// (raw line number + the file's #line delta); this makes that explicit so that
// #line changes apply to tokens read after the directive.
static void bake(Token *tok) {
  File *f = tok->file;
  // Replacement tokens were positioned at their invocation already.
  if (!f || tok->origin)
    return;
  tok->line_no = tok->line_no - tok->line_delta + f->line_delta;
  tok->line_delta = f->line_delta;
  tok->filename = f->display_name;
}

// The file a token was written in at the point of use: for a token from a
// macro expansion, the file of the outermost invocation (through origin).
static File *use_file(Token *tok) {
  while (tok->origin)
    tok = tok->origin;
  return tok->file;
}

static Token *copy_token(Token *tok) {
  Token *t = arena_alloc(sizeof(Token));
  *t = *tok;
  t->next = NULL;
  return t;
}

static Token *make_eof(Token *like) {
  Token *t = arena_alloc(sizeof(Token));
  t->kind = TK_EOF;
  t->loc = like->loc;
  t->len = 0;
  t->file = like->file;
  t->filename = like->filename;
  t->line_no = like->line_no;
  t->line_delta = like->line_delta;
  t->at_bol = true;
  return t;
}

// Tokenizes `text` as scratch text (pasted, stringized or generated). The
// tokens take their position from `origin`; the list ends with TK_EOF.
static Token *scratch_tokens(Token *origin, char *text) {
  Token *head = tokenize_scratch("<scratch>", text, origin->file);
  for (Token *t = head; t; t = t->next) {
    t->filename = origin->filename;
    t->line_no = origin->line_no;
    t->line_delta = origin->line_delta;
    t->at_bol = false;
    t->has_space = false;
  }
  return head;
}

// Growable array of token pointers; NULL entries are placemarkers.
typedef struct {
  Token **v;
  int n;
  int cap;
} Vec;

static void vec_push(Vec *x, Token *t) {
  if (x->n == x->cap) {
    x->cap = x->cap ? x->cap * 2 : 16;
    x->v = realloc(x->v, sizeof(Token *) * x->cap);
    if (!x->v)
      error("out of memory");
  }
  x->v[x->n++] = t;
}

// The source text of a token list (EOF-terminated), as written, for #error and
// #warning. Falls back to joining the spellings when the tokens come from
// different places (e.g. after macro expansion).
static char *spell_source(Token *tok) {
  if (tok->kind == TK_EOF)
    return "";
  Token *last = tok;
  while (last->next->kind != TK_EOF)
    last = last->next;
  if (last->file == tok->file && last->loc + last->len > tok->loc &&
      last->loc + last->len <= tok->file->contents + strlen(tok->file->contents))
    return xstrndup(tok->loc, last->loc + last->len - tok->loc);
  return NULL;
}

// Spelling of a token range joined by single spaces (for diagnostics and pragmas).
static char *spell_list(Token *tok) {
  ByteBuf b = {0};
  for (; tok->kind != TK_EOF; tok = tok->next) {
    if (b.len)
      buf_u8(&b, ' ');
    buf_write(&b, tok->loc, tok->len);
  }
  buf_u8(&b, 0);
  return (char *)b.data;
}

//
// Macros
//

typedef enum {
  DYN_NONE,
  DYN_FILE,
  DYN_FILE_NAME,
  DYN_BASE_FILE,
  DYN_LINE,
  DYN_COUNTER,
  DYN_INCLUDE_LEVEL,
  DYN_DATE,
  DYN_TIME,
  DYN_TIMESTAMP,
} DynKind;

struct Macro {
  char *name;
  bool is_func;
  bool is_variadic;   // last parameter is __VA_ARGS__ (or a GNU named `args...`)
  char **params;
  int nparams;
  Token **body;
  int nbody;
  DynKind dyn;        // not DYN_NONE for __FILE__, __LINE__, ...
  bool in_table;      // from a table of definitions
};

typedef struct PushedMacro {
  struct PushedMacro *next;
  Macro *macro;       // NULL: the name was undefined when pushed
} PushedMacro;

static HashMap macros;       // name -> Macro*
static HashMap pushed;       // name -> PushedMacro* (#pragma push_macro)
static HashMap poisoned;     // name -> (void *)1 (#pragma GCC poison)
static HashMap once_files;   // real path -> (void *)1 (#pragma once, #import)
static HashMap guards;       // real path -> include guard macro name
static HashMap seen_files;   // real path -> (void *)1 (included_files)
static int counter;          // __COUNTER__

//
// Tables of definitions: #pragma andoc table "file"
//
// <arm_neon.h> has more than four thousand functions, of which a program uses
// a few dozen. Declaring them all costs more than compiling most programs.
// A table has one definition to a line, with its name in front:
//
//   vadd_s8 static inline int8x8_t vadd_s8(int8x8_t a, int8x8_t b) { ... }
//   #vshl_n_s8(a, n) ...        (a macro; the name begins after the '#')
//
// Reading the pragma only notes where each line begins. A macro is defined when
// its name is first looked up. A function whose name comes out of the
// preprocessor is put where the pragma was, so the parser sees an ordinary
// header that has just the functions that are used.
//

static HashMap table_lines;   // name -> its line, with the '#' of a macro

typedef struct Table {
  struct Table *next;   // the one read before this
  char *path;
  char **lines;         // in the order of the file, so sorted by address
  int nlines;
  Token *place;         // the last token before the pragma
  Token *origin;        // the pragma
  Token head, *tail;    // the functions used so far
} Table;

static Table *tables;
static bool in_table;         // now preprocessing a function from a table

// The table lies beside the header that names it.
static void read_table(Token *hash, char *name, Token *place) {
  if (!place->file)
    error_tok(hash, "a declaration must come before #pragma andoc table");
  char *header = hash->file->name;
  char *path = format("%.*s/%s", (int)(strrchr(header, '/') - header), header, name);
  size_t len;
  char *p = read_file_contents(path, &len);
  if (!p)
    error_tok(hash, "%s: cannot open file", path);
  strarray_push(&included_files, path);
  if (strlen(p) != len || !len || p[len - 1] != '\n')
    error_tok(hash, "%s: the table is damaged", path);
  Table *tab = xcalloc(1, sizeof(Table));
  tab->next = tables;
  tab->path = path;
  tab->place = place;
  tab->origin = hash;
  tab->tail = &tab->head;
  tables = tab;
  int cap = 0;
  for (char *end; *p; p = end + 1) {
    end = strchr(p, '\n');
    *end = '\0';
    if (tab->nlines == cap) {
      cap = cap ? cap * 2 : 1024;
      tab->lines = realloc(tab->lines, cap * sizeof(char *));
      if (!tab->lines)
        error("out of memory");
    }
    tab->lines[tab->nlines++] = p;
    char *key = *p == '#' ? p + 1 : p;
    int n = strcspn(key, " (");
    if (!n || !key[n])
      error_tok(hash, "%s:%d: the table is damaged", path, tab->nlines);
    hashmap_put2(&table_lines, key, n, p);
  }
}

// The tokens of a definition, which is a part of a line. Messages name the
// table and the line, but it counts as a part of the header.
static Token *table_tokens(char *line, char *text, Table **tab_out) {
  Table *tab = tables;
  while (line < tab->lines[0] || line > tab->lines[tab->nlines - 1])
    tab = tab->next;
  int lo = 0, hi = tab->nlines - 1;
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (tab->lines[mid] <= line)
      lo = mid;
    else
      hi = mid - 1;
  }
  File *f = new_file(tab->path, tab->origin->file->file_no, text);
  f->line_delta = lo;
  *tab_out = tab;
  return tokenize(f);
}

// A name that is about to be output: adds its function, if a table has one.
// Functions which that one calls are added first.
static void use_table_function(Token *tok) {
  char *line = table_lines.used ? hashmap_get2(&table_lines, tok->loc, tok->len) : NULL;
  if (!line || *line == '#')
    return;
  hashmap_delete2(&table_lines, tok->loc, tok->len);
  Table *tab;
  Token *list = table_tokens(line, strchr(line, ' ') + 1, &tab);
  if (list->kind == TK_EOF)
    error_tok(tab->origin, "%s: no definition of %s", tab->path, line);
  bool outer = in_table;
  in_table = true;
  list = pp_run_mode(list, false);
  in_table = outer;
  tab->tail->next = list;
  while (tab->tail->next->kind != TK_EOF)
    tab->tail = tab->tail->next;
}

static void insert_table_functions(void) {
  for (Table *tab = tables; tab; tab = tab->next) {
    if (tab->tail == &tab->head)
      continue;
    tab->tail->next = tab->place->next;
    tab->place->next = tab->head.next;
    tab->tail = &tab->head;
  }
}

static Macro *find_macro(Token *tok) {
  Macro *m = hashmap_get2(&macros, tok->loc, tok->len);
  if (m || !table_lines.used)
    return m;
  char *line = hashmap_get2(&table_lines, tok->loc, tok->len);
  if (!line || *line != '#')
    return NULL;
  hashmap_delete2(&table_lines, tok->loc, tok->len);
  Table *tab;
  m = define_from_tokens(table_tokens(line, line + 1, &tab));
  m->in_table = true;
  return m;
}

static bool is_special_name(Token *tok) {
  for (int i = 0; special_names[i]; i++)
    if (strlen(special_names[i]) == (size_t)tok->len && !memcmp(special_names[i], tok->loc, tok->len))
      return true;
  return false;
}

static bool is_defined_name(Token *tok) {
  return find_macro(tok) || is_special_name(tok);
}

void undef_macro(char *name) {
  char *line = hashmap_get(&table_lines, name);
  if (line && *line == '#')
    hashmap_delete(&table_lines, name);
  hashmap_delete(&macros, name);
}

// Defines a macro from a complete "#define" line without the '#define' (e.g.
// "F(x) x ## 1").
static void define_text(char *text) {
  define_from_tokens(tokenize_scratch("<built-in>", text, NULL));
}

void define_macro(char *name, char *buf) {
  define_text(format("%s %s", name, buf));
}

//
// File bookkeeping: include depth and the search-list index each file was
// found in (for #include_next), indexed by File.file_no.
//

static int *file_depth_tab;
static int *file_dir_tab;
static int file_tab_cap;

static void file_info_set(int file_no, int depth, int dir) {
  if (file_no >= file_tab_cap) {
    int old = file_tab_cap;
    file_tab_cap = MAX(file_no + 1, old * 2);
    file_depth_tab = realloc(file_depth_tab, sizeof(int) * file_tab_cap);
    file_dir_tab = realloc(file_dir_tab, sizeof(int) * file_tab_cap);
    if (!file_depth_tab || !file_dir_tab)
      error("out of memory");
    for (int i = old; i < file_tab_cap; i++) {
      file_depth_tab[i] = 0;
      file_dir_tab[i] = -1;
    }
  }
  file_depth_tab[file_no] = depth;
  file_dir_tab[file_no] = dir;
}

static int file_depth(File *f) {
  if (!f || f->file_no < 0 || f->file_no >= file_tab_cap)
    return 0;
  return file_depth_tab[f->file_no];
}

static int file_dir(File *f) {
  if (!f || f->file_no < 0 || f->file_no >= file_tab_cap)
    return -1;
  return file_dir_tab[f->file_no];
}

// Key for a path in the once/guard/seen tables: its real path if it resolves.
static char *real_key(char *path) {
  char *r = realpath(path, NULL);
  return r ? r : path;
}

//
// Include search
//

// Finds the file named by `name`. quote: "..." form (searches the includer's
// directory first). next: #include_next, which continues after the directory
// the current file (tok->file) was found in. *found receives the index in the
// combined search list (quote dirs, -I dirs, system dirs), or -1.
static char *find_include(char *name, bool quote, bool next, Token *tok, int *found) {
  *found = -1;
  if (is_absolute_path(name))
    return file_exists(name) ? name : NULL;

  int nq = quote_include_paths.len;
  int ni = include_paths.len;
  int ns = system_include_paths.len;
  int total = nq + ni + ns;

  if (quote && !next) {
    // The directory of the including file.
    char *inc = tok->file->name;
    char *slash = last_path_sep(inc);
    char *cand = slash ? format("%.*s%s", (int)(slash + 1 - inc), inc, name) : name;
    if (file_exists(cand)) {
      *found = -1;
      return cand;
    }
  }

  int start = 0;
  if (next) {
    int cur = file_dir(tok->file);
    start = cur >= 0 ? cur + 1 : 0;
  }
  if (!quote && start < nq)
    start = nq;   // <...> never searches the quote-only directories

  for (int i = start; i < total; i++) {
    char *dir = i < nq ? quote_include_paths.data[i]
              : i < nq + ni ? include_paths.data[i - nq]
              : system_include_paths.data[i - nq - ni];
    char *cand = format("%s/%s", dir, name);
    if (file_exists(cand)) {
      *found = i;
      return cand;
    }
  }
  return NULL;
}

//
// Include guards: a file whose whole body is `#ifndef X ... #endif` is not
// read again once X is defined.
//

// Whether t is on the directive line that t's predecessor starts (not at a new line).
static bool same_line(Token *t) {
  return t->kind != TK_EOF && !t->at_bol;
}

// The macro X of an opening guard line: `#ifndef X`, or `#if !defined X` /
// `#if !defined(X)`, with nothing else on the line. name is the directive name.
static char *guard_name(Token *name) {
  Token *x = name->next;
  if (equal(name, "ifndef")) {
    if (!same_line(x) || (x->kind != TK_IDENT && x->kind != TK_KEYWORD))
      return NULL;
    return xstrndup(x->loc, x->len);
  }
  if (!equal(name, "if") || !same_line(x) || !equal(x, "!"))
    return NULL;
  x = x->next;
  if (!same_line(x) || !equal(x, "defined"))
    return NULL;
  x = x->next;
  bool paren = same_line(x) && equal(x, "(");
  if (paren)
    x = x->next;
  if (!same_line(x) || (x->kind != TK_IDENT && x->kind != TK_KEYWORD))
    return NULL;
  char *guard = xstrndup(x->loc, x->len);
  x = x->next;
  if (paren) {
    if (!same_line(x) || !equal(x, ")"))
      return NULL;
    x = x->next;
  }
  return same_line(x) ? NULL : guard;
}

static char *detect_include_guard(Token *tok) {
  if (!tok->at_bol || !equal(tok, "#") || tok->next->kind == TK_EOF)
    return NULL;
  Token *name = tok->next;
  char *guard = guard_name(name);
  if (!guard)
    return NULL;
  int depth = 0;
  for (Token *x = tok; x->kind != TK_EOF; x = x->next) {
    if (!(x->at_bol && equal(x, "#")) || x->next->kind == TK_EOF || x->next->at_bol)
      continue;
    Token *d = x->next;
    if (equal(d, "if") || equal(d, "ifdef") || equal(d, "ifndef")) {
      depth++;
    } else if (equal(d, "endif")) {
      depth--;
      if (depth == 0) {
        // Only blank lines may follow the closing #endif.
        Token *y = d->next;
        while (y->kind != TK_EOF && !y->at_bol)
          y = y->next;
        return y->kind == TK_EOF ? guard : NULL;
      }
    } else if (depth == 1 && (equal(d, "else") || equal(d, "elif") || equal(d, "elifdef") || equal(d, "elifndef"))) {
      return NULL;
    }
  }
  return NULL;
}

// Opens an included file. Returns the token stream to continue with: the
// included file's tokens followed by `rest` (its EOF is dropped), or `rest`
// itself when the file is skipped (#pragma once, include guard).
static Token *include_file(Token *hash, char *path, int dir, Token *rest, bool import) {
  if (file_depth(hash->file) >= 200)
    error_tok(hash, "#include nested too deeply");
  char *key = real_key(path);
  if (hashmap_get(&once_files, key))
    return rest;
  if (import)
    hashmap_put(&once_files, key, (void *)1);
  char *guard = hashmap_get(&guards, key);
  if (guard && hashmap_get(&macros, guard))
    return rest;

  if (!hashmap_get(&seen_files, key)) {
    hashmap_put(&seen_files, key, (void *)1);
    strarray_push(&included_files, path);
  }

  Token *inc = tokenize_file(path);
  if (!inc)
    error_tok(hash, "%s: cannot open file", path);
  file_info_set(inc->file->file_no, file_depth(hash->file) + 1, dir);

  char *g = detect_include_guard(inc);
  if (g)
    hashmap_put(&guards, key, g);

  if (inc->kind == TK_EOF)
    return rest;
  Token *t = inc;
  while (t->next->kind != TK_EOF)
    t = t->next;
  t->next = rest;
  return inc;
}

//
// Macro expansion
//

typedef struct {
  Vec raw;          // argument tokens as written (pointers into the stream)
  Vec exp;          // fully macro-expanded tokens, computed on demand
  bool has_exp;
} Arg;

// Splits a token's spelling into an `#include` name. quote is true for the
// "..." form. Returns the token after the operand.
static Token *parse_header_name(Token *t, bool *quote, char **name) {
  if (t->kind == TK_STR) {
    *quote = true;
    *name = xstrndup(t->loc + 1, t->len - 2);
    return t->next;
  }
  if (!equal(t, "<"))
    error_tok(t, "expected \"FILENAME\" or <FILENAME>");
  *quote = false;
  ByteBuf b = {0};
  t = t->next;
  for (; !equal(t, ">"); t = t->next) {
    if (t->kind == TK_EOF)
      error_tok(t, "missing terminating > character");
    if (t->has_space && b.len)
      buf_u8(&b, ' ');
    buf_write(&b, t->loc, t->len);
  }
  buf_u8(&b, 0);
  *name = (char *)b.data;
  return t->next;
}

// Destringizes a string literal token (as _Pragma does): removes the quotes
// and unescapes \" and \\.
static char *destringize(Token *str) {
  char *p = str->loc;
  while (*p != '"')
    p++;
  ByteBuf b = {0};
  for (char *q = p + 1; q < str->loc + str->len - 1; q++) {
    if (*q == '\\' && (q[1] == '"' || q[1] == '\\'))
      q++;
    buf_u8(&b, *q);
  }
  buf_u8(&b, 0);
  return (char *)b.data;
}

// Whether a token spells a string or character literal (for # escaping).
static bool is_quoted(Token *t) {
  if (t->kind == TK_STR)
    return true;
  if (t->kind == TK_NUM || t->kind == TK_PP_NUM) {
    char c = t->loc[0];
    return c == '\'' || c == 'L' || c == 'u' || c == 'U';
  }
  return false;
}

// The # operator: a string literal holding the spelling of the argument.
// Stringizes the tokens in toks (NULL entries, the placemarkers, are skipped).
static Token *stringize(Token *origin, Vec *toks) {
  ByteBuf b = {0};
  buf_u8(&b, '"');
  bool first = true;
  for (int i = 0; i < toks->n; i++) {
    Token *t = toks->v[i];
    if (!t)
      continue;
    if (!first && (t->has_space || t->at_bol))
      buf_u8(&b, ' ');
    first = false;
    bool quoted = is_quoted(t);
    for (int k = 0; k < t->len; k++) {
      char c = t->loc[k];
      // A quote inside a literal or a stray quote is escaped; a backslash only in a literal.
      if ((quoted && (c == '"' || c == '\\')) || c == '"')
        buf_u8(&b, '\\');
      buf_u8(&b, c);
    }
  }
  // Like GCC: the result cannot end in an odd number of backslashes (a lone
  // backslash argument); the last one is dropped with a warning. b.data[0] is the quote.
  size_t nb = 0;
  while (nb + 1 < b.len && b.data[b.len - 1 - nb] == '\\')
    nb++;
  if (nb % 2) {
    b.len--;
    warn_tok(origin, "invalid string literal, ignoring final '\\'");
  }
  buf_u8(&b, '"');
  buf_u8(&b, 0);
  Token *t = scratch_tokens(origin, (char *)b.data);
  if (t->kind != TK_STR)
    error_tok(origin, "invalid string literal produced by '#'");
  t->next = NULL;
  return t;
}

// The ## operator: pastes the last token of `out` with the first of `rhs`
// and appends the rest of `rhs`. NULL entries are placemarkers. In assembly the
// result may be several tokens (".L ## 1"), a list that ends in NULL.
static Token *paste(Token *lhs, Token *rhs) {
  char *text = format("%.*s%.*s", lhs->len, lhs->loc, rhs->len, rhs->loc);
  Token *t = scratch_tokens(lhs, text);
  if (opt_pp_asm && t->kind != TK_EOF) {
    Token *last = t;
    while (last->next->kind != TK_EOF)
      last = last->next;
    last->next = NULL;
    t->at_bol = lhs->at_bol;
    t->has_space = lhs->has_space;
    return t;
  }
  if (t->kind == TK_EOF || t->next->kind != TK_EOF)
    error_tok(lhs, "pasting \"%.*s\" and \"%.*s\" does not give a valid preprocessing token",
              lhs->len, lhs->loc, rhs->len, rhs->loc);
  t->next = NULL;
  t->at_bol = lhs->at_bol;
  t->has_space = lhs->has_space;
  return t;
}

// Index of macro parameter `t` in m's parameter list, or -1.
static int param_index(Macro *m, Token *t) {
  if (t->kind != TK_IDENT)
    return -1;
  for (int i = 0; i < m->nparams; i++)
    if ((int)strlen(m->params[i]) == t->len && !memcmp(m->params[i], t->loc, t->len))
      return i;
  return -1;
}

// Once an argument has been fully expanded, its tokens are rescanned in the
// body of the macro, where none of the macros they were expanded inside is in
// progress any more (GCC and Clang agree on this). An identifier that named a
// macro which was disabled when it was read stays painted: its hideset is
// just its own name. Every other token loses its hideset, so that a later
// invocation (e.g. a g whose '(' is now literal) is not blocked by macros
// that were only in progress during the argument's own expansion.
static void forget_hidesets(Token *t) {
  char *name = NULL;
  if (t->kind == TK_IDENT || t->kind == TK_KEYWORD)
    name = hashmap_get2(&interned, t->loc, t->len);
  if (name && hs_contains(t->hideset, name))
    t->hideset = hs_single(name);
  else
    t->hideset = NULL;
}

// Fully expands an argument (once), in its own preprocessing context.
static void ensure_expanded(Arg *a) {
  if (a->has_exp)
    return;
  a->has_exp = true;
  if (a->raw.n == 0)
    return;
  Token head = {0};
  Token *cur = &head;
  for (int k = 0; k < a->raw.n; k++) {
    cur->next = copy_token(a->raw.v[k]);
    cur = cur->next;
  }
  cur->next = make_eof(a->raw.v[a->raw.n - 1]);
  Token *res = pp_run_for_arg(head.next);
  for (Token *t = res; t->kind != TK_EOF; t = t->next) {
    forget_hidesets(t);
    vec_push(&a->exp, t);
  }
}

// Pushes a copy of each token of the argument (raw or expanded), or a
// placemarker when the argument is empty.
static void push_arg(Vec *out, Arg *a, bool raw) {
  Vec *src = raw ? &a->raw : &a->exp;
  if (!raw)
    ensure_expanded(a);
  if (src->n == 0) {
    vec_push(out, NULL);
    return;
  }
  for (int k = 0; k < src->n; k++)
    vec_push(out, copy_token(src->v[k]));
}

// C23 __VA_OPT__(content) of a variadic macro: the content is kept only when
// the variadic argument has tokens. is_va_opt_at tests body[i] (and the '(').
static bool is_va_opt_at(Macro *m, int i) {
  return m->is_variadic && i + 1 < m->nbody && equal(m->body[i], "__VA_OPT__") &&
         equal(m->body[i + 1], "(");
}

// Whether body[i] is a # with a parameter. Another # is an error (check_macro),
// but not in assembly: "add x0, x0, #1".
static bool is_stringize(Macro *m, int i) {
  return m->is_func && equal(m->body[i], "#") && i + 1 < m->nbody && param_index(m, m->body[i + 1]) >= 0;
}

// Index of the ')' closing the '(' at body[open].
static int va_opt_close(Macro *m, int open) {
  int depth = 0;
  for (int j = open; j < m->nbody; j++) {
    if (equal(m->body[j], "("))
      depth++;
    else if (equal(m->body[j], ")") && --depth == 0)
      return j;
  }
  error_tok(m->body[open - 1], "unterminated __VA_OPT__");
}

// Whether the variadic argument has tokens once it is macro-expanded.
static bool va_opt_active(Macro *m, Arg *args) {
  Arg *a = &args[m->nparams - 1];
  ensure_expanded(a);
  return a->exp.n > 0;
}

// Appends the replacement of body[lo..hi) of macro m to out. NULL entries of
// out are placemarkers. The content of a __VA_OPT__ is a replacement list of
// its own (C23 6.10.5.1), so its parameters are adjacent to a # or ## only
// within lo..hi; what the whole __VA_OPT__ is an operand of does not matter.
static void subst_range(Macro *m, int lo, int hi, Arg *args, Vec *out) {
  Token **body = m->body;
  for (int i = lo; i < hi; i++) {
    Token *t = body[i];

    // #__VA_OPT__(...): the replaced content, stringized (empty when inactive).
    if (m->is_func && equal(t, "#") && is_va_opt_at(m, i + 1)) {
      int open = i + 2;
      int close = va_opt_close(m, open);
      Vec content = {0};
      if (va_opt_active(m, args))
        subst_range(m, open + 1, close, args, &content);
      Token *str = stringize(t, &content);
      str->has_space = t->has_space;
      vec_push(out, str);
      i = close;
      continue;
    }

    // __VA_OPT__(...) on its own: a placemarker when inactive or empty.
    if (is_va_opt_at(m, i)) {
      int open = i + 1;
      int close = va_opt_close(m, open);
      int before = out->n;
      if (va_opt_active(m, args)) {
        subst_range(m, open + 1, close, args, out);
        // The group's first token takes the spacing of __VA_OPT__ itself
        // (as in GCC: "a __VA_OPT__(- x)" stringizes as "a - x").
        if (out->n > before && out->v[before])
          out->v[before]->has_space = t->has_space;
      }
      if (out->n == before)
        vec_push(out, NULL);
      i = close;
      continue;
    }

    // # parameter: stringize the raw argument.
    if (is_stringize(m, i)) {
      int pi = param_index(m, body[i + 1]);
      Token *str = stringize(t, &args[pi].raw);
      str->has_space = t->has_space;
      vec_push(out, str);
      i++;
      continue;
    }

    // ## : paste the last token of out with the operand that follows (a
    // parameter, a __VA_OPT__ group, # operand or a token; a placemarker on
    // either side makes the paste a no-op).
    if (equal(t, "##")) {
      int next = i + 1;
      int pi = param_index(m, body[next]);

      // GNU ", ## __VA_ARGS__": drop the comma when the variadic argument is
      // empty; otherwise insert the arguments without pasting.
      if (pi >= 0 && m->is_variadic && pi == m->nparams - 1 && out->v[out->n - 1] &&
          equal(out->v[out->n - 1], ",")) {
        if (args[pi].raw.n == 0) {
          out->n--;
          if (out->n == 0)
            vec_push(out, NULL);
        } else {
          for (int k = 0; k < args[pi].raw.n; k++)
            vec_push(out, copy_token(args[pi].raw.v[k]));
        }
        i = next;
        continue;
      }

      Vec rhs = {0};
      if (is_va_opt_at(m, next)) {
        int close = va_opt_close(m, next + 1);
        subst_range(m, next, close + 1, args, &rhs);
        i = close;
      } else if (next + 1 < hi && (is_stringize(m, next) ||
                                   (equal(body[next], "#") && is_va_opt_at(m, next + 1)))) {
        int end = is_va_opt_at(m, next + 1) ? va_opt_close(m, next + 2) : next + 1;
        subst_range(m, next, end + 1, args, &rhs);
        i = end;
      } else {
        if (pi >= 0)
          push_arg(&rhs, &args[pi], true);
        else
          vec_push(&rhs, copy_token(body[next]));
        i = next;
      }

      Token *lhs = out->v[out->n - 1];
      Token *first = rhs.v[0];
      if (!lhs)
        out->v[out->n - 1] = first;
      else if (first) {
        Token *t = paste(lhs, first);
        out->v[out->n - 1] = t;
        while ((t = t->next))
          vec_push(out, t);
      }
      for (int k = 1; k < rhs.n; k++)
        vec_push(out, rhs.v[k]);
      continue;
    }

    // Parameter: raw when next to ##, otherwise fully expanded.
    int pi = param_index(m, t);
    if (pi >= 0) {
      bool raw = (i > lo && equal(body[i - 1], "##")) || (i + 1 < hi && equal(body[i + 1], "##"));
      int before = out->n;
      push_arg(out, &args[pi], raw);
      if (out->v[before])
        out->v[before]->has_space = t->has_space;
      continue;
    }

    vec_push(out, copy_token(t));
  }
}

// Reads the arguments of a function-like macro invocation. lp is the '(' after
// the macro name `name`; *rp_out receives the matching ')'. The returned array
// has m->nparams entries (a missing variadic argument is empty).
static Arg *collect_args(Token *name, Macro *m, Token *lp, Token **rp_out) {
  Arg *list = NULL;
  int nlist = 0, cap = 0;
  Arg cur = {0};
  int depth = 0;
  Token *t = lp->next;

  for (;;) {
    bake(t);
    if (t->kind == TK_EMBED)
      expand_embed(t);
    if (t->kind == TK_EOF)
      error_tok(name, "unterminated argument list invoking macro \"%.*s\"", name->len, name->loc);
    // A directive line inside the arguments is processed now, as GCC and Clang
    // do (a '#' produced by a macro expansion has a hideset and is not one).
    if (t->at_bol && !t->hideset && equal(t, "#")) {
      Token sink = {0};
      Token *sc = &sink;
      t = directive(t, &sc);
      for (Token *x = sink.next; x && x->kind != TK_EOF; x = x->next)
        vec_push(&cur.raw, x);   // tokens from a #pragma in the arguments
      continue;
    }
    if (depth == 0 && equal(t, ")"))
      break;
    // Commas separate arguments, except that the variadic argument keeps them.
    if (depth == 0 && equal(t, ",") && !(m->is_variadic && nlist >= m->nparams - 1)) {
      if (nlist == cap) {
        cap = cap ? cap * 2 : 8;
        list = realloc(list, sizeof(Arg) * cap);
        if (!list)
          error("out of memory");
      }
      list[nlist++] = cur;
      cur = (Arg){0};
      t = t->next;
      continue;
    }
    if (equal(t, "("))
      depth++;
    else if (equal(t, ")"))
      depth--;
    vec_push(&cur.raw, t);
    t = t->next;
  }
  *rp_out = t;

  if (nlist == cap) {
    cap = cap ? cap * 2 : 8;
    list = realloc(list, sizeof(Arg) * cap);
    if (!list)
      error("out of memory");
  }
  list[nlist++] = cur;

  // F() passes one empty argument, which only counts for a macro with parameters.
  if (m->nparams == 0 && nlist == 1 && cur.raw.n == 0)
    nlist = 0;
  if (m->is_variadic) {
    if (nlist < m->nparams - 1)
      error_tok(name, "macro \"%.*s\" requires at least %d arguments, but only %d given",
                name->len, name->loc, m->nparams - 1, nlist);
  } else if (nlist != m->nparams) {
    error_tok(name, "macro \"%.*s\" %s %d arguments, but %d given", name->len, name->loc,
              nlist < m->nparams ? "requires" : "passed", m->nparams, nlist);
  }

  Arg *args = xcalloc(m->nparams > 0 ? m->nparams : 1, sizeof(Arg));
  for (int i = 0; i < nlist && i < m->nparams; i++)
    args[i] = list[i];
  return args;
}

// Expansion of a dynamic macro such as __LINE__ or __FILE__.
static Token *expand_dynamic(Macro *m, Token *tok) {
  char *text = NULL;
  switch (m->dyn) {
  case DYN_FILE:
  case DYN_BASE_FILE:
  case DYN_FILE_NAME: {
    char *name = tok->filename;
    if (m->dyn == DYN_BASE_FILE) {
      File **files = get_input_files();
      name = files[0] ? files[0]->name : name;
    }
    if (m->dyn == DYN_FILE_NAME) {
      char *slash = last_path_sep(name);
      name = slash ? slash + 1 : name;
    }
    ByteBuf b = {0};
    buf_u8(&b, '"');
    for (char *p = name; *p; p++) {
      if (*p == '"' || *p == '\\')
        buf_u8(&b, '\\');
      buf_u8(&b, *p);
    }
    buf_write(&b, "\"", 2);
    text = (char *)b.data;
    break;
  }
  case DYN_LINE:
    text = format("%d", tok->line_no);
    break;
  case DYN_COUNTER:
    text = format("%d", counter++);
    break;
  case DYN_INCLUDE_LEVEL:
    text = format("%d", file_depth(use_file(tok)));
    break;
  case DYN_DATE:
  case DYN_TIME:
  case DYN_TIMESTAMP: {
    time_t now;
    struct tm *tm;
    char buf[128];
    // SOURCE_DATE_EPOCH (reproducible builds) overrides the clock; for
    // __TIMESTAMP__ the fallback is the modification time of the file.
    char *epoch = getenv("SOURCE_DATE_EPOCH");
    if (epoch) {
      now = (time_t)strtoll(epoch, NULL, 10);
    } else if (m->dyn == DYN_TIMESTAMP) {
      struct stat st;
      now = stat(use_file(tok)->name, &st) == 0 ? st.st_mtime : 0;
    } else {
      now = time(NULL);
    }
    tm = gmtime(&now);
    // The day is formatted by hand: not every host's strftime has %e.
    char wday[16], mon[16], hms[16];
    strftime(wday, sizeof(wday), "%a", tm);
    strftime(mon, sizeof(mon), "%b", tm);
    strftime(hms, sizeof(hms), "%H:%M:%S", tm);
    if (m->dyn == DYN_DATE)
      snprintf(buf, sizeof(buf), "\"%s %2d %d\"", mon, tm->tm_mday, tm->tm_year + 1900);
    else if (m->dyn == DYN_TIME)
      snprintf(buf, sizeof(buf), "\"%s\"", hms);
    else
      snprintf(buf, sizeof(buf), "\"%s %s %2d %s %d\"", wday, mon, tm->tm_mday, hms,
               tm->tm_year + 1900);
    text = format("%s", buf);
    break;
  }
  default:
    unreachable();
  }

  Token *t = scratch_tokens(tok, text);
  if (t->kind == TK_EOF)
    return tok->next;
  t->next = tok->next;
  t->at_bol = tok->at_bol;
  t->has_space = tok->has_space;
  return t;
}

// Expands the macro invoked by identifier `tok`. On success, *rest is the
// first token of the replacement (which is spliced in front of the rest of
// the stream) and true is returned.
static bool expand_macro(Token **rest, Token *tok) {
  Macro *m = find_macro(tok);
  if (!m)
    return false;
  if (hs_contains(tok->hideset, m->name))
    return false;
  // The program may have defined macros between the header and the first use of
  // a function. They are not meant for the header, whose own begin with '_'.
  if (in_table && !m->in_table && *m->name != '_')
    return false;
  if (m->dyn != DYN_NONE) {
    *rest = expand_dynamic(m, tok);
    return true;
  }

  Token *after;
  Arg *args = NULL;
  Hideset *hs;
  if (m->is_func) {
    Token *lp = tok->next;
    if (lp->kind == TK_EOF || !equal(lp, "("))
      return false;
    Token *rp;
    args = collect_args(tok, m, lp, &rp);
    after = rp->next;
    // Prosser: HS = (HS(name) & HS(')')) + name
    hs = hs_union(hs_intersection(tok->hideset, rp->hideset), hs_single(m->name));
  } else {
    after = tok->next;
    hs = hs_union(tok->hideset, hs_single(m->name));
  }

  Vec out = {0};
  subst_range(m, 0, m->nbody, args, &out);

  Token head = {0};
  Token *cur = &head;
  for (int i = 0; i < out.n; i++) {
    Token *t = out.v[i];
    if (!t)
      continue;
    t->hideset = hs_union(t->hideset, hs);
    t->at_bol = false;
    // Replacement tokens take the invocation's position (so that __LINE__ and
    // __FILE__ in a macro body, even one defined in a header, give the place
    // where the macro is used). Their `file` stays the definition's, which
    // matches their `loc`; `origin` leads back to the invocation's file.
    t->origin = tok;
    t->line_no = tok->line_no;
    t->line_delta = tok->line_delta;
    t->filename = tok->filename;
    cur->next = t;
    cur = t;
  }
  if (!head.next) {
    *rest = after;
    return true;
  }
  head.next->at_bol = tok->at_bol;
  head.next->has_space = tok->has_space;
  cur->next = after;
  *rest = head.next;
  return true;
}

//
// #if expressions: evaluated in intmax_t / uintmax_t with C's usual rules.
//

typedef struct {
  int64_t v;
  bool uns;
} PVal;

static bool in_if_expr;      // true while the operands of #if are expanded
static Token **ex_toks;      // operand tokens of the expression, EOF-terminated
static int ex_pos;
static int ex_n;

static Token *ex_peek(void) { return ex_toks[ex_pos]; }
static bool ex_is(char *op) { return equal(ex_peek(), op); }

static void ex_expect(char *op) {
  if (!ex_is(op))
    error_tok(ex_peek(), "expected '%s' in preprocessor expression", op);
  ex_pos++;
}

// Binary operator precedence (1 = ||, 10 = * / %), or -1 if not binary.
static int binary_prec(Token *t) {
  static char *levels[][5] = {
    {"||", NULL}, {"&&", NULL}, {"|", NULL}, {"^", NULL}, {"&", NULL},
    {"==", "!=", NULL}, {"<", "<=", ">", ">=", NULL}, {"<<", ">>", NULL},
    {"+", "-", NULL}, {"*", "/", "%", NULL},
  };
  for (int lvl = 0; lvl < 10; lvl++)
    for (int k = 0; levels[lvl][k]; k++)
      if (equal(t, levels[lvl][k]))
        return lvl + 1;
  return -1;
}

static PVal ex_comma(bool ev);

static PVal ex_primary(bool ev) {
  Token *t = ex_peek();
  PVal r = {0, false};
  if (equal(t, "(")) {
    ex_pos++;
    r = ex_comma(ev);
    ex_expect(")");
    return r;
  }
  if (t->kind == TK_NUM) {
    if (t->ty->kind == TY_FLOAT || t->ty->kind == TY_DOUBLE || t->ty->kind == TY_LDOUBLE)
      error_tok(t, "floating constant in preprocessor expression");
    ex_pos++;
    // In #if every integer is intmax_t, or uintmax_t when it has a 'u' suffix
    // or does not fit in intmax_t (6.10.1). Unsigned types from hex/octal
    // constants that fit in intmax_t are therefore signed here.
    bool has_u = memchr(t->loc, 'u', t->len) || memchr(t->loc, 'U', t->len);
    if (is_bitint(t->ty)) {   // a wb constant acts as (u)intmax_t too
      for (int i = 1; t->wide && i < t->ty->size / 8; i++)
        if (t->wide[i])
          error_tok(t, "integer constant is too large for a preprocessor expression");
    }
    r.v = t->val;
    r.uns = (t->ty->is_unsigned || t->wide) && (has_u || t->val < 0);
    return r;
  }
  if (t->kind == TK_KEYWORD) {
    // true/false are keywords; every other identifier or keyword is 0.
    ex_pos++;
    r.v = equal(t, "true");
    return r;
  }
  if (t->kind == TK_IDENT) {
    ex_pos++;
    r.v = opt_cxx_version && equal(t, "true");
    return r;
  }
  if (t->kind == TK_EOF)
    error_tok(t, "expected value in expression");
  error_tok(t, "token is not valid in preprocessor expressions");
}

static PVal ex_unary(bool ev) {
  Token *t = ex_peek();
  PVal r;
  if (equal(t, "+")) {
    ex_pos++;
    return ex_unary(ev);
  }
  if (equal(t, "-")) {
    ex_pos++;
    r = ex_unary(ev);
    r.v = (int64_t)(0 - (uint64_t)r.v);
    return r;
  }
  if (equal(t, "~")) {
    ex_pos++;
    r = ex_unary(ev);
    r.v = ~r.v;
    return r;
  }
  if (equal(t, "!")) {
    ex_pos++;
    r = ex_unary(ev);
    r.v = r.v == 0;
    r.uns = false;
    return r;
  }
  return ex_primary(ev);
}

// Applies a binary operator other than && and ||.
static PVal ex_apply(Token *op, PVal a, PVal b, bool ev) {
  PVal r = {0, false};
  bool uns = a.uns || b.uns;
  uint64_t x = a.v, y = b.v;
  if (equal(op, "*")) {
    r.v = (int64_t)(x * y);
    r.uns = uns;
  } else if (equal(op, "/") || equal(op, "%")) {
    r.uns = uns;
    if (y == 0) {
      if (ev)
        error_tok(op, "division by zero in #if");
      return r;
    }
    bool is_div = equal(op, "/");
    if (uns) {
      r.v = (int64_t)(is_div ? x / y : x % y);
    } else if (b.v == -1) {
      // INT64_MIN / -1 overflows; wrap like the target would.
      r.v = is_div ? (int64_t)(0 - x) : 0;
    } else {
      r.v = is_div ? a.v / b.v : a.v % b.v;
    }
  } else if (equal(op, "+")) {
    r.v = (int64_t)(x + y);
    r.uns = uns;
  } else if (equal(op, "-")) {
    r.v = (int64_t)(x - y);
    r.uns = uns;
  } else if (equal(op, "&")) {
    r.v = (int64_t)(x & y);
    r.uns = uns;
  } else if (equal(op, "|")) {
    r.v = (int64_t)(x | y);
    r.uns = uns;
  } else if (equal(op, "^")) {
    r.v = (int64_t)(x ^ y);
    r.uns = uns;
  } else if (equal(op, "<<") || equal(op, ">>")) {
    // A negative (signed) count shifts the other way, as GCC does.
    bool left = equal(op, "<<");
    if (!b.uns && b.v < 0) {
      left = !left;
      y = 0 - y;
    }
    r.uns = a.uns;
    if (left)
      r.v = y >= 64 ? 0 : (int64_t)(x << y);
    else if (a.uns)
      r.v = y >= 64 ? 0 : (int64_t)(x >> y);
    else
      r.v = y >= 64 ? (a.v < 0 ? -1 : 0) : a.v >> y;
  } else if (equal(op, "==")) {
    r.v = x == y;
  } else if (equal(op, "!=")) {
    r.v = x != y;
  } else {
    // Relational operators compare as unsigned when either side is unsigned.
    bool lt, le;
    if (uns) {
      lt = x < y;
      le = x <= y;
    } else {
      lt = a.v < b.v;
      le = a.v <= b.v;
    }
    if (equal(op, "<"))
      r.v = lt;
    else if (equal(op, "<="))
      r.v = le;
    else if (equal(op, ">"))
      r.v = !le;
    else
      r.v = !lt;
  }
  return r;
}

static PVal ex_binary(int minprec, bool ev) {
  PVal lhs = ex_unary(ev);
  for (;;) {
    Token *op = ex_peek();
    int p = binary_prec(op);
    if (p < 0 || p < minprec)
      break;
    ex_pos++;
    if (p == 1 || p == 2) {
      // || and &&: the right operand is not evaluated when the result is known.
      bool shortc = p == 1 ? lhs.v != 0 : lhs.v == 0;
      PVal rhs = ex_binary(p + 1, ev && !shortc);
      PVal r = {0, false};
      r.v = p == 1 ? (lhs.v != 0 || rhs.v != 0) : (lhs.v != 0 && rhs.v != 0);
      lhs = r;
      continue;
    }
    PVal rhs = ex_binary(p + 1, ev);
    lhs = ex_apply(op, lhs, rhs, ev);
  }
  return lhs;
}

static PVal ex_cond(bool ev) {
  PVal c = ex_binary(1, ev);
  if (!ex_is("?"))
    return c;
  ex_pos++;
  PVal a = ex_comma(ev && c.v != 0);
  ex_expect(":");
  PVal b = ex_cond(ev && c.v == 0);
  PVal r;
  r.uns = a.uns || b.uns;
  r.v = c.v ? a.v : b.v;
  return r;
}

static PVal ex_comma(bool ev) {
  PVal v = ex_cond(ev);
  while (ex_is(",")) {
    ex_pos++;
    v = ex_cond(ev);
  }
  return v;
}

//
// Operators valid only in #if: defined, __has_include, __has_builtin, ...
//

// Builds a pp-number token holding `v` (the result of an operator).
static Token *num_token(Token *like, int64_t v) {
  Token *t = scratch_tokens(like, format("%lld", (long long)v));
  t->next = NULL;
  return t;
}

// Returns the value of an identifier-argument operator such as __has_feature(x):
// the last identifier inside its parentheses.
static char *operator_name(Token *open, Token **after) {
  if (!equal(open, "("))
    error_tok(open, "expected '(' after operator");
  Token *t = open->next;
  Token *last = NULL;
  int depth = 1;
  for (; t->kind != TK_EOF; t = t->next) {
    if (equal(t, "("))
      depth++;
    else if (equal(t, ")") && --depth == 0)
      break;
    if (t->kind == TK_IDENT || t->kind == TK_KEYWORD)
      last = t;
  }
  if (t->kind == TK_EOF)
    error_tok(open, "missing ')' after operator");
  *after = t->next;
  return last ? xstrndup(last->loc, last->len) : "";
}

static bool name_in(char **list, char *name) {
  for (int i = 0; list[i]; i++)
    if (!strcmp(list[i], name))
      return true;
  return false;
}

char *cxx_trait_names[] = {
#define X(id, s) [TR_##id] = "__" s,
  CXX_TRAITS(X)
#undef X
};

static bool is_trait_name(char *s) {
  for (int i = 1; i < TR_COUNT; i++)
    if (!strcmp(cxx_trait_names[i], s))
      return true;
  return false;
}

static bool name_is_builtin(char *name) {
  static char *cxx_names[] = {
    "__builtin_addressof", "__builtin_launder", "__builtin_bit_cast", "__builtin_is_constant_evaluated",
    "__builtin_PRETTY_FUNCTION", "__type_pack_element", "__make_integer_seq", NULL,
  };
  if (startswith(name, "__builtin_") && math_function(name + 10))
    return true;
  for (int i = 0; andoc_builtin_names[i]; i++)
    if (!strcmp(andoc_builtin_names[i], name))
      return true;
  return opt_cxx_version && (name_in(cxx_names, name) || is_trait_name(name));
}

// Whether a bare identifier names a C keyword (the tokenizer's table is used).
static bool name_is_keyword(char *name) {
  Token *t = tokenize_scratch("<name>", name, NULL);
  convert_pp_tokens(t);
  return t->kind == TK_KEYWORD;
}

// Handles one of the #if-only operators at tok. Returns the replacement token
// and sets *next to the token following the operator, or returns NULL.
static Token *if_operator(Token *tok, Token **next) {
  if (equal(tok, "defined")) {
    Token *t = tok->next;
    bool paren = equal(t, "(");
    if (paren)
      t = t->next;
    if (t->kind != TK_IDENT && t->kind != TK_KEYWORD)
      error_tok(t, "operator \"defined\" requires an identifier");
    bool v = is_defined_name(t);
    t = t->next;
    if (paren) {
      if (!equal(t, ")"))
        error_tok(t, "missing ')' after \"defined\"");
      t = t->next;
    }
    *next = t;
    return num_token(tok, v);
  }

  bool embed = equal(tok, "__has_embed");
  if (embed || equal(tok, "__has_include") || equal(tok, "__has_include_next")) {
    char *what = xstrndup(tok->loc, tok->len);
    if (!equal(tok->next, "("))
      error_tok(tok->next, "expected '(' after %s", what);
    // The operand may come from a macro: copy the tokens up to the ')' and
    // expand them, then read the header name. As for #include, a <...> operand
    // is not expanded: its name is built from the raw tokens.
    bool expand = !(tok->next->next->kind == TK_STR || equal(tok->next->next, "<"));
    Token head = {0};
    Token *cur = &head;
    Token *t = tok->next->next;
    int depth = 1;
    for (; t->kind != TK_EOF; t = t->next) {
      if (equal(t, "("))
        depth++;
      else if (equal(t, ")") && --depth == 0)
        break;
      cur->next = copy_token(t);
      cur = cur->next;
    }
    if (t->kind == TK_EOF)
      error_tok(tok, "missing ')' after %s", what);
    cur->next = make_eof(t);
    if (embed) {
      *next = t->next;
      return num_token(tok, has_embed(head.next ? head.next : cur->next));
    }
    Token *operand = expand ? pp_run_mode(head.next, false) : head.next;
    bool quote;
    char *name;
    Token *after = parse_header_name(operand, &quote, &name);
    if (after->kind != TK_EOF)
      error_tok(after, "extra tokens after __has_include operand");
    int found;
    bool next_form = equal(tok, "__has_include_next");
    bool v = find_include(name, quote, next_form, tok, &found) != NULL;
    *next = t->next;
    return num_token(tok, v);
  }

  if (equal(tok, "__has_builtin") || equal(tok, "__has_attribute") ||
      equal(tok, "__has_feature") || equal(tok, "__has_extension") ||
      equal(tok, "__is_identifier") || equal(tok, "__has_c_attribute") ||
      equal(tok, "__has_cpp_attribute") || equal(tok, "__has_declspec_attribute") ||
      equal(tok, "__has_warning") || equal(tok, "__building_module")) {
    Token *after;
    char *name = operator_name(tok->next, &after);
    int64_t v = 0;
    if (equal(tok, "__has_builtin"))
      v = name_is_builtin(name);
    else if (equal(tok, "__has_attribute")) {
      // __packed__ and packed name the same attribute.
      size_t n = strlen(name);
      if (n > 4 && !strncmp(name, "__", 2) && !strcmp(name + n - 2, "__"))
        name = xstrndup(name + 2, n - 4);
      v = name_in(known_attributes, name);
    }
    else if (equal(tok, "__has_feature") || equal(tok, "__has_extension"))
      v = name_in(known_features, name);
    else if (equal(tok, "__has_c_attribute"))
      v = c_attribute_version(tok->next->next);
    else if (equal(tok, "__is_identifier"))
      v = !name_is_keyword(name);
    *next = after;
    return num_token(tok, v);
  }
  return NULL;
}

// #if / #elif controlling expression: `line` is the rest of the directive
// line (EOF-terminated). Expands it, then evaluates it.
static PVal eval_pp_expr(Token *line, Token *hash) {
  bool saved = in_if_expr;
  in_if_expr = true;
  Token *list = pp_run_mode(line, false);
  in_if_expr = saved;
  convert_pp_tokens(list);

  int n = 0;
  Token *eof = list;
  for (Token *t = list; t->kind != TK_EOF; t = t->next) {
    n++;
    eof = t->next;
  }
  if (n == 0)
    error_tok(hash, "expected an expression");
  Token **saved_toks = ex_toks;    // __has_embed(... limit(expr)) nests
  int saved_pos = ex_pos, saved_n = ex_n;
  ex_toks = xcalloc(n + 1, sizeof(Token *));
  Token *t = list;
  for (int i = 0; i < n; i++, t = t->next)
    ex_toks[i] = t;
  ex_toks[n] = eof;
  ex_pos = 0;
  ex_n = n;
  PVal v = ex_comma(true);
  if (ex_pos != ex_n)
    error_tok(ex_peek(), "missing binary operator before token");
  ex_toks = saved_toks;
  ex_pos = saved_pos;
  ex_n = saved_n;
  return v;
}

static bool eval_if_line(Token *line, Token *hash) {
  return eval_pp_expr(line, hash).v != 0;
}

//
// Directives
//

typedef struct CondIncl {
  struct CondIncl *next;
  bool included;     // a branch of this group has been taken (or none may be)
  bool in_else;      // #else seen
  Token *tok;        // the opening directive, for diagnostics
} CondIncl;

static CondIncl *cond_stack;

// Reads the rest of a directive line. The result is EOF-terminated; *rest is
// the first token of the following line.
static Token *read_line(Token *hash, Token *tok, Token **rest) {
  Token head = {0};
  Token *cur = &head;
  while (tok->kind != TK_EOF && !tok->at_bol) {
    bake(tok);
    cur->next = tok;
    cur = tok;
    tok = tok->next;
  }
  *rest = tok;
  Token *eof = make_eof(hash);
  if (!head.next)
    return eof;
  cur->next = eof;
  return head.next;
}

// Skips a false (or already-taken) conditional group. Returns the '#' of the
// next #elif/#else/#endif of the same level (or the EOF token).
static Token *skip_group(Token *tok) {
  int depth = 0;
  for (; tok->kind != TK_EOF; tok = tok->next) {
    if (!(tok->at_bol && equal(tok, "#")))
      continue;
    Token *name = tok->next;
    if (name->kind == TK_EOF || name->at_bol)
      continue;
    if (equal(name, "if") || equal(name, "ifdef") || equal(name, "ifndef")) {
      depth++;
    } else if (equal(name, "endif")) {
      if (depth == 0)
        return tok;
      depth--;
    } else if (depth == 0 && (equal(name, "elif") || equal(name, "elifdef") ||
                              equal(name, "elifndef") || equal(name, "else"))) {
      return tok;
    }
  }
  return tok;
}

// The operand of #define or #undef.
static void check_macro_name(Token *t) {
  if (t->kind != TK_IDENT && t->kind != TK_KEYWORD)
    error_tok(t, "macro names must be identifiers");
  if (equal(t, "defined") || equal(t, "__VA_ARGS__") || equal(t, "__VA_OPT__") ||
      equal(t, "__has_include") || equal(t, "__has_embed") || equal(t, "__has_c_attribute"))
    error_tok(t, "\"%.*s\" cannot be used as a macro name", t->len, t->loc);
}

// Constraints on a replacement list (C23 6.10.5): the operands of # and ##,
// and where __VA_ARGS__ and __VA_OPT__ may appear.
static void check_macro(Macro *m, Token *name) {
  int opt_end = -1;    // closing ')' of the __VA_OPT__ being checked
  int opt_start = -1;  // first token of its content
  for (int i = 0; i < m->nbody; i++) {
    Token *t = m->body[i];
    if (t->kind == TK_PUNCT) {
      if (equal(t, "##")) {
        if (i == 0 || i == m->nbody - 1 || i == opt_start || i + 1 == opt_end)
          error_tok(t, "'##' cannot appear at either end of a %s",
                    i == 0 || i == m->nbody - 1 ? "macro expansion" : "__VA_OPT__");
      } else if (m->is_func && equal(t, "#") && !opt_pp_asm) {
        if (i + 1 == m->nbody ||
            (param_index(m, m->body[i + 1]) < 0 && !is_va_opt_at(m, i + 1)))
          error_tok(t, "'#' is not followed by a macro parameter");
      }
      continue;
    }
    if (t->kind != TK_IDENT || t->loc[0] != '_' || t->loc[1] != '_' || t->len < 10)
      continue;
    if (equal(t, "__VA_OPT__")) {
      if (!m->is_variadic)
        error_tok(t, "__VA_OPT__ is only allowed in a variadic macro");
      if (i < opt_end)
        error_tok(t, "__VA_OPT__ may not contain another __VA_OPT__");
      if (!is_va_opt_at(m, i))
        error_tok(t, "__VA_OPT__ must be followed by '('");
      opt_start = i + 2;
      opt_end = va_opt_close(m, i + 1);
    } else if (equal(t, "__VA_ARGS__") && param_index(m, t) < 0) {
      warn_tok(t, "__VA_ARGS__ can only appear in the expansion of a variadic macro");
    }
  }
}

// Whether two definitions are the same (C23 6.10.5): kind, parameters, and
// replacement lists with equal spelling and white space in the same places.
static bool same_macro(Macro *a, Macro *b) {
  if (a->is_func != b->is_func || a->is_variadic != b->is_variadic || a->nparams != b->nparams ||
      a->nbody != b->nbody || a->dyn != b->dyn)
    return false;
  for (int i = 0; i < a->nparams; i++)
    if (strcmp(a->params[i], b->params[i]))
      return false;
  for (int i = 0; i < a->nbody; i++) {
    Token *x = a->body[i], *y = b->body[i];
    if (x->len != y->len || memcmp(x->loc, y->loc, x->len) || (i && x->has_space != y->has_space))
      return false;
  }
  return true;
}

// Whether the token comes from a header of the system directories.
static bool in_system_header(Token *tok) {
  return file_dir(use_file(tok)) >= quote_include_paths.len + include_paths.len;
}

// Whether a file is one of the headers that come with andoc.
static bool is_own_header(File *f) {
  size_t n = andoc_resource_dir ? strlen(andoc_resource_dir) : 0;
  while (n > 1 && andoc_resource_dir[n - 1] == '/')
    n--;
  return n && !strncmp(f->name, andoc_resource_dir, n) && startswith(f->name + n, "/include/");
}

// Warns when tokens are left on a directive line.
static void check_line_end(Token *name, Token *t) {
  if (t->kind != TK_EOF && !in_system_header(name))
    warn_tok(t, "extra tokens at end of #%.*s directive", name->len, name->loc);
}

// Defines a macro from a token list that starts with the macro name and ends
// with TK_EOF (the part of a #define line after "define").
static Macro *define_from_tokens(Token *t) {
  check_macro_name(t);
  Token *name = t;

  Macro *m = xcalloc(1, sizeof(Macro));
  m->name = intern(t->loc, t->len);
  int nlen = t->len;
  t = t->next;

  if (t->kind != TK_EOF && equal(t, "(") && !t->has_space) {
    m->is_func = true;
    StringArray params = {0};
    t = t->next;
    if (!equal(t, ")")) {
      for (;;) {
        if (equal(t, "...")) {
          m->is_variadic = true;
          strarray_push(&params, "__VA_ARGS__");
          t = t->next;
          break;
        }
        if (t->kind != TK_IDENT)
          error_tok(t, "expected parameter name");
        if (equal(t, "__VA_ARGS__") || equal(t, "__VA_OPT__"))
          error_tok(t, "%.*s cannot be a macro parameter", t->len, t->loc);
        for (int i = 0; i < params.len; i++)
          if (equal(t, params.data[i]))
            error_tok(t, "duplicate macro parameter '%s'", params.data[i]);
        strarray_push(&params, xstrndup(t->loc, t->len));
        t = t->next;
        if (equal(t, "...")) {   // GNU named variadic parameter
          m->is_variadic = true;
          t = t->next;
          break;
        }
        if (!equal(t, ","))
          break;
        t = t->next;
      }
    }
    t = skip(t, ")");
    m->params = params.data;
    m->nparams = params.len;
  }

  Vec body = {0};
  for (; t->kind != TK_EOF; t = t->next)
    vec_push(&body, copy_token(t));
  m->body = body.v;
  m->nbody = body.n;
  if (m->nbody)
    check_macro(m, name);
  hashmap_put2(&macros, m->name, nlen, m);
  return m;
}

// Handles `#line N "file"` and the GNU line marker `# N "file" flags`.
// Both set the line number of the line after the directive.
static void apply_line(Token *hash, long n, char *fname) {
  File *f = hash->file;
  int raw_next = (hash->line_no - hash->line_delta) + 1;
  f->line_delta = (int)(n - raw_next);
  if (fname)
    f->display_name = fname;
}

static void do_line_directive(Token *hash, Token *line) {
  line = pp_run_mode(line, false);
  convert_pp_tokens(line);
  if (line->kind != TK_NUM || line->ty->kind == TY_DOUBLE || line->ty->kind == TY_FLOAT ||
      line->ty->kind == TY_LDOUBLE)
    error_tok(line, "\"%.*s\" after #line is not a positive integer", line->len, line->loc);
  char *fname = NULL;
  Token *t = line->next;
  if (t->kind == TK_STR)
    fname = (char *)t->str;
  else if (t->kind != TK_EOF)
    error_tok(t, "invalid filename after #line");
  apply_line(hash, (long)line->val, fname);
}

static void do_line_marker(Token *hash, Token *num, Token *line) {
  char *digits = xstrndup(num->loc, num->len);
  for (char *p = digits; *p; p++)
    if (!isdigit((unsigned char)*p))
      error_tok(num, "invalid line marker");
  char *fname = NULL;
  if (line->kind == TK_STR)
    fname = (char *)line->str;
  apply_line(hash, strtol(digits, NULL, 10), fname);
}

// Emits the tokens of a text (produced by a pragma) into the output.
static void emit_text(Token *hash, char *text, Token **cur) {
  Token *t = scratch_tokens(hash, text);
  t->at_bol = true;
  for (; t->kind != TK_EOF; t = t->next)
    emit(cur, t);
}

// Parses "( ... )" at t. Returns the tokens inside as spelled text and sets
// *after to the token following ')'.
static char *spell_group(Token *open, Token **after) {
  Token *t = skip(open, "(");
  ByteBuf b = {0};
  int depth = 1;
  for (; t->kind != TK_EOF; t = t->next) {
    if (equal(t, "("))
      depth++;
    else if (equal(t, ")") && --depth == 0)
      break;
    if (b.len)
      buf_u8(&b, ' ');
    buf_write(&b, t->loc, t->len);
  }
  if (t->kind == TK_EOF)
    error_tok(open, "missing ')'");
  buf_u8(&b, 0);
  *after = t->next;
  return (char *)b.data;
}

// Reads ( "string" "string" ... ) and returns the unescaped, concatenated text.
static char *string_list_arg(Token *open, Token **after) {
  Token *t = skip(open, "(");
  if (t->kind != TK_STR)
    error_tok(t, "expected a string literal");
  ByteBuf b = {0};
  for (; t->kind == TK_STR; t = t->next) {
    char *s = destringize(t);
    buf_write(&b, s, strlen(s));
  }
  *after = skip(t, ")");
  buf_u8(&b, 0);
  return (char *)b.data;
}

// Reads ( "string" ) and returns the unescaped string.
static char *string_literal(Token *t, Token **after) {
  if (t->kind != TK_STR)
    error_tok(t, "expected a string literal");
  char *s = destringize(t);
  *after = skip(t->next, ")");
  return s;
}

static char *string_arg(Token *open, Token **after) {
  return string_literal(skip(open, "("), after);
}

// #pragma GCC target ("..."), push_options, pop_options and reset_options. The
// macros change here; the parser gets the features as a number.
static void target_pragma(Token *hash, Token *t, Token **cur) {
  static unsigned stack[64], now;
  static int depth;
  static bool started;
  if (!started) {
    now = opt_isa;
    started = true;
  }
  unsigned isa = now;
  if (equal(t, "push_options")) {
    if (depth == 64)
      error_tok(t, "too many #pragma GCC push_options");
    stack[depth++] = now;
  } else if (equal(t, "pop_options")) {
    if (depth)
      isa = stack[--depth];
  } else if (equal(t, "reset_options")) {
    isa = opt_isa;
  } else {
    bool paren = equal(t->next, "(");
    for (t = paren ? t->next->next : t->next; t->kind == TK_STR; t = equal(t->next, ",") ? t->next->next : t->next)
      if (!isa_target(destringize(t), &isa))
        warn_tok(t, "unknown target %.*s", t->len, t->loc);
  }
  if (isa == now)
    return;
  isa_change_macros(now, isa, define_macro, undef_macro);
  now = isa;
  emit_text(hash, format("__andoc_pragma_target ( %u )", isa), cur);
}

// #pragma (and _Pragma) with the pragma's tokens, EOF-terminated. Pragmas the
// compiler acts on are handled; `pack`, `weak` and `GCC visibility` become
// tokens for the parser; others are ignored.
static void do_pragma(Token *hash, Token *line, Token **cur) {
  if (line->kind == TK_EOF)
    return;
  Token *t = line;
  if (equal(t, "once")) {
    hashmap_put(&once_files, real_key(hash->file->name), (void *)1);
    return;
  }
  if (equal(t, "push_macro") || equal(t, "pop_macro")) {
    Token *after;
    char *name = string_arg(t->next, &after);
    if (equal(t, "push_macro")) {
      PushedMacro *p = xcalloc(1, sizeof(PushedMacro));
      p->macro = hashmap_get(&macros, name);
      p->next = hashmap_get(&pushed, name);
      hashmap_put(&pushed, name, p);
    } else {
      PushedMacro *p = hashmap_get(&pushed, name);
      if (!p)
        return;
      hashmap_put(&pushed, name, p->next);
      if (p->macro)
        hashmap_put(&macros, name, p->macro);
      else
        hashmap_delete(&macros, name);
    }
    return;
  }
  if (equal(t, "pack")) {
    char *inner = "";
    if (t->next->kind != TK_EOF && equal(t->next, "(")) {
      Token *after;
      inner = spell_group(t->next, &after);
    }
    emit_text(hash, format("__andoc_pragma_pack ( %s )", inner), cur);
    return;
  }
  if (equal(t, "weak")) {
    Token *name = t->next;
    if (name->kind != TK_IDENT)
      error_tok(name, "expected identifier after #pragma weak");
    if (equal(name->next, "=")) {
      Token *target = name->next->next;
      emit_text(hash, format("__andoc_pragma_weak ( %.*s , %.*s )", name->len, name->loc,
                             target->len, target->loc), cur);
    } else {
      emit_text(hash, format("__andoc_pragma_weak ( %.*s )", name->len, name->loc), cur);
    }
    return;
  }
  if (equal(t, "STDC")) {
    t = t->next;
    if (equal(t, "FENV_ACCESS") && t->next->kind != TK_EOF)
      emit_text(hash, equal(t->next, "ON") ? "__andoc_pragma_fenv ( ON )"
                                           : "__andoc_pragma_fenv ( OFF )", cur);
    else if (equal(t, "CX_LIMITED_RANGE") && t->next->kind != TK_EOF)
      emit_text(hash, equal(t->next, "ON") ? "__andoc_pragma_fenv ( CX_ON )"
                                           : "__andoc_pragma_fenv ( CX_OFF )", cur);
    else if (equal(t, "FENV_ROUND") && !equal(t->next, "FE_DYNAMIC") &&
             !equal(t->next, "FE_TONEAREST"))
      error_tok(t, "#pragma STDC FENV_ROUND supports only FE_DYNAMIC and FE_TONEAREST");
    return;    // FP_CONTRACT: ignored, as by gcc (-ffp-contract)
  }
  if (equal(t, "message")) {      // ("text") or "text"
    Token *after;
    char *msg = t->next->kind == TK_STR ? destringize(t->next) : string_list_arg(t->next, &after);
    fprintf(stderr, "note: #pragma message: %s\n", msg);
    return;
  }
  if (equal(t, "andoc") && equal(t->next, "table") && is_own_header(hash->file)) {
    if (t->next->next->kind != TK_STR)
      error_tok(t, "expected a string literal");
    read_table(hash, destringize(t->next->next), *cur);
    return;
  }
  if (equal(t, "GCC") || equal(t, "clang")) {
    bool gcc = equal(t, "GCC");
    t = t->next;
    if (!gcc && !equal(t, "diagnostic"))
      return;
    if (equal(t, "target") || equal(t, "push_options") || equal(t, "pop_options") || equal(t, "reset_options")) {
      target_pragma(hash, t, cur);
    } else if (equal(t, "poison")) {
      for (t = t->next; t->kind != TK_EOF; t = t->next)
        hashmap_put2(&poisoned, t->loc, t->len, (void *)1);
    } else if (equal(t, "diagnostic")) {
      Token *act = t->next;
      if (act->kind != TK_EOF) {
        Token *s = act->next;
        bool named = s->kind != TK_EOF && s->len > 4 && startswith(s->loc, "\"-W");
        diag_pragma(hash, xstrndup(act->loc, act->len), named ? xstrndup(s->loc + 3, s->len - 4) : NULL);
      }
    } else if (equal(t, "warning")) {
      Token *after;
      warn_tok(hash, "%s", string_arg(t->next, &after));
    } else if (equal(t, "error")) {
      Token *after;
      error_tok(hash, "%s", string_arg(t->next, &after));
    } else if (equal(t, "visibility")) {
      Token *op = t->next;
      if (!equal(op, "push") && !equal(op, "pop"))
        return;
      if (equal(op->next, "(")) {
        Token *after;
        char *arg = spell_group(op->next, &after);
        emit_text(hash, format("__andoc_pragma_visibility ( %.*s , %s )", op->len, op->loc, arg), cur);
      } else {
        emit_text(hash, format("__andoc_pragma_visibility ( %.*s )", op->len, op->loc), cur);
      }
    }
    return;
  }
  // system_header, dependency, ... : nothing to do.
}

// Reads the operand of #include / #include_next / #import and includes it.
static Token *do_include(Token *hash, Token *line, Token *rest, bool next, bool import) {
  if (line->kind == TK_EOF)
    error_tok(hash, "#include expects \"FILENAME\" or <FILENAME>");
  if (line->kind != TK_STR && !equal(line, "<")) {
    line = pp_run_mode(line, false);
    if (line->kind == TK_EOF)
      error_tok(hash, "#include expects \"FILENAME\" or <FILENAME>");
  }
  bool quote;
  char *name;
  parse_header_name(line, &quote, &name);
  int found;
  char *path = find_include(name, quote, next, hash, &found);
  if (!path)
    error_tok(hash, "%s: No such file or directory", name);
  return include_file(hash, path, found, rest, import);
}

//
// #embed and __has_embed (C23 6.10.4, 6.10.2)
//

StringArray embed_paths;   // --embed-dir

typedef struct {
  char *name, *path;                // path is NULL when not found
  char *unknown;                    // first parameter that is not supported
  int64_t limit, offset;            // limit is -1 when not given
  Token *prefix, *suffix, *if_empty;  // EOF-terminated, or NULL when not given
} Embed;

static bool attr_word(Token *t, char *word) {   // word or __word__
  int n = strlen(word);
  if (t->len == n)
    return !memcmp(t->loc, word, n);
  return t->len == n + 4 && !memcmp(t->loc, "__", 2) && !memcmp(t->loc + 2, word, n) &&
         !memcmp(t->loc + 2 + n, "__", 2);
}

// The balanced tokens between the '(' at open and its ')', EOF-terminated.
static Token *balanced_group(Token *open, Token **after) {
  if (!equal(open, "("))
    error_tok(open, "expected '(' after the embed parameter name");
  char stack[256];
  int depth = 0;
  Token head = {0};
  Token *cur = &head;
  for (Token *t = open;; t = t->next) {
    if (t->kind == TK_EOF)
      error_tok(open, "missing ')' in embed parameter");
    if (t->kind == TK_PUNCT) {
      char *close = equal(t, "(") ? ")" : equal(t, "[") ? "]" : equal(t, "{") ? "}" : NULL;
      if (close) {
        if (depth == sizeof(stack))
          error_tok(t, "embed parameter nested too deeply");
        stack[depth++] = *close;
      } else if (equal(t, ")") || equal(t, "]") || equal(t, "}")) {
        char c = equal(t, ")") ? ')' : equal(t, "]") ? ']' : '}';
        if (stack[--depth] != c)
          error_tok(t, "unbalanced '%.*s' in embed parameter", t->len, t->loc);
        if (depth == 0) {
          *after = t->next;
          cur->next = make_eof(t);
          return head.next;
        }
      }
    }
    if (t != open)
      cur = cur->next = copy_token(t);
  }
}

static int64_t embed_number(Token *group, Token *name) {
  for (Token *t = group; t->kind != TK_EOF; t = t->next)
    if (equal(t, "defined"))
      error_tok(t, "'defined' cannot be used in an embed parameter");
  PVal v = eval_pp_expr(group, name);
  if (v.v < 0 && !v.uns)
    error_tok(name, "the value of embed parameter '%.*s' is negative", name->len, name->loc);
  return v.v < 0 ? INT64_MAX : v.v;
}

static char *find_embed(char *name, bool quote, Token *tok) {
  int found;
  char *path = find_include(name, quote, false, tok, &found);
  for (int i = 0; !path && i < embed_paths.len; i++) {
    char *cand = format("%s/%s", embed_paths.data[i], name);
    if (file_exists(cand))
      path = cand;
  }
  // An absolute name may also be a device (with a limit).
  struct stat st;
  if (!path && is_absolute_path(name) && stat(name, &st) == 0 && !S_ISDIR(st.st_mode))
    path = name;
  return path;
}

// Parses the operand: a header name, then parameters.
static void parse_embed(Token *line, Token *dir, Embed *e) {
  *e = (Embed){.limit = -1};
  if (line->kind != TK_STR && !equal(line, "<"))
    line = pp_run_mode(line, false);
  if (line->kind == TK_EOF)
    error_tok(dir, "expected \"FILENAME\" or <FILENAME>");
  bool quote;
  char *name;
  Token *t = parse_header_name(line, &quote, &name);
  e->name = name;
  e->path = find_embed(name, quote, dir);
  bool has_offset = false;
  while (t->kind != TK_EOF) {
    if (t->kind != TK_IDENT && t->kind != TK_KEYWORD)
      error_tok(t, "expected an embed parameter name");
    Token *pname = t;
    Token *scope = NULL;
    t = t->next;
    if (equal(t, "::") || (equal(t, ":") && equal(t->next, ":") && !t->next->has_space)) {
      scope = pname;
      pname = equal(t, "::") ? t->next : t->next->next;
      if (pname->kind != TK_IDENT && pname->kind != TK_KEYWORD)
        error_tok(pname, "expected an embed parameter name");
      t = pname->next;
    }
    Token **text = NULL;
    if (!scope)
      text = attr_word(pname, "prefix") ? &e->prefix : attr_word(pname, "suffix") ? &e->suffix
             : attr_word(pname, "if_empty") ? &e->if_empty : NULL;
    bool limit = !scope && attr_word(pname, "limit");
    bool offset = scope && (attr_word(scope, "gnu") || attr_word(scope, "clang")) &&
                  attr_word(pname, "offset");
    Token *group = NULL;
    if (text || limit || offset || equal(t, "("))
      group = balanced_group(t, &t);
    if ((text && *text) || (limit && e->limit >= 0) || (offset && has_offset))
      error_tok(pname, "duplicate embed parameter '%.*s'", pname->len, pname->loc);
    if (text)
      *text = group;
    else if (limit)
      e->limit = embed_number(group, pname);
    else if (offset) {
      e->offset = embed_number(group, pname);
      has_offset = true;
    } else if (!e->unknown)
      e->unknown = format("%.*s%s%.*s", scope ? scope->len : 0, scope ? scope->loc : "",
                          scope ? "::" : "", pname->len, pname->loc);
  }
}

// Reads the resource (after offset, at most limit bytes); NULL if unreadable.
static char *read_embed(Embed *e, size_t *len) {
  FILE *fp = fopen(e->path, "rb");
  if (!fp)
    return NULL;
  struct stat st;
  size_t cap = 65536;
  if (stat(e->path, &st) == 0 && S_ISREG(st.st_mode)) {
    int64_t left = (int64_t)st.st_size > e->offset ? (int64_t)st.st_size - e->offset : 0;
    if (e->offset && fseek(fp, (long)MIN(e->offset, (int64_t)st.st_size), SEEK_SET) != 0)
      left = 0;
    cap = (size_t)left + 1;
  } else {
    for (int64_t i = 0; i < e->offset && fgetc(fp) != EOF; i++)
      ;
  }
  if (e->limit >= 0 && (uint64_t)e->limit < cap)
    cap = e->limit;
  char *buf = malloc(cap + 1);
  size_t n = 0;
  while (buf) {
    size_t want = cap - n;
    if (e->limit >= 0 && (uint64_t)want > (uint64_t)e->limit - n)
      want = e->limit - n;
    size_t k = want ? fread(buf + n, 1, want, fp) : 0;
    n += k;
    if (k < want || (e->limit >= 0 && n == (uint64_t)e->limit))
      break;
    if (n == cap)
      buf = realloc(buf, (cap *= 2) + 1);
  }
  fclose(fp);
  if (!buf)
    error("out of memory");
  *len = n;
  return buf;
}

static int has_embed(Token *line) {
  Embed e;
  parse_embed(line, line, &e);
  if (!e.path || e.unknown)
    return 0;    // __STDC_EMBED_NOT_FOUND__
  if (e.limit != 0) {
    if (e.limit < 0 || e.limit > 1)
      e.limit = 1;
    size_t n;
    if (!read_embed(&e, &n))
      return 0;
    if (n)
      return 1;  // __STDC_EMBED_FOUND__
  }
  return 2;      // __STDC_EMBED_EMPTY__
}

// The digits of 0..255 and a comma, for the tokens that stand for data.
static File *embed_text(int *pos) {
  static File *f;
  static int start[257];
  if (!f) {
    ByteBuf b = {0};
    for (int i = 0; i < 256; i++) {
      start[i] = b.len;
      char *s = format("%d ", i);
      buf_write(&b, s, strlen(s));
    }
    start[256] = b.len;
    buf_write(&b, ",\n", 3);
    f = new_file("<embed>", -1, (char *)b.data);
  }
  memcpy(pos, start, sizeof(start));
  return f;
}

static void embed_byte(Token *t, uint8_t v) {
  static int pos[257];
  File *f = embed_text(pos);
  t->kind = TK_NUM;
  t->file = f;
  t->loc = f->contents + pos[v];
  t->len = v < 10 ? 1 : v < 100 ? 2 : 3;
  t->val = v;
  t->fval = v;
  t->ty = ty_int;
  t->str = NULL;
}

// Splits a TK_EMBED token (the list of its bytes) after n bytes, in place:
// t, a comma, and a TK_EMBED for the rest.
void split_embed(Token *t, int64_t n) {
  if (n >= t->val)
    return;
  static int pos[257];
  File *f = embed_text(pos);
  Token *rest = arena_alloc(sizeof(Token));
  Token *comma = arena_alloc(sizeof(Token));
  *rest = *t;
  *comma = *t;
  rest->str = t->str + n;
  rest->val = t->val - n;
  rest->has_space = true;
  comma->kind = TK_PUNCT;
  comma->file = f;
  comma->loc = f->contents + pos[256];
  comma->len = 1;
  comma->str = NULL;
  comma->val = 0;
  comma->has_space = false;
  rest->at_bol = comma->at_bol = false;
  comma->next = rest;
  t->val = n;
  t->next = comma;
}

// Turns the first byte of a TK_EMBED token into a number token, in place.
void embed_first(Token *t) {
  split_embed(t, 1);
  embed_byte(t, (uint8_t)t->str[0]);
}

static void expand_embed(Token *t) {
  int64_t n = t->val;
  for (int64_t i = 0; i < n; i++) {
    embed_first(t);
    t = t->next ? t->next->next : NULL;
  }
}

// Appends a list to *cur, positioned at the directive. The tokens are read
// again with the text after the directive, so macros in them are expanded.
static void embed_push(Token **cur, Token *list, Token *hash) {
  for (; list && list->kind != TK_EOF; list = list->next) {
    Token *t = copy_token(list);
    bake(t);
    t->origin = hash;
    t->at_bol = false;
    (*cur)->next = t;
    *cur = t;
  }
}

static Token *do_embed(Token *hash, Token *line, Token *rest) {
  Embed e;
  parse_embed(line, hash, &e);
  if (e.unknown)
    error_tok(hash, "unknown embed parameter '%s'", e.unknown);
  size_t n = 0;
  char *data = NULL;
  if (!e.path || !(data = read_embed(&e, &n)))
    error_tok(hash, "%s: No such file or directory", e.name);
  char *key = real_key(e.path);
  if (!hashmap_get(&seen_files, key)) {
    hashmap_put(&seen_files, key, (void *)1);
    strarray_push(&included_files, e.path);
  }
  Token head = {0};
  Token *cur = &head;
  if (n == 0) {
    embed_push(&cur, e.if_empty, hash);
  } else {
    embed_push(&cur, e.prefix, hash);
    Token *t = copy_token(hash);
    t->kind = TK_EMBED;
    t->str = data;
    t->val = n;
    t->origin = hash;
    t->at_bol = false;
    t->has_space = true;
    t->next = NULL;
    cur = cur->next = t;
    if (n < 32)
      expand_embed(t);
    while (cur->next)
      cur = cur->next;
    embed_push(&cur, e.suffix, hash);
  }
  if (!head.next)
    return rest;
  head.next->at_bol = true;
  cur->next = rest;
  return head.next;
}

// Values of __has_c_attribute (C23 6.7.13); gnu:: attributes have the value 1.
static int64_t c_attribute_version(Token *t) {
  static struct {
    char *name;
    int version;
  } std[] = {
    {"nodiscard", 202003}, {"maybe_unused", 202106}, {"deprecated", 201904},
    {"fallthrough", 201910}, {"noreturn", 202202}, {"_Noreturn", 202202},
    {"unsequenced", 202207}, {"reproducible", 202207},
  };
  if (t->kind != TK_IDENT && t->kind != TK_KEYWORD)
    error_tok(t, "expected an attribute name");
  if (equal(t->next, ":") && equal(t->next->next, ":")) {
    Token *a = t->next->next->next;
    for (int i = 0; attr_word(t, "gnu") && known_attributes[i]; i++)
      if (attr_word(a, known_attributes[i]))
        return 1;
    return 0;
  }
  if (!equal(t->next, ")"))
    error_tok(t->next, "expected ')' after the attribute name");
  for (size_t i = 0; i < sizeof(std) / sizeof(std[0]); i++)
    if (attr_word(t, std[i].name))
      return std[i].version;
  return 0;
}

// Processes a directive whose '#' is `hash`. Output tokens (from #pragma) are
// appended through *cur. Returns the token that continues the stream.
static Token *directive(Token *hash, Token **cur) {
  Token *name = hash->next;
  if (name->kind == TK_EOF || name->at_bol)
    return name;   // the null directive
  bake(name);
  Token *rest;
  Token *line = read_line(hash, name->next, &rest);

  // In assembly this can be a comment, and the assembler drops those anyway.
  static char *known[] = {"if", "ifdef", "ifndef", "elif", "elifdef", "elifndef", "else", "endif",
                          "define", "undef", "include", "include_next", "import", "line", "error",
                          "warning", NULL};
  if (opt_pp_asm && !name_in(known, xstrndup(name->loc, name->len)))
    return rest;

  if (name->kind == TK_PP_NUM) {
    do_line_marker(hash, name, line);
    return rest;
  }
  if (name->kind != TK_IDENT && name->kind != TK_KEYWORD)
    error_tok(name, "invalid preprocessing directive");

  if (equal(name, "if")) {
    CondIncl *c = xcalloc(1, sizeof(CondIncl));
    c->tok = name;
    c->next = cond_stack;
    cond_stack = c;
    bool v = eval_if_line(line, name);
    c->included = v;
    return v ? rest : skip_group(rest);
  }
  if (equal(name, "ifdef") || equal(name, "ifndef")) {
    CondIncl *c = xcalloc(1, sizeof(CondIncl));
    c->tok = name;
    c->next = cond_stack;
    cond_stack = c;
    if (line->kind != TK_IDENT && line->kind != TK_KEYWORD)
      error_tok(name, "macro names must be identifiers");
    check_line_end(name, line->next);
    bool v = is_defined_name(line);
    if (equal(name, "ifndef"))
      v = !v;
    c->included = v;
    return v ? rest : skip_group(rest);
  }
  if (equal(name, "elif") || equal(name, "elifdef") || equal(name, "elifndef")) {
    CondIncl *c = cond_stack;
    if (!c)
      error_tok(name, "#%.*s without #if", name->len, name->loc);
    if (c->in_else)
      error_tok(name, "#%.*s after #else", name->len, name->loc);
    if (c->included)
      return skip_group(rest);
    bool v;
    if (equal(name, "elif")) {
      v = eval_if_line(line, name);
    } else {
      if (line->kind != TK_IDENT && line->kind != TK_KEYWORD)
        error_tok(name, "macro names must be identifiers");
      check_line_end(name, line->next);
      v = is_defined_name(line);
      if (equal(name, "elifndef"))
        v = !v;
    }
    if (v) {
      c->included = true;
      return rest;
    }
    return skip_group(rest);
  }
  if (equal(name, "else")) {
    CondIncl *c = cond_stack;
    if (!c)
      error_tok(name, "#else without #if");
    if (c->in_else)
      error_tok(name, "#else after #else");
    check_line_end(name, line);
    c->in_else = true;
    if (c->included)
      return skip_group(rest);
    c->included = true;
    return rest;
  }
  if (equal(name, "endif")) {
    if (!cond_stack)
      error_tok(name, "#endif without #if");
    check_line_end(name, line);
    cond_stack = cond_stack->next;
    return rest;
  }

  // Everything else is only seen in live groups.
  if (equal(name, "define")) {
    if (line->kind == TK_EOF)
      error_tok(name, "macro name missing");
    Macro *old = find_macro(line);
    Macro *m = define_from_tokens(line);
    if (!m->is_func && m->nbody && !line->next->has_space && !in_system_header(name))
      warn_tok(line->next, "missing white space after the macro name");
    if (old && !same_macro(old, m) && !in_system_header(name))
      warn_tok(line, "\"%s\" redefined", m->name);
    return rest;
  }
  if (equal(name, "undef")) {
    if (line->kind == TK_EOF)
      error_tok(name, "macro name missing");
    check_macro_name(line);
    check_line_end(name, line->next);
    undef_macro(xstrndup(line->loc, line->len));
    return rest;
  }
  if (equal(name, "include"))
    return do_include(name, line, rest, false, false);
  if (equal(name, "embed"))
    return do_embed(name, line, rest);
  if (equal(name, "include_next"))
    return do_include(name, line, rest, true, false);
  if (equal(name, "import"))
    return do_include(name, line, rest, false, true);
  if (equal(name, "line")) {
    do_line_directive(name, line);
    return rest;
  }
  if (equal(name, "error"))
    error_tok(name, "#error %s", spell_source(line) ? spell_source(line) : spell_list(line));
  if (equal(name, "warning")) {
    warn_tok(name, "#warning %s", spell_source(line) ? spell_source(line) : spell_list(line));
    return rest;
  }
  if (equal(name, "pragma")) {
    do_pragma(name, line, cur);
    return rest;
  }
  if (equal(name, "ident") || equal(name, "sccs"))
    return rest;
  error_tok(name, "invalid preprocessing directive #%.*s", name->len, name->loc);
}

// _Pragma ( "string" ): behaves like #pragma with the destringized text.
static Token *pragma_operator(Token *tok, Token **cur) {
  Token *after, *arg = skip(tok->next, "(");
  while (arg->kind == TK_IDENT && expand_macro(&arg, arg))
    ;
  char *text = string_literal(arg, &after);
  Token *line = scratch_tokens(tok, text);
  do_pragma(tok, line, cur);
  return after;
}

//
// The main loop
//

static void emit(Token **cur, Token *t) {
  (*cur)->next = t;
  *cur = t;
}

// Preprocesses a token list. With `directives`, lines starting with '#' are
// directives; otherwise (macro arguments, #if operands) they are plain tokens.
// Returns the output list, which ends with the TK_EOF of the input.
static Token *pp_run_mode(Token *tok, bool directives) {
  Token head = {0};
  Token *cur = &head;
  while (tok->kind != TK_EOF) {
    bake(tok);
    // A '#' produced by a macro expansion (it has a hideset) never starts a directive.
    if (directives && tok->at_bol && !tok->hideset && equal(tok, "#")) {
      tok = directive(tok, &cur);
      continue;
    }
    if (tok->kind == TK_IDENT) {
      if (hashmap_get2(&poisoned, tok->loc, tok->len))
        error_tok(tok, "attempt to use poisoned \"%.*s\"", tok->len, tok->loc);
      if (in_if_expr) {
        Token *next;
        Token *r = if_operator(tok, &next);
        if (r) {
          emit(&cur, r);
          tok = next;
          continue;
        }
      }
      if (!in_if_expr && equal(tok, "_Pragma")) {
        tok = pragma_operator(tok, &cur);
        continue;
      }
      if (expand_macro(&tok, tok))
        continue;
      if (!in_if_expr)
        use_table_function(tok);
    }
    emit(&cur, tok);
    tok = tok->next;
  }
  cur->next = tok;
  return head.next ? head.next : tok;
}

// Used for macro arguments (pp_run_mode without directives).
static Token *pp_run_for_arg(Token *tok) {
  return pp_run_mode(tok, false);
}

//
// Public interface
//

Token *preprocess(Token *tok) {
  Token *out = pp_run_mode(tok, true);
  if (cond_stack)
    error_tok(cond_stack->tok, "unterminated conditional directive");
  insert_table_functions();
  if (!opt_preprocess_only && !opt_pp_asm)
    convert_pp_tokens(out);
  return out;
}

// Windows targets. Native (LLP64): long and wchar_t are 4 and 2 bytes, long
// double is double. The -posix flavour keeps LP64 types, a 4-byte wchar_t and
// a double long double, and presents as a unix-like system on top of Windows.
// Called from init_macros, after the Linux-style defaults, so it overrides them.
static void define_windows_macros(void) {
  bool native = !target.posix;
  define_macro("__ANDOC_WINDOWS__", "1");
  if (native) {
    define_macro("_WIN32", "1");
    define_macro("_WIN64", "1");
    define_macro("__WIN32__", "1");
    define_macro("__WIN64__", "1");
    define_macro("WIN32", "1");
    define_macro("WIN64", "1");
    define_macro("__WINNT__", "1");
    define_macro("_X86_", "1");
    define_macro("_AMD64_", "1");
    define_macro("_M_X64", "100");
    define_macro("_M_AMD64", "100");
    define_macro("__STDC_NO_THREADS__", "1");
  } else {
    define_macro("__ANDOC_POSIX__", "1");
    define_macro("__unix", "1");
    define_macro("__unix__", "1");
  }

  // Microsoft keywords, as macros so that they work in every declarator
  // position. Calling conventions are meaningless on x64; __declspec(x)
  // becomes __attribute__((x)) (dllimport, dllexport, align(n), thread,
  // selectany and noreturn are acted on, the rest are ignored).
  define_text("__declspec(x) __attribute__((x))");
  define_macro("__cdecl", "");
  define_macro("__stdcall", "");
  define_macro("__fastcall", "");
  define_macro("__vectorcall", "");
  define_macro("__thiscall", "");
  define_macro("__clrcall", "");
  define_macro("__unaligned", "");
  define_macro("__ptr64", "");
  define_macro("__ptr32", "");
  define_macro("__w64", "");
  define_macro("__forceinline", "__inline__ __attribute__((__always_inline__))");
  define_macro("__int8", "char");
  define_macro("__int16", "short");
  define_macro("__int32", "int");
  define_macro("__int64", "long long");

  // Floating point: long double is a binary64.
  define_macro("__SIZEOF_LONG_DOUBLE__", "8");
  define_macro("__LDBL_MANT_DIG__", "53");
  define_macro("__LDBL_DIG__", "15");
  define_macro("__LDBL_DECIMAL_DIG__", "17");
  define_macro("__LDBL_EPSILON__", "2.2204460492503131e-16L");
  define_macro("__LDBL_MAX__", "1.7976931348623157e+308L");
  define_macro("__LDBL_MIN__", "2.2250738585072014e-308L");
  define_macro("__LDBL_DENORM_MIN__", "4.9406564584124654e-324L");
  define_macro("__LDBL_MAX_EXP__", "1024");
  define_macro("__LDBL_MIN_EXP__", "(-1021)");
  define_macro("__LDBL_MAX_10_EXP__", "308");
  define_macro("__LDBL_MIN_10_EXP__", "(-307)");
  define_macro("__DECIMAL_DIG__", "17");

  if (!native)
    return;     // LP64: the Linux integer-type macros already match

  // LLP64 integer types (as x86_64-w64-mingw32).
  define_macro("__SIZEOF_LONG__", "4");
  define_macro("__SIZEOF_WCHAR_T__", "2");
  define_macro("__SIZEOF_WINT_T__", "2");
  define_macro("__SIZE_TYPE__", "long long unsigned int");
  define_macro("__PTRDIFF_TYPE__", "long long int");
  define_macro("__INTPTR_TYPE__", "long long int");
  define_macro("__UINTPTR_TYPE__", "long long unsigned int");
  define_macro("__INTMAX_TYPE__", "long long int");
  define_macro("__UINTMAX_TYPE__", "long long unsigned int");
  define_macro("__WCHAR_TYPE__", "short unsigned int");
  define_macro("__WINT_TYPE__", "short unsigned int");
  define_macro("__WCHAR_MAX__", "65535");
  define_macro("__WCHAR_MIN__", "0");
  define_macro("__WCHAR_WIDTH__", "16");
  define_macro("__WINT_MAX__", "65535");
  define_macro("__WINT_MIN__", "0");
  define_macro("__WINT_WIDTH__", "16");
  define_macro("__INT64_TYPE__", "long long int");
  define_macro("__UINT64_TYPE__", "long long unsigned int");
  define_macro("__INT_LEAST64_TYPE__", "long long int");
  define_macro("__UINT_LEAST64_TYPE__", "long long unsigned int");
  define_macro("__INT_FAST8_TYPE__", "signed char");
  define_macro("__INT_FAST16_TYPE__", "short int");
  define_macro("__INT_FAST32_TYPE__", "int");
  define_macro("__INT_FAST64_TYPE__", "long long int");
  define_macro("__UINT_FAST8_TYPE__", "unsigned char");
  define_macro("__UINT_FAST16_TYPE__", "short unsigned int");
  define_macro("__UINT_FAST32_TYPE__", "unsigned int");
  define_macro("__UINT_FAST64_TYPE__", "long long unsigned int");
  define_macro("__CHAR16_TYPE__", "short unsigned int");
  define_macro("__LONG_MAX__", "2147483647L");
  define_macro("__LONG_WIDTH__", "32");
  define_macro("__SIZE_MAX__", "18446744073709551615ULL");
  define_macro("__PTRDIFF_MAX__", "9223372036854775807LL");
  define_macro("__INTMAX_MAX__", "9223372036854775807LL");
  define_macro("__UINTMAX_MAX__", "18446744073709551615ULL");
  define_macro("__INTPTR_MAX__", "9223372036854775807LL");
  define_macro("__UINTPTR_MAX__", "18446744073709551615ULL");
  define_macro("__INT64_MAX__", "9223372036854775807LL");
  define_macro("__UINT64_MAX__", "18446744073709551615ULL");
  define_macro("__INT_LEAST64_MAX__", "9223372036854775807LL");
  define_macro("__UINT_LEAST64_MAX__", "18446744073709551615ULL");
  define_macro("__INT_FAST16_MAX__", "32767");
  define_macro("__INT_FAST32_MAX__", "2147483647");
  define_macro("__INT_FAST64_MAX__", "9223372036854775807LL");
  define_macro("__UINT_FAST16_MAX__", "65535");
  define_macro("__UINT_FAST32_MAX__", "4294967295U");
  define_macro("__UINT_FAST64_MAX__", "18446744073709551615ULL");
  define_text("__INT64_C(c) c ## LL");
  define_text("__UINT64_C(c) c ## ULL");
  define_text("__INTMAX_C(c) c ## LL");
  define_text("__UINTMAX_C(c) c ## ULL");
}

void init_macros(void) {
  define_macro("__STDC__", "1");
  define_macro("__STDC_VERSION__", "201112L");
  define_macro("__STDC_HOSTED__", "1");
  define_macro("__STDC_UTF_16__", "1");
  define_macro("__STDC_UTF_32__", "1");
  define_macro("__STDC_EMBED_NOT_FOUND__", "0");
  define_macro("__STDC_EMBED_FOUND__", "1");
  define_macro("__STDC_EMBED_EMPTY__", "2");
  define_macro("__STDC_IEC_559__", "1");
  define_macro("__andoc__", "1");
  define_macro("__VERSION__", "\"AndoC " ANDOC_VERSION " (Clang-compatible)\"");
  define_macro("__GNUC__", "4");
  define_macro("__GNUC_MINOR__", "2");
  define_macro("__GNUC_PATCHLEVEL__", "1");
  define_macro("__GNUC_STDC_INLINE__", "1");
  define_macro("__NO_INLINE__", "1");
  if (target.os != OS_WINDOWS) {
    define_macro("__ELF__", "1");
    define_macro("__unix", "1");
    define_macro("__unix__", "1");
    define_macro("__linux", "1");
    define_macro("__linux__", "1");
  }
  if (target.long_size == 8) {
    define_macro("__LP64__", "1");
    define_macro("_LP64", "1");
  }
  define_macro("__CHAR_BIT__", "8");
  define_macro("__SIZEOF_SHORT__", "2");
  define_macro("__SIZEOF_INT__", "4");
  define_macro("__SIZEOF_LONG__", "8");
  define_macro("__SIZEOF_LONG_LONG__", "8");
  define_macro("__SIZEOF_POINTER__", "8");
  define_macro("__SIZEOF_FLOAT__", "4");
  define_macro("__SIZEOF_DOUBLE__", "8");
  define_macro("__SIZEOF_LONG_DOUBLE__", "16");
  define_macro("__SIZEOF_INT128__", "16");
  define_macro("__BITINT_MAXWIDTH__", "65535");
  define_macro("__SIZEOF_SIZE_T__", "8");
  define_macro("__SIZEOF_PTRDIFF_T__", "8");
  define_macro("__SIZEOF_WCHAR_T__", "4");
  define_macro("__SIZEOF_WINT_T__", "4");
  define_macro("__BYTE_ORDER__", "__ORDER_LITTLE_ENDIAN__");
  define_macro("__ORDER_LITTLE_ENDIAN__", "1234");
  define_macro("__ORDER_BIG_ENDIAN__", "4321");
  define_macro("__ORDER_PDP_ENDIAN__", "3412");
  define_macro("__LITTLE_ENDIAN__", "1");
  define_macro("__SIZE_TYPE__", "unsigned long");
  define_macro("__PTRDIFF_TYPE__", "long");
  define_macro("__INTPTR_TYPE__", "long");
  define_macro("__UINTPTR_TYPE__", "unsigned long");
  define_macro("__INTMAX_TYPE__", "long");
  define_macro("__UINTMAX_TYPE__", "unsigned long");
  define_macro("__WCHAR_TYPE__", target.arch == ARCH_ARM64 ? "unsigned int" : "int");
  define_macro("__WINT_TYPE__", target.os == OS_ANDROID ? "int" : "unsigned int");
  define_macro("__WCHAR_MAX__", target.arch == ARCH_ARM64 ? "4294967295U" : "2147483647");
  define_macro("__WCHAR_MIN__", target.arch == ARCH_ARM64 ? "0U" : "(-2147483647-1)");
  define_macro("__WCHAR_WIDTH__", "32");
  define_macro("__WINT_MAX__", target.os == OS_ANDROID ? "2147483647" : "4294967295U");
  define_macro("__WINT_MIN__", target.os == OS_ANDROID ? "(-2147483647-1)" : "0U");
  define_macro("__WINT_WIDTH__", "32");
  define_macro("__CHAR16_TYPE__", "unsigned short");
  define_macro("__CHAR32_TYPE__", "unsigned int");
  define_macro("__INT8_TYPE__", "signed char");
  define_macro("__INT16_TYPE__", "short");
  define_macro("__INT32_TYPE__", "int");
  define_macro("__INT64_TYPE__", "long");
  define_macro("__UINT8_TYPE__", "unsigned char");
  define_macro("__UINT16_TYPE__", "unsigned short");
  define_macro("__UINT32_TYPE__", "unsigned int");
  define_macro("__UINT64_TYPE__", "unsigned long");
  define_macro("__INT_LEAST8_TYPE__", "signed char");
  define_macro("__INT_LEAST16_TYPE__", "short");
  define_macro("__INT_LEAST32_TYPE__", "int");
  define_macro("__INT_LEAST64_TYPE__", "long");
  define_macro("__UINT_LEAST8_TYPE__", "unsigned char");
  define_macro("__UINT_LEAST16_TYPE__", "unsigned short");
  define_macro("__UINT_LEAST32_TYPE__", "unsigned int");
  define_macro("__UINT_LEAST64_TYPE__", "unsigned long");
  define_macro("__INT_FAST8_TYPE__", "signed char");
  define_macro("__INT_FAST16_TYPE__", "long");
  define_macro("__INT_FAST32_TYPE__", "long");
  define_macro("__INT_FAST64_TYPE__", "long");
  define_macro("__UINT_FAST8_TYPE__", "unsigned char");
  define_macro("__UINT_FAST16_TYPE__", "unsigned long");
  define_macro("__UINT_FAST32_TYPE__", "unsigned long");
  define_macro("__UINT_FAST64_TYPE__", "unsigned long");
  define_macro("__SCHAR_MAX__", "127");
  define_macro("__SHRT_MAX__", "32767");
  define_macro("__INT_MAX__", "2147483647");
  define_macro("__LONG_MAX__", "9223372036854775807L");
  define_macro("__LONG_LONG_MAX__", "9223372036854775807LL");
  define_macro("__SIZE_MAX__", "18446744073709551615UL");
  define_macro("__PTRDIFF_MAX__", "9223372036854775807L");
  define_macro("__INTMAX_MAX__", "9223372036854775807L");
  define_macro("__UINTMAX_MAX__", "18446744073709551615UL");
  define_macro("__INTPTR_MAX__", "9223372036854775807L");
  define_macro("__UINTPTR_MAX__", "18446744073709551615UL");
  define_macro("__INT8_MAX__", "127");
  define_macro("__INT16_MAX__", "32767");
  define_macro("__INT32_MAX__", "2147483647");
  define_macro("__INT64_MAX__", "9223372036854775807L");
  define_macro("__UINT8_MAX__", "255");
  define_macro("__UINT16_MAX__", "65535");
  define_macro("__UINT32_MAX__", "4294967295U");
  define_macro("__UINT64_MAX__", "18446744073709551615UL");
  define_macro("__INT_LEAST8_MAX__", "127");
  define_macro("__INT_LEAST16_MAX__", "32767");
  define_macro("__INT_LEAST32_MAX__", "2147483647");
  define_macro("__INT_LEAST64_MAX__", "9223372036854775807L");
  define_macro("__UINT_LEAST8_MAX__", "255");
  define_macro("__UINT_LEAST16_MAX__", "65535");
  define_macro("__UINT_LEAST32_MAX__", "4294967295U");
  define_macro("__UINT_LEAST64_MAX__", "18446744073709551615UL");
  define_macro("__INT_FAST8_MAX__", "127");
  define_macro("__INT_FAST16_MAX__", "9223372036854775807L");
  define_macro("__INT_FAST32_MAX__", "9223372036854775807L");
  define_macro("__INT_FAST64_MAX__", "9223372036854775807L");
  define_macro("__UINT_FAST8_MAX__", "255");
  define_macro("__UINT_FAST16_MAX__", "18446744073709551615UL");
  define_macro("__UINT_FAST32_MAX__", "18446744073709551615UL");
  define_macro("__UINT_FAST64_MAX__", "18446744073709551615UL");
  define_macro("__SCHAR_WIDTH__", "8");
  define_macro("__SHRT_WIDTH__", "16");
  define_macro("__INT_WIDTH__", "32");
  define_macro("__LONG_WIDTH__", "64");
  define_macro("__LLONG_WIDTH__", "64");
  define_macro("__PTRDIFF_WIDTH__", "64");
  define_macro("__SIZE_WIDTH__", "64");
  define_macro("__INTPTR_WIDTH__", "64");
  define_macro("__INTMAX_WIDTH__", "64");
  define_text("__INT8_C(c) c");
  define_text("__INT16_C(c) c");
  define_text("__INT32_C(c) c");
  define_text("__INT64_C(c) c ## L");
  define_text("__UINT8_C(c) c");
  define_text("__UINT16_C(c) c");
  define_text("__UINT32_C(c) c ## U");
  define_text("__UINT64_C(c) c ## UL");
  define_text("__INTMAX_C(c) c ## L");
  define_text("__UINTMAX_C(c) c ## UL");

  // Floating-point characteristics.
  define_macro("__FLT_RADIX__", "2");
  define_macro("__FLT_EVAL_METHOD__", "0");
  define_macro("__FLT_MANT_DIG__", "24");
  define_macro("__FLT_DIG__", "6");
  define_macro("__FLT_DECIMAL_DIG__", "9");
  define_macro("__FLT_EPSILON__", "1.19209289550781250000000000000000000e-7F");
  define_macro("__FLT_MAX__", "3.40282346638528859811704183484516925e+38F");
  define_macro("__FLT_MIN__", "1.17549435082228750796873653722224568e-38F");
  define_macro("__FLT_DENORM_MIN__", "1.40129846432481707092372958328991613e-45F");
  define_macro("__FLT_MAX_EXP__", "128");
  define_macro("__FLT_MIN_EXP__", "(-125)");
  define_macro("__FLT_MAX_10_EXP__", "38");
  define_macro("__FLT_MIN_10_EXP__", "(-37)");
  define_macro("__FLT_HAS_INFINITY__", "1");
  define_macro("__FLT_HAS_QUIET_NAN__", "1");
  define_macro("__FLT_HAS_DENORM__", "1");
  define_macro("__FLT16_MANT_DIG__", "11");
  define_macro("__FLT16_DIG__", "3");
  define_macro("__FLT16_DECIMAL_DIG__", "5");
  define_macro("__FLT16_EPSILON__", "9.76562500000000000000000000000000000e-4F16");
  define_macro("__FLT16_MAX__", "6.55040000000000000000000000000000000e+4F16");
  define_macro("__FLT16_NORM_MAX__", "6.55040000000000000000000000000000000e+4F16");
  define_macro("__FLT16_MIN__", "6.10351562500000000000000000000000000e-5F16");
  define_macro("__FLT16_DENORM_MIN__", "5.96046447753906250000000000000000000e-8F16");
  define_macro("__FLT16_MAX_EXP__", "16");
  define_macro("__FLT16_MIN_EXP__", "(-13)");
  define_macro("__FLT16_MAX_10_EXP__", "4");
  define_macro("__FLT16_MIN_10_EXP__", "(-4)");
  define_macro("__FLT16_HAS_INFINITY__", "1");
  define_macro("__FLT16_HAS_QUIET_NAN__", "1");
  define_macro("__FLT16_HAS_DENORM__", "1");
  define_macro("__DBL_MANT_DIG__", "53");
  define_macro("__DBL_DIG__", "15");
  define_macro("__DBL_DECIMAL_DIG__", "17");
  define_macro("__DBL_EPSILON__", "2.2204460492503131e-16");
  define_macro("__DBL_MAX__", "1.7976931348623157e+308");
  define_macro("__DBL_MIN__", "2.2250738585072014e-308");
  define_macro("__DBL_DENORM_MIN__", "4.9406564584124654e-324");
  define_macro("__DBL_MAX_EXP__", "1024");
  define_macro("__DBL_MIN_EXP__", "(-1021)");
  define_macro("__DBL_MAX_10_EXP__", "308");
  define_macro("__DBL_MIN_10_EXP__", "(-307)");
  define_macro("__DBL_HAS_INFINITY__", "1");
  define_macro("__DBL_HAS_QUIET_NAN__", "1");
  define_macro("__DBL_HAS_DENORM__", "1");
  if (target.long_double_is_quad) {
    define_macro("__LDBL_MANT_DIG__", "113");
    define_macro("__LDBL_DIG__", "33");
    define_macro("__LDBL_DECIMAL_DIG__", "36");
    define_macro("__LDBL_EPSILON__", "1.92592994438723585305597794258492732e-34L");
    define_macro("__LDBL_MAX__", "1.18973149535723176508575932662800702e+4932L");
    define_macro("__LDBL_MIN__", "3.36210314311209350626267781732175260e-4932L");
    define_macro("__LDBL_DENORM_MIN__", "6.47517511943802511092443895822764655e-4966L");
    define_macro("__LDBL_MAX_EXP__", "16384");
    define_macro("__LDBL_MIN_EXP__", "(-16381)");
    define_macro("__LDBL_MAX_10_EXP__", "4932");
    define_macro("__LDBL_MIN_10_EXP__", "(-4931)");
  } else {
    define_macro("__LDBL_MANT_DIG__", "64");
    define_macro("__LDBL_DIG__", "18");
    define_macro("__LDBL_DECIMAL_DIG__", "21");
    define_macro("__LDBL_EPSILON__", "1.08420217248550443400745280086994171e-19L");
    define_macro("__LDBL_MAX__", "1.18973149535723176502126385303097021e+4932L");
    define_macro("__LDBL_MIN__", "3.36210314311209350626267781732175260e-4932L");
    define_macro("__LDBL_DENORM_MIN__", "3.64519953188247460252840593361941982e-4951L");
    define_macro("__LDBL_MAX_EXP__", "16384");
    define_macro("__LDBL_MIN_EXP__", "(-16381)");
    define_macro("__LDBL_MAX_10_EXP__", "4932");
    define_macro("__LDBL_MIN_10_EXP__", "(-4931)");
  }
  define_macro("__LDBL_HAS_INFINITY__", "1");
  define_macro("__LDBL_HAS_QUIET_NAN__", "1");
  define_macro("__LDBL_HAS_DENORM__", "1");
  define_macro("__DECIMAL_DIG__", target.long_double_is_quad ? "36" : "21");
  define_macro("__BIGGEST_ALIGNMENT__", target.arch == ARCH_X86_64 && (opt_isa & ISA_AVX) ? "32" : "16");
  define_macro("__USER_LABEL_PREFIX__", "");
  define_macro("__REGISTER_PREFIX__", "");
  if (target.pic) {
    define_macro("__PIC__", "2");
    define_macro("__pic__", "2");
  }
  define_macro("__FINITE_MATH_ONLY__", "0");
  define_macro("__ATOMIC_RELAXED", "0");
  define_macro("__ATOMIC_CONSUME", "1");
  define_macro("__ATOMIC_ACQUIRE", "2");
  define_macro("__ATOMIC_RELEASE", "3");
  define_macro("__ATOMIC_ACQ_REL", "4");
  define_macro("__ATOMIC_SEQ_CST", "5");
  define_macro("__GCC_ATOMIC_BOOL_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_CHAR_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_CHAR16_T_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_CHAR32_T_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_WCHAR_T_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_SHORT_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_INT_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_LONG_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_LLONG_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_POINTER_LOCK_FREE", "2");
  define_macro("__GCC_ATOMIC_TEST_AND_SET_TRUEVAL", "1");
  define_macro("__GCC_HAVE_SYNC_COMPARE_AND_SWAP_1", "1");
  define_macro("__GCC_HAVE_SYNC_COMPARE_AND_SWAP_2", "1");
  define_macro("__GCC_HAVE_SYNC_COMPARE_AND_SWAP_4", "1");
  define_macro("__GCC_HAVE_SYNC_COMPARE_AND_SWAP_8", "1");
  define_macro("__GCC_IEC_559", "2");

  if (target.os == OS_ANDROID) {
    define_macro("__ANDROID__", "1");
    define_macro("__ANDROID_API__", format("%d", target.api_level));
    define_macro("__ANDROID_MIN_SDK_VERSION__", format("%d", target.api_level));
    // Bionic's headers test for Clang, so Android targets present as Clang.
    define_macro("__clang__", "1");
    define_macro("__clang_major__", "17");
    define_macro("__clang_minor__", "0");
    define_macro("__clang_patchlevel__", "0");
    define_macro("__clang_version__", "\"17.0.0 (AndoC)\"");
  } else if (target.os == OS_WINDOWS) {
    define_windows_macros();
  } else {
    define_macro("__gnu_linux__", "1");
  }

  if (target.arch == ARCH_X86_64) {
    define_macro("__x86_64", "1");
    define_macro("__x86_64__", "1");
    define_macro("__amd64", "1");
    define_macro("__amd64__", "1");
  } else {
    define_macro("__aarch64__", "1");
    define_macro("__AARCH64EL__", "1");
    define_macro("__ARM_64BIT_STATE", "1");
    define_macro("__ARM_ARCH", "8");
    define_macro("__ARM_ARCH_8A", "1");
    define_macro("__ARM_ARCH_PROFILE", "65");
    define_macro("__ARM_PCS_AAPCS64", "1");
    define_macro("__ARM_FP", "14");
    define_macro("__ARM_FP16_FORMAT_IEEE", "1");
    define_macro("__ARM_FP16_ARGS", "1");
    define_macro("__CHAR_UNSIGNED__", "1");
    define_macro("__WCHAR_UNSIGNED__", "1");
  }

  isa_macros(define_macro);

  // Dynamic macros (expanded on use).
  static char *dyn_names[] = {"__FILE__", "__FILE_NAME__", "__BASE_FILE__", "__LINE__",
                              "__COUNTER__", "__INCLUDE_LEVEL__", "__DATE__", "__TIME__",
                              "__TIMESTAMP__", NULL};
  static DynKind dyn_kinds[] = {DYN_FILE, DYN_FILE_NAME, DYN_BASE_FILE, DYN_LINE,
                                DYN_COUNTER, DYN_INCLUDE_LEVEL, DYN_DATE, DYN_TIME,
                                DYN_TIMESTAMP};
  for (int i = 0; dyn_names[i]; i++) {
    Macro *m = xcalloc(1, sizeof(Macro));
    m->name = intern(dyn_names[i], strlen(dyn_names[i]));
    m->dyn = dyn_kinds[i];
    hashmap_put(&macros, m->name, m);
  }
}

static void buf_str(ByteBuf *b, char *s) {
  buf_write(b, s, strlen(s));
}

void print_tokens(FILE *out, Token *tok) {
  print_tokens_ex(out, tok, true);
}

// linemarkers = false is -E -P: the "# N \"file\"" lines are left out.
void print_tokens_ex(FILE *out, Token *tok, bool linemarkers) {
  ByteBuf b = {0};
  tokens_text(&b, tok, linemarkers);
  fwrite(b.data, 1, b.len, out);
  free(b.data);
}

void tokens_text(ByteBuf *out, Token *tok, bool linemarkers) {
  char *last_file = NULL;
  int last_line = 0;
  bool printed = false;
  for (; tok->kind != TK_EOF; tok = tok->next) {
    if (tok->at_bol) {
      if (printed)
        buf_u8(out, '\n');
      bool marker = !last_file || strcmp(last_file, tok->filename) != 0 ||
                    tok->line_no < last_line || tok->line_no - last_line > 8;
      if (marker) {
        if (linemarkers) {
          buf_str(out, format("# %d \"", tok->line_no));
          for (char *p = tok->filename; *p; p++) {
            if (*p == '"' || *p == '\\')
              buf_u8(out, '\\');
            buf_u8(out, *p);
          }
          buf_str(out, "\"\n");
        }
        last_file = tok->filename;
      } else if (linemarkers) {
        for (int d = last_line + 1; d < tok->line_no; d++)
          buf_u8(out, '\n');
      }
      last_line = tok->line_no;
      printed = true;
    } else if (tok->has_space) {
      buf_u8(out, ' ');
    }
    if (tok->kind == TK_EMBED) {
      for (int64_t i = 0; i < tok->val; i++)
        buf_str(out, format("%s%d", i ? "," : "", (uint8_t)tok->str[i]));
      continue;
    }
    buf_write(out, tok->loc, tok->len);
  }
  if (printed)
    buf_u8(out, '\n');
}

static int cmp_macro_names(const void *a, const void *b) {
  return strcmp((*(Macro *const *)a)->name, (*(Macro *const *)b)->name);
}

// -dM: one "#define" line per macro in effect, sorted by name. Predefined and
// -D macros are included; the dynamic ones (__FILE__, __LINE__, ...) are not.
void dump_macros(FILE *out) {
  Macro **list = NULL;
  int n = 0, cap = 0;
  for (int i = 0; i < macros.capacity; i++) {
    if (!hashmap_slot_used(&macros, i))
      continue;
    Macro *m = macros.buckets[i].val;
    if (m->dyn != DYN_NONE)
      continue;
    if (n == cap) {
      cap = cap ? cap * 2 : 256;
      list = realloc(list, sizeof(Macro *) * cap);
    }
    list[n++] = m;
  }
  qsort(list, n, sizeof(Macro *), cmp_macro_names);

  for (int i = 0; i < n; i++) {
    Macro *m = list[i];
    fprintf(out, "#define %s", m->name);
    if (m->is_func) {
      fputc('(', out);
      for (int j = 0; j < m->nparams; j++) {
        if (j)
          fputc(',', out);  // gcc spells the list as "F(a,...)"
        if (m->is_variadic && j == m->nparams - 1) {
          // __VA_ARGS__ is the plain "...": a named GNU variadic keeps its name.
          fprintf(out, "%s...", strcmp(m->params[j], "__VA_ARGS__") ? m->params[j] : "");
        } else {
          fputs(m->params[j], out);
        }
      }
      fputc(')', out);
    }
    fputc(' ', out);
    for (int j = 0; j < m->nbody; j++) {
      Token *t = m->body[j];
      if (j && t->has_space)
        fputc(' ', out);
      fwrite(t->loc, 1, t->len, out);
    }
    fputc('\n', out);
  }
  free(list);
}
