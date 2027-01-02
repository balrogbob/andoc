// tokenize.c - turns source text into tokens.
//
// Steps: canonicalize the bytes (BOM, CR/CRLF, backslash-newline splicing),
// lex identifiers / punctuators / pp-numbers / string and character literals,
// then (after preprocessing) convert_pp_tokens() turns pp-numbers into typed
// numbers and identifiers that name keywords into TK_KEYWORD.
#include "andoc.h"

//
// Input file registry (get_input_files)
//

int opt_c_version = 201112;   // see andoc.h
int opt_cxx_version;

static File **input_files;
static int input_files_cap;
static int input_files_len;

File **get_input_files(void) {
  if (!input_files) {
    input_files_cap = 16;
    input_files = xcalloc(input_files_cap, sizeof(File *));
  }
  return input_files;   // always NULL-terminated: the array is zeroed and never full
}

static void register_file(File *f) {
  get_input_files();
  if (input_files_len + 1 >= input_files_cap) {
    int old = input_files_cap;
    input_files_cap *= 2;
    input_files = realloc(input_files, sizeof(File *) * input_files_cap);
    if (!input_files)
      error("out of memory");
    memset(input_files + old, 0, sizeof(File *) * (input_files_cap - old));
  }
  input_files[input_files_len++] = f;
}

File *new_file(char *name, int file_no, char *contents) {
  File *f = xcalloc(1, sizeof(File));
  f->name = name;
  f->file_no = file_no;
  f->contents = contents;
  f->display_name = name;
  f->line_delta = 0;
  return f;
}

//
// Canonicalization and line bookkeeping
//

// Backslash-newlines are removed before lexing. For each removed one we record
// the offset in the cleaned buffer where it was, so that line numbers still
// count physical lines (see count_to).
typedef struct {
  File *file;
  size_t *pos;
  int n;
} LineMap;

static LineMap *line_maps;
static int line_maps_len;
static int line_maps_cap;

static LineMap *find_line_map(File *f) {
  for (int i = 0; i < line_maps_len; i++)
    if (line_maps[i].file == f)
      return &line_maps[i];
  return NULL;
}

static void add_line_map(File *f, size_t *pos, int n) {
  if (line_maps_len == line_maps_cap) {
    line_maps_cap = line_maps_cap ? line_maps_cap * 2 : 8;
    line_maps = realloc(line_maps, sizeof(LineMap) * line_maps_cap);
    if (!line_maps)
      error("out of memory");
  }
  line_maps[line_maps_len].file = f;
  line_maps[line_maps_len].pos = pos;
  line_maps[line_maps_len].n = n;
  line_maps_len++;
}

// Strips a UTF-8 BOM, turns CRLF and lone CR into LF, removes backslash-newline
// pairs and makes sure the result ends with a newline. Returns a NUL-terminated
// buffer; *pos_out gets the removed-newline offsets (*npos_out of them).
static char *canonicalize(char *name, char *src, size_t len, size_t **pos_out, int *npos_out) {
  char *buf = xcalloc(len + 2, 1);
  size_t *pos = NULL;
  int npos = 0, cap_pos = 0;
  size_t i = 0, n = 0;
  bool warned_nul = false;

  if (len >= 3 && !memcmp(src, "\xef\xbb\xbf", 3))
    i = 3;

  for (; i < len; i++) {
    char c = src[i];
    if (c == '\0') {
      // Like GCC: a NUL byte is ignored (not a terminator, so the rest of the file is kept).
      if (!warned_nul && !opt_quiet_warnings) {
        fprintf(stderr, "%s: warning: null character(s) ignored\n", name);
        warned_nul = true;
      }
      continue;
    }
    if (c == '\r') {
      if (i + 1 < len && src[i + 1] == '\n')
        i++;
      buf[n++] = '\n';
      continue;
    }
    if (c == '\\') {
      size_t j = i + 1;
      bool cont = false;
      if (j < len && src[j] == '\r') {
        cont = true;
        j++;
        if (j < len && src[j] == '\n')
          j++;
      } else if (j < len && src[j] == '\n') {
        cont = true;
        j++;
      }
      if (cont) {
        if (npos == cap_pos) {
          cap_pos = cap_pos ? cap_pos * 2 : 8;
          pos = realloc(pos, sizeof(size_t) * cap_pos);
          if (!pos)
            error("out of memory");
        }
        pos[npos++] = n;
        i = j - 1;
        continue;
      }
    }
    buf[n++] = c;
  }
  if (n == 0 || buf[n - 1] != '\n')
    buf[n++] = '\n';
  buf[n] = '\0';
  *pos_out = pos;
  *npos_out = npos;
  return buf;
}

//
// Lexer state
//

typedef struct {
  File *file;
  char *base;       // start of file->contents
  char *scan;       // newlines before this pointer are already counted
  int line;         // physical line number at `scan`
  LineMap *lm;      // backslash-newline positions, or NULL
  int lmi;          // next entry of lm to account for
} Lexer;

// Advances the line counter to position p (p >= lx->scan).
static void count_to(Lexer *lx, char *p) {
  for (; lx->scan < p; lx->scan++)
    if (*lx->scan == '\n')
      lx->line++;
  if (lx->lm)
    while (lx->lmi < lx->lm->n && lx->base + lx->lm->pos[lx->lmi] <= p) {
      lx->line++;
      lx->lmi++;
    }
}

void set_token_fval(Token *tok, long double v) {
  long double *p = arena_alloc(sizeof(v));
  *p = v;
  tok->fval = p;
}

long double token_fval(const Token *tok) {
  if (tok->fval)
    return *tok->fval;
  return tok->ty->is_unsigned ? (long double)(uint64_t)tok->val : tok->val;
}

static Token *new_tok(File *f, TokenKind kind, char *loc, int len, int line) {
  Token *t = arena_alloc(sizeof(Token));
  t->kind = kind;
  t->loc = loc;
  t->len = len;
  t->file = f;
  t->filename = f->display_name;
  t->line_no = line;
  t->line_delta = 0;
  return t;
}

//
// Literal decoding
//

typedef struct {
  uint32_t *v;
  int n;
  int cap;
} Units;

static void units_push(Units *u, uint32_t x) {
  if (u->n == u->cap) {
    u->cap = u->cap ? u->cap * 2 : 32;
    u->v = realloc(u->v, sizeof(uint32_t) * u->cap);
    if (!u->v)
      error("out of memory");
  }
  u->v[u->n++] = x;
}

static int utf8_encode(uint32_t cp, char *buf) {
  if (cp < 0x80) {
    buf[0] = cp;
    return 1;
  }
  if (cp < 0x800) {
    buf[0] = 0xC0 | (cp >> 6);
    buf[1] = 0x80 | (cp & 0x3F);
    return 2;
  }
  if (cp < 0x10000) {
    buf[0] = 0xE0 | (cp >> 12);
    buf[1] = 0x80 | ((cp >> 6) & 0x3F);
    buf[2] = 0x80 | (cp & 0x3F);
    return 3;
  }
  buf[0] = 0xF0 | (cp >> 18);
  buf[1] = 0x80 | ((cp >> 12) & 0x3F);
  buf[2] = 0x80 | ((cp >> 6) & 0x3F);
  buf[3] = 0x80 | (cp & 0x3F);
  return 4;
}

// Decodes one UTF-8 sequence from *pp; invalid bytes decode as themselves.
static uint32_t utf8_decode(char **pp) {
  unsigned char *p = (unsigned char *)*pp;
  int len;
  uint32_t cp;
  if (p[0] < 0x80) {
    *pp += 1;
    return p[0];
  }
  if ((p[0] & 0xE0) == 0xC0) {
    len = 2;
    cp = p[0] & 0x1F;
  } else if ((p[0] & 0xF0) == 0xE0) {
    len = 3;
    cp = p[0] & 0x0F;
  } else if ((p[0] & 0xF8) == 0xF0) {
    len = 4;
    cp = p[0] & 0x07;
  } else {
    *pp += 1;
    return p[0];
  }
  for (int i = 1; i < len; i++) {
    if ((p[i] & 0xC0) != 0x80) {
      *pp += 1;
      return p[0];
    }
    cp = (cp << 6) | (p[i] & 0x3F);
  }
  *pp += len;
  return cp;
}

static int hexval(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  return (tolower((unsigned char)c) - 'a') + 10;
}

// Literals are decoded when they are lexed, before it is known whether the
// token survives preprocessing. Problems therefore only mark the literal then
// (lit_tok is NULL and lit_bad is set); convert_pp_tokens decodes a marked
// literal again with lit_tok set, and the problems are reported.
static Token *lit_tok;
static bool lit_bad;

static void lit_error(char *msg) {
  if (lit_tok)
    error_tok(lit_tok, "%s", msg);
  lit_bad = true;
}

// A constraint violation in C23, a warning before.
static void lit_pedantic(char *msg) {
  if (opt_c_version >= 202311)
    lit_error(msg);
  else if (lit_tok)
    warn_tok(lit_tok, "%s", msg);
  else
    lit_bad = true;
}

// Reads an escape sequence; *pp points just after the backslash. A numeric
// escape must fit in `max`. *ucn is set for \u and \U (their value is a code
// point, not a byte).
static uint32_t read_escape(char **pp, uint32_t max, bool *ucn) {
  char *p = *pp;
  char c = *p++;
  *ucn = false;
  switch (c) {
  case 'a': *pp = p; return 7;
  case 'b': *pp = p; return 8;
  case 'f': *pp = p; return 12;
  case 'n': *pp = p; return 10;
  case 'r': *pp = p; return 13;
  case 't': *pp = p; return 9;
  case 'v': *pp = p; return 11;
  case 'e': *pp = p; return 27;   // GNU
  case '\n':
  case '\0':
    lit_error("incomplete escape sequence");   // not reached: the literal is closed
    return 0;
  case 'x': {
    if (!isxdigit((unsigned char)*p))
      lit_error("\\x used with no following hex digits");
    uint32_t v = 0;
    bool over = false;
    while (isxdigit((unsigned char)*p)) {
      over |= v >> 28 != 0;
      v = (v << 4) | hexval(*p++);
    }
    if (over || v > max)
      lit_pedantic("hex escape sequence out of range");
    *pp = p;
    return v;
  }
  case 'u':
  case 'U': {
    int n = c == 'u' ? 4 : 8;
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
      if (!isxdigit((unsigned char)*p)) {
        lit_error("incomplete universal character name");
        break;
      }
      v = v * 16 + hexval(*p++);
    }
    if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF))
      lit_error("invalid universal character name");
    *pp = p;
    *ucn = true;
    return v;
  }
  case '0': case '1': case '2': case '3':
  case '4': case '5': case '6': case '7': {
    uint32_t v = c - '0';
    for (int i = 0; i < 2 && *p >= '0' && *p <= '7'; i++)
      v = v * 8 + (*p++ - '0');
    if (v > max)
      lit_pedantic("octal escape sequence out of range");
    *pp = p;
    return v;
  }
  case '\\': case '\'': case '"': case '?':
    *pp = p;
    return (unsigned char)c;
  default:
    // An unknown escape stands for the character itself.
    if (lit_tok && c != '(' && c != '{' && c != '[' && c != '%')
      warn_tok(lit_tok, "unknown escape sequence '\\%c'", c);
    lit_bad = true;
    *pp = p;
    return (unsigned char)c;
  }
}

// Length of the prefix and the R of a raw string literal at p (up to its quote),
// or 0. The literal must be complete.
static int raw_prefix_len(char *p) {
  int n = *p == 'L' || *p == 'U' ? 1 : *p == 'u' ? (p[1] == '8' ? 2 : 1) : 0;
  if (p[n] != 'R' || p[n + 1] != '"')
    return 0;
  char *open = p + n + 2;
  int d = strcspn(open, "( )\\\t\v\f\n");
  if (d > 16 || open[d] != '(')
    return 0;
  for (char *e = strchr(open + d, ')'); e; e = strchr(e + 1, ')'))
    if (!strncmp(e + 1, open, d) && e[1 + d] == '"')
      return n + 1;
  return 0;
}

static void add_code_point(Units *u, uint32_t cp, int elemsize);

// Reads the raw string whose quote is at p and returns the position after it.
// The backslash-newlines that canonicalize() removed are put back.
static char *read_raw_body(File *f, char *p, int elemsize, Units *u) {
  char *delim = ++p;
  int d = strcspn(p, "(");
  p += d + 1;
  LineMap *lm = find_line_map(f);
  int k = 0;
  while (lm && k < lm->n && f->contents + lm->pos[k] < p)
    k++;
  for (;;) {
    for (; lm && k < lm->n && f->contents + lm->pos[k] == p; k++) {
      units_push(u, '\\');
      units_push(u, '\n');
    }
    if (*p == ')' && !strncmp(p + 1, delim, d) && p[1 + d] == '"')
      return p + d + 2;
    if (elemsize == 1)
      units_push(u, (unsigned char)*p++);
    else
      add_code_point(u, utf8_decode(&p), elemsize);
  }
}

// Appends the element(s) for one code point. elemsize is the element size
// (1 narrow/UTF-8, 2 UTF-16, 4 UTF-32).
static void add_code_point(Units *u, uint32_t cp, int elemsize) {
  if (elemsize == 1) {
    char buf[4];
    int n = utf8_encode(cp, buf);
    for (int i = 0; i < n; i++)
      units_push(u, (unsigned char)buf[i]);
  } else if (elemsize == 2 && cp >= 0x10000) {
    cp -= 0x10000;
    units_push(u, 0xD800 + (cp >> 10));
    units_push(u, 0xDC00 + (cp & 0x3FF));
  } else {
    units_push(u, cp);
  }
}

// Reads a literal body. p points just after the opening quote; returns the
// position after the closing quote and appends one unit per element to u. The
// caller has checked that the literal is closed.
static char *read_literal_body(char *p, char quote, int elemsize, Units *u) {
  uint32_t mask = elemsize == 1 ? 0xFF : elemsize == 2 ? 0xFFFF : 0xFFFFFFFF;
  for (;;) {
    if (*p == quote)
      break;
    if (*p == '\\') {
      p++;
      bool ucn;
      uint32_t v = read_escape(&p, mask, &ucn);
      if (ucn)
        add_code_point(u, v, elemsize);
      else
        units_push(u, v & mask);
      continue;
    }
    if (elemsize == 1) {
      units_push(u, (unsigned char)*p++);
    } else {
      add_code_point(u, utf8_decode(&p), elemsize);
    }
  }
  return p + 1;
}

//
// Numbers
//

// Length of a preprocessing number starting at p (digit, or '.' + digit).
static int pp_number_len(char *p) {
  char *q = p;
  for (;;) {
    if (q[0] && strchr("eEpP", q[0]) && (q[1] == '+' || q[1] == '-'))
      q += 2;
    else if (isalnum((unsigned char)q[0]) || q[0] == '_' || q[0] == '.')
      q++;
    else if (q[0] == '\'' && (isalnum((unsigned char)q[1]) || q[1] == '_'))
      q += 2;   // digit separator (C23)
    else
      break;
  }
  return q - p;
}

// A copy of the number's text without its digit separators; *len is updated.
// Each separator must stand between two digits (after any 0x or 0b).
static char *strip_separators(Token *tok, int *len) {
  char *s = tok->loc, *buf = xcalloc(*len + 1, 1);
  bool is_hex = *len > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
  bool is_bin = *len > 2 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B');
  int n = 0;
  for (int i = 0; i < *len; i++) {
    if (s[i] != '\'') {
      buf[n++] = s[i];
      if (is_hex && (s[i] == 'p' || s[i] == 'P'))
        is_hex = false;    // the exponent is decimal
      continue;
    }
    bool ok = i > ((is_hex || is_bin) ? 2 : 0) && i + 1 < *len;
    for (int k = i - 1; ok && k <= i + 1; k += 2)
      ok = is_hex ? isxdigit((unsigned char)s[k]) : isdigit((unsigned char)s[k]);
    if (!ok)
      error_tok(tok, "digit separator is not between digits");
  }
  *len = n;
  return buf;
}

// The type of a floating constant by its suffix (n characters at p), or NULL.
// The interchange and extended types (F32, F64x, ...) are those of the parser.
static Type *float_suffix_type(char *p, int n) {
  if (n == 0)
    return ty_double;
  if (n == 1 && (*p == 'l' || *p == 'L'))
    return ty_ldouble;
  if (*p != 'f' && *p != 'F')
    return NULL;
  if (n == 3 && !memcmp(p + 1, "16", 2)) {
    have_halfs = true;
    return ty_half[HALF_FLOAT16];
  }
  if (n == 1 || (n == 3 && !memcmp(p + 1, "32", 2)))
    return ty_float;
  if ((n == 3 && !memcmp(p + 1, "64", 2)) || (n == 4 && !memcmp(p + 1, "32x", 3)))
    return ty_double;
  if (n == 4 && (!memcmp(p + 1, "64x", 3) || !memcmp(p + 1, "128", 3)))
    return ty_ldouble;
  return NULL;
}

// Converts a TK_PP_NUM with the len characters at s to TK_NUM (integer or
// floating constant) or reports an error.
static void convert_real_number(Token *tok, char *s, int len) {
  if (memchr(s, '\'', len))
    s = strip_separators(tok, &len);
  bool is_hex = len > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
  bool is_float = false;
  for (int i = 0; i < len; i++) {
    char c = s[i];
    if (is_hex ? (c == 'p' || c == 'P' || c == '.') : (c == '.' || c == 'e' || c == 'E'))
      is_float = true;
  }

  if (is_float) {
    char *buf = xstrndup(s, len);
    char *end;
    long double v = strtold(buf, &end);
    if (end == buf)
      error_tok(tok, "invalid numeric constant");
    if (is_hex && !memchr(buf, 'p', len) && !memchr(buf, 'P', len))
      error_tok(tok, "hexadecimal floating constant requires an exponent");
    Type *ty = float_suffix_type(end, len - (end - buf));
    if (!ty)
      error_tok(tok, "invalid suffix on floating constant");
    // Round once, to the constant's own type (not through long double).
    if (ty == ty_double || (ty == ty_ldouble && target.long_double_is_double))
      v = strtod(buf, NULL);
    else if (ty->kind == TY_HALF)
      v = half_value(half_bits(v));
    else if (ty == ty_float)
      v = strtof(buf, NULL);
    tok->kind = TK_NUM;
    set_token_fval(tok, v);
    tok->val = 0;
    tok->ty = ty;
    return;
  }

  // Integer constant: radix, digits, suffix.
  int base = 10;
  char *p = s, *end = s + len;
  if (is_hex) {
    base = 16;
    p += 2;
    if (p == end || !isxdigit((unsigned char)*p))
      error_tok(tok, "invalid numeric constant");   // "0x" with no hex digits
  } else if (len > 2 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
    base = 2;
    p += 2;
    if (p == end || (*p != '0' && *p != '1'))
      error_tok(tok, "invalid digit in binary constant");
  } else if (len > 1 && s[0] == '0') {
    base = 8;
  }

  if ((end[-1] | 32) == 'b' || (end[-1] | 32) == 'u')
    if (convert_bitint_constant(tok, p, end, base))   // wb, uwb, wbu
      return;

  uint64_t v = 0;
  bool overflow = false;
  while (p < end) {
    int d;
    char c = *p;
    if (c >= '0' && c <= '9')
      d = c - '0';
    else if (base == 16 && isxdigit((unsigned char)c))
      d = hexval(c);
    else
      break;
    if (d >= base)
      break;
    if (v > (UINT64_MAX - d) / base)
      overflow = true;
    v = v * base + d;
    p++;
  }

  // Suffix: at most one u/U, and one l/L or ll/LL (same case), in either order with u.
  int uns = 0, longs = 0;
  bool bad = false;
  while (p < end && !bad) {
    if (*p == 'u' || *p == 'U') {
      if (uns)
        bad = true;
      uns = 1;
      p++;
    } else if (*p == 'l' || *p == 'L') {
      if (longs)
        bad = true;
      char c = *p++;
      longs = 1;
      if (p < end && *p == c) {
        longs = 2;
        p++;
      }
    } else {
      bad = true;
    }
  }
  if (bad) {
    if (base == 8 && p < end && (*p == '8' || *p == '9'))
      error_tok(tok, "invalid digit in octal constant");
    if (base == 2 && p < end && isdigit((unsigned char)*p))
      error_tok(tok, "invalid digit in binary constant");
    error_tok(tok, "invalid numeric constant");
  }
  if (overflow)
    error_tok(tok, "integer constant is too large");

  Type *ty;
  bool fits_signed_long = v <= INT64_MAX;
  if (target.long_size == 4) {
    // LLP64 (C11 6.4.4.1): the candidate lists, first type that can hold v.
    Type *cand[6];
    int n = 0;
    if (longs == 2) {
      cand[n++] = uns ? ty_ullong : ty_llong;
      if (!uns)
        cand[n++] = ty_ullong;
    } else if (longs == 1) {
      if (uns) {
        cand[n++] = ty_ulong;
        cand[n++] = ty_ullong;
      } else {
        cand[n++] = ty_long;
        if (base != 10)
          cand[n++] = ty_ulong;
        cand[n++] = ty_llong;
        cand[n++] = ty_ullong;
      }
    } else if (uns) {
      cand[n++] = ty_uint;
      cand[n++] = ty_ulong;
      cand[n++] = ty_ullong;
    } else {
      cand[n++] = ty_int;
      if (base != 10)
        cand[n++] = ty_uint;
      cand[n++] = ty_long;
      if (base != 10)
        cand[n++] = ty_ulong;
      cand[n++] = ty_llong;
      if (base != 10)
        cand[n++] = ty_ullong;
    }
    ty = NULL;
    for (int i = 0; i < n && !ty; i++) {
      Type *c = cand[i];
      uint64_t max = c->size == 4 ? (c->is_unsigned ? UINT32_MAX : INT32_MAX)
                                  : (c->is_unsigned ? UINT64_MAX : INT64_MAX);
      if (v <= max)
        ty = c;
    }
    if (!ty)
      error_tok(tok, "integer constant is too large");
  } else if (longs == 2) {
    ty = (uns || !fits_signed_long) ? ty_ullong : ty_llong;
  } else if (longs == 1) {
    ty = (uns || !fits_signed_long) ? ty_ulong : ty_long;
  } else if (uns) {
    ty = v <= UINT32_MAX ? ty_uint : ty_ulong;
  } else if (base == 10) {
    if (v <= INT32_MAX)
      ty = ty_int;
    else if (fits_signed_long)
      ty = ty_long;
    else
      error_tok(tok, "integer constant is too large");
  } else {
    if (v <= INT32_MAX)
      ty = ty_int;
    else if (v <= UINT32_MAX)
      ty = ty_uint;
    else if (fits_signed_long)
      ty = ty_long;
    else
      ty = ty_ulong;
  }

  tok->kind = TK_NUM;
  tok->val = (int64_t)v;
  tok->ty = ty;
}

// Length of the suffix of a user-defined literal at p, after a literal. Names
// without an underscore are the standard library's; any other name there is a
// token of its own, as in "%"PRId64.
static int ud_suffix_len(char *p) {
  static char *std[] = {"s", "sv", "h", "min", "ms", "us", "ns", "d", "y", "i", "il", "if"};
  int n = 0;
  if (opt_cxx_version && (isalpha((unsigned char)*p) || *p == '_'))
    while (isalnum((unsigned char)p[n]) || p[n] == '_')
      n++;
  if (n && *p != '_') {
    for (size_t i = 0; i < sizeof(std) / sizeof(*std); i++)
      if ((int)strlen(std[i]) == n && !memcmp(std[i], p, n))
        return n;
    return 0;
  }
  return n;
}

// Splits a user-defined numeric literal: str becomes the suffix.
static bool convert_ud_number(Token *tok) {
  char *s = tok->loc, *end = s + tok->len, *p = memchr(s, '_', tok->len);
  if (!p) {
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
      return false;
    for (p = end; p > s && isalpha((unsigned char)p[-1]);)
      p--;
    if (p == end || ud_suffix_len(p) != end - p)
      return false;
  }
  tok->str = xstrndup(p, end - p);
  int len = tok->len;
  tok->len = p - s;
  convert_real_number(tok, s, tok->len);
  tok->len = len;
  return true;
}

// The same with imaginary constants (GNU): an i or j anywhere in the suffix.
// No other part of a number has these letters.
static void convert_number(Token *tok) {
  if (opt_cxx_version && convert_ud_number(tok))
    return;
  int at = 0;
  while (at < tok->len && !strchr("iIjJ", tok->loc[at]))
    at++;
  if (at == tok->len) {
    convert_real_number(tok, tok->loc, tok->len);
    return;
  }
  char *s = xstrndup(tok->loc, tok->len);
  memmove(s + at, s + at + 1, tok->len - at);
  convert_real_number(tok, s, tok->len - 1);
  if (is_bitint(tok->ty))
    error_tok(tok, "invalid suffix on an imaginary constant");
  tok->ty = complex_type(tok->ty);
}

//
// Literal tokens
//

// Builds the element array type's storage for a string: n units plus a terminating zero.
static char *encode_units(Units *u, int elemsize, int *nbytes) {
  char *buf = xcalloc(u->n + 1, elemsize);
  for (int i = 0; i < u->n; i++) {
    if (elemsize == 1) {
      buf[i] = u->v[i];
    } else if (elemsize == 2) {
      uint16_t x = u->v[i];
      memcpy(buf + i * 2, &x, 2);
    } else {
      uint32_t x = u->v[i];
      memcpy(buf + i * 4, &x, 4);
    }
  }
  *nbytes = (u->n + 1) * elemsize;
  return buf;
}

static Type *wchar_type(void) {
  if (target.os == OS_WINDOWS && !target.posix)
    return ty_ushort;   // native Windows: wchar_t is 16-bit unsigned (UTF-16)
  return target.arch == ARCH_ARM64 ? ty_uint : ty_int;
}

// Element type of a literal given its prefix (up to two characters).
static Type *literal_base_type(char *prefix, bool is_string) {
  if (opt_cxx_version) {
    if (prefix[0] == 'u' && prefix[1] == '8')
      return opt_cxx_version >= 202002 ? ty_char8 : ty_char;
    return prefix[0] == 'u' ? ty_char16 : prefix[0] == 'U' ? ty_char32 : prefix[0] == 'L' ? ty_wchar : ty_char;
  }
  if (prefix[0] == 'u' && prefix[1] == '8')
    return is_string && opt_c_version < 202311 ? ty_char : ty_uchar;   // char8_t in C23
  if (prefix[0] == 'u')
    return ty_ushort;
  if (prefix[0] == 'U')
    return ty_uint;
  if (prefix[0] == 'L')
    return wchar_type();
  return ty_char;
}

// Sets the value and type of a character constant. A plain constant is an int
// (one byte: the value of a char; several bytes: GCC's multi-char value). The
// others have their element type; before C23 the last of several counts.
static void set_char_value(Token *t, Units *u, Type *basety, char *prefix) {
  if (u->n == 0) {
    lit_error("empty character constant");
    units_push(u, 0);
  }
  t->kind = TK_NUM;
  if (prefix[0] == 0) {
    if (u->n == 1) {
      uint32_t c = u->v[0] & 0xFF;
      t->val = target.char_is_unsigned ? (int64_t)c : (int64_t)(int8_t)c;
    } else {
      uint32_t v = 0;
      for (int i = 0; i < u->n; i++)
        v = (v << 8) | (u->v[i] & 0xFF);
      t->val = (int32_t)v;
      if (u->n > 4) {
        lit_bad = true;
        if (lit_tok)
          warn_tok(lit_tok, "character constant is too long");
      }
    }
    t->ty = opt_cxx_version && u->n == 1 ? ty_char : ty_int;
    return;
  }
  if (u->n > 1) {
    if (prefix[1] == '8')
      lit_error("a u8 character constant must be one UTF-8 code unit");
    else if (prefix[0] != 'L')
      lit_pedantic("character constant does not fit in one code unit");
  }
  uint32_t last = u->v[u->n - 1];
  t->val = basety->is_unsigned ? (int64_t)last : (int64_t)(int32_t)last;
  t->ty = basety;
}

// Decodes the literal t (its file, loc and position are set), whose prefix has
// prefix_len characters: sets its kind, len, value and type.
static void decode_literal(Token *t, int prefix_len) {
  char prefix[4] = {0};
  for (int i = 0; i < prefix_len; i++)
    prefix[i] = t->loc[i];
  bool is_string = t->loc[prefix_len] == '"';
  Type *basety = literal_base_type(prefix, is_string);

  Units u = {0};
  char *end;
  if (prefix_len && t->loc[prefix_len - 1] == 'R')
    end = read_raw_body(t->file, t->loc + prefix_len, basety->size, &u);
  else
    end = read_literal_body(t->loc + prefix_len + 1, is_string ? '"' : '\'', basety->size, &u);
  t->len = end - t->loc;
  if (is_string) {
    int nbytes;
    t->kind = TK_STR;
    t->str = encode_units(&u, basety->size, &nbytes);
    t->ty = array_of(basety, u.n + 1);
  } else {
    set_char_value(t, &u, basety, prefix);
  }
  int suffix = ud_suffix_len(end);
  if (suffix) {
    if (!is_string)
      t->str = xstrndup(end, suffix);
    t->len += suffix;
  }
  free(u.v);
}

// Lexes a closed string or character literal starting at p (which begins with
// its prefix). The token covers prefix, quotes and body. A literal with a
// problem is marked for recheck_literal: a string by val = -1, a character
// constant by the kind TK_PP_NUM.
static Token *lex_literal(Lexer *lx, char *p, int prefix_len) {
  Token *t = new_tok(lx->file, TK_STR, p, 0, lx->line);
  lit_bad = false;
  decode_literal(t, prefix_len);
  if (lit_bad) {
    if (t->kind == TK_STR)
      t->val = -1;
    else
      t->kind = TK_PP_NUM;
  }
  return t;
}

// Decodes a marked literal again, now reporting its problems.
static void recheck_literal(Token *t) {
  int n = 0;
  while (t->loc[n] != '"' && t->loc[n] != '\'')
    n++;
  lit_tok = t;
  t->val = 0;
  decode_literal(t, n);
  lit_tok = NULL;
}

// Whether the quote opened before p is closed on the same line. An unclosed
// quote is lexed as a stray punctuator (GCC does the same), so that text in
// skipped groups or #error messages does not stop the compilation.
static bool literal_closed(char *p, char quote) {
  for (; *p; p++) {
    if (*p == '\n')
      return false;
    if (*p == '\\') {
      p++;
      if (!*p || *p == '\n')
        return false;
      continue;
    }
    if (*p == quote)
      return true;
  }
  return false;
}

// Returns the length of a literal prefix ("", "u8", "u", "U", "L") that is
// followed by `quote` at p, or -1.
static int literal_prefix_len(char *p, char quote) {
  if (*p == quote)
    return 0;
  if (p[0] == 'u' && p[1] == '8' && p[2] == quote)
    return 2;
  if ((p[0] == 'u' || p[0] == 'U' || p[0] == 'L') && p[1] == quote)
    return 1;
  return -1;
}

static bool is_ident_start(unsigned char c) {
  return isalpha(c) || c == '_' || c == '$';
}

// Called for every character of an identifier: no table, no call.
static inline bool is_ident_char(unsigned char c) {
  return (unsigned)((c | 32) - 'a') < 26 || (unsigned)(c - '0') < 10 || c == '_' || c == '$';
}

// Whether p starts an extended character: a UTF-8 sequence or a universal
// character name.
static bool is_extended(char *p) {
  return (unsigned char)*p >= 0x80 || (p[0] == '\\' && (p[1] == 'u' || p[1] == 'U'));
}

// Reads one extended character at p. Returns its length in the source and
// sets *cp to the code point, or to 0xFFFFFFFF when it is malformed.
static int read_extended(char *p, uint32_t *cp) {
  *cp = 0xFFFFFFFF;
  if (*p != '\\') {
    char *q = p;
    uint32_t v = utf8_decode(&q);
    int n = q - p;
    if (n > 1 && v >= (n == 2 ? 0x80u : n == 3 ? 0x800u : 0x10000u) && v <= 0x10FFFF &&
        !(v >= 0xD800 && v <= 0xDFFF))
      *cp = v;
    return n;
  }
  int digits = p[1] == 'u' ? 4 : 8, n = 0;
  uint32_t v = 0;
  for (; n < digits && isxdigit((unsigned char)p[2 + n]); n++)
    v = v * 16 + hexval(p[2 + n]);
  if (n == digits && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF))
    *cp = v;
  return 2 + n;
}

// Length of the identifier at p when it has an extended character at p[len]
// (the len characters before it are plain). Universal character names are
// replaced by their UTF-8 spelling in the source buffer, so that one name has
// one spelling; *consumed is the length before that. C23 allows XID_Start and
// XID_Continue characters; before C23 every valid character is taken.
static int extended_ident(char *p, int len, int *consumed) {
  int in = len, out = len;
  for (;;) {
    if (is_ident_char((unsigned char)p[in])) {
      p[out++] = p[in++];
      continue;
    }
    if (!is_extended(p + in))
      break;
    uint32_t cp;
    int n = read_extended(p + in, &cp);
    bool ok;
    if (opt_c_version >= 202311)
      ok = cp != 0xFFFFFFFF && unicode_is_xid(cp, out == 0);
    else
      ok = p[in] != '\\' || (cp != 0xFFFFFFFF && cp >= 0xA0);
    if (!ok)
      break;
    if (p[in] == '\\') {
      out += utf8_encode(cp, p + out);
      in += n;
    } else {
      for (int i = 0; i < n; i++)
        p[out++] = p[in++];
    }
  }
  if (out < in)
    memset(p + out, ' ', in - out);
  *consumed = in;
  return out;
}

// Reports a character that is no token on its own.
static void stray_character(Token *tok) {
  uint32_t cp = 0xFFFFFFFF;
  if (is_extended(tok->loc))
    read_extended(tok->loc, &cp);
  if (cp != 0xFFFFFFFF)
    error_tok(tok, "character U+%04X is not allowed in an identifier here", cp);
  error_tok(tok, "stray character in program");
}

// Longest-match punctuators (digraphs included), longest first.
static char *punctuators[] = {
  "%:%:", "<<=", ">>=", "...",
  "==", "!=", "<=", ">=", "->", "+=", "-=", "*=", "/=", "++", "--", "%=",
  "&=", "|=", "^=", "&&", "||", "<<", ">>", "##",
  "<:", ":>", "<%", "%>", "%:", NULL,
};

static char *cxx_punctuators[] = {
  "%:%:", "<=>", "<<=", ">>=", "...", "->*",
  "==", "!=", "<=", ">=", "->", "+=", "-=", "*=", "/=", "++", "--", "%=",
  "&=", "|=", "^=", "&&", "||", "<<", ">>", "##", "::", ".*",
  "<:", ":>", "<%", "%>", "%:", NULL,
};

// Length of the C++ punctuator at p, or 0.
static int cxx_punctuator_len(char *p) {
  if (!strncmp(p, "<::", 3) && p[3] != ':' && p[3] != '>')
    return 1;
  for (int i = 0; cxx_punctuators[i]; i++) {
    if (*p != *cxx_punctuators[i])
      continue;
    int n = strlen(cxx_punctuators[i]);
    if (!strncmp(p, cxx_punctuators[i], n) && !(p[2] == '>' && *p == '<' && p[1] == '=' && opt_cxx_version < 202002))
      return n;
  }
  return 0;
}

// The punctuator that an alternative token of C++ stands for, or NULL.
static char *alternative_token(char *p, int len) {
  static char *names[][2] = {
    {"and", "&&"}, {"or", "||"}, {"not", "!"}, {"xor", "^"}, {"compl", "~"}, {"bitand", "&"}, {"bitor", "|"},
    {"and_eq", "&="}, {"or_eq", "|="}, {"xor_eq", "^="}, {"not_eq", "!="}};
  if (len < 2 || len > 6 || !strchr("aonxcb", *p))
    return NULL;
  for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++)
    if ((int)strlen(names[i][0]) == len && !memcmp(names[i][0], p, len))
      return names[i][1];
  return NULL;
}

//
// The lexer proper
//

Token *tokenize(File *file) {
  Lexer lx = {.file = file, .base = file->contents, .scan = file->contents, .line = 1};
  lx.lm = find_line_map(file);
  char *p = file->contents;
  Token head = {0};
  Token *cur = &head;
  bool at_bol = true, has_space = false;

  for (;;) {
    // Whitespace and comments. Newlines outside comments start a new line.
    for (;;) {
      if (*p == '\n') {
        at_bol = true;
        has_space = true;
        p++;
      } else if (*p == ' ' || *p == '\t' || *p == '\f' || *p == '\v') {
        has_space = true;
        p++;
      } else if (p[0] == '/' && p[1] == '/') {
        while (*p && *p != '\n')
          p++;
        has_space = true;
      } else if (p[0] == '/' && p[1] == '*') {
        char *e = strstr(p + 2, "*/");
        if (!e) {
          count_to(&lx, p);
          error_at(p, "unterminated comment");
        }
        p = e + 2;   // newlines inside a comment are whitespace, not line starts
        has_space = true;
      } else {
        break;
      }
    }
    if (!*p)
      break;

    count_to(&lx, p);
    Token *t;
    unsigned char c = *p;
    int pl, consumed = 0;

    if (isdigit(c) || (c == '.' && isdigit((unsigned char)p[1]))) {
      int len = pp_number_len(p);
      t = new_tok(file, TK_PP_NUM, p, len, lx.line);
    } else if (opt_cxx_version && (c == 'R' || c == 'u' || c == 'U' || c == 'L') && (pl = raw_prefix_len(p)) > 0) {
      t = lex_literal(&lx, p, pl);
    } else if ((pl = literal_prefix_len(p, '"')) >= 0 && literal_closed(p + pl + 1, '"')) {
      t = lex_literal(&lx, p, pl);
    } else if ((pl = literal_prefix_len(p, '\'')) >= 0 && literal_closed(p + pl + 1, '\'')) {
      t = lex_literal(&lx, p, pl);
    } else if (is_ident_start(c) && !(c == '$' && opt_pp_asm)) {
      int len = 1;
      while (is_ident_char((unsigned char)p[len]))
        len++;
      if (opt_pp_asm && memchr(p, '$', len))
        len = (char *)memchr(p, '$', len) - p;
      if (is_extended(p + len))
        len = extended_ident(p, len, &consumed);
      t = new_tok(file, TK_IDENT, p, len, lx.line);
      if (opt_cxx_version && alternative_token(p, len))
        t->kind = TK_PUNCT;
    } else if (is_extended(p) && (pl = extended_ident(p, 0, &consumed)) > 0) {
      t = new_tok(file, TK_IDENT, p, pl, lx.line);
    } else {
      int len = 0;
      if (opt_cxx_version)
        len = cxx_punctuator_len(p);
      for (int i = 0; !len && punctuators[i]; i++) {
        if (*p != *punctuators[i])
          continue;
        int n = strlen(punctuators[i]);
        if (!strncmp(p, punctuators[i], n)) {
          len = n;
          break;
        }
      }
      if (!len) {
        if (c < 32 || c == 127)
          error_at(p, "invalid character 0x%02x", c);
        uint32_t cp;
        len = is_extended(p) ? read_extended(p, &cp) : 1;
      }
      t = new_tok(file, TK_PUNCT, p, len, lx.line);
    }
    t->at_bol = at_bol;
    t->has_space = has_space;
    at_bol = false;
    has_space = false;
    p += consumed ? consumed : t->len;

    cur->next = t;
    cur = t;
  }

  count_to(&lx, p);
  Token *eof = new_tok(file, TK_EOF, p, 0, lx.line);
  eof->at_bol = true;
  cur->next = eof;
  return head.next;
}

// Tokenizes a file that is already in the registry (or a buffer that is
// registered now). Each call to tokenize_file creates a new File.
static Token *tokenize_contents(char *name, char *src, size_t len) {
  size_t *pos;
  int npos;
  char *buf = canonicalize(name, src, len, &pos, &npos);
  File *f = new_file(name, input_files_len, buf);
  register_file(f);
  if (npos)
    add_line_map(f, pos, npos);
  return tokenize(f);
}

Token *tokenize_file(char *filename) {
  size_t len;
  char *src = read_file_contents(filename, &len);
  if (!src)
    return NULL;
  return tokenize_contents(filename, src, len);
}

Token *tokenize_buffer(char *name, char *contents) {
  return tokenize_contents(name, contents, strlen(contents));
}

// Tokenizes text that is not a file of the input (pasted or stringized text,
// macro-generated text). The tokens carry File `scratch` whose file_no and
// line delta are those of `origin`, and the result is never registered.
// Declared in preprocess.c; not part of andoc.h.
Token *tokenize_scratch(char *name, char *text, File *origin) {
  size_t *pos;
  int npos;
  char *buf = canonicalize(name, text, strlen(text), &pos, &npos);
  File *f = new_file(name, origin ? origin->file_no : -1, buf);
  if (origin) {
    f->display_name = origin->display_name;
    f->line_delta = origin->line_delta;
  }
  if (npos)
    add_line_map(f, pos, npos);
  return tokenize(f);
}

Token *tokenize_string_literal(Token *tok, Type *basety) {
  // Skip any prefix up to the opening quote.
  char *p = tok->loc;
  bool raw = opt_cxx_version && raw_prefix_len(p);
  while (*p != '"')
    p++;
  int elemsize = basety->size;
  Units u = {0};
  if (raw)
    read_raw_body(tok->file, p, elemsize, &u);
  else
    read_literal_body(p + 1, '"', elemsize, &u);
  int nbytes;
  Token *t = arena_alloc(sizeof(Token));
  *t = *tok;
  t->kind = TK_STR;
  t->str = encode_units(&u, elemsize, &nbytes);
  t->ty = array_of(basety, u.n + 1);
  t->next = tok->next;
  return t;
}

//
// Keywords and token helpers
//

static char *keyword_names[] = {
  "return", "if", "else", "for", "while", "int", "sizeof", "char", "struct",
  "union", "short", "long", "void", "typedef", "_Bool", "_BitInt", "enum",
  "static", "goto", "break", "continue", "switch", "case", "default", "extern",
  "_Alignof", "_Alignas", "do", "signed", "unsigned",
  "const", "volatile", "auto", "register", "restrict", "__restrict",
  "__restrict__", "_Noreturn", "float", "double", "typeof",
  "__typeof", "__typeof__", "__typeof_unqual", "__typeof_unqual__", "asm", "__asm", "__asm__",
  "_Thread_local", "__thread", "_Atomic", "__attribute__",
  "__attribute", "_Static_assert", "inline", "__inline",
  "__inline__", "__signed", "__signed__", "__const", "__const__",
  "__volatile", "__volatile__", "__extension__", "_Generic", "__alignof",
  "__alignof__", "__label__", "__int128", "_Complex", "__complex__", "__complex",
  "__real__", "__real", "__imag__", "__imag",
  "__builtin_va_list", "__builtin_offsetof", "__builtin_types_compatible_p",
  "__builtin_choose_expr", "_Nonnull", "_Nullable", "_Null_unspecified",
  "__nonnull", "__nullable", "__null_unspecified", "__auto_type",
  NULL,
};

// Keywords of C23 only; ordinary identifiers before.
static char *c23_keyword_names[] = {
  "alignas", "alignof", "bool", "constexpr", "false", "nullptr", "static_assert",
  "thread_local", "true", "typeof_unqual", NULL,
};

static HashMap keyword_map;

static void init_keywords(void) {
  static int version;
  if (version == opt_c_version)
    return;
  version = opt_c_version;
  for (int i = 0; keyword_names[i]; i++)
    hashmap_put(&keyword_map, keyword_names[i], (void *)1);
  for (int i = 0; c23_keyword_names[i]; i++) {
    if (version >= 202311)
      hashmap_put(&keyword_map, c23_keyword_names[i], (void *)1);
    else
      hashmap_delete(&keyword_map, c23_keyword_names[i]);
  }
}

// Spelling of a punctuator with a digraph mapped to its canonical form.
static char *digraph_canonical(Token *tok) {
  if (tok->kind != TK_PUNCT)
    return NULL;
  if (opt_cxx_version && isalpha((unsigned char)*tok->loc))
    return alternative_token(tok->loc, tok->len);
  if (tok->len == 4 && !memcmp(tok->loc, "%:%:", 4))
    return "##";
  if (tok->len != 2)
    return NULL;
  if (!memcmp(tok->loc, "<:", 2)) return "[";
  if (!memcmp(tok->loc, ":>", 2)) return "]";
  if (!memcmp(tok->loc, "<%", 2)) return "{";
  if (!memcmp(tok->loc, "%>", 2)) return "}";
  if (!memcmp(tok->loc, "%:", 2)) return "#";
  return NULL;
}

bool same_text(Token *tok, char *op) {
  char *canon = digraph_canonical(tok);
  if (canon)
    return !strcmp(canon, op);
  return strlen(op) == (size_t)tok->len && !memcmp(tok->loc, op, tok->len);
}

Token *skip(Token *tok, char *op) {
  if (!equal(tok, op))
    error_tok(tok, "expected '%s'", op);
  return tok->next;
}

bool consume(Token **rest, Token *tok, char *str) {
  if (equal(tok, str)) {
    *rest = tok->next;
    return true;
  }
  *rest = tok;
  return false;
}

void convert_pp_tokens(Token *tok) {
  init_keywords();
  for (; tok && tok->kind != TK_EOF; tok = tok->next) {
    if (tok->kind == TK_IDENT) {
      if (!opt_cxx_version && hashmap_get2(&keyword_map, tok->loc, tok->len))
        tok->kind = TK_KEYWORD;
    } else if (tok->kind == TK_PP_NUM) {
      if (isdigit((unsigned char)*tok->loc) || *tok->loc == '.')
        convert_number(tok);
      else
        recheck_literal(tok);
    } else if (tok->kind == TK_STR) {
      if (tok->val < 0)
        recheck_literal(tok);
    } else if (tok->kind == TK_PUNCT && ((unsigned char)*tok->loc >= 0x80 || *tok->loc == '\\')) {
      stray_character(tok);
    }
  }
}
