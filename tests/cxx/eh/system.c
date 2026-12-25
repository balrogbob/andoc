// system.c - threads, backtraces, forced unwinding, signal frames and frames
// of odd shape.
#include "eh.h"
#include <pthread.h>
#include <signal.h>
#include <unwind.h>

// --- Threads: each has its own exceptions in flight.
static NOINLINE int dig(int n, int v) {
  int r = 0;
  if (n == 0)
    throw_int(v);
  TRY {
    r = dig(n - 1, v);
  } CLEANUP(v++;)
  return r + 1;
}
static void *worker(void *arg) {
  long id = (long)arg, sum = 0;
  for (int i = 0; i < 500; i++)
    TRY {
      dig(i % 13, (int)id * 1000 + i);
    } CATCH(_ZTIi, sum += *(int *)e;)
  return (void *)sum;
}
static void threads(void) {
  pthread_t t[8];
  for (long i = 0; i < 8; i++)
    pthread_create(&t[i], NULL, worker, (void *)i);
  for (int i = 0; i < 8; i++) {
    void *r;
    pthread_join(t[i], &r);
    printf("thread %d: %ld\n", i, (long)r);
  }
}

// --- _Unwind_Backtrace: counts the frames up to main.
extern int main(void);
typedef struct { int frames, ours; unsigned long cfa; int ordered; } Trace;
static _Unwind_Reason_Code step(struct _Unwind_Context *c, void *arg) {
  Trace *t = arg;
  unsigned long cfa = _Unwind_GetCFA(c);
  if (cfa < t->cfa)
    t->ordered = 0;
  t->cfa = cfa;
  t->frames++;
  if (_Unwind_GetRegionStart(c) == (_Unwind_Ptr)main)
    t->ours = t->frames;
  return _URC_NO_REASON;
}
static NOINLINE int trace(int n) {
  if (n > 0)
    return trace(n - 1) + 1;
  Trace t = {.ordered = 1};
  _Unwind_Backtrace(step, &t);
  printf("main is frame %d, stack in order: %d\n", t.ours, t.ordered);
  return 0;
}

// --- _Unwind_ForcedUnwind: runs the cleanups, not the handlers of types.
static _Unwind_Reason_Code stop(int version, _Unwind_Action actions, _Unwind_Exception_Class cls,
                                struct _Unwind_Exception *x, struct _Unwind_Context *c, void *arg) {
  extern void exit(int) __attribute__((noreturn));
  if (_Unwind_GetRegionStart(c) == (_Unwind_Ptr)main || actions & _UA_END_OF_STACK) {
    puts("reached main");
    fflush(stdout);
    exit(0);
  }
  return _URC_NO_REASON;
}
static struct _Unwind_Exception forced;
static NOINLINE void force(void) {
  TRY {
    TRY {
      _Unwind_ForcedUnwind(&forced, stop, NULL);
    } CATCH(_ZTIi, puts("wrong");)
  } CLEANUP(puts("forced cleanup");)
}

// --- A throw from a signal handler, through the signal's frame.
static void on_signal(int sig) { throw_long(sig); }
static NOINLINE int fault(volatile int *p) { return *p; }
static void signals(void) {
  struct sigaction sa = {.sa_handler = on_signal, .sa_flags = SA_NODEFER};
  sigaction(SIGSEGV, &sa, NULL);
  for (int i = 0; i < 3; i++)
    TRY {
      fault((volatile int *)8);
      puts("no fault");
    } CATCH(_ZTIl, printf("signal %ld\n", *(long *)e);)
}

// --- Frames.
static NOINLINE double odd(int n, ...) {
  va_list ap;
  va_start(ap, n);
  char vla[n * 50 + 1];
  char *a = __builtin_alloca(n * 100 + 1);
  memset(vla, n, sizeof vla);
  memset(a, n, n * 100 + 1);
  double sum = 0;
  TRY {
    for (int i = 0; i < n; i++) {
      double v = va_arg(ap, double);
      if (v < 0)
        throw_double(v);
      sum += v;
    }
  } CATCH(_ZTId, printf("negative %g, %d %d\n", *(double *)e, vla[n * 50], a[n * 100]);)
  va_end(ap);
  return sum;
}
static NOINLINE int huge(int n) {
  volatile char frame[300000];
  frame[0] = (char)n;
  frame[299999] = 7;
  if (n == 0)
    throw_int(77);
  int r = huge(n - 1);
  return r + frame[299999];
}
static NOINLINE int many(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k) {
  if (k)
    throw_int(a + b + c + d + e + f + g + h + i + j + k);
  return 1;
}

int main(void) {
  threads();
  trace(0);
  trace(20);
  signals();
  printf("%g\n", odd(4, 1.0, 2.0, 3.0, 4.0));
  printf("%g\n", odd(4, 1.0, 2.0, -3.0, 4.0));
  TRY { huge(5); } CATCH(_ZTIi, printf("huge %d\n", *(int *)e);)
  TRY {
    many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0);
    many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11);
  } CATCH(_ZTIi, printf("stack arguments %d\n", *(int *)e);)
  force();
}
