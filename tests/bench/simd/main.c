/* main.c - prints the best time of one pass in ns and the result of the loop. */
#include "bench.h"
#include <inttypes.h>
#include <stdio.h>
#include <time.h>

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

int main(void) {
  double best = 1e30, start = now();
  uint64_t result = 0;
  setup();
  while (now() - start < 150e6) {
    double t = now();
    for (int i = 0; i < 8; i++)
      result = run();
    t = (now() - t) / 8;
    best = t < best ? t : best;
  }
  printf("%s %.1f %zu %016" PRIx64 "\n", name, best, work, result);
  return 0;
}
