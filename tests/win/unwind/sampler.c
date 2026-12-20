// Asynchronous stack-walk sampler for the Windows fuzz runs (tests/win/fuzz.sh
// with FUZZ_UNWIND=1). Built by mingw gcc and linked into a program whose
// andoc-compiled code lies between uw_text_begin and uw_text_end (the
// objects sampler_begin.c and sampler_end.c, linked before and after it).
//
// A second thread suspends the main thread over and over, takes its context
// and, when it stopped inside andoc code, walks its stack with
// RtlLookupFunctionEntry/RtlVirtualUnwind up to main. The sample can land on
// any instruction, inside a prologue or an epilogue too, so this checks that
// andoc's unwind tables are exact at every instruction: each frame must stay
// inside andoc code until main is reached, and rsp must grow within the
// thread's stack. Fuzz programs finish in a millisecond, so before the real
// run the constructor runs main repeatedly for UW_SAMPLE_MS milliseconds
// (default 300) with stdout sent to NUL, while the sampler works. Results go
// to stderr at exit:
//   unwind sampler: S samples in andoc code, F frames, B bad
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>

void uw_text_begin(void);
void uw_text_end(void);
int main();

static HANDLE main_thread, sampler;
static ULONG_PTR stack_lo, stack_hi;
static volatile LONG stop;
static long samples, frames, nbad;
static char first_bad[200];

static int in_andoc(DWORD64 pc) {
  return pc > (DWORD64)uw_text_begin && pc < (DWORD64)uw_text_end;
}

static void bad(const char *what, DWORD64 pc0, DWORD64 pc, int depth) {
  if (!nbad++)
    snprintf(first_bad, sizeof first_bad, "%s (sample at %p, frame %d at %p)", what,
             (void *)pc0, depth, (void *)pc);
}

static void walk(CONTEXT *c) {
  DWORD64 pc0 = c->Rip, prev_sp = c->Rsp - 1;
  samples++;
  for (int depth = 0; depth < 1000; depth++) {
    DWORD64 pc = c->Rip, sp = c->Rsp, base = 0;
    if (sp <= prev_sp || sp < stack_lo || sp >= stack_hi) {
      bad("rsp out of order or outside the stack", pc0, pc, depth);
      return;
    }
    prev_sp = sp;
    if (!in_andoc(pc)) {
      bad("left andoc code before main", pc0, pc, depth);
      return;
    }
    frames++;
    PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(pc, &base, NULL);
    if (f && base + f->BeginAddress == (DWORD64)main)
      return;
    if (!f) {   // leaf: the return address is at rsp
      c->Rip = *(DWORD64 *)sp;
      c->Rsp = sp + 8;
      continue;
    }
    void *hd;
    DWORD64 est;
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, pc, f, c, &hd, &est, NULL);
  }
  bad("too deep", pc0, c->Rip, 1000);
}

static DWORD WINAPI sample_loop(void *arg) {
  (void)arg;
  while (!stop) {
    if (SuspendThread(main_thread) == (DWORD)-1)
      break;
    CONTEXT c;
    c.ContextFlags = CONTEXT_FULL;
    if (GetThreadContext(main_thread, &c) && in_andoc(c.Rip))
      walk(&c);
    ResumeThread(main_thread);
    SwitchToThread();
  }
  return 0;
}

static void report(void) {
  stop = 1;
  WaitForSingleObject(sampler, INFINITE);
  fprintf(stderr, "unwind sampler: %ld samples in andoc code, %ld frames, %ld bad%s%s\n",
          samples, frames, nbad, nbad ? ": first " : "", first_bad);
}

__attribute__((constructor)) static void start(void) {
  DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &main_thread, 0,
                  FALSE, DUPLICATE_SAME_ACCESS);
  GetCurrentThreadStackLimits(&stack_lo, &stack_hi);
  atexit(report);
  sampler = CreateThread(NULL, 0, sample_loop, NULL, 0, NULL);
  const char *e = getenv("UW_SAMPLE_MS");
  DWORD ms = e ? (DWORD)atoi(e) : 300;
  fflush(stdout);
  int saved = _dup(1), nul = _open("NUL", _O_WRONLY);
  _dup2(nul, 1);
  DWORD t0 = GetTickCount();
  for (int i = 0; i < 100000 && GetTickCount() - t0 < ms; i++)
    main();
  fflush(stdout);
  _dup2(saved, 1);
  _close(nul);
  _close(saved);
}
