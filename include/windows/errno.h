/* errno.h - the C errno values, as ucrt numbers them. errno is the
 * per-thread value behind _errno(). */
#ifndef _ANDOC_WIN_ERRNO_H
#define _ANDOC_WIN_ERRNO_H

#include "_mscrt.h"

#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define ECHILD 10
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define ENOTTY 25
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EMLINK 31
#define EPIPE 32
#define EDOM 33
#define ERANGE 34
#define EDEADLK 36
#define ENAMETOOLONG 38
#define ENOLCK 39
#define ENOSYS 40
#define ENOTEMPTY 41
#define EILSEQ 42
#define STRUNCATE 80

#ifdef __cplusplus
extern "C" {
#endif
int *_errno(void);
int _set_errno(int value);
int _get_errno(int *value);
#ifdef __cplusplus
}
#endif

#define errno (*_errno())

#endif
