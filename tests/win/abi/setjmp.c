// setjmp/longjmp through andoc frames, with the C runtime's _setjmp (frame
// argument 0: longjmp restores the registers and does not unwind, which is
// what the Windows headers' setjmp macro does for andoc). Both halves set
// jump buffers and jump through frames of the other half; values held in
// callee-saved registers across the calls must be right after the jump.
#include "common.h"

typedef struct { u64 p[32]; } __attribute__((aligned(16))) JB;
int _setjmp(JB *, void *);
__attribute__((noreturn)) void longjmp(JB *, int);

extern JB jb_main, jb_callee;
int thrower(int n, double d);
int through(int n, double d);
int catcher(int n);

#ifdef ABI_CALLEE
// Recurses with live values, then calls the other half's thrower.
int through(int n, double d) {
  int a = n * 3, b = n + 11;
  double x = d * 2, y = d + 1;
  if (n == 0)
    return thrower(7, x + y);
  int r = through(n - 1, d + 0.5);
  return r + a + b + (int)(x + y);   // not reached: thrower jumps out
}

// Calls _setjmp itself (returns twice) and catches a jump from the other half.
int catcher(int n) {
  int keep = n * 5 + 1;          // not changed after _setjmp: survives
  volatile int count = 0;
  volatile double acc = 0.5;
  int r = _setjmp(&jb_callee, 0);
  count++;
  acc += r;
  if (r < 3)
    thrower(-(r + 1), acc);     // jumps back here with r + 1
  printf("catcher r=%d count=%d acc=%.17g keep=%d\n", r, (int)count, (double)acc, keep);
  return keep + count;
}
#else
JB jb_main, jb_callee;

int thrower(int n, double d) {
  printf("thrower %d %.17g\n", n, d);
  if (n < 0)
    longjmp(&jb_callee, -n);
  longjmp(&jb_main, n);
}

int main(void) {
  volatile int stage = 0;
  int base = 1234;
  int r = _setjmp(&jb_main, 0);
  stage++;
  printf("main r=%d stage=%d base=%d\n", r, (int)stage, base);
  if (r == 0)
    through(5, 1.25);
  printf("catcher %d\n", catcher(4));
  printf("catcher %d\n", catcher(9));
  return 0;
}
#endif
