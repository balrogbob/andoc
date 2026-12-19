/* Preprocessor, checked at run time: stringizing, token pasting, variadic
 * macros (including GNU comma elision and __VA_OPT__), #if arithmetic,
 * __COUNTER__, __has_include, __has_builtin, _Pragma, #line and the
 * predefined macros. */
#include "test.h"

#define STR(x) #x
#define XSTR(x) STR(x)
#define CAT(a, b) a ## b
#define XCAT(a, b) CAT(a, b)
#define CAT3(a, b, c) a ## b ## c
#define ADD(a, b) ((a) + (b))
#define FIRST(a, ...) a
#define COUNT(...) (sizeof((int[]){__VA_ARGS__}) / sizeof(int))
#define GNU_ARGS(fmt, ...) printf(fmt, ## __VA_ARGS__)
#define OPT(a, ...) a __VA_OPT__(- __VA_ARGS__ -) end
#define EMPTY
#define PLUS_ONE(x) (x + 1)
#define TWICE(x) ((x) * 2)
#define NESTED TWICE(PLUS_ONE(3))
#define LAYERS XSTR(LAYER_VALUE)
#define LAYER_VALUE 42
#define SELF_REF(x) SELF_REF_INNER(x)
#define SELF_REF_INNER(x) x * 10
#define FUNC_LIKE_NAME(x) x##_suffix
#define HASH_IN_STR "a # b"
#define LONG_ARGS(a, b, c, d, e, f, g, h) (a + b + c + d + e + f + g + h)

#if defined(STR) && !defined(NOT_DEFINED) && (1 + 2 * 3 == 7)
#define IF_RESULT 1
#else
#define IF_RESULT 0
#endif

#if (10 / 3 == 3) && (10 % 3 == 1) && (-7 / 2 == -3) && (1 << 4 == 16)
#define ARITH_OK 1
#else
#define ARITH_OK 0
#endif

#if 0x10 == 16 && 010 == 8 && 'A' == 65 && 1u - 2 > 0
#define LITERALS_OK 1
#else
#define LITERALS_OK 0
#endif

#if (0 ? 1 : 2) == 2 && (1 || (1 / 0)) && !(0 && (1 / 0))
#define LOGIC_OK 1
#else
#define LOGIC_OK 0
#endif

#if __STDC_VERSION__ >= 201112L
#define C11_OK 1
#else
#define C11_OK 0
#endif

#if __has_include("test.h")
#define HAS_TEST_H 1
#else
#define HAS_TEST_H 0
#endif

#if __has_include(<stddef.h>)
#define HAS_STDDEF 1
#else
#define HAS_STDDEF 0
#endif

#if __has_include("this_file_does_not_exist_xyz.h")
#define HAS_MISSING 1
#else
#define HAS_MISSING 0
#endif

#if __has_builtin(__builtin_expect) && __has_builtin(__builtin_clz)
#define HAS_BUILTINS 1
#else
#define HAS_BUILTINS 0
#endif

#if __has_builtin(__builtin_no_such_builtin_xyz)
#define HAS_FAKE 1
#else
#define HAS_FAKE 0
#endif

#define COUNTER_A __COUNTER__
#define COUNTER_B __COUNTER__

#line 500
static const int line_at_500 = __LINE__;

static void t_stringize(void) {
    ASSERT(0, strcmp(STR(hello), "hello"));
    ASSERT(0, strcmp(STR(a + b), "a + b"));
    ASSERT(0, strcmp(STR(  spaced   out  ), "spaced out"));
    ASSERT(0, strcmp(STR("quoted" 'c'), "\"quoted\" 'c'"));
    ASSERT(0, strcmp(XSTR(LAYER_VALUE), "42"));
    ASSERT(0, strcmp(LAYERS, "42"));
    ASSERT(0, strcmp(HASH_IN_STR, "a # b"));
    ASSERT(0, strcmp(STR(1.5e3), "1.5e3"));
}

static void t_paste(void) {
    int CAT(var, 1) = 11;
    int XCAT(var, 2) = 22;
    ASSERT(11, var1);
    ASSERT(22, var2);
    ASSERT(123, CAT3(1, 2, 3));
    ASSERT(0, strcmp(XSTR(CAT(x, y)), "xy"));
    int FUNC_LIKE_NAME(total) = 7;
    ASSERT(7, total_suffix);
    ASSERT(12, CAT(1, 2));
}

static void t_variadic(void) {
    ASSERT(1, FIRST(1));
    ASSERT(5, FIRST(5, 6, 7));
    ASSERT(3, COUNT(1, 2, 3));
    ASSERT(1, COUNT(9));
    ASSERT(6, ADD(2, 4));
    ASSERT(3, LONG_ARGS(0, 0, 0, 0, 0, 0, 1, 2));
    ASSERT(0, strcmp(XSTR(OPT(a)), "a end"));
    ASSERT(0, strcmp(XSTR(OPT(a, b)), "a - b - end"));
    ASSERT(0, strcmp(XSTR(EMPTY), ""));
}

static void t_macros_in_args(void) {
    ASSERT(8, NESTED);
    ASSERT(31, PLUS_ONE(PLUS_ONE(2) * 10));
    ASSERT(70, SELF_REF(7));
    ASSERT(3, PLUS_ONE(1) - 3 + 4);
    ASSERT(12, TWICE(PLUS_ONE(5)));
}

static void t_if_expressions(void) {
    ASSERT(1, IF_RESULT);
    ASSERT(1, ARITH_OK);
    ASSERT(1, LITERALS_OK);
    ASSERT(1, LOGIC_OK);
    ASSERT(1, C11_OK);
    ASSERT(1, HAS_TEST_H);
    ASSERT(1, HAS_STDDEF);
    ASSERT(0, HAS_MISSING);
    ASSERT(1, HAS_BUILTINS);
    ASSERT(0, HAS_FAKE);
}

static void t_counter_and_lines(void) {
    ASSERT(0, COUNTER_A);
    ASSERT(1, COUNTER_B);
    ASSERT(2, __COUNTER__);
    ASSERT(500, line_at_500);
    ASSERT(1, __LINE__ > 500);
    ASSERT(1, __STDC__);
    ASSERT(1, strlen(__FILE__) > 4);
}

static void t_predefined(void) {
    ASSERT(0, strcmp(__func__, "t_predefined"));
    ASSERT(0, strcmp(__FUNCTION__, "t_predefined"));
    ASSERT(201112, __STDC_VERSION__);
}

#define FLAG_VALUE(name) ((name) ? 1 : 0)

static void t_pragma(void) {
    _Pragma("GCC diagnostic push") int pragma_var = 4;
    _Pragma("GCC diagnostic pop")
    ASSERT(4, pragma_var);
    ASSERT(1, FLAG_VALUE(pragma_var));
    ASSERT(0, FLAG_VALUE(0));
}

int main(void) {
    t_stringize();
    t_paste();
    t_variadic();
    t_macros_in_args();
    t_if_expressions();
    t_counter_and_lines();
    t_predefined();
    t_pragma();
    GNU_ARGS("%s", "");
    GNU_ARGS("%d\n", 1);
    printf("OK\n");
    return 0;
}
