/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_errno.c - errno, strerror, strsignal, assert. */
#define _GNU_SOURCE 1
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include "libc_internal.h"

static _Thread_local int px_errno;
int *__errno_location(void) { return &px_errno; }

char *program_invocation_name = (char *)"";
char *program_invocation_short_name = (char *)"";

static const char *const errtab[] = {
  "Success", "Operation not permitted", "No such file or directory", "No such process",
  "Interrupted system call", "Input/output error", "No such device or address",
  "Argument list too long", "Exec format error", "Bad file descriptor", "No child processes",
  "Resource temporarily unavailable", "Cannot allocate memory", "Permission denied", "Bad address",
  "Block device required", "Device or resource busy", "File exists", "Invalid cross-device link",
  "No such device", "Not a directory", "Is a directory", "Invalid argument",
  "Too many open files in system", "Too many open files", "Inappropriate ioctl for device",
  "Text file busy", "File too large", "No space left on device", "Illegal seek",
  "Read-only file system", "Too many links", "Broken pipe", "Numerical argument out of domain",
  "Numerical result out of range", "Resource deadlock avoided", "File name too long",
  "No locks available", "Function not implemented", "Directory not empty",
  "Too many levels of symbolic links", 0, "No message of desired type", "Identifier removed",
  "Channel number out of range", "Level 2 not synchronized", "Level 3 halted", "Level 3 reset",
  "Link number out of range", "Protocol driver not attached", "No CSI structure available",
  "Level 2 halted", "Invalid exchange", "Invalid request descriptor", "Exchange full", "No anode",
  "Invalid request code", "Invalid slot", 0, "Bad font file format", "Device not a stream",
  "No data available", "Timer expired", "Out of streams resources", "Machine is not on the network",
  "Package not installed", "Object is remote", "Link has been severed", "Advertise error",
  "Srmount error", "Communication error on send", "Protocol error", "Multihop attempted",
  "RFS specific error", "Bad message", "Value too large for defined data type",
  "Name not unique on network", "File descriptor in bad state", "Remote address changed",
  "Can not access a needed shared library", "Accessing a corrupted shared library",
  ".lib section in a.out corrupted", "Attempting to link in too many shared libraries",
  "Cannot exec a shared library directly", "Invalid or incomplete multibyte or wide character",
  "Interrupted system call should be restarted", "Streams pipe error", "Too many users",
  "Socket operation on non-socket", "Destination address required", "Message too long",
  "Protocol wrong type for socket", "Protocol not available", "Protocol not supported",
  "Socket type not supported", "Operation not supported", "Protocol family not supported",
  "Address family not supported by protocol", "Address already in use",
  "Cannot assign requested address", "Network is down", "Network is unreachable",
  "Network dropped connection on reset", "Software caused connection abort",
  "Connection reset by peer", "No buffer space available",
  "Transport endpoint is already connected", "Transport endpoint is not connected",
  "Cannot send after transport endpoint shutdown", "Too many references: cannot splice",
  "Connection timed out", "Connection refused", "Host is down", "No route to host",
  "Operation already in progress", "Operation now in progress", "Stale file handle",
  "Structure needs cleaning", "Not a XENIX named type file", "No XENIX semaphores available",
  "Is a named type file", "Remote I/O error", "Disk quota exceeded", "No medium found",
  "Wrong medium type", "Operation canceled", "Required key not available", "Key has expired",
  "Key has been revoked", "Key was rejected by service", "Owner died", "State not recoverable",
  "Operation not possible due to RF-kill", "Memory page has hardware error",
};

static _Thread_local char unk[32];

static void fmt_unknown(char *buf, const char *what, int n) {
  /* "<what> <n>" without stdio */
  char tmp[16];
  int i = 0;
  unsigned u = n < 0 ? 0u - (unsigned)n : (unsigned)n;
  do tmp[i++] = (char)('0' + u % 10), u /= 10; while (u);
  size_t k = strlen(what);
  memcpy(buf, what, k);
  if (n < 0) buf[k++] = '-';
  while (i) buf[k++] = tmp[--i];
  buf[k] = 0;
}

char *strerror(int e) {
  if (e >= 0 && (size_t)e < PX_ARRAY_LEN(errtab) && errtab[e]) return (char *)errtab[e];
  fmt_unknown(unk, "Unknown error ", e);
  return unk;
}

char *strerror_r(int e, char *buf, size_t n) {
  if (e >= 0 && (size_t)e < PX_ARRAY_LEN(errtab) && errtab[e]) return (char *)errtab[e];
  char tmp[32];
  fmt_unknown(tmp, "Unknown error ", e);
  if (n) {
    strncpy(buf, tmp, n);
    buf[n - 1] = 0;
  }
  return buf;
}

int __xpg_strerror_r(int e, char *buf, size_t n) {
  const char *s = NULL;
  char tmp[32];
  int rc = 0;
  if (e >= 0 && (size_t)e < PX_ARRAY_LEN(errtab) && errtab[e]) s = errtab[e];
  else {
    fmt_unknown(tmp, "Unknown error ", e);
    s = tmp;
    rc = EINVAL;
  }
  size_t k = strlen(s);
  if (k >= n) {
    if (n) {
      memcpy(buf, s, n - 1);
      buf[n - 1] = 0;
    }
    return ERANGE;
  }
  memcpy(buf, s, k + 1);
  return rc;
}

static const char *const sigtab[] = {
  0, "Hangup", "Interrupt", "Quit", "Illegal instruction", "Trace/breakpoint trap", "Aborted",
  "Bus error", "Floating point exception", "Killed", "User defined signal 1",
  "Segmentation fault", "User defined signal 2", "Broken pipe", "Alarm clock", "Terminated",
  "Stack fault", "Child exited", "Continued", "Stopped (signal)", "Stopped",
  "Stopped (tty input)", "Stopped (tty output)", "Urgent I/O condition", "CPU time limit exceeded",
  "File size limit exceeded", "Virtual timer expired", "Profiling timer expired", "Window changed",
  "I/O possible", "Power failure", "Bad system call",
};
const char *const sys_siglist[65] = {
  0, "Hangup", "Interrupt", "Quit", "Illegal instruction", "Trace/breakpoint trap", "Aborted",
  "Bus error", "Floating point exception", "Killed", "User defined signal 1",
  "Segmentation fault", "User defined signal 2", "Broken pipe", "Alarm clock", "Terminated",
  "Stack fault", "Child exited", "Continued", "Stopped (signal)", "Stopped",
  "Stopped (tty input)", "Stopped (tty output)", "Urgent I/O condition", "CPU time limit exceeded",
  "File size limit exceeded", "Virtual timer expired", "Profiling timer expired", "Window changed",
  "I/O possible", "Power failure", "Bad system call",
};

char *strsignal(int sig) {
  if (sig > 0 && (size_t)sig < PX_ARRAY_LEN(sigtab) && sigtab[sig]) return (char *)sigtab[sig];
  if (sig >= SIGRTMIN && sig <= SIGRTMAX) {
    fmt_unknown(unk, "Real-time signal ", sig - SIGRTMIN);
    return unk;
  }
  fmt_unknown(unk, "Unknown signal ", sig);
  return unk;
}

void __assert_fail(const char *expr, const char *file, unsigned int line, const char *func) {
  fflush(stdout);
  fprintf(stderr, "%s: %s:%u: %s: Assertion `%s' failed.\n",
          program_invocation_short_name[0] ? program_invocation_short_name : "a.out", file, line,
          func ? func : "?", expr);
  fflush(stderr);
  abort();
}

void __assert(const char *expr, const char *file, int line) {
  __assert_fail(expr, file, (unsigned)line, "?");
}
