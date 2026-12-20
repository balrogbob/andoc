/* condition variables: a bounded producer/consumer queue, timed waits on both
 * clocks (timeouts within tolerance), recursive mutex depth across a wait. */
#include "tp.h"

#define CAP 4
#define PER_PRODUCER 5000

static pthread_mutex_t qlock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t not_full = PTHREAD_COND_INITIALIZER;
static pthread_cond_t not_empty = PTHREAD_COND_INITIALIZER;
static int queue[CAP];
static int qhead, qcount;
static long consumed_sum;
static long consumed_items;

static void *producer(void *arg) {
  int base = (int)(uintptr_t)arg;
  for (int i = 1; i <= PER_PRODUCER; i++) {
    pthread_mutex_lock(&qlock);
    while (qcount == CAP)
      pthread_cond_wait(&not_full, &qlock);
    queue[(qhead + qcount) % CAP] = base + i;
    qcount++;
    pthread_cond_signal(&not_empty);
    pthread_mutex_unlock(&qlock);
  }
  return NULL;
}

/* Consumers stop when they have taken the total number of items. */
static void *consumer(void *arg) {
  (void)arg;
  for (;;) {
    pthread_mutex_lock(&qlock);
    while (qcount == 0 && consumed_items < 2 * PER_PRODUCER)
      pthread_cond_wait(&not_empty, &qlock);
    if (qcount == 0) {
      pthread_mutex_unlock(&qlock);
      pthread_cond_broadcast(&not_empty);
      return NULL;
    }
    consumed_sum += queue[qhead];
    qhead = (qhead + 1) % CAP;
    qcount--;
    consumed_items++;
    pthread_cond_signal(&not_full);
    if (consumed_items == 2 * PER_PRODUCER)
      pthread_cond_broadcast(&not_empty);
    pthread_mutex_unlock(&qlock);
  }
}

static pthread_mutex_t rec_lock;
static pthread_cond_t rec_cond = PTHREAD_COND_INITIALIZER;

int main(void) {
  int before;

  before = tp_failures;
  {
    pthread_t p[2], c[2];
    CHECK(pthread_create(&p[0], NULL, producer, (void *)(uintptr_t)0) == 0);
    CHECK(pthread_create(&p[1], NULL, producer, (void *)(uintptr_t)100000) == 0);
    CHECK(pthread_create(&c[0], NULL, consumer, NULL) == 0);
    CHECK(pthread_create(&c[1], NULL, consumer, NULL) == 0);
    for (int i = 0; i < 2; i++)
      CHECK(pthread_join(p[i], NULL) == 0);
    for (int i = 0; i < 2; i++)
      CHECK(pthread_join(c[i], NULL) == 0);
    /* sum of 1..5000 plus (100000 + 1..5000) */
    long expect = 2L * PER_PRODUCER * (PER_PRODUCER + 1) / 2 + (long)PER_PRODUCER * 100000;
    CHECK(consumed_items == 2 * PER_PRODUCER);
    CHECK(consumed_sum == expect);
    tp_out("queue-sum=");
    tp_int(consumed_sum);
    tp_out("\n");
  }
  tp_section("bounded-queue", before);

  before = tp_failures;
  {
    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t c = PTHREAD_COND_INITIALIZER;
    struct timespec deadline, before_wait;
    tp_deadline(&deadline, CLOCK_REALTIME, 200);
    tp_now(&before_wait, CLOCK_REALTIME);
    pthread_mutex_lock(&m);
    CHECK(pthread_cond_timedwait(&c, &m, &deadline) == ETIMEDOUT);
    pthread_mutex_unlock(&m);
    long ms = tp_elapsed_ms(&before_wait, CLOCK_REALTIME);
    CHECK(ms >= 180 && ms < 5000);
    CHECK(pthread_cond_destroy(&c) == 0);
  }
  tp_section("timedwait-realtime", before);

  before = tp_failures;
  {
    pthread_condattr_t ca;
    pthread_cond_t c;
    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    int clk = -1;
    struct timespec deadline, start;
    CHECK(pthread_condattr_init(&ca) == 0);
    CHECK(pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) == 0);
    CHECK(pthread_condattr_getclock(&ca, &clk) == 0 && clk == CLOCK_MONOTONIC);
    CHECK(pthread_cond_init(&c, &ca) == 0);
    CHECK(pthread_condattr_destroy(&ca) == 0);
    tp_deadline(&deadline, CLOCK_MONOTONIC, 150);
    tp_now(&start, CLOCK_MONOTONIC);
    pthread_mutex_lock(&m);
    CHECK(pthread_cond_timedwait(&c, &m, &deadline) == ETIMEDOUT);
    /* a deadline already in the past times out at once */
    CHECK(pthread_cond_timedwait(&c, &m, &deadline) == ETIMEDOUT);
    pthread_mutex_unlock(&m);
    long ms = tp_elapsed_ms(&start, CLOCK_MONOTONIC);
    CHECK(ms >= 140 && ms < 5000);
    CHECK(pthread_cond_destroy(&c) == 0);
  }
  tp_section("timedwait-monotonic", before);

  before = tp_failures;
  {
    pthread_mutexattr_t ma;
    struct timespec deadline;
    CHECK(pthread_mutexattr_init(&ma) == 0);
    CHECK(pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE) == 0);
    CHECK(pthread_mutex_init(&rec_lock, &ma) == 0);
    pthread_mutexattr_destroy(&ma);
    CHECK(pthread_mutex_lock(&rec_lock) == 0);
    CHECK(pthread_mutex_lock(&rec_lock) == 0);
    tp_deadline(&deadline, CLOCK_REALTIME, 30);
    CHECK(pthread_cond_timedwait(&rec_cond, &rec_lock, &deadline) == ETIMEDOUT);
    /* the depth (2) survives the wait: two unlocks succeed, the third fails */
    CHECK(pthread_mutex_unlock(&rec_lock) == 0);
    CHECK(pthread_mutex_unlock(&rec_lock) == 0);
    CHECK(pthread_mutex_unlock(&rec_lock) == EPERM);
    CHECK(pthread_mutex_destroy(&rec_lock) == 0);
  }
  tp_section("cond-recursive-depth", before);

  return tp_done();
}
