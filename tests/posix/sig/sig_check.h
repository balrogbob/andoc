/* Shared by the signal tests: CHECK(cond, what) counts failures; DONE()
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
