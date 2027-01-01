/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_time.c - clocks and sleeping: clock_gettime, clock_getres,
 * clock_settime (EPERM), clock_nanosleep, nanosleep, sleep, usleep, time,
 * gettimeofday, settimeofday (EPERM), times. getitimer/setitimer are in
 * sig_timer.c; timespec_get is P-LIBC's.
 *
 * CLOCK_REALTIME: GetSystemTimePreciseAsFileTime. CLOCK_MONOTONIC (also
 * _RAW, _COARSE, BOOTTIME): QueryPerformanceCounter. CPU-time clocks:
 * GetProcessTimes / GetThreadTimes (user + kernel). Sleeps last at least the
 * requested time: Sleep() is repeated until the monotonic clock has passed
 * the deadline. A signal handler that runs during a sleep ends it with EINTR
 * (and the remaining time), as on Linux (W2b sig). */
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>
#include <sys/times.h>
#include "px_internal.h"

static long long qpc_freq(void) {
  static long long f;
  if (!f) {
    LARGE_INTEGER li;
    QueryPerformanceFrequency(&li);
    f = li.QuadPart ? li.QuadPart : 1;
  }
  return f;
}

static long long mono_ns(void) {
  LARGE_INTEGER c;
  QueryPerformanceCounter(&c);
  long long f = qpc_freq();
  long long s = c.QuadPart / f, r = c.QuadPart % f;
  return s * 1000000000ll + r * 1000000000ll / f;
}

static void ft100_to_ts(unsigned long long t, struct timespec *ts) {
  ts->tv_sec = (long)(t / 10000000ull);
  ts->tv_nsec = (long)(t % 10000000ull) * 100;
}

int clock_gettime(clockid_t id, struct timespec *ts) {
  FILETIME a, b, k, u;
  switch (id) {
  case CLOCK_REALTIME:
  case CLOCK_REALTIME_COARSE: {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    __px_filetime_to_ts(&ft, &ts->tv_sec, &ts->tv_nsec);
    return 0;
  }
  case CLOCK_MONOTONIC:
  case CLOCK_MONOTONIC_RAW:
  case CLOCK_MONOTONIC_COARSE:
  case CLOCK_BOOTTIME: {
    long long ns = mono_ns();
    ts->tv_sec = (long)(ns / 1000000000ll);
    ts->tv_nsec = (long)(ns % 1000000000ll);
    return 0;
  }
  case CLOCK_PROCESS_CPUTIME_ID:
    if (!GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u))
      return __px_fail_win32();
    break;
  case CLOCK_THREAD_CPUTIME_ID:
    if (!GetThreadTimes(GetCurrentThread(), &a, &b, &k, &u))
      return __px_fail_win32();
    break;
  default:
    errno = EINVAL;
    return -1;
  }
  unsigned long long t = (((unsigned long long)k.dwHighDateTime << 32) | k.dwLowDateTime) +
                         (((unsigned long long)u.dwHighDateTime << 32) | u.dwLowDateTime);
  ft100_to_ts(t, ts);
  return 0;
}

int clock_getres(clockid_t id, struct timespec *ts) {
  switch (id) {
  case CLOCK_REALTIME:
  case CLOCK_PROCESS_CPUTIME_ID:
  case CLOCK_THREAD_CPUTIME_ID:
  case CLOCK_REALTIME_COARSE:
    if (ts) {
      ts->tv_sec = 0;
      ts->tv_nsec = 100;
    }
    return 0;
  case CLOCK_MONOTONIC:
  case CLOCK_MONOTONIC_RAW:
  case CLOCK_MONOTONIC_COARSE:
  case CLOCK_BOOTTIME:
    if (ts) {
      long long f = qpc_freq();
      ts->tv_sec = 0;
      ts->tv_nsec = f >= 1000000000ll ? 1 : (long)(1000000000ll / f);
    }
    return 0;
  }
  errno = EINVAL;
  return -1;
}

int clock_settime(clockid_t id, const struct timespec *ts) {
  (void)id;
  (void)ts;
  errno = EPERM;
  return -1;
}

/* Sleeps until the monotonic clock reaches deadline (ns); EINTR when a
 * signal handler ran (W2b sig). */
static int sleep_until_mono(long long deadline) {
  HANDLE ev = __px_sig_event();
  int r = 0;
  __px_sig_nointr++;
  for (;;) {
    long long now = mono_ns();
    if (now >= deadline)
      break;
    long long left = deadline - now;
    DWORD ms = (DWORD)((left + 999999) / 1000000);
    if (left > 4000000000000ll)
      ms = 4000000000u;
    if (WaitForSingleObject(ev, ms ? ms : 1) == WAIT_OBJECT_0 && __px_sig_check()) {
      r = EINTR;
      break;
    }
  }
  __px_sig_nointr--;
  return r;
}

int clock_nanosleep(clockid_t id, int flags, const struct timespec *req, struct timespec *rem) {
  if (!req || req->tv_nsec < 0 || req->tv_nsec >= 1000000000l || req->tv_sec < 0)
    return EINVAL;
  long long req_ns = req->tv_sec * 1000000000ll + req->tv_nsec;
  if (flags & TIMER_ABSTIME) {
    struct timespec now;
    if (clock_gettime(id, &now) < 0)
      return EINVAL;
    long long now_ns = now.tv_sec * 1000000000ll + now.tv_nsec;
    if (id == CLOCK_REALTIME || id == CLOCK_REALTIME_COARSE) {
      /* wait in steps, re-reading the real-time clock */
      while (now_ns < req_ns) {
        if (sleep_until_mono(mono_ns() + (req_ns - now_ns)))
          return EINTR;
        clock_gettime(id, &now);
        now_ns = now.tv_sec * 1000000000ll + now.tv_nsec;
      }
      return 0;
    }
    if (id == CLOCK_PROCESS_CPUTIME_ID || id == CLOCK_THREAD_CPUTIME_ID)
      return ENOTSUP;
    return sleep_until_mono(req_ns);
  }
  if (id == CLOCK_PROCESS_CPUTIME_ID || id == CLOCK_THREAD_CPUTIME_ID)
    return ENOTSUP;
  if (id < 0 || id > CLOCK_BOOTTIME)
    return EINVAL;
  long long deadline = mono_ns() + req_ns;
  int e = sleep_until_mono(deadline);
  if (rem) {
    long long left = e ? deadline - mono_ns() : 0;
    if (left < 0)
      left = 0;
    rem->tv_sec = (time_t)(left / 1000000000ll);
    rem->tv_nsec = (long)(left % 1000000000ll);
  }
  return e;
}

int nanosleep(const struct timespec *req, struct timespec *rem) {
  int e = clock_nanosleep(CLOCK_MONOTONIC, 0, req, rem);
  if (e) {
    errno = e;
    return -1;
  }
  return 0;
}

unsigned sleep(unsigned s) {
  struct timespec ts = {(time_t)s, 0}, rem = {0, 0};
  if (nanosleep(&ts, &rem) < 0)
    return (unsigned)rem.tv_sec + (rem.tv_nsec >= 500000000l);
  return 0;
}

int usleep(useconds_t us) {
  struct timespec ts = {(time_t)(us / 1000000), (long)(us % 1000000) * 1000};
  return nanosleep(&ts, NULL);
}

time_t time(time_t *t) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  if (t)
    *t = ts.tv_sec;
  return ts.tv_sec;
}

int gettimeofday(struct timeval *tv, void *tz) {
  if (tv) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    tv->tv_sec = ts.tv_sec;
    tv->tv_usec = ts.tv_nsec / 1000;
  }
  if (tz) {
    struct timezone *z = tz;
    z->tz_minuteswest = 0;
    z->tz_dsttime = 0;
  }
  return 0;
}

int settimeofday(const struct timeval *tv, const struct timezone *tz) {
  (void)tv;
  (void)tz;
  errno = EPERM;
  return -1;
}

/* Child CPU times accumulated by waitpid (core_proc.c). */
unsigned long long __px_child_utime100 = 0, __px_child_stime100 = 0;   /* children reaped by wait */

clock_t times(struct tms *buf) {
  FILETIME a, b, k, u;
  if (buf) {
    memset(buf, 0, sizeof *buf);
    if (GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) {
      buf->tms_utime = (clock_t)((((unsigned long long)u.dwHighDateTime << 32) | u.dwLowDateTime) / 100000);
      buf->tms_stime = (clock_t)((((unsigned long long)k.dwHighDateTime << 32) | k.dwLowDateTime) / 100000);
    }
    buf->tms_cutime = (clock_t)(__px_child_utime100 / 100000);
    buf->tms_cstime = (clock_t)(__px_child_stime100 / 100000);
  }
  return (clock_t)(mono_ns() / 10000000ll);
}

