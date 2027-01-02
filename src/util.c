// util.c - strings, buffers, hash map and diagnostics shared by all modules.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   // MAP_ANONYMOUS, madvise
#endif
#include "andoc.h"
#include <fcntl.h>
#ifndef _WIN32
#include <sys/mman.h>
#endif

bool opt_quiet_warnings;

void strarray_push(StringArray *arr, char *s) {
  if (!arr->data) {
    arr->data = xcalloc(8, sizeof(char *));
    arr->capacity = 8;
  }
  if (arr->capacity == arr->len) {
    arr->data = realloc(arr->data, sizeof(char *) * arr->capacity * 2);
    if (!arr->data)
      error("out of memory");
    arr->capacity *= 2;
    for (int i = arr->len; i < arr->capacity; i++)
      arr->data[i] = NULL;
  }
  arr->data[arr->len++] = s;
}

char *format(char *fmt, ...) {
  va_list ap, ap2;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  char *buf = malloc(n + 1);
  if (!buf)
    error("out of memory");
  vsnprintf(buf, n + 1, fmt, ap2);
  va_end(ap2);
  return buf;
}

char *xstrndup(const char *s, size_t n) {
  char *p = malloc(n + 1);
  if (!p)
    error("out of memory");
  memcpy(p, s, n);
  p[n] = '\0';
  return p;
}

void *xcalloc(size_t n, size_t size) {
  void *p = calloc(n ? n : 1, size ? size : 1);
  if (!p) {
    fprintf(stderr, "andoc: out of memory\n");
    exit(1);
  }
  return p;
}

void *arena_alloc(size_t size) {
  static char *cur, *end;
  static size_t chunk = 1 << 20;
  // Only a multiple of 16 can be the size of something that needs 16 bytes.
  size = (size + 7) & ~(size_t)7;
  if (!(size & 15))
    cur = (char *)(((uintptr_t)cur + 15) & ~(uintptr_t)15);
  if (cur >= end || (size_t)(end - cur) < size) {
    size_t n = size > chunk ? size : chunk;
#ifdef _WIN32
    cur = xcalloc(1, n);
#else
    // Straight from the kernel, which gives zeroed pages: calloc would clear
    // them again. Big chunks with big pages, for fewer page faults.
    cur = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (cur == MAP_FAILED)
      error("out of memory");
#ifdef MADV_HUGEPAGE
    if (n >= 8 << 20)
      madvise(cur, n, MADV_HUGEPAGE);
#endif
    if (chunk < 16 << 20)
      chunk *= 2;
#endif
    end = cur + n;
  }
  char *p = cur;
  cur += size;
  return p;
}

// The fields that few nodes and types have (andoc.h)

const NodeX no_node_x;

NodeX *nxw(Node *n) {
  if (!n->x || n->x->owner != n) {
    NodeX *x = arena_alloc(sizeof(NodeX));
    if (n->x)
      *x = *n->x;
    x->owner = n;
    n->x = x;
  }
  return n->x;
}

void copy_node(Node *to, const Node *from) {
  *to = *from;
  if (to->x)
    nxw(to);
}

const TypeX no_type_x;

TypeX *txw(Type *ty) {
  if (!ty->x || ty->x->owner != ty) {
    TypeX *x = arena_alloc(sizeof(TypeX));
    if (ty->x)
      *x = *ty->x;
    x->owner = ty;
    ty->x = x;
  }
  return ty->x;
}

bool startswith(const char *p, const char *q) {
  return strncmp(p, q, strlen(q)) == 0;
}

bool endswith(const char *p, const char *q) {
  size_t len1 = strlen(p), len2 = strlen(q);
  return len1 >= len2 && !strcmp(p + len1 - len2, q);
}

uint64_t align_to(uint64_t n, uint64_t align) {
  if (align <= 1)
    return n;
  return (n + align - 1) / align * align;
}

char *read_file_contents(char *path, size_t *lenp) {
  FILE *fp;
  if (strcmp(path, "-") == 0) {
    fp = stdin;
  } else {
    fp = fopen(path, "rb");
    if (!fp)
      return NULL;
  }
  size_t cap = 65536, len = 0;
  char *buf = malloc(cap + 1);
  for (;;) {
    if (len == cap) {
      cap *= 2;
      buf = realloc(buf, cap + 1);
      if (!buf)
        error("out of memory");
    }
    size_t n = fread(buf + len, 1, cap - len, fp);
    if (n == 0)
      break;
    len += n;
  }
  if (fp != stdin)
    fclose(fp);
  buf[len] = '\0';
  if (lenp)
    *lenp = len;
  return buf;
}

// Shell-style wildcard match (as fnmatch with no flags, which not every host
// has): `*` any run, `?` one character, `[...]` a set with ranges and a
// leading `!` or `^` for negation, `\\` quotes the next character.
bool glob_match(const char *p, const char *s) {
  const char *star_p = NULL, *star_s = NULL;
  for (;;) {
    if (*p == '*') {
      while (*p == '*')
        p++;
      if (!*p)
        return true;
      star_p = p;
      star_s = s;
      continue;
    }
    if (!*s)
      return !*p;
    bool ok = false;
    const char *next = p + 1;
    if (*p == '?') {
      ok = true;
    } else if (*p == '[') {
      const char *q = p + 1;
      bool neg = *q == '!' || *q == '^';
      if (neg)
        q++;
      bool hit = false, closed = false;
      for (bool first = true; *q; first = false) {
        if (*q == ']' && !first) {
          closed = true;
          break;
        }
        unsigned char lo = (unsigned char)*q, hi = lo;
        if (q[1] == '-' && q[2] && q[2] != ']') {
          hi = (unsigned char)q[2];
          q += 3;
        } else {
          q++;
        }
        if ((unsigned char)*s >= lo && (unsigned char)*s <= hi)
          hit = true;
      }
      if (closed) {
        ok = hit != neg;
        next = q + 1;
      } else {
        ok = *s == '[';   // no closing bracket: a literal '['
      }
    } else {
      const char *c = p;
      if (*c == '\\' && c[1])
        c++;
      ok = *c == *s;
      next = c + 1;
    }
    if (ok && *p) {
      p = next;
      s++;
      continue;
    }
    if (!star_p)
      return false;
    p = star_p;
    s = ++star_s;
  }
}

// Writes a finished output file. It goes through a temporary file renamed into
// place, so an interrupted run never leaves a truncated file behind. Something
// that is not a regular file, such as /dev/null or a pipe, is written to
// directly: a rename would replace the device itself.
void write_output_file(const char *path, const void *data, size_t len, bool executable) {
  struct stat st;
  bool direct = !stat(path, &st) && !S_ISREG(st.st_mode);
#ifdef _WIN32
  direct = direct || !_stricmp(path, "NUL");   // stat does not know it
#endif
  const char *tmp = direct ? path : format("%s.tmp%d", path, (int)getpid());
  int fd = direct ? open(tmp, O_WRONLY | O_BINARY)
                  : open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0666);
  if (fd < 0)
    error("cannot open '%s': %s", tmp, strerror(errno));
  bool ok = true;
  for (size_t done = 0; ok && done < len;) {
    size_t k = len - done < (1 << 30) ? len - done : 1 << 30;
    ssize_t n = write(fd, (const char *)data + done, k);
    if (n > 0)
      done += (size_t)n;
    else if (n == 0 || errno != EINTR)
      ok = false;
  }
  if (close(fd) != 0)
    ok = false;
  if (!ok) {
    if (!direct)
      unlink(tmp);
    error("cannot write '%s'", path);
  }
  if (direct)
    return;
  if (executable)
    chmod(tmp, 0755);
#ifdef _WIN32
  remove(path);   // rename fails there when the target exists
#endif
  if (rename(tmp, path) != 0) {
    int e = errno;
    unlink(tmp);
    error("cannot rename '%s' to '%s': %s", tmp, path, strerror(e));
  }
}

bool file_exists(char *path) {
  struct stat st;
  return !stat(path, &st) && S_ISREG(st.st_mode);
}

bool is_path_sep(char c) {
#ifdef _WIN32
  if (c == '\\')
    return true;
#endif
  return c == '/';
}

char *last_path_sep(char *path) {
  char *s = NULL;
  for (char *p = path; *p; p++)
    if (is_path_sep(*p))
      s = p;
  return s;
}

bool is_absolute_path(char *path) {
#ifdef _WIN32
  // Also "C:foo" (relative to the drive's current directory): it cannot be
  // appended to another directory.
  if (isalpha((unsigned char)path[0]) && path[1] == ':')
    return true;
#endif
  return is_path_sep(path[0]);
}

//
// ByteBuf
//

void buf_reserve(ByteBuf *b, size_t extra) {
  if (b->len + extra <= b->cap)
    return;
  size_t cap = b->cap ? b->cap : 64;
  while (cap < b->len + extra)
    cap *= 2;
  b->data = realloc(b->data, cap);
  if (!b->data)
    error("out of memory");
  memset(b->data + b->cap, 0, cap - b->cap);
  b->cap = cap;
}

void buf_write(ByteBuf *b, const void *p, size_t n) {
  buf_reserve(b, n);
  if (n)
    memcpy(b->data + b->len, p, n);
  b->len += n;
}

void buf_u8(ByteBuf *b, uint8_t v) { buf_write(b, &v, 1); }

void buf_u16(ByteBuf *b, uint16_t v) {
  uint8_t x[2] = {v, v >> 8};
  buf_write(b, x, 2);
}

void buf_u32(ByteBuf *b, uint32_t v) {
  uint8_t x[4] = {v, v >> 8, v >> 16, v >> 24};
  buf_write(b, x, 4);
}

void buf_u64(ByteBuf *b, uint64_t v) {
  buf_u32(b, (uint32_t)v);
  buf_u32(b, (uint32_t)(v >> 32));
}

void buf_zero(ByteBuf *b, size_t n) {
  if (!n)
    return;
  buf_reserve(b, n);
  memset(b->data + b->len, 0, n);
  b->len += n;
}

void buf_align(ByteBuf *b, size_t align) {
  size_t n = align_to(b->len, align);
  buf_zero(b, n - b->len);
}

void buf_patch_u32(ByteBuf *b, size_t off, uint32_t v) {
  assert(off + 4 <= b->len);
  uint8_t *p = b->data + off;
  p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

void buf_patch_u64(ByteBuf *b, size_t off, uint64_t v) {
  buf_patch_u32(b, off, (uint32_t)v);
  buf_patch_u32(b, off + 4, (uint32_t)(v >> 32));
}

uint32_t buf_read_u32(ByteBuf *b, size_t off) {
  assert(off + 4 <= b->len);
  uint8_t *p = b->data + off;
  return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

//
// HashMap (open addressing, linear probing)
//

#define INIT_SIZE 16   // the capacity is always a power of 2
#define HIGH_WATERMARK 70
#define LOW_WATERMARK 50
#define TOMBSTONE ((void *)-1)

static uint64_t fnv_hash(char *s, int len) {
  uint64_t hash = 0xcbf29ce484222325;
  for (int i = 0; i < len; i++) {
    hash *= 0x100000001b3;
    hash ^= (unsigned char)s[i];
  }
  return hash;
}

static void rehash(HashMap *map) {
  int nkeys = 0;
  for (int i = 0; i < map->capacity; i++)
    if (map->buckets[i].key && map->buckets[i].key != TOMBSTONE)
      nkeys++;

  int cap = map->capacity;
  while ((nkeys * 100) / cap >= LOW_WATERMARK)
    cap = cap * 2;

  HashMap map2 = {0};
  map2.buckets = xcalloc(cap, sizeof(HashEntry));
  map2.capacity = cap;

  for (int i = 0; i < map->capacity; i++) {
    HashEntry *ent = &map->buckets[i];
    if (ent->key && ent->key != TOMBSTONE)
      hashmap_put2(&map2, ent->key, ent->keylen, ent->val);
  }
  *map = map2;
}

static bool match(HashEntry *ent, char *key, int keylen) {
  return ent->key && ent->key != TOMBSTONE &&
         ent->keylen == keylen && memcmp(ent->key, key, keylen) == 0;
}

static HashEntry *get_entry(HashMap *map, char *key, int keylen) {
  if (!map->buckets)
    return NULL;
  uint64_t hash = fnv_hash(key, keylen);
  for (int i = 0; i < map->capacity; i++) {
    HashEntry *ent = &map->buckets[(hash + i) & (map->capacity - 1)];
    if (match(ent, key, keylen))
      return ent;
    if (ent->key == NULL)
      return NULL;
  }
  return NULL;
}

static HashEntry *get_or_insert_entry(HashMap *map, char *key, int keylen) {
  if (!map->buckets) {
    map->buckets = xcalloc(INIT_SIZE, sizeof(HashEntry));
    map->capacity = INIT_SIZE;
  } else if ((map->used * 100) / map->capacity >= HIGH_WATERMARK) {
    rehash(map);
  }

  uint64_t hash = fnv_hash(key, keylen);
  HashEntry *tomb = NULL;
  for (int i = 0; i < map->capacity; i++) {
    HashEntry *ent = &map->buckets[(hash + i) & (map->capacity - 1)];
    if (match(ent, key, keylen))
      return ent;
    if (ent->key == TOMBSTONE) {
      if (!tomb)
        tomb = ent;
      continue;
    }
    if (ent->key == NULL) {
      if (tomb)
        ent = tomb;
      else
        map->used++;
      ent->key = key;
      ent->keylen = keylen;
      return ent;
    }
  }
  if (tomb) {
    tomb->key = key;
    tomb->keylen = keylen;
    return tomb;
  }
  unreachable();
}

void *hashmap_get(HashMap *map, char *key) {
  return hashmap_get2(map, key, strlen(key));
}

void *hashmap_get2(HashMap *map, char *key, int keylen) {
  HashEntry *ent = get_entry(map, key, keylen);
  return ent ? ent->val : NULL;
}

void hashmap_put(HashMap *map, char *key, void *val) {
  hashmap_put2(map, key, strlen(key), val);
}

void hashmap_put2(HashMap *map, char *key, int keylen, void *val) {
  HashEntry *ent = get_or_insert_entry(map, key, keylen);
  ent->val = val;
}

void hashmap_delete(HashMap *map, char *key) {
  hashmap_delete2(map, key, strlen(key));
}

void hashmap_delete2(HashMap *map, char *key, int keylen) {
  HashEntry *ent = get_entry(map, key, keylen);
  if (ent)
    ent->key = TOMBSTONE;
}

bool hashmap_slot_used(HashMap *map, int i) {
  return map->buckets && map->buckets[i].key && map->buckets[i].key != TOMBSTONE;
}

//
// Diagnostics
//

int token_column(Token *tok) {
  while (tok->origin)
    tok = tok->origin;
  char *line = tok->loc;
  while (tok->file->contents < line && line[-1] != '\n')
    line--;
  return (int)(tok->loc - line) + 1;
}

// Reports an error message in the following format.
//
// foo.c:10:5: error: x = y + + 5;
//                         ^ expected expression
static void verror_at(char *kind, char *filename, char *input, int line_no,
                      char *loc, char *fmt, va_list ap) {
  char *line = loc;
  while (input < line && line[-1] != '\n')
    line--;
  char *end = loc;
  while (*end && *end != '\n')
    end++;
  int col = (int)(loc - line) + 1;

  fprintf(stderr, "%s:%d:%d: %s: ", filename, line_no, col, kind);
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  fprintf(stderr, "%.*s\n", (int)(end - line), line);
  fprintf(stderr, "%*s^\n", col - 1, "");
}

noreturn void error(char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "andoc: error: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  exit(1);
}

noreturn void error_at(char *loc, char *fmt, ...) {
  File **files = get_input_files();
  for (int i = 0; files && files[i]; i++) {
    File *f = files[i];
    size_t n = strlen(f->contents);
    if (f->contents <= loc && loc <= f->contents + n) {
      int line_no = 1;
      for (char *p = f->contents; p < loc; p++)
        if (*p == '\n')
          line_no++;
      va_list ap;
      va_start(ap, fmt);
      verror_at("error", f->name, f->contents, line_no, loc, fmt, ap);
      va_end(ap);
      exit(1);
    }
  }
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "andoc: error: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  exit(1);
}

jmp_buf *error_trap;
void (*before_leave)(void);

static noreturn void leave_attempt(void) {
  if (before_leave)
    before_leave();
  longjmp(*error_trap, 1);
}
void (*error_context)(void);

noreturn void error_tok(Token *tok, char *fmt, ...) {
  if (error_trap)
    leave_attempt();
  va_list ap;
  va_start(ap, fmt);
  verror_at("error", tok->filename, tok->file->contents, tok->line_no, tok->loc, fmt, ap);
  va_end(ap);
  if (error_context)
    error_context();
  exit(1);
}

void note_tok(Token *tok, char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  verror_at("note", tok->filename, tok->file->contents, tok->line_no, tok->loc, fmt, ap);
  va_end(ap);
}

void warn_tok(Token *tok, char *fmt, ...) {
  if (opt_quiet_warnings || error_trap)
    return;
  va_list ap;
  va_start(ap, fmt);
  verror_at("warning", tok->filename, tok->file->contents, tok->line_no, tok->loc, fmt, ap);
  va_end(ap);
}

//
// Diagnostics with a -W name
//

StringArray system_header_dirs;

enum { DS_DEFAULT, DS_OFF, DS_ON, DS_ERROR, DS_NO_ERROR };
static HashMap diag_state;   // option name -> DS_* + 1
static bool diag_permissive;

// #pragma GCC diagnostic, in the order met. They are looked up only when
// there is something to report.
typedef struct DiagPragma DiagPragma;
struct DiagPragma {
  DiagPragma *prev;
  File *file;
  int line;
  char *action;
  char *opt;
};
static DiagPragma *diag_pragmas;   // last one first

static void set_diag(char *opt, int state) {
  hashmap_put(&diag_state, opt, (void *)(intptr_t)(state + 1));
}

// Whether andoc has the warning that -Wname, -Wno-name or -Werror=name is about.
bool diag_known(char *a) {
  static char *names[] = {
    "all", "extra", "error", "pedantic", "fatal-errors", "attributes", "compare-distinct-pointer-types",
    "deprecated-declarations", "discarded-qualifiers", "excess-initializers", "implicit-function-declaration",
    "incompatible-pointer-types", "int-conversion", "invalid-noreturn", "missing-declarations", "narrowing",
    "pointer-integer-compare", "pointer-sign", "return-mismatch", "unused-result", "write-strings", "delete-incomplete",
    // about options, for the driver
    "unknown-warning-option", "unused-command-line-argument", "ignored-optimization-argument", "invalid-pch"};
  a += 2;
  if (startswith(a, "l,") || startswith(a, "p,") || startswith(a, "a,"))
    return true;
  if (startswith(a, "no-"))
    a += 3;
  if (startswith(a, "error="))
    a += 6;
  for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++)
    if (!strcmp(a, names[i]))
      return true;
  return false;
}

void diag_option(char *a) {
  if (!strcmp(a, "-fpermissive")) {
    diag_permissive = true;
  } else if (!strcmp(a, "-Wall")) {
    if (!hashmap_get(&diag_state, "pointer-sign"))
      set_diag("pointer-sign", DS_ON);
  } else if (startswith(a, "-pedantic") || !strcmp(a, "-Wpedantic")) {
    int st = !strcmp(a, "-pedantic-errors") ? DS_ERROR : DS_ON;
    set_diag("pedantic", st);
    if (!hashmap_get(&diag_state, "pointer-sign"))
      set_diag("pointer-sign", st);
  } else if (startswith(a, "-Werror=")) {
    set_diag(a + 8, DS_ERROR);
  } else if (startswith(a, "-Wno-error=")) {
    set_diag(a + 11, DS_NO_ERROR);
  } else if (startswith(a, "-Wno-")) {
    set_diag(a + 5, DS_OFF);
  } else if (startswith(a, "-W") && strcmp(a, "-Werror")) {
    set_diag(a + 2, DS_ON);
  }
}

void diag_pragma(Token *at, char *action, char *opt) {
  while (at->origin)
    at = at->origin;           // a _Pragma in a macro counts where the macro is used
  DiagPragma *p = xcalloc(1, sizeof(DiagPragma));
  p->prev = diag_pragmas;
  p->file = at->file;
  p->line = at->line_no;
  p->action = action;
  p->opt = opt;
  diag_pragmas = p;
}

// The state a pragma before line `line` of f gives opt, or DS_DEFAULT. On
// the line itself (a macro with _Pragma) "ignored" counts and "pop" does not.
static int pragma_state(File *f, int line, char *opt) {
  int depth = 0;
  for (DiagPragma *p = diag_pragmas; p; p = p->prev) {
    if (p->file != f || p->line > line || (p->line == line && !strcmp(p->action, "pop")))
      continue;
    if (!strcmp(p->action, "pop"))
      depth++;
    else if (!strcmp(p->action, "push"))
      depth -= depth > 0;
    else if (depth == 0 && p->opt && !strcmp(p->opt, opt))
      return !strcmp(p->action, "ignored") ? DS_OFF : !strcmp(p->action, "error") ? DS_ERROR : DS_NO_ERROR;
  }
  return DS_DEFAULT;
}

static bool in_system_header(File *f) {
  for (int i = 0; f && f->name && i < system_header_dirs.len; i++) {
    char *d = system_header_dirs.data[i];
    size_t n = strlen(d);
    if (n && startswith(f->name, d) && (is_path_sep(d[n - 1]) || is_path_sep(f->name[n])))
      return true;
  }
  return false;
}

void diag_tok(Token *tok, int level, char *opt, char *fmt, ...) {
  Token *use = tok;            // where the text stands, not the macro body
  while (use->origin)
    use = use->origin;
  int st = pragma_state(use->file, use->line_no, opt);
  if (st == DS_DEFAULT) {
    st = (int)(intptr_t)hashmap_get(&diag_state, opt) - 1;
    if (level == DG_ERROR && diag_permissive && st != DS_ERROR)
      level = DG_WARN;
  }
  if (st == DS_OFF)
    return;
  if (st == DS_ERROR)
    level = DG_ERROR;
  else if (st == DS_NO_ERROR || (st == DS_ON && level == DG_OFF))
    level = DG_WARN;
  if (error_trap) {
    if (level == DG_ERROR)
      leave_attempt();
    return;
  }
  if (level == DG_OFF || (level == DG_WARN && opt_quiet_warnings) || in_system_header(use->file))
    return;
  va_list ap;
  va_start(ap, fmt);
  char *full = format("%s [-W%s]", fmt, opt);
  verror_at(level == DG_ERROR ? "error" : "warning", tok->filename, tok->file->contents, tok->line_no,
            tok->loc, full, ap);
  va_end(ap);
  if (level == DG_ERROR)
    exit(1);
}
