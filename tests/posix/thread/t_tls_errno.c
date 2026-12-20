/* errno is per thread: each thread sets its own value and sees it back after
 * the others have run. Thread-local variables keep separate values. */
#include "tp.h"

static _Thread_local int tls_count;
static pthread_barrier_t gate;

static void *errno_worker(void *arg) {
  int id = (int)(uintptr_t)arg;
  errno = 1000 + id;
  tls_count = id * 3;
  pthread_barrier_wait(&gate);   /* all threads have set their values */
  for (int i = 0; i < 50; i++) {
    sched_yield();
  }
  if (errno != 1000 + id)
    return (void *)1;
  if (tls_count != id * 3)
    return (void *)2;
  return NULL;
}

int main(void) {
  int before = tp_failures;
  pthread_t t[6];
  errno = 42;
  CHECK(pthread_barrier_init(&gate, NULL, 6) == 0);
  for (uintptr_t i = 0; i < 6; i++)
    CHECK(pthread_create(&t[i], NULL, errno_worker, (void *)(i + 1)) == 0);
  for (int i = 0; i < 6; i++) {
    void *r = (void *)99;
    CHECK(pthread_join(t[i], &r) == 0);
    CHECK(r == NULL);
  }
  CHECK(errno == 42);
  CHECK(tls_count == 0);
  CHECK(pthread_barrier_destroy(&gate) == 0);
  tp_section("errno-and-tls-per-thread", before);
  return tp_done();
}
