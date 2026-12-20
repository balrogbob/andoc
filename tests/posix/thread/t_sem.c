/* semaphores: counting, trywait (EAGAIN), timedwait (ETIMEDOUT), wakeups
 * across threads, and a named semaphore. */
#include "tp.h"
#include <fcntl.h>
#include <semaphore.h>

static sem_t work;
static pthread_mutex_t done_lock = PTHREAD_MUTEX_INITIALIZER;
static int done_count;

static void *taker(void *arg) {
  (void)arg;
  CHECK(sem_wait(&work) == 0);
  pthread_mutex_lock(&done_lock);
  done_count++;
  pthread_mutex_unlock(&done_lock);
  return NULL;
}

int main(void) {
  int before;

  before = tp_failures;
  {
    sem_t s;
    int v = -1;
    CHECK(sem_init(&s, 0, 0) == 0);
    CHECK(sem_getvalue(&s, &v) == 0 && v == 0);
    CHECK(sem_trywait(&s) == -1 && errno == EAGAIN);
    CHECK(sem_post(&s) == 0);
    CHECK(sem_post(&s) == 0);
    CHECK(sem_post(&s) == 0);
    CHECK(sem_getvalue(&s, &v) == 0 && v == 3);
    CHECK(sem_trywait(&s) == 0);
    CHECK(sem_trywait(&s) == 0);
    CHECK(sem_trywait(&s) == 0);
    errno = 0;
    CHECK(sem_trywait(&s) == -1 && errno == EAGAIN);
    CHECK(sem_destroy(&s) == 0);
  }
  tp_section("counting-trywait", before);

  before = tp_failures;
  {
    sem_t s;
    struct timespec deadline;
    CHECK(sem_init(&s, 0, 0) == 0);
    tp_deadline(&deadline, CLOCK_REALTIME, 50);
    errno = 0;
    CHECK(sem_timedwait(&s, &deadline) == -1 && errno == ETIMEDOUT);
    CHECK(sem_post(&s) == 0);
    tp_deadline(&deadline, CLOCK_REALTIME, 50);
    CHECK(sem_timedwait(&s, &deadline) == 0);
    CHECK(sem_destroy(&s) == 0);
  }
  tp_section("timedwait", before);

  before = tp_failures;
  {
    pthread_t t[4];
    CHECK(sem_init(&work, 0, 0) == 0);
    for (int i = 0; i < 4; i++)
      CHECK(pthread_create(&t[i], NULL, taker, NULL) == 0);
    for (int i = 0; i < 4; i++)
      CHECK(sem_post(&work) == 0);
    for (int i = 0; i < 4; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(done_count == 4);
    CHECK(sem_destroy(&work) == 0);
  }
  tp_section("wake-threads", before);

  before = tp_failures;
  {
    sem_t *n = sem_open("/andoc-thread-test", O_CREAT | O_EXCL, 0600, 1);
    CHECK(n != SEM_FAILED);
    if (n != SEM_FAILED) {
      sem_t *again = sem_open("/andoc-thread-test", O_CREAT | O_EXCL, 0600, 1);
      CHECK(again == SEM_FAILED && errno == EEXIST);
      sem_t *open_again = sem_open("/andoc-thread-test", 0);
      CHECK(open_again != SEM_FAILED);
      CHECK(sem_wait(n) == 0);
      errno = 0;
      CHECK(sem_trywait(n) == -1 && errno == EAGAIN);
      CHECK(sem_post(n) == 0);
      CHECK(sem_close(open_again) == 0);
      /* unlink while still open, as POSIX programs do; the handle stays usable */
      CHECK(sem_unlink("/andoc-thread-test") == 0);
      CHECK(sem_post(n) == 0);
      CHECK(sem_wait(n) == 0);
      CHECK(sem_close(n) == 0);
    }
    errno = 0;
    CHECK(sem_unlink("/andoc-thread-missing") == -1 && errno == ENOENT);
  }
  tp_section("named", before);

  return tp_done();
}
