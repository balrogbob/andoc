#include "common.h"
extern int arch_used(void);
MS void start(void) { outnum(arch_used()); out("\n"); ExitProcess(0); }
