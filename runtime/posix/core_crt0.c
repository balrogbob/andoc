/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_crt0.c - program startup for the POSIX layer (x86_64-windows-posix).
 *
 * mainCRTStartup (console and -mwindows programs alike):
 *   - initialises the fd table (inherited fds, then the standard handles),
 *     the UTF-8 environment and the console code pages (UTF-8);
 *   - builds argv as UTF-8 from GetCommandLineW with the Windows splitting
 *     rules (backslashes before a quote, "" inside quotes);
 *   - registers the .fini_array walk with atexit, so it runs after every
 *     handler registered later, then runs .init_array;
 *   - sets program_invocation_name and program_invocation_short_name;
 *   - exit(main(argc, argv, environ)).
 * The linker defines __init_array_start/_end and __fini_array_start/_end. */
#include <errno.h>
extern char *program_invocation_name, *program_invocation_short_name;   /* libc_errno.c */
#include <stdlib.h>
#include <string.h>
#include "px_internal.h"

extern int main(int argc, char **argv, char **envp);

typedef void (*px_fn)(void);
extern px_fn __init_array_start[];
extern px_fn __init_array_end[];
extern px_fn __fini_array_start[];
extern px_fn __fini_array_end[];

int __px_argc;
char **__px_argv;

static void run_fini_array(void) {
  px_fn *f = __fini_array_end;
  while (f > __fini_array_start) {
    f--;
    (*f)();
  }
}

/* Splits a command line (UTF-16) into UTF-8 argv, with the rules of the
 * Microsoft C runtime: whitespace separates arguments; "..." groups; 2n
 * backslashes before a quote give n backslashes and the quote is special;
 * 2n+1 give n backslashes and a literal quote; "" inside quotes is a literal
 * quote. The program name (argv[0]) ends at the first whitespace outside
 * quotes and takes backslashes literally. */
static char **split_cmdline(const px_wchar *cl, int *argc_out) {
  size_t len = cl ? __px_wlen(cl) : 0;
  px_wchar *buf = malloc((len + 1) * sizeof(px_wchar));
  char **argv = malloc((len / 2 + 2) * sizeof(char *));
  if (!buf || !argv) {
    *argc_out = 0;
    return argv;
  }
  int argc = 0;
  const px_wchar *p = cl ? cl : u"";
  /* argv[0] */
  {
    size_t o = 0;
    int inq = 0;
    while (*p && (inq || (*p != ' ' && *p != '\t'))) {
      if (*p == '"')
        inq = !inq;
      else
        buf[o++] = *p;
      p++;
    }
    buf[o] = 0;
    argv[argc++] = __px_wn_to_utf8(buf, o, NULL);
  }
  for (;;) {
    while (*p == ' ' || *p == '\t')
      p++;
    if (!*p)
      break;
    size_t o = 0;
    int inq = 0;
    while (*p) {
      if (!inq && (*p == ' ' || *p == '\t'))
        break;
      if (*p == '\\') {
        size_t nb = 0;
        while (*p == '\\') {
          nb++;
          p++;
        }
        if (*p == '"') {
          for (size_t i = 0; i < nb / 2; i++)
            buf[o++] = '\\';
          if (nb & 1) {
            buf[o++] = '"';
            p++;
          }
        } else {
          for (size_t i = 0; i < nb; i++)
            buf[o++] = '\\';
        }
        continue;
      }
      if (*p == '"') {
        if (inq && p[1] == '"') {
          buf[o++] = '"';
          p += 2;
          continue;
        }
        inq = !inq;
        p++;
        continue;
      }
      buf[o++] = *p++;
    }
    argv[argc++] = __px_wn_to_utf8(buf, o, NULL);
  }
  argv[argc] = NULL;
  free(buf);
  *argc_out = argc;
  return argv;
}

static INIT_ONCE init_once;

static BOOL init_fn(PINIT_ONCE o, PVOID p, PVOID *c) {
  (void)o;
  (void)p;
  (void)c;
  __px_fd_init();
  __px_env_init();
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
  __px_sig_init();   /* W2b sig: main thread record, mailbox, console events */
  __px_argv = split_cmdline(GetCommandLineW(), &__px_argc);
  if (__px_argc > 0 && __px_argv[0]) {
    char *name = __px_argv[0], *base = name;
    for (char *q = name; *q; q++)
      if (*q == '/' || *q == '\\')
        base = q + 1;
    program_invocation_name = name;
    program_invocation_short_name = base;
  }
  return TRUE;
}

void __px_init(void) {
  InitOnceExecuteOnce(&init_once, init_fn, NULL, NULL);
}

void mainCRTStartup(void) {
  __px_init();
  atexit(run_fini_array);
  for (px_fn *f = __init_array_start; f < __init_array_end; f++)
    (*f)();
  exit(main(__px_argc, __px_argv, environ));
}
