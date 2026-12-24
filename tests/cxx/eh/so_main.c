// so_main.c - exceptions that cross the border of a shared library.
#include "eh.h"

void lib_throw(int v);
int lib_catch(void (*f)(int), int v);

static void here(int v) {
  if (v == 3)
    throw_long(v);
  throw_int(v);
}

int main(void) {
  TRY { lib_throw(1); } CATCH(_ZTIi, printf("main caught %d\n", *(int *)e);)
  printf("library returned %d\n", lib_catch(here, 2));
  TRY { lib_catch(here, 3); } CATCH(_ZTIl, printf("through the library: %ld\n", *(long *)e);)
  TRY { lib_catch(lib_throw, 4); lib_throw(5); } CATCH(_ZTIi, printf("main caught %d\n", *(int *)e);)
}
