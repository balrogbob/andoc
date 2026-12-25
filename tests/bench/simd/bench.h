/* bench.h - what a benchmark defines: its name, the loop, and the number of
   bytes or items that one call works on. main.c calls run() many times. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined __x86_64__
#include <immintrin.h>
#define X86 1
#elif defined __aarch64__
#include <arm_neon.h>
#define ARM 1
#endif

extern const char name[];
extern const size_t work;
void setup(void);        /* fills the arrays */
uint64_t run(void);      /* one pass; the result has to be the same for all compilers */

/* Random bytes that are the same everywhere. */
static inline void fill(void *p, size_t n) {
  uint32_t x = 12345;
  for (size_t i = 0; i < n; i++) {
    x = x * 1664525 + 1013904223;
    ((unsigned char *)p)[i] = (unsigned char)(x >> 24);
  }
}
