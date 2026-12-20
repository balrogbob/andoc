// dll1.c / dll2.c: a DLL with exported functions and data, a pointer in its
// data that needs a base relocation, and DllMain used directly as the entry.
#include "common.h"
#ifndef TAG
#define TAG 1
#endif
int dll_counter = 100 + TAG;
static int value = 1000 * TAG;
static int *pvalue = &value;
static int attach_count;
MS int dll_add(int a, int b) { return a + b + TAG; }
MS int dll_get(void) { return *pvalue; }
MS int dll_attaches(void) { return attach_count; }
static int helper(void) { return 7; }
int (*dll_fn)(void) = helper;
MS int dll_call(void) { return dll_fn(); }
MS int DllMain(void *h, unsigned reason, void *r) {
  if (reason == 1) attach_count++;
  (void)h; (void)r;
  return 1;
}
EXPORT(dll_add);
EXPORT(dll_get);
EXPORT(dll_counter);
EXPORT(dll_attaches);
EXPORT(dll_call);
