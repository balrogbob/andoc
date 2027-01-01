// link_eh.c - .eh_frame in the output: one section with the records of all
// inputs, and .eh_frame_hdr, with which an unwinder finds them.
//
// The tables are kept only when an input wants them: an object with .eh_frame
// that does not belong to the C library or gcc's startup files, which always
// have some. Without one, no code of the output can throw or be unwound for
// its own purposes, and a link of plain C objects gets no tables. When they
// are kept, those of the C library's files are kept too.
#include "link_priv.h"

static const char *const libc_files[] = {
  "crt1.o", "Scrt1.o", "gcrt1.o", "Mcrt1.o", "rcrt1.o", "grcrt1.o", "crti.o", "crtn.o",
  "crtbegin.o", "crtbeginS.o", "crtbeginT.o", "crtbegin_dynamic.o", "crtbegin_so.o",
  "crtbegin_static.o", "crtend.o", "crtendS.o", "crtend_android.o", "crtend_so.o",
  "libc_nonshared.a", "libc.a", "libpthread_nonshared.a", "libgcc.a",
};

// name: a file, or an archive with a member in parentheses.
static bool is_libc_file(const char *name) {
  size_t len = strlen(name);
  const char *paren = len && name[len - 1] == ')' ? strrchr(name, '(') : NULL;
  const char *end = paren ? paren : name + len, *base = end;
  while (base > name && base[-1] != '/')
    base--;
  for (size_t i = 0; i < sizeof(libc_files) / sizeof(libc_files[0]); i++)
    if (strlen(libc_files[i]) == (size_t)(end - base) && !strncmp(libc_files[i], base, end - base))
      return true;
  return false;
}

static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t get64(const uint8_t *p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }
static void put32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++)
    p[i] = v >> 8 * i;
}

static int cmp_reloc(const void *a, const void *b) {
  const ObjReloc *x = a, *y = b;
  return x->offset < y->offset ? -1 : x->offset > y->offset;
}

// A CIE of the output.
typedef struct {
  uint64_t at, len;
  int rel, nrel;         // its relocations
} Cie;

static ObjSection *merged;
static Cie *cies;
static int ncies, capcies;
static uint64_t nfdes;

// Appends the record rec[0..len) with its relocations; base: its offset in the
// input section.
static uint64_t copy_record(const uint8_t *rec, uint64_t len, uint64_t base, ObjReloc *r, int n) {
  uint64_t at = merged->data.len;
  buf_write(&merged->data, rec, len);
  for (int i = 0; i < n; i++)
    obj_reloc(merged, at + r[i].offset - base, r[i].type, r[i].sym, r[i].addend);
  return at;
}

// The output offset of a CIE: that of an equal one, or of a new copy.
static uint64_t place_cie(const uint8_t *rec, uint64_t len, uint64_t base, ObjReloc *r, int n) {
  for (int i = 0; i < ncies; i++) {
    Cie *c = &cies[i];
    if (c->len != len || c->nrel != n || memcmp(merged->data.data + c->at, rec, len))
      continue;
    bool same = true;
    for (int k = 0; k < n && same; k++) {
      ObjReloc *x = &merged->relocs[c->rel + k];
      same = x->offset - c->at == r[k].offset - base && x->type == r[k].type &&
             x->addend == r[k].addend && x->sym->link_data == r[k].sym->link_data;
    }
    if (same)
      return c->at;
  }
  Cie c = {.len = len, .rel = merged->nrelocs, .nrel = n};
  c.at = copy_record(rec, len, base, r, n);
  if (ncies == capcies) {
    capcies = capcies ? 2 * capcies : 16;
    cies = realloc(cies, sizeof(Cie) * capcies);
  }
  cies[ncies++] = c;
  return c.at;
}

// Whether the function that an FDE is for, which its first relocation names,
// is in the output.
static bool function_kept(uint64_t base, ObjReloc *r, int n) {
  if (n == 0 || r[0].offset != base + 8 || !r[0].sym || !r[0].sym->sec)
    return false;
  ISec *is = r[0].sym->sec->link_data;
  return is && is->alive && !is->is_jump;
}

static void sort_relocs(ObjSection *s) {
  for (int i = 1; i < s->nrelocs; i++)
    if (s->relocs[i].offset < s->relocs[i - 1].offset) {
      qsort(s->relocs, s->nrelocs, sizeof(ObjReloc), cmp_reloc);
      return;
    }
}

// Calls fn for the entry of each function in the output.
void eh_frame_records(ISec **in, int n, void (*fn)(ISec *is, EhRecord *r)) {
  for (int i = 0; i < n; i++) {
    ObjSection *s = in[i]->sec;
    sort_relocs(s);
    int r = 0;
    EhRecord e = {0};
    for (uint64_t at = 0; at + 8 <= s->data.len;) {
      const uint8_t *rec = s->data.data + at;
      uint64_t len = get32(rec) + 4ULL;
      uint32_t id = get32(rec + 4);
      if (len > s->data.len - at)
        break;
      int first = r;
      while (r < s->nrelocs && s->relocs[r].offset < at + len)
        r++;
      if (len > 8 && id) {
        e.cie = at + 4 >= id ? s->data.data + (at + 4 - id) : NULL;
        e.cie_len = e.cie ? get32(e.cie) + 4ULL : 0;
        e.personality = NULL;
        for (int k = 0; e.cie && k < s->nrelocs && s->relocs[k].offset < (uint64_t)(e.cie - s->data.data) + e.cie_len; k++)
          if (s->relocs[k].offset >= (uint64_t)(e.cie - s->data.data))
            e.personality = s->relocs[k].sym;
        e.rec = rec;
        e.func = r > first ? s->relocs[first].sym : NULL;
        e.len = len;
        e.lsda = r > first + 1 ? s->relocs[first + 1].sym : NULL;
        e.lsda_addend = r > first + 1 ? s->relocs[first + 1].addend : 0;
        if (e.cie && function_kept(at, s->relocs + first, r - first))
          fn(s->relocs[first].sym->sec->link_data, &e);
      }
      at += len;
    }
  }
}

static void merge_section(ISec *is) {
  ObjSection *s = is->sec;
  char *file = is->file->name;
  sort_relocs(s);
  // Where the CIEs of this section went (input offset, output offset).
  uint64_t (*map)[2] = NULL;
  int nmap = 0, r = 0;
  uint64_t size = s->data.len;
  for (uint64_t at = 0; at + 4 <= size;) {
    const uint8_t *rec = s->data.data + at;
    uint64_t len = get32(rec);
    if (len == 0) {        // a terminator, from crtend.o
      at += 4;
      continue;
    }
    if (len < 4 || len > size - at - 4)   // also the 64-bit format
      error("%s: unsupported .eh_frame", file);
    len += 4;
    int first = r;
    while (r < s->nrelocs && s->relocs[r].offset < at + len)
      r++;
    uint32_t id = get32(rec + 4);
    if (id == 0) {
      map = realloc(map, sizeof(*map) * (nmap + 1));
      map[nmap][0] = at;
      map[nmap++][1] = place_cie(rec, len, at, s->relocs + first, r - first);
    } else if (function_kept(at, s->relocs + first, r - first)) {
      int m = nmap - 1;
      while (m >= 0 && map[m][0] != at + 4 - id)
        m--;
      if (m < 0)
        error("%s: .eh_frame has an entry without a CIE", file);
      uint64_t to = copy_record(rec, len, at, s->relocs + first, r - first);
      put32(merged->data.data + to + 4, (uint32_t)(to + 4 - map[m][1]));
      nfdes++;
    }
    at += len;
  }
  free(map);
}

// Merges the inputs' .eh_frame sections. Returns NULL if none is wanted.
ISec *eh_frame_merge(ISec **in, int n) {
  bool wanted = false;
  for (int i = 0; i < n && !wanted; i++)
    wanted = in[i]->sec->data.len > 4 && !is_libc_file(in[i]->file->name);
  if (!wanted)
    return NULL;
  merged = xcalloc(1, sizeof(ObjSection));
  merged->name = ".eh_frame";
  merged->kind = SEC_PROGBITS;
  merged->flags = SECF_ALLOC;
  merged->align = 8;
  for (int i = 0; i < n; i++)
    merge_section(in[i]);
  buf_zero(&merged->data, 4);
  ISec *is = xcalloc(1, sizeof(ISec));
  is->sec = merged;
  is->file = in[0]->file;
  is->alive = true;
  merged->link_data = is;
  return is;
}

uint64_t eh_frame_hdr_size(void) { return 12 + 8 * nfdes; }

static int cmp_entry(const void *a, const void *b) {
  int32_t x = (int32_t)get32(a), y = (int32_t)get32(b);
  return x < y ? -1 : x > y;
}

// The encoding of the addresses in the FDEs of a CIE.
static uint8_t fde_encoding(const uint8_t *cie) {
  const uint8_t *p = cie + 9;
  const char *aug = (const char *)p;
  if (*aug != 'z')
    return 0;
  p += strlen(aug) + 1;
  if (cie[8] >= 4)
    p += 2;
  for (int i = 0; i < 4; i++)   // alignment factors, return address, length of the data
    while (*p++ & 0x80)
      ;
  for (aug++; *aug && *aug != 'R'; aug++)
    if (*aug == 'P') {
      uint8_t enc = *p++ & 7;
      p += enc == 2 ? 2 : enc == 3 ? 4 : 8;
    } else if (*aug == 'L') {
      p++;
    }
  return *aug ? *p : 0;
}

// Writes .eh_frame_hdr: a table of the functions and their FDEs, sorted.
// eh is the finished .eh_frame of the given size.
void eh_frame_hdr_write(uint8_t *hdr, uint64_t hdr_addr, const uint8_t *eh, uint64_t eh_addr,
                        uint64_t size) {
  static const uint8_t encodings[4] = {1, 0x1b, 0x03, 0x3b};   // version, .eh_frame, count, table
  memcpy(hdr, encodings, 4);
  put32(hdr + 4, (uint32_t)(eh_addr - (hdr_addr + 4)));
  put32(hdr + 8, (uint32_t)nfdes);
  uint8_t *e = hdr + 12;
  for (uint64_t at = 0; at + 4 < size; at += 4 + get32(eh + at)) {
    uint32_t id = get32(eh + at + 4);
    if (id == 0)
      continue;
    uint8_t enc = fde_encoding(eh + at + 4 - id);
    const uint8_t *p = eh + at + 8;
    uint64_t f = (enc & 7) == 3 ? (enc & 8 ? (uint64_t)(int64_t)(int32_t)get32(p) : get32(p)) : get64(p);
    if ((enc & 0x70) == 0x10)
      f += eh_addr + at + 8;
    put32(e, (uint32_t)(f - hdr_addr));
    put32(e + 4, (uint32_t)(eh_addr + at - hdr_addr));
    e += 8;
  }
  qsort(hdr + 12, nfdes, 8, cmp_entry);
}
