/* Arithmetic on bit-fields: one whose values fit in an int becomes an int,
 * also when it is declared unsigned or long long (C11 6.3.1.1p2). */
#include "test.h"
#include <stdarg.h>

enum e { E0, E1, E2 };
struct s {
    unsigned a : 3;
    unsigned long long b : 20;
    unsigned c : 32;
    unsigned long long d : 32;
    unsigned long long e : 64;
    long long f : 32;
    enum e g : 4;
    _Bool h : 1;
    unsigned i : 31;
};
static struct s x = {7, 5, 1, 1, 1, -1, E2, 1, 0x7fffffff};
__attribute__((noinline)) static struct s *at(void) { return &x; }
__attribute__((noinline)) static int nth(int n, ...) {
    va_list ap;
    va_start(ap, n);
    int r = 0;
    while (n--)
        r = va_arg(ap, int);
    va_end(ap);
    return r;
}

#define IS_INT(e) _Generic((e), int: 1, default: 0)
#define IS_UINT(e) _Generic((e), unsigned: 1, default: 0)
#define IS_ULLONG(e) _Generic((e), unsigned long long: 1, default: 0)

int main(void) {
    int zero = 0;
    ASSERT(1, x.a - 8 < 0);
    ASSERT(-1, (x.a - 8 + zero) / 1);
    ASSERT(1, x.b - 8 < 0);
    ASSERT(0, x.c - 8 < 0);
    ASSERT(0, x.d - 8 < 0);
    ASSERT(0, x.e - 8 < 0);
    ASSERT(1, x.f < 0);
    ASSERT(1, x.g - 3 < 0);
    ASSERT(1, x.h - 2 < 0);
    ASSERT(1, x.a > -1);
    ASSERT(0, x.c > -1);
    ASSERT(1, -x.a < 0);
    ASSERT(1, ~x.a < 0);
    ASSERT(-1, (x.a << 1) - 15);
    ASSERT(1, at()->a - 8 < 0);
    ASSERT(1, (zero ? x.b : x.a) - 8 < 0);
    ASSERT(1, x.a++ - 8 < 0);
    ASSERT(0, x.a);
    ASSERT(1, x.a-- - 8 < 0);
    ASSERT(7, x.a);
    ASSERT(1, (x.a = 6) - 8 < 0);
    ASSERT(1, --x.a - 8 < 0);
    ASSERT(1, (x.a += 1) - 8 < 0);
    x.a = 6;
    x.a /= -1;
    ASSERT(2, x.a);
    ASSERT(-3, (x.a - 8) / 2);
    ASSERT(-1, (x.a - 8) >> 3);

    ASSERT(1, IS_INT(x.a + x.a));
    ASSERT(1, IS_INT(+x.b));
    ASSERT(1, IS_INT(x.i << 1));
    ASSERT(1, IS_UINT(+x.c));
    ASSERT(1, IS_UINT(x.d + 1));
    ASSERT(1, IS_ULLONG(x.e + 1));
    ASSERT(1, IS_INT(~x.f));
    ASSERT(1, IS_INT(x.g + x.h));

    ASSERT(-7, nth(3, x.b, x.a, -7));
    ASSERT(5, nth(1, x.b));
    ASSERT(-1, nth(2, 0, x.f));
    switch (x.a - 3) {
    case -1: break;
    default: ASSERT(0, 1);
    }
    printf("OK\n");
    return 0;
}
