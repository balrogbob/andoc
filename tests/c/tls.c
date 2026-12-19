/* Thread-local storage: _Thread_local and __thread variables, with and
 * without initializers, static and extern-style declarations, used from two
 * pthreads at once; each thread must see its own copy. */
#include "test.h"
#include <pthread.h>

static _Thread_local int tl_counter = 100;
static __thread long tl_long = -5;
static _Thread_local int tl_zero;
static __thread char tl_buf[16];
static _Thread_local double tl_dbl = 0.5;
static _Thread_local struct { int a; long b; } tl_struct = { 1, 2 };
static __thread int *tl_ptr;

struct ThreadArg { int id; int result[6]; };

static int tl_rotating(int x) {
    tl_counter += x;
    return tl_counter;
}

static void *worker(void *p) {
    struct ThreadArg *a = (struct ThreadArg *)p;
    int i;
    tl_counter = a->id;
    tl_long = a->id * 10L;
    tl_zero += a->id;
    tl_buf[0] = (char)('A' + a->id);
    tl_buf[1] = 0;
    tl_dbl = a->id * 0.25;
    tl_struct.a = a->id + 40;
    tl_struct.b = a->id * 3L;
    for (i = 0; i < 1000; i++) {
        tl_counter++;
        tl_long += 1;
    }
    a->result[0] = tl_counter;
    a->result[1] = (int)tl_long;
    a->result[2] = tl_zero;
    a->result[3] = tl_buf[0];
    a->result[4] = (int)(tl_dbl * 100);
    a->result[5] = tl_struct.a * 10 + (int)tl_struct.b;
    return 0;
}

/* A function-local static thread-local: one copy per thread. */
static int local_tls_bump(void) {
    static __thread int calls = 10;
    return ++calls;
}

static void *local_worker(void *p) {
    int i, r = 0;
    for (i = 0; i < 5; i++)
        r = local_tls_bump();
    *(int *)p = r;
    return 0;
}

static void *ptr_worker(void *p) {
    int *target = (int *)p;
    tl_ptr = target;
    *tl_ptr += 1;
    return (void *)(long)(*tl_ptr);
}

static void t_main_thread(void) {
    ASSERT(100, tl_counter);
    ASSERT(-5, tl_long);
    ASSERT(0, tl_zero);
    ASSERT(0, tl_buf[0]);
    ASSERT_DBL(0.5, tl_dbl);
    ASSERT(1, tl_struct.a);
    ASSERT(2, tl_struct.b);
    ASSERT(110, tl_rotating(10));
    ASSERT(110, tl_counter);
    tl_counter = 100;
}

static void t_two_threads(void) {
    struct ThreadArg a1, a2;
    pthread_t t1, t2;
    {
        int r1 = 0, r2 = 0;
        ASSERT(11, local_tls_bump());
        pthread_create(&t1, 0, local_worker, &r1);
        pthread_create(&t2, 0, local_worker, &r2);
        pthread_join(t1, 0);
        pthread_join(t2, 0);
        ASSERT(15, r1);
        ASSERT(15, r2);
        ASSERT(12, local_tls_bump());
    }
    int i;
    for (i = 0; i < 6; i++) { a1.result[i] = -1; a2.result[i] = -1; }
    a1.id = 1;
    a2.id = 2;
    pthread_create(&t1, 0, worker, &a1);
    pthread_create(&t2, 0, worker, &a2);
    pthread_join(t1, 0);
    pthread_join(t2, 0);
    ASSERT(1001, a1.result[0]);
    ASSERT(1010, a1.result[1]);
    ASSERT(1, a1.result[2]);
    ASSERT('B', a1.result[3]);
    ASSERT(25, a1.result[4]);
    ASSERT(41 * 10 + 3, a1.result[5]);
    ASSERT(1002, a2.result[0]);
    ASSERT(1020, a2.result[1]);
    ASSERT(2, a2.result[2]);
    ASSERT('C', a2.result[3]);
    ASSERT(50, a2.result[4]);
    ASSERT(42 * 10 + 6, a2.result[5]);
    ASSERT(100, tl_counter);
}

static void t_pointers_per_thread(void) {
    int shared = 5;
    pthread_t t;
    void *ret = 0;
    tl_ptr = &shared;
    pthread_create(&t, 0, ptr_worker, &shared);
    pthread_join(t, &ret);
    ASSERT(6, (long)ret);
    ASSERT(1, &shared == tl_ptr);
}

static void t_addresses(void) {
    int *main_addr = &tl_counter;
    ASSERT(1, main_addr == &tl_counter);
    ASSERT(1, (char *)&tl_buf[1] - (char *)&tl_buf[0] == 1);
}

int main(void) {
    t_main_thread();
    t_two_threads();
    t_pointers_per_thread();
    t_addresses();
    printf("OK\n");
    return 0;
}
