// so_lib.c - the shared library of so_main.c. Each has a runtime of its own.
#include "eh.h"

static NOINLINE void inside(int v) {
  TRY { throw_int(v); } CLEANUP(printf("library cleanup %d\n", v);)
}
void lib_throw(int v) { inside(v); }

int lib_catch(void (*f)(int), int v) {
  int r = 0;
  TRY { f(v); } CATCH(_ZTIi, r = *(int *)e * 2;)
  return r;
}
