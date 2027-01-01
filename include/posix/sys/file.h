/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/file.h - flock (POSIX layer; byte-range locks via LockFileEx). */
#ifndef _SYS_FILE_H
#define _SYS_FILE_H 1
#include <fcntl.h>

#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8
#ifndef L_SET
#define L_SET 0
#define L_INCR 1
#define L_XTND 2
#endif

#ifdef __cplusplus
extern "C" {
#endif
int flock(int fd, int operation);
#ifdef __cplusplus
}
#endif
#endif
