// useimp.c - an exe that imports from dll1.dll through the .def the linker
// wrote (--out-implib): a function through a thunk, data through __imp_.
#include "common.h"
extern MS int dll_add(int, int);
extern int *__imp_dll_counter HIDE;
extern MS int dll_get(void);
MS void start(void) {
  out("add "); outnum(dll_add(40, 1)); out("\n");
  out("counter "); outnum(*__imp_dll_counter); out("\n");
  out("get "); outnum(dll_get()); out("\n");
  ExitProcess(dll_add(1, 1));
}
