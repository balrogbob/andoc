// cxx_vtable.c - virtual tables, thunks and run-time type information as the
// Itanium C++ ABI lays them out.
//
// The virtual table group of a class M is computed for M as a complete object,
// or for M as the part at an offset of a larger class L (a construction
// vtable). All offsets here are those in L.
#include "cxx.h"
#include "cxx_parse.h"

// What a thunk adds to `this`, and to the pointer the function returns.
typedef struct {
  int64_t this_adj, this_vcall;   // this_vcall: vtable offset, 0 none
  int64_t ret_adj, ret_vbase;
  bool is_ret_ref;
} Adjust;

typedef enum { VE_NUM, VE_TYPEINFO, VE_FUNC, VE_UNUSED } EntryKind;

typedef struct {
  EntryKind kind;
  int64_t val;
  CxxFunc *fn;
  int dtor;                       // of a destructor: 1 whole object, 0 deleting
  Adjust adj;
  bool forced;                    // a thunk that only other classes need
} Entry;

typedef struct {
  CxxClass *cls;
  int64_t off;
  int index;
} AddressPoint;

typedef struct {
  CxxClass *cls;                  // NULL: a vcall offset
  CxxFunc *fn;
  int64_t val;
} OffsetEntry;

typedef struct {
  OffsetEntry *e;
  int n, cap;
  CxxClass **seen;
  int nseen, cap_seen;
} Offsets;

typedef struct VTableLayout {
  CxxClass *m, *l;
  int64_t at;                     // of m in l
  Entry *e;
  int n, cap;
  AddressPoint *points;
  int npoints, cap_points;
  CxxClass **primaries;           // virtual bases that share the vtable of another base
  int nprimaries, cap_primaries;
  CxxClass **vseen;
  int nvseen, cap_vseen;
  Obj *obj;
} VTableLayout;

static bool add_class(CxxClass ***v, int *n, int *cap, CxxClass *c) {
  for (int i = 0; i < *n; i++)
    if ((*v)[i] == c)
      return false;
  PUSH(*v, *n, *cap, c);
  return true;
}

static int64_t vbase_offset(CxxClass *l, CxxClass *vb) {
  for (int i = 0; i < l->nvbases; i++)
    if (l->vbases[i].cls == vb)
      return l->vbases[i].offset;
  return 0;
}

//
// Slots
//

// The adjustment from what fn returns to what a caller of `base` expects.
static bool return_adjust(CxxFunc *fn, CxxFunc *base, Adjust *a) {
  a->ret_adj = a->ret_vbase = 0;
  if (fn == base || fn->is_dtor)
    return false;
  Type *from = fn->ty->return_ty, *to = base->ty->return_ty;
  if (from->kind != TY_PTR || !is_class(from->base) || !is_class(to->base) || from->base->cls == to->base->cls)
    return false;
  CxxClass *c = from->base->cls;
  Base *path[32];
  bool ambiguous;
  int n = base_path(c, to->base->cls, path, 32, &ambiguous);
  for (int i = 0; i < n; i++) {
    if (path[i]->is_virtual) {
      a->ret_adj = 0;
      for (int k = 0; k < c->nvbases; k++)
        if (c->vbases[k].cls == path[i]->cls)
          a->ret_vbase = c->vbases[k].vcall;
    } else {
      a->ret_adj += path[i]->offset;
    }
  }
  a->is_ret_ref = is_ref(from);
  return a->ret_adj || a->ret_vbase;
}

static CxxFunc *declared_in(CxxClass *c, CxxFunc *fn) {
  if (fn->is_dtor)
    return find_dtor(c);
  for (Decl *d = declared_here(c->scope, fn->name); d && d->kind == D_FUNC; d = d->next)
    if (d->fn->cls == c && !d->target && same_signature(d->fn, fn))
      return d->fn;
  return NULL;
}

static void add_slot(CxxClass *c, CxxFunc *fn) {
  // A function of the primary base chain that it overrides has its slot.
  for (int i = 0; i < c->nvfuncs; i++) {
    CxxFunc *old = c->vfuncs[i];
    Adjust a;
    if (old->cls != c && same_signature(old, fn) && !return_adjust(fn, old, &a)) {
      fn->vindex = i;
      c->vfuncs[i] = fn;
      if (fn->is_dtor)
        c->vfuncs[i + 1] = fn;
      return;
    }
  }
  fn->vindex = c->nvfuncs;
  for (int i = 0; i < (fn->is_dtor ? 2 : 1); i++)
    PUSH(c->vfuncs, c->nvfuncs, c->cap_vfuncs, fn);
}

static void add_vbase_entries(Offsets *o, CxxClass *l, CxxClass *c, int64_t off) {
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (c->bases[i].is_virtual && add_class(&o->seen, &o->nseen, &o->cap_seen, b)) {
      OffsetEntry e = {.cls = b, .val = vbase_offset(l, b) - off};
      PUSH(o->e, o->n, o->cap, e);
    }
    add_vbase_entries(o, l, b, off);
  }
}

static bool find_overrider(CxxClass *c, int64_t at, CxxClass *l, CxxFunc *fn, CxxClass *b, int64_t off, CxxFunc **best,
                           int64_t *best_off);

// The offsets to the overriders of the virtual functions of virtual base c.
static void add_vcall_entries(Offsets *o, VTableLayout *v, CxxClass *c, int64_t off, int64_t vbase_off) {
  if (c->primary)
    add_vcall_entries(o, v, c->primary, off, vbase_off);
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *fn = c->funcs[i];
    if (!fn->is_virtual)
      continue;
    bool dup = false;
    for (int k = 0; k < o->n && !dup; k++)
      dup = o->e[k].fn && same_signature(o->e[k].fn, fn);
    if (dup)
      continue;
    OffsetEntry e = {.fn = fn};
    CxxFunc *f = NULL;
    int64_t at = 0;
    if (v && find_overrider(v->m, v->at, v->l, fn, c, off, &f, &at) && f)
      e.val = at - vbase_off;
    PUSH(o->e, o->n, o->cap, e);
  }
  for (int i = 0; i < c->nbases; i++)
    if (!c->bases[i].is_virtual && c->bases[i].cls != c->primary && c->bases[i].cls->is_dynamic)
      add_vcall_entries(o, v, c->bases[i].cls, off + c->bases[i].offset, vbase_off);
}

// What precedes a vtable's address point, nearest first.
static void add_offsets(Offsets *o, VTableLayout *v, CxxClass *l, CxxClass *c, int64_t off, bool is_virtual) {
  if (c->primary)
    add_offsets(o, v, l, c->primary, off, c->primary_virtual);
  add_vbase_entries(o, l, c, off);
  if (is_virtual)
    add_vcall_entries(o, v, c, off, off);
}

// Offset i of these, in bytes from the address point.
static int64_t offset_place(int i) {
  return -(int64_t)(3 + i) * ty_uintptr->size;
}

// Called for a class with its layout but without its implicit functions.
void assign_vtable_slots(CxxClass *c) {
  if (!c->is_dynamic)
    return;
  if (c->primary) {
    for (int i = 0; i < c->primary->nvfuncs; i++)
      PUSH(c->vfuncs, c->nvfuncs, c->cap_vfuncs, c->primary->vfuncs[i]);
  }
  for (int i = 0; i < c->nfuncs; i++)
    if (c->funcs[i]->is_virtual)
      add_slot(c, c->funcs[i]);
  if (c->nvbases) {
    Offsets o = {0};
    add_offsets(&o, NULL, c, c, 0, false);
    for (int i = 0; i < o.n; i++)
      for (int k = 0; k < c->nvbases; k++)
        if (o.e[i].cls == c->vbases[k].cls)
          c->vbases[k].vcall = offset_place(i);
    free(o.e);
    free(o.seen);
  }
}

// The implicit destructor and assignments, when they are virtual, come last.
void add_implicit_virtuals(CxxClass *c) {
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *fn = c->funcs[i];
    if (!fn->is_implicit || fn->is_ctor)
      continue;
    if (!fn->is_dtor)
      for (int b = 0; b < c->nbases; b++) {
        CxxClass *s = c->bases[b].cls;
        for (int k = 0; k < s->nvfuncs; k++)
          fn->is_virtual |= same_signature(s->vfuncs[k], fn);
      }
    if (fn->is_virtual)
      add_slot(c, fn);
  }
}

// The slot's function if it is still to be overridden, for find_abstract.
static bool has_pure(CxxClass *top, CxxClass *c, int64_t off) {
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *fn = c->funcs[i];
    if (!fn->is_pure)
      continue;
    CxxFunc *f = NULL;
    int64_t at = 0;
    find_overrider(top, 0, top, fn, c, off, &f, &at);
    if (!f || f->is_pure)
      return true;
  }
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (b->is_abstract && has_pure(top, b, c->bases[i].is_virtual ? vbase_offset(top, b) : off + c->bases[i].offset))
      return true;
  }
  return false;
}

void find_abstract(CxxClass *c) {
  c->is_abstract = c->is_dynamic && has_pure(c, c, 0);
}

//
// Final overriders
//

// Whether the class c at offset `at` of l has or is the base b at offset off.
static bool contains(CxxClass *c, int64_t at, CxxClass *l, CxxClass *b, int64_t off) {
  if (c == b)
    return at == off;
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *s = c->bases[i].cls;
    if (derived_from(s, b) && contains(s, c->bases[i].is_virtual ? vbase_offset(l, s) : at + c->bases[i].offset, l, b, off))
      return true;
  }
  return false;
}

// Finds what overrides fn, a function of the base b at offset off, in the
// class c at offset `at`. Returns whether c has that base.
static bool find_overrider(CxxClass *c, int64_t at, CxxClass *l, CxxFunc *fn, CxxClass *b, int64_t off, CxxFunc **best,
                           int64_t *best_off) {
  if (!contains(c, at, l, b, off))
    return false;
  CxxFunc *own = declared_in(c, fn);
  if (own) {
    if (!*best || (*best != own && derived_from(c, (*best)->cls))) {
      *best = own;
      *best_off = at;
    }
    return true;
  }
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *s = c->bases[i].cls;
    if (s->is_dynamic && derived_from(s, b))
      find_overrider(s, c->bases[i].is_virtual ? vbase_offset(l, s) : at + c->bases[i].offset, l, fn, b, off, best, best_off);
  }
  return true;
}

//
// The virtual table group
//

// The base that the path from class c at `from` to class b at `to` passes
// last through virtual inheritance, or NULL.
static CxxClass *last_vbase(CxxClass *c, int64_t from, CxxClass *l, CxxClass *b, int64_t to, CxxClass *via) {
  if (c == b)
    return from == to ? via : NULL;
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *s = c->bases[i].cls;
    if (!derived_from(s, b))
      continue;
    bool v = c->bases[i].is_virtual;
    int64_t at = v ? vbase_offset(l, s) : from + c->bases[i].offset;
    if (!contains(s, at, l, b, to))
      continue;
    return last_vbase(s, at, l, b, to, v ? s : via);
  }
  return NULL;
}

static int64_t vcall_place(CxxClass *vb, CxxFunc *fn) {
  Offsets o = {0};
  add_offsets(&o, NULL, vb, vb, 0, true);
  int64_t r = 0;
  for (int i = 0; i < o.n && !r; i++)
    if (o.e[i].fn && same_signature(o.e[i].fn, fn))
      r = offset_place(i);
  free(o.e);
  free(o.seen);
  return r;
}

static void add_entry(VTableLayout *v, Entry e) {
  PUSH(v->e, v->n, v->cap, e);
}

// Where in the vtable's primary chain, which starts with c at off, the class b
// is really located: it can be elsewhere in a construction vtable.
static int64_t chain_place(VTableLayout *v, CxxClass *c, int64_t off, CxxClass *b) {
  for (; c && c != b; c = c->primary)
    if (c->primary_virtual)
      off = vbase_offset(v->l, c->primary);
  return off;
}

static void add_functions(VTableLayout *v, CxxClass *c, int64_t off) {
  for (int i = 0; i < c->nvfuncs; i++) {
    CxxFunc *fn = c->vfuncs[i];
    Entry e = {.kind = VE_FUNC};
    int64_t place = chain_place(v, c, off, fn->cls), at = 0;
    CxxFunc *f = NULL;
    if (place != off || !find_overrider(v->m, v->at, v->l, fn, fn->cls, place, &f, &at) || !f) {
      add_entry(v, (Entry){.kind = VE_UNUSED});
      continue;
    }
    e.fn = f;
    e.dtor = f->is_dtor ? !(i > 0 && c->vfuncs[i - 1] == fn) : 0;
    if (!f->is_pure || f->is_defined) {
      bool ret = return_adjust(f, fn, &e.adj);
      if (at != off || ret || f->cls != fn->cls) {
        CxxClass *vb = last_vbase(f->cls, at, v->l, fn->cls, off, NULL);
        if (vb) {
          e.adj.this_adj = vbase_offset(v->l, vb) - off;
          e.adj.this_vcall = vcall_place(vb, fn);
          e.forced = at == off && !ret;
        } else {
          e.adj.this_adj = at - off;
        }
      } else if (f->cls == c) {
        // It may override a function of a virtual base at the same place.
        CxxClass *vb = NULL;
        for (CxxClass *p = c; p->primary && !e.forced; p = p->primary) {
          if (p->primary_virtual)
            vb = p->primary;
          e.adj.this_vcall = vb ? vcall_place(vb, f) : 0;
          e.forced = e.adj.this_vcall != 0;
        }
      }
    }
    add_entry(v, e);
  }
}

static void add_vtable(VTableLayout *v, CxxClass *c, int64_t off, bool morally_virtual, bool is_virtual);

static void add_secondary(VTableLayout *v, CxxClass *c, int64_t off, bool morally_virtual) {
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (c->bases[i].is_virtual || !b->is_dynamic)
      continue;
    if (v->m != v->l && !morally_virtual && !b->nvbases)
      continue;
    if (b == c->primary && !c->primary_virtual)
      add_secondary(v, b, off, morally_virtual);
    else
      add_vtable(v, b, off + c->bases[i].offset, morally_virtual, false);
  }
}

static void add_vtable(VTableLayout *v, CxxClass *c, int64_t off, bool morally_virtual, bool is_virtual) {
  Offsets o = {0};
  add_offsets(&o, v, v->l, c, off, is_virtual);
  for (int i = o.n - 1; i >= 0; i--)
    add_entry(v, (Entry){.kind = VE_NUM, .val = o.e[i].val});
  free(o.e);
  free(o.seen);
  add_entry(v, (Entry){.kind = VE_NUM, .val = v->at - off});
  add_entry(v, (Entry){.kind = VE_TYPEINFO});
  for (CxxClass *p = c; p; p = p->primary) {
    AddressPoint a = {p, off, v->n};
    PUSH(v->points, v->npoints, v->cap_points, a);
    if (p->primary_virtual && vbase_offset(v->l, p->primary) != off)
      break;
  }
  add_functions(v, c, off);
  add_secondary(v, c, off, morally_virtual);
}

static void find_primaries(VTableLayout *v, CxxClass *c, int64_t off, VTableLayout *seen) {
  if (c->primary_virtual && vbase_offset(v->l, c->primary) == off)
    add_class(&v->primaries, &v->nprimaries, &v->cap_primaries, c->primary);
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (!b->nvbases)
      continue;
    if (!c->bases[i].is_virtual)
      find_primaries(v, b, off + c->bases[i].offset, seen);
    else if (add_class(&seen->vseen, &seen->nvseen, &seen->cap_vseen, b))
      find_primaries(v, b, vbase_offset(v->l, b), seen);
  }
}

static void add_vbase_vtables(VTableLayout *v, CxxClass *c) {
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (c->bases[i].is_virtual && b->is_dynamic) {
      bool shared = false;
      for (int k = 0; k < v->nprimaries; k++)
        shared |= v->primaries[k] == b;
      if (!shared && add_class(&v->vseen, &v->nvseen, &v->cap_vseen, b))
        add_vtable(v, b, vbase_offset(v->l, b), true, true);
    }
    if (b->nvbases)
      add_vbase_vtables(v, b);
  }
}

static VTableLayout *make_vtable(CxxClass *m, int64_t at, CxxClass *l) {
  VTableLayout *v = xcalloc(1, sizeof(VTableLayout));
  v->m = m;
  v->l = l;
  v->at = at;
  VTableLayout seen = {0};
  find_primaries(v, m, at, &seen);
  free(seen.vseen);
  add_vtable(v, m, at, false, false);
  add_vbase_vtables(v, m);
  return v;
}

static VTableLayout *layout_of(CxxClass *c) {
  if (!c->vlayout)
    c->vlayout = make_vtable(c, 0, c);
  return c->vlayout;
}

static int address_point(VTableLayout *v, CxxClass *c, int64_t off) {
  for (int i = 0; i < v->npoints; i++)
    if (v->points[i].cls == c && v->points[i].off == off)
      return v->points[i].index;
  return 2;
}

//
// Static data
//

typedef struct {
  Obj *o;
  int64_t cap;
  int64_t len;
  Relocation **tail;
} Data;

static void put_word(Data *d, int64_t val, int size) {
  if (d->len + size > d->cap) {
    d->cap = MAX(d->cap * 2, 64);
    d->o->init_data = realloc(d->o->init_data, d->cap);
  }
  memcpy(d->o->init_data + d->len, &val, size);
  d->len += size;
}

static void put_ref(Data *d, Obj *to, int64_t addend) {
  Relocation *r = xcalloc(1, sizeof(Relocation));
  r->offset = d->len;
  r->label = &to->name;
  r->addend = addend;
  *d->tail = r;
  d->tail = &r->next;
  strarray_push(&d->o->refs, to->name);
  put_word(d, 0, ty_uintptr->size);
}

static void finish_data(Data *d, bool internal, bool weak) {
  Obj *o = d->o;
  o->ty = array_of(cv_type(ty_uintptr, true, false), d->len / ty_uintptr->size);
  if (d->len % ty_uintptr->size)
    o->ty = array_of(cv_type(ty_char, true, false), d->len);
  o->align = MAX(o->align, ty_uintptr->align);
  o->is_definition = true;
  o->is_extern = false;
  o->is_static = internal;
  o->is_weak = weak && !internal;
}

static Data begin_data(Obj *o) {
  Data d = {.o = o, .tail = &o->rel};
  return d;
}

// A table or name of the class c, or of a type that is none.
static Obj *data_obj(char *name, CxxClass *c, Token *tok) {
  Obj *o = find_global_obj(name);
  if (o)
    return o;
  o = new_obj(name, ty_uintptr, tok);
  o->is_extern = true;
  int vis = c ? c->visibility : 0;
  if (vis == 2 || (!vis && opt_visibility_hidden))
    o->is_hidden = true;
  add_global(o);
  return o;
}

//
// Thunks
//

static Node *plus(Node *p, Node *off, Token *tok) {
  Node *n = new_node(ND_ADD, tok);
  n->lhs = p;
  n->rhs = off;
  n->ty = p->ty;
  return n;
}

// p + adj, and what the vtable of the object there has at `slot`.
static Node *adjust_pointer(Obj *p, int64_t adj, int64_t slot, bool slot_first, Token *tok) {
  Node *v = set_cat(var_node(p, tok), CAT_PRVALUE);
  if (adj && !slot_first)
    v = plus(v, num(adj, ty_intptr, tok), tok);
  if (slot) {
    Node *pre = NULL;
    Obj *q = plain_temp(p->ty, tok);
    pre = assign_node(var_node(q, tok), v);
    Node *vptr = load(deref(retype(set_cat(var_node(q, tok), CAT_PRVALUE), pointer_to(pointer_to(ty_char))), tok));
    Node *at = load(deref(retype(plus(vptr, num(slot, ty_intptr, tok), tok), pointer_to(ty_intptr)), tok));
    v = comma(pre, plus(set_cat(var_node(q, tok), CAT_PRVALUE), at, tok));
  }
  if (adj && slot_first)
    v = plus(v, num(adj, ty_intptr, tok), tok);
  return v;
}

typedef struct {
  Obj *o, *target;
  Adjust adj;
} VariadicThunk;

static VariadicThunk *variadic;
static int nvariadic, cap_variadic;

static bool needs_thunk(Adjust *a) {
  return a->this_adj || a->this_vcall || a->ret_adj || a->ret_vbase;
}

// The arguments of a variadic function cannot be passed on by a call: its thunk
// changes the register with `this` and jumps.
static void variadic_thunk(Obj *o, Obj *to, Adjust *a) {
  bool arm = target.arch == ARCH_ARM64;
  char *self = to->ty->is_sret && !arm ? "%rsi" : "%rdi";
  char *s = o->is_static ? "" : format("%s %s\n", o->is_weak ? ".weak" : ".globl", o->name);
  if (o->is_hidden)
    s = format("%s.hidden %s\n", s, o->name);
  s = format(".pushsection .text\n.p2align 2\n%s.type %s, %%function\n%s:\n", s, o->name, o->name);
  int64_t adj = a->this_adj, slot = a->this_vcall;
  if (arm) {
    if (adj)
      s = format("%sldr x16, =%lld\nadd x0, x0, x16\n", s, (long long)adj);
    if (slot)
      s = format("%sldr x16, [x0]\nldr x17, =%lld\nldr x16, [x16, x17]\nadd x0, x0, x16\n", s, (long long)slot);
    s = format("%sb %s\n.ltorg\n", s, to->name);
  } else {
    if (adj)
      s = format("%saddq $%lld, %s\n", s, (long long)adj, self);
    if (slot)
      s = format("%smovq (%s), %%r10\naddq %lld(%%r10), %s\n", s, self, (long long)slot, self);
    s = format("%sjmp %s%s\n", s, to->name, to->is_static ? "" : "@PLT");
  }
  s = format("%s.size %s, .-%s\n.popsection\n", s, o->name, o->name);
  add_top_level_asm(s, o->tok);
  to->is_used_attr = true;
}

// When it is known which of them other files need.
void finish_thunks(void) {
  for (int i = 0; i < nvariadic; i++)
    variadic_thunk(variadic[i].o, variadic[i].target, &variadic[i].adj);
}

// The function that adjusts and calls fn.
static Obj *thunk(CxxFunc *fn, Obj *target, Adjust *a) {
  char *to = fn->is_dtor && target == func_obj(fn) ? mangle_function(fn, "D1") : target->name;
  char *name = mangle_thunk(to, a->this_adj, a->this_vcall, a->ret_adj || a->ret_vbase, a->ret_adj, a->ret_vbase);
  Obj *o = find_global_obj(name);
  if (o && o->is_definition)
    return o;
  for (int i = 0; i < nvariadic; i++)
    if (variadic[i].o == o)
      return o;
  Token *tok = fn->tok;
  if (fn->ty->is_variadic && (a->ret_adj || a->ret_vbase))
    error_tok(tok, "a variadic virtual function cannot have a covariant result that needs an adjustment");
  if (!o) {
    o = new_obj(name, target->ty, tok);
    add_global(o);
  }
  o->is_function = o->is_definition = true;
  o->is_static = fn->is_internal;
  o->is_weak = o->is_inline = !fn->is_internal;
  o->is_hidden = target->is_hidden;
  if (fn->ty->is_variadic) {
    o->is_definition = false;
    o->is_extern = true;
    PUSH(variadic, nvariadic, cap_variadic, ((VariadicThunk){o, target, *a}));
    return o;
  }
  SavedState saved;
  save_state(&saved);
  cx.temps = NULL;
  cx.cleanups = NULL;
  cx.uneval = cx.cond = 0;
  cur_fn = cur_ref_owner = o;
  int n = 0;
  for (Type *p = target->ty->params; p; p = p->next)
    n++;
  Obj **ps = xcalloc(n, sizeof(Obj *));
  Type **ts = xcalloc(n, sizeof(Type *));
  int k = 0;
  for (Type *p = target->ty->params; p; p = p->next)
    ts[k++] = p;
  for (int i = n - 1; i >= 0; i--)
    ps[i] = new_lvar("", ts[i], tok);
  o->params = o->locals;
  Node **args = xcalloc(n, sizeof(Node *));
  int self = target->ty->is_sret;
  for (int i = 0; i < n; i++)
    args[i] = i == self ? adjust_pointer(ps[i], a->this_adj, a->this_vcall, false, tok)
                        : set_cat(var_node(ps[i], tok), CAT_PRVALUE);
  Type *ret = target->ty->return_ty;
  Node *c = raw_call(fn_ref(target, tok), ret, args, n, tok);
  Node *block = new_block(NULL, tok);
  Node **tail = &block->body;
  if (ret->kind == TY_VOID) {
    push_stmt(&tail, expr_stmt(c, tok));
  } else {
    if (a->ret_adj || a->ret_vbase) {
      Obj *r = plain_temp(ret, tok);
      push_stmt(&tail, expr_stmt(assign_node(var_node(r, tok), c), tok));
      c = adjust_pointer(r, a->ret_adj, a->ret_vbase, true, tok);
      if (!a->is_ret_ref) {
        Node *sel = new_node(ND_COND, tok);
        nxw(sel)->cond = arith(T_NE, set_cat(var_node(r, tok), CAT_PRVALUE), num(0, ret, tok), tok);
        nxw(sel)->then = c;
        nxw(sel)->els = num(0, ret, tok);
        sel->ty = ret;
        c = sel;
      }
    }
    Node *r = new_node(ND_RETURN, tok);
    r->lhs = c;
    push_stmt(&tail, r);
  }
  o->body = block;
  restore_state(&saved);
  return o;
}

//
// Emission
//

static VTableLayout **pending;
static int npending, cap_pending;
static CxxClass **classes;          // dynamic classes whose vtable is used
static int nclasses, cap_classes;

static void emit_group(VTableLayout *v, bool internal, bool weak) {
  Token *tok = v->m->tok;
  Data d = begin_data(v->obj);
  Obj *ti = typeinfo_of(v->m->ty, tok);
  for (int i = 0; i < v->n; i++) {
    Entry *e = &v->e[i];
    CxxFunc *fn = e->fn;
    if (e->kind == VE_TYPEINFO) {
      put_ref(&d, ti, 0);
    } else if (e->kind != VE_FUNC) {
      put_word(&d, e->val, ty_uintptr->size);
    } else if (fn->is_pure && !fn->is_dtor) {
      put_ref(&d, runtime_fn("__cxa_pure_virtual", ty_void, 0), 0);
    } else if (fn->is_deleted) {
      put_ref(&d, runtime_fn("__cxa_deleted_virtual", ty_void, 0), 0);
    } else {
      later(fn);
      Obj *o = fn->is_dtor ? dtor_obj(fn, e->dtor) : func_obj(fn);
      if (needs_thunk(&e->adj) && !e->forced)
        o = thunk(fn, o, &e->adj);
      put_ref(&d, o, 0);
    }
  }
  finish_data(&d, internal, weak);
}

// The first virtual function that is neither pure nor inline: the file that
// defines it has the vtable.
static CxxFunc *key_function(CxxClass *c) {
  if (c->in_template)
    return NULL;
  for (int i = 0; i < c->nfuncs; i++) {
    CxxFunc *f = c->funcs[i];
    if (f->is_virtual && !f->is_pure && !f->is_inline && !f->is_implicit && !f->is_deleted)
      return f;
  }
  return NULL;
}

static bool vtable_is_elsewhere(CxxClass *c) {
  if (c->is_extern_inst)
    return true;
  CxxFunc *key = key_function(c);
  return key && !key->is_defined && !c->is_internal;
}

Obj *vtable_of(CxxClass *c) {
  if (!c->vtable) {
    c->vtable = data_obj(mangle_special("_ZTV", c->ty), c, c->tok);
    c->vtable->is_static = c->is_internal;
    layout_of(c)->obj = c->vtable;
    PUSH(classes, nclasses, cap_classes, c);
  }
  return c->vtable;
}

CxxClass *vtable_class(Obj *o) {
  if (!startswith(o->name, "_ZTV"))
    return NULL;
  for (int i = 0; i < nclasses; i++)
    if (classes[i]->vtable == o)
      return classes[i];
  return NULL;
}

// What the vtable of c has at byte `at`: an address or a number.
bool vtable_entry(CxxClass *c, int64_t at, Obj **to, int64_t *val) {
  VTableLayout *v = layout_of(c);
  int64_t i = at / ty_uintptr->size;
  *to = NULL;
  if (at < 0 || i >= v->n)
    return false;
  Entry *e = &v->e[i];
  if (e->kind == VE_TYPEINFO) {
    *to = typeinfo_of(c->ty, c->tok);
  } else if (e->kind != VE_FUNC) {
    *val = e->val;
  } else if (e->fn->is_pure && !e->fn->is_dtor) {
    *to = runtime_fn("__cxa_pure_virtual", ty_void, 0);
  } else {
    *to = e->fn->is_dtor ? dtor_obj(e->fn, e->dtor) : func_obj(e->fn);
    if (needs_thunk(&e->adj) && !e->forced) {
      ensure_body(e->fn);
      *to = thunk(e->fn, *to, &e->adj);
    }
  }
  return true;
}

typedef struct {
  Obj *from, *to;                 // type_info objects
  int64_t at;                     // where the operand is in the whole object
  int64_t found[2];               // the objects of the type `to`
  int nfound;
  int64_t down;                   // the one that the operand is a base of
  int ndown;
  bool is_public;                 // the operand is a public base of the whole object
} CastSearch;

static void search_cast(CastSearch *s, CxxClass *c, int64_t off, bool is_public, int64_t in) {
  Obj *ti = typeinfo_of(c->ty, c->tok);
  if (ti == s->to) {
    if (is_public && s->nfound < 2)
      s->found[s->nfound++] = off;
    in = off;
  }
  if (ti == s->from && off == s->at) {
    s->is_public |= is_public;
    if (in >= 0) {
      s->down = in;
      s->ndown++;
    }
  }
  for (int i = 0; i < c->nbases; i++) {
    bool open = c->bases[i].access == AC_PUBLIC;
    search_cast(s, c->bases[i].cls, off + c->bases[i].offset, is_public && open, open ? in : -1);
  }
}

// dynamic_cast without virtual bases, as __dynamic_cast does it.
bool find_dynamic_cast(CxxClass *whole, int64_t at, Obj *from, Obj *to, int64_t *out) {
  CastSearch s = {.from = from, .to = to, .at = at};
  search_cast(&s, whole, 0, true, -1);
  if (s.ndown != 1 && !(s.nfound == 1 && s.is_public))
    return false;
  *out = s.ndown == 1 ? s.down : s.found[0];
  return true;
}

// A virtual function's body was defined in this file.
void virtual_defined(CxxFunc *fn) {
  CxxClass *c = fn->cls;
  if (fn == key_function(c))
    vtable_of(c);
  if (fn->is_inline)
    return;
  // Other files may refer to its thunks.
  VTableLayout *v = layout_of(c);
  for (int i = 0; i < v->n; i++)
    if (v->e[i].kind == VE_FUNC && v->e[i].fn == fn && needs_thunk(&v->e[i].adj)) {
      Obj *t = thunk(fn, fn->is_dtor ? dtor_obj(fn, v->e[i].dtor) : func_obj(fn), &v->e[i].adj);
      t->is_inline = t->is_weak = false;
    }
}

static void emit_vtt(CxxClass *c, bool internal, bool weak);

// Emits the vtables that were asked for and belong in this file; false if
// there were none.
bool emit_pending_vtables(void) {
  static int done_classes, done_groups;
  bool any = false;
  while (done_classes < nclasses || done_groups < npending) {
    if (done_groups < npending) {
      VTableLayout *v = pending[done_groups++];
      emit_group(v, v->l->is_internal, true);
      any = true;
      continue;
    }
    CxxClass *c = classes[done_classes++];
    if (vtable_is_elsewhere(c))
      continue;
    bool weak = !key_function(c);
    emit_group(layout_of(c), c->is_internal, weak);
    if (c->nvbases)
      emit_vtt(c, c->is_internal, weak);
    any = true;
  }
  return any;
}

//
// VTT: the vtable pointers for constructing the parts of a class with virtual
// bases
//

typedef struct {
  CxxClass *cls;
  int64_t off;
  VTableLayout *v;              // NULL: only counting
  int index;
  bool is_sub;                  // the first of a sub-VTT
} VttEntry;

typedef struct {
  CxxClass *top;
  VttEntry *e;
  int n, cap;
  int own;                      // the entries from here on (and the first) are for the class itself
  bool tables;                  // make the construction vtables
  CxxClass **seen;
  int nseen, cap_seen;
} Vtt;

static void vtt_pointer(Vtt *t, VTableLayout *v, CxxClass *c, int64_t off, bool is_sub) {
  VttEntry e = {c, off, v, v ? address_point(v, c, off) : 0, is_sub};
  PUSH(t->e, t->n, t->cap, e);
}

typedef struct {
  CxxClass **v;
  int n, cap;
} Seen;

// The vptrs of the parts of c that its constructor cannot know the vtables of.
static void vtt_secondary(Vtt *t, VTableLayout *v, CxxClass *c, int64_t off, bool morally_virtual, Seen *seen) {
  if (!c->nvbases && !morally_virtual)
    return;
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (!b->is_dynamic)
      continue;
    bool virt = c->bases[i].is_virtual;
    if (virt && !add_class(&seen->v, &seen->n, &seen->cap, b))
      continue;
    int64_t at = virt ? vbase_offset(t->top, b) : off + c->bases[i].offset;
    bool primary = !virt && !c->primary_virtual && c->primary == b;
    if (!primary && (b->nvbases || virt || morally_virtual))
      vtt_pointer(t, v, b, at, false);
    vtt_secondary(t, v, b, at, morally_virtual || virt, seen);
  }
}

static void vtt_layout(Vtt *t, CxxClass *c, int64_t off) {
  if (!c->nvbases)
    return;
  VTableLayout *v = NULL;
  if (t->tables) {
    if (c == t->top) {
      v = layout_of(c);
    } else {
      v = make_vtable(c, off, t->top);
      v->obj = data_obj(mangle_ctor_vtable(t->top, off, c), t->top, c->tok);
      v->obj->is_hidden = true;        // only the table that is made here refers to it
      PUSH(pending, npending, cap_pending, v);
    }
  }
  vtt_pointer(t, v, c, off, true);
  for (int i = 0; i < c->nbases; i++)
    if (!c->bases[i].is_virtual)
      vtt_layout(t, c->bases[i].cls, off + c->bases[i].offset);
  Seen seen = {0};
  t->own = t->n;
  vtt_secondary(t, v, c, off, false, &seen);
  free(seen.v);
}

static void vtt_virtual(Vtt *t, CxxClass *c) {
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (c->bases[i].is_virtual && add_class(&t->seen, &t->nseen, &t->cap_seen, b))
      vtt_layout(t, b, vbase_offset(t->top, b));
    if (b->nvbases)
      vtt_virtual(t, b);
  }
}

static Vtt make_vtt(CxxClass *c, bool tables) {
  Vtt t = {.top = c, .tables = tables};
  vtt_layout(&t, c, 0);
  vtt_virtual(&t, c);
  return t;
}

static void emit_vtt(CxxClass *c, bool internal, bool weak) {
  vtt_of(c);
  Vtt t = make_vtt(c, true);
  Data d = begin_data(c->vtt);
  for (int i = 0; i < t.n; i++)
    put_ref(&d, t.e[i].v->obj, (int64_t)t.e[i].index * ty_uintptr->size);
  finish_data(&d, internal, weak);
  free(t.e);
  free(t.seen);
}

Obj *vtt_of(CxxClass *c) {
  if (!c->vtt) {
    vtable_of(c);
    c->vtt = data_obj(mangle_special("_ZTT", c->ty), c, c->tok);
    c->vtt->is_static = c->is_internal;
  }
  return c->vtt;
}

// The position in c's VTT of the sub-VTT for the base b at offset off.
static int sub_vtt(CxxClass *c, CxxClass *b, int64_t off) {
  Vtt t = make_vtt(c, false);
  int r = 0;
  for (int i = 1; i < t.n; i++)
    if (t.e[i].is_sub && t.e[i].cls == b && t.e[i].off == off) {
      r = i;
      break;
    }
  free(t.e);
  free(t.seen);
  return r;
}

// The VTT argument for the constructor or destructor of a base of the class
// whose own one is being parsed.
Node *ctor_vtt_arg(CxxClass *base, Token *tok) {
  CxxClass *c = cx.this_cls;
  Type *ty = pointer_to(pointer_to(ty_void));
  if (c == base)                       // a delegating constructor
    return set_cat(var_node(cx.vtt, tok), CAT_PRVALUE);
  int64_t off = 0;
  for (int i = 0; i < c->nvbases; i++)
    if (c->vbases[i].cls == base)
      off = c->vbases[i].offset;
  for (int i = 0; i < c->nbases; i++)
    if (!c->bases[i].is_virtual && c->bases[i].cls == base)
      off = c->bases[i].offset;
  int at = sub_vtt(c, base, off);
  Node *p = cx.vtt ? set_cat(var_node(cx.vtt, tok), CAT_PRVALUE) : retype(addr_of(var_node(vtt_of(c), tok)), ty);
  return at ? plus(p, num((int64_t)at * ty_uintptr->size, ty_intptr, tok), tok) : p;
}

//
// Vtable pointers in objects
//

// The vtable pointer of a dynamic object, as an lvalue of type const void **.
static Node *vptr_of(Node *obj, Token *tok) {
  return deref(retype(addr_of(obj), pointer_to(pointer_to(ty_void))), tok);
}

typedef struct {
  CxxClass *cls;
  bool complete;
  Vtt vtt;
  Token *tok;
} VptrSetter;

static void set_vptr(VptrSetter *s, CxxClass *b, int64_t off, CxxClass *vbase, int64_t off_in_vbase, bool from_vtt) {
  Token *tok = s->tok;
  CxxClass *c = s->cls;
  Node *self = deref(set_cat(var_node(cx.this_obj, tok), CAT_PRVALUE), tok);
  self->ty = c->ty;
  Node *val;
  Type *vp = pointer_to(ty_void);
  if (from_vtt) {
    int at = 0;
    if (b != c)
      for (at = s->vtt.own; s->vtt.e[at].cls != b || s->vtt.e[at].off != off;)
        at++;
    Node *p = set_cat(var_node(cx.vtt, tok), CAT_PRVALUE);
    if (at)
      p = plus(p, num((int64_t)at * ty_uintptr->size, ty_intptr, tok), tok);
    val = load(deref(p, tok));
  } else {
    int64_t at = (int64_t)address_point(layout_of(c), b, off) * ty_uintptr->size;
    val = plus(retype(addr_of(var_node(vtable_of(c), tok)), vp), num(at, ty_intptr, tok), tok);
  }
  Node *dst;
  if (vbase && !s->complete)
    dst = subobject(vbase_glvalue(self, vbase, tok), off_in_vbase, b->ty, tok);
  else
    dst = subobject(self, off, b->ty, tok);
  push(expr_stmt(assign_node(vptr_of(dst, tok), val), tok));
}

static void set_vptrs_of(VptrSetter *s, CxxClass *b, int64_t off, CxxClass *vbase, int64_t off_in_vbase, bool primary, Seen *seen) {
  if (!primary) {
    bool from_vtt = !s->complete && s->cls->nvbases && (b->nvbases || vbase);
    set_vptr(s, b, off, vbase, off_in_vbase, from_vtt);
  }
  for (int i = 0; i < b->nbases; i++) {
    CxxClass *x = b->bases[i].cls;
    if (!x->is_dynamic)
      continue;
    if (b->bases[i].is_virtual) {
      if (add_class(&seen->v, &seen->n, &seen->cap, x))
        set_vptrs_of(s, x, vbase_offset(s->cls, x), x, 0, false, seen);
    } else {
      set_vptrs_of(s, x, off + b->bases[i].offset, vbase, off_in_vbase + b->bases[i].offset,
                   !b->primary_virtual && b->primary == x, seen);
    }
  }
}

// Statements that make the object being constructed or destroyed one of
// class c.
void set_vptrs(CxxClass *c, bool complete, Token *tok) {
  if (!c->is_dynamic)
    return;
  VptrSetter s = {.cls = c, .complete = complete || !c->nvbases, .tok = tok};
  if (!s.complete) {
    // Only this class's own part of the VTT is at the parameter.
    s.vtt.top = c;
    vtt_layout(&s.vtt, c, 0);
  }
  Seen seen = {0};
  set_vptrs_of(&s, c, 0, NULL, 0, false, &seen);
  free(seen.v);
  free(s.vtt.e);
}

// The virtual base of the object, found through its vtable.
Node *vbase_glvalue(Node *obj, CxxClass *vb, Token *tok) {
  CxxClass *c = obj->ty->cls;
  Type *ty = cv_type(vb->ty, obj->ty->is_const, obj->ty->is_volatile);
  Node *pre = NULL;
  Node *g = save_glvalue(obj, &pre);
  int64_t slot = 0;
  for (int i = 0; i < c->nvbases; i++)
    if (c->vbases[i].cls == vb)
      slot = c->vbases[i].vcall;
  Node *vptr = load(deref(retype(addr_of(copy_glvalue(g)), pointer_to(pointer_to(ty_char))), tok));
  Node *off = load(deref(retype(plus(vptr, num(slot, ty_intptr, tok), tok), pointer_to(ty_intptr)), tok));
  Node *p = plus(retype(addr_of(g), pointer_to(ty)), off, tok);
  Node *n = new_node(ND_DEREF, tok);
  n->lhs = p;
  n->ty = ty;
  return comma(pre, n);
}

// The address of the virtual function for the object *this_ptr; slot 1 is a
// destructor's that also deletes. *this_ptr becomes usable once more.
Node *virtual_callee(Node **this_ptr, CxxFunc *fn, Token *tok, int slot) {
  Node *pre = NULL;
  Node *p = *this_ptr;
  if (p->kind == ND_ADDR || (p->kind == ND_VAR && p->var->is_local)) {
    *this_ptr = copy_glvalue(p);
  } else {
    p = save_value(p, &pre);
    *this_ptr = copy_glvalue(p);
  }
  Type *ft = lowered_type(fn, fn->ty, fn->cls, false);
  Node *vptr = load(deref(retype(p, pointer_to(pointer_to(pointer_to(ft)))), tok));
  int64_t at = (int64_t)(fn->vindex + slot) * ty_uintptr->size;
  if (at)
    vptr = plus(vptr, num(at, ty_intptr, tok), tok);
  return comma(pre, load(deref(vptr, tok)));
}

//
// Run-time type information
//

static bool is_incomplete_class(Type *ty) {
  while (ty->kind == TY_PTR)
    ty = ty->base;
  return is_class(ty) && !ty->cls->is_defined;
}

bool type_is_internal(Type *ty) {
  if (!ty)
    return false;
  if (is_class(ty))
    return ty->cls->is_internal;
  if (ty->kind == TY_FUNC) {
    for (Type *p = ty->params; p; p = p->next)
      if (type_is_internal(p))
        return true;
    return type_is_internal(ty->return_ty);
  }
  if (ty->kind == TY_ENUM)
    return ty->decl && ty->decl->is_internal;
  return (ty->mclass && type_is_internal(ty->mclass)) || type_is_internal(ty->base);
}

// Types whose type information is in the run-time library.
static bool is_fundamental(Type *ty) {
  if (ty->mclass || ty->is_nullptr)
    return ty->is_nullptr;
  return ty->kind == TY_VOID || (is_numeric(ty) && ty->kind != TY_ENUM && ty->kind != TY_BITINT && ty->kind != TY_COMPLEX);
}

static Obj *abi_vtable(char *name) {
  return data_obj(format("_ZTVN10__cxxabiv1%d%sE", (int)strlen(name), name), NULL, NULL);
}

static void vmi_flags(CxxClass *c, Seen *plain, Seen *virt, int *flags) {
  for (int i = 0; i < c->nbases; i++) {
    CxxClass *b = c->bases[i].cls;
    if (c->bases[i].is_virtual) {
      if (!add_class(&virt->v, &virt->n, &virt->cap, b))
        *flags |= 2;           // diamond shaped
      for (int k = 0; k < plain->n; k++)
        if (plain->v[k] == b)
          *flags |= 1;         // a base repeated
    } else {
      if (!add_class(&plain->v, &plain->n, &plain->cap, b))
        *flags |= 1;
      for (int k = 0; k < virt->n; k++)
        if (virt->v[k] == b)
          *flags |= 1;
    }
    vmi_flags(b, plain, virt, flags);
  }
}

static void class_typeinfo(Data *d, CxxClass *c, Token *tok) {
  if (c->nbases == 1 && c->bases[0].access == AC_PUBLIC && !c->bases[0].is_virtual && !c->bases[0].offset) {
    put_ref(d, typeinfo_of(c->bases[0].cls->ty, tok), 0);
    return;
  }
  Seen plain = {0}, virt = {0};
  int flags = 0;
  vmi_flags(c, &plain, &virt, &flags);
  free(plain.v);
  free(virt.v);
  put_word(d, flags, 4);
  put_word(d, c->nbases, 4);
  for (int i = 0; i < c->nbases; i++) {
    Base *b = &c->bases[i];
    int64_t off = b->offset;
    if (b->is_virtual)
      for (int k = 0; k < c->nvbases; k++)
        if (c->vbases[k].cls == b->cls)
          off = c->vbases[k].vcall;
    put_ref(d, typeinfo_of(b->cls->ty, tok), 0);
    put_word(d, off * 256 | (b->is_virtual ? 1 : 0) | (b->access == AC_PUBLIC ? 2 : 0), ty_uintptr->size);
  }
}

// The std::type_info object of a type.
Obj *typeinfo_of(Type *ty, Token *tok) {
  ty = uncv(ty);
  char *name = mangle_special("_ZTI", ty);
  Obj *o = find_global_obj(name);
  bool dynamic = is_class(ty) && ty->cls->is_dynamic && ty->cls->is_complete;
  // The key function may have been defined since.
  if (o && (o->is_definition || o->emit_on_use || !dynamic || vtable_is_elsewhere(ty->cls)))
    return o;
  CxxClass *c = is_class(ty) ? ty->cls : NULL;
  if (!o)
    o = data_obj(name, c, tok);
  bool pointer = ty->kind == TY_PTR && !ty->mclass && !ty->is_nullptr;
  if (is_fundamental(ty) || (pointer && is_fundamental(ty->base) && !ty->base->is_volatile))
    return o;
  bool internal = type_is_internal(ty);
  bool weak = true;
  if (c && !c->is_complete)
    internal = true;           // only its name counts, and only here
  if (dynamic) {
    vtable_of(c);
    if (vtable_is_elsewhere(c))
      return o;
    weak = !key_function(c);
  } else if (is_incomplete_class(ty)) {
    internal = true;
  }
  o->is_static = internal;
  char *kind = c ? !c->nbases ? "__class_type_info"
                     : c->nbases == 1 && c->bases[0].access == AC_PUBLIC && !c->bases[0].is_virtual && !c->bases[0].offset
                         ? "__si_class_type_info" : "__vmi_class_type_info"
               : pointer ? "__pointer_type_info"
               : ty->mclass ? "__pointer_to_member_type_info"
               : ty->kind == TY_FUNC ? "__function_type_info"
               : ty->kind == TY_ARRAY ? "__array_type_info"
               : ty->kind == TY_ENUM ? "__enum_type_info" : "__fundamental_type_info";
  Obj *str = data_obj(mangle_special("_ZTS", ty), c, tok);
  char *s = format("%s%s", internal ? "*" : "", str->name + 4);
  str->init_data = s;
  str->ty = array_of(cv_type(ty_char, true, false), strlen(s) + 1);
  str->is_definition = true;
  str->is_extern = false;
  str->is_static = internal;
  str->is_weak = weak && !internal;
  Data d = begin_data(o);
  put_ref(&d, abi_vtable(kind), 2 * ty_uintptr->size);
  put_ref(&d, str, 0);
  if (c && c->nbases) {
    class_typeinfo(&d, c, tok);
  } else if (pointer || ty->mclass) {
    Type *b = ty->base;
    int flags = 0;
    if (b->kind != TY_FUNC || !ty->mclass)
      flags = (b->is_const ? 1 : 0) | (b->is_volatile ? 2 : 0);
    if (is_incomplete_class(b))
      flags |= 8;
    if (ty->mclass && !ty->mclass->cls->is_defined)
      flags |= 16;
    Type *p = b->kind == TY_FUNC ? b : uncv(b);
    if (b->kind == TY_FUNC && b->is_noexcept) {
      flags |= 64;
      p = copy_type(b);
      p->is_noexcept = false;
    }
    put_word(&d, flags, 4);
    if (ty_uintptr->size == 8)
      put_word(&d, 0, 4);
    put_ref(&d, typeinfo_of(p, tok), 0);
    if (ty->mclass)
      put_ref(&d, typeinfo_of(ty->mclass, tok), 0);
  }
  finish_data(&d, internal, weak);
  if (weak || internal) {        // only where something refers to it
    o->is_definition = str->is_definition = false;
    o->emit_on_use = str->emit_on_use = true;
  }
  return o;
}

static Type *type_info_class(Token *tok) {
  Decl *d = declared_here(std_ns, intern_name("type_info", 9));
  if (!d || !is_class(d->ty) || !d->ty->cls->is_complete)
    error_tok(tok, "typeid needs #include <typeinfo>");
  return cv_type(d->ty, true, false);
}

typedef struct {
  Token *tok, *end;
  Type *ty;
} TypeIdTry;

static void try_type_operand(void *arg) {
  TypeIdTry *t = arg;
  t->ty = parse_type_id(&t->end, t->tok);
  skip_tok(t->end, T_RPAREN);
}

Node *typeid_expr(Token **rest, Token *tok) {
  Token *start = tok;
  Type *info = type_info_class(tok);
  tok = skip_tok(tok->next, T_LPAREN);
  TypeIdTry t = {.tok = tok};
  Type *ty;
  if (starts_type(tok) && cxx_try(try_type_operand, &t)) {
    ty = parse_type_id(&tok, tok);
    ty = nonref(ty);
  } else {
    // An object of polymorphic class is evaluated, and asked what it is.
    Token *expr = tok;
    Cx saved = cx;
    cx.uneval++;
    Node *e = parse_expr(&tok, expr);
    cx = saved;
    if (e->kind == ND_CXX_SET)
      ty = decltype_of(e, false);
    else
      ty = e->ty;
    if (is_class(ty) && is_glvalue(e) && is_polymorphic(ty->cls)) {
      e = parse_expr(&tok, expr);
      bool may_be_null = e->kind == ND_DEREF;
      Type *cp = pointer_to(pointer_to(ty_char));
      Node *pre = NULL;
      Node *p = save_value(retype(addr_of(e), cp), &pre);
      Node *vptr = load(deref(copy_glvalue(p), start));
      Node *ti = load(deref(retype(plus(vptr, num(-ty_uintptr->size, ty_intptr, start), start), pointer_to(pointer_to(info))), start));
      if (may_be_null) {
        Node *c = new_node(ND_COND, start);
        nxw(c)->cond = arith(T_NE, p, num(0, p->ty, start), start);
        nxw(c)->then = ti;
        Node *bad = raw_call(fn_ref(runtime_fn("__cxa_bad_typeid", ty_void, 0), start), ty_void, NULL, 0, start);
        nxw(c)->els = comma(bad, num(0, ti->ty, start));
        c->ty = ti->ty;
        ti = c;
      }
      *rest = skip_tok(tok, T_RPAREN);
      return set_cat(deref(comma(pre, ti), start), CAT_LVALUE);
    }
  }
  *rest = skip_tok(tok, T_RPAREN);
  if (is_class(ty))
    require_complete(ty, start);
  Node *n = var_node(typeinfo_of(ty, start), start);
  return deref(retype(addr_of(n), pointer_to(info)), start);
}

// The address of the whole object that p points into.
Node *complete_object(Node *p, Token *tok) {
  Node *pre = NULL;
  Node *v = save_value(retype(p, pointer_to(pointer_to(ty_char))), &pre);
  Node *vptr = load(deref(copy_glvalue(v), tok));
  Node *off = load(deref(retype(plus(vptr, num(-2 * ty_uintptr->size, ty_intptr, tok), tok), pointer_to(ty_intptr)), tok));
  return comma(pre, plus(retype(v, pointer_to(ty_void)), off, tok));
}

// The hint for __dynamic_cast: where the source is in the destination.
static int64_t cast_hint(CxxClass *src, CxxClass *dst) {
  Base *path[32];
  bool ambiguous;
  int n = base_path(dst, src, path, 32, &ambiguous);
  if (n < 0)
    return -2;
  if (ambiguous)
    return -3;
  int64_t off = 0;
  for (int i = 0; i < n; i++) {
    if (path[i]->is_virtual)
      return -1;
    if (path[i]->access != AC_PUBLIC)
      return -2;
    off += path[i]->offset;
  }
  return off;
}

Node *dynamic_cast_expr(Node *e, Type *ty, Token *tok) {
  bool ref = is_ref(ty);
  Type *to = ty->base;
  if (e->kind == ND_CXX_SET || ty->kind != TY_PTR || ty->is_nullptr || (to->kind != TY_VOID && !is_class(to)) ||
      (ref && to->kind == TY_VOID))
    error_tok(tok, "invalid dynamic_cast to '%s'", cxx_type_str(ty));
  if (!ref)
    e = load(e);
  else if (ty->ref == 1 && cat_of(e) != CAT_LVALUE)
    error_tok(tok, "dynamic_cast of a value that is not an lvalue");
  else
    e = materialize(e);
  Type *from = ref ? e->ty : e->ty->kind == TY_PTR ? e->ty->base : ty_void;
  if (!is_class(from))
    error_tok(tok, "dynamic_cast of the type '%s'", cxx_type_str(e->ty));
  require_complete(from, tok);
  if (is_class(to))
    require_complete(to, tok);
  if ((from->is_const && !to->is_const) || (from->is_volatile && !to->is_volatile))
    error_tok(tok, "dynamic_cast from '%s' to '%s' loses qualifiers", cxx_type_str(from), cxx_type_str(to));
  if (is_class(to) && derived_from(from->cls, to->cls))
    return convert(e, ty, "a dynamic_cast", tok);
  if (!is_polymorphic(from->cls))
    error_tok(tok, "dynamic_cast of the type '%s', which has no virtual functions", cxx_type_str(from));

  Type *vp = pointer_to(ty_void);
  Node *pre = NULL;
  Node *p = save_value(ref ? addr_of(e) : e, &pre);
  Node *r;
  if (to->kind == TY_VOID) {
    r = retype(complete_object(copy_glvalue(p), tok), ty);
  } else {
    Node *args[] = {cast(copy_glvalue(p), vp), cast(addr_of(var_node(typeinfo_of(from, tok), tok)), vp),
                    cast(addr_of(var_node(typeinfo_of(to, tok), tok)), vp),
                    num(cast_hint(from->cls, to->cls), ty_intptr, tok)};
    r = cast(raw_call(fn_ref(runtime_fn("__dynamic_cast", vp, 4, vp, vp, vp, ty_intptr), tok), vp, args, 4, tok),
             pointer_to(to));
  }
  if (ref) {
    Node *v = save_value(r, &pre);
    Node *c = new_node(ND_COND, tok);
    nxw(c)->cond = arith(T_NE, copy_glvalue(v), num(0, v->ty, tok), tok);
    nxw(c)->then = num_void(tok);
    nxw(c)->els = raw_call(fn_ref(runtime_fn("__cxa_bad_cast", ty_void, 0), tok), ty_void, NULL, 0, tok);
    c->ty = ty_void;
    return comma(comma(pre, c), set_cat(deref(v, tok), ty->ref == 1 ? CAT_LVALUE : CAT_XVALUE));
  }
  Node *c = new_node(ND_COND, tok);
  nxw(c)->cond = arith(T_NE, p, num(0, p->ty, tok), tok);
  nxw(c)->then = r;
  nxw(c)->els = num(0, ty, tok);
  c->ty = ty;
  return comma(pre, c);
}
