/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_proc.c - processes: posix_spawn(p) and its attributes and file
 * actions, the exec family, system, popen/pclose, wait/waitpid/wait3/wait4/
 * waitid, kill, killpg (the engine is sig_proc.c), getpid, getppid, _exit
 * (_Exit is P-LIBC's).
 * popen/pclose are in core_popen.c.
 *
 * A child is created with CreateProcessW. Its fd table is the parent's (or
 * the vfork-style child's) after the file actions, without FD_CLOEXEC fds:
 * the handles are duplicated as inheritable, passed in STARTUPINFO
 * (fds 0-2 as the standard handles, every fd in lpReserved2 in the layout
 * the Microsoft C runtimes use, so andoc-posix children and ucrt/msvcrt
 * children both see them) and restricted to exactly those handles with
 * PROC_THREAD_ATTRIBUTE_HANDLE_LIST. The environment block comes from envp
 * (PATH converted back to the Windows form).
 *
 * exec* cannot replace a Windows process: it starts the program as a child
 * with the current fds and environment, closes its own fds, waits for it and
 * exits with its exit code (so the parent of this process sees the same
 * status; its pid stays this process's). In the vfork-style child of fork(),
 * exec starts the child and returns to the fork point in the parent.
 *
 * Exit statuses use the Linux encoding. A child killed by kill() or dying
 * with an exit code of PX_SIGNAL_EXIT_CODE(sig), or with an NTSTATUS crash
 * code (access violation, ...), is reported as signaled. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <unistd.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "px_internal.h"

/* ---- the child list ---- */

typedef struct child {
  struct child *next;
  int pid;
  HANDLE h;         /* NULL for an already-exited (fake) child */
  int exited;
  int status;       /* wait status when exited */
  int killsig;      /* signal sent by kill(), or 0 */
  int notified;     /* SIGCHLD posted (sig_proc.c) */
} child;

static child *children;
static SRWLOCK chlock;
static volatile LONG next_fake;
extern unsigned long long __px_child_utime100, __px_child_stime100;   /* core_time.c */

void __px_child_add(int pid, HANDLE h) {
  child *c = calloc(1, sizeof *c);
  if (!c) {
    CloseHandle(h);
    return;
  }
  c->pid = pid;
  c->h = h;
  AcquireSRWLockExclusive(&chlock);
  c->next = children;
  children = c;
  ReleaseSRWLockExclusive(&chlock);
  __px_sig_wake();   /* SIGCHLD: the signal thread watches the new child */
}

/* Windows process ids are multiples of 4, so 4k+1 never collides. */
int __px_child_add_exited(int status) {
  child *c = calloc(1, sizeof *c);
  if (!c)
    return -1;
  c->pid = 0x40000001 + 4 * (int)(InterlockedIncrement(&next_fake) & 0x3fffff);
  c->exited = 1;
  c->status = status;
  AcquireSRWLockExclusive(&chlock);
  c->next = children;
  children = c;
  ReleaseSRWLockExclusive(&chlock);
  return c->pid;
}

static int status_from_code(DWORD code, int killsig) {
  if (killsig)
    return killsig & 0x7f;
  if (PX_IS_SIGNAL_EXIT_CODE(code))
    return (int)(code & 0x7f);
  switch (code) {
  case 0xC0000005u: /* ACCESS_VIOLATION */
  case 0xC00000FDu: /* STACK_OVERFLOW */
  case 0xC0000006u: /* IN_PAGE_ERROR */
    return SIGSEGV;
  case 0xC000001Du: /* ILLEGAL_INSTRUCTION */
  case 0xC0000096u: /* PRIVILEGED_INSTRUCTION */
    return SIGILL;
  case 0xC000008Cu: case 0xC000008Du: case 0xC000008Eu: case 0xC000008Fu:
  case 0xC0000090u: case 0xC0000091u: case 0xC0000092u: case 0xC0000093u:
  case 0xC0000094u: case 0xC0000095u:
    return SIGFPE;
  case 0xC000013Au: /* CONTROL_C_EXIT */
    return SIGINT;
  case 0xC0000409u: /* STACK_BUFFER_OVERRUN / fail-fast (ucrt abort) */
    return SIGABRT;
  case 0x80000003u: /* BREAKPOINT */
    return SIGTRAP;
  }
  return (int)((code & 0xff) << 8);
}

static void add_cpu_times(HANDLE h) {
  FILETIME a, b, k, u;
  if (GetProcessTimes(h, &a, &b, &k, &u)) {
    __px_child_utime100 += ((unsigned long long)u.dwHighDateTime << 32) | u.dwLowDateTime;
    __px_child_stime100 += ((unsigned long long)k.dwHighDateTime << 32) | k.dwLowDateTime;
  }
}

/* Reaps child c (exited) unless nowait; returns its pid and status, or -2
 * when another thread reaped it first. */
static int reap(child *c, int *status, int nowait, struct rusage *ru) {
  if (!nowait) {
    int found = 0;
    AcquireSRWLockExclusive(&chlock);
    for (child **pp = &children; *pp; pp = &(*pp)->next) {
      if (*pp == c) {
        *pp = c->next;
        found = 1;
        break;
      }
    }
    ReleaseSRWLockExclusive(&chlock);
    if (!found)
      return -2;
  }
  int st;
  if (c->h) {
    DWORD code = 0;
    GetExitCodeProcess(c->h, &code);
    st = status_from_code(code, c->killsig);
    if (ru) {
      memset(ru, 0, sizeof *ru);
      FILETIME a, b, k, u;
      if (GetProcessTimes(c->h, &a, &b, &k, &u)) {
        unsigned long long ut = ((unsigned long long)u.dwHighDateTime << 32) | u.dwLowDateTime;
        unsigned long long kt = ((unsigned long long)k.dwHighDateTime << 32) | k.dwLowDateTime;
        ru->ru_utime.tv_sec = (time_t)(ut / 10000000);
        ru->ru_utime.tv_usec = (suseconds_t)(ut % 10000000 / 10);
        ru->ru_stime.tv_sec = (time_t)(kt / 10000000);
        ru->ru_stime.tv_usec = (suseconds_t)(kt % 10000000 / 10);
      }
    }
  } else {
    st = c->status;
    if (ru)
      memset(ru, 0, sizeof *ru);
  }
  int pid = c->pid;
  if (status)
    *status = st;
  if (!nowait) {
    if (c->h) {
      add_cpu_times(c->h);
      CloseHandle(c->h);
    }
    free(c);
  }
  return pid;
}

/* ---- for the signal code (sig_proc.c) ---- */

/* 0: pid is not a child; 1: a live (or unreaped) child; 2: an exited fake
 * child (fork + _exit). */
int __px_child_kind(int pid) {
  int k = 0;
  AcquireSRWLockShared(&chlock);
  for (child *c = children; c; c = c->next)
    if (c->pid == pid)
      k = c->h ? 1 : 2;
  ReleaseSRWLockShared(&chlock);
  return k;
}

void __px_child_mark_killed(int pid, int sig) {
  AcquireSRWLockExclusive(&chlock);
  for (child *c = children; c; c = c->next)
    if (c->pid == pid && c->h)
      c->killsig = sig;
  ReleaseSRWLockExclusive(&chlock);
}

/* Process handles of children whose exit has not been reported yet. */
int __px_child_watch_list(HANDLE *hs, int max) {
  int n = 0;
  AcquireSRWLockShared(&chlock);
  for (child *c = children; c && n < max; c = c->next)
    if (c->h && !c->notified)
      hs[n++] = c->h;
  ReleaseSRWLockShared(&chlock);
  return n;
}

/* The child with process handle h has exited: marks it reported and returns
 * 1 with its pid and wait status (reaping it when reap is set), or 0. */
int __px_child_exited(HANDLE h, int *pid, int *status, int reap_it) {
  child *found = NULL;
  AcquireSRWLockExclusive(&chlock);
  for (child **pp = &children; *pp; pp = &(*pp)->next) {
    child *c = *pp;
    if (c->h == h && !c->notified && WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
      DWORD code = 0;
      GetExitCodeProcess(h, &code);
      c->notified = 1;
      *pid = c->pid;
      *status = status_from_code(code, c->killsig);
      found = c;
      if (reap_it)
        *pp = c->next;
      break;
    }
  }
  ReleaseSRWLockExclusive(&chlock);
  if (found && reap_it) {
    add_cpu_times(found->h);
    CloseHandle(found->h);
    free(found);
  }
  return found != NULL;
}

static pid_t wait4_loop(pid_t pid, int *status, int options, struct rusage *ru);

pid_t wait4(pid_t pid, int *status, int options, struct rusage *ru) {
  __px_sig_nointr++;   /* signals are run by the wait loop (EINTR) */
  pid_t r = wait4_loop(pid, status, options, ru);
  __px_sig_nointr--;
  return r;
}

static pid_t wait4_loop(pid_t pid, int *status, int options, struct rusage *ru) {
  int nowait = options & WNOWAIT;
  for (;;) {
    HANDLE hs[64];
    child *cs[64];
    int n = 0, any = 0;
    child *ready = NULL;
    AcquireSRWLockShared(&chlock);
    for (child *c = children; c; c = c->next) {
      if (pid > 0 && c->pid != pid)
        continue;
      any = 1;
      if (c->exited || !c->h) {
        ready = c;
        break;
      }
      if (n < 63) {
        hs[n] = c->h;
        cs[n] = c;
        n++;
      }
    }
    ReleaseSRWLockShared(&chlock);
    if (!any) {
      errno = ECHILD;
      return -1;
    }
    if (ready) {
      int r = reap(ready, status, nowait, ru);
      if (r == -2)
        continue;
      return r;
    }
    int nw = n;
    if (!(options & WNOHANG))
      hs[nw++] = __px_sig_event();   /* signals interrupt the wait */
    DWORD r = WaitForMultipleObjects((DWORD)nw, hs, FALSE, (options & WNOHANG) ? 0 : 200);
    if (r < WAIT_OBJECT_0 + (DWORD)n) {
      int k = reap(cs[r - WAIT_OBJECT_0], status, nowait, ru);
      if (k == -2)
        continue;
      return k;
    }
    if (r == WAIT_OBJECT_0 + (DWORD)n && nw > n) {
      if (__px_sig_check() == 2) {
        errno = EINTR;
        return -1;
      }
      continue;
    }
    if (r == WAIT_FAILED) {
      __px_fail_win32();
      return -1;
    }
    if (options & WNOHANG)
      return 0;
    /* timeout: look again (children added by other threads, >63 children) */
  }
}

pid_t waitpid(pid_t pid, int *status, int options) {
  return wait4(pid, status, options, NULL);
}

pid_t wait(int *status) {
  return wait4(-1, status, 0, NULL);
}

pid_t wait3(int *status, int options, struct rusage *ru) {
  return wait4(-1, status, options, ru);
}

int waitid(idtype_t type, id_t id, siginfo_t *info, int options) {
  pid_t pid = type == P_PID ? (pid_t)id : -1;
  int st;
  pid_t r = wait4(pid, &st, (options & (WNOHANG | WNOWAIT)), NULL);
  if (r < 0)
    return -1;
  if (info) {
    memset(info, 0, sizeof *info);
    if (r > 0) {
      info->si_signo = SIGCHLD;
      info->si_pid = r;
      info->si_uid = getuid();
      if (WIFEXITED(st)) {
        info->si_code = CLD_EXITED;
        info->si_status = WEXITSTATUS(st);
      } else {
        info->si_code = CLD_KILLED;
        info->si_status = WTERMSIG(st);
      }
    }
  }
  return 0;
}

/* ---- program lookup and command lines ---- */

static int is_file_w(const px_wchar *w) {
  DWORD a = GetFileAttributesW(w);
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int has_ext(const px_wchar *w) {
  size_t n = __px_wlen(w);
  for (size_t i = n; i > 0; i--) {
    if (w[i - 1] == '.')
      return 1;
    if (w[i - 1] == '\\' || w[i - 1] == '/')
      return 0;
  }
  return 0;
}

/* w, or w + ".exe", if it is an existing file (returns malloc'd or NULL) */
static px_wchar *try_prog(px_wchar *w) {
  if (is_file_w(w))
    return w;
  if (!has_ext(w)) {
    size_t n = __px_wlen(w);
    px_wchar *x = malloc((n + 5) * sizeof(px_wchar));
    if (x) {
      memcpy(x, w, n * sizeof(px_wchar));
      memcpy(x + n, u".exe", 5 * sizeof(px_wchar));
      if (is_file_w(x)) {
        free(w);
        return x;
      }
      free(x);
    }
  }
  DWORD a = GetFileAttributesW(w);
  errno = (a != INVALID_FILE_ATTRIBUTES) ? EACCES : ENOENT;
  free(w);
  return NULL;
}

px_wchar *__px_find_program(const char *file, int search) {
  if (!file || !*file) {
    errno = ENOENT;
    return NULL;
  }
  if (!search || strchr(file, '/') || strchr(file, '\\') || (file[0] && file[1] == ':')) {
    px_wchar *w = __px_path_w(file);
    return w ? try_prog(w) : NULL;
  }
  const char *path = getenv("PATH");
  if (!path)
    path = "/usr/bin:/bin";
  size_t fl = strlen(file);
  int saw_eacces = 0;
  const char *p = path;
  for (;;) {
    const char *e = strchr(p, ':');
    /* keep "C:/..." entries whole */
    if (e && e == p + 1 && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) &&
        (e[1] == '/' || e[1] == '\\'))
      e = strchr(e + 1, ':');
    size_t dl = e ? (size_t)(e - p) : strlen(p);
    char *cand = malloc(dl + fl + 3);
    if (!cand) {
      errno = ENOMEM;
      return NULL;
    }
    if (dl) {
      memcpy(cand, p, dl);
      cand[dl] = '/';
      memcpy(cand + dl + 1, file, fl + 1);
    } else {
      memcpy(cand, file, fl + 1);   /* empty entry: the current directory */
    }
    px_wchar *w = __px_path_w(cand);
    free(cand);
    if (w) {
      px_wchar *r = try_prog(w);
      if (r)
        return r;
      if (errno == EACCES)
        saw_eacces = 1;
    }
    if (!e)
      break;
    p = e + 1;
  }
  errno = saw_eacces ? EACCES : ENOENT;
  return NULL;
}

/* Quotes one argument for the Microsoft C runtime's command-line parser. */
static size_t quote_arg(const px_wchar *a, px_wchar *out) {
  size_t o = 0;
  int need = !*a;
  for (const px_wchar *q = a; *q; q++)
    if (*q == ' ' || *q == '\t' || *q == '"' || *q == '\n' || *q == '\v')
      need = 1;
  if (!need) {
    for (const px_wchar *q = a; *q; q++) {
      if (out)
        out[o] = *q;
      o++;
    }
    return o;
  }
  if (out)
    out[o] = '"';
  o++;
  for (const px_wchar *q = a;; q++) {
    size_t nb = 0;
    while (*q == '\\') {
      nb++;
      q++;
    }
    if (!*q) {
      for (size_t i = 0; i < nb * 2; i++) {
        if (out)
          out[o] = '\\';
        o++;
      }
      break;
    }
    if (*q == '"') {
      for (size_t i = 0; i < nb * 2 + 1; i++) {
        if (out)
          out[o] = '\\';
        o++;
      }
    } else {
      for (size_t i = 0; i < nb; i++) {
        if (out)
          out[o] = '\\';
        o++;
      }
    }
    if (out)
      out[o] = *q;
    o++;
  }
  if (out)
    out[o] = '"';
  o++;
  return o;
}

px_wchar *__px_build_cmdline(char *const *argv) {
  size_t n = 0;
  while (argv && argv[n])
    n++;
  px_wchar **ws = calloc(n + 1, sizeof(px_wchar *));
  if (!ws) {
    errno = ENOMEM;
    return NULL;
  }
  size_t total = 1;
  for (size_t i = 0; i < n; i++) {
    ws[i] = __px_utf8_to_w(argv[i]);
    if (!ws[i])
      goto fail;
    total += quote_arg(ws[i], NULL) + 1;
  }
  px_wchar *cl = malloc(total * sizeof(px_wchar));
  if (!cl)
    goto fail;
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    if (i)
      cl[o++] = ' ';
    o += quote_arg(ws[i], cl + o);
  }
  cl[o] = 0;
  for (size_t i = 0; i < n; i++)
    free(ws[i]);
  free(ws);
  return cl;
fail:
  for (size_t i = 0; i < n; i++)
    free(ws[i]);
  free(ws);
  errno = ENOMEM;
  return NULL;
}

/* ---- the spawn core ---- */

static SRWLOCK spawnlock;
void __px_spawn_lock(void) { AcquireSRWLockExclusive(&spawnlock); }
void __px_spawn_unlock(void) { ReleaseSRWLockExclusive(&spawnlock); }

#define PX_FOPEN 0x01
#define PX_FPIPE 0x08
#define PX_FDEV 0x40

/* If prog is a "#!" script, rewrites it into interpreter + arguments.
 * Returns a new argv (malloc'd, with malloc'd strings in *owned) or NULL. */
static char **shebang(px_wchar **prog, char *const *argv, char **owned) {
  HANDLE h = CreateFileW(*prog, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                         OPEN_EXISTING, 0, NULL);
  if (h == INVALID_HANDLE_VALUE)
    return NULL;
  char line[256];
  DWORD rd = 0;
  BOOL ok = ReadFile(h, line, sizeof line - 1, &rd, NULL);
  CloseHandle(h);
  if (!ok || rd < 3 || line[0] != '#' || line[1] != '!')
    return NULL;
  line[rd] = 0;
  char *e = strpbrk(line, "\r\n");
  if (!e)
    return NULL;
  *e = 0;
  char *p = line + 2;
  while (*p == ' ' || *p == '\t')
    p++;
  char *interp = p;
  while (*p && *p != ' ' && *p != '\t')
    p++;
  char *arg = NULL;
  if (*p) {
    *p++ = 0;
    while (*p == ' ' || *p == '\t')
      p++;
    if (*p) {
      arg = p;
      size_t al = strlen(arg);
      while (al && (arg[al - 1] == ' ' || arg[al - 1] == '\t'))
        arg[--al] = 0;
    }
  }
  /* the interpreter: as given, else its base name in PATH ("/usr/bin/env X"
   * runs X from PATH) */
  px_wchar *iw = __px_find_program(interp, 0);
  const char *base = strrchr(interp, '/');
  base = base ? base + 1 : interp;
  if (!iw && !strcmp(base, "env") && arg) {
    char *sp = strpbrk(arg, " \t");
    if (sp)
      *sp = 0;
    iw = __px_find_program(arg, 1);
    interp = arg;
    arg = NULL;
  } else if (!iw) {
    iw = __px_find_program(base, 1);
  }
  if (!iw)
    return NULL;
  size_t n = 0;
  while (argv[n])
    n++;
  char **nv = calloc(n + 4, sizeof(char *));
  if (!nv) {
    free(iw);
    return NULL;
  }
  size_t k = 0;
  owned[0] = strdup(interp);
  nv[k++] = owned[0];
  if (arg) {
    owned[1] = strdup(arg);
    nv[k++] = owned[1];
  }
  owned[2] = __px_path_from_w(*prog);
  nv[k++] = owned[2];
  for (size_t i = 1; i < n; i++)
    nv[k++] = argv[i];
  nv[k] = NULL;
  free(*prog);
  *prog = iw;
  return nv;
}

/* Starts prog with the fds of view v (FD_CLOEXEC entries are left out).
 * cmdline: a ready command line, or NULL to build it from argv. cwd: the
 * child's directory or NULL. On success returns 0 and the child's pid and
 * process handle (which the caller owns); else an errno value. */
/* posix_spawn's attributes for the next spawn_core on this thread (W2b sig) */
static _Thread_local const posix_spawnattr_t *spawn_attr;

static int spawn_core(const px_wchar *prog0, char *const argv[], const px_wchar *cmdline,
                      char *const envp[], px_fdview *v, const px_wchar *cwd, DWORD extra_flags,
                      int *pid_out, HANDLE *h_out) {
  px_wchar *prog = __px_wdup(prog0);
  if (!prog)
    return ENOMEM;
  char *owned[3] = {NULL, NULL, NULL};
  char **sv = NULL;
  if (!cmdline && argv)
    sv = shebang(&prog, argv, owned);
  px_wchar *cl = cmdline ? __px_wdup(cmdline) : __px_build_cmdline(sv ? sv : argv);
  free(sv);
  for (int i = 0; i < 3; i++)
    free(owned[i]);
  if (!cl) {
    free(prog);
    return ENOMEM;
  }
  px_wchar *env = __px_env_block(envp);
  if (!env) {
    free(prog);
    free(cl);
    return ENOMEM;
  }
  int count = 0;
  for (int i = 0; i < v->n; i++)
    if (v->files[i] && !v->cloexec[i])
      count = i + 1;
  if (count > 2048)
    count = 2048;
  int slots = count < 3 ? 3 : count;
  size_t rsz = 4 + (size_t)slots * (1 + sizeof(HANDLE));
  unsigned char *res = calloc(1, rsz);
  HANDLE *dups = calloc((size_t)slots, sizeof(HANDLE));
  HANDLE *list = calloc((size_t)slots, sizeof(HANDLE));
  int nlist = 0;
  if (!res || !dups || !list) {
    free(res);
    free(dups);
    free(list);
    free(prog);
    free(cl);
    free(env);
    return ENOMEM;
  }
  HANDLE self = GetCurrentProcess();
  __px_spawn_lock();
  memcpy(res, &slots, 4);
  for (int i = 0; i < slots; i++) {
    dups[i] = INVALID_HANDLE_VALUE;
    px_file *f = i < v->n && !v->cloexec[i] ? v->files[i] : NULL;
    unsigned char flag = 0;
    if (f && f->h && f->h != INVALID_HANDLE_VALUE) {
      /* the same handle for several fds: duplicate once */
      int same = -1;
      for (int j = 0; j < i; j++)
        if (dups[j] != INVALID_HANDLE_VALUE && v->files[j] == f && !v->cloexec[j])
          same = j;
      if (same >= 0) {
        dups[i] = dups[same];
      } else if (DuplicateHandle(self, f->h, self, &dups[i], 0, TRUE, DUPLICATE_SAME_ACCESS)) {
        list[nlist++] = dups[i];
      } else {
        dups[i] = INVALID_HANDLE_VALUE;
      }
      if (dups[i] != INVALID_HANDLE_VALUE) {
        flag = PX_FOPEN;
        if (f->kind == PX_FD_PIPE)
          flag |= PX_FPIPE;
        else if (f->kind == PX_FD_CONSOLE || f->kind == PX_FD_NULL)
          flag |= PX_FDEV;
        if (f->flags & O_APPEND)
          flag |= 0x20;
      }
    }
    res[4 + i] = flag;
    memcpy(res + 4 + slots + (size_t)i * sizeof(HANDLE), &dups[i], sizeof(HANDLE));
  }
  PX_STARTUPINFOEXW si;
  memset(&si, 0, sizeof si);
  si.StartupInfo.cb = sizeof si;
  /* fd 0, 1 or 2 is a pty slave: the child gets the pseudoconsole (and so a
   * console of its own) instead of standard handles; other fds still reach a
   * layer-aware child through lpReserved2 */
  void *hpc = NULL;
  int pty = __px_pty_attach(v, &hpc);
  if (!pty) {
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = dups[0];
    si.StartupInfo.hStdOutput = dups[1];
    si.StartupInfo.hStdError = dups[2];
  }
  si.StartupInfo.cbReserved2 = (WORD)rsz;
  si.StartupInfo.lpReserved2 = res;
  void *attrs = NULL;
  SIZE_T asz = 0;
  DWORD flags = CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED | extra_flags;
  if (nlist > 0 || pty) {
    DWORD nattr = (nlist > 0) + (pty ? 1 : 0);
    InitializeProcThreadAttributeList(NULL, nattr, 0, &asz);
    attrs = asz ? malloc(asz) : NULL;
    int good = 0;
    if (attrs && InitializeProcThreadAttributeList(attrs, nattr, 0, &asz)) {
      good = 1;
      if (nlist > 0 &&
          !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list,
                                     (SIZE_T)nlist * sizeof(HANDLE), NULL, NULL))
        good = 0;
      if (good && pty &&
          !UpdateProcThreadAttribute(attrs, 0, PX_PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hpc,
                                     sizeof(void *), NULL, NULL))
        good = 0;
      if (good) {
        si.lpAttributeList = attrs;
        flags |= EXTENDED_STARTUPINFO_PRESENT;
        si.StartupInfo.cb = sizeof si;
      } else {
        DeleteProcThreadAttributeList(attrs);
        free(attrs);
        attrs = NULL;
      }
    } else {
      free(attrs);
      attrs = NULL;
    }
  }
  if (!(flags & EXTENDED_STARTUPINFO_PRESENT))
    si.StartupInfo.cb = sizeof(STARTUPINFOW);
  PROCESS_INFORMATION pi;
  memset(&pi, 0, sizeof pi);
  BOOL ok = CreateProcessW(prog, cl, NULL, NULL, TRUE, flags, env, cwd, (STARTUPINFOW *)&si, &pi);
  DWORD err = ok ? 0 : GetLastError();
  if (!ok && attrs && !pty) {
    /* retry without the handle list (older systems / emulators) */
    si.StartupInfo.cb = sizeof(STARTUPINFOW);
    ok = CreateProcessW(prog, cl, NULL, NULL, TRUE, flags & ~EXTENDED_STARTUPINFO_PRESENT, env, cwd,
                        (STARTUPINFOW *)&si, &pi);
    err = ok ? 0 : GetLastError();
  }
  for (int i = 0; i < nlist; i++)
    CloseHandle(list[i]);
  __px_spawn_unlock();
  if (attrs) {
    DeleteProcThreadAttributeList(attrs);
    free(attrs);
  }
  free(res);
  free(dups);
  free(list);
  free(prog);
  free(cl);
  free(env);
  if (!ok)
    return err == 193 || err == 216 ? ENOEXEC : __px_errno_from_win32(err);
  /* W2b sig: signal state of the child (process group, mask, ignored set) */
  __px_sig_spawned((int)pi.dwProcessId, pi.hProcess, spawn_attr);
  spawn_attr = NULL;
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  if (pty)
    __px_pty_child_started(v, pi.hProcess);
  *pid_out = (int)pi.dwProcessId;
  *h_out = pi.hProcess;
  return 0;
}

/* ---- file actions and attributes ---- */

enum { FA_OPEN = 1, FA_CLOSE, FA_DUP2, FA_CHDIR, FA_FCHDIR, FA_CLOSEFROM };

struct __px_spawn_action {
  int type;
  int fd, newfd;
  int oflag;
  mode_t mode;
  char *path;
};

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *fa) {
  memset(fa, 0, sizeof *fa);
  return 0;
}

int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *fa) {
  for (int i = 0; i < fa->__used; i++)
    free(fa->__actions[i].path);
  free(fa->__actions);
  memset(fa, 0, sizeof *fa);
  return 0;
}

static struct __px_spawn_action *fa_add(posix_spawn_file_actions_t *fa) {
  if (fa->__used == fa->__allocated) {
    int cap = fa->__allocated ? fa->__allocated * 2 : 8;
    struct __px_spawn_action *a = realloc(fa->__actions, (size_t)cap * sizeof *a);
    if (!a)
      return NULL;
    fa->__actions = a;
    fa->__allocated = cap;
  }
  struct __px_spawn_action *a = &fa->__actions[fa->__used++];
  memset(a, 0, sizeof *a);
  return a;
}

int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *fa, int fd, const char *path, int oflag,
                                     mode_t mode) {
  if (fd < 0 || fd >= PX_OPEN_MAX)
    return EBADF;
  char *p = strdup(path);
  struct __px_spawn_action *a = p ? fa_add(fa) : NULL;
  if (!a) {
    free(p);
    return ENOMEM;
  }
  a->type = FA_OPEN;
  a->fd = fd;
  a->path = p;
  a->oflag = oflag;
  a->mode = mode;
  return 0;
}

int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *fa, int fd) {
  if (fd < 0 || fd >= PX_OPEN_MAX)
    return EBADF;
  struct __px_spawn_action *a = fa_add(fa);
  if (!a)
    return ENOMEM;
  a->type = FA_CLOSE;
  a->fd = fd;
  return 0;
}

int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *fa, int fd, int newfd) {
  if (fd < 0 || newfd < 0 || fd >= PX_OPEN_MAX || newfd >= PX_OPEN_MAX)
    return EBADF;
  struct __px_spawn_action *a = fa_add(fa);
  if (!a)
    return ENOMEM;
  a->type = FA_DUP2;
  a->fd = fd;
  a->newfd = newfd;
  return 0;
}

int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *fa, const char *path) {
  char *p = strdup(path);
  struct __px_spawn_action *a = p ? fa_add(fa) : NULL;
  if (!a) {
    free(p);
    return ENOMEM;
  }
  a->type = FA_CHDIR;
  a->path = p;
  return 0;
}

int posix_spawn_file_actions_addfchdir_np(posix_spawn_file_actions_t *fa, int fd) {
  struct __px_spawn_action *a = fa_add(fa);
  if (!a)
    return ENOMEM;
  a->type = FA_FCHDIR;
  a->fd = fd;
  return 0;
}

int posix_spawn_file_actions_addclosefrom_np(posix_spawn_file_actions_t *fa, int from) {
  if (from < 0)
    return EBADF;
  struct __px_spawn_action *a = fa_add(fa);
  if (!a)
    return ENOMEM;
  a->type = FA_CLOSEFROM;
  a->fd = from;
  return 0;
}

int posix_spawnattr_init(posix_spawnattr_t *a) {
  memset(a, 0, sizeof *a);
  return 0;
}
int posix_spawnattr_destroy(posix_spawnattr_t *a) {
  (void)a;
  return 0;
}
int posix_spawnattr_getflags(const posix_spawnattr_t *a, short *f) {
  *f = a->__flags;
  return 0;
}
int posix_spawnattr_setflags(posix_spawnattr_t *a, short f) {
  if (f & ~0xff)
    return EINVAL;
  a->__flags = f;
  return 0;
}
int posix_spawnattr_getpgroup(const posix_spawnattr_t *a, pid_t *p) {
  *p = a->__pgrp;
  return 0;
}
int posix_spawnattr_setpgroup(posix_spawnattr_t *a, pid_t p) {
  a->__pgrp = p;
  return 0;
}
int posix_spawnattr_getsigdefault(const posix_spawnattr_t *a, sigset_t *s) {
  *s = a->__sd;
  return 0;
}
int posix_spawnattr_setsigdefault(posix_spawnattr_t *a, const sigset_t *s) {
  a->__sd = *s;
  return 0;
}
int posix_spawnattr_getsigmask(const posix_spawnattr_t *a, sigset_t *s) {
  *s = a->__ss;
  return 0;
}
int posix_spawnattr_setsigmask(posix_spawnattr_t *a, const sigset_t *s) {
  a->__ss = *s;
  return 0;
}
int posix_spawnattr_getschedpolicy(const posix_spawnattr_t *a, int *p) {
  *p = a->__policy;
  return 0;
}
int posix_spawnattr_setschedpolicy(posix_spawnattr_t *a, int p) {
  a->__policy = p;
  return 0;
}
/* struct sched_param starts with int sched_priority (sched.h) */
int posix_spawnattr_getschedparam(const posix_spawnattr_t *a, struct sched_param *p) {
  *(int *)p = a->__prio;
  return 0;
}
int posix_spawnattr_setschedparam(posix_spawnattr_t *a, const struct sched_param *p) {
  a->__prio = *(const int *)p;
  return 0;
}

static int view_grow(px_fdview *v, int fd) {
  if (fd < v->n)
    return 0;
  int n = fd + 8;
  px_file **f = realloc(v->files, (size_t)n * sizeof *f);
  if (!f)
    return ENOMEM;
  v->files = f;
  unsigned char *c = realloc(v->cloexec, (size_t)n);
  if (!c)
    return ENOMEM;
  v->cloexec = c;
  for (int i = v->n; i < n; i++) {
    v->files[i] = NULL;
    v->cloexec[i] = 0;
  }
  v->n = n;
  return 0;
}

static void view_set(px_fdview *v, int fd, px_file *f) {
  if (v->files[fd])
    __px_fdesc_unref(v->files[fd]);
  v->files[fd] = f;
  v->cloexec[fd] = 0;
}

/* Applies the file actions to view v; *cwd gets the child's directory
 * (malloc'd) if an action changes it. Returns 0 or an errno value. */
static int apply_actions(px_fdview *v, const posix_spawn_file_actions_t *fa, px_wchar **cwd) {
  for (int i = 0; fa && i < fa->__used; i++) {
    struct __px_spawn_action *a = &fa->__actions[i];
    switch (a->type) {
    case FA_DUP2: {
      if (a->fd >= v->n || !v->files[a->fd])
        return EBADF;
      if (view_grow(v, a->newfd))
        return ENOMEM;
      if (a->fd == a->newfd) {
        v->cloexec[a->fd] = 0;
        break;
      }
      px_file *f = v->files[a->fd];
      InterlockedIncrement64((volatile LONG64 *)&f->refs);
      view_set(v, a->newfd, f);
      break;
    }
    case FA_CLOSE:
      if (a->fd < v->n && v->files[a->fd]) {
        __px_fdesc_unref(v->files[a->fd]);
        v->files[a->fd] = NULL;
      }
      break;
    case FA_CLOSEFROM:
      for (int fd = a->fd; fd < v->n; fd++)
        if (v->files[fd]) {
          __px_fdesc_unref(v->files[fd]);
          v->files[fd] = NULL;
        }
      break;
    case FA_OPEN: {
      /* relative paths are relative to the child's directory so far */
      char *path = a->path;
      char *joined = NULL;
      if (*cwd && path[0] != '/' && !(path[0] && path[1] == ':')) {
        char *base = __px_path_from_w(*cwd);
        if (base) {
          joined = malloc(strlen(base) + strlen(path) + 2);
          if (joined) {
            strcpy(joined, base);
            strcat(joined, "/");
            strcat(joined, path);
            path = joined;
          }
          free(base);
        }
      }
      int t = open(path, a->oflag | O_CLOEXEC, a->mode);
      free(joined);
      if (t < 0)
        return errno;
      px_file *f = __px_fd_get(t);
      close(t);
      if (!f)
        return EBADF;
      if (view_grow(v, a->fd)) {
        __px_fdesc_unref(f);
        return ENOMEM;
      }
      view_set(v, a->fd, f);
      v->cloexec[a->fd] = (a->oflag & O_CLOEXEC) ? 1 : 0;
      break;
    }
    case FA_CHDIR: {
      px_wchar *rel = __px_path_w(a->path);
      if (!rel)
        return errno;
      px_wchar full[32768];
      DWORD n;
      if (*cwd && !(rel[0] == '\\' || (rel[0] && rel[1] == ':'))) {
        size_t bl = __px_wlen(*cwd), rl = __px_wlen(rel);
        px_wchar *j = malloc((bl + rl + 2) * sizeof(px_wchar));
        if (!j) {
          free(rel);
          return ENOMEM;
        }
        memcpy(j, *cwd, bl * sizeof(px_wchar));
        if (bl && j[bl - 1] != '\\')
          j[bl++] = '\\';
        memcpy(j + bl, rel, (rl + 1) * sizeof(px_wchar));
        n = GetFullPathNameW(j, 32768, full, NULL);
        free(j);
      } else {
        n = GetFullPathNameW(rel, 32768, full, NULL);
      }
      free(rel);
      if (!n || n >= 32768)
        return ENAMETOOLONG;
      DWORD at = GetFileAttributesW(full);
      if (at == INVALID_FILE_ATTRIBUTES)
        return ENOENT;
      if (!(at & FILE_ATTRIBUTE_DIRECTORY))
        return ENOTDIR;
      free(*cwd);
      *cwd = __px_wdup(full);
      break;
    }
    case FA_FCHDIR: {
      px_file *f = a->fd < v->n ? v->files[a->fd] : NULL;
      if (!f)
        return EBADF;
      if (f->kind != PX_FD_DIR || !f->wpath)
        return ENOTDIR;
      free(*cwd);
      *cwd = __px_wdup(f->wpath);
      break;
    }
    }
  }
  return 0;
}

static int do_posix_spawn(pid_t *pid, const char *file, int search, const posix_spawn_file_actions_t *fa,
                          const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {
  int saved = errno;
  px_wchar *prog = __px_find_program(file, search);
  if (!prog) {
    int e = errno;
    errno = saved;
    return e;
  }
  px_fdview v;
  if (__px_fdview_take(&v) < 0) {
    free(prog);
    return ENOMEM;
  }
  px_wchar *cwd = NULL;
  int e = apply_actions(&v, fa, &cwd);
  int cpid = 0;
  HANDLE h = NULL;
  if (!e) {
    DWORD extra = 0;
    if (attr && ((attr->__flags & POSIX_SPAWN_SETSID) ||
                 ((attr->__flags & POSIX_SPAWN_SETPGROUP) && attr->__pgrp == 0)))
      extra |= CREATE_NEW_PROCESS_GROUP;
    spawn_attr = attr;
    e = spawn_core(prog, argv, NULL, envp ? envp : environ, &v, cwd, extra, &cpid, &h);
    spawn_attr = NULL;
  }
  __px_fdview_release(&v);
  free(cwd);
  free(prog);
  if (e) {
    errno = saved;
    return e;
  }
  __px_child_add(cpid, h);
  if (pid)
    *pid = cpid;
  errno = saved;
  return 0;
}

int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa,
                const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {
  return do_posix_spawn(pid, path, 0, fa, attr, argv, envp);
}

int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa,
                 const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {
  return do_posix_spawn(pid, file, 1, fa, attr, argv, envp);
}

/* ---- exec ---- */

static int do_exec(const px_wchar *prog, char *const argv[], char *const envp[]) {
  px_fdview v;
  if (__px_fdview_take(&v) < 0)
    return -1;
  int pid = 0;
  HANDLE h = NULL;
  int e = spawn_core(prog, argv, NULL, envp ? envp : environ, &v, NULL, 0, &pid, &h);
  __px_fdview_release(&v);
  if (e) {
    errno = e;
    return -1;
  }
  if (__px_in_vfork_child()) {
    __px_child_add(pid, h);
    __px_vfork_return(pid);   /* back to fork() in the parent */
  }
  /* This process now only stands in for the new program: release every fd
   * (so pipes see EOF when the program closes them), ignore console
   * interrupts (the program gets them), wait and pass its exit code on. */
  SetConsoleCtrlHandler(NULL, TRUE);
  for (int fd = 0; fd < PX_OPEN_MAX; fd++) {
    px_file *f = __px_fd_get(fd);
    if (!f)
      continue;
    __px_fdesc_unref(f);
    close(fd);
  }
  WaitForSingleObject(h, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(h, &code);
  ExitProcess(code);
  return -1;
}

int execve(const char *path, char *const argv[], char *const envp[]) {
  px_wchar *prog = __px_find_program(path, 0);
  if (!prog)
    return -1;
  int r = do_exec(prog, argv, envp);
  free(prog);
  return r;
}

int execv(const char *path, char *const argv[]) {
  return execve(path, argv, environ);
}

int execvpe(const char *file, char *const argv[], char *const envp[]) {
  px_wchar *prog = __px_find_program(file, 1);
  if (!prog)
    return -1;
  int r = do_exec(prog, argv, envp);
  free(prog);
  return r;
}

int execvp(const char *file, char *const argv[]) {
  return execvpe(file, argv, environ);
}

int fexecve(int fd, char *const argv[], char *const envp[]) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  if (!f->wpath) {
    __px_fdesc_unref(f);
    errno = EINVAL;
    return -1;
  }
  px_wchar *prog = __px_wdup(f->wpath);
  __px_fdesc_unref(f);
  if (!prog)
    return -1;
  int r = do_exec(prog, argv, envp);
  free(prog);
  return r;
}

/* execl family: collect the variable arguments into an argv */
static char **collect(const char *arg, va_list ap, char ***envp) {
  va_list cp;
  va_copy(cp, ap);
  size_t n = 1;
  while (va_arg(cp, char *))
    n++;
  va_end(cp);
  char **av = malloc((n + 1) * sizeof(char *));
  if (!av) {
    errno = ENOMEM;
    return NULL;
  }
  av[0] = (char *)arg;
  for (size_t i = 1; i <= n; i++)
    av[i] = va_arg(ap, char *);
  if (envp)
    *envp = va_arg(ap, char **);
  return av;
}

int execl(const char *path, const char *arg, ...) {
  va_list ap;
  va_start(ap, arg);
  char **av = collect(arg, ap, NULL);
  va_end(ap);
  if (!av)
    return -1;
  int r = execv(path, av);
  free(av);
  return r;
}

int execlp(const char *file, const char *arg, ...) {
  va_list ap;
  va_start(ap, arg);
  char **av = collect(arg, ap, NULL);
  va_end(ap);
  if (!av)
    return -1;
  int r = execvp(file, av);
  free(av);
  return r;
}

int execle(const char *path, const char *arg, ...) {
  va_list ap;
  va_start(ap, arg);
  char **env = NULL;
  char **av = collect(arg, ap, &env);
  va_end(ap);
  if (!av)
    return -1;
  int r = execve(path, av, env);
  free(av);
  return r;
}

/* ---- system ---- */

/* The shell: "sh" from PATH if there is one (so commands behave as on
 * Linux), else cmd.exe. *is_sh tells which. */
static px_wchar *find_shell(int *is_sh) {
  int saved = errno;
  px_wchar *sh = __px_find_program("sh", 1);
  errno = saved;
  if (sh) {
    *is_sh = 1;
    return sh;
  }
  *is_sh = 0;
  px_wchar buf[MAX_PATH + 1];
  DWORD n = GetEnvironmentVariableW(u"ComSpec", buf, MAX_PATH + 1);
  if (n > 0 && n <= MAX_PATH)
    return __px_wdup(buf);
  return __px_wdup(u"C:\\Windows\\System32\\cmd.exe");
}

/* The command line for running cmd in the shell. */
static px_wchar *shell_cmdline(const char *cmd, int is_sh) {
  if (is_sh) {
    char *av[4] = {"sh", "-c", (char *)cmd, NULL};
    return __px_build_cmdline(av);
  }
  /* cmd.exe /d /s /c "<command>": with /s the outer quotes are removed and
   * the rest is taken as typed */
  px_wchar *c = __px_utf8_to_w(cmd);
  if (!c)
    return NULL;
  size_t n = __px_wlen(c);
  px_wchar *cl = malloc((n + 20) * sizeof(px_wchar));
  if (cl) {
    memcpy(cl, u"cmd.exe /d /s /c \"", 18 * sizeof(px_wchar));
    memcpy(cl + 18, c, n * sizeof(px_wchar));
    cl[18 + n] = '"';
    cl[19 + n] = 0;
  }
  free(c);
  return cl;
}

/* Starts cmd in the shell with fd view v. */
int __px_shell_spawn(const char *cmd, px_fdview *v, int *pid, HANDLE *h) {
  int is_sh;
  px_wchar *sh = find_shell(&is_sh);
  if (!sh)
    return ENOMEM;
  px_wchar *cl = shell_cmdline(cmd, is_sh);
  if (!cl) {
    free(sh);
    return ENOMEM;
  }
  int e = spawn_core(sh, NULL, cl, environ, v, NULL, 0, pid, h);
  free(sh);
  free(cl);
  return e;
}

int system(const char *cmd) {
  if (!cmd)
    return 1;
  px_fdview v;
  if (__px_fdview_take(&v) < 0)
    return -1;
  int pid;
  HANDLE h;
  int e = __px_shell_spawn(cmd, &v, &pid, &h);
  __px_fdview_release(&v);
  if (e) {
    errno = e;
    return -1;
  }
  WaitForSingleObject(h, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(h, &code);
  add_cpu_times(h);
  CloseHandle(h);
  return status_from_code(code, 0);
}

/* ---- signals to processes ---- */

int kill(pid_t pid, int sig) {
  return __px_sig_post(pid, sig);
}

int killpg(pid_t pgrp, int sig) {
  if (pgrp < 0) {
    errno = EINVAL;
    return -1;
  }
  return __px_sig_post(pgrp ? -pgrp : 0, sig);
}

/* ---- this process ---- */

pid_t getpid(void) {
  return (pid_t)GetCurrentProcessId();
}

typedef struct {
  void *ExitStatus;
  void *PebBaseAddress;
  ULONG_PTR AffinityMask;
  LONG BasePriority;
  ULONG_PTR UniqueProcessId;
  ULONG_PTR InheritedFromUniqueProcessId;
} px_pbi;

pid_t getppid(void) {
  static pid_t ppid;
  if (!ppid) {
    HMODULE nt = GetModuleHandleW(u"ntdll.dll");
    int (*q)(HANDLE, int, void *, ULONG, ULONG *) =
        nt ? (int (*)(HANDLE, int, void *, ULONG, ULONG *))GetProcAddress(nt, "NtQueryInformationProcess") : NULL;
    px_pbi pbi;
    memset(&pbi, 0, sizeof pbi);
    if (q && q(GetCurrentProcess(), 0, &pbi, sizeof pbi, NULL) == 0)
      ppid = (pid_t)pbi.InheritedFromUniqueProcessId;
    if (!ppid)
      ppid = 1;
  }
  return ppid;
}

_Noreturn void _exit(int status) {
  if (__px_in_vfork_child())
    __px_vfork_exit(status);
  ExitProcess((UINT)status & 0xff);
  for (;;)
    ;
}

_Noreturn void __px_exit_signal(int sig) {
  if (__px_in_vfork_child())
    __px_vfork_exit_status(sig & 0x7f);
  __px_tty_restore();   /* console modes back (W2b tty) */
  ExitProcess(PX_SIGNAL_EXIT_CODE(sig));
  for (;;)
    ;
}

int daemon(int nochdir, int noclose) {
  (void)nochdir;
  (void)noclose;
  errno = ENOSYS;
  return -1;
}
