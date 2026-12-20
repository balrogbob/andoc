/* mutex types, static initialisers, trylock/timedlock, errorcheck and
 * recursive errors, and contention with an exact count. */
#include "tp.h"

static pthread_mutex_t counter_lock = PTHREAD_MUTEX_INITIALIZER;
static long counter;

static void *count_up(void *arg) {
  (void)arg;
  for (int i = 0; i < 100000; i++) {
    pthread_mutex_lock(&counter_lock);
    counter++;
    pthread_mutex_unlock(&counter_lock);
  }
  return NULL;
}

static pthread_mutex_t rec_static = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
static pthread_mutex_t err_static = PTHREAD_ERRORCHECK_MUTEX_INITIALIZER_NP;

static int try_result;
static void *try_from_other(void *arg) {
  pthread_mutex_t *m = arg;
  try_result = pthread_mutex_trylock(m);
  if (try_result == 0)
    pthread_mutex_unlock(m);
  return NULL;
}

static int unlock_result;
static void *unlock_from_other(void *arg) {
  unlock_result = pthread_mutex_unlock((pthread_mutex_t *)arg);
  return NULL;
}

int main(void) {
  int before;

  before = tp_failures;
  {
    pthread_t t[8];
    for (int i = 0; i < 8; i++)
      CHECK(pthread_create(&t[i], NULL, count_up, NULL) == 0);
    for (int i = 0; i < 8; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(counter == 800000);
    tp_out("count=");
    tp_int(counter);
    tp_out("\n");
  }
  tp_section("contended-count", before);

  before = tp_failures;
  {
    pthread_mutex_t m;
    pthread_mutexattr_t a;
    pthread_t t;
    int type = -1;
    CHECK(pthread_mutexattr_init(&a) == 0);
    CHECK(pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE) == 0);
    CHECK(pthread_mutexattr_gettype(&a, &type) == 0 && type == PTHREAD_MUTEX_RECURSIVE);
    CHECK(pthread_mutex_init(&m, &a) == 0);
    CHECK(pthread_mutexattr_destroy(&a) == 0);
    CHECK(pthread_mutex_lock(&m) == 0);
    CHECK(pthread_mutex_lock(&m) == 0);
    CHECK(pthread_mutex_lock(&m) == 0);
    CHECK(pthread_mutex_unlock(&m) == 0);
    CHECK(pthread_mutex_unlock(&m) == 0);
    CHECK(pthread_create(&t, NULL, try_from_other, &m) == 0);
    CHECK(pthread_join(t, NULL) == 0);
    CHECK(try_result == EBUSY);
    CHECK(pthread_mutex_unlock(&m) == 0);
    CHECK(pthread_mutex_unlock(&m) == EPERM);
    CHECK(pthread_mutex_trylock(&m) == 0);
    CHECK(pthread_mutex_trylock(&m) == 0);
    CHECK(pthread_mutex_unlock(&m) == 0);
    CHECK(pthread_mutex_unlock(&m) == 0);
    CHECK(pthread_mutex_destroy(&m) == 0);
  }
  tp_section("recursive", before);

  before = tp_failures;
  {
    pthread_t t;
    CHECK(pthread_mutex_lock(&err_static) == 0);
    CHECK(pthread_mutex_lock(&err_static) == EDEADLK);
    CHECK(pthread_mutex_trylock(&err_static) == EBUSY);
    CHECK(pthread_create(&t, NULL, unlock_from_other, &err_static) == 0);
    CHECK(pthread_join(t, NULL) == 0);
    CHECK(unlock_result == EPERM);
    CHECK(pthread_mutex_unlock(&err_static) == 0);
    CHECK(pthread_mutex_unlock(&err_static) == EPERM);
    CHECK(pthread_mutex_lock(&err_static) == 0);
    CHECK(pthread_mutex_unlock(&err_static) == 0);
  }
  tp_section("errorcheck", before);

  before = tp_failures;
  {
    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    struct timespec ts;
    pthread_t t;
    CHECK(pthread_mutex_lock(&m) == 0);
    CHECK(pthread_mutex_trylock(&m) == EBUSY);
    CHECK(pthread_mutex_destroy(&m) == EBUSY);
    tp_deadline(&ts, CLOCK_REALTIME, 50);
    CHECK(pthread_mutex_timedlock(&m, &ts) == ETIMEDOUT);
    CHECK(pthread_mutex_unlock(&m) == 0);
    tp_deadline(&ts, CLOCK_REALTIME, 50);
    CHECK(pthread_mutex_timedlock(&m, &ts) == 0);
    CHECK(pthread_create(&t, NULL, try_from_other, &m) == 0);
    CHECK(pthread_join(t, NULL) == 0);
    CHECK(try_result == EBUSY);
    CHECK(pthread_mutex_unlock(&m) == 0);
    CHECK(pthread_mutex_destroy(&m) == 0);
  }
  tp_section("trylock-timedlock", before);

  before = tp_failures;
  {
    CHECK(pthread_mutex_lock(&rec_static) == 0);
    CHECK(pthread_mutex_lock(&rec_static) == 0);
    CHECK(pthread_mutex_unlock(&rec_static) == 0);
    CHECK(pthread_mutex_unlock(&rec_static) == 0);
    CHECK(pthread_mutex_unlock(&rec_static) == EPERM);
  }
  tp_section("static-initialisers", before);

  return tp_done();
}
