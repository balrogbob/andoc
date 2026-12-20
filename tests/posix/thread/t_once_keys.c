/* pthread_once from 8 threads, thread-specific data with destructors at
 * thread exit (normal return and pthread_exit), destructor iteration, deleted
 * keys, and cleanup handlers. */
#include "tp.h"

static int once_runs;
static void once_fn(void) {
  once_runs++;
}
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void *once_caller(void *arg) {
  (void)arg;
  CHECK(pthread_once(&once, once_fn) == 0);
  return NULL;
}

static pthread_mutex_t dtor_lock = PTHREAD_MUTEX_INITIALIZER;
static int dtor_calls;
static void counting_dtor(void *v) {
  pthread_mutex_lock(&dtor_lock);
  dtor_calls++;
  pthread_mutex_unlock(&dtor_lock);
  free(v);
}

static pthread_key_t key;
static pthread_key_t key_iter;
static int iter_calls;

static void *set_and_return(void *arg) {
  (void)arg;
  CHECK(pthread_setspecific(key, malloc(1)) == 0);
  return NULL;
}

static void *set_and_pthread_exit(void *arg) {
  (void)arg;
  CHECK(pthread_setspecific(key, malloc(1)) == 0);
  pthread_exit(NULL);
  return NULL;
}

/* The destructor stores a new value until it has run three times. */
static void iter_dtor(void *v) {
  iter_calls++;
  if (iter_calls < 3)
    pthread_setspecific(key_iter, malloc(1));
  free(v);
}

static void cleanup_handler(void *arg) {
  *(int *)arg += 1;
}

static int cleanup_count;
static void *iter_thread(void *arg) {
  (void)arg;
  CHECK(pthread_setspecific(key_iter, malloc(1)) == 0);
  return NULL;
}

static void *cleanup_exit(void *arg) {
  (void)arg;
  pthread_cleanup_push(cleanup_handler, &cleanup_count);
  pthread_exit(NULL);
  pthread_cleanup_pop(0);
  return NULL;
}

int main(void) {
  int before;

  before = tp_failures;
  {
    pthread_t t[8];
    for (int i = 0; i < 8; i++)
      CHECK(pthread_create(&t[i], NULL, once_caller, NULL) == 0);
    for (int i = 0; i < 8; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(once_runs == 1);
    tp_out("once-runs=");
    tp_int(once_runs);
    tp_out("\n");
  }
  tp_section("once-8-threads", before);

  before = tp_failures;
  {
    pthread_t t[8];
    CHECK(pthread_key_create(&key, counting_dtor) == 0);
    for (int i = 0; i < 8; i++)
      CHECK(pthread_create(&t[i], NULL, set_and_return, NULL) == 0);
    for (int i = 0; i < 8; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(dtor_calls == 8);
    for (int i = 0; i < 4; i++)
      CHECK(pthread_create(&t[i], NULL, set_and_pthread_exit, NULL) == 0);
    for (int i = 0; i < 4; i++)
      CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(dtor_calls == 12);
    /* the main thread's value is its own, and its destructor runs only at exit of main, not here */
    void *mine = malloc(1);
    CHECK(pthread_getspecific(key) == NULL);
    CHECK(pthread_setspecific(key, mine) == 0);
    CHECK(pthread_getspecific(key) == mine);
    CHECK(pthread_setspecific(key, NULL) == 0);
    free(mine);
  }
  tp_section("keys-destructors", before);

  before = tp_failures;
  {
    pthread_t t;
    CHECK(pthread_key_create(&key_iter, iter_dtor) == 0);
    CHECK(pthread_create(&t, NULL, iter_thread, NULL) == 0);
    CHECK(pthread_join(t, NULL) == 0);
    /* the destructor re-sets the value after the first and second calls: three runs */
    CHECK(iter_calls == 3);
    tp_out("iter-calls=");
    tp_int(iter_calls);
    tp_out("\n");
  }
  tp_section("keys-iterations", before);

  before = tp_failures;
  {
    CHECK(pthread_key_delete(key) == 0);
    CHECK(pthread_key_delete(key) == EINVAL);
    CHECK(pthread_key_delete(key_iter) == 0);
  }
  tp_section("key-delete", before);

  before = tp_failures;
  {
    pthread_t t;
    CHECK(pthread_create(&t, NULL, cleanup_exit, NULL) == 0);
    CHECK(pthread_join(t, NULL) == 0);
    CHECK(cleanup_count == 1);
    pthread_cleanup_push(cleanup_handler, &cleanup_count);
    pthread_cleanup_pop(1);
    CHECK(cleanup_count == 2);
    pthread_cleanup_push(cleanup_handler, &cleanup_count);
    pthread_cleanup_pop(0);
    CHECK(cleanup_count == 2);
  }
  tp_section("cleanup-handlers", before);

  return tp_done();
}
