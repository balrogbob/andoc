// link_icf.c - keeps one of functions that have the same code.
//
// Templates are often compiled to the same code for different types: what a
// vector of one kind of pointer does is what it does for any other. Functions
// that are alone in their section, as every inline and template function of C++
// is, are compared with everything that they refer to and with their entries in
// the unwind tables. Two functions that differ only in which of two equal
// functions they call are equal too.
//
// Different functions have different addresses in C and C++. So of a function
// whose address something uses, a jump to the kept one stays. A vtable does not
// count as such a use.
#include "link_priv.h"

#define MIN_JUMP_SIZE 32     // functions up to this size are not replaced by a jump

typedef struct {
  ISec *is;
  ISec *lsda;            // the section with its table of handlers, or NULL
  uint64_t lsda_off;
  EhRecord fde;
  int nfdes;
  bool fixed;            // must stay as it is
  bool address_used;
  uint64_t key;          // hash of what does not depend on other functions
  int cls, next_cls;     // functions of different classes differ
  ObjSymbol *start;      // a local symbol for the start of its section
} Func;

static Func *funcs;
static int nfuncs;

static Func *func_of(ISec *is) { return is && is->func > 0 ? &funcs[is->func - 1] : NULL; }

static ISec *def_isec(Sym *y) { return y->def && y->def->sec ? y->def->sec->link_data : NULL; }

static bool is_call(int type) {
  return is_arm ? type == R_AARCH64_CALL26 || type == R_AARCH64_JUMP26 : type == R_X86_64_PLT32;
}

static uint64_t mix(uint64_t h, uint64_t v) {
  h = (h ^ v) * 0x9E3779B97F4A7C15ULL;
  return h ^ h >> 29;
}

static uint64_t mix_bytes(uint64_t h, const uint8_t *p, size_t n) {
  for (; n >= 8; p += 8, n -= 8) {
    uint64_t v;
    memcpy(&v, p, 8);
    h = mix(h, v);
  }
  uint64_t v = n;
  for (size_t i = 0; i < n; i++)
    v = v << 8 | p[i];
  return mix(h, v);
}

// What a symbol stands for, for all uses: a function that may be equal to
// others, or something that has an identity.
typedef struct { Func *f; void *id; uint64_t value; } Meaning;

static Meaning meaning_of(LFile *file, ObjSymbol *s) {
  Sym *y = bind_symbol(file, s);
  if (y->preempt || !y->def)
    return (Meaning){NULL, y, 0};
  if (y->def->is_abs)
    return (Meaning){NULL, NULL, y->def->value};
  ISec *is = def_isec(y);
  return (Meaning){func_of(is), is, y->def->value};
}

static uint64_t hash_section(uint64_t h, ISec *is) {
  ObjSection *s = is->sec;
  h = mix_bytes(h, s->data.data, s->data.len);
  for (int k = 0; k < s->nrelocs; k++) {
    ObjReloc *r = &s->relocs[k];
    h = mix(mix(mix(h, r->offset), (uint64_t)r->type), (uint64_t)r->addend);
    if (!r->sym)
      continue;
    Meaning t = meaning_of(is->file, r->sym);
    h = mix(h, t.value);
    if (!t.f)
      h = mix(h, (uintptr_t)t.id);
  }
  return h;
}

static bool same_meaning(LFile *fa, ObjSymbol *a, LFile *fb, ObjSymbol *b) {
  if (!a || !b)
    return a == b;
  Meaning x = meaning_of(fa, a), y = meaning_of(fb, b);
  if (x.value != y.value)
    return false;
  return x.f && y.f ? x.f->cls == y.f->cls : !x.f && !y.f && x.id == y.id;
}

static bool same_section(ISec *a, ISec *b) {
  ObjSection *s = a->sec, *t = b->sec;
  if (s->data.len != t->data.len || s->nrelocs != t->nrelocs || s->align != t->align || s->flags != t->flags ||
      memcmp(s->data.data, t->data.data, s->data.len))
    return false;
  for (int k = 0; k < s->nrelocs; k++) {
    ObjReloc *p = &s->relocs[k], *q = &t->relocs[k];
    if (p->offset != q->offset || p->type != q->type || p->addend != q->addend ||
        !same_meaning(a->file, p->sym, b->file, q->sym))
      return false;
  }
  return true;
}

static bool same_func(Func *a, Func *b) {
  if (a->key != b->key || a->nfdes != b->nfdes || !same_section(a->is, b->is))
    return false;
  if (!a->nfdes)
    return true;
  EhRecord *x = &a->fde, *y = &b->fde;
  if (x->len != y->len || memcmp(x->rec + 8, y->rec + 8, x->len - 8) || x->cie_len != y->cie_len ||
      memcmp(x->cie, y->cie, x->cie_len) ||
      !same_meaning(a->is->file, x->personality, b->is->file, y->personality))
    return false;
  return a->lsda ? b->lsda && a->lsda_off == b->lsda_off && same_section(a->lsda, b->lsda) : !b->lsda;
}

static void add_record(ISec *is, EhRecord *r) {
  Func *f = func_of(is);
  if (!f)
    return;
  f->fde = *r;
  f->nfdes++;
  f->lsda = r->lsda && r->lsda->sec ? r->lsda->sec->link_data : NULL;
  f->lsda_off = r->lsda ? r->lsda->value + (uint64_t)r->lsda_addend : 0;
  if (f->nfdes > 1 || r->func->type != ST_SECTION || (r->lsda && !f->lsda))
    f->fixed = true;
  if (f->lsda && f->lsda->func)      // shared with another one
    f->fixed = funcs[-f->lsda->func - 1].fixed = true;
  else if (f->lsda)
    f->lsda->func = -is->func;
}

static bool is_vtable(const char *name) {
  const char *p = strstr(name, "._ZT");
  return p && (p[4] == 'V' || p[4] == 'C');
}

static int by_key(const void *a, const void *b) {
  const Func *x = &funcs[*(const int *)a], *y = &funcs[*(const int *)b];
  if (x->cls != y->cls)
    return x->cls < y->cls ? -1 : 1;
  if (x->key != y->key)
    return x->key < y->key ? -1 : 1;
  return *(const int *)a - *(const int *)b;
}

// The jump that is left of a function.
static void make_jump(Func *f, Func *to) {
  ObjSection *s = xcalloc(1, sizeof(ObjSection)), *old = f->is->sec;
  *s = (ObjSection){.name = old->name, .kind = SEC_PROGBITS, .flags = old->flags, .align = is_arm ? 4 : 8,
                    .link_data = f->is};
  if (is_arm) {
    buf_u32(&s->data, 0x14000000);           // b
    obj_reloc(s, 0, R_AARCH64_JUMP26, to->start, 0);
  } else {
    buf_u8(&s->data, 0xE9);                  // jmp
    buf_u32(&s->data, 0);
    obj_reloc(s, 1, R_X86_64_PLT32, to->start, -4);
  }
  f->is->sec = s;
  for (int i = 0; i < f->is->file->obj->nsecs; i++)
    if (f->is->file->obj->secs[i] == old)
      f->is->file->obj->secs[i] = s;
  f->is->is_jump = true;
}

void fold_functions(ISec **eh, int neh) {
  funcs = NULL;
  nfuncs = 0;
  int cap = 0;
  for (int i = 0; i < nisecs; i++) {
    ISec *is = isecs[i];
    ObjSection *s = is->sec;
    is->func = 0;
    if (!is->alive || !is->file || !is->file->obj || s->kind != SEC_PROGBITS || !(s->flags & SECF_EXEC) ||
        (s->flags & SECF_WRITE) || !s->data.len || !startswith(s->name, ".text."))
      continue;
    Func f = {.is = is, .fixed = true};
    VEC_PUSH(funcs, nfuncs, cap, f);
    is->func = nfuncs;
  }
  if (nfuncs < 2)
    return;

  // A section must hold one function, from its start.
  for (int i = 0; i < nfiles; i++)
    for (int k = 0; files[i]->obj && k < files[i]->obj->nsyms; k++) {
      ObjSymbol *s = files[i]->obj->syms[k];
      Func *f = s->sec ? func_of(s->sec->link_data) : NULL;
      if (f && s->type == ST_FUNC && !s->value)
        f->fixed = false;
    }
  for (int i = 0; i < nfiles; i++)
    for (int k = 0; files[i]->obj && k < files[i]->obj->nsyms; k++) {
      ObjSymbol *s = files[i]->obj->syms[k];
      Func *f = s->sec ? func_of(s->sec->link_data) : NULL;
      if (!f || s->type == ST_SECTION)
        continue;
      Sym *y = bind_symbol(files[i], s);
      if (s->value && (s->type == ST_FUNC || !y->local))
        f->fixed = true;
      if (y->exported)
        f->address_used = true;
    }
  for (int i = 0; i < nisecs; i++) {
    ISec *is = isecs[i];
    if (!is->alive || !is->file)
      continue;
    for (int k = 0; k < is->sec->nrelocs; k++) {
      ObjReloc *r = &is->sec->relocs[k];
      Func *f = r->sym && r->sym->sec ? func_of(r->sym->sec->link_data) : NULL;
      Sym *y = r->sym ? bind_symbol(is->file, r->sym) : NULL;
      if (!f && y)
        f = func_of(def_isec(y));
      if (!f || (f->is == is && r->sym->type != ST_FUNC))
        continue;
      if (r->sym->type == ST_SECTION || (y->def && y->def->value))
        f->fixed = true;          // a reference into it, such as that of a jump table
      else if (!is_call(r->type) && !is_vtable(is->sec->name))
        f->address_used = true;
    }
  }
  eh_frame_records(eh, neh, add_record);

  for (int i = 0; i < nfuncs; i++) {
    Func *f = &funcs[i];
    if (f->fixed)
      continue;
    f->key = hash_section(f->lsda ? hash_section(f->lsda_off, f->lsda) : 1, f->is);
    if (f->nfdes)
      f->key = mix_bytes(f->key, f->fde.rec + 8, f->fde.len - 8);
  }

  // Start from the classes of equal keys. Then take those apart whose functions
  // refer to different classes, until nothing changes.
  int *order = malloc(sizeof(int) * nfuncs), n = 0, ncls = 0;
  for (int i = 0; i < nfuncs; i++)
    if (!funcs[i].fixed)
      order[n++] = i;
    else
      funcs[i].cls = -1 - i;
  qsort(order, n, sizeof(int), by_key);
  for (int i = 0; i < n; i++)
    funcs[order[i]].cls = i && funcs[order[i]].key == funcs[order[i - 1]].key ? ncls : ++ncls;
  for (bool again = true; again;) {
    again = false;
    for (int i = 0, end; i < n; i = end) {
      Func *first = &funcs[order[i]];
      for (end = i; end < n && funcs[order[end]].cls == first->cls; end++)
        funcs[order[end]].next_cls = 0;
      // Those like the first one that has no new class yet get one together.
      int left = end - i, new_cls = first->cls;
      for (int k = i; k < end && left; k++) {
        Func *a = &funcs[order[k]];
        if (a->next_cls)
          continue;
        for (int j = k; j < end; j++) {
          Func *b = &funcs[order[j]];
          if (!b->next_cls && (j == k || same_func(a, b))) {
            b->next_cls = new_cls;
            left--;
          }
        }
        if (left) {
          again = true;
          new_cls = ++ncls;
        }
      }
    }
    for (int i = 0; i < n; i++)
      funcs[order[i]].cls = funcs[order[i]].next_cls;
    if (again)
      qsort(order, n, sizeof(int), by_key);
  }

  // The first one of each class stays.
  bool any = false;
  for (int i = 0, end; i < n; i = end) {
    Func *keep = &funcs[order[i]];
    for (end = i + 1; end < n && funcs[order[end]].cls == keep->cls; end++) {
      Func *f = &funcs[order[end]];
      if (f->address_used && f->is->sec->data.len <= MIN_JUMP_SIZE)
        continue;
      if (!keep->start) {
        keep->start = xcalloc(1, sizeof(ObjSymbol));
        *keep->start = (ObjSymbol){.name = "", .sec = keep->is->sec, .bind = SB_LOCAL, .type = ST_FUNC};
        bind_symbol(keep->is->file, keep->start);
      }
      f->start = keep->start;
      f->fixed = true;                       // from here on: folded
      any = true;
    }
  }
  if (!any) {
    free(order);
    return;
  }
  for (int i = 0; i < nisecs; i++)           // calls go to the one that stays
    for (int k = 0; isecs[i]->file && k < isecs[i]->sec->nrelocs; k++) {
      ObjReloc *r = &isecs[i]->sec->relocs[k];
      Sym *y = r->sym ? bind_symbol(isecs[i]->file, r->sym) : NULL;
      Func *f = y && !y->preempt ? func_of(def_isec(y)) : NULL;
      if (f && f->fixed && f->start && is_call(r->type))
        r->sym = f->start;
    }
  for (int i = 0; i < n; i++) {
    Func *f = &funcs[order[i]];
    if (!f->fixed || !f->start)
      continue;
    if (f->lsda)
      f->lsda->alive = false;
    ObjSection *old = f->is->sec, *to = f->start->sec;
    if (f->address_used) {
      Func keep = {.start = f->start};
      make_jump(f, &keep);
      to = f->is->sec;
    } else {
      f->is->alive = false;
    }
    ObjFile *o = f->is->file->obj;
    for (int k = 0; k < o->nsyms; k++)
      if (o->syms[k]->sec != old)
        continue;
      else if (o->syms[k]->type == ST_SECTION) {   // what its entry in .eh_frame names: goes with it
        if (!f->address_used)
          bind_symbol(f->is->file, o->syms[k])->def = NULL;
      } else {
        o->syms[k]->sec = to;
        if (f->address_used)
          o->syms[k]->size = to->data.len;
      }
  }
  free(order);
  int m = 0;
  for (int i = 0; i < nisecs; i++)
    if (isecs[i]->alive)
      isecs[m++] = isecs[i];
  nisecs = m;
}
