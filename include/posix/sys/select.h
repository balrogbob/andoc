/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/select.h - select/pselect (POSIX layer); fd_set has 1024 bits. */
#ifndef _SYS_SELECT_H
#define _SYS_SELECT_H 1
#include <stddef.h>
#include <time.h>
#include <sys/types.h>
#include <signal.h>

#include <sys/time.h>

typedef long __fd_mask;
#define __NFDBITS (8 * (int)sizeof(__fd_mask))
#define FD_SETSIZE 1024
typedef struct {
  __fd_mask fds_bits[FD_SETSIZE / __NFDBITS];
} fd_set;
#define fd_mask __fd_mask
#define NFDBITS __NFDBITS
#define __FD_MASK(d) ((__fd_mask)1 << ((d) % __NFDBITS))
#define FD_SET(d, set) ((void)((set)->fds_bits[(d) / __NFDBITS] |= __FD_MASK(d)))
#define FD_CLR(d, set) ((void)((set)->fds_bits[(d) / __NFDBITS] &= ~__FD_MASK(d)))
#define FD_ISSET(d, set) (((set)->fds_bits[(d) / __NFDBITS] & __FD_MASK(d)) != 0)
#define FD_ZERO(set)                                                       \
  do {                                                                     \
    unsigned int __i;                                                      \
    fd_set *__arr = (set);                                                 \
    for (__i = 0; __i < sizeof(fd_set) / sizeof(__fd_mask); ++__i)         \
      __arr->fds_bits[__i] = 0;                                            \
  } while (0)

#ifdef __cplusplus
extern "C" {
#endif
int select(int nfds, fd_set *__restrict readfds, fd_set *__restrict writefds, fd_set *__restrict exceptfds,
           struct timeval *__restrict timeout);
int pselect(int nfds, fd_set *__restrict readfds, fd_set *__restrict writefds, fd_set *__restrict exceptfds,
            const struct timespec *__restrict timeout, const sigset_t *__restrict sigmask);
#ifdef __cplusplus
}
#endif
#endif
