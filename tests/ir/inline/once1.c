// Static functions called once (ir_inline_once): moved into their only
// caller whatever their size when the call is in a loop; not when the call
// site is duplicated by an inline wrapper, the address is taken, or the
// function is recursive. Output must match -O0.
#include <stdio.h>

static int counter;

// Large (well over the size limits), static, one call site, in a loop.
static long big_once(long a, long b, int mode) {
    static int calls;   // a static local survives the move
    calls++;
    long r = 0;
    if (mode == 0) {
        r = a % b;
        r += ((r != 0) & ((r ^ b) < 0)) * b;
    } else if (mode == 1) {
        r = a / b;
    } else if (mode == 2) {
        r = a * b - (a >> 3) + (b << 2);
    } else {
        for (int i = 0; i < (int)(a & 7); i++)
            r += i * b;
    }
    switch ((int)(a & 3)) {
    case 0: r ^= 0x55; break;
    case 1: r += 17; break;
    case 2: r -= a; break;
    default: r = r * 3 + 1; break;
    }
    if (a > 1000) r += a / 7;
    if (b < -5) r -= b * 11;
    if ((a ^ b) & 1) r = -r;
    counter += calls & 1;
    return r;
}

// Called once from an inline wrapper that is used twice.
static long helper(long x) {
    long s = 0;
    for (int i = 0; i < 5; i++)
        s += (x >> i) ^ i;
    return s + x % 13;
}
static inline long wrap(long x) { return helper(x) + 1; }

// Called once, but its address is taken too.
static long addr_taken(long x) { return x * 3 + counter; }
static long (*fp)(long) = addr_taken;

// Recursive: calls itself, called once from outside.
static long rec(long n) { return n <= 1 ? 1 : n * rec(n - 1) % 1000003; }

int main(void) {
    long acc = 0;
    for (long i = -40; i < 40; i++)
        for (int m = 0; m < 4; m++)
            acc += big_once(i * 37 + m, (i % 5) - 7 + m, m);
    printf("%ld %d\n", acc, counter);
    printf("%ld %ld\n", wrap(12345), wrap(-777));
    printf("%ld %ld\n", addr_taken(5), fp(6));
    printf("%ld\n", rec(20));
    return 0;
}
