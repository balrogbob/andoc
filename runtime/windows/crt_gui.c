/* crt_gui.c - GUI program startup (WinMainCRTStartup). Chosen by the linker
 * when the program defines WinMain and is linked with -mwindows. The command
 * line is GetCommandLineA with argv[0] removed; the show command comes from
 * the STARTUPINFO. */
#include <stdlib.h>
#include "crt_common.h"

extern int WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine,
                   int nCmdShow);

/* The command line without argv[0]: argv[0] is quoted when it contains a
 * space, otherwise it ends at the first blank (the rules of the C runtime's
 * parser). */
static char *skip_argv0(char *p) {
  if (*p == '"') {
    p++;
    while (*p && *p != '"')
      p++;
    if (*p == '"')
      p++;
  } else {
    while (*p && *p != ' ' && *p != '\t')
      p++;
  }
  while (*p == ' ' || *p == '\t')
    p++;
  return p;
}

void WinMainCRTStartup(void) {
  crt_setup(CRT_APP_GUI);
  _crt_atexit(crt_run_fini_array);
  crt_run_init_array();

  STARTUPINFOA si;
  GetStartupInfoA(&si);
  int show = (si.dwFlags & STARTF_USESHOWWINDOW) ? si.wShowWindow : SW_SHOWDEFAULT;
  char *cmdline = skip_argv0(GetCommandLineA());

  int ret = WinMain(GetModuleHandleA(NULL), NULL, cmdline, show);
  exit(ret);
}
