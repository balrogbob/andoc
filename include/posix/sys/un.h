/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/un.h - AF_UNIX addresses (POSIX layer). */
#ifndef _SYS_UN_H
#define _SYS_UN_H 1
#include <stddef.h>
#include <sys/socket.h>

struct sockaddr_un {
  sa_family_t sun_family;
  char sun_path[108];
};
#define SUN_LEN(ptr) (offsetof(struct sockaddr_un, sun_path) + __builtin_strlen((ptr)->sun_path))
#endif
