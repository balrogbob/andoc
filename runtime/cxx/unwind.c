// unwind.c - the stack unwinder (Itanium C++ ABI, level I): the two phases of
// throwing an exception, and what a personality function asks.
//
// What a frame is, and how to get from one to its caller, is in frames_dwarf.h
// and frames_win.h.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <unwind.h>

#define SIGNAL_FRAME ((uint64_t)1 << 63)   // ra is where a signal came, not after a call

void abort(void) __attribute__((noreturn));
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);

#ifdef __ANDOC_WINDOWS__
#include "frames_win.h"
#else
#include "frames_dwarf.h"
#endif

static uint64_t frame_id(const Context *c) { return c->cfa - (c->flags >> 63); }

static _Unwind_Reason_Code personality(Context *c, const Frame *f, _Unwind_Action actions,
                                       struct _Unwind_Exception *e) {
  if (!f->fde.personality)
    return _URC_CONTINUE_UNWIND;
  return ((_Unwind_Personality_Fn)f->fde.personality)(1, actions, e->exception_class, e, c);
}

// The second phase: runs the cleanups up to the frame with the handler, whose
// frame_id is in private_2.
static _Unwind_Reason_Code phase2(struct _Unwind_Exception *e, Context *c) {
  Frame f;
  for (;;) {
    if (next_frame(c, &f) != _URC_NO_REASON)
      return _URC_FATAL_PHASE2_ERROR;
    bool handler = frame_id(c) == e->private_2;
    _Unwind_Reason_Code rc =
        personality(c, &f, _UA_CLEANUP_PHASE | (handler ? _UA_HANDLER_FRAME : 0), e);
    if (rc == _URC_INSTALL_CONTEXT)
      enter_landing_pad(c);
    if (rc != _URC_CONTINUE_UNWIND || handler)
      return _URC_FATAL_PHASE2_ERROR;
    leave_frame(c, &f);
  }
}

// _Unwind_ForcedUnwind: private_1 is the stop function, private_2 its argument.
static _Unwind_Reason_Code forced_phase2(struct _Unwind_Exception *e, Context *c) {
  Frame f;
  _Unwind_Stop_Fn stop = (_Unwind_Stop_Fn)e->private_1;
  for (;;) {
    _Unwind_Reason_Code rc = next_frame(c, &f);
    bool end = rc == _URC_END_OF_STACK;
    if (rc != _URC_NO_REASON && !end)
      return _URC_FATAL_PHASE2_ERROR;
    _Unwind_Action actions = _UA_FORCE_UNWIND | _UA_CLEANUP_PHASE;
    if (stop(1, actions | (end ? _UA_END_OF_STACK : 0), e->exception_class, e, c,
             (void *)e->private_2) != _URC_NO_REASON)
      return _URC_FATAL_PHASE2_ERROR;
    if (end)
      return _URC_END_OF_STACK;
    rc = personality(c, &f, actions, e);
    if (rc == _URC_INSTALL_CONTEXT)
      enter_landing_pad(c);
    if (rc != _URC_CONTINUE_UNWIND)
      return _URC_FATAL_PHASE2_ERROR;
    leave_frame(c, &f);
  }
}

_Unwind_Reason_Code andoc_uw_raise(struct _Unwind_Exception *e, const SavedRegs *s) {
  Context c;
  Frame f;
  first_frame(&c, s);
  for (;;) {
    _Unwind_Reason_Code rc = next_frame(&c, &f);
    if (rc != _URC_NO_REASON)
      return rc;
    rc = personality(&c, &f, _UA_SEARCH_PHASE, e);
    if (rc == _URC_HANDLER_FOUND)
      break;
    if (rc != _URC_CONTINUE_UNWIND)
      return _URC_FATAL_PHASE1_ERROR;
    leave_frame(&c, &f);
  }
  e->private_1 = 0;
  e->private_2 = frame_id(&c);
  first_frame(&c, s);
  return phase2(e, &c);
}

void andoc_uw_resume(struct _Unwind_Exception *e, const SavedRegs *s) {
  Context c;
  first_frame(&c, s);
  if (e->private_1)
    forced_phase2(e, &c);
  else
    phase2(e, &c);
  abort();
}

_Unwind_Reason_Code andoc_uw_forced(struct _Unwind_Exception *e, _Unwind_Stop_Fn stop, void *arg,
                                    const SavedRegs *s) {
  Context c;
  first_frame(&c, s);
  e->private_1 = (uintptr_t)stop;
  e->private_2 = (uintptr_t)arg;
  return forced_phase2(e, &c);
}

_Unwind_Reason_Code andoc_uw_rethrow(struct _Unwind_Exception *e, const SavedRegs *s) {
  if (!e->private_1)
    return andoc_uw_raise(e, s);
  Context c;
  first_frame(&c, s);
  return forced_phase2(e, &c);
}

_Unwind_Reason_Code andoc_uw_backtrace(_Unwind_Trace_Fn fn, void *arg, const SavedRegs *s) {
  Context c;
  Frame f;
  first_frame(&c, s);
  for (;;) {
    _Unwind_Reason_Code rc = next_frame(&c, &f);
    if (fn(&c, arg) != _URC_NO_REASON)
      return _URC_FATAL_PHASE1_ERROR;
    if (rc != _URC_NO_REASON)
      return rc;
    leave_frame(&c, &f);
  }
}

void _Unwind_DeleteException(struct _Unwind_Exception *e) {
  if (e->exception_cleanup)
    e->exception_cleanup(_URC_FOREIGN_EXCEPTION_CAUGHT, e);
}

// --- What a personality function asks -----------------------------------------

_Unwind_Ptr _Unwind_GetIP(Context *c) { return c->ra; }
_Unwind_Ptr _Unwind_GetIPInfo(Context *c, int *exact) {
  *exact = (c->flags & SIGNAL_FRAME) != 0;
  return c->ra;
}
void _Unwind_SetIP(Context *c, _Unwind_Ptr ip) { c->ra = ip; }
_Unwind_Word _Unwind_GetCFA(Context *c) { return c->cfa; }
void *_Unwind_GetLanguageSpecificData(Context *c) { return (void *)c->lsda; }
_Unwind_Ptr _Unwind_GetRegionStart(Context *c) { return c->func; }
_Unwind_Ptr _Unwind_GetDataRelBase(Context *c) { return c->dbase; }
_Unwind_Ptr _Unwind_GetTextRelBase(Context *c) { return c->tbase; }
