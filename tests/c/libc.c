/* Calls from andoc code into the C library and back: qsort/bsearch with an
 * andoc comparator, snprintf with many formats, strtod/strtol, memory
 * functions, setjmp/longjmp, errno and getenv. */
#include "test.h"
#include <setjmp.h>
#include <errno.h>
#include <stdlib.h>

static int compare_int(const void *a, const void *b) {
    int x = *(const int *)a;
    int y = *(const int *)b;
    return (x > y) - (x < y);
}

static int compare_desc_str(const void *a, const void *b) {
    return strcmp(*(const char *const *)b, *(const char *const *)a);
}

struct Item { int key; char name[8]; };

static int compare_item(const void *a, const void *b) {
    const struct Item *x = (const struct Item *)a;
    const struct Item *y = (const struct Item *)b;
    return x->key - y->key;
}

static jmp_buf jb;
static int jumps;

static int thrower(int depth) {
    if (depth == 0) longjmp(jb, 42);
    return thrower(depth - 1) + 1;
}

static int deep_setjmp(void) {
    int r = setjmp(jb);
    if (r == 0) {
        thrower(5);
        return -1;
    }
    jumps++;
    return r;
}

static void t_qsort(void) {
    int a[7] = { 5, -1, 9, 3, 3, 0, 7 };
    int sorted[7] = { -1, 0, 3, 3, 5, 7, 9 };
    int i;
    qsort(a, 7, sizeof a[0], compare_int);
    for (i = 0; i < 7; i++) ASSERT(sorted[i], a[i]);
    const char *words[] = { "apple", "pear", "banana" };
    qsort(words, 3, sizeof words[0], compare_desc_str);
    ASSERT_STR("pear", words[0]);
    ASSERT_STR("apple", words[2]);
    struct Item items[3] = { { 30, "c" }, { 10, "a" }, { 20, "b" } };
    qsort(items, 3, sizeof(struct Item), compare_item);
    ASSERT(10, items[0].key);
    ASSERT('c', items[2].name[0]);
    qsort(a, 0, sizeof a[0], compare_int);
    ASSERT(-1, a[0]);
}

static void t_bsearch(void) {
    int table[5] = { 2, 4, 6, 8, 10 };
    int key = 8;
    int *hit = bsearch(&key, table, 5, sizeof table[0], compare_int);
    ASSERT(3, hit - table);
    key = 5;
    ASSERT(0, bsearch(&key, table, 5, sizeof table[0], compare_int) != 0);
}

static void t_snprintf(void) {
    char buf[128];
    int n;
    n = snprintf(buf, sizeof buf, "%d|%5d|%-5d|%05d|%+d", 42, 42, 42, 42, 42);
    ASSERT_STR("42|   42|42   |00042|+42", buf);
    ASSERT(24, n);
    snprintf(buf, sizeof buf, "%u %x %X %o %%", 3000000000u, 255u, 255u, 8u);
    ASSERT_STR("3000000000 ff FF 10 %", buf);
    snprintf(buf, sizeof buf, "%ld %lld %lu %llu", -5L, -6LL, 7UL, 8ULL);
    ASSERT_STR("-5 -6 7 8", buf);
    snprintf(buf, sizeof buf, "%c%c%c", 'x', 'y', 'z');
    ASSERT_STR("xyz", buf);
    snprintf(buf, sizeof buf, "%s/%10s/%-6s|", "a", "right", "left");
    ASSERT_STR("a/     right/left  |", buf);
    snprintf(buf, sizeof buf, "%.3s", "truncate");
    ASSERT_STR("tru", buf);
    snprintf(buf, sizeof buf, "%.2f %8.3f %e %g %g", 3.14159, 2.5, 1000.0, 0.5, 1e10);
    ASSERT_STR("3.14    2.500 1.000000e+03 0.5 1e+10", buf);
    snprintf(buf, sizeof buf, "%p", (void *)0);
    ASSERT(1, buf[0] == '(' || buf[0] == '0' || buf[0] == 'n' || buf[0] == '(');
    snprintf(buf, sizeof buf, "%hd %hhu", (short)-3, (unsigned char)300);
    ASSERT_STR("-3 44", buf);
    snprintf(buf, sizeof buf, "%zu %td", (unsigned long)123, (long)-4);
    ASSERT_STR("123 -4", buf);
    n = snprintf(buf, 4, "%s", "abcdef");
    ASSERT(6, n);
    ASSERT_STR("abc", buf);
}

static void t_strtod_strtol(void) {
    char *end = 0;
    double d = strtod("2.5e2xyz", &end);
    ASSERT_DBL(250, d);
    ASSERT_STR("xyz", end);
    ASSERT_DBL(-0.125, strtod("-0.125", 0));
    long v = strtol("  -1234", 0, 10);
    ASSERT(-1234, v);
    ASSERT(255, strtol("ff", 0, 16));
    ASSERT(8, strtol("010", 0, 0));
    ASSERT(0, strtol("0", 0, 10));
    unsigned long long big = strtoull("18446744073709551615", 0, 10);
    ASSERT_U(0xFFFFFFFFFFFFFFFFull, big);
    ASSERT(42, atoi("42"));
    ASSERT(-7, atoi("-7abc"));
}

static void t_memory(void) {
    char *p = malloc(32);
    ASSERT(1, p != 0);
    memset(p, 'a', 31);
    p[31] = 0;
    ASSERT(31, strlen(p));
    char *q = malloc(32);
    memcpy(q, p, 32);
    ASSERT(0, memcmp(p, q, 32));
    q[5] = 'b';
    ASSERT(1, memcmp(p, q, 32) < 0);
    free(p);
    free(q);
    void *z = calloc(4, sizeof(int));
    ASSERT(0, ((int *)z)[3]);
    z = realloc(z, 64);
    ASSERT(1, z != 0);
    free(z);
}

static void t_setjmp(void) {
    ASSERT(42, deep_setjmp());
    ASSERT(1, jumps);
    int r = setjmp(jb);
    if (r == 0) longjmp(jb, 7);
    ASSERT(7, r);
}

static void t_errno(void) {
    errno = 0;
    char *end;
    long v = strtol("99999999999999999999999", &end, 10);
    ASSERT(ERANGE, errno);
    ASSERT(1, v == 0x7FFFFFFFFFFFFFFFL || v == -0x7FFFFFFFFFFFFFFFL - 1);
    errno = 0;
    ASSERT(0, errno);
    errno = EINVAL;
    ASSERT(EINVAL, errno);
    int *ep = &errno;
    *ep = 0;
    ASSERT(0, errno);
}

static void t_getenv(void) {
    ASSERT(0, getenv("ANDOC_TEST_SURELY_UNSET_VARIABLE") != 0);
    ASSERT(1, getenv("PATH") != 0);
    ASSERT(1, strlen(getenv("PATH")) > 0);
}

int main(void) {
    t_qsort();
    t_bsearch();
    t_snprintf();
    t_strtod_strtol();
    t_memory();
    t_setjmp();
    t_errno();
    t_getenv();
    printf("OK\n");
    return 0;
}
