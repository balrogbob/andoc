/* tp.h - helpers for the thread tests: output with write(1), and checks that
 * count failures. Output is deterministic (no times, no addresses), so each
 * test's stdout must match the same program built with the host gcc. */
#ifndef TP_H
#define TP_H
#define _GNU_SOURCE 1
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int tp_failures;

static void tp_out(const char *s) {
  size_t n = strlen(s);
  while (n) {
    ssize_t w = write(1, s, n);
    if (w <= 0)
      break;
    s += w;
    n -= (size_t)w;
  }
}

static void tp_int(long v) {
  char buf[32];
  int i = 31;
  unsigned long u = v < 0 ? 0ul - (unsigned long)v : (unsigned long)v;
  buf[i] = 0;
  do {
    buf[--i] = (char)('0' + u % 10);
    u /= 10;
  } while (u);
  if (v < 0)
    buf[--i] = '-';
  tp_out(buf + i);
}

#define CHECK(c) do { if (!(c)) { tp_out("FAIL " __FILE__ ":"); tp_int(__LINE__); \
                                  tp_out(": " #c "\n"); tp_failures++; } } while (0)

/* Prints "<name>: ok" when no check of the section failed. */
static void tp_section(const char *name, int before) {
  if (tp_failures == before) {
    tp_out(name);
    tp_out(": ok\n");
  }
}

static int tp_done(void) {
  if (tp_failures) {
    tp_out("FAILURES ");
    tp_int(tp_failures);
    tp_out("\n");
    return 1;
  }
  tp_out("all ok\n");
  return 0;
}

static inline void tp_now(struct timespec *ts, clockid_t clk) {
  clock_gettime(clk, ts);
}

/* absolute deadline `ms` milliseconds from now on the given clock */
static inline void tp_deadline(struct timespec *ts, clockid_t clk, long ms) {
  tp_now(ts, clk);
  ts->tv_sec += ms / 1000;
  ts->tv_nsec += (ms % 1000) * 1000000L;
  if (ts->tv_nsec >= 1000000000L) {
    ts->tv_sec++;
    ts->tv_nsec -= 1000000000L;
  }
}

static inline long tp_elapsed_ms(const struct timespec *from, clockid_t clk) {
  struct timespec now;
  tp_now(&now, clk);
  return (now.tv_sec - from->tv_sec) * 1000L + (now.tv_nsec - from->tv_nsec) / 1000000L;
}

#endif
