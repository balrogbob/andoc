/* Atomic operations as the optimizer and the register allocator see them:
 * every operation, size and order with the result used and unused, compared
 * with plain arithmetic; constants at the edges of the immediate forms; many
 * live values; addresses with an index; loops that must keep each operation;
 * ordinary memory around them; and threads. */
#include "test.h"
#include <pthread.h>
#include <stdatomic.h>

#define NOINLINE __attribute__((noinline))

/* The plain operations, on a volatile object so that nothing is known. */
#define REF(T)                                                                      \
    static NOINLINE T ref_##T(int op, T x, T v) {                                   \
        volatile T r = x;                                                           \
        switch (op) {                                                               \
        case 0: r = (T)((unsigned long long)x + v); break;                          \
        case 1: r = (T)((unsigned long long)x - v); break;                          \
        case 2: r = (T)(x & v); break;                                              \
        case 3: r = (T)(x | v); break;                                              \
        case 4: r = (T)(x ^ v); break;                                              \
        case 5: r = (T)~(x & v); break;                                             \
        }                                                                           \
        return r;                                                                   \
    }

/* One operation: old value used, new value used, neither, compared with 0. */
#define RMW(T, N, op, ord, X, V)                                                    \
    do {                                                                            \
        T want = ref_##T(N, (T)(X), (T)(V));                                        \
        o.v = (T)(X);                                                               \
        ASSERT(1, __atomic_fetch_##op(&o.v, (T)(V), ord) == (T)(X));                \
        ASSERT(1, o.v == want);                                                     \
        o.v = (T)(X);                                                               \
        ASSERT(1, __atomic_##op##_fetch(&o.v, (T)(V), ord) == want);                \
        ASSERT(1, o.v == want);                                                     \
        o.v = (T)(X);                                                               \
        __atomic_fetch_##op(&o.v, (T)(V), ord);                                     \
        ASSERT(1, o.v == want);                                                     \
        o.v = (T)(X);                                                               \
        ASSERT(want == 0, __atomic_##op##_fetch(&o.v, (T)(V), ord) == 0);           \
        ASSERT(1, o.v == want);                                                     \
        o.v = (T)(X);                                                               \
        if (__atomic_fetch_##op(&o.v, (T)(V), ord) != (T)(X)) ASSERT(0, 1);         \
        ASSERT(0x5a, o.before);                                                     \
        ASSERT(0x5a, o.after);                                                      \
    } while (0)

#define RMWS(T, ord, X, V)                                                          \
    RMW(T, 0, add, ord, X, V);                                                      \
    RMW(T, 1, sub, ord, X, V);                                                      \
    RMW(T, 2, and, ord, X, V);                                                      \
    RMW(T, 3, or, ord, X, V);                                                       \
    RMW(T, 4, xor, ord, X, V);                                                      \
    RMW(T, 5, nand, ord, X, V)

#define REST(T, ord, load_ord, store_ord)                                           \
    do {                                                                            \
        __atomic_store_n(&o.v, x, store_ord);                                       \
        ASSERT(1, __atomic_load_n(&o.v, load_ord) == x);                            \
        ASSERT(1, __atomic_exchange_n(&o.v, y, ord) == x);                          \
        ASSERT(1, o.v == y);                                                        \
        __atomic_exchange_n(&o.v, x, ord);                                          \
        ASSERT(1, o.v == x);                                                        \
        T e = x;                                                                    \
        ASSERT(1, __atomic_compare_exchange_n(&o.v, &e, y, 0, ord, load_ord));      \
        ASSERT(1, e == x && o.v == y);                                              \
        e = (T)(y + 1);                                                             \
        ASSERT(0, __atomic_compare_exchange_n(&o.v, &e, x, 0, ord, load_ord));      \
        ASSERT(1, e == y && o.v == y);                                              \
        if (__atomic_compare_exchange_n(&o.v, &e, x, 0, ord, load_ord))             \
            ASSERT(1, o.v == x);                                                    \
        else                                                                        \
            ASSERT(0, 1);                                                           \
        ASSERT(1, __sync_bool_compare_and_swap(&o.v, x, y));                        \
        ASSERT(1, __sync_val_compare_and_swap(&o.v, x, x) == y);                    \
        ASSERT(1, __sync_val_compare_and_swap(&o.v, y, x) == y);                    \
        ASSERT(1, o.v == x);                                                        \
        ASSERT(0x5a, o.before);                                                     \
        ASSERT(0x5a, o.after);                                                      \
    } while (0)

#define TYPE(T)                                                                     \
    REF(T)                                                                          \
    static NOINLINE void values_##T(T x, T y) {                                     \
        struct { char before; T v; char after; } o = {0x5a, 0, 0x5a};               \
        RMWS(T, __ATOMIC_RELAXED, x, y);                                            \
        RMWS(T, __ATOMIC_CONSUME, y, x);                                            \
        RMWS(T, __ATOMIC_ACQUIRE, x, 1);                                            \
        RMWS(T, __ATOMIC_RELEASE, x, -1);                                           \
        RMWS(T, __ATOMIC_ACQ_REL, x, 0);                                            \
        RMWS(T, __ATOMIC_SEQ_CST, 1, 1);                                            \
        RMWS(T, __ATOMIC_SEQ_CST, 128, -128);                                       \
        RMWS(T, __ATOMIC_SEQ_CST, x, 128);                                          \
        RMWS(T, __ATOMIC_SEQ_CST, x, 0xff00);                                       \
        RMWS(T, __ATOMIC_SEQ_CST, x, 0x12345678);                                   \
        RMWS(T, __ATOMIC_SEQ_CST, x, 0x80000000ll);                                 \
        RMWS(T, __ATOMIC_SEQ_CST, x, 0x123456789abcdefll);                          \
        RMWS(T, __ATOMIC_SEQ_CST, 5, x);                                            \
        RMWS(T, __ATOMIC_SEQ_CST, x, x);                                            \
        REST(T, __ATOMIC_RELAXED, __ATOMIC_RELAXED, __ATOMIC_RELAXED);              \
        REST(T, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE, __ATOMIC_RELEASE);              \
        REST(T, __ATOMIC_RELEASE, __ATOMIC_RELAXED, __ATOMIC_RELEASE);              \
        REST(T, __ATOMIC_ACQ_REL, __ATOMIC_CONSUME, __ATOMIC_SEQ_CST);              \
        REST(T, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);              \
    }                                                                               \
    static void type_##T(void) {                                                    \
        values_##T(0, 1);                                                           \
        values_##T((T)-1, 1);                                                       \
        values_##T((T)0x7f, (T)0x80);                                               \
        values_##T((T)0x7fff, (T)0x8000);                                           \
        values_##T((T)0x7fffffff, (T)0x80000000u);                                  \
        values_##T((T)0x7fffffffffffffffll, (T)0x8000000000000001ll);               \
        values_##T((T)0xa5a5a5a5a5a5a5a5ll, (T)0x3c3c3c3c3c3c3c3cll);               \
    }

typedef signed char i8;
typedef unsigned char u8;
typedef short i16;
typedef unsigned short u16;
typedef int i32;
typedef unsigned u32;
typedef long long i64;
typedef unsigned long long u64;
TYPE(i8)
TYPE(u8)
TYPE(i16)
TYPE(u16)
TYPE(i32)
TYPE(u32)
TYPE(i64)
TYPE(u64)

/* More live values than registers, all used after each operation. */
static NOINLINE long pressure(long *p, long *q, int *w, u8 *b, long s) {
    long a0 = s + 1, a1 = s * 3, a2 = s ^ 5, a3 = s - 7, a4 = s << 2, a5 = s | 9, a6 = s * 11, a7 = s + 13;
    long b0 = s ^ 17, b1 = s * 19, b2 = s + 23, b3 = s - 29, b4 = s * 31, b5 = s ^ 37, b6 = s + 41, b7 = s * 43;
    long c0 = s - 47, c1 = s * 53, c2 = s ^ 59, c3 = s + 61, c4 = s * 67, c5 = s - 71, c6 = s ^ 73, c7 = s + 79;
    long r = 0;
    for (int i = 0; i < 4; i++) {
        r += __atomic_fetch_add(&p[i], a0 + c7, __ATOMIC_SEQ_CST);
        r ^= __atomic_or_fetch(&q[i], b1, __ATOMIC_SEQ_CST) + a1;
        __atomic_fetch_sub(&w[i], (int)c3, __ATOMIC_SEQ_CST);
        r += __atomic_exchange_n(&b[i], (u8)b2, __ATOMIC_SEQ_CST);
        long e = c1 + i;
        if (!__atomic_compare_exchange_n(&q[i], &e, a7, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
            r += e;
        r ^= __atomic_fetch_nand(&w[i], (int)a2, __ATOMIC_SEQ_CST);
        a0 += b0, a1 ^= b1, a2 += b2, a3 ^= b3, a4 += b4, a5 ^= b5, a6 += b6, a7 ^= b7;
        c0 += a0, c1 ^= a1, c2 += a2, c3 ^= a3, c4 += a4, c5 ^= a5, c6 += a6, c7 ^= a7;
    }
    return r + a0 + a1 * 2 + a2 * 3 + a3 * 4 + a4 * 5 + a5 * 6 + a6 * 7 + a7 * 8 + b0 + b1 * 2 + b2 * 3 + b3 * 4 +
           b4 * 5 + b5 * 6 + b6 * 7 + b7 * 8 + c0 + c1 * 2 + c2 * 3 + c3 * 4 + c4 * 5 + c5 * 6 + c6 * 7 + c7 * 8;
}

/* The same with plain memory. */
static NOINLINE long pressure_ref(volatile long *p, volatile long *q, volatile int *w, volatile u8 *b, long s) {
    long a0 = s + 1, a1 = s * 3, a2 = s ^ 5, a3 = s - 7, a4 = s << 2, a5 = s | 9, a6 = s * 11, a7 = s + 13;
    long b0 = s ^ 17, b1 = s * 19, b2 = s + 23, b3 = s - 29, b4 = s * 31, b5 = s ^ 37, b6 = s + 41, b7 = s * 43;
    long c0 = s - 47, c1 = s * 53, c2 = s ^ 59, c3 = s + 61, c4 = s * 67, c5 = s - 71, c6 = s ^ 73, c7 = s + 79;
    long r = 0;
    for (int i = 0; i < 4; i++) {
        r += p[i];
        p[i] = p[i] + a0 + c7;
        q[i] = q[i] | b1;
        r ^= q[i] + a1;
        w[i] = w[i] - (int)c3;
        r += b[i];
        b[i] = (u8)b2;
        if (q[i] == c1 + i)
            q[i] = a7;
        else
            r += q[i];
        r ^= w[i];
        w[i] = ~(w[i] & (int)a2);
        a0 += b0, a1 ^= b1, a2 += b2, a3 ^= b3, a4 += b4, a5 ^= b5, a6 += b6, a7 ^= b7;
        c0 += a0, c1 ^= a1, c2 += a2, c3 ^= a3, c4 += a4, c5 ^= a5, c6 += a6, c7 ^= a7;
    }
    return r + a0 + a1 * 2 + a2 * 3 + a3 * 4 + a4 * 5 + a5 * 6 + a6 * 7 + a7 * 8 + b0 + b1 * 2 + b2 * 3 + b3 * 4 +
           b4 * 5 + b5 * 6 + b6 * 7 + b7 * 8 + c0 + c1 * 2 + c2 * 3 + c3 * 4 + c4 * 5 + c5 * 6 + c6 * 7 + c7 * 8;
}

static void t_pressure(void) {
    long p[2][4] = {{1, 2, 3, 4}, {1, 2, 3, 4}}, q[2][4] = {{5, 6, 7, 8}, {5, 6, 7, 8}};
    int w[2][4] = {{9, 10, 11, 12}, {9, 10, 11, 12}};
    u8 b[2][4] = {{200, 201, 202, 203}, {200, 201, 202, 203}};
    for (long s = -3; s < 100; s += 7)
        ASSERT(1, pressure(p[0], q[0], w[0], b[0], s) == pressure_ref(p[1], q[1], w[1], b[1], s));
    for (int i = 0; i < 4; i++)
        ASSERT(1, p[0][i] == p[1][i] && q[0][i] == q[1][i] && w[0][i] == w[1][i] && b[0][i] == b[1][i]);
}

/* Addresses: a constant offset, an index with a scale, a symbol, a local. */
struct Rec { int tag; int count[4]; long total; u8 flag; };
static struct Rec recs[8];

static NOINLINE int addresses(struct Rec *r, long i, int j) {
    __atomic_fetch_add(&r[i].count[j], 3, __ATOMIC_SEQ_CST);
    __atomic_fetch_sub(&r[i].total, 1000000, __ATOMIC_SEQ_CST);
    __atomic_fetch_or(&r[i].flag, 0x80, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&recs[2].count[1], 1, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&recs[j].count[2], 1, __ATOMIC_SEQ_CST);
    int local[40] = {0};
    __atomic_fetch_add(&local[j], 7, __ATOMIC_SEQ_CST);
    __atomic_fetch_add(&local[j], 8, __ATOMIC_SEQ_CST);
    return local[j] + __atomic_load_n(&r[i].count[j], __ATOMIC_SEQ_CST);
}

static void t_addresses(void) {
    ASSERT(18, addresses(recs, 5, 3));
    ASSERT(21, addresses(recs, 5, 3));
    ASSERT(-2000000, recs[5].total);
    ASSERT(0x80, recs[5].flag);
    ASSERT(2, recs[2].count[1]);
    ASSERT(2, recs[3].count[2]);
}

/* Each operation happens as often as the program says. */
static NOINLINE int loop_counts(int *p, int n) {
    int r = 0;
    for (int i = 0; i < n; i++) {
        __atomic_fetch_add(p, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(p, 1, __ATOMIC_RELAXED);
        r += __atomic_load_n(p, __ATOMIC_RELAXED);
        r -= __atomic_load_n(p, __ATOMIC_RELAXED);
        __atomic_store_n(p + 1, i, __ATOMIC_RELAXED);
    }
    return r;
}

/* Ordinary memory that another thread could see: not kept in a register over
 * an operation, neither what it reads nor what it writes. */
static int shared_a, shared_b;
static NOINLINE int around(int *flag, int n) {
    int s = 0;
    for (int i = 0; i < n; i++) {
        shared_a = i;
        __atomic_store_n(flag, 1, __ATOMIC_RELEASE);
        s += shared_b;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        shared_a = i + 1;
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
        s += __atomic_exchange_n(flag, 0, __ATOMIC_ACQ_REL) + shared_a;
    }
    return s;
}

/* The object itself is accessed both ways. */
static NOINLINE int both(int *p) {
    *p = 5;
    int a = __atomic_fetch_add(p, 1, __ATOMIC_RELAXED);
    int b = *p;
    *p = 20;
    int e = 20;
    if (__atomic_compare_exchange_n(p, &e, 30, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
        b += *p;
    return a * 10000 + b * 100 + *p;
}

static NOINLINE int local_object(int n) {
    int x = n, *p = &x;
    x += 2;
    __atomic_fetch_add(p, 5, __ATOMIC_SEQ_CST);
    x *= 2;
    int r = __atomic_sub_fetch(&x, 1, __ATOMIC_SEQ_CST);
    return r + x;
}

static void t_memory(void) {
    int p[2] = {0, 0}, flag = 0;
    ASSERT(0, loop_counts(p, 50));
    ASSERT(100, p[0]);
    ASSERT(49, p[1]);
    shared_b = 3;
    ASSERT(10 * 3 + 10 + 55, around(&flag, 10));
    ASSERT(5 * 10000 + 36 * 100 + 30, both(&flag));
    ASSERT(38, local_object(3));
}

/* Compare-exchange loops, with the expected value in all kinds of places. */
static NOINLINE int cas_max(int *p, int v) {
    int o = __atomic_load_n(p, __ATOMIC_RELAXED);
    while (o < v && !__atomic_compare_exchange_n(p, &o, v, 1, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        ;
    return o;
}
static NOINLINE int cas_mem(i8 *p, i8 *expected, i8 v) {
    return __atomic_compare_exchange_n(p, expected, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
static NOINLINE int cas_escapes(u16 *p, u16 v) {
    u16 e = 7, *q = &e;
    int r = __atomic_compare_exchange_n(p, q, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return r * 100000 + *q;
}
static NOINLINE double cas_double(double *p, double v) {
    double o, n;
    __atomic_load(p, &o, __ATOMIC_RELAXED);
    do
        n = o * v;
    while (!__atomic_compare_exchange(p, &o, &n, 1, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED));
    return o;
}
struct Node { struct Node *next; int v; };
static struct Node *top;
static NOINLINE void push(struct Node *n) {
    n->next = __atomic_load_n(&top, __ATOMIC_RELAXED);
    while (!__atomic_compare_exchange_n(&top, &n->next, n, 1, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
        ;
}
static NOINLINE struct Node *pop(void) {
    struct Node *n = __atomic_load_n(&top, __ATOMIC_ACQUIRE);
    while (n && !__atomic_compare_exchange_n(&top, &n, n->next, 1, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE))
        ;
    return n;
}

static void t_cas(void) {
    int m = 10;
    ASSERT(10, cas_max(&m, 30));
    ASSERT(30, cas_max(&m, 20));
    ASSERT(30, m);
    i8 b = -5, e = 5;
    ASSERT(0, cas_mem(&b, &e, 9));
    ASSERT(-5, e);
    ASSERT(1, cas_mem(&b, &e, 9));
    ASSERT(-5, e);
    ASSERT(9, b);
    u16 h = 60000;
    ASSERT(60000, cas_escapes(&h, 1));
    h = 7;
    ASSERT(100007, cas_escapes(&h, 1));
    ASSERT(1, h);
    double d = 1.5;
    ASSERT(1, cas_double(&d, 4) == 1.5);
    ASSERT(1, d == 6);
    struct Node n[3] = {{0, 1}, {0, 2}, {0, 3}};
    for (int i = 0; i < 3; i++)
        push(&n[i]);
    ASSERT(3, pop()->v);
    ASSERT(2, pop()->v);
    ASSERT(1, pop()->v);
    ASSERT(1, pop() == 0);
}

/* The C11 side: compound assignment, ++ and --, on types without an own one. */
static _Atomic int ai;
static _Atomic u8 au8;
static _Atomic double ad;
static _Atomic float af;
static _Atomic _Bool ab;
static int arr[4];
static int *_Atomic ap = arr;

static void t_c11(void) {
    atomic_store(&ai, 5);
    ASSERT(6, ++ai);
    ASSERT(6, ai--);
    ai *= 7;
    ai <<= 2;
    ai -= 40;
    ASSERT(100, atomic_load(&ai));
    au8 = 250;
    au8 += 10;
    ASSERT(4, au8);
    ASSERT(3, --au8);
    ad = 2;
    ad += 0.5;
    ASSERT(1, atomic_load(&ad) == 2.5);
    ASSERT(1, atomic_exchange(&ad, 4.0) == 2.5);
    af = 1;
    af /= 4;
    ASSERT(1, atomic_load(&af) == 0.25f);
    atomic_store(&ab, 7);
    ASSERT(1, atomic_exchange(&ab, 0));
    ASSERT(0, atomic_load(&ab));
    ap++;
    ap += 2;
    ASSERT(3, (int)(atomic_load(&ap) - arr));
    atomic_flag f = ATOMIC_FLAG_INIT;
    ASSERT(0, atomic_flag_test_and_set(&f));
    ASSERT(1, atomic_flag_test_and_set(&f));
    atomic_flag_clear(&f);
    ASSERT(0, atomic_flag_test_and_set(&f));
}

/* Threads. */
enum { THREADS = 4, TIMES = 20000 };
static int count32;
static long count64;
static u8 count8;
static u16 bits;
static double sum;
static int spin, guarded, released;

static void *worker(void *arg) {
    int id = (int)(long)arg;
    for (int i = 0; i < TIMES; i++) {
        __atomic_fetch_add(&count32, 1, __ATOMIC_RELAXED);
        long o = __atomic_load_n(&count64, __ATOMIC_RELAXED);
        while (!__atomic_compare_exchange_n(&count64, &o, o + 3, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            ;
        __atomic_add_fetch(&count8, 1, __ATOMIC_RELAXED);
        __atomic_xor_fetch(&bits, (u16)(1 << id), __ATOMIC_RELAXED);
        if (i % 16 == 0) {
            cas_double(&sum, 1);
            while (__atomic_exchange_n(&spin, 1, __ATOMIC_ACQUIRE))
                sched_yield();
            guarded++;
            __atomic_store_n(&spin, 0, __ATOMIC_RELEASE);
        }
        if (__atomic_sub_fetch(&released, 1, __ATOMIC_ACQ_REL) == 0)
            __atomic_store_n(&released, -1000000, __ATOMIC_RELEASE);
    }
    return 0;
}

static void t_threads(void) {
    pthread_t t[THREADS];
    released = THREADS * TIMES;
    sum = 1;
    for (long i = 0; i < THREADS; i++)
        ASSERT(0, pthread_create(&t[i], 0, worker, (void *)i));
    for (int i = 0; i < THREADS; i++)
        pthread_join(t[i], 0);
    ASSERT(THREADS * TIMES, count32);
    ASSERT(3 * THREADS * TIMES, count64);
    ASSERT((u8)(THREADS * TIMES), count8);
    ASSERT(0, bits);
    ASSERT(1, sum == 1);
    ASSERT(THREADS * TIMES / 16, guarded);
    ASSERT(-1000000, released);
}

int main(void) {
    type_i8();
    type_u8();
    type_i16();
    type_u16();
    type_i32();
    type_u32();
    type_i64();
    type_u64();
    t_pressure();
    t_addresses();
    t_memory();
    t_cas();
    t_c11();
    t_threads();
    printf("OK\n");
    return 0;
}
