/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/*
 * sig_timer.c - timers that generate signals: alarm, ualarm,
 * setitimer/getitimer (ITIMER_REAL), timer_create/timer_settime/
 * timer_gettime/timer_getoverrun/timer_delete (SIGEV_SIGNAL, SIGEV_NONE,
 * SIGEV_THREAD, SIGEV_THREAD_ID on CLOCK_REALTIME, CLOCK_MONOTONIC and
 * CLOCK_BOOTTIME).
 *
 * Every armed timer has a deadline on the monotonic clock; the signal thread
 * waits for the earliest one (a high-resolution waitable timer where Windows
 * has it, else the wait timeout) and fires due timers. Absolute
 * CLOCK_REALTIME times are converted when the timer is set. ITIMER_VIRTUAL
 * and ITIMER_PROF are not supported (setitimer fails with ENOTSUP).
 */
#include <signal.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/time.h>
#include "sig_internal.h"

typedef struct px_timer {
  struct px_timer *next;
  int id;
  int clock;
  int notify;
  int signo;
  union sigval value;
  void (*fn)(union sigval);
  pthread_attr_t attr;
  int has_attr;
  DWORD tid;
  long long deadline;   /* monotonic ns; 0 = disarmed */
  long long interval;
  int overrun, last_overrun;
} px_timer;

static SRWLOCK tlock;
static px_timer *timers;
static px_timer itimer_real;   /* alarm / ITIMER_REAL */
static int next_id = 1;
static HANDLE wtimer;
static int wtimer_tried;

px_sigthr *__px_sig_find_tid_ref(DWORD tid);
void __px_sig_rec_unref(px_sigthr *t);

HANDLE __px_sig_timer_handle(void) { return wtimer; }

static long long now_mono(void) { return __px_sig_mono_ns(); }

static long long now_real(void) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (long long)ts.tv_sec * 1000000000ll + ts.tv_nsec;
}

static void kick(void) {
  __px_sig_start_thread();
  __px_sig_wake();
}

typedef struct {
  px_timer t;    /* copy of the timer at expiry */
  int overrun;
} px_fire;

static void *thread_fn(void *p) {
  px_fire *f = p;
  void (*fn)(union sigval) = f->t.fn;
  union sigval v = f->t.value;
  free(f);
  fn(v);
  return NULL;
}

static void fire(px_fire *f) {
  px_timer *t = &f->t;
  if (t->notify == SIGEV_NONE) {
    free(f);
    return;
  }
  if (t->notify == SIGEV_THREAD) {
    pthread_t th;
    pthread_attr_t a;
    pthread_attr_t *ap = NULL;
    if (t->has_attr) {
      a = t->attr;
      ap = &a;
    } else {
      pthread_attr_init(&a);
      ap = &a;
    }
    pthread_attr_setdetachstate(ap, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, ap, thread_fn, f) != 0)
      free(f);
    return;
  }
  siginfo_t si;
  __px_sig_fill_si(&si, t->signo, t->id ? SI_TIMER : SI_KERNEL);
  if (t->id) {
    si.si_timerid = t->id;
    si.si_overrun = f->overrun;
    si.si_value = t->value;
  }
  if (t->notify == SIGEV_THREAD_ID) {
    px_sigthr *r = __px_sig_find_tid_ref(t->tid);
    if (r) {
      __px_sig_post_local(r, &si);
      __px_sig_rec_unref(r);
    }
  } else {
    __px_sig_post_local(NULL, &si);
  }
  free(f);
}

/* lock held: fires t if due; collects the action into out[] */
static void due(px_timer *t, long long now, px_fire **out, int *n, int max) {
  if (!t->deadline || t->deadline > now || *n >= max)
    return;
  int over = 0;
  if (t->interval > 0) {
    long long k = (now - t->deadline) / t->interval;
    over = k > 0x7fffffff ? 0x7fffffff : (int)k;
    t->deadline += (k + 1) * t->interval;
  } else {
    t->deadline = 0;
  }
  /* the previous signal of this timer has not been taken yet: overrun */
  if (t->notify == SIGEV_SIGNAL || t->notify == SIGEV_THREAD_ID) {
    if (t->id && (__atomic_load_n(&__px_sig_proc_pending, __ATOMIC_ACQUIRE) & PX_BIT(t->signo)) &&
        t->notify == SIGEV_SIGNAL) {
      t->overrun += 1 + over;
      return;
    }
  }
  px_fire *f = malloc(sizeof *f);
  if (!f)
    return;
  f->t = *t;
  f->overrun = t->overrun + over;
  t->last_overrun = f->overrun;
  t->overrun = 0;
  out[(*n)++] = f;
}

DWORD __px_sig_timers_run(void) {
  if (!wtimer_tried) {
    wtimer_tried = 1;
    wtimer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!wtimer)
      wtimer = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
  }
  px_fire *list[64];
  int n = 0;
  long long now = now_mono();
  AcquireSRWLockExclusive(&tlock);
  due(&itimer_real, now, list, &n, 64);
  for (px_timer *t = timers; t; t = t->next)
    due(t, now, list, &n, 64);
  long long next = 0;
  if (itimer_real.deadline)
    next = itimer_real.deadline;
  for (px_timer *t = timers; t; t = t->next)
    if (t->deadline && (!next || t->deadline < next))
      next = t->deadline;
  ReleaseSRWLockExclusive(&tlock);
  for (int i = 0; i < n; i++)
    fire(list[i]);
  if (n == 64)
    return 0;
  if (!next)
    return INFINITE;
  long long left = next - now_mono();
  if (left <= 0)
    return 0;
  if (wtimer) {
    LARGE_INTEGER d;
    d.QuadPart = -(left / 100);
    if (d.QuadPart == 0)
      d.QuadPart = -1;
    SetWaitableTimer(wtimer, &d, 0, NULL, NULL, FALSE);
  }
  long long ms = left / 1000000 + 2;   /* the waitable timer is the precise one */
  return ms > 0x7ffffff0 ? 0x7ffffff0 : (DWORD)ms;
}

/* ---- setitimer / alarm ---- */

static void ns_to_tv(long long ns, struct timeval *tv) {
  if (ns < 0)
    ns = 0;
  tv->tv_sec = (time_t)(ns / 1000000000ll);
  tv->tv_usec = (suseconds_t)(ns % 1000000000ll / 1000);
}

static void get_real(struct itimerval *v) {
  AcquireSRWLockExclusive(&tlock);
  long long left = itimer_real.deadline ? itimer_real.deadline - now_mono() : 0;
  if (itimer_real.deadline && left <= 0)
    left = 1000;   /* due now: not yet fired */
  long long iv = itimer_real.interval;
  ReleaseSRWLockExclusive(&tlock);
  ns_to_tv(left, &v->it_value);
  ns_to_tv(iv, &v->it_interval);
  if (left > 0 && left < 1000 && v->it_value.tv_sec == 0 && v->it_value.tv_usec == 0)
    v->it_value.tv_usec = 1;
}

int getitimer(int which, struct itimerval *v) {
  if (!v) {
    errno = EFAULT;
    return -1;
  }
  if (which == ITIMER_REAL) {
    get_real(v);
    return 0;
  }
  if (which == ITIMER_VIRTUAL || which == ITIMER_PROF) {
    memset(v, 0, sizeof *v);
    return 0;
  }
  errno = EINVAL;
  return -1;
}

int setitimer(int which, const struct itimerval *restrict v, struct itimerval *restrict old) {
  if (which != ITIMER_REAL) {
    if (which != ITIMER_VIRTUAL && which != ITIMER_PROF) {
      errno = EINVAL;
      return -1;
    }
    if (old)
      memset(old, 0, sizeof *old);
    if (v && (v->it_value.tv_sec || v->it_value.tv_usec)) {
      errno = ENOTSUP;   /* process-time timers are not supported */
      return -1;
    }
    return 0;
  }
  if (v && (v->it_value.tv_usec < 0 || v->it_value.tv_usec >= 1000000 || v->it_interval.tv_usec < 0 ||
            v->it_interval.tv_usec >= 1000000 || v->it_value.tv_sec < 0 || v->it_interval.tv_sec < 0)) {
    errno = EINVAL;
    return -1;
  }
  if (old)
    get_real(old);
  if (!v)
    return 0;
  long long val = (long long)v->it_value.tv_sec * 1000000000ll + (long long)v->it_value.tv_usec * 1000;
  long long iv = (long long)v->it_interval.tv_sec * 1000000000ll + (long long)v->it_interval.tv_usec * 1000;
  AcquireSRWLockExclusive(&tlock);
  itimer_real.notify = SIGEV_SIGNAL;
  itimer_real.signo = SIGALRM;
  itimer_real.id = 0;
  itimer_real.deadline = val ? now_mono() + val : 0;
  itimer_real.interval = val ? iv : 0;
  itimer_real.overrun = 0;
  ReleaseSRWLockExclusive(&tlock);
  if (val)
    kick();
  return 0;
}

unsigned alarm(unsigned seconds) {
  struct itimerval v, old;
  memset(&v, 0, sizeof v);
  v.it_value.tv_sec = (time_t)seconds;
  setitimer(ITIMER_REAL, &v, &old);
  unsigned r = (unsigned)old.it_value.tv_sec;
  if (old.it_value.tv_usec >= 500000 || (r == 0 && old.it_value.tv_usec > 0))
    r++;
  return r;
}

useconds_t ualarm(useconds_t usecs, useconds_t interval) {
  struct itimerval v, old;
  v.it_value.tv_sec = (time_t)(usecs / 1000000);
  v.it_value.tv_usec = (suseconds_t)(usecs % 1000000);
  v.it_interval.tv_sec = (time_t)(interval / 1000000);
  v.it_interval.tv_usec = (suseconds_t)(interval % 1000000);
  if (setitimer(ITIMER_REAL, &v, &old) < 0)
    return (useconds_t)-1;
  return (useconds_t)(old.it_value.tv_sec * 1000000 + old.it_value.tv_usec);
}

/* ---- POSIX timers ---- */

static int clock_ok(clockid_t c) {
  switch (c) {
  case CLOCK_REALTIME: case CLOCK_MONOTONIC: case CLOCK_BOOTTIME: case CLOCK_REALTIME_COARSE:
  case CLOCK_MONOTONIC_COARSE: case CLOCK_MONOTONIC_RAW:
    return 1;
  }
  return 0;
}

/* lock held */
static px_timer *find(timer_t id) {
  for (px_timer *t = timers; t; t = t->next)
    if (t == (px_timer *)id)
      return t;
  return NULL;
}

int timer_create(clockid_t clk, struct sigevent *restrict sev, timer_t *restrict out) {
  if (clk == CLOCK_PROCESS_CPUTIME_ID || clk == CLOCK_THREAD_CPUTIME_ID) {
    errno = ENOTSUP;
    return -1;
  }
  if (!clock_ok(clk) || !out) {
    errno = EINVAL;
    return -1;
  }
  px_timer *t = calloc(1, sizeof *t);
  if (!t) {
    errno = EAGAIN;
    return -1;
  }
  t->clock = clk;
  if (!sev) {
    t->notify = SIGEV_SIGNAL;
    t->signo = SIGALRM;
  } else {
    t->notify = sev->sigev_notify;
    t->signo = sev->sigev_signo;
    t->value = sev->sigev_value;
    switch (t->notify) {
    case SIGEV_NONE:
      break;
    case SIGEV_SIGNAL:
      if (!PX_VALID(t->signo))
        goto inval;
      break;
    case SIGEV_THREAD_ID:
      if (!PX_VALID(t->signo))
        goto inval;
      t->tid = (DWORD)sev->sigev_notify_thread_id;
      break;
    case SIGEV_THREAD:
      if (!sev->sigev_notify_function)
        goto inval;
      t->fn = sev->sigev_notify_function;
      if (sev->sigev_notify_attributes) {
        t->attr = *sev->sigev_notify_attributes;
        t->has_attr = 1;
      }
      break;
    default:
      goto inval;
    }
  }
  AcquireSRWLockExclusive(&tlock);
  t->id = next_id++;
  if (!sev)
    t->value.sival_int = t->id;
  t->next = timers;
  timers = t;
  ReleaseSRWLockExclusive(&tlock);
  *out = (timer_t)t;
  return 0;
inval:
  free(t);
  errno = EINVAL;
  return -1;
}

static void ns_to_ts(long long ns, struct timespec *ts) {
  if (ns < 0)
    ns = 0;
  ts->tv_sec = (time_t)(ns / 1000000000ll);
  ts->tv_nsec = (long)(ns % 1000000000ll);
}

/* lock held */
static void gettime(px_timer *t, struct itimerspec *v) {
  long long left = t->deadline ? t->deadline - now_mono() : 0;
  if (t->deadline && left <= 0)
    left = 1;
  ns_to_ts(left, &v->it_value);
  ns_to_ts(t->interval, &v->it_interval);
}

int timer_settime(timer_t id, int flags, const struct itimerspec *restrict v, struct itimerspec *restrict old) {
  if (!v || v->it_value.tv_nsec < 0 || v->it_value.tv_nsec >= 1000000000l || v->it_interval.tv_nsec < 0 ||
      v->it_interval.tv_nsec >= 1000000000l || v->it_value.tv_sec < 0 || v->it_interval.tv_sec < 0) {
    errno = EINVAL;
    return -1;
  }
  long long val = (long long)v->it_value.tv_sec * 1000000000ll + v->it_value.tv_nsec;
  long long iv = (long long)v->it_interval.tv_sec * 1000000000ll + v->it_interval.tv_nsec;
  AcquireSRWLockExclusive(&tlock);
  px_timer *t = find(id);
  if (!t) {
    ReleaseSRWLockExclusive(&tlock);
    errno = EINVAL;
    return -1;
  }
  if (old)
    gettime(t, old);
  if (!val) {
    t->deadline = 0;
  } else {
    long long now = now_mono();
    if (flags & TIMER_ABSTIME) {
      long long base = (t->clock == CLOCK_REALTIME || t->clock == CLOCK_REALTIME_COARSE) ? now_real() : now;
      long long d = val - base;
      t->deadline = now + (d > 0 ? d : 0);
      if (t->deadline == 0)
        t->deadline = 1;
    } else {
      t->deadline = now + val;
    }
  }
  t->interval = val ? iv : 0;
  t->overrun = 0;
  ReleaseSRWLockExclusive(&tlock);
  if (val)
    kick();
  return 0;
}

int timer_gettime(timer_t id, struct itimerspec *v) {
  AcquireSRWLockExclusive(&tlock);
  px_timer *t = find(id);
  if (t && v)
    gettime(t, v);
  ReleaseSRWLockExclusive(&tlock);
  if (!t || !v) {
    errno = EINVAL;
    return -1;
  }
  return 0;
}

int timer_getoverrun(timer_t id) {
  AcquireSRWLockExclusive(&tlock);
  px_timer *t = find(id);
  int r = t ? t->last_overrun : -1;
  ReleaseSRWLockExclusive(&tlock);
  if (!t)
    errno = EINVAL;
  return r;
}

int timer_delete(timer_t id) {
  AcquireSRWLockExclusive(&tlock);
  px_timer *t = NULL;
  for (px_timer **pp = &timers; *pp; pp = &(*pp)->next) {
    if (*pp == (px_timer *)id) {
      t = *pp;
      *pp = t->next;
      break;
    }
  }
  ReleaseSRWLockExclusive(&tlock);
  if (!t) {
    errno = EINVAL;
    return -1;
  }
  free(t);
  return 0;
}
