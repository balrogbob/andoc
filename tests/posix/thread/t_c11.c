/* C11 threads.h: thrd_create/join with results, mtx (plain, recursive, timed),
 * cnd, tss with destructors, call_once, and thread_local per thread. */
#include "tp.h"
#include <threads.h>

static once_flag flag = ONCE_FLAG_INIT;
static int once_count;
static void init_once(void) {
  once_count++;
}

static int answer(void *arg) {
  call_once(&flag, init_once);
  return (int)(intptr_t)arg + 2;
}

static mtx_t plain;
static cnd_t ready;
static int ready_flag;
static int woke;

static int waiter(void *arg) {
  (void)arg;
  mtx_lock(&plain);
  while (!ready_flag)
    cnd_wait(&ready, &plain);
  woke++;
  mtx_unlock(&plain);
  return 0;
}

static tss_t tkey;
static int tss_dtor_calls;
static void tss_dtor(void *v) {
  tss_dtor_calls++;
  free(v);
}
static int tss_thread(void *arg) {
  (void)arg;
  CHECK(tss_set(tkey, malloc(4)) == thrd_success);
  return 0;
}

static _Thread_local int tl_value;
static int tl_thread(void *arg) {
  tl_value = (int)(intptr_t)arg;
  thrd_yield();
  return tl_value == (int)(intptr_t)arg ? 1 : 0;
}

int main(void) {
  int before;

  before = tp_failures;
  {
    thrd_t t[3];
    int res = -1;
    for (int i = 0; i < 3; i++)
      CHECK(thrd_create(&t[i], answer, (void *)(intptr_t)(i * 10)) == thrd_success);
    for (int i = 0; i < 3; i++) {
      CHECK(thrd_join(t[i], &res) == thrd_success);
      CHECK(res == i * 10 + 2);
    }
    CHECK(once_count == 1);
    CHECK(thrd_equal(thrd_current(), thrd_current()));
  }
  tp_section("thrd-create-join", before);

  before = tp_failures;
  {
    mtx_t rec;
    CHECK(mtx_init(&rec, mtx_recursive) == thrd_success);
    CHECK(mtx_lock(&rec) == thrd_success);
    CHECK(mtx_lock(&rec) == thrd_success);
    CHECK(mtx_unlock(&rec) == thrd_success);
    CHECK(mtx_unlock(&rec) == thrd_success);
    CHECK(mtx_trylock(&rec) == thrd_success);
    CHECK(mtx_unlock(&rec) == thrd_success);
    mtx_destroy(&rec);
    CHECK(mtx_init(&plain, mtx_plain) == thrd_success);
    struct timespec deadline;
    tp_deadline(&deadline, CLOCK_REALTIME, 20);
    CHECK(mtx_lock(&plain) == thrd_success);
    CHECK(mtx_timedlock(&plain, &deadline) == thrd_timedout);
    CHECK(mtx_unlock(&plain) == thrd_success);
  }
  tp_section("mtx", before);

  before = tp_failures;
  {
    thrd_t t;
    CHECK(cnd_init(&ready) == thrd_success);
    CHECK(thrd_create(&t, waiter, NULL) == thrd_success);
    mtx_lock(&plain);
    ready_flag = 1;
    cnd_broadcast(&ready);
    mtx_unlock(&plain);
    CHECK(thrd_join(t, NULL) == thrd_success);
    CHECK(woke == 1);
    cnd_destroy(&ready);
    mtx_destroy(&plain);
  }
  tp_section("cnd", before);

  before = tp_failures;
  {
    thrd_t t[2];
    CHECK(tss_create(&tkey, tss_dtor) == thrd_success);
    for (int i = 0; i < 2; i++)
      CHECK(thrd_create(&t[i], tss_thread, NULL) == thrd_success);
    for (int i = 0; i < 2; i++)
      CHECK(thrd_join(t[i], NULL) == thrd_success);
    CHECK(tss_dtor_calls == 2);
    CHECK(tss_get(tkey) == NULL);
    tss_delete(tkey);
  }
  tp_section("tss", before);

  before = tp_failures;
  {
    thrd_t t[4];
    int ok = 0;
    for (int i = 0; i < 4; i++)
      CHECK(thrd_create(&t[i], tl_thread, (void *)(intptr_t)(100 + i)) == thrd_success);
    tl_value = 7;
    for (int i = 0; i < 4; i++) {
      int r = 0;
      CHECK(thrd_join(t[i], &r) == thrd_success);
      ok += r;
    }
    CHECK(ok == 4);
    CHECK(tl_value == 7);
  }
  tp_section("thread-local", before);

  return tp_done();
}
