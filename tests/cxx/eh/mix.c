// mix.c - exceptions between andoc's functions and those of mix.cpp.
#include "eh.h"

void cpp_main(void);
void cpp_frame(void (*f)(int, int), int kind, int v);

void c_throw(int kind, int v) {
  if (kind == 0)
    throw_int(v);
  if (kind == 1)
    throw_long(v);
  throw_double(v);
}

void c_calls(void (*f)(int), int v) {
  double keep = v * 1.5;
  TRY {
    TRY { f(v); } CATCH(_ZTId, puts("wrong");)
  } CLEANUP(printf("C cleanup %d %g\n", v, keep);)
}

int c_catches(void (*f)(int), int v) {
  int r = -1;
  TRY { f(v); } CATCH(_ZTIi, r = *(int *)e + 100;)
  return r;
}

int main(void) {
  cpp_main();
  for (int kind = 0; kind < 3; kind++)
    TRY {
      cpp_frame(c_throw, kind, kind);     // through g++'s frames
    } CATCH(0, printf("C caught kind %d\n", kind);)
}
