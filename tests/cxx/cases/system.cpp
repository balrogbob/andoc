// flags: -std=c++20
// native: skip POSIX headers
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
static void *run(void *p) {
  *static_cast<int *>(p) = 5;
  return nullptr;
}
extern "C" int cmpi(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
thread_local int tl = 3;
struct Lk {
  pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
  Lk() { pthread_mutex_lock(&m); }
  ~Lk() { pthread_mutex_unlock(&m); }
};
int main() {
  pthread_t t;
  int v = 0;
  pthread_create(&t, nullptr, run, &v);
  pthread_join(t, NULL);
  printf("%d\n", v);
  int a[] = {3, 1, 2};
  qsort(a, 3, sizeof *a, cmpi);
  printf("%d%d%d %g %d\n", a[0], a[1], a[2], sqrt(2.0) + fabs(-1.0), toupper('a'));
  Lk l;
  tl++;
  printf("%d %d\n", tl, abs(-4));
  struct stat st;
  printf("%d\n", stat("/", &st));
  int o;
  __asm__("" : "=r"(o) : "0"(9));
  printf("%d %d %f\n", o, INT_MAX, M_PI);
  printf("%d\n", __builtin_popcount(255) + __builtin_expect(1, 1));
}
