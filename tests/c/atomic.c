/* Atomics: __atomic_* and __sync_* builtins on 1, 2, 4 and 8-byte integers
 * and pointers, <stdatomic.h> on the C11 side, and two threads updating a
 * shared counter. */
#include "test.h"
#include <stdatomic.h>
#include <pthread.h>

static int g32 = 10;
static long g64 = 100;
static short g16 = 5;
static signed char g8 = 1;
static void *gptr;

struct Worker { int *counter; int times; };

static void *add_worker(void *arg) {
    struct Worker *w = (struct Worker *)arg;
    int i;
    for (i = 0; i < w->times; i++) __atomic_fetch_add(w->counter, 1, __ATOMIC_SEQ_CST);
    return 0;
}

static void *sync_worker(void *arg) {
    struct Worker *w = (struct Worker *)arg;
    int i;
    for (i = 0; i < w->times; i++) __sync_fetch_and_add(w->counter, 2);
    return 0;
}

static void t_load_store(void) {
    int v = 0;
    __atomic_store_n(&v, 42, __ATOMIC_RELAXED);
    ASSERT(42, __atomic_load_n(&v, __ATOMIC_ACQUIRE));
    __atomic_store_n(&g8, -3, __ATOMIC_SEQ_CST);
    ASSERT(-3, __atomic_load_n(&g8, __ATOMIC_SEQ_CST));
    short s = 0;
    __atomic_store_n(&s, -300, __ATOMIC_RELEASE);
    ASSERT(-300, __atomic_load_n(&s, __ATOMIC_ACQUIRE));
    long l = 0;
    __atomic_store_n(&l, 1234567890123L, __ATOMIC_SEQ_CST);
    ASSERT(1234567890123L, __atomic_load_n(&l, __ATOMIC_SEQ_CST));
    int out = 0;
    __atomic_load(&g32, &out, __ATOMIC_SEQ_CST);
    ASSERT(10, out);
    __atomic_store(&g32, &out, __ATOMIC_SEQ_CST);
    out = 99;
    __atomic_store(&g32, &out, __ATOMIC_SEQ_CST);
    ASSERT(99, g32);
    int x = 1;
    gptr = &x;
    ASSERT(1, *(int *)__atomic_load_n(&gptr, __ATOMIC_SEQ_CST));
}

static void t_exchange(void) {
    long v = 5;
    ASSERT(5, __atomic_exchange_n(&v, 9, __ATOMIC_SEQ_CST));
    ASSERT(9, v);
    unsigned char c = 200;
    ASSERT(200, __atomic_exchange_n(&c, 7, __ATOMIC_ACQ_REL));
    ASSERT(7, c);
    int old = 0, newv = 33;
    __atomic_exchange(&g32, &newv, &old, __ATOMIC_SEQ_CST);
    ASSERT(99, old);
    ASSERT(33, g32);
}

static void t_compare_exchange(void) {
    int v = 10;
    int expected = 10;
    ASSERT(1, __atomic_compare_exchange_n(&v, &expected, 20, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
    ASSERT(20, v);
    expected = 10;
    ASSERT(0, __atomic_compare_exchange_n(&v, &expected, 30, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
    ASSERT(20, expected);
    ASSERT(20, v);
    long lv = 7, le = 7, ld = 8;
    ASSERT(1, __atomic_compare_exchange(&lv, &le, &ld, 1, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
    ASSERT(8, lv);
    short sv = 1, se = 2;
    ASSERT(0, __atomic_compare_exchange_n(&sv, &se, 5, 0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED));
    ASSERT(1, se);
}

static void t_fetch_ops(void) {
    int v = 10;
    ASSERT(10, __atomic_fetch_add(&v, 5, __ATOMIC_SEQ_CST));
    ASSERT(15, v);
    ASSERT(15, __atomic_fetch_sub(&v, 3, __ATOMIC_SEQ_CST));
    ASSERT(12, v);
    ASSERT(12, __atomic_fetch_and(&v, 0xD, __ATOMIC_SEQ_CST));
    ASSERT(12, v);
    ASSERT(12, __atomic_fetch_or(&v, 0x3, __ATOMIC_SEQ_CST));
    ASSERT(15, v);
    ASSERT(15, __atomic_fetch_xor(&v, 0x5, __ATOMIC_SEQ_CST));
    ASSERT(10, v);
    ASSERT(10, __atomic_fetch_nand(&v, 0xFF, __ATOMIC_SEQ_CST));
    ASSERT(-11, v);
    unsigned char c = 250;
    ASSERT(250, __atomic_fetch_add(&c, 10, __ATOMIC_SEQ_CST));
    ASSERT(4, c);
    long l = 0;
    ASSERT(0, __atomic_fetch_sub(&l, 1, __ATOMIC_SEQ_CST));
    ASSERT(-1, l);
}

static void t_op_fetch(void) {
    int v = 4;
    ASSERT(9, __atomic_add_fetch(&v, 5, __ATOMIC_SEQ_CST));
    ASSERT(4, __atomic_sub_fetch(&v, 5, __ATOMIC_SEQ_CST));
    ASSERT(6, __atomic_or_fetch(&v, 2, __ATOMIC_SEQ_CST));
    ASSERT(4, __atomic_and_fetch(&v, 4, __ATOMIC_SEQ_CST));
    ASSERT(5, __atomic_xor_fetch(&v, 1, __ATOMIC_SEQ_CST));
    ASSERT(-2, __atomic_nand_fetch(&v, 3, __ATOMIC_SEQ_CST));
}

static void t_sync_builtins(void) {
    int v = 5;
    ASSERT(5, __sync_fetch_and_add(&v, 3));
    ASSERT(8, v);
    ASSERT(8, __sync_add_and_fetch(&v, 0));
    ASSERT(8, __sync_fetch_and_sub(&v, 0));
    ASSERT(8, __sync_fetch_and_and(&v, 0));
    ASSERT(0, __sync_fetch_and_or(&v, 6));
    ASSERT(6, __sync_fetch_and_xor(&v, 1));
    ASSERT(7, v);
    ASSERT(1, __sync_bool_compare_and_swap(&v, 7, 50));
    ASSERT(0, __sync_bool_compare_and_swap(&v, 7, 60));
    ASSERT(50, v);
    ASSERT(50, __sync_val_compare_and_swap(&v, 50, 70));
    ASSERT(70, v);
    ASSERT(70, __sync_val_compare_and_swap(&v, 1, 2));
    ASSERT(70, v);
    long lv = 3;
    ASSERT(3, __sync_lock_test_and_set(&lv, 9));
    ASSERT(9, lv);
    __sync_lock_release(&lv);
    ASSERT(0, lv);
    __sync_synchronize();
    short sh = 4;
    ASSERT(4, __sync_fetch_and_add(&sh, 1));
    ASSERT(5, sh);
    unsigned char uc = 0;
    ASSERT(0, __sync_fetch_and_add(&uc, 255));
    ASSERT(255, uc);
}

static void t_flags_and_props(void) {
    char flag = 0;
    ASSERT(0, __atomic_test_and_set(&flag, __ATOMIC_ACQUIRE));
    ASSERT(1, flag != 0);
    ASSERT(1, __atomic_test_and_set(&flag, __ATOMIC_ACQUIRE));
    __atomic_clear(&flag, __ATOMIC_RELEASE);
    ASSERT(0, flag);
    ASSERT(1, __atomic_always_lock_free(4, 0));
    ASSERT(1, __atomic_always_lock_free(8, 0));
    ASSERT(1, __atomic_is_lock_free(1, &flag));
    ASSERT(1, __atomic_is_lock_free(2, &g16));
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
}

static void t_stdatomic(void) {
    atomic_int ai = 0;
    atomic_int *pai = &ai;
    ai++;
    ai += 4;
    ASSERT(5, atomic_load(&ai));
    atomic_store(pai, 8);
    ASSERT(8, ai);
    ASSERT(8, atomic_exchange(&ai, 11));
    ASSERT(11, atomic_fetch_add(&ai, 1));
    ASSERT(12, ai);
    int expected = 12;
    ASSERT(1, atomic_compare_exchange_strong(&ai, &expected, 20));
    ASSERT(20, atomic_load_explicit(&ai, memory_order_relaxed));
    ASSERT(20, atomic_fetch_sub_explicit(&ai, 0, memory_order_seq_cst));
    atomic_thread_fence(memory_order_acquire);
    atomic_flag fl = ATOMIC_FLAG_INIT;
    ASSERT(0, atomic_flag_test_and_set(&fl));
    ASSERT(1, atomic_flag_test_and_set(&fl));
    atomic_flag_clear(&fl);
    ASSERT(0, atomic_flag_test_and_set(&fl));
    _Atomic long al = 2;
    al *= 3;
    ASSERT(6, al);
    _Atomic unsigned char ac = 1;
    ASSERT(1, ac);
    ASSERT(4, sizeof(atomic_int));
}

static void t_threads(void) {
    int counter = 0;
    pthread_t t1, t2;
    struct Worker w1 = { &counter, 20000 };
    struct Worker w2 = { &counter, 20000 };
    pthread_create(&t1, 0, add_worker, &w1);
    pthread_create(&t2, 0, add_worker, &w2);
    pthread_join(t1, 0);
    pthread_join(t2, 0);
    ASSERT(40000, counter);
}

static void t_thread_sync(void) {
    int counter = 0;
    pthread_t t1, t2;
    struct Worker w1 = { &counter, 5000 };
    struct Worker w2 = { &counter, 5000 };
    pthread_create(&t1, 0, sync_worker, &w1);
    pthread_create(&t2, 0, sync_worker, &w2);
    pthread_join(t1, 0);
    pthread_join(t2, 0);
    ASSERT(20000, counter);
}

static void t_atomic_cas_loop(void) {
    int i;
    int v = 0;
    for (i = 0; i < 100; i++) {
        int cur = __atomic_load_n(&v, __ATOMIC_RELAXED);
        while (!__atomic_compare_exchange_n(&v, &cur, cur + 3, 1, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
            ;
    }
    ASSERT(300, v);
}

/* ++ and -- access exactly the object. */
static void t_incdec_sizes(void) {
    static struct { _Atomic unsigned char c; unsigned char after[3]; _Atomic long long l; } s;
    s.c = 255;
    s.l = 0xffffffffLL;
    s.c++;
    s.l++;
    ASSERT(0, s.c);
    ASSERT(0, s.after[0]);
    ASSERT(1, s.l == 0x100000000LL);
    ASSERT(1, --s.l == 0xffffffffLL);
    s.c--;
    ASSERT(255, s.c);
    ASSERT(0, s.after[0]);
}

/* Updates that no single instruction does must not lose any other thread's. */
static _Atomic double sum;
static _Atomic float fsum;
static _Atomic(char *) ptr;
static _Atomic unsigned product = 1;
static char chars[1];

static void *update_worker(void *arg) {
    int i;
    for (i = 0; i < 20000; i++) {
        sum += 1.5;
        fsum++;
        ptr++;
        product *= 3u;
    }
    return arg;
}

static void t_updates(void) {
    int i;
    unsigned want = 1;
    pthread_t t[3];
    ptr = chars;
    for (i = 0; i < 3; i++)
        pthread_create(&t[i], 0, update_worker, 0);
    for (i = 0; i < 3; i++)
        pthread_join(t[i], 0);
    for (i = 0; i < 60000; i++)
        want *= 3u;
    ASSERT(1, sum == 90000.0);
    ASSERT(1, fsum == 60000.0f);
    ASSERT(60000, (long)((unsigned long)ptr - (unsigned long)chars));
    ASSERT(1, product == want);
}

static void t_update_values(void) {
    _Atomic double d = 1.5;
    _Atomic float f = 2.5f;
    double want = 7.25;
    volatile double nine = 9;
    ASSERT(1, atomic_exchange(&d, nine - 1.75) == 1.5);
    ASSERT(1, atomic_exchange(&f, 9.5f) == 2.5f);
    ASSERT(1, atomic_compare_exchange_strong(&d, &want, nine / 3));
    ASSERT(1, d == 3.0 && f == 9.5f);
    ASSERT(0, atomic_compare_exchange_strong(&d, &want, nine));
    ASSERT(1, want == 3.0);
    ASSERT(1, d++ == 3.0 && ++d == 5.0 && d-- == 5.0 && (d /= 2) == 2.0);
    _Atomic _Bool b = 0;
    b += 2;
    ASSERT(1, b);
    b++;
    ASSERT(1, b);
    b &= 2;
    ASSERT(0, b);
    _Atomic int n = -5;
    n += 1.5;                    /* computed as double: -3.5 */
    ASSERT(-3, n);
    n <<= 2;
    ASSERT(-12, n);
    ASSERT(-2, n %= 5);
    _Atomic short a[3] = {10, 20, 30};
    int k = 0;
    a[k++] *= 4;                 /* the operands are evaluated once */
    ASSERT(1, k);
    ASSERT(40, a[0]);
    ASSERT(20, a[1]);
}

int main(void) {
    t_updates();
    t_update_values();
    t_incdec_sizes();
    t_load_store();
    t_exchange();
    t_compare_exchange();
    t_fetch_ops();
    t_op_fetch();
    t_sync_builtins();
    t_flags_and_props();
    t_stdatomic();
    t_threads();
    t_thread_sync();
    t_atomic_cas_loop();
    printf("OK\n");
    return 0;
}
