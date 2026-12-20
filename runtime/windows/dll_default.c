/* dll_default.c - the DllMain of a DLL that does not define one. This member is
 * pulled from libandoc_rt.a only when no other object defines DllMain. */
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
  (void)hinstDLL;
  (void)fdwReason;
  (void)lpvReserved;
  return TRUE;
}
