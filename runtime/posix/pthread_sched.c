/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* pthread_sched.c - sched.h: yielding, CPU numbers, affinity and the policy
 * queries. Only SCHED_OTHER with priority 0 is a real policy here; other
 * policies are refused with ENOSYS, and the affinity calls apply to the
 * calling thread only (pid 0 or the caller's own process id). */
#include "pthread_internal.h"
#include <sched.h>

PX_DWORD GetCurrentProcessId(void);

static int px_is_self(int pid) { return pid == 0 || (PX_DWORD)pid == GetCurrentProcessId(); }

int sched_yield(void) {
  SwitchToThread();
  return 0;
}

int sched_getcpu(void) {
  return (int)GetCurrentProcessorNumber();
}

int sched_get_priority_max(int policy) {
  switch (policy) {
  case SCHED_OTHER: case SCHED_BATCH: case SCHED_IDLE: return 0;
  case SCHED_FIFO: case SCHED_RR: return 99;
  }
  return (PX_SET_ERRNO(EINVAL), -1);
}

int sched_get_priority_min(int policy) {
  switch (policy) {
  case SCHED_OTHER: case SCHED_BATCH: case SCHED_IDLE: return 0;
  case SCHED_FIFO: case SCHED_RR: return 1;
  }
  return (PX_SET_ERRNO(EINVAL), -1);
}

int sched_getparam(int pid, struct sched_param *param) {
  if (!param)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (!px_is_self(pid))
    return (PX_SET_ERRNO(ESRCH), -1);
  param->sched_priority = 0;
  return 0;
}

int sched_setparam(int pid, const struct sched_param *param) {
  if (!param)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (!px_is_self(pid))
    return (PX_SET_ERRNO(ESRCH), -1);
  if (param->sched_priority != 0)
    return (PX_SET_ERRNO(EINVAL), -1);
  return 0;
}

int sched_getscheduler(int pid) {
  if (!px_is_self(pid))
    return (PX_SET_ERRNO(ESRCH), -1);
  return SCHED_OTHER;
}

int sched_setscheduler(int pid, int policy, const struct sched_param *param) {
  if (!px_is_self(pid))
    return (PX_SET_ERRNO(ESRCH), -1);
  if (policy != SCHED_OTHER)
    return (PX_SET_ERRNO(ENOSYS), -1);
  return sched_setparam(pid, param);
}

int sched_rr_get_interval(int pid, struct timespec *interval) {
  if (!interval)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (!px_is_self(pid))
    return (PX_SET_ERRNO(ESRCH), -1);
  interval->tv_sec = 0;
  interval->tv_nsec = 100000000L;   /* the Windows quantum, roughly */
  return 0;
}

int __px_cpu_count(const cpu_set_t *mask) {
  int n = 0;
  for (size_t i = 0; i < sizeof mask->__bits / sizeof mask->__bits[0]; i++) {
    unsigned long w = mask->__bits[i];
    while (w) {
      n += (int)(w & 1);
      w >>= 1;
    }
  }
  return n;
}

int sched_getaffinity(int pid, size_t cpusetsize, cpu_set_t *mask) {
  if (!mask)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (!px_is_self(pid))
    return (PX_SET_ERRNO(ESRCH), -1);
  unsigned long long proc = 0, sys = 0;
  if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys))
    proc = ~0ull;
  memset(mask, 0, sizeof *mask);
  for (int c = 0; c < 64 && (size_t)c / 8 < cpusetsize; c++)
    if (proc >> c & 1)
      CPU_SET(c, mask);
  return 0;
}

int sched_setaffinity(int pid, size_t cpusetsize, const cpu_set_t *mask) {
  if (!mask || cpusetsize == 0)
    return (PX_SET_ERRNO(EINVAL), -1);
  if (!px_is_self(pid))
    return (PX_SET_ERRNO(ESRCH), -1);
  unsigned long long bits = 0;
  for (int c = 0; c < 64; c++)
    if (CPU_ISSET(c, mask))
      bits |= 1ull << c;
  if (!bits || !SetThreadAffinityMask(GetCurrentThread(), bits))
    return (PX_SET_ERRNO(EINVAL), -1);
  return 0;
}
