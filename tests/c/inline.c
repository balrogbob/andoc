/* inline functions following C99 rules: static inline functions in a header
 * that are never called (and reference an undefined function) must not be
 * emitted; extern inline gives an external definition; an inline definition
 * made external by a later extern declaration; static locals in inline
 * functions; struct and floating arguments; side effects evaluated once. */
#include "test.h"
#include "inline_helper.h"

/* inline definition plus a later extern declaration: external definition */
inline int late_extern(int x) { return x + 7; }
extern int late_extern(int x);

static int counter_value;

static inline int bump(int by) {
    counter_value += by;
    return counter_value;
}

static inline int local_inline(int x) { return x * 2; }

static inline int twice_local(int x) { return local_inline(local_inline(x)); }

static inline int recursive_inline(int n) {
    return n <= 0 ? 0 : n + recursive_inline(n - 1);
}

static inline double mid_double(double a, double b) { return (a + b) / 2; }

static inline int calls_nonstatic(int x) { return late_extern(x) * 10; }

static int (*fp_helper)(int) = helper_used;

static void t_basic(void) {
    ASSERT(12, helper_used(3));
    ASSERT(13, helper_calls_static(3));
    ASSERT(2, helper_always(3));
    ASSERT(18, helper_extern_inline(2));
    ASSERT(0, helper_extern_inline(0));
    ASSERT(10, late_extern(3));
    ASSERT(8, local_inline(4));
    ASSERT(16, twice_local(4));
    ASSERT(15, recursive_inline(5));
    ASSERT(0, recursive_inline(0));
    ASSERT(12, fp_helper(3));
    ASSERT(20, fp_helper(5));
    ASSERT(1, fp_helper == helper_used);
}

static void t_external_and_static(void) {
    ASSERT(9, helper_ext_add(4, 5));
    ASSERT(-1, helper_ext_add(-3, 2));
    ASSERT(70, calls_nonstatic(0));
    ASSERT(0, calls_nonstatic(-7));
}

static void t_side_effects(void) {
    int i = 2;
    ASSERT(8, helper_used(i++));
    ASSERT(3, i);
    counter_value = 0;
    ASSERT(5, bump(5));
    ASSERT(5, counter_value);
    ASSERT(12, bump(7));
    ASSERT(12, counter_value);
}

static void t_static_local_and_struct(void) {
    ASSERT(1, helper_next_id());
    ASSERT(2, helper_next_id());
    ASSERT(3, helper_next_id());
    struct Vec2 v = helper_vec(1.5, -2.0);
    ASSERT_DBL(1.5, v.x);
    ASSERT_DBL(-2.0, v.y);
    ASSERT_DBL(0.25, mid_double(0.5, 0.0));
}

static void t_loops(void) {
    int i, total = 0;
    for (i = 0; i < 10; i++) total += helper_used(i);
    ASSERT(180, total);
    double sum = 0;
    for (i = 1; i <= 4; i++) sum += mid_double(i, i);
    ASSERT_DBL(10, sum);
}

int main(void) {
    t_basic();
    t_external_and_static();
    t_side_effects();
    t_static_local_and_struct();
    t_loops();
    printf("OK\n");
    return 0;
}
