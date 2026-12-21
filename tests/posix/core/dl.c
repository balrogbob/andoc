/* dlopen/dlsym/dlclose/dlerror on system DLLs. */
#include <dlfcn.h>
#include "px_check.h"

int main(void) {
  void *k = dlopen("kernel32.dll", RTLD_NOW);
  CHECK(k != NULL, "dlopen kernel32.dll");
  if (k) {
    unsigned (*tick)(void) = (unsigned (*)(void))dlsym(k, "GetTickCount");
    CHECK(tick != NULL, "dlsym GetTickCount");
    if (tick) {
      unsigned t1 = tick(), t2 = tick();
      CHECK(t2 - t1 < 1000, "call through the pointer");
    }
    CHECK(dlsym(k, "NoSuchFunctionPx") == NULL, "missing symbol: NULL");
    const char *e = dlerror();
    CHECK(e && *e, "dlerror explains");
    CHECK(dlerror() == NULL, "dlerror is cleared after reading");
    Dl_info info;
    CHECK(tick && dladdr((void *)tick, &info) && info.dli_fname && info.dli_fbase, "dladdr");
    CHECK(dlclose(k) == 0, "dlclose");
  }
  CHECK(dlopen("no-such-library-px.dll", RTLD_LAZY) == NULL && dlerror() != NULL,
        "missing library");
  void *self = dlopen(NULL, RTLD_NOW);
  CHECK(self != NULL, "dlopen(NULL)");
  CHECK(dlsym(RTLD_DEFAULT, "GetTickCount") != NULL, "RTLD_DEFAULT finds a kernel32 export");
  void *u = dlopen("user32", RTLD_NOW);
  CHECK(u != NULL && dlsym(u, "MessageBoxW") != NULL, "dlopen without .dll suffix");
  if (u)
    dlclose(u);
  DONE();
}
