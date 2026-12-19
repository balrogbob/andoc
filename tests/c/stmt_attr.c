/* Attributes in statement position: __attribute__((fallthrough)); and C23
 * [[fallthrough]]; are null statements (Cython emits the first whenever
 * __has_attribute(fallthrough) is true). Attributes before a declaration in
 * a block still start a declaration. */
#include "test.h"

static int pick(int n) {
    int r = 0;
    switch (n) {
    case 1:
        r += 1;
        __attribute__((fallthrough));
    case 2:
        r += 2;
        [[fallthrough]];
    case 3:
        r += 4;
        __attribute__((__fallthrough__)) ;
    default:
        r += 8;
    }
    return r;
}

static int decls(void) {
    __attribute__((unused)) int x = 5;
    __attribute__((aligned(16))) static int y = 7;
    [[maybe_unused]] int z = 1;
    ASSERT(0, (long)&y % 16);
    return x + y + z;
}

int main(void) {
#if __has_attribute(fallthrough)
    ASSERT(15, pick(1));
#endif
    ASSERT(14, pick(2));
    ASSERT(12, pick(3));
    ASSERT(8, pick(9));
    ASSERT(13, decls());
    printf("OK\n");
    return 0;
}
