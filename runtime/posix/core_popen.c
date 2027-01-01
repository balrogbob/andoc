/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_popen.c - popen and pclose: the command runs in the shell (sh from
 * PATH, else cmd.exe; see system() in core_proc.c) with a pipe as its stdin
 * or stdout. Streams of other popen calls are not passed to the child. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include "px_internal.h"

typedef struct popen_ent {
  struct popen_ent *next;
  FILE *f;
  int pid;
} popen_ent;
static popen_ent *popens;
static SRWLOCK poplock;

FILE *popen(const char *cmd, const char *mode) {
  int rd = mode[0] == 'r', cloexec = strchr(mode, 'e') != NULL;
  if ((mode[0] != 'r' && mode[0] != 'w')) {
    errno = EINVAL;
    return NULL;
  }
  int p[2];
  if (pipe2(p, O_CLOEXEC) < 0)
    return NULL;
  px_fdview v;
  if (__px_fdview_take(&v) < 0) {
    close(p[0]);
    close(p[1]);
    return NULL;
  }
  /* the child's end becomes its stdin or stdout; other popen streams are
   * not passed on (POSIX) */
  int childfd = rd ? 1 : 0;
  int childend = rd ? p[1] : p[0];
  px_file *ce = v.files[childend];
  InterlockedIncrement64((volatile LONG64 *)&ce->refs);
  if (v.files[childfd])
    __px_fdesc_unref(v.files[childfd]);
  v.files[childfd] = ce;
  v.cloexec[childfd] = 0;
  AcquireSRWLockShared(&poplock);
  for (popen_ent *pe = popens; pe; pe = pe->next) {
    int ofd = fileno(pe->f);
    if (ofd >= 0 && ofd < v.n && ofd != childfd)
      v.cloexec[ofd] = 1;
  }
  ReleaseSRWLockShared(&poplock);
  int pid;
  HANDLE h;
  int e = __px_shell_spawn(cmd, &v, &pid, &h);
  __px_fdview_release(&v);
  close(childend);
  int myend = rd ? p[0] : p[1];
  if (e) {
    close(myend);
    errno = e;
    return NULL;
  }
  if (!cloexec)
    fcntl(myend, F_SETFD, 0);
  FILE *f = fdopen(myend, rd ? "r" : "w");
  popen_ent *pe = f ? malloc(sizeof *pe) : NULL;
  if (!pe) {
    if (f)
      fclose(f);
    else
      close(myend);
    TerminateProcess(h, 1);
    CloseHandle(h);
    errno = ENOMEM;
    return NULL;
  }
  __px_child_add(pid, h);
  pe->f = f;
  pe->pid = pid;
  AcquireSRWLockExclusive(&poplock);
  pe->next = popens;
  popens = pe;
  ReleaseSRWLockExclusive(&poplock);
  return f;
}

int pclose(FILE *f) {
  AcquireSRWLockExclusive(&poplock);
  popen_ent *pe = NULL;
  for (popen_ent **pp = &popens; *pp; pp = &(*pp)->next) {
    if ((*pp)->f == f) {
      pe = *pp;
      *pp = pe->next;
      break;
    }
  }
  ReleaseSRWLockExclusive(&poplock);
  if (!pe) {
    errno = ECHILD;
    return -1;
  }
  int pid = pe->pid;
  free(pe);
  fclose(f);
  int st;
  if (waitpid(pid, &st, 0) < 0)
    return -1;
  return st;
}

