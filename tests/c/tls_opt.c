/* Thread-local variables as the optimizer sees them: the address is computed
 * once and kept over calls and loops, but only of this thread; it is a call on
 * x86_64, so that arguments and other values must survive it. */
#include "test.h"
#include <pthread.h>

#define NOINLINE __attribute__((noinline))

struct Pair { int a; long b[3]; };

_Thread_local int global_tl = 3;
static _Thread_local int counter;
static __thread struct Pair pair = {7, {1, 2, 3}};
static __thread unsigned char bytes[32];
static __thread double real = 1.5;
static _Thread_local int *self;

/* The arguments are live over the address computations. */
static NOINLINE long args(long a, long b, double x, int c, long d, long e, float y, long f, long g) {
    counter += c;
    real += x;
    pair.b[c & 1] += a;
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + (long)(x * 8) + (long)(y * 16) + counter;
}

static NOINLINE int loops(int n) {
    int s = 0;
    for (int i = 0; i < n; i++) {
        counter += i;
        bytes[i % 32]++;
        s += bytes[(i + 1) % 32] + global_tl;
        if (i == 1000000)
            pair.a = 0;         /* not on each iteration */
    }
    return s + counter;
}

static NOINLINE int *address(int which) { return which ? &counter : &pair.a; }
static NOINLINE void bump(int *p) { ++*p; }

static NOINLINE int calls(void) {
    counter = 1;
    bump(&counter);
    int a = counter;
    bump(address(1));
    return a * 10 + counter;
}

static NOINLINE int maybe(int take) {
    if (take)
        return global_tl;
    return -1;
}

/* Values in all registers, before and after. */
static NOINLINE double pressure(long s, double d) {
    long a = s + 1, b = s * 3, c = s ^ 5, e = s - 7, f = s << 2, g = s | 9, h = s * 11, i = s + 13, j = s ^ 21;
    long k = s * 17, l = s - 19, m = s + 23, n = s * 29;
    double p = d + 1, q = d * 2, r = d - 3, t = d * d, u = d / 2;
    counter = (int)a;
    real = p;
    a += pair.b[0], b ^= pair.b[1], c += global_tl;
    return (double)(a + 2 * b + 3 * c + 4 * e + 5 * f + 6 * g + 7 * h + 8 * i + 9 * j + 10 * k + 11 * l + 12 * m + 13 * n +
                    counter) + p + 2 * q + 3 * r + 4 * t + 5 * u + real;
}

static void *thread(void *arg) {
    int id = (int)(long)arg;
    ASSERT(0, counter);
    ASSERT(7, pair.a);
    ASSERT(3, global_tl);
    self = &counter;
    for (int i = 0; i < 1000; i++) {
        counter += id;
        __atomic_fetch_add(&pair.b[2], id, __ATOMIC_RELAXED);
        __atomic_fetch_add(self, 1, __ATOMIC_SEQ_CST);
    }
    ASSERT(1000 * (id + 1), counter);
    ASSERT(3 + 1000 * id, pair.b[2]);
    ASSERT(1, self == address(1));
    return self;
}

int main(void) {
    ASSERT(1 + 4 + 9 + 16 + 25 + 48 + 63 + 4 + 8 + 3, args(1, 2, 0.5, 3, 4, 5, 0.5f, 8, 9));
    ASSERT_DBL(2.0, real);
    ASSERT(3, pair.b[1]);
    counter = 0;
    ASSERT(64 * 3 + 32 + 2 + 64 * 63 / 2, loops(64));
    ASSERT(2, bytes[5]);
    ASSERT(7, pair.a);
    ASSERT(23, calls());
    ASSERT(3, maybe(1));
    ASSERT(-1, maybe(0));
    ASSERT_DBL(3162.25, pressure(4, 1.5));
    counter = -1;
    pthread_t t[3];
    void *where[3];
    for (long i = 0; i < 3; i++)
        ASSERT(0, pthread_create(&t[i], 0, thread, (void *)i));
    for (int i = 0; i < 3; i++) {
        pthread_join(t[i], &where[i]);
        ASSERT(1, where[i] != &counter);
    }
    ASSERT(-1, counter);
    ASSERT(3, pair.b[2]);
    printf("OK\n");
    return 0;
}
