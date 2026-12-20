/* read-write locks (parallel readers, writer exclusion), barriers, spinlocks. */
#include "tp.h"

static pthread_rwlock_t rw = PTHREAD_RWLOCK_INITIALIZER;
static int readers_inside;
static int max_readers;
static pthread_mutex_t rw_meta = PTHREAD_MUTEX_INITIALIZER;
static long rw_value;

static void *reader(void *arg) {
  (void)arg;
  CHECK(pthread_rwlock_rdlock(&rw) == 0);
  pthread_mutex_lock(&rw_meta);
  readers_inside++;
  if (readers_inside > max_readers)
    max_readers = readers_inside;
  pthread_mutex_unlock(&rw_meta);
  /* hold the read lock until all four readers are inside together */
  for (int spin = 0; ; spin++) {
    pthread_mutex_lock(&rw_meta);
    int n = readers_inside;
    pthread_mutex_unlock(&rw_meta);
    if (n == 4 || spin > 20000)
      break;
    struct timespec pause = {0, 1000000L};
    nanosleep(&pause, NULL);
  }
  pthread_mutex_lock(&rw_meta);
  readers_inside--;
  pthread_mutex_unlock(&rw_meta);
  CHECK(pthread_rwlock_unlock(&rw) == 0);
  return NULL;
}

static void *writer(void *arg) {
  (void)arg;
  for (int i = 0; i < 10000; i++) {
    CHECK(pthread_rwlock_wrlock(&rw) == 0);
    rw_value++;
    CHECK(pthread_rwlock_unlock(&rw) == 0);
  }
  return NULL;
}

static int barrier_phase_ok = 1;
static pthread_barrier_t barrier;
static int serial_count;
static pthread_mutex_t bar_meta = PTHREAD_MUTEX_INITIALIZER;
static int arrived;

static void *barrier_worker(void *arg) {
  (void)arg;
  for (int round = 1; round <= 3; round++) {
    pthread_mutex_lock(&bar_meta);
    arrived++;
    pthread_mutex_unlock(&bar_meta);
    int r = pthread_barrier_wait(&barrier);
    if (r == PTHREAD_BARRIER_SERIAL_THREAD) {
      pthread_mutex_lock(&bar_meta);
      serial_count++;
      pthread_mutex_unlock(&bar_meta);
    } else if (r != 0) {
      barrier_phase_ok = 0;
    }
    /* after the barrier every thread of this round has arrived */
    pthread_mutex_lock(&bar_meta);
    if (arrived != 4 * round)
      barrier_phase_ok = 0;
    pthread_mutex_unlock(&bar_meta);
    pthread_barrier_wait(&barrier);
  }
  return NULL;
}

static pthread_spinlock_t spin;
static long spin_count;
static void *spinner(void *arg) {
  (void)arg;
  for (int i = 0; i < 100000; i++) {
    pthread_spin_lock(&spin);
    spin_count++;
    pthread_spin_unlock(&spin);
  }
  return NULL;
}

int main(void) {
  int before;

  before = tp_failures;
  {
    pthread_t t[4];
    for (int i = 0; i < 4; i++)
      CHECK(pthread_create(&t[i], NULL, reader, NULL) == 0);
    for (int i = 0; i < 4; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(max_readers == 4);
    tp_out("readers-together=");
    tp_int(max_readers);
    tp_out("\n");
  }
  tp_section("rwlock-parallel-readers", before);

  before = tp_failures;
  {
    pthread_t t[4];
    pthread_t r;
    CHECK(pthread_rwlock_wrlock(&rw) == 0);
    CHECK(pthread_rwlock_tryrdlock(&rw) == EBUSY);
    CHECK(pthread_rwlock_unlock(&rw) == 0);
    CHECK(pthread_rwlock_rdlock(&rw) == 0);
    CHECK(pthread_rwlock_trywrlock(&rw) == EBUSY);
    CHECK(pthread_rwlock_unlock(&rw) == 0);
    rw_value = 0;
    for (int i = 0; i < 4; i++)
      CHECK(pthread_create(&t[i], NULL, writer, NULL) == 0);
    for (int i = 0; i < 4; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(rw_value == 40000);
    CHECK(pthread_create(&r, NULL, reader, NULL) == 0);
    CHECK(pthread_join(r, NULL) == 0);
    CHECK(pthread_rwlock_destroy(&rw) == 0);
  }
  tp_section("rwlock-writer-exclusion", before);

  before = tp_failures;
  {
    pthread_t t[4];
    CHECK(pthread_barrier_init(&barrier, NULL, 4) == 0);
    for (int i = 0; i < 4; i++)
      CHECK(pthread_create(&t[i], NULL, barrier_worker, NULL) == 0);
    for (int i = 0; i < 4; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(barrier_phase_ok);
    CHECK(serial_count == 3);
    CHECK(pthread_barrier_destroy(&barrier) == 0);
    CHECK(pthread_barrier_init(&barrier, NULL, 0) == EINVAL);
  }
  tp_section("barrier", before);

  before = tp_failures;
  {
    pthread_t t[8];
    CHECK(pthread_spin_init(&spin, PTHREAD_PROCESS_PRIVATE) == 0);
    CHECK(pthread_spin_trylock(&spin) == 0);
    CHECK(pthread_spin_trylock(&spin) == EBUSY);
    CHECK(pthread_spin_unlock(&spin) == 0);
    for (int i = 0; i < 8; i++)
      CHECK(pthread_create(&t[i], NULL, spinner, NULL) == 0);
    for (int i = 0; i < 8; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(spin_count == 800000);
    CHECK(pthread_spin_destroy(&spin) == 0);
  }
  tp_section("spinlock", before);

  return tp_done();
}
