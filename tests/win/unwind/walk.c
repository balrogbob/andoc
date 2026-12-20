// Stack walking through andoc frames with the Windows unwind tables, built and
// linked by andoc alone (its PE linker makes .pdata and the exception
// directory), so it also runs natively on Windows without mingw:
//
//  1. RtlCaptureContext + RtlLookupFunctionEntry + RtlVirtualUnwind from a
//     deep point, frame by frame up to main: each frame must be in the
//     expected function, rsp must grow, and frames with a frame pointer must
//     report it as the establisher frame.
//  2. RtlCaptureStackBackTrace from the same point: the same return
//     addresses.
//  3. msvcrt's own _setjmp(buf, frame) with frame = __builtin_frame_address(0)
//     and its longjmp through andoc frames: longjmp unwinds with RtlUnwind,
//     which reads .pdata (this failed with STATUS_BAD_FUNCTION_TABLE under x64
//     emulation on Windows on Arm while andoc emitted no unwind tables).
//
// The chain covers every prologue shape: callee-saved integer and xmm
// registers live across calls, a frame of 600000 bytes (page probes), alloca and
// a VLA (frame pointer), a variadic function, many arguments, an aggregate
// result. Prints "walk: OK" and exits 0 on success.
#include <stdio.h>
#include <string.h>

typedef unsigned long long u64;
typedef struct { unsigned begin, end, unwind; } RuntimeFunction;

// CONTEXT (x64): 1232 bytes, 16-byte aligned; offsets of the fields used.
#define CTX_SIZE 1232
#define CTX_RSP 0x98
#define CTX_RIP 0xF8
typedef struct { _Alignas(16) unsigned char b[CTX_SIZE]; } Context;

void RtlCaptureContext(Context *c);
RuntimeFunction *RtlLookupFunctionEntry(u64 pc, u64 *image_base, void *history);
void *RtlVirtualUnwind(unsigned type, u64 image_base, u64 pc, RuntimeFunction *f, Context *c,
                       void **handler_data, u64 *establisher, void *ctx_pointers);
unsigned short RtlCaptureStackBackTrace(unsigned skip, unsigned n, void **frames, unsigned *hash);
// msvcrt's own _setjmp and longjmp, looked up at run time: the default
// runtime links andoc's versions under those names.
void *LoadLibraryA(const char *name);
void *GetProcAddress(void *module, const char *name);
static int (*ms_setjmp)(void *buf, void *frame);
static void (*ms_longjmp)(void *buf, int value);

static u64 ctx_get(Context *c, int off) { u64 v; memcpy(&v, c->b + off, 8); return v; }
static void ctx_set(Context *c, int off, u64 v) { memcpy(c->b + off, &v, 8); }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

// Expected frames, innermost first (walker itself is frame 0).
typedef struct { const char *name; void *fn; } Expect;
typedef struct { long long a, b, c; double d; } Big;   // returned through a hidden pointer
int walker(int);
static Big f_sret(int);
int f_sret_caller(int);
int f_many(int, int, int, int, int, int, int, int, int, int, double, double);
int f_var(int, ...);
int f_vla(int);
int f_big(int);
int f_regs(int);
int main(void);
static Expect expect[] = {
  {"walker", (void *)walker}, {"f_sret", (void *)f_sret},
  {"f_sret_caller", (void *)f_sret_caller},
  {"f_many", (void *)f_many}, {"f_var", (void *)f_var}, {"f_vla", (void *)f_vla},
  {"f_big", (void *)f_big}, {"f_regs", (void *)f_regs}, {"main", (void *)main},
};
#define NEXPECT (int)(sizeof(expect) / sizeof(expect[0]))

volatile void *vla_frame;   // __builtin_frame_address(0) of f_vla
static void *walk_rips[32];

__attribute__((noinline)) int walker(int x) {
  Context c;
  RtlCaptureContext(&c);
  u64 prev_rsp = 0;
  int depth = 0;
  for (; depth < 32; depth++) {
    u64 rip = ctx_get(&c, CTX_RIP), rsp = ctx_get(&c, CTX_RSP), base = 0;
    walk_rips[depth] = (void *)rip;
    CHECK(rsp > prev_rsp, "frame %d: rsp 0x%llx not above 0x%llx", depth, rsp, prev_rsp);
    prev_rsp = rsp;
    RuntimeFunction *f = RtlLookupFunctionEntry(rip, &base, 0);
    if (!f) {
      CHECK(0, "frame %d: no function entry for rip 0x%llx", depth, rip);
      break;
    }
    void *begin = (void *)(base + f->begin);
    if (depth < NEXPECT)
      CHECK(begin == expect[depth].fn, "frame %d: in function at %p, expected %s at %p",
            depth, begin, expect[depth].name, expect[depth].fn);
    if (begin == (void *)main)
      break;
    void *hd;
    u64 est = 0;
    RtlVirtualUnwind(0, base, rip, f, &c, &hd, &est, 0);
    if (begin == (void *)f_vla)
      CHECK(est == (u64)vla_frame, "f_vla: establisher frame 0x%llx, frame address %p", est,
            (void *)vla_frame);
  }
  CHECK(depth == NEXPECT - 1, "walk reached depth %d, expected %d", depth, NEXPECT - 1);

  void *bt[32];
  int n = RtlCaptureStackBackTrace(0, 32, bt, 0);
  CHECK(n >= NEXPECT, "RtlCaptureStackBackTrace: %d frames, expected at least %d", n, NEXPECT);
  // Frame 0 is inside walker (after the call above); the callers' return
  // addresses must be the ones the manual walk found. Under x64 emulation on
  // Windows on Arm, RtlCaptureStackBackTrace reports extra frames first (its
  // own or a thunk's), so line the two lists up on walker's caller first.
  int s = 0;
  while (s < 3 && 1 + s < n && bt[1 + s] != walk_rips[1])
    s++;
  CHECK(s < 3, "backtrace: walker's caller %p not among the first frames", walk_rips[1]);
  for (int i = 1; i < NEXPECT && i + s < n; i++)
    CHECK(bt[i + s] == walk_rips[i], "backtrace frame %d: %p, walk found %p", i, bt[i + s], walk_rips[i]);
  return x + 1;
}

__attribute__((noinline)) static Big f_sret(int x) {
  Big r = {x, x + 1, x + 2, x * 0.5};
  r.a += walker(x);
  return r;
}
__attribute__((noinline)) int f_sret_caller(int x) {
  Big b = f_sret(x);
  return (int)(b.a + b.b + b.c + b.d);
}

__attribute__((noinline)) int f_many(int a, int b, int c, int d, int e, int f, int g, int h, int i,
                                     int j, double k, double l) {
  return f_sret_caller(a + b + c + d + e + f + g + h + i + j + (int)(k + l)) + a - j;
}

__attribute__((noinline)) int f_var(int n, ...) {
  __builtin_va_list ap;
  __builtin_va_start(ap, n);
  int s = 0;
  for (int i = 0; i < n; i++)
    s += __builtin_va_arg(ap, int);
  double d = __builtin_va_arg(ap, double);
  __builtin_va_end(ap);
  return f_many(s, 1, 2, 3, 4, 5, 6, 7, 8, 9, d, 0.25) + n;
}

__attribute__((noinline)) int f_vla(int n) {
  vla_frame = __builtin_frame_address(0);
  volatile char v[n];
  volatile char *p = __builtin_alloca(n + 100);
  v[0] = 1;
  p[0] = 2;
  int r = f_var(3, n, (int)v[0], (int)p[0], 1.5);
  return r + v[n - 1] + p[n];
}

// 600000 bytes: over the 512 KiB that UWOP_ALLOC_LARGE can scale by 8, so
// the 32-bit form is used, and the page probe runs.
__attribute__((noinline)) int f_big(int x) {
  volatile char big[600000];
  big[0] = (char)x;
  big[599999] = 3;
  return f_vla(x + 10) + big[0] + big[599999];
}

volatile int seed = 3;
volatile double dseed = 1.25;

// Many integer and floating values live across the call: at -O2 they sit in
// callee-saved registers (rbx rbp rdi rsi r12-r15, xmm6-xmm15).
__attribute__((noinline)) int f_regs(int x) {
  long a = seed + x, b = seed * 2, c = seed * 3, d = seed * 5, e = seed * 7, f = seed * 11,
       g = seed * 13, h = seed * 17, i = seed * 19;
  double p = dseed, q = dseed * 2, r = dseed * 3, s = dseed * 4, t = dseed * 5, u = dseed * 6,
         v = dseed * 7, w = dseed * 8, y = dseed * 9, z = dseed * 10;
  int k = f_big(x);
  long sum = a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8 + i * 9;
  double ds = p + q * 2 + r * 3 + s * 4 + t * 5 + u * 6 + v * 7 + w * 8 + y * 9 + z * 10;
  CHECK(sum == 3 + x + 3 * (2 * 2 + 3 * 3 + 5 * 4 + 7 * 5 + 11 * 6 + 13 * 7 + 17 * 8 + 19 * 9),
        "f_regs: integer values changed across the call");
  CHECK(ds == 1.25 * (1 + 4 + 9 + 16 + 25 + 36 + 49 + 64 + 81 + 100),
        "f_regs: floating values changed across the call");
  return k + (int)sum;
}

// --- msvcrt _setjmp(buf, frame) / longjmp through andoc frames ------------

static _Alignas(16) unsigned char jb[256];
static int jumped;

__attribute__((noinline)) static int lj_deep(int n) {
  volatile char pad[6000];
  pad[0] = (char)n;
  if (n == 0)
    ms_longjmp(jb, 42);
  return lj_deep(n - 1) + pad[0];
}

__attribute__((noinline)) static int lj_vla(int n) {
  volatile char v[n + 1];
  v[0] = 1;
  return lj_deep(n) + v[0];
}

// _setjmp is called through a pointer, which the compiler does not know
// returns twice: no expression temporary may live across the call, so its
// result goes straight into a switch.
__attribute__((noinline)) static int setjmp_test(void) {
  volatile long kept = 1234;
  switch (ms_setjmp(jb, __builtin_frame_address(0))) {
  case 0:
    lj_vla(5);
    return -1;
  case 42:
    jumped = 42;
    break;
  default:
    jumped = -3;
    break;
  }
  return kept == 1234 ? jumped : -2;
}

int main(void) {
  setvbuf(stdout, 0, _IONBF, 0);
  int r = f_regs(1);
  CHECK(r != 0, "chain returned 0");
  void *msvcrt = LoadLibraryA("msvcrt.dll");
  CHECK(msvcrt, "LoadLibraryA(msvcrt.dll) failed");
  if (msvcrt) {
    ms_setjmp = (int (*)(void *, void *))GetProcAddress(msvcrt, "_setjmp");
    ms_longjmp = (void (*)(void *, int))GetProcAddress(msvcrt, "longjmp");
  }
  CHECK(ms_setjmp && ms_longjmp, "msvcrt _setjmp/longjmp not found");
  if (fails)
    return 1;
  int s = setjmp_test();
  CHECK(s == 42 && jumped == 42, "msvcrt longjmp: setjmp_test returned %d", s);
  if (fails)
    return 1;
  printf("walk: OK\n");
  return 0;
}
