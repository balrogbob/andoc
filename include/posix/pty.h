/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* pty.h - pseudo-terminals (POSIX layer; ConPTY underneath, see
 * docs/POSIX.md, Terminals). */
#ifndef _PTY_H
#define _PTY_H 1

#include <sys/types.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif
int openpty(int *amaster, int *aslave, char *name, const struct termios *termp,
            const struct winsize *winp);
pid_t forkpty(int *amaster, char *name, const struct termios *termp, const struct winsize *winp);
int login_tty(int fd);
int __px_forkpty_open(int *amaster, int *aslave, char *name, const struct termios *termp,
                      const struct winsize *winp);
#ifdef __cplusplus
}
#endif

/* forkpty is fork() (vfork-style, see <unistd.h>) plus login_tty in the
 * child, so it has to run in the caller's own frame: a macro. */
#ifndef __cplusplus
#define forkpty(am, nm, tp, wp)                                               \
  __extension__({                                                             \
    int __px_s = -1;                                                          \
    pid_t __px_r = -1;                                                        \
    if (__px_forkpty_open((am), &__px_s, (nm), (tp), (wp)) == 0) {            \
      __px_r = fork();                                                        \
      if (__px_r == 0) {                                                      \
        close(*(am));                                                         \
        if (login_tty(__px_s) < 0)                                            \
          _exit(127);                                                         \
      } else {                                                                \
        close(__px_s);                                                        \
        if (__px_r < 0)                                                       \
          close(*(am));                                                       \
      }                                                                       \
    }                                                                         \
    __px_r;                                                                   \
  })
#endif
#endif
