/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libgen.h - POSIX basename/dirname (may modify their argument). */
#ifndef _LIBGEN_H
#define _LIBGEN_H 1
#include <features.h>
__BEGIN_DECLS
char *dirname(char *);
char *__xpg_basename(char *);
__END_DECLS
#define basename __xpg_basename
#endif
