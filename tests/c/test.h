/* Minimal test framework for the AndoC end-to-end suite.
 *
 * Deliberately declares its few libc functions by hand so that test files
 * need no system headers (tests that need more include them explicitly).
 * The implementations live in common.c, which is built by the host compiler.
 */
#ifndef ANDOC_TEST_H
#define ANDOC_TEST_H

int printf(const char *fmt, ...);
int snprintf(char *buf, unsigned long n, const char *fmt, ...);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, unsigned long n);
unsigned long strlen(const char *s);
void *memcpy(void *d, const void *s, unsigned long n);
void *memset(void *d, int c, unsigned long n);
int memcmp(const void *a, const void *b, unsigned long n);
void exit(int status);

void assert_eq(long want, long got, const char *code, const char *file, int line);
void assert_ueq(unsigned long want, unsigned long got, const char *code,
                const char *file, int line);
void assert_dbl(double want, double got, const char *code, const char *file, int line);
void assert_str(const char *want, const char *got, const char *code,
                const char *file, int line);

/* Signed/unsigned integers: the value is compared as its 64-bit pattern. */
#define ASSERT(want, got) assert_eq((long)(want), (long)(got), #got, __FILE__, __LINE__)
#define ASSERT_U(want, got) \
    assert_ueq((unsigned long)(want), (unsigned long)(got), #got, __FILE__, __LINE__)
/* Exact comparison of doubles (-0.0 differs from 0.0; NaN equals NaN). */
#define ASSERT_DBL(want, got) \
    assert_dbl((double)(want), (double)(got), #got, __FILE__, __LINE__)
#define ASSERT_STR(want, got) assert_str((want), (got), #got, __FILE__, __LINE__)
#define ASSERT_TRUE(c) assert_eq(1, (c) != 0, #c, __FILE__, __LINE__)
#define ASSERT_FALSE(c) assert_eq(0, (c) != 0, #c, __FILE__, __LINE__)

#endif
