/* crt0.c - console program startup for native Windows (x86_64, LLP64).
 *
 * mainCRTStartup initialises the ucrt the way the SDK's startup does, runs the
 * static initializers (.init_array, sorted by priority by the linker), then
 * calls main(argc, argv, envp) and exit()s with its result. .fini_array runs
 * after the atexit handlers.
 *
 * The other entry points are separate archive members, so that a program only
 * pulls in the one it links against: crt_gui.c (WinMainCRTStartup) and
 * crt_dll.c (_DllMainCRTStartup). Symbols __init_array_start/_end and
 * __fini_array_start/_end are defined by the linker.
 *
 * Uses andoc's own headers plus include/windows: nothing from mingw-w64 or
 * the SDK. */
#include <stdlib.h>
#include "crt_common.h"

extern int main(int argc, char **argv, char **envp);

void mainCRTStartup(void) {
  crt_setup(CRT_APP_CONSOLE);
  _crt_atexit(crt_run_fini_array);
  crt_run_init_array();
  int ret = main(*__p___argc(), *__p___argv(), *__p__environ());
  exit(ret);
}
