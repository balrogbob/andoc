// WinMain defined: the linker must pick WinMainCRTStartup as the entry point
// (provided here by hand, as the CRT object is a separate piece).
#include "common.h"
MS void mainCRTStartup(void) { out("console entry\n"); ExitProcess(1); }
MS void WinMainCRTStartup(void) { out("gui entry\n"); ExitProcess(2); }
MS int WinMain(void *a, void *b, char *c, int d) { return 0; }
