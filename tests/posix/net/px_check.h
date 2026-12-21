/* Shared by the core tests: CHECK(cond, what) counts failures; DONE()
 * prints OK and returns the exit status. */
#include <stdio.h>
#include <string.h>
#include <errno.h>
static int px_fails;
#define CHECK(c, what)                                                     \
  do {                                                                     \
    if (!(c)) {                                                            \
      printf("FAIL: %s (line %d, errno %d)\n", what, __LINE__, errno);     \
      px_fails++;                                                          \
    }                                                                      \
  } while (0)
#define DONE()               \
  do {                       \
    if (!px_fails)           \
      printf("OK\n");        \
    fflush(stdout);          \
    return px_fails != 0;    \
  } while (0)

/* Nonzero when running under Wine (ntdll exports wine_get_version). */
#include <dlfcn.h>
static int px_on_wine(void) {
  void *h = dlopen("ntdll.dll", RTLD_NOW);
  return h && dlsym(h, "wine_get_version") != NULL;
}
