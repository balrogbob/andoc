// exe1.c - data/bss/rodata layout, pointers needing base relocations, weak
// references, and init_array ordering across two objects (see ctor_a.c, ctor_b.c).
#include "common.h"

extern char order[16];
extern int norder;
extern void (*__init_array_start[])(void) HIDE;
extern void (*__init_array_end[])(void) HIDE;

static const char msg[] = "rodata ok\n";
int counter = 5;
int zeros[100];
int *pcounter = &counter;
static int f1(void) { return 1; }
static int f2(void) { return 2; }
int (*table[2])(void) = {f1, f2};
const char *names[] = {"alpha", "beta"};
extern int maybe __attribute__((weak, visibility("hidden")));
extern void maybe_fn(void) __attribute__((weak, visibility("hidden")));
// Weak undefined symbols are 0 (and get no base relocation); taken in data so
// that the object needs only R_X86_64_64.
void *volatile weak_data_ptr = (void *)&maybe;
void (*volatile weak_fn_ptr)(void) = maybe_fn;
static char buf[32] = "pre-initialised";

MS void start(void) {
  out(msg);
  out(names[1]); out("\n");
  out(buf); out("\n");
  long z = 0;
  for (int i = 0; i < 100; i++) z += zeros[i];
  out("bss sum "); outnum(z); out("\n");
  out("table "); outnum(table[0]() * 10 + table[1]()); out("\n");
  out("weak data "); out(weak_data_ptr ? "present" : "absent"); out("\n");
  out("weak fn "); out(weak_fn_ptr ? "present" : "absent"); out("\n");
  for (void (**p)(void) = __init_array_start; p < __init_array_end; p++) (*p)();
  out("init order "); out(order); out("\n");
  ExitProcess(*pcounter + 37);
}
