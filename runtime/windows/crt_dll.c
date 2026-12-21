/* crt_dll.c - DLL entry (_DllMainCRTStartup). The initializers run on process
 * attach and the finalizers on process detach; DllMain (the DLL's own, or the
 * default in dll_default.c) is called in between, as the SDK's entry does. */
#include "crt_common.h"

#define CRT_DLL_PROCESS_DETACH 0
#define CRT_DLL_PROCESS_ATTACH 1

extern BOOL DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved);

BOOL WINAPI _DllMainCRTStartup(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
  if (fdwReason == CRT_DLL_PROCESS_ATTACH) {
    _initialize_narrow_environment();
    crt_run_init_array();
    return DllMain(hinstDLL, fdwReason, lpvReserved);
  }
  if (fdwReason == CRT_DLL_PROCESS_DETACH) {
    BOOL ok = DllMain(hinstDLL, fdwReason, lpvReserved);
    crt_run_fini_array();
    return ok;
  }
  return DllMain(hinstDLL, fdwReason, lpvReserved);
}
