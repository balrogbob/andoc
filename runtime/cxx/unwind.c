// unwind.c - the stack unwinder (Itanium C++ ABI, level I).
//
// Frames are walked with the .eh_frame tables, which dl_iterate_phdr finds
// through PT_GNU_EH_FRAME. All that gcc and clang emit is understood.
//
// A module may meet frames whose personality function belongs to another
// unwinder: libstdc++'s calls libgcc_s's _Unwind_GetIP and so on with our
// context, and pthread_exit of glibc unwinds with libgcc_s and calls our
// personality with its context. So the start of the context has libgcc's
// layout, with all registers held by value, and our functions read both kinds.
#include "dwarf.h"
#include <unwind.h>

#if defined(__x86_64__)
enum { NREGS = 17, REG_SP = 7, REG_RA = 16 };
#elif defined(__aarch64__)
enum { NREGS = 97, REG_SP = 31, REG_RA = 30 };
#endif
#define SIGNAL_FRAME ((uint64_t)1 << 63)   // ra is where a signal came, not after a call
#define EXTENDED ((uint64_t)1 << 62)       // by_value is there

typedef struct _Unwind_Context {
  uint64_t reg[NREGS + 1];
  uint64_t cfa;               // the stack pointer in this frame
  uint64_t ra;                // where the frame goes on
  uint64_t lsda, tbase, dbase, func;
  uint64_t flags, version, args_size;
  char by_value[NREGS + 1];
} Context;

// What the entry points of unwind_regs.c saved.
typedef struct {
#if defined(__x86_64__)
  uint64_t rbx, rbp, r12, r13, r14, r15, sp, ra;
#elif defined(__aarch64__)
  uint64_t x19_x30[12], sp, d8_d15[8];
#endif
} SavedRegs;

void andoc_uw_jump(uint64_t *regs, uint64_t ip) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);

// --- Finding the tables ------------------------------------------------------

typedef struct {
  uint32_t type, flags;
  uint64_t offset, vaddr, paddr, filesz, memsz, align;
} Phdr;
struct dl_phdr_info {
  uint64_t addr;
  const char *name;
  const Phdr *phdr;
  uint16_t phnum;
  unsigned long long adds, subs;   // newer C libraries only
};
int dl_iterate_phdr(int (*)(struct dl_phdr_info *, size_t, void *), void *);
enum { PT_LOAD = 1, PT_GNU_EH_FRAME = 0x6474e550 };

typedef struct {
  uint64_t begin, end;        // a segment
  const uint8_t *hdr;         // the module's .eh_frame_hdr, or NULL
} Segment;

// The segments used last. The counters tell whether a module was loaded or
// unloaded since. A thread that finds the lock taken does without.
static Segment cache[8];
static unsigned cache_next;
static unsigned long long cache_adds, cache_subs;
static char cache_lock;

typedef struct {
  uint64_t pc;
  bool first, locked;
  Segment found;
} Search;

static int search_module(struct dl_phdr_info *info, size_t size, void *arg) {
  Search *s = arg;
  if (s->first) {
    s->first = false;
    if (size >= offsetof(struct dl_phdr_info, subs) + sizeof info->subs)
      s->locked = !__atomic_exchange_n(&cache_lock, 1, __ATOMIC_ACQUIRE);
    if (s->locked && (cache_adds != info->adds || cache_subs != info->subs)) {
      memset(cache, 0, sizeof cache);
      cache_adds = info->adds;
      cache_subs = info->subs;
    }
    if (s->locked)
      for (int i = 0; i < 8; i++)
        if (s->pc >= cache[i].begin && s->pc < cache[i].end) {
          s->found = cache[i];
          return 1;
        }
  }
  Segment seg = {0};
  const uint8_t *hdr = NULL;
  for (int i = 0; i < info->phnum; i++) {
    const Phdr *ph = &info->phdr[i];
    uint64_t at = info->addr + ph->vaddr;
    if (ph->type == PT_GNU_EH_FRAME)
      hdr = (const uint8_t *)at;
    else if (ph->type == PT_LOAD && s->pc >= at && s->pc < at + ph->memsz)
      seg = (Segment){at, at + ph->memsz, NULL};
  }
  if (!seg.end)
    return 0;
  seg.hdr = hdr;
  s->found = seg;
  if (s->locked)
    cache[cache_next++ % 8] = seg;
  return 1;
}

typedef struct {
  uint64_t begin, end;        // the function
  uint64_t lsda, personality;
  bool signal;
  uint64_t code_align;
  int64_t data_align;
  uint64_t ra_reg;
  const uint8_t *cie_insns, *cie_end, *insns, *insns_end;
} Fde;

// Reads the length of a CIE or FDE and sets *end. False at the terminator.
static bool read_length(const uint8_t **p, const uint8_t **end) {
  uint64_t len = read_u32(p);
  if (len == 0xffffffff)
    len = read_u64(p);
  *end = *p + len;
  return len != 0;
}

// Reads the FDE at p, if it is one and for a function that contains pc.
static bool read_fde(const uint8_t *p, uint64_t pc, Fde *f) {
  const uint8_t *end;
  if (!read_length(&p, &end))
    return false;
  const uint8_t *id = p;
  uint32_t off = read_u32(&p);
  if (off == 0)   // a CIE
    return false;

  const uint8_t *c = id - off, *cie_end;
  read_length(&c, &cie_end);
  c += 4;
  uint8_t version = read_u8(&c);
  const char *aug = (const char *)c;
  while (*c++)
    ;
  if (version >= 4)
    c += 2;       // address and segment size
  memset(f, 0, sizeof *f);
  f->code_align = read_uleb(&c);
  f->data_align = read_sleb(&c);
  f->ra_reg = version == 1 ? read_u8(&c) : read_uleb(&c);
  uint8_t enc = 0, lsda_enc = PE_OMIT;
  bool z = *aug == 'z';
  if (z) {
    uint64_t len = read_uleb(&c);
    f->cie_insns = c + len;
    aug++;
  }
  for (; *aug; aug++) {
    if (*aug == 'R')
      enc = read_u8(&c);
    else if (*aug == 'L')
      lsda_enc = read_u8(&c);
    else if (*aug == 'S')
      f->signal = true;
    else if (*aug == 'P') {
      uint8_t e = read_u8(&c);
      f->personality = read_encoded(&c, e, 0);
    } else if (*aug != 'B' && *aug != 'G' && !z) {
      return false;   // of unknown length
    }
  }
  if (!z)
    f->cie_insns = c;
  f->cie_end = cie_end;

  f->begin = read_encoded(&p, enc, 0);
  f->end = f->begin + read_encoded(&p, enc & 0x0f, 0);
  if (pc < f->begin || pc >= f->end)
    return false;
  if (z) {
    uint64_t len = read_uleb(&p);
    const uint8_t *q = p;
    p += len;
    f->lsda = read_encoded(&q, lsda_enc, 0);
  }
  f->insns = p;
  f->insns_end = end;
  return true;
}

static bool find_fde(uint64_t pc, Fde *f) {
  Search s = {.pc = pc, .first = true};
  int found = dl_iterate_phdr(search_module, &s);
  if (s.locked)
    __atomic_store_n(&cache_lock, 0, __ATOMIC_RELEASE);
  if (!found || !s.found.hdr)
    return false;
  const uint8_t *hdr = s.found.hdr, *p = hdr + 4;
  if (hdr[0] != 1)
    return false;
  uint64_t base = (uintptr_t)hdr;
  const uint8_t *eh_frame = (const uint8_t *)read_encoded(&p, hdr[1], base);
  uint64_t n = read_encoded(&p, hdr[2], base);
  if (n && hdr[3] == 0x3b) {   // sorted pairs of offsets (function, FDE) from hdr
    const int32_t *t = (const int32_t *)p;
    int64_t at = (int64_t)(pc - base);
    uint64_t lo = 0, hi = n;   // the first that starts after pc
    while (lo < hi) {
      uint64_t mid = (lo + hi) / 2;
      if (t[2 * mid] <= at)
        lo = mid + 1;
      else
        hi = mid;
    }
    return lo && read_fde(hdr + t[2 * (lo - 1) + 1], pc, f);
  }
  for (const uint8_t *q = eh_frame, *end; q; q = end) {
    const uint8_t *next = q;
    if (!read_length(&next, &end))
      break;
    if (read_fde(q, pc, f))
      return true;
  }
  return false;
}

// --- Call frame instructions -------------------------------------------------

// Where the caller's registers are. The numbers of arm64's vector registers
// (64 to 95) follow the first 32 directly.
#if defined(__x86_64__)
enum { NRULES = 17 };
static int rule_of(uint64_t r) { return r < 17 ? (int)r : -1; }
static int reg_of(int rule) { return rule; }
#elif defined(__aarch64__)
enum { NRULES = 64 };
static int rule_of(uint64_t r) { return r < 32 ? (int)r : r >= 64 && r < 96 ? (int)r - 32 : -1; }
static int reg_of(int rule) { return rule < 32 ? rule : rule + 32; }
#endif

enum { R_SAME, R_OFFSET, R_VAL_OFFSET, R_REG, R_EXPR, R_VAL_EXPR, R_UNDEF };

typedef struct {
  uint8_t how[NRULES];
  int64_t val[NRULES];        // an offset from the CFA, a register, or the address of an expression
  const uint8_t *cfa_expr;    // or, if NULL, the CFA is cfa_reg + cfa_off
  uint64_t cfa_reg;
  int64_t cfa_off;
  bool ra_signed;             // arm64: with a pointer authentication code
} Rules;

typedef struct {
  Fde fde;
  Rules rules;
} Frame;

static void set_rule(Rules *r, uint64_t reg, int how, int64_t val) {
  int i = rule_of(reg);
  if (i < 0)
    return;
  r->how[i] = (uint8_t)how;
  r->val[i] = val;
}

// Runs instructions up to the code address pc.
static void run_cfa(const Fde *f, const uint8_t *p, const uint8_t *end, uint64_t pc, Rules *r,
                    const Rules *initial, uint64_t *args_size) {
  Rules saved[6];
  int nsaved = 0;
  uint64_t loc = f->begin, reg, len;
  while (p < end) {
    uint8_t op = read_u8(&p);
    switch (op >> 6) {
    case 1:
      loc += (op & 0x3f) * f->code_align;
      if (loc > pc)
        return;
      continue;
    case 2:
      set_rule(r, op & 0x3f, R_OFFSET, (int64_t)read_uleb(&p) * f->data_align);
      continue;
    case 3:
      op &= 0x3f;
      if (rule_of(op) >= 0)
        set_rule(r, op, initial->how[rule_of(op)], initial->val[rule_of(op)]);
      continue;
    }
    switch (op) {
    case 0x00: break;                                               // nop
    case 0x01: loc = read_encoded(&p, 0, 0); break;                 // set_loc
    case 0x02: loc += read_u8(&p) * f->code_align; break;           // advance_loc1
    case 0x03: loc += read_u16(&p) * f->code_align; break;          // advance_loc2
    case 0x04: loc += read_u32(&p) * f->code_align; break;          // advance_loc4
    case 0x05:                                                      // offset_extended
      reg = read_uleb(&p);
      set_rule(r, reg, R_OFFSET, (int64_t)read_uleb(&p) * f->data_align);
      break;
    case 0x06:                                                      // restore_extended
      reg = read_uleb(&p);
      if (rule_of(reg) >= 0)
        set_rule(r, reg, initial->how[rule_of(reg)], initial->val[rule_of(reg)]);
      break;
    case 0x07: set_rule(r, read_uleb(&p), R_UNDEF, 0); break;       // undefined
    case 0x08: set_rule(r, read_uleb(&p), R_SAME, 0); break;        // same_value
    case 0x09:                                                      // register
      reg = read_uleb(&p);
      set_rule(r, reg, R_REG, (int64_t)read_uleb(&p));
      break;
    case 0x0a:                                                      // remember_state
      if (nsaved == 6)
        abort();
      saved[nsaved++] = *r;
      break;
    case 0x0b:                                                      // restore_state
      if (nsaved)
        *r = saved[--nsaved];
      break;
    case 0x0c:                                                      // def_cfa
      r->cfa_reg = read_uleb(&p);
      r->cfa_off = (int64_t)read_uleb(&p);
      r->cfa_expr = NULL;
      break;
    case 0x0d: r->cfa_reg = read_uleb(&p); r->cfa_expr = NULL; break;   // def_cfa_register
    case 0x0e: r->cfa_off = (int64_t)read_uleb(&p); break;          // def_cfa_offset
    case 0x0f:                                                      // def_cfa_expression
      r->cfa_expr = p;
      len = read_uleb(&p);
      p += len;
      break;
    case 0x10: case 0x16:                                           // expression, val_expression
      reg = read_uleb(&p);
      set_rule(r, reg, op == 0x10 ? R_EXPR : R_VAL_EXPR, (int64_t)(uintptr_t)p);
      len = read_uleb(&p);
      p += len;
      break;
    case 0x11:                                                      // offset_extended_sf
      reg = read_uleb(&p);
      set_rule(r, reg, R_OFFSET, read_sleb(&p) * f->data_align);
      break;
    case 0x12:                                                      // def_cfa_sf
      r->cfa_reg = read_uleb(&p);
      r->cfa_off = read_sleb(&p) * f->data_align;
      r->cfa_expr = NULL;
      break;
    case 0x13: r->cfa_off = read_sleb(&p) * f->data_align; break;   // def_cfa_offset_sf
    case 0x14:                                                      // val_offset
      reg = read_uleb(&p);
      set_rule(r, reg, R_VAL_OFFSET, (int64_t)read_uleb(&p) * f->data_align);
      break;
    case 0x15:                                                      // val_offset_sf
      reg = read_uleb(&p);
      set_rule(r, reg, R_VAL_OFFSET, read_sleb(&p) * f->data_align);
      break;
    case 0x2d: r->ra_signed = !r->ra_signed; break;                 // AARCH64_negate_ra_state
    case 0x2e: *args_size = read_uleb(&p); break;                   // GNU_args_size
    case 0x2f:                                                      // GNU_negative_offset_extended
      reg = read_uleb(&p);
      set_rule(r, reg, R_OFFSET, -(int64_t)read_uleb(&p) * f->data_align);
      break;
    default:
      abort();
    }
    if (op >= 0x01 && op <= 0x04 && loc > pc)
      return;
  }
}

static uint64_t get_reg(const Context *c, uint64_t r) {
  if (r > NREGS)
    abort();
  if (c->flags & EXTENDED && c->by_value[r])
    return c->reg[r];
  return *(uint64_t *)c->reg[r];
}

// The value of the DWARF expression at p (its length first), run with the
// given value on the stack.
static uint64_t eval(const uint8_t *p, const Context *c, uint64_t first) {
  uint64_t st[64], a, b;
  int n = 1;
  st[0] = first;
  uint64_t len = read_uleb(&p);
  const uint8_t *end = p + len;
  while (p < end) {
    uint8_t op = read_u8(&p);
    if (n < 1 || n > 62)
      abort();
    if (op >= 0x30 && op <= 0x4f) {          // lit
      st[n++] = op - 0x30;
      continue;
    }
    if (op >= 0x50 && op <= 0x6f) {          // reg
      st[n++] = get_reg(c, op - 0x50);
      continue;
    }
    if (op >= 0x70 && op <= 0x8f) {          // breg
      st[n++] = get_reg(c, op - 0x70) + (uint64_t)read_sleb(&p);
      continue;
    }
    switch (op) {
    case 0x03: case 0x0e: case 0x0f: st[n++] = read_u64(&p); break;   // addr, const8u, const8s
    case 0x06: st[n - 1] = *(uint64_t *)st[n - 1]; break;             // deref
    case 0x94:                                                        // deref_size
      a = st[n - 1];
      switch (read_u8(&p)) {
      case 1: st[n - 1] = *(uint8_t *)a; break;
      case 2: st[n - 1] = *(uint16_t *)a; break;
      case 4: st[n - 1] = *(uint32_t *)a; break;
      default: st[n - 1] = *(uint64_t *)a; break;
      }
      break;
    case 0x08: st[n++] = read_u8(&p); break;
    case 0x09: st[n++] = (uint64_t)(int64_t)read_s8(&p); break;
    case 0x0a: st[n++] = read_u16(&p); break;
    case 0x0b: st[n++] = (uint64_t)(int64_t)read_s16(&p); break;
    case 0x0c: st[n++] = read_u32(&p); break;
    case 0x0d: st[n++] = (uint64_t)(int64_t)read_s32(&p); break;
    case 0x10: st[n++] = read_uleb(&p); break;
    case 0x11: st[n++] = (uint64_t)read_sleb(&p); break;
    case 0x12: st[n] = st[n - 1]; n++; break;                         // dup
    case 0x13: n--; break;                                            // drop
    case 0x14: st[n] = n > 1 ? st[n - 2] : 0; n++; break;             // over
    case 0x15:                                                        // pick
      a = read_u8(&p);
      if ((int)a >= n)
        abort();
      st[n] = st[n - 1 - (int)a];
      n++;
      break;
    case 0x16:                                                        // swap
    case 0x17: {                                                      // rot
      int k = op - 0x16 + 2;
      if (n < k)
        abort();
      a = st[n - 1];
      for (int i = 1; i < k; i++)
        st[n - i] = st[n - i - 1];
      st[n - k] = a;
      break;
    }
    case 0x19: if ((int64_t)st[n - 1] < 0) st[n - 1] = -st[n - 1]; break;
    case 0x1f: st[n - 1] = -st[n - 1]; break;
    case 0x20: st[n - 1] = ~st[n - 1]; break;
    case 0x23: st[n - 1] += read_uleb(&p); break;                     // plus_uconst
    case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x1e: case 0x21: case 0x22: case 0x24:
    case 0x25: case 0x26: case 0x27: case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e:
      if (n < 2)
        abort();
      b = st[--n];
      a = st[n - 1];
      switch (op) {
      case 0x1a: a &= b; break;
      case 0x1b: a = b ? (uint64_t)((int64_t)a / (int64_t)b) : 0; break;
      case 0x1c: a -= b; break;
      case 0x1d: a = b ? a % b : 0; break;
      case 0x1e: a *= b; break;
      case 0x21: a |= b; break;
      case 0x22: a += b; break;
      case 0x24: a <<= b; break;
      case 0x25: a >>= b; break;
      case 0x26: a = (uint64_t)((int64_t)a >> b); break;
      case 0x27: a ^= b; break;
      case 0x29: a = a == b; break;
      case 0x2a: a = (int64_t)a >= (int64_t)b; break;
      case 0x2b: a = (int64_t)a > (int64_t)b; break;
      case 0x2c: a = (int64_t)a <= (int64_t)b; break;
      case 0x2d: a = (int64_t)a < (int64_t)b; break;
      case 0x2e: a = a != b; break;
      }
      st[n - 1] = a;
      break;
    case 0x2f: a = (uint64_t)(int64_t)read_s16(&p); p += (int64_t)a; break;   // skip
    case 0x28:                                                        // bra
      a = (uint64_t)(int64_t)read_s16(&p);
      if (st[--n])
        p += (int64_t)a;
      break;
    case 0x90: st[n++] = get_reg(c, read_uleb(&p)); break;            // regx
    case 0x92:                                                        // bregx
      a = get_reg(c, read_uleb(&p));
      st[n++] = a + (uint64_t)read_sleb(&p);
      break;
    case 0x96: break;                                                 // nop
    case 0xf1: a = read_u8(&p); st[n++] = read_encoded(&p, (uint8_t)a, 0); break;   // GNU_encoded_addr
    default:
      abort();
    }
  }
  if (n < 1)
    abort();
  return st[n - 1];
}

// --- Frames --------------------------------------------------------------------

// A signal handler returns to code of the kernel or the C library that may
// have no table. *at is then where the interrupted registers are.
#if defined(__x86_64__)
// mov $15, %rax; syscall
static bool is_sigreturn(uint64_t pc) {
  static const uint8_t code[9] = {0x48, 0xc7, 0xc0, 0x0f, 0, 0, 0, 0x0f, 0x05};
  return !__builtin_memcmp((void *)pc, code, 9);
}
static void leave_signal_frame(Context *c) {
  static const uint8_t order[17] = {8, 9, 10, 11, 12, 13, 14, 15, 5, 4, 6, 3, 1, 0, 2, 7, 16};
  uint64_t *g = (uint64_t *)(c->cfa + 40);   // ucontext_t.uc_mcontext.gregs
  for (int i = 0; i < 17; i++)
    c->reg[order[i]] = g[i];
  c->ra = c->reg[REG_RA];
}
#elif defined(__aarch64__)
// mov x8, #139; svc #0
static bool is_sigreturn(uint64_t pc) {
  return (pc & 3) == 0 && ((uint32_t *)pc)[0] == 0xd2801168 && ((uint32_t *)pc)[1] == 0xd4000001;
}
static void leave_signal_frame(Context *c) {
  uint64_t *g = (uint64_t *)(c->cfa + 128 + 184);   // siginfo_t; ucontext_t.uc_mcontext.regs
  for (int i = 0; i < 32; i++)                      // x0 to x30, sp
    c->reg[i] = g[i];
  c->ra = g[32];
  uint32_t *fp = (uint32_t *)(c->cfa + 128 + 464);  // its __reserved, an fpsimd_context
  if (fp[0] == 0x46508001)
    for (int i = 0; i < 32; i++)
      c->reg[64 + i] = *(uint64_t *)(fp + 4 + 4 * i);
}
uint64_t andoc_uw_strip(uint64_t);
#endif

// Finds the tables of the frame c. _URC_END_OF_STACK: there are none.
static _Unwind_Reason_Code find_frame(Context *c, Frame *f) {
  c->lsda = c->func = c->args_size = 0;
  if (!c->ra)
    return _URC_END_OF_STACK;
  uint64_t pc = c->ra - !(c->flags & SIGNAL_FRAME);
  if (!find_fde(pc, &f->fde))
    return _URC_END_OF_STACK;
  memset(&f->rules, 0, sizeof f->rules);
  run_cfa(&f->fde, f->fde.cie_insns, f->fde.cie_end, ~(uint64_t)0, &f->rules, &f->rules, &c->args_size);
  Rules initial = f->rules;
  run_cfa(&f->fde, f->fde.insns, f->fde.insns_end, pc, &f->rules, &initial, &c->args_size);
  c->lsda = f->fde.lsda;
  c->func = f->fde.begin;
  return _URC_NO_REASON;
}

// From the frame c to its caller.
static void leave_frame(Context *c, const Frame *f) {
  const Rules *r = &f->rules;
  uint64_t cfa = r->cfa_expr ? eval(r->cfa_expr, c, 0) : get_reg(c, r->cfa_reg) + (uint64_t)r->cfa_off;
  uint64_t val[NRULES];
  for (int i = 0; i < NRULES; i++) {
    uint64_t at = cfa + (uint64_t)r->val[i];
    switch (r->how[i]) {
    case R_SAME: val[i] = c->reg[reg_of(i)]; break;
    case R_OFFSET: val[i] = *(uint64_t *)at; break;
    case R_VAL_OFFSET: val[i] = at; break;
    case R_REG: val[i] = get_reg(c, (uint64_t)r->val[i]); break;
    case R_EXPR: val[i] = *(uint64_t *)eval((const uint8_t *)r->val[i], c, cfa); break;
    case R_VAL_EXPR: val[i] = eval((const uint8_t *)r->val[i], c, cfa); break;
    default: val[i] = 0; break;
    }
  }
  for (int i = 0; i < NRULES; i++)
    c->reg[reg_of(i)] = val[i];
  if (r->how[REG_SP] == R_SAME)
    c->reg[REG_SP] = cfa;
  c->cfa = c->reg[REG_SP];
  c->ra = rule_of(f->fde.ra_reg) >= 0 ? val[rule_of(f->fde.ra_reg)] : 0;
#if defined(__aarch64__)
  if (r->ra_signed)
    c->ra = c->reg[REG_RA] = andoc_uw_strip(c->ra);
#endif
  c->flags = EXTENDED | (f->fde.signal ? SIGNAL_FRAME : 0);
}

// Signal frames without a table are left here, so that the caller sees only
// frames that find_frame knows.
static _Unwind_Reason_Code next_frame(Context *c, Frame *f) {
  _Unwind_Reason_Code rc = find_frame(c, f);
  if (rc != _URC_END_OF_STACK || !c->ra || !is_sigreturn(c->ra))
    return rc;
  leave_signal_frame(c);
  c->cfa = c->reg[REG_SP];
  c->flags |= SIGNAL_FRAME;
  return find_frame(c, f);
}

// The frame that called the entry point.
static void first_frame(Context *c, const SavedRegs *s) {
  memset(c, 0, sizeof *c);
  memset(c->by_value, 1, sizeof c->by_value);
  c->flags = EXTENDED;
#if defined(__x86_64__)
  c->reg[3] = s->rbx;
  c->reg[6] = s->rbp;
  c->reg[12] = s->r12;
  c->reg[13] = s->r13;
  c->reg[14] = s->r14;
  c->reg[15] = s->r15;
  c->ra = s->ra;
#elif defined(__aarch64__)
  memcpy(&c->reg[19], s->x19_x30, sizeof s->x19_x30);
  memcpy(&c->reg[72], s->d8_d15, sizeof s->d8_d15);
  c->ra = s->x19_x30[11];
#endif
  c->cfa = c->reg[REG_SP] = s->sp;
}

static void enter_landing_pad(Context *c) __attribute__((noreturn));
static void enter_landing_pad(Context *c) {
  c->reg[REG_SP] += c->args_size;   // the arguments that the call left pushed
  andoc_uw_jump(c->reg, c->ra);
}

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

_Unwind_Word _Unwind_GetGR(Context *c, int r) { return get_reg(c, (uint64_t)r); }
void _Unwind_SetGR(Context *c, int r, _Unwind_Word v) {
  if (r < 0 || r > NREGS)
    abort();
  if (c->flags & EXTENDED && c->by_value[r])
    c->reg[r] = v;
  else
    *(uint64_t *)c->reg[r] = v;
}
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

void *_Unwind_FindEnclosingFunction(void *pc) {
  Fde f;
  return find_fde((uintptr_t)pc - 1, &f) ? (void *)f.begin : NULL;
}
