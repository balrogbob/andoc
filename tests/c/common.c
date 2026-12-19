/* Assertion helpers for the AndoC end-to-end suite. Built by the host
 * compiler (never by andoc) so that a broken andoc cannot hide failures. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

void assert_eq(long want, long got, const char *code, const char *file, int line) {
    if (want != got) {
        printf("%s:%d: %s => %ld expected but got %ld\n", file, line, code, want, got);
        exit(1);
    }
}

void assert_ueq(unsigned long want, unsigned long got, const char *code,
                const char *file, int line) {
    if (want != got) {
        printf("%s:%d: %s => %lu expected but got %lu\n", file, line, code, want, got);
        exit(1);
    }
}

void assert_dbl(double want, double got, const char *code, const char *file, int line) {
    int ok;
    if (want != want || got != got) {
        ok = (want != want) && (got != got);
    } else {
        uint64_t a, b;
        memcpy(&a, &want, 8);
        memcpy(&b, &got, 8);
        ok = (a == b);
    }
    if (!ok) {
        printf("%s:%d: %s => %.17g expected but got %.17g\n", file, line, code, want, got);
        exit(1);
    }
}

void assert_str(const char *want, const char *got, const char *code,
                const char *file, int line) {
    if (strcmp(want, got) != 0) {
        printf("%s:%d: %s => \"%s\" expected but got \"%s\"\n", file, line, code, want, got);
        exit(1);
    }
}
