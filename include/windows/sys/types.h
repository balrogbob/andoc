/* sys/types.h - POSIX base types with ucrt's widths: dev_t and ino_t are
 * the _stat64 field types, off_t is 32 bits (long) as in ucrt's default
 * model, and ssize_t is the signed counterpart of size_t (64 bits). */
#ifndef _ANDOC_WIN_SYS_TYPES_H
#define _ANDOC_WIN_SYS_TYPES_H

#include "../_mscrt.h"
#include <stddef.h>
#include <stdint.h>

typedef unsigned int dev_t;
typedef unsigned short ino_t;
typedef long off_t;
typedef long long off64_t;
typedef __PTRDIFF_TYPE__ ssize_t;
typedef int pid_t;
typedef unsigned short mode_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;

#endif
