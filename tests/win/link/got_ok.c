// -fPIC object: global data and function addresses go through the GOT.
#include "common.h"
int gvar = 6;
int *pg(void) { return &gvar; }
__attribute__((noinline)) int seven(void) { return 7; }
int (*volatile fp)(void) = seven;
MS void start(void) { ExitProcess(*pg() + fp()); }
