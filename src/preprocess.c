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
static void define_from_tokens(Token *t);
static Token *pp_run_mode(Token *tok, bool directives);
static Token *pp_run_for_arg(Token *tok);
static void emit(Token **cur, Token *t);

// Defined in tokenize.c (not part of andoc.h): tokenizes text that is not an
// input file, e.g. pasted or stringized text.

StringArray include_paths;
StringArray quote_include_paths;
StringArray system_include_paths;
StringArray included_files;

// Builtin function names for __has_builtin (the parser implements them).
const char *andoc_builtin_names[] = {
  "__builtin_expect", "__builtin_expect_with_probability", "__builtin_unreachable",
  "__builtin_trap", "__builtin_constant_p", "__builtin_offsetof",
  "__builtin_types_compatible_p", "__builtin_choose_expr", "__builtin_va_start",
  "__builtin_va_end", "__builtin_va_arg", "__builtin_va_copy", "__builtin_va_list",
  "__builtin_alloca", "__builtin_assume_aligned", "__builtin_clz", "__builtin_clzl",
  "__builtin_clzll", "__builtin_ctz", "__builtin_ctzl", "__builtin_ctzll",
  "__builtin_popcount", "__builtin_popcountl", "__builtin_popcountll", "__builtin_ffs",
  "__builtin_ffsl", "__builtin_ffsll", "__builtin_parity", "__builtin_parityl",
  "__builtin_parityll", "__builtin_clrsb", "__builtin_clrsbl", "__builtin_clrsbll",
  "__builtin_bswap16", "__builtin_bswap32", "__builtin_bswap64",
  "__builtin_add_overflow", "__builtin_sub_overflow", "__builtin_mul_overflow",
  "__builtin_sadd_overflow", "__builtin_saddl_overflow", "__builtin_saddll_overflow",
  "__builtin_uadd_overflow", "__builtin_uaddl_overflow", "__builtin_uaddll_overflow",
  "__builtin_ssub_overflow", "__builtin_ssubl_overflow", "__builtin_ssubll_overflow",
  "__builtin_usub_overflow", "__builtin_usubl_overflow", "__builtin_usubll_overflow",
  "__builtin_smul_overflow", "__builtin_smull_overflow", "__builtin_smulll_overflow",
  "__builtin_umul_overflow", "__builtin_umull_overflow", "__builtin_umulll_overflow",
  "__builtin_huge_val", "__builtin_huge_valf", "__builtin_huge_vall", "__builtin_inf",
  "__builtin_inff", "__builtin_infl", "__builtin_nan", "__builtin_nanf", "__builtin_nanl",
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
  "__builtin_return_address", "__builtin_prefetch", "__builtin_classify_type",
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

// Attributes reported by __has_attribute.
static char *known_attributes[] = {
  "aligned", "packed", "unused", "used", "weak", "alias", "visibility", "section",
  "constructor", "destructor", "noreturn", "always_inline", "noinline", "cold", "hot",
  "format", "format_arg", "nonnull", "pure", "const", "malloc", "warn_unused_result",
  "deprecated", "unavailable", "availability", "diagnose_if", "nothrow", "returns_twice",
  "sentinel", "may_alias", "mode", "cleanup", "transparent_union", "fallthrough",
  "no_sanitize", "no_sanitize_address", "no_stack_protector", "noclone", "weakref",
  "externally_visible", "gnu_inline", "artificial", "alloc_size", "alloc_align",
  "assume_aligned", "error", "warning", "leaf", "noipa", "optimize", "target", NULL,
};

// Features reported by __has_feature / __has_extension.
static char *known_features[] = {
  "c_alignas", "c_alignof", "c_atomic", "c_generic_selections", "c_static_assert",
  "c_thread_local", "nullability", NULL,
};

// Names that behave as defined macros (they are operators inside #if).
static char *special_names[] = {
  "__has_include", "__has_include_next", "__has_builtin", "__has_attribute",
  "__has_c_attribute", "__has_cpp_attribute", "__has_declspec_attribute",
  "__has_feature", "__has_extension", "__has_warning", "__is_identifier",
  "__building_module", NULL,
};

//
// Hidesets: sets of macro names that must not be expanded again.
//

struct Hideset {
  Hideset *next;
  char *name;
  int len;
};

static bool hs_contains(Hideset *hs, char *name, int len) {
  for (; hs; hs = hs->next)
    if (hs->len == len && !memcmp(hs->name, name, len))
      return true;
  return false;
}

static Hideset *hs_new(char *name, int len, Hideset *next) {
  Hideset *h = xcalloc(1, sizeof(Hideset));
  h->name = name;
  h->len = len;
  h->next = next;
  return h;
}

static Hideset *hs_union(Hideset *a, Hideset *b) {
  Hideset *r = NULL;
  for (Hideset *h = a; h; h = h->next)
    if (!hs_contains(r, h->name, h->len))
      r = hs_new(h->name, h->len, r);
  for (Hideset *h = b; h; h = h->next)
    if (!hs_contains(r, h->name, h->len))
      r = hs_new(h->name, h->len, r);
  return r;
}

static Hideset *hs_intersection(Hideset *a, Hideset *b) {
  Hideset *r = NULL;
  for (Hideset *h = a; h; h = h->next)
    if (hs_contains(b, h->name, h->len))
      r = hs_new(h->name, h->len, r);
  return r;
}

//
// Token helpers
//

// Positions a token: tokens from input files carry their own line and name
// (raw line number + the file's #line delta); this makes that explicit so that
// #line changes apply to tokens read after the directive.
static void bake(Token *tok) {
  File *f = tok->file;
  if (!f)
    return;
  tok->line_no = tok->line_no - tok->line_delta + f->line_delta;
  tok->line_delta = f->line_delta;
  tok->filename = f->display_name;
}

static Token *copy_token(Token *tok) {
  Token *t = xcalloc(1, sizeof(Token));
  *t = *tok;
  t->next = NULL;
  return t;
}

static Token *make_eof(Token *like) {
  Token *t = xcalloc(1, sizeof(Token));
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

typedef struct {
  char *name;
  bool is_func;
  bool is_variadic;   // last parameter is __VA_ARGS__ (or a GNU named `args...`)
  char **params;
  int nparams;
  Token **body;
  int nbody;
  DynKind dyn;        // not DYN_NONE for __FILE__, __LINE__, ...
} Macro;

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

static Macro *find_macro(Token *tok) {
  return hashmap_get2(&macros, tok->loc, tok->len);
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
  if (name[0] == '/')
    return file_exists(name) ? name : NULL;

  int nq = quote_include_paths.len;
  int ni = include_paths.len;
  int ns = system_include_paths.len;
  int total = nq + ni + ns;

  if (quote && !next) {
    // The directory of the including file.
    char *inc = tok->file->name;
    char *slash = strrchr(inc, '/');
    char *cand = slash ? format("%.*s/%s", (int)(slash - inc), inc, name) : name;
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

static char *detect_include_guard(Token *tok) {
  if (!tok->at_bol || !equal(tok, "#") || tok->next->kind == TK_EOF)
    return NULL;
  Token *name = tok->next;
  if (!equal(name, "ifndef") || name->next->kind != TK_IDENT)
    return NULL;
  char *guard = xstrndup(name->next->loc, name->next->len);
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
static Token *stringize(Token *origin, Vec *toks) {
  ByteBuf b = {0};
  buf_u8(&b, '"');
  for (int i = 0; i < toks->n; i++) {
    Token *t = toks->v[i];
    if (i > 0 && (t->has_space || t->at_bol))
      buf_u8(&b, ' ');
    bool quoted = is_quoted(t);
    for (int k = 0; k < t->len; k++) {
      char c = t->loc[k];
      if (quoted && (c == '"' || c == '\\'))
        buf_u8(&b, '\\');
      buf_u8(&b, c);
    }
  }
  buf_u8(&b, '"');
  buf_u8(&b, 0);
  Token *t = scratch_tokens(origin, (char *)b.data);
  if (t->kind != TK_STR)
    error_tok(origin, "internal error: stringize produced a non-string");
  t->next = NULL;
  return t;
}

// The ## operator: pastes the last token of `out` with the first of `rhs`
// and appends the rest of `rhs`. NULL entries are placemarkers.
static Token *paste(Token *lhs, Token *rhs) {
  char *text = format("%.*s%.*s", lhs->len, lhs->loc, rhs->len, rhs->loc);
  Token *t = scratch_tokens(lhs, text);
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
  for (Token *t = res; t->kind != TK_EOF; t = t->next)
    vec_push(&a->exp, t);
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

static void subst_range(Macro *m, Token **body, int n, Arg *args, Vec *out);

// Builds the replacement list of macro m for the invocation with arguments
// `args` (NULL for an object-like macro). The result is in `out`.
static void subst_range(Macro *m, Token **body, int n, Arg *args, Vec *out) {
  for (int i = 0; i < n; i++) {
    Token *t = body[i];

    // __VA_OPT__(...): kept only when the variadic argument has tokens.
    if (m->is_variadic && equal(t, "__VA_OPT__") && i + 1 < n && equal(body[i + 1], "(")) {
      int depth = 0, j = i + 1;
      for (; j < n; j++) {
        if (equal(body[j], "("))
          depth++;
        else if (equal(body[j], ")") && --depth == 0)
          break;
      }
      if (j >= n)
        error_tok(t, "unterminated __VA_OPT__");
      if (args && args[m->nparams - 1].raw.n > 0)
        subst_range(m, body + i + 2, j - i - 2, args, out);
      i = j;
      continue;
    }

    // # parameter: stringize the raw argument.
    if (m->is_func && equal(t, "#")) {
      int pi = i + 1 < n ? param_index(m, body[i + 1]) : -1;
      if (pi < 0)
        error_tok(t, "'#' is not followed by a macro parameter");
      vec_push(out, stringize(t, &args[pi].raw));
      i++;
      continue;
    }

    // ## : paste the previous output token with the next operand.
    if (equal(t, "##")) {
      if (out->n == 0 || i + 1 >= n)
        error_tok(t, "'##' cannot appear at either end of a macro expansion");
      Token *rt = body[i + 1];
      int pi = param_index(m, rt);
      i++;

      // GNU ", ## __VA_ARGS__": drop the comma when the variadic argument is
      // empty; otherwise insert the arguments without pasting.
      if (pi >= 0 && m->is_variadic && pi == m->nparams - 1 && out->v[out->n - 1] &&
          equal(out->v[out->n - 1], ",")) {
        if (args[pi].raw.n == 0) {
          out->n--;
        } else {
          for (int k = 0; k < args[pi].raw.n; k++)
            vec_push(out, copy_token(args[pi].raw.v[k]));
        }
        continue;
      }

      Vec rhs = {0};
      if (pi >= 0)
        push_arg(&rhs, &args[pi], true);
      else
        vec_push(&rhs, copy_token(rt));

      Token *lhs = out->v[out->n - 1];
      Token *first = rhs.v[0];
      if (!lhs)
        out->v[out->n - 1] = first;
      else if (first)
        out->v[out->n - 1] = paste(lhs, first);
      for (int k = 1; k < rhs.n; k++)
        vec_push(out, rhs.v[k]);
      continue;
    }

    // Parameter: raw when next to ##, otherwise fully expanded.
    int pi = param_index(m, t);
    if (pi >= 0) {
      bool raw = (i > 0 && equal(body[i - 1], "##")) || (i + 1 < n && equal(body[i + 1], "##"));
      push_arg(out, &args[pi], raw);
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
    if (t->kind == TK_EOF)
      error_tok(name, "unterminated argument list invoking macro \"%.*s\"", name->len, name->loc);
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
      char *slash = strrchr(name, '/');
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
    text = format("%d", file_depth(tok->file));
    break;
  case DYN_DATE:
  case DYN_TIME:
  case DYN_TIMESTAMP: {
    time_t now;
    struct tm *tm;
    char buf[64];
    if (m->dyn == DYN_TIMESTAMP) {
      struct stat st;
      now = stat(tok->file->name, &st) == 0 ? st.st_mtime : 0;
    } else {
      char *epoch = getenv("SOURCE_DATE_EPOCH");
      now = epoch ? (time_t)strtoll(epoch, NULL, 10) : time(NULL);
    }
    tm = gmtime(&now);
    if (m->dyn == DYN_DATE)
      strftime(buf, sizeof(buf), "\"%b %e %Y\"", tm);
    else if (m->dyn == DYN_TIME)
      strftime(buf, sizeof(buf), "\"%H:%M:%S\"", tm);
    else
      strftime(buf, sizeof(buf), "\"%a %b %e %H:%M:%S %Y\"", tm);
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
  if (hs_contains(tok->hideset, tok->loc, tok->len))
    return false;
  Macro *m = find_macro(tok);
  if (!m)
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
    hs = hs_union(hs_intersection(tok->hideset, rp->hideset), hs_new(tok->loc, tok->len, NULL));
  } else {
    after = tok->next;
    hs = hs_union(tok->hideset, hs_new(tok->loc, tok->len, NULL));
  }

  Vec out = {0};
  subst_range(m, m->body, m->nbody, args, &out);

  Token head = {0};
  Token *cur = &head;
  for (int i = 0; i < out.n; i++) {
    Token *t = out.v[i];
    if (!t)
      continue;
    t->hideset = hs_union(t->hideset, hs);
    t->at_bol = false;
    // Replacement tokens report the position of the invocation (so that
    // __LINE__ inside a macro body gives the line where the macro is used).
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
    r.v = t->val;
    r.uns = t->ty->is_unsigned;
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
  } else if (equal(op, "<<")) {
    r.uns = a.uns;
    r.v = y >= 64 ? 0 : (int64_t)(x << y);
  } else if (equal(op, ">>")) {
    r.uns = a.uns;
    if (a.uns)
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
static Token *num_token(Token *like, bool v) {
  Token *t = scratch_tokens(like, v ? "1" : "0");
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

static bool name_is_builtin(char *name) {
  for (int i = 0; andoc_builtin_names[i]; i++)
    if (!strcmp(andoc_builtin_names[i], name))
      return true;
  return false;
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

  if (equal(tok, "__has_include") || equal(tok, "__has_include_next")) {
    if (!equal(tok->next, "("))
      error_tok(tok->next, "expected '(' after __has_include");
    // The operand may come from a macro: copy the tokens up to the ')' and
    // expand them, then read the header name.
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
      error_tok(tok, "missing ')' after __has_include");
    cur->next = make_eof(t);
    Token *operand = pp_run_mode(head.next, false);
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
    bool v = false;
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
    else if (equal(tok, "__is_identifier"))
      v = !name_is_keyword(name);
    *next = after;
    return num_token(tok, v);
  }
  return NULL;
}

// #if / #elif controlling expression: `line` is the rest of the directive
// line (EOF-terminated). Expands it, then evaluates it.
static bool eval_if_line(Token *line, Token *hash) {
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
    error_tok(hash, "#if with no expression");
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
  return v.v != 0;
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

// Defines a macro from a token list that starts with the macro name and ends
// with TK_EOF (the part of a #define line after "define").
static void define_from_tokens(Token *t) {
  if (t->kind != TK_IDENT && t->kind != TK_KEYWORD)
    error_tok(t, "macro names must be identifiers");
  if (equal(t, "defined"))
    error_tok(t, "\"defined\" cannot be used as a macro name");

  Macro *m = xcalloc(1, sizeof(Macro));
  m->name = xstrndup(t->loc, t->len);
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
  hashmap_put2(&macros, m->name, nlen, m);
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

// Reads ( "string" ) and returns the unescaped string.
static char *string_arg(Token *open, Token **after) {
  Token *t = skip(open, "(");
  if (t->kind != TK_STR)
    error_tok(t, "expected a string literal");
  char *s = destringize(t);
  *after = skip(t->next, ")");
  return s;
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
  if (equal(t, "message")) {
    Token *after;
    char *msg = string_arg(t->next, &after);
    fprintf(stderr, "note: #pragma message: %s\n", msg);
    return;
  }
  if (equal(t, "GCC") || equal(t, "clang")) {
    bool gcc = equal(t, "GCC");
    t = t->next;
    if (!gcc)
      return;
    if (equal(t, "poison")) {
      for (t = t->next; t->kind != TK_EOF; t = t->next)
        hashmap_put2(&poisoned, t->loc, t->len, (void *)1);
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
  // system_header, dependency, STDC, ... : nothing to do.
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

// Processes a directive whose '#' is `hash`. Output tokens (from #pragma) are
// appended through *cur. Returns the token that continues the stream.
static Token *directive(Token *hash, Token **cur) {
  Token *name = hash->next;
  if (name->kind == TK_EOF || name->at_bol)
    return name;   // the null directive
  bake(name);
  Token *rest;
  Token *line = read_line(hash, name->next, &rest);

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
    c->in_else = true;
    if (c->included)
      return skip_group(rest);
    c->included = true;
    return rest;
  }
  if (equal(name, "endif")) {
    if (!cond_stack)
      error_tok(name, "#endif without #if");
    cond_stack = cond_stack->next;
    return rest;
  }

  // Everything else is only seen in live groups.
  if (equal(name, "define")) {
    if (line->kind == TK_EOF)
      error_tok(name, "macro name missing");
    define_from_tokens(line);
    return rest;
  }
  if (equal(name, "undef")) {
    if (line->kind != TK_IDENT && line->kind != TK_KEYWORD)
      error_tok(name, "macro names must be identifiers");
    undef_macro(xstrndup(line->loc, line->len));
    return rest;
  }
  if (equal(name, "include"))
    return do_include(name, line, rest, false, false);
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
  Token *after;
  char *text = string_arg(tok->next, &after);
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
    if (directives && tok->at_bol && equal(tok, "#")) {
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
  convert_pp_tokens(out);
  return out;
}

void init_macros(void) {
  define_macro("__STDC__", "1");
  define_macro("__STDC_VERSION__", "201112L");
  define_macro("__STDC_HOSTED__", "1");
  define_macro("__STDC_UTF_16__", "1");
  define_macro("__STDC_UTF_32__", "1");
  define_macro("__STDC_IEC_559__", "1");
  define_macro("__STDC_NO_COMPLEX__", "1");
  define_macro("__andoc__", "1");
  define_macro("__VERSION__", "\"AndoC " ANDOC_VERSION " (Clang-compatible)\"");
  define_macro("__GNUC__", "4");
  define_macro("__GNUC_MINOR__", "2");
  define_macro("__GNUC_PATCHLEVEL__", "1");
  define_macro("__GNUC_STDC_INLINE__", "1");
  define_macro("__NO_INLINE__", "1");
  define_macro("__ELF__", "1");
  define_macro("__unix", "1");
  define_macro("__unix__", "1");
  define_macro("__linux", "1");
  define_macro("__linux__", "1");
  define_macro("__LP64__", "1");
  define_macro("_LP64", "1");
  define_macro("__CHAR_BIT__", "8");
  define_macro("__SIZEOF_SHORT__", "2");
  define_macro("__SIZEOF_INT__", "4");
  define_macro("__SIZEOF_LONG__", "8");
  define_macro("__SIZEOF_LONG_LONG__", "8");
  define_macro("__SIZEOF_POINTER__", "8");
  define_macro("__SIZEOF_FLOAT__", "4");
  define_macro("__SIZEOF_DOUBLE__", "8");
  define_macro("__SIZEOF_LONG_DOUBLE__", "16");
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
  define_macro("__INT_FAST8_TYPE__", "char");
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
  define_macro("__BIGGEST_ALIGNMENT__", "16");
  define_macro("__USER_LABEL_PREFIX__", "");
  define_macro("__REGISTER_PREFIX__", "");
  define_macro("__PIC__", "2");
  define_macro("__pic__", "2");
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
  define_macro("__clang__", "1");
  define_macro("__clang_major__", "17");
  define_macro("__clang_minor__", "0");
  define_macro("__clang_patchlevel__", "0");
  define_macro("__clang_version__", "\"17.0.0 (AndoC)\"");

  if (target.os == OS_ANDROID) {
    define_macro("__ANDROID__", "1");
    define_macro("__ANDROID_API__", format("%d", target.api_level));
    define_macro("__ANDROID_MIN_SDK_VERSION__", format("%d", target.api_level));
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
    define_macro("__ARM_ARCH_PROFILE", "'A'");
    define_macro("__ARM_PCS_AAPCS64", "1");
    define_macro("__ARM_FP", "14");
    define_macro("__ARM_FP16_FORMAT_IEEE", "1");
    define_macro("__CHAR_UNSIGNED__", "1");
    define_macro("__WCHAR_UNSIGNED__", "1");
  }

  // Dynamic macros (expanded on use).
  static char *dyn_names[] = {"__FILE__", "__FILE_NAME__", "__BASE_FILE__", "__LINE__",
                              "__COUNTER__", "__INCLUDE_LEVEL__", "__DATE__", "__TIME__",
                              "__TIMESTAMP__", NULL};
  static DynKind dyn_kinds[] = {DYN_FILE, DYN_FILE_NAME, DYN_BASE_FILE, DYN_LINE,
                                DYN_COUNTER, DYN_INCLUDE_LEVEL, DYN_DATE, DYN_TIME,
                                DYN_TIMESTAMP};
  for (int i = 0; dyn_names[i]; i++) {
    Macro *m = xcalloc(1, sizeof(Macro));
    m->name = dyn_names[i];
    m->dyn = dyn_kinds[i];
    hashmap_put(&macros, m->name, m);
  }
}

void print_tokens(FILE *out, Token *tok) {
  char *last_file = NULL;
  int last_line = 0;
  bool printed = false;
  for (; tok->kind != TK_EOF; tok = tok->next) {
    if (tok->at_bol) {
      if (printed)
        fputc('\n', out);
      bool marker = !last_file || strcmp(last_file, tok->filename) != 0 ||
                    tok->line_no < last_line || tok->line_no - last_line > 8;
      if (marker) {
        fprintf(out, "# %d \"", tok->line_no);
        for (char *p = tok->filename; *p; p++) {
          if (*p == '"' || *p == '\\')
            fputc('\\', out);
          fputc(*p, out);
        }
        fprintf(out, "\"\n");
        last_file = tok->filename;
      } else {
        for (int d = last_line + 1; d < tok->line_no; d++)
          fputc('\n', out);
      }
      last_line = tok->line_no;
      printed = true;
    } else if (tok->has_space) {
      fputc(' ', out);
    }
    fwrite(tok->loc, 1, tok->len, out);
  }
  if (printed)
    fputc('\n', out);
}
