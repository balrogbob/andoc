/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sys/types.h - primitive system data types. */
#ifndef _SYS_TYPES_H
#define _SYS_TYPES_H 1
#include <features.h>
#include <bits/ptypes.h>
#include <endian.h>
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef unsigned char u_int8_t;
typedef unsigned short u_int16_t;
typedef unsigned int u_int32_t;
typedef unsigned long u_int64_t;
#include <stdint.h>
typedef unsigned long ulong;
typedef unsigned short ushort;
typedef unsigned int uint;
typedef long quad_t;
typedef unsigned long u_quad_t;
typedef long register_t;
typedef int daddr_t;
#ifndef _ANDOC_FSID_T
#define _ANDOC_FSID_T
typedef struct { int __val[2]; } fsid_t;
#endif
#include <bits/pthreadtypes.h>
typedef int id_t;
#endif
