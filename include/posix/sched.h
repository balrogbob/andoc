/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sched.h - scheduling for the andoc x86_64-windows-posix target. Only
 * SCHED_OTHER is supported; priorities and policies are recorded, not applied. */
#ifndef _ANDOC_SCHED_H
#define _ANDOC_SCHED_H

#include <stddef.h>
#include <time.h>

#define SCHED_OTHER 0
#define SCHED_FIFO 1
#define SCHED_RR 2
#define SCHED_BATCH 3
#define SCHED_IDLE 5
#define SCHED_RESET_ON_FORK 0x40000000

struct sched_param {
  int sched_priority;
};

#define CPU_SETSIZE 1024
typedef struct {
  unsigned long __bits[CPU_SETSIZE / (8 * sizeof(unsigned long))];
} cpu_set_t;

#define __CPU_BITS_PER_WORD (8 * (int)sizeof(unsigned long))
#define CPU_ZERO(s) \
  do { unsigned long __i; for (__i = 0; __i < sizeof((s)->__bits) / sizeof(unsigned long); __i++) \
         (s)->__bits[__i] = 0; } while (0)
#define CPU_SET(c, s) ((s)->__bits[(c) / __CPU_BITS_PER_WORD] |= 1UL << ((c) % __CPU_BITS_PER_WORD))
#define CPU_CLR(c, s) ((s)->__bits[(c) / __CPU_BITS_PER_WORD] &= ~(1UL << ((c) % __CPU_BITS_PER_WORD)))
#define CPU_ISSET(c, s) (((s)->__bits[(c) / __CPU_BITS_PER_WORD] >> ((c) % __CPU_BITS_PER_WORD)) & 1UL)
#define CPU_COUNT(s) __px_cpu_count(s)

#ifdef __cplusplus
extern "C" {
#endif

int sched_yield(void);
int sched_getcpu(void);
int sched_get_priority_max(int policy);
int sched_get_priority_min(int policy);
int sched_getparam(int pid, struct sched_param *param);
int sched_setparam(int pid, const struct sched_param *param);
int sched_getscheduler(int pid);
int sched_setscheduler(int pid, int policy, const struct sched_param *param);
int sched_rr_get_interval(int pid, struct timespec *interval);
int sched_getaffinity(int pid, size_t cpusetsize, cpu_set_t *mask);
int sched_setaffinity(int pid, size_t cpusetsize, const cpu_set_t *mask);
int __px_cpu_count(const cpu_set_t *mask);

#ifdef __cplusplus
}
#endif

#endif
