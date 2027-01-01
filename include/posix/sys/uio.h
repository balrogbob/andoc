/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/uio.h - vector I/O (POSIX layer). */
#ifndef _SYS_UIO_H
#define _SYS_UIO_H 1
#include <sys/types.h>

struct iovec {
  void *iov_base;
  size_t iov_len;
};
#define UIO_MAXIOV 1024
#ifndef IOV_MAX
#define IOV_MAX 1024
#endif

#ifdef __cplusplus
extern "C" {
#endif
ssize_t readv(int fd, const struct iovec *iov, int iovcnt);
ssize_t writev(int fd, const struct iovec *iov, int iovcnt);
ssize_t preadv(int fd, const struct iovec *iov, int iovcnt, off_t offset);
ssize_t pwritev(int fd, const struct iovec *iov, int iovcnt, off_t offset);
#ifdef __cplusplus
}
#endif
#endif
