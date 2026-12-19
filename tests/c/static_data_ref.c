/* A static function whose address is held only by static data that nothing
 * uses must still be emitted: the data is emitted, and its relocation must
 * not turn into an undefined global symbol (Cython's __Pyx_SelflessCall in
 * __Pyx_UnboundCMethod_Def has this shape). */
#include "test.h"

typedef void *(*method)(void *, void *);
struct def { const char *name; method fn; int flags; };

static void *selfless(void *a, void *const *args, long n, void *kw) {
    (void)kw;
    return n ? args[0] : a;
}
static struct def unbound = { "unbound", ((method)(void (*)(void))(selfless)), 3 };

static int helper(void) { return 42; }
static int (*const table[])(void) = { helper };

int main(void) {
    printf("OK\n");
    return 0;
}
