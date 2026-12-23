/* The order in which operands with side effects are evaluated: C leaves it
 * open, but programs (NumPy's Mersenne Twister for one) expect what GCC and
 * Clang do. */
#include "test.h"
#include <stdint.h>

#define NOINLINE __attribute__((noinline))

static uint32_t count;
static int global;
struct bits { unsigned a : 3; int b : 5; };
static struct bits bits = {7, -9};

NOINLINE static uint32_t next(void) { return ++count; }
static inline uint32_t next_inline(void) { return ++count; }
NOINLINE static double next_double(void) { return ++count; }
NOINLINE static int set_global(int v) { global = v; return 100; }
NOINLINE static struct bits *bits_of(int n) { count = count * 10 + n; return &bits; }

#define FROM_0(e) (count = 0, (e))

int main(void) {
    ASSERT(1, FROM_0((uint64_t)next() << 32 | next()) == 0x100000002);
    ASSERT(1, FROM_0((uint64_t)next_inline() << 32 | next_inline()) == 0x100000002);
    ASSERT(1, FROM_0(((__int128)next() << 64 | next()) >> 64) == 1);
    ASSERT(8, FROM_0(next() * 10 - next()));
    ASSERT(1234, FROM_0(((next() * 10 + next()) * 10 + next()) * 10 + next()));
    ASSERT(98, (int)FROM_0(next_double() * 100 - next_double()));
    ASSERT(98, (int)FROM_0(next() * 100 - next_double()));
    ASSERT(1, FROM_0(next() < next()));
    ASSERT(1, FROM_0(next() <= next()));
    ASSERT(0, FROM_0(next() > next()));
    ASSERT(0, FROM_0(next() >= next()));
    ASSERT(3, FROM_0(next() ^ next()));
    ASSERT(0, FROM_0(next() & next()));
    ASSERT(4, FROM_0(next() << next()));
    ASSERT(0, FROM_0(next() >> next()));
    ASSERT(1, FROM_0(next() % next()));
    if (FROM_0(next() > next()))
        ASSERT(0, 1);

    /* a call, then a read of what it changes */
    global = 1;
    ASSERT(105, set_global(5) + global);
    ASSERT(106, set_global(6) + *&global);
    /* a store, then a call that reads it */
    global = 0;
    ASSERT(1, (global = 7) == set_global(8) - 93);
    count = 5;
    ASSERT(-1, (int)(count++ + 1 - next()));

    /* pointers, bit-fields, compound literals in the operands */
    int a[4] = {1, 2, 3, 4};
    count = 0;
    ASSERT(-1, (int)((a + next()) - (a + next())));
    count = 0;
    ASSERT(12, bits_of(1)->a + bits_of(2)->a - 2);
    ASSERT(12, count);
    ASSERT(-1, (bits_of(1)->b - 1 + (int)next() * 0) / 10);
    ASSERT(1, (bits_of(1)->a - 8 + (int)next() * 0) < 0);

    /* compound assignment: the right side first */
    a[0] = a[1] = a[2] = a[3] = 0;
    count = 0;
    a[next()] += next();
    ASSERT(0, a[1]);
    ASSERT(1, a[2]);
    global = 1;
    global += set_global(20);
    ASSERT(120, global);
    global = 1;
    ASSERT(130, global + set_global(30));

    /* operands that are not evaluated, and constants */
    count = 0;
    ASSERT(4, sizeof(next() + next()));
    ASSERT(0, count);
    ASSERT(0, next() == 0 && next() + next());
    ASSERT(1, count);

    volatile int v = 3;
    ASSERT(9, v * v);
    ASSERT(7, v++ + v);
    printf("OK\n");
    return 0;
}
