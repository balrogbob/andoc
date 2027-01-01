/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* limits.h (POSIX part; reached through include/limits.h's #include_next). */
#ifndef _ANDOC_POSIX_LIMITS_H
#define _ANDOC_POSIX_LIMITS_H
/* when this directory is searched before include/ (runtime builds), pull in the C11 part first */
#ifndef _ANDOC_LIMITS_H
#include_next <limits.h>
#endif
#define SSIZE_MAX __LONG_MAX__
#define PATH_MAX 4096
#define NAME_MAX 255
#define PIPE_BUF 4096
#define LINE_MAX 2048
#define NGROUPS_MAX 65536
#define ARG_MAX 131072
#define CHILD_MAX 999
#define OPEN_MAX 1024
#define LINK_MAX 127
#define MAX_CANON 255
#define MAX_INPUT 255
#define HOST_NAME_MAX 64
#define LOGIN_NAME_MAX 256
#define TTY_NAME_MAX 32
#define SYMLINK_MAX 255
#define IOV_MAX 1024
#define NL_ARGMAX 4096
#define NL_LANGMAX 31
#define NL_MSGMAX 32767
#define NL_NMAX 16
#define NL_SETMAX 255
#define NL_TEXTMAX 2048
#define NZERO 20
#define WORD_BIT 32
#define LONG_BIT 64
#define _POSIX_ARG_MAX 4096
#define _POSIX_CHILD_MAX 25
#define _POSIX_LINK_MAX 8
#define _POSIX_MAX_CANON 255
#define _POSIX_MAX_INPUT 255
#define _POSIX_NAME_MAX 14
#define _POSIX_NGROUPS_MAX 8
#define _POSIX_OPEN_MAX 20
#define _POSIX_PATH_MAX 256
#define _POSIX_PIPE_BUF 512
#define _POSIX_SSIZE_MAX 32767
#define _POSIX_STREAM_MAX 8
#define _POSIX_TZNAME_MAX 6
#define _POSIX_HOST_NAME_MAX 255
#define PTHREAD_KEYS_MAX 1024
#define PTHREAD_STACK_MIN 16384
#define PTHREAD_DESTRUCTOR_ITERATIONS 4
#define MQ_PRIO_MAX 32768
#define RE_DUP_MAX 255
#define CHARCLASS_NAME_MAX 14
#define COLL_WEIGHTS_MAX 255
#define EXPR_NEST_MAX 32
#define BC_BASE_MAX 99
#define BC_DIM_MAX 2048
#define BC_SCALE_MAX 99
#define BC_STRING_MAX 1000
#endif
