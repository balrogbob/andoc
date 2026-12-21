// util.c - strings, buffers, hash map and diagnostics shared by all modules.
#include "andoc.h"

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

// rename(tmp, path) that replaces an existing path on every host (Windows'
// rename fails when the target exists). 0 on success.
int replace_file(const char *tmp, const char *path) {
#ifdef _WIN32
  remove(path);
#endif
  return rename(tmp, path);
}

bool file_exists(char *path) {
  struct stat st;
  return !stat(path, &st) && S_ISREG(st.st_mode);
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

#define INIT_SIZE 16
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
    HashEntry *ent = &map->buckets[(hash + i) % map->capacity];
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
    HashEntry *ent = &map->buckets[(hash + i) % map->capacity];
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

noreturn void error_tok(Token *tok, char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  verror_at("error", tok->filename, tok->file->contents, tok->line_no, tok->loc, fmt, ap);
  va_end(ap);
  exit(1);
}

void warn_tok(Token *tok, char *fmt, ...) {
  if (opt_quiet_warnings)
    return;
  va_list ap;
  va_start(ap, fmt);
  verror_at("warning", tok->filename, tok->file->contents, tok->line_no, tok->loc, fmt, ap);
  va_end(ap);
}
