/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/signalfd.h - signals read from a file descriptor (glibc layout of
 * struct signalfd_siginfo, 128 bytes). The fd works with read, poll and
 * select; block the signals with sigprocmask first, as on Linux. */
#ifndef _SYS_SIGNALFD_H
#define _SYS_SIGNALFD_H 1
#include <features.h>
#include <stdint.h>
#include <signal.h>

struct signalfd_siginfo {
  uint32_t ssi_signo;
  int32_t ssi_errno;
  int32_t ssi_code;
  uint32_t ssi_pid;
  uint32_t ssi_uid;
  int32_t ssi_fd;
  uint32_t ssi_tid;
  uint32_t ssi_band;
  uint32_t ssi_overrun;
  uint32_t ssi_trapno;
  int32_t ssi_status;
  int32_t ssi_int;
  uint64_t ssi_ptr;
  uint64_t ssi_utime;
  uint64_t ssi_stime;
  uint64_t ssi_addr;
  uint16_t ssi_addr_lsb;
  uint16_t __pad2;
  int32_t ssi_syscall;
  uint64_t ssi_call_addr;
  uint32_t ssi_arch;
  uint8_t __pad[28];
};

#define SFD_CLOEXEC 02000000
#define SFD_NONBLOCK 04000

__BEGIN_DECLS
int signalfd(int fd, const sigset_t *mask, int flags);
__END_DECLS
#endif
