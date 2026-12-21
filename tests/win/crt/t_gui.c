/* t_gui.c - GUI entry point (WinMainCRTStartup): writes the arguments WinMain
 * received to a file, because a GUI program has no console for its output. */
#include <windows.h>
#include <stdio.h>

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrev, LPSTR cmdline, int show) {
  (void)hInstance;
  (void)hPrev;
  FILE *f = fopen("crt_gui_test.tmp", "wb");
  if (!f)
    return 1;
  fprintf(f, "cmd=[%s] show=%d\n", cmdline, show);
  fclose(f);
  return 0;
}
