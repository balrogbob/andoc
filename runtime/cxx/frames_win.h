// frames_win.h - the frames of the Windows targets, for unwind.c.
//
// Every function there has unwind information that the system can read, so
// RtlVirtualUnwind goes from a frame to its caller, also through the frames of
// system libraries and other compilers. The unwind information of a function with
// C++ handlers names __andoc_seh_handler, and has its .gcc_except_table (see
// win_unwind_emit in src/codegen_common.c). Exceptions of the system itself, such
// as an access violation, are none of ours: the handler passes them on.

typedef struct __attribute__((aligned(16))) {   // CONTEXT of <winnt.h>
  uint64_t home[6];
  uint32_t flags, mxcsr;
  uint16_t seg[6];
  uint32_t eflags;
  uint64_t dr[6];
  uint64_t reg[16];           // in the order of the processor's numbers
  uint64_t rip;
  unsigned char rest[0x4d0 - 0x100];
} WinContext;
_Static_assert(sizeof(WinContext) == 0x4d0 && offsetof(WinContext, reg) == 0x78 && offsetof(WinContext, rip) == 0xf8,
               "the layout of CONTEXT");

typedef struct { uint32_t begin, end, info; } RuntimeFunction;
void RtlCaptureContext(WinContext *);
RuntimeFunction *RtlLookupFunctionEntry(uint64_t pc, uint64_t *base, void *history);
void *RtlVirtualUnwind(uint32_t type, uint64_t base, uint64_t pc, RuntimeFunction *, WinContext *,
                       void **data, uint64_t *frame, void *pointers);
void RtlRestoreContext(WinContext *, void *record) __attribute__((noreturn));

typedef struct _Unwind_Context {
  WinContext win;
  uint64_t cfa;               // the stack pointer in this frame
  uint64_t ra;                // where the frame goes on
  uint64_t lsda, tbase, dbase, func, flags;
} Context;

typedef WinContext SavedRegs;

typedef struct {
  struct { uint64_t personality; } fde;
  uint64_t base, pc;
  RuntimeFunction *entry;
} Frame;

// For the system: ExceptionContinueSearch.
int __andoc_seh_handler(void *record, void *frame, void *context, void *dispatcher) { return 1; }

_Unwind_Reason_Code __gxx_personality_v0(int, _Unwind_Action, _Unwind_Exception_Class,
                                         struct _Unwind_Exception *, struct _Unwind_Context *);

enum { EH_MAGIC = 0x2b2b4341, FLAG_CHAINED = 4 };

// The .gcc_except_table of a function, or 0.
static uint64_t find_lsda(uint64_t base, const RuntimeFunction *e) {
  const uint8_t *info = (const uint8_t *)(base + e->info);
  int flags = info[0] >> 3;
  if (!flags || flags & FLAG_CHAINED)
    return 0;
  const uint32_t *data = (const uint32_t *)(info + 4 + 2 * ((info[2] + 1) & ~1));
  return data[1] == EH_MAGIC ? base + data[2] : 0;   // after the handler
}

// Finds the tables of the frame c. _URC_END_OF_STACK: there are none.
static _Unwind_Reason_Code next_frame(Context *c, Frame *f) {
  c->lsda = c->func = f->fde.personality = 0;
  if (!c->ra)
    return _URC_END_OF_STACK;
  f->entry = RtlLookupFunctionEntry(c->ra - 1, &f->base, NULL);
  if (!f->entry)
    return _URC_END_OF_STACK;
  c->func = f->base + f->entry->begin;
  // After a call that does not return may be the next function.
  f->pc = c->ra - (c->ra == f->base + f->entry->end);
  c->lsda = find_lsda(f->base, f->entry);
  if (c->lsda)
    f->fde.personality = (uintptr_t)__gxx_personality_v0;
  return _URC_NO_REASON;
}

static void frame_of(Context *c) {
  c->cfa = c->win.reg[4];
  c->ra = c->win.rip;
}

// From the frame c to its caller.
static void leave_frame(Context *c, const Frame *f) {
  void *data;
  uint64_t frame;
  RtlVirtualUnwind(0, f->base, f->pc, f->entry, &c->win, &data, &frame, NULL);
  frame_of(c);
}

// The frame that called the entry point.
static void first_frame(Context *c, const SavedRegs *s) {
  memset(c, 0, sizeof *c);
  c->win = *s;
  frame_of(c);
  Frame f;
  if (next_frame(c, &f) != _URC_NO_REASON)
    abort();
  leave_frame(c, &f);
}

static void enter_landing_pad(Context *c) __attribute__((noreturn));
static void enter_landing_pad(Context *c) {
  c->win.rip = c->ra;
  RtlRestoreContext(&c->win, NULL);
}

// Registers have DWARF's numbers.
static uint64_t *reg_at(Context *c, int r) {
  static const uint8_t win[16] = {0, 2, 1, 3, 6, 7, 5, 4, 8, 9, 10, 11, 12, 13, 14, 15};
  if (r < 0 || r > 16)
    abort();
  return r == 16 ? &c->win.rip : &c->win.reg[win[r]];
}
_Unwind_Word _Unwind_GetGR(Context *c, int r) { return *reg_at(c, r); }
void _Unwind_SetGR(Context *c, int r, _Unwind_Word v) { *reg_at(c, r) = v; }

void *_Unwind_FindEnclosingFunction(void *pc) {
  uint64_t base;
  RuntimeFunction *e = RtlLookupFunctionEntry((uintptr_t)pc - 1, &base, NULL);
  return e ? (void *)(base + e->begin) : NULL;
}

// The entry points. SavedRegs is the frame of the entry point itself.
_Unwind_Reason_Code andoc_uw_raise(struct _Unwind_Exception *, const SavedRegs *);
void andoc_uw_resume(struct _Unwind_Exception *, const SavedRegs *);
_Unwind_Reason_Code andoc_uw_forced(struct _Unwind_Exception *, _Unwind_Stop_Fn, void *, const SavedRegs *);
_Unwind_Reason_Code andoc_uw_rethrow(struct _Unwind_Exception *, const SavedRegs *);
_Unwind_Reason_Code andoc_uw_backtrace(_Unwind_Trace_Fn, void *, const SavedRegs *);

#define ENTRY __attribute__((noinline))
ENTRY _Unwind_Reason_Code _Unwind_RaiseException(struct _Unwind_Exception *e) {
  SavedRegs s;
  RtlCaptureContext(&s);
  return andoc_uw_raise(e, &s);
}
ENTRY void _Unwind_Resume(struct _Unwind_Exception *e) {
  SavedRegs s;
  RtlCaptureContext(&s);
  andoc_uw_resume(e, &s);
  abort();
}
ENTRY _Unwind_Reason_Code _Unwind_Resume_or_Rethrow(struct _Unwind_Exception *e) {
  SavedRegs s;
  RtlCaptureContext(&s);
  return andoc_uw_rethrow(e, &s);
}
ENTRY _Unwind_Reason_Code _Unwind_ForcedUnwind(struct _Unwind_Exception *e, _Unwind_Stop_Fn stop, void *arg) {
  SavedRegs s;
  RtlCaptureContext(&s);
  return andoc_uw_forced(e, stop, arg, &s);
}
ENTRY _Unwind_Reason_Code _Unwind_Backtrace(_Unwind_Trace_Fn fn, void *arg) {
  SavedRegs s;
  RtlCaptureContext(&s);
  return andoc_uw_backtrace(fn, arg, &s);
}
