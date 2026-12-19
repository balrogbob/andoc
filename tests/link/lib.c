// lib.c - shared library exercising data, bss, pointer tables, PLT, GOT,
// a constructor, TLS and a weak undefined reference.
#include <stdio.h>
#include <string.h>

int counter = 5;
static int hidden_x = 7;
int bss_var;
__thread int tls_var = 11;
extern int weak_missing(void) __attribute__((weak));

static int add(int a, int b) { return a + b; }
int (*table[])(int, int) = {add, add};
const char *names[] = {"alpha", "beta"};
static int ctor_ran;

__attribute__((constructor)) static void init_lib(void) { ctor_ran = 1; }

int lib_run(void) {
  int len = (int)strlen(names[1]);
  fprintf(stderr, "stderr from lib\n");
  int w = weak_missing ? weak_missing() : -1;
  return counter + hidden_x + table[0](1, 2) + len + bss_var + tls_var + ctor_ran + w;
}
