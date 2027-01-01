// The C library's headers in C++ mode.
// native: skip POSIX headers
#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <fenv.h>
#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <locale.h>
#include <malloc.h>
#include <math.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <sched.h>
#include <semaphore.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>
static int sum(int n, ...) { va_list ap; va_start(ap, n); int s = 0; while (n--) s += va_arg(ap, int); va_end(ap); return s; }
static int cmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static void *thr(void *p) { *(int *)p = 42; return NULL; }
int main() {
  int v[] = {3, 1, 2};
  qsort(v, 3, sizeof(int), cmp);
  assert(v[0] == 1);
  printf("%d %d %g %s\n", v[2], sum(3, 1, 2, 3), sqrt(16.0), strerror(ENOENT));
  int64_t x = INT64_MAX; printf("%" PRId64 " %d %d\n", x, INT_MAX, isalpha('a') != 0);
  char *s = strdup("dup"); printf("%s %zu %s\n", s, strlen(s), strchr("abc", 'b')); free(s);
  int r = 0; pthread_t t; pthread_create(&t, NULL, thr, &r); pthread_join(t, NULL); printf("%d\n", r);
  struct timeval tv = {1, 2}; printf("%ld\n", (long)tv.tv_usec);
  printf("%ls %d\n", L"wide", (int)wcslen(L"four"));
  printf("%d %d\n", isnan(NAN) != 0, isinf(1.0) != 0);
  errno = 0;
  return errno;
}
