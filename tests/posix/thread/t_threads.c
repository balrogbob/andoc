/* create/join with return values, pthread_self/equal, pthread_exit, detached
 * threads, attributes, and joining errors. */
#include "tp.h"
#include <stdint.h>

static void *ret_arg_plus_one(void *arg) {
  return (void *)((uintptr_t)arg + 1);
}

static void *exit_with(void *arg) {
  pthread_exit((void *)((uintptr_t)arg * 2));
  return NULL;
}

static pthread_t main_thread;
static pthread_t seen_self;
static void *self_check(void *arg) {
  seen_self = pthread_self();
  CHECK(!pthread_equal(pthread_self(), main_thread));
  return arg;
}

static pthread_mutex_t det_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t det_cond = PTHREAD_COND_INITIALIZER;
static int det_done;
static void *detached_worker(void *arg) {
  (void)arg;
  pthread_mutex_lock(&det_lock);
  det_done++;
  pthread_cond_broadcast(&det_cond);
  pthread_mutex_unlock(&det_lock);
  return NULL;
}

int main(void) {
  int before;

  before = tp_failures;
  main_thread = pthread_self();
  {
    pthread_t t[4];
    for (uintptr_t i = 0; i < 4; i++)
      CHECK(pthread_create(&t[i], NULL, ret_arg_plus_one, (void *)(i * 10)) == 0);
    for (uintptr_t i = 0; i < 4; i++) {
      void *r = NULL;
      CHECK(pthread_join(t[i], &r) == 0);
      CHECK((uintptr_t)r == i * 10 + 1);
    }
  }
  tp_section("create-join-return", before);

  before = tp_failures;
  {
    pthread_t t;
    void *r = NULL;
    CHECK(pthread_create(&t, NULL, exit_with, (void *)(uintptr_t)21) == 0);
    CHECK(pthread_join(t, &r) == 0);
    CHECK((uintptr_t)r == 42);
    CHECK(pthread_create(&t, NULL, self_check, (void *)(uintptr_t)5) == 0);
    CHECK(pthread_join(t, &r) == 0);
    CHECK((uintptr_t)r == 5);
    CHECK(pthread_equal(seen_self, t));
  }
  tp_section("pthread-exit-value", before);

  before = tp_failures;
  CHECK(pthread_join(pthread_self(), NULL) == EDEADLK);
  CHECK(pthread_equal(pthread_self(), main_thread));
  tp_section("self-join-deadlock", before);

  before = tp_failures;
  {
    pthread_attr_t attr;
    pthread_t t;
    int state = -1;
    size_t size = 0;
    CHECK(pthread_attr_init(&attr) == 0);
    CHECK(pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) == 0);
    CHECK(pthread_attr_getdetachstate(&attr, &state) == 0 && state == PTHREAD_CREATE_DETACHED);
    CHECK(pthread_attr_setstacksize(&attr, 256 * 1024) == 0);
    CHECK(pthread_attr_getstacksize(&attr, &size) == 0 && size == 256 * 1024);
    CHECK(pthread_attr_setstacksize(&attr, 16) == EINVAL);
    pthread_mutex_lock(&det_lock);
    det_done = 0;
    pthread_mutex_unlock(&det_lock);
    CHECK(pthread_create(&t, &attr, detached_worker, NULL) == 0);
    CHECK(pthread_attr_destroy(&attr) == 0);
    pthread_mutex_lock(&det_lock);
    while (det_done < 1)
      pthread_cond_wait(&det_cond, &det_lock);
    pthread_mutex_unlock(&det_lock);
  }
  tp_section("detached-and-attr", before);

  before = tp_failures;
  {
    /* Joinable thread detached after it finished: the record is freed by detach. */
    pthread_t t;
    CHECK(pthread_create(&t, NULL, ret_arg_plus_one, (void *)1) == 0);
    struct timespec pause = {0, 50 * 1000000L};
    nanosleep(&pause, NULL);
    CHECK(pthread_detach(t) == 0);
  }
  tp_section("detach-after-exit", before);

  return tp_done();
}
