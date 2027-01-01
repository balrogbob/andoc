// typeinfo.c - run-time type information: the classes behind std::type_info,
// the fundamental types' objects, matching of handlers, dynamic_cast.
#include "cxxabi.h"

typedef struct { const TypeInfo *type; ptrdiff_t offset_flags; } Base;
typedef struct { TypeInfo t; unsigned flags, nbases; Base bases[]; } VmiClass;
typedef struct { TypeInfo t; unsigned flags; const TypeInfo *pointee; } Pointer;
enum { BASE_VIRTUAL = 1, BASE_PUBLIC = 2 };
enum { P_CONST = 1, P_QUALIFIERS = 7, P_TRANSACTION = 32, P_NOEXCEPT = 64 };

// --- std::type_info and the classes derived from it ----------------------------

static void keep(void *p) { (void)p; }
void _ZNSt9type_infoD1Ev(void *) __attribute__((alias("keep")));
void _ZNSt9type_infoD2Ev(void *) __attribute__((alias("keep")));
void _ZNSt9type_infoD0Ev(void *p) { free(p); }

// The name, the type_info and the vtable of a class with one base at offset 0,
// or with none.
#define CLASS(name, str, base)                                                \
  extern void *const _ZTV##name[4];                                           \
  const char _ZTS##name[] = str;                                              \
  const SiClass _ZTI##name = {{&SI_VTABLE[2], _ZTS##name}, base};             \
  void *const _ZTV##name[4] = {NULL, (void *)&_ZTI##name, _ZNSt9type_infoD1Ev, _ZNSt9type_infoD0Ev}
#define SI_VTABLE _ZTVN10__cxxabiv120__si_class_type_infoE
#define PLAIN_VTABLE _ZTVN10__cxxabiv117__class_type_infoE
#define ABI(name, base) CLASS(N10__cxxabiv1##name##E, "N10__cxxabiv1" #name "E", base)
#define TYPE(name) ((const TypeInfo *)&_ZTIN10__cxxabiv1##name##E)

const char _ZTSSt9type_info[] = "St9type_info";
const TypeInfo _ZTISt9type_info = {&PLAIN_VTABLE[2], _ZTSSt9type_info};
void *const _ZTVSt9type_info[4] = {NULL, (void *)&_ZTISt9type_info, _ZNSt9type_infoD1Ev,
                                   _ZNSt9type_infoD0Ev};
ABI(17__class_type_info, &_ZTISt9type_info);
ABI(20__si_class_type_info, TYPE(17__class_type_info));
ABI(21__vmi_class_type_info, TYPE(17__class_type_info));
ABI(17__pbase_type_info, &_ZTISt9type_info);
ABI(19__pointer_type_info, TYPE(17__pbase_type_info));
ABI(29__pointer_to_member_type_info, TYPE(17__pbase_type_info));
ABI(23__fundamental_type_info, &_ZTISt9type_info);
ABI(17__array_type_info, &_ZTISt9type_info);
ABI(20__function_type_info, &_ZTISt9type_info);
ABI(16__enum_type_info, &_ZTISt9type_info);

// The fundamental types T, with T* and const T*.
#define FUNDAMENTAL(c)                                                                        \
  const char _ZTS##c[] = #c, _ZTSP##c[] = "P" #c, _ZTSPK##c[] = "PK" #c;                      \
  const TypeInfo _ZTI##c = {&_ZTVN10__cxxabiv123__fundamental_type_infoE[2], _ZTS##c};        \
  const Pointer _ZTIP##c = {{&_ZTVN10__cxxabiv119__pointer_type_infoE[2], _ZTSP##c}, 0, &_ZTI##c}; \
  const Pointer _ZTIPK##c = {{&_ZTVN10__cxxabiv119__pointer_type_infoE[2], _ZTSPK##c}, P_CONST, &_ZTI##c}
FUNDAMENTAL(v); FUNDAMENTAL(b); FUNDAMENTAL(w); FUNDAMENTAL(c); FUNDAMENTAL(a); FUNDAMENTAL(h);
FUNDAMENTAL(s); FUNDAMENTAL(t); FUNDAMENTAL(i); FUNDAMENTAL(j); FUNDAMENTAL(l); FUNDAMENTAL(m);
FUNDAMENTAL(x); FUNDAMENTAL(y); FUNDAMENTAL(n); FUNDAMENTAL(o); FUNDAMENTAL(f); FUNDAMENTAL(d);
FUNDAMENTAL(e); FUNDAMENTAL(g); FUNDAMENTAL(Dn); FUNDAMENTAL(Du); FUNDAMENTAL(Di); FUNDAMENTAL(Ds);
FUNDAMENTAL(Dh); FUNDAMENTAL(DF16_); FUNDAMENTAL(DF16b); FUNDAMENTAL(DF32_); FUNDAMENTAL(DF64_);
FUNDAMENTAL(DF128_); FUNDAMENTAL(DF32x); FUNDAMENTAL(DF64x);

bool andoc_type_equal(const TypeInfo *a, const TypeInfo *b) {
  return a == b || a->name == b->name || (*a->name != '*' && !strcmp(a->name, b->name));
}

// What kind of type t describes. Another module may bring its own vtables,
// also those of another C++ runtime: the name of t's class tells.
typedef enum { K_OTHER, K_CLASS, K_SI, K_VMI, K_POINTER, K_MEMBER, K_FUNCTION } Kind;

static Kind kind_of(const TypeInfo *t) {
  static const char *const names[] = {
    [K_CLASS] = "17__class_type_infoE", [K_SI] = "20__si_class_type_infoE",
    [K_VMI] = "21__vmi_class_type_infoE", [K_POINTER] = "19__pointer_type_infoE",
    [K_MEMBER] = "29__pointer_to_member_type_infoE", [K_FUNCTION] = "20__function_type_infoE",
  };
  if (t->vtable == &PLAIN_VTABLE[2])
    return K_CLASS;
  if (t->vtable == &SI_VTABLE[2])
    return K_SI;
  const char *name = ((const TypeInfo *const *)t->vtable)[-1]->name;
  if (!strncmp(name, "N10__cxxabiv1", 13))
    for (Kind k = K_CLASS; k <= K_FUNCTION; k++)
      if (!strcmp(name + 13, names[k]))
        return k;
  return K_OTHER;
}

bool andoc_is_pointer(const TypeInfo *t) { return kind_of(t) == K_POINTER; }

// --- Base classes ----------------------------------------------------------------

static ptrdiff_t vbase_offset(const char *obj, ptrdiff_t at) {
  return *(const ptrdiff_t *)(*(const char *const *)obj + at);
}

// The bases of type `want` in an object of class t. The object may be missing
// (a null pointer), so a base is identified by its offset from the innermost
// virtual base that it is in.
typedef struct {
  const TypeInfo *want;
  bool found, ambiguous, is_public;
  const TypeInfo *anchor;
  ptrdiff_t offset;
  char *ptr;
} Upcast;

static void find_base(Upcast *u, const TypeInfo *t, char *obj, const TypeInfo *anchor, ptrdiff_t offset,
                      bool is_public) {
  if (andoc_type_equal(t, u->want)) {
    bool same = u->offset == offset &&
                (u->anchor == anchor || (u->anchor && anchor && andoc_type_equal(u->anchor, anchor)));
    if (u->found && !same)
      u->ambiguous = true;
    else if (u->found)
      u->is_public |= is_public;
    else
      *u = (Upcast){u->want, true, false, is_public, anchor, offset, obj};
    return;
  }
  Kind k = kind_of(t);
  if (k == K_SI) {
    find_base(u, ((const SiClass *)t)->base, obj, anchor, offset, is_public);
  } else if (k == K_VMI) {
    const VmiClass *c = (const VmiClass *)t;
    for (unsigned i = 0; i < c->nbases && !u->ambiguous; i++) {
      const Base *b = &c->bases[i];
      ptrdiff_t off = b->offset_flags >> 8;
      bool pub = is_public && b->offset_flags & BASE_PUBLIC;
      if (b->offset_flags & BASE_VIRTUAL)
        find_base(u, b->type, obj ? obj + vbase_offset(obj, off) : NULL, b->type, 0, pub);
      else
        find_base(u, b->type, obj ? obj + off : NULL, anchor, offset + off, pub);
    }
  }
}

// --- Handlers ----------------------------------------------------------------------

static bool is_void(const TypeInfo *t) { return !strcmp(t->name, "v"); }

// Conversion of the pointee types of pointers. depth: how many pointers are
// around them. all_const: the handler's type has const at all levels between.
static bool can_convert(const TypeInfo *want, const TypeInfo *thrown, void **obj, int depth,
                        bool all_const) {
  if (andoc_type_equal(want, thrown))
    return true;
  Kind k = kind_of(want), kt = kind_of(thrown);
  if (depth <= 1 && (k == K_CLASS || k == K_SI || k == K_VMI) && (kt == K_SI || kt == K_VMI)) {
    Upcast u = {.want = want};
    find_base(&u, thrown, *obj, NULL, 0, true);
    if (!u.found || u.ambiguous || !u.is_public)
      return false;
    *obj = u.ptr;
    return true;
  }
  if ((k != K_POINTER && k != K_MEMBER) || k != kt || !all_const)
    return false;
  const Pointer *w = (const Pointer *)want, *t = (const Pointer *)thrown;
  unsigned dropped = t->flags & ~w->flags, added = w->flags & ~t->flags;
  if (dropped & P_QUALIFIERS || added & (P_NOEXCEPT | P_TRANSACTION))
    return false;
  if (k == K_MEMBER && !andoc_type_equal(*(const TypeInfo **)(w + 1), *(const TypeInfo **)(t + 1)))
    return false;
  if (k == K_POINTER && depth == 0 && is_void(w->pointee))
    return kind_of(t->pointee) != K_FUNCTION;
  if (k == K_MEMBER)
    depth++;   // no conversion of the class it points into
  return can_convert(w->pointee, t->pointee, obj, depth + 1, w->flags & P_CONST);
}

bool andoc_can_catch(const TypeInfo *want, const TypeInfo *thrown, void **obj) {
  if (!strcmp(thrown->name, "Dn")) {   // std::nullptr_t
    static const ptrdiff_t null_function[2] = {0, 0}, null_data = -1;
    Kind k = kind_of(want);
    if (k == K_POINTER) {
      *obj = NULL;
      return true;
    }
    if (k == K_MEMBER) {
      bool function = kind_of(((const Pointer *)want)->pointee) == K_FUNCTION;
      *obj = (void *)(function ? null_function : &null_data);
      return true;
    }
  }
  return can_convert(want, thrown, obj, 0, true);
}

// --- dynamic_cast --------------------------------------------------------------------

typedef struct {
  const TypeInfo *src, *dst;
  const char *obj;              // the src object that is cast
  const char *results[2];       // the dst objects found, at most 2
  bool result_public[2];        // reached through public bases only
  int nresults;
  const char *around;           // a dst object that contains obj
  int naround;
  bool around_public;           // obj is a public base of it
  bool obj_public;              // obj is a public base of the whole object
} Cast;

// Whether obj is in the object p of class t, and through public bases.
static void find_src(const Cast *c, const TypeInfo *t, const char *p, bool is_public, bool *in,
                     bool *in_public) {
  if (p == c->obj && andoc_type_equal(t, c->src)) {
    *in = true;
    *in_public |= is_public;
    return;
  }
  Kind k = kind_of(t);
  if (k == K_SI) {
    find_src(c, ((const SiClass *)t)->base, p, is_public, in, in_public);
  } else if (k == K_VMI) {
    const VmiClass *v = (const VmiClass *)t;
    for (unsigned i = 0; i < v->nbases; i++) {
      ptrdiff_t flags = v->bases[i].offset_flags, off = flags >> 8;
      find_src(c, v->bases[i].type, p + (flags & BASE_VIRTUAL ? vbase_offset(p, off) : off),
               is_public && flags & BASE_PUBLIC, in, in_public);
    }
  }
}

static void find_dst(Cast *c, const TypeInfo *t, const char *p, bool is_public) {
  if (andoc_type_equal(t, c->dst)) {
    for (int i = 0; i < c->nresults; i++)
      if (c->results[i] == p) {       // a virtual base, seen before
        c->result_public[i] |= is_public;
        if (c->around == p)
          c->obj_public |= is_public && c->around_public;
        return;
      }
    bool in = false, in_public = false;
    find_src(c, t, p, true, &in, &in_public);
    if (in) {
      c->around = p;
      c->naround++;
      c->around_public = in_public;
      c->obj_public |= is_public && in_public;
    }
    if (c->nresults < 2) {
      c->results[c->nresults] = p;
      c->result_public[c->nresults++] = is_public;
    }
    return;
  }
  if (p == c->obj && andoc_type_equal(t, c->src)) {
    c->obj_public |= is_public;
    return;
  }
  Kind k = kind_of(t);
  if (k == K_SI) {
    find_dst(c, ((const SiClass *)t)->base, p, is_public);
  } else if (k == K_VMI) {
    const VmiClass *v = (const VmiClass *)t;
    for (unsigned i = 0; i < v->nbases; i++) {
      ptrdiff_t flags = v->bases[i].offset_flags, off = flags >> 8;
      find_dst(c, v->bases[i].type, p + (flags & BASE_VIRTUAL ? vbase_offset(p, off) : off),
               is_public && flags & BASE_PUBLIC);
    }
  }
}

// hint: the offset of src in dst if it is a unique public non-virtual base,
// or -1: unknown, -2: no public base, -3: several.
void *__dynamic_cast(const void *obj, const TypeInfo *src, const TypeInfo *dst, ptrdiff_t hint) {
  const ptrdiff_t *vtable = *(const ptrdiff_t *const *)obj;
  const char *whole = (const char *)obj + vtable[-2];
  const TypeInfo *type = (const TypeInfo *)vtable[-1];
  if (hint >= 0 && (const char *)obj - hint == whole && andoc_type_equal(type, dst))
    return (void *)whole;
  Cast c = {.src = src, .dst = dst, .obj = obj};
  find_dst(&c, type, whole, true);
  if (c.naround == 1 && c.around_public)
    return (void *)c.around;
  if (c.obj_public && c.nresults == 1 && c.result_public[0])
    return (void *)c.results[0];
  return NULL;
}
