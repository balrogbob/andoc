/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* features.h - feature selection. The POSIX layer always exposes everything
 * (as if _GNU_SOURCE were defined); the macros below describe what exists. */
#ifndef _FEATURES_H
#define _FEATURES_H 1
#define _DEFAULT_SOURCE 1
#define _POSIX_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _ATFILE_SOURCE 1
#define _ISOC99_SOURCE 1
#define _ISOC11_SOURCE 1
#ifdef _GNU_SOURCE
#define __USE_GNU 1
#endif
#define __USE_MISC 1
#define __USE_POSIX 1
#define __USE_POSIX199309 1
#define __USE_POSIX199506 1
#define __USE_XOPEN2K 1
#define __USE_XOPEN2K8 1
#define __USE_XOPEN 1
#define __USE_XOPEN_EXTENDED 1
#define __USE_LARGEFILE 1
#define __USE_LARGEFILE64 1
#define __USE_FILE_OFFSET64 1
#define __USE_ISOC99 1
#define __USE_ISOC11 1
#define __USE_ATFILE 1
#define __GLIBC__ 2
#define __GLIBC_MINOR__ 31
#define __GLIBC_PREREQ(maj, min) ((2 << 16) + 31 >= ((maj) << 16) + (min))
#include <sys/cdefs.h>
#endif
