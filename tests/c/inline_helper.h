/* Header used by inline.c. It defines functions that inline.c mostly never
 * calls: an unused static inline function that references a function which
 * is never defined anywhere, so emitting it would cause a link error. */
#ifndef ANDOC_INLINE_HELPER_H
#define ANDOC_INLINE_HELPER_H

struct Vec2 { double x, y; };

int undefined_anywhere_for_inline_test(int x);

static inline int helper_unused(int x) {
    return undefined_anywhere_for_inline_test(x) + 1;
}

static inline int helper_used(int x) { return x * 4; }

static inline int helper_calls_static(int x) { return helper_used(x) + 1; }

static inline __attribute__((always_inline)) int helper_always(int x) { return x - 1; }

static inline int helper_next_id(void) {
    static int id = 0;
    return ++id;
}

static inline struct Vec2 helper_vec(double a, double b) {
    struct Vec2 v;
    v.x = a;
    v.y = b;
    return v;
}

/* C99 inline definition: not an external definition in a TU that has no
 * non-inline declaration of it. */
inline int helper_inline_only(int x) { return x + 100; }

/* extern inline: this TU provides the external definition. */
extern inline int helper_extern_inline(int x) { return x * 9; }

extern inline int helper_ext_add(int a, int b) { return a + b; }

#endif
