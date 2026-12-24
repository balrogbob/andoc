// personality.c - __gxx_personality_v0: finds what a function does about an
// exception, from its .gcc_except_table.
#include "cxxabi.h"
#include "dwarf.h"

typedef struct {
  uint8_t enc;
  const uint8_t *types;       // the type table ends here
} Types;

static const TypeInfo *type_at(const Types *t, uint64_t i) {
  static const uint8_t sizes[8] = {8, 0, 2, 4, 8, 0, 0, 0};
  const uint8_t *p = t->types - i * sizes[t->enc & 7];
  return (const TypeInfo *)read_encoded(&p, t->enc, 0);
}

// Whether an exception specification (a list of type numbers) allows it.
static bool allows(const Types *t, int64_t filter, const TypeInfo *thrown, void *obj) {
  const uint8_t *p = t->types + (-filter - 1);
  for (uint64_t i; (i = read_uleb(&p)) != 0;) {
    void *adjusted = obj;
    if (thrown && andoc_can_catch(type_at(t, i), thrown, &adjusted))
      return true;
  }
  return false;
}

_Unwind_Reason_Code __gxx_personality_v0(int version, _Unwind_Action actions,
                                         _Unwind_Exception_Class cls, struct _Unwind_Exception *e,
                                         struct _Unwind_Context *ctx) {
  if (version != 1)
    return _URC_FATAL_PHASE1_ERROR;
  const uint8_t *p = _Unwind_GetLanguageSpecificData(ctx);
  if (!p)
    return _URC_CONTINUE_UNWIND;
  bool ours = cls == OUR_CLASS, forced = actions & _UA_FORCE_UNWIND;
  Exception *x = ours ? of_unwind(e) : NULL;

  uint64_t func = _Unwind_GetRegionStart(ctx), pads = func;
  uint8_t enc = read_u8(&p);
  if (enc != PE_OMIT)
    pads = read_encoded(&p, enc, 0);
  Types types = {.enc = read_u8(&p)};
  if (types.enc != PE_OMIT) {
    uint64_t off = read_uleb(&p);
    types.types = p + off;
  }
  enc = read_u8(&p);
  uint64_t len = read_uleb(&p);
  const uint8_t *actions_at = p + len;
  int exact;
  uint64_t pc = _Unwind_GetIPInfo(ctx, &exact);
  pc = pc - !exact - func;

  // The call site.
  uint64_t pad = 0, action = 0;
  bool found = false;
  while (p < actions_at && !found) {
    uint64_t start = read_encoded(&p, enc, 0), size = read_encoded(&p, enc, 0);
    pad = read_encoded(&p, enc, 0);
    action = read_uleb(&p);
    if (pc < start)
      break;
    found = pc < start + size;
  }
  int64_t selector = 0;
  bool handler = false, cleanup = false;
  if (found) {
    if (!pad)
      return _URC_CONTINUE_UNWIND;
    cleanup = action == 0;
    const TypeInfo *thrown = ours && !forced ? x->type : NULL;
    void *obj = ours ? object_of(x) : NULL;
    if (thrown && andoc_is_pointer(thrown))
      obj = *(void **)obj;
    for (const uint8_t *a = actions_at + action - 1; action && !handler;) {
      int64_t filter = read_sleb(&a);
      const uint8_t *next = a;
      int64_t disp = read_sleb(&a);
      if (filter == 0) {
        cleanup = true;
      } else if (filter > 0) {
        const TypeInfo *want = type_at(&types, (uint64_t)filter);
        void *adjusted = obj;
        handler = !want || (thrown && andoc_can_catch(want, thrown, &adjusted));
        if (handler && ours)
          x->adjusted = adjusted;
      } else {
        handler = !forced && !allows(&types, filter, thrown, obj);
        if (handler && ours)
          x->adjusted = obj;
      }
      if (handler)
        selector = filter;
      if (disp == 0)
        break;
      a = next + disp;
    }
    if (!handler && !cleanup)
      return _URC_CONTINUE_UNWIND;
  }

  // A call that is not in the table must not throw.
  if (actions & _UA_SEARCH_PHASE)
    return handler || !found ? _URC_HANDLER_FOUND : _URC_CONTINUE_UNWIND;
  if (!found) {
    if (forced)
      return _URC_CONTINUE_UNWIND;
    __cxa_begin_catch(e);
    andoc_terminate(ours ? x->terminate : NULL);
  }
  _Unwind_SetGR(ctx, 0, (uintptr_t)e);
  _Unwind_SetGR(ctx, 1, (uint64_t)selector);
  _Unwind_SetIP(ctx, pads + pad);
  return _URC_INSTALL_CONTEXT;
}
