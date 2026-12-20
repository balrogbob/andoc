// Stands in for runtime/windows/crt0.c: one object holds the startup functions
// for console and GUI programs, which reference both main and WinMain.
#include "common.h"
extern int main(void);
extern int WinMain(void *, void *, char *, int);
MS void mainCRTStartup(void) { ExitProcess(main()); }
MS void WinMainCRTStartup(void) { ExitProcess(WinMain(0, 0, 0, 0)); }
