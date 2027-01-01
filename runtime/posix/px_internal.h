/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* px_internal.h - internal interfaces of the POSIX layer (x86_64-windows-posix).
 *
 * Shared by every runtime/posix/*.c file. Owned by the core part (core_*.c);
 * the C library (libc_*.c) and threads (pthread_*.c) may use everything here.
 *
 * Conventions:
 *  - Strings are UTF-8 at the POSIX API; Win32 is called with UTF-16 (WCHAR =
 *    unsigned short in the posix flavour; literals are u"...").
 *  - Functions returning malloc'd memory say so; free() it.
 *  - Errors set errno (Linux numbering) and return -1 / NULL as POSIX says.
 */
#ifndef _ANDOC_PX_INTERNAL_H
#define _ANDOC_PX_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <errno.h>
#include <sys/types.h>
#include "px_win32.h"

typedef unsigned short px_wchar;   /* a UTF-16 code unit (same as WCHAR) */

/* ---- strings and paths (core_path.c) ---- */

/* UTF-8 -> UTF-16 (malloc'd, NUL-terminated); NULL with errno=ENOMEM, or
 * EILSEQ is never reported: invalid bytes become U+FFFD. */
px_wchar *__px_utf8_to_w(const char *s);
/* Same with an explicit byte length (s need not be terminated). *outlen gets
 * the number of UTF-16 units (may be NULL). */
px_wchar *__px_utf8n_to_w(const char *s, size_t n, size_t *outlen);
/* UTF-16 -> UTF-8 (malloc'd). Unpaired surrogates become U+FFFD. */
char *__px_w_to_utf8(const px_wchar *w);
char *__px_wn_to_utf8(const px_wchar *w, size_t n, size_t *outlen);
size_t __px_wlen(const px_wchar *w);
px_wchar *__px_wdup(const px_wchar *w);

/* POSIX path -> Windows path (malloc'd UTF-16). Rules:
 *   C:\x, C:/x, \\server\share  kept (slashes become backslashes)
 *   /c/x, /cygdrive/c/x         C:\x
 *   /tmp[/...]                  %TEMP% (GetTempPathW)
 *   /dev/null                   NUL
 *   /dev/tty                    CONIN$ (or CONOUT$ via __px_path_w_mode)
 *   /proc/self/exe              the program's module path
 *   other /x                    <drive of the current directory>:\x
 *   relative                    kept relative (slashes become backslashes)
 * NULL with errno set (ENOENT for "", ENOMEM). */
px_wchar *__px_path_w(const char *posix_path);
/* for_write selects CONOUT$ for /dev/tty. */
px_wchar *__px_path_w_mode(const char *posix_path, int for_write);
/* Resolves path relative to the directory open on dirfd (AT_FDCWD = cwd). */
px_wchar *__px_path_w_at(int dirfd, const char *path, int for_write);
/* Windows path -> POSIX-style UTF-8 (malloc'd): "C:/x/y" (forward slashes,
 * drive letter kept, \\?\ prefix removed, UNC as //server/share). */
char *__px_path_from_w(const px_wchar *w);
/* "/c/x:/d/y" <-> "C:\x;D:\y" for PATH-like lists (malloc'd). */
char *__px_pathlist_to_posix(const char *winlist);
char *__px_pathlist_to_win(const char *posixlist);

/* ---- errors (core_path.c) ---- */
int __px_errno_from_win32(unsigned long werr);
void __px_set_errno_win32(unsigned long werr);      /* errno = mapped GetLastError value */
/* Sets errno from GetLastError() and returns -1. */
int __px_fail_win32(void);

/* Exit code convention for "terminated by signal sig": a process that dies
 * from a signal exits with PX_SIGNAL_EXIT_CODE(sig); waitpid reports it as
 * WIFSIGNALED with WTERMSIG = sig. kill() uses it for TerminateProcess.
 * NTSTATUS crash codes are also mapped (access violation -> SIGSEGV, ...). */
#define PX_SIGNAL_EXIT_CODE(sig) (0x4000DE00u | ((unsigned)(sig) & 0x7f))
#define PX_IS_SIGNAL_EXIT_CODE(c) (((c) & 0xFFFFFF80u) == 0x4000DE00u)

/* ---- the fd table (core_fd.c) ---- */

enum {
  PX_FD_FILE = 1,     /* disk file */
  PX_FD_PIPE,         /* anonymous pipe or named pipe */
  PX_FD_CONSOLE,      /* console input or screen buffer */
  PX_FD_DIR,          /* directory opened with open(..., O_DIRECTORY) */
  PX_FD_NULL,         /* NUL device or another character device */
  PX_FD_SOCKET,       /* reserved for the sockets layer */
  PX_FD_OTHER         /* an object owned by another part (ops below) */
};

struct px_file;
/* Operations an fd kind may override (sockets, eventfd, ... in later layers).
 * NULL entries fall back to the handle-based defaults. */
typedef struct px_fdops {
  long (*read)(struct px_file *f, void *buf, size_t n);
  long (*write)(struct px_file *f, const void *buf, size_t n);
  int (*close)(struct px_file *f);         /* release f->h / f->priv */
  int (*fstat)(struct px_file *f, void *st);  /* struct stat * */
  /* poll/select readiness: the POLL* bits among `events` that are ready now
   * (POLLHUP/POLLERR may be set regardless). If wh is set to a handle, it is
   * signalled whenever readiness may have changed (else poll re-checks in
   * time slices). */
  int (*poll)(struct px_file *f, int events, HANDLE *wh);
  int (*ioctl)(struct px_file *f, unsigned long req, void *arg);
  /* fcntl(F_SETFL) is about to set f->flags to newflags (O_NONBLOCK ...);
   * nonzero fails the call (errno set). */
  int (*setfl)(struct px_file *f, int newflags);
  /* Socket-like kinds that are not Winsock sockets (kind PX_FD_SOCKET with
   * other ops, e.g. BX's in-process connections): send/recv with flags
   * (MSG_PEEK, MSG_DONTWAIT, MSG_WAITALL, MSG_NOSIGNAL). */
  long (*send)(struct px_file *f, const void *buf, size_t n, int flags);
  long (*recv)(struct px_file *f, void *buf, size_t n, int flags);
} px_fdops;

/* An open file description, shared by dup'ed fds and reference-counted. */
typedef struct px_file {
  volatile long refs;
  int kind;
  int flags;              /* O_ACCMODE | O_APPEND | O_NONBLOCK as set by open/fcntl */
  HANDLE h;               /* the Win32 handle (INVALID_HANDLE_VALUE for none) */
  int std_handle;         /* 1: h is not owned (not closed with the description) */
  int console_out;        /* console screen buffer (write via WriteConsoleW) */
  px_wchar *wpath;        /* absolute Windows path for files/dirs, or NULL */
  SRWLOCK lock;           /* serialises append seeks and console conversions */
  unsigned char pend[8];  /* console: partial UTF-8 bytes (out) / decoded bytes (in) */
  int npend;
  char *inbuf;            /* console input decoded to UTF-8, not yet returned */
  size_t inlen, inpos;
  const px_fdops *ops;
  void *priv;
} px_file;

#define PX_OPEN_MAX 4096

/* Looks up fd and takes a reference (release with __px_fdesc_unref); NULL with
 * errno = EBADF. */
px_file *__px_fd_get(int fd);
void __px_fdesc_unref(px_file *f);
/* A new description (refs = 1) for handle h of the given kind. */
px_file *__px_fdesc_new(int kind, HANDLE h, int flags);
/* Installs f at the lowest free fd >= minfd (takes over the caller's
 * reference); returns the fd or -1 (EMFILE). cloexec sets FD_CLOEXEC. */
int __px_fd_install(px_file *f, int minfd, int cloexec);
/* Kind of a Win32 handle: PX_FD_FILE/PIPE/CONSOLE/NULL. */
int __px_handle_kind(HANDLE h, int *console_out);
/* The Win32 handle behind fd (no reference kept), or INVALID_HANDLE_VALUE. */
HANDLE __px_fd_handle(int fd);
void __px_fd_init(void);   /* idempotent; called by startup and lazily */

/* A snapshot of the fd table: one entry per fd, NULL where closed. Each
 * non-NULL entry holds a reference. Used by fork and spawn. */
typedef struct px_fdview {
  int n;
  px_file **files;
  unsigned char *cloexec;
} px_fdview;
int __px_fdview_take(px_fdview *v);            /* copy of the live table */
void __px_fdview_release(px_fdview *v);        /* drops every reference */
/* Replaces the live table with v (v's references move to the table) and puts
 * the previous live table into *old. */
void __px_fdview_swap(px_fdview *v, px_fdview *old);

/* ---- environment (core_env.c) ---- */
extern char **environ;
void __px_env_init(void);
/* A CreateProcessW environment block (malloc'd, UTF-16, double-NUL ended)
 * from envp (NULL = environ). PATH is converted back to the Windows form. */
px_wchar *__px_env_block(char *const *envp);
/* Deep copy / restore of environ (for the vfork-style fork). */
char **__px_env_save(void);
void __px_env_restore(char **saved);

/* ---- processes (core_proc.c, core_fork.c) ---- */
/* Registers a child process; waitpid finds it by pid. h is kept. */
void __px_child_add(int pid, HANDLE h);
/* A child that already exited with wait status `status` (fork + _exit). */
int __px_child_add_exited(int status);
/* Called by exec* and _exit: nonzero while the vfork-style child runs. */
int __px_in_vfork_child(void);
void __px_vfork_return(int pid);   /* does not return */
void __px_vfork_exit(int code);    /* does not return */
void __px_vfork_exit_status(int wstatus);   /* the same with a raw wait status */
/* Ends the process as if killed by signal sig (waitpid in the parent sees
 * WIFSIGNALED); in a vfork-style child, returns to the parent instead.
 * The libc layer calls it for a signal's default action. */
_Noreturn void __px_exit_signal(int sig);

/* The program's command-line quoting (MS rules) of argv into a malloc'd
 * UTF-16 command line. */
px_wchar *__px_build_cmdline(char *const *argv);
/* Finds an executable: path with '/' or '\\' is used as is (with ".exe"
 * appended when that exists and path does not); otherwise searched in PATH
 * when search != 0. Returns malloc'd Windows path or NULL (errno ENOENT). */
px_wchar *__px_find_program(const char *file, int search);

/* Starts cmd in the shell (sh from PATH, else cmd.exe) with the fds of view
 * v; returns 0 with the pid and process handle (not registered as a child),
 * or an errno value. */
int __px_shell_spawn(const char *cmd, px_fdview *v, int *pid, HANDLE *h);

/* ---- startup (core_crt0.c) ---- */
void __px_init(void);          /* fd table, environment, console; idempotent */
extern int __px_argc;
extern char **__px_argv;

/* ---- time (core_time.c) ---- */
/* FILETIME (100 ns since 1601) <-> Unix seconds/nanoseconds */
void __px_filetime_to_ts(const FILETIME *ft, long *sec, long *nsec);
void __px_ts_to_filetime(long sec, long nsec, FILETIME *ft);

/* ---- W2b sig ---- (sig_*.c) */
/* An event signalled while a signal deliverable to the calling thread is
 * pending. Every blocking wait in the layer includes it. */
HANDLE __px_sig_event(void);
/* Runs the handlers of pending, unblocked signals on the calling thread.
 * 0: none ran; 1: all that ran had SA_RESTART; 2: one had not (fail EINTR). */
int __px_sig_check(void);
/* The calling thread wrote to a broken pipe or socket: raise SIGPIPE. The
 * caller then fails with EPIPE. */
void __px_sigpipe(void);
/* The engine of kill(pid, sig); 0 or -1 with errno. */
int __px_sig_post(int pid, int sig);
/* Asynchronous delivery (a handler run on a thread interrupted in user code)
 * never interrupts a thread whose counter is nonzero. Layer code that holds a
 * lock a handler might need, or is in the middle of the signal code, keeps
 * it raised; every SRW lock taken through the macros below does. A blocking
 * wait loop (wait on __px_sig_event(), then __px_sig_check()) raises it for
 * its whole duration too, so the signal is run by its __px_sig_check (and
 * the call can fail with EINTR) instead of asynchronously in between. */
extern _Thread_local volatile int __px_sig_nointr;
#define AcquireSRWLockExclusive(l) (__px_sig_nointr++, (AcquireSRWLockExclusive)(l))
#define AcquireSRWLockShared(l) (__px_sig_nointr++, (AcquireSRWLockShared)(l))
#define ReleaseSRWLockExclusive(l) ((ReleaseSRWLockExclusive)(l), __px_sig_nointr--)
#define ReleaseSRWLockShared(l) ((ReleaseSRWLockShared)(l), __px_sig_nointr--)
/* Startup (core_crt0.c): this thread's record, the mailbox, console events. */
void __px_sig_init(void);
/* spawn_core: the child was created suspended; prepares its signal state
 * (process group, inherited mask and ignored signals; attr is the
 * posix_spawnattr_t or NULL). The caller resumes it afterwards. */
void __px_sig_spawned(int pid, HANDLE hproc, const void *attr);
DWORD ResumeThread(HANDLE);
/* Nonzero once a signal handler (not SIG_DFL/SIG_IGN) has been installed. */
int __px_sig_handlers_installed(void);
/* A child was registered (core_proc.c): the signal thread watches it. */
void __px_sig_wake(void);
/* fork (core_fork.c): 1 when the vfork-style child starts (save the signal
 * dispositions, mask, process group), 0 when it returns (restore them). */
void __px_sig_vfork(int enter);
/* Waits until pipe h has data (returns the number of bytes available), is
 * broken (0), or a handler without SA_RESTART ran (-1, errno EINTR). */
long __px_sig_pipe_wait(HANDLE h);

/* ---- W2b net ---- (net_*.c) */
/* AF_UNIX connect hook (for the built-in X server): called first by
 * connect(); an fd >= 0 is a connected socket that replaces the connecting
 * one; -1 with errno ENOENT means "not mine". */
typedef int (*px_unix_connect_hook)(const char *path, int abstract_ns);
void __px_unix_set_connect_hook(px_unix_connect_hook h);
/* Nonzero if the file at wpath is the file behind an emulated AF_UNIX socket
 * (net_unixfile.c); stat() reports such files as S_IFSOCK. */
int __px_is_unix_socket_file(const px_wchar *wpath);
/* ops->ioctl convention: errno == ENOSYS after a -1 return means "not handled
 * here", and the generic ioctl code goes on. */

/* ---- W2b tty ---- (tty_*.c) */
/* Descriptions of pty slaves: kind PX_FD_OTHER, ops = this, priv = a pty
 * object whose first member is the HPCON (tty_pty.c). */
extern const px_fdops __px_pty_slave_ops;
/* Puts the console modes back as they were at startup (idempotent). Called
 * from an atexit handler; the signal layer's default-action exit calls it too. */
void __px_tty_restore(void);
/* A console description was created (fd table): installs the input ops and
 * switches the output to VT processing. */
void __px_tty_console_new(px_file *f);
/* 0: not a terminal; 1: console; 2: pty master; 3: pty slave. */
int __px_tty_kind(px_file *f);
/* Terminal name of f ("/dev/tty", "/dev/pts/N", "/dev/ptmx"); 0 or an errno. */
int __px_tty_name(px_file *f, char *buf, size_t len);
/* Console read (canonical or raw, per the termios state). */
long __px_tty_console_read(px_file *f, void *buf, size_t n);
/* Terminal ioctls (TC*, TIOC*, FIONREAD on terminals). -2: not a terminal
 * request (caller goes on); else the ioctl's result (errno set when -1). */
int __px_tty_ioctl(px_file *f, unsigned long req, void *arg);
/* Spawn support: if fd 0, 1 or 2 of v is a pty slave, returns 1 and sets
 * *hpc_out to its HPCON (the child gets it as PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
 * and no standard handles); else 0. */
int __px_pty_attach(px_fdview *v, void **hpc_out);
/* The child started with __px_pty_attach has process handle hproc (the pty
 * keeps a duplicate to detect hang-up). */
void __px_pty_child_started(px_fdview *v, HANDLE hproc);
/* open("/dev/ptmx") and open("/dev/pts/N"): a new fd, -1 with errno, or -2
 * when path is not a pty path. */
int __px_pty_open(const char *path, int flags);
#define PX_PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016

/* ---- misc ---- */
/* Lock for spawning (handles made inheritable for a moment). */
void __px_spawn_lock(void);
void __px_spawn_unlock(void);

#endif
