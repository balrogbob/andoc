/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* fnmatch.h */
#ifndef _FNMATCH_H
#define _FNMATCH_H 1
#include <features.h>
#define FNM_NOMATCH 1
#define FNM_PATHNAME (1 << 0)
#define FNM_NOESCAPE (1 << 1)
#define FNM_PERIOD (1 << 2)
#define FNM_LEADING_DIR (1 << 3)
#define FNM_CASEFOLD (1 << 4)
#define FNM_FILE_NAME FNM_PATHNAME
__BEGIN_DECLS
int fnmatch(const char *, const char *, int);
__END_DECLS
#endif
