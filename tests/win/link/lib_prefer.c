#include "common.h"
extern int fromlib(void);
MS void start(void) { outnum(fromlib()); out("\n"); ExitProcess(0); }
