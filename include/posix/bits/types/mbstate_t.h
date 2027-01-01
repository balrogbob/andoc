/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* mbstate_t.h - the type mbstate_t alone, for <wchar.h> and C++'s <string>. */
#ifndef _BITS_MBSTATE_T_H
#define _BITS_MBSTATE_T_H 1
typedef struct { int __count; unsigned int __value; } mbstate_t;
#endif
