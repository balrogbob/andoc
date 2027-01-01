/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* paths.h - well-known paths (POSIX layer). The POSIX paths are mapped to
 * Windows ones by the file calls (/tmp is %TEMP%, /dev/null is NUL). */
#ifndef _PATHS_H
#define _PATHS_H 1
#define _PATH_DEFPATH "/usr/bin:/bin"
#define _PATH_STDPATH "/usr/bin:/bin:/usr/sbin:/sbin"
#define _PATH_BSHELL "/bin/sh"
#define _PATH_CONSOLE "/dev/console"
#define _PATH_DEVNULL "/dev/null"
#define _PATH_TTY "/dev/tty"
#define _PATH_TMP "/tmp/"
#define _PATH_VARTMP "/var/tmp/"
#define _PATH_DEV "/dev/"
#define _PATH_MAILDIR "/var/mail"
#define _PATH_SHELLS "/etc/shells"
#define _PATH_PASSWD "/etc/passwd"
#endif
