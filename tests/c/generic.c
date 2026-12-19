/* C11 features: _Generic selection (with qualifiers, pointers, default),
 * _Static_assert at file, block and struct-member scope, _Alignas and
 * _Alignof, and _Noreturn functions that are declared but never reached. */
#include "test.h"

#define KIND(x) _Generic((x), \
    char: 1, signed char: 2, unsigned char: 3, \
    short: 4, unsigned short: 5, int: 6, unsigned int: 7, \
    long: 8, unsigned long: 9, long long: 10, unsigned long long: 11, \
    float: 12, double: 13, default: 0)

#define NAME(x) _Generic((x), int: "int", double: "double", char *: "char*", \
    const char *: "const char*", default: "other")

_Static_assert(sizeof(int) == 4, "int must be 4 bytes");
_Static_assert(_Alignof(double) == 8, "double alignment");
_Static_assert(sizeof(long) == 8, "LP64");

struct Checked {
    int a;
    _Static_assert(sizeof(int) == 4, "member scope");
    char b;
};

static _Alignas(32) char aligned_global[4];
static _Alignas(double) char dbl_aligned;
_Alignas(16) int aligned_int_global = 3;

_Noreturn static void never_called(int code) {
    exit(code);
}

_Noreturn static void never_returns_path(int flag) {
    if (flag) exit(3);
    exit(4);
}

static int select_fn(int x) { return x + 1000; }
static int other_fn(int x) { return x - 1000; }

static int dispatch(int which, int x) {
    int (*fp)(int) = _Generic(which, int: select_fn, default: other_fn);
    return fp(x);
}

static int generic_value(double d) {
    return _Generic(d, float: 1, double: 2, long double: 3, default: 4);
}

static void t_generic_basic(void) {
    ASSERT(6, KIND(1));
    ASSERT(6, KIND('a'));
    ASSERT(2, KIND((signed char)1));
    ASSERT(3, KIND((unsigned char)1));
    ASSERT(4, KIND((short)1));
    ASSERT(5, KIND((unsigned short)1));
    ASSERT(7, KIND(1u));
    ASSERT(8, KIND(1L));
    ASSERT(9, KIND(1UL));
    ASSERT(10, KIND(1LL));
    ASSERT(11, KIND(1ULL));
    ASSERT(12, KIND(1.0f));
    ASSERT(13, KIND(1.0));
    ASSERT(0, KIND("str"));
}

static void t_generic_qualifiers(void) {
    const int ci = 5;
    volatile int vi = 6;
    ASSERT(6, KIND(ci));
    ASSERT(6, KIND(vi));
    ASSERT(0, KIND(&ci));
    ASSERT(1, _Generic(&ci, const int *: 1, int *: 2, default: 3));
    int mi = 0;
    ASSERT(2, _Generic(&mi, const int *: 1, int *: 2, default: 3));
    ASSERT(2, _Generic(ci, const int: 1, int: 2));
}

static void t_generic_pointers(void) {
    char *cp = 0;
    const char *ccp = 0;
    ASSERT(0, strcmp(NAME(1), "int"));
    ASSERT(0, strcmp(NAME(2.0), "double"));
    ASSERT(0, strcmp(NAME(cp), "char*"));
    ASSERT(0, strcmp(NAME(ccp), "const char*"));
    ASSERT(0, strcmp(NAME(1L), "other"));
    ASSERT(0, strcmp(NAME("lit"), "char*"));
}

static void t_generic_types_in_expr(void) {
    ASSERT(3, _Generic(1, int: 3, default: 4));
    ASSERT(4, _Generic(1.0, int: 3, default: 4));
    ASSERT(1, sizeof(_Generic(1, char: 'a', int: 1)) == sizeof(int));
    ASSERT(2, _Generic('a', char: 1, int: 2));
    ASSERT(1001, dispatch(0, 1));
    ASSERT(1001, dispatch(1, 1));
    ASSERT(1001, dispatch(2, 1));
    ASSERT(2, generic_value(1.0));
    ASSERT(2, generic_value(1));
    ASSERT(12, _Generic(1.0f, float: 12, double: 13));
}

static void t_alignment(void) {
    ASSERT(0, (long)aligned_global % 32);
    ASSERT(0, (long)&aligned_int_global % 16);
    ASSERT(3, aligned_int_global);
    ASSERT(8, _Alignof(double));
    ASSERT(1, _Alignof(char));
    ASSERT(2, _Alignof(short));
    ASSERT(4, _Alignof(int));
    ASSERT(8, _Alignof(long));
    ASSERT(8, _Alignof(void *));
    ASSERT(8, _Alignof(struct { char c; long l; }));
    ASSERT(4, _Alignof(float));
    _Alignas(64) char local_aligned[4];
    ASSERT(0, (long)local_aligned % 64);
    _Alignas(long) char as_type[2];
    ASSERT(0, (long)as_type % 8);
    ASSERT(0, (long)&dbl_aligned % 8);
}

static void t_static_assert_block(void) {
    _Static_assert(sizeof(char) == 1, "block scope");
    _Static_assert(1, "no message needed by C23 but allowed here");
    struct Checked c;
    c.a = 9;
    c.b = 'z';
    ASSERT(9, c.a);
    ASSERT('z', c.b);
}

static void t_noreturn_not_reached(int flag) {
    if (flag == 12345) never_called(1);
    if (flag == 54321) never_returns_path(1);
}

int main(void) {
    t_generic_basic();
    t_generic_qualifiers();
    t_generic_pointers();
    t_generic_types_in_expr();
    t_alignment();
    t_static_assert_block();
    t_noreturn_not_reached(0);
    printf("OK\n");
    return 0;
}
