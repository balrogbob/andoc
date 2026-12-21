// C++ exceptions through andoc frames (tests/win/unwind_check.sh). mingw-w64
// g++ uses SEH unwinding, which walks the stack with the .pdata/.xdata
// tables, so a throw from g++ code called by andoc code, caught by g++ code
// that called andoc code, unwinds through every andoc frame in between and
// restores the callee-saved registers from where andoc's unwind info says
// they are.
//
//   main (g++, sentinels in rbx rsi rdi r12-r15 xmm6-xmm15)
//     -> a_top (andoc, values live in callee-saved registers)
//        -> cxx_catch (g++, try/catch)
//           -> a_chain ... a_sret (andoc: every prologue shape) -> cxx_throw
//        after cxx_catch returns, a_top checks its values (restored by the
//        unwinder through the andoc frames), then calls a_chain again
//        outside any try, so the exception goes through a_top to main.
#include <cstdio>

extern "C" {
int a_top(int x);
int a_chain(int x);
extern volatile int andoc_bad;
extern volatile int andoc_depth;
void cxx_throw(int v);
int cxx_catch(int (*fn)(int), int arg);
}

struct Boom {
  int v;
};

extern "C" void cxx_throw(int v) { throw Boom{v}; }

extern "C" int cxx_catch(int (*fn)(int), int arg) {
  try {
    return fn(arg);
  } catch (Boom &b) {
    return 1000 + b.v;
  }
}

volatile long long vl[7] = {0x1111111111111111, 0x2222222222222222, 0x3333333333333333,
                       0x4444444444444444, 0x5555555555555555, 0x6666666666666666,
                       0x7777777777777777};
volatile double vd[10] = {6.5, 7.5, 8.5, 9.5, 10.5, 11.5, 12.5, 13.5, 14.5, 15.5};

int main() {
  int fails = 0;
  register long long rbx asm("rbx") = vl[0];
  register long long rsi asm("rsi") = vl[1];
  register long long rdi asm("rdi") = vl[2];
  register long long r12 asm("r12") = vl[3];
  register long long r13 asm("r13") = vl[4];
  register long long r14 asm("r14") = vl[5];
  register long long r15 asm("r15") = vl[6];
  register double x6 asm("xmm6") = vd[0];
  register double x7 asm("xmm7") = vd[1];
  register double x8 asm("xmm8") = vd[2];
  register double x9 asm("xmm9") = vd[3];
  register double x10 asm("xmm10") = vd[4];
  register double x11 asm("xmm11") = vd[5];
  register double x12 asm("xmm12") = vd[6];
  register double x13 asm("xmm13") = vd[7];
  register double x14 asm("xmm14") = vd[8];
  register double x15 asm("xmm15") = vd[9];
  asm volatile("" : "+r"(rbx), "+r"(rsi), "+r"(rdi), "+r"(r12), "+r"(r13), "+r"(r14), "+r"(r15));
  asm volatile("" : "+x"(x6), "+x"(x7), "+x"(x8), "+x"(x9), "+x"(x10), "+x"(x11), "+x"(x12),
               "+x"(x13), "+x"(x14), "+x"(x15));
  int caught = 0;
  try {
    a_top(5);
    std::printf("FAIL: no exception reached main\n");
    fails++;
  } catch (Boom &b) {
    caught = b.v;
  }
  asm volatile("" : "+r"(rbx), "+r"(rsi), "+r"(rdi), "+r"(r12), "+r"(r13), "+r"(r14), "+r"(r15));
  asm volatile("" : "+x"(x6), "+x"(x7), "+x"(x8), "+x"(x9), "+x"(x10), "+x"(x11), "+x"(x12),
               "+x"(x13), "+x"(x14), "+x"(x15));
  long long gv[7] = {rbx, rsi, rdi, r12, r13, r14, r15};
  double xv[10] = {x6, x7, x8, x9, x10, x11, x12, x13, x14, x15};
  static const char *gn[7] = {"rbx", "rsi", "rdi", "r12", "r13", "r14", "r15"};
  for (int i = 0; i < 7; i++)
    if (gv[i] != vl[i]) {
      std::printf("FAIL: %s = %llx after the catch, expected %llx\n", gn[i], gv[i], (long long)vl[i]);
      fails++;
    }
  for (int i = 0; i < 10; i++)
    if (xv[i] != vd[i]) {
      std::printf("FAIL: xmm%d = %g after the catch, expected %g\n", i + 6, xv[i], (double)vd[i]);
      fails++;
    }
  if (caught != 77) {
    std::printf("FAIL: caught %d, expected 77\n", caught);
    fails++;
  }
  if (andoc_bad) {
    std::printf("FAIL: andoc side reported %d\n", andoc_bad);
    fails++;
  }
  if (andoc_depth != 2) {
    std::printf("FAIL: andoc chain reached the throw %d times, expected 2\n", andoc_depth);
    fails++;
  }
  if (fails)
    return 1;
  std::printf("cxx: OK\n");
  return 0;
}
