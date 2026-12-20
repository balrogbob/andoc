/* core_proc.c - processes (being written): _exit, getpid. */
#include <stdlib.h>
#include <unistd.h>
#include "px_internal.h"

_Noreturn void _exit(int status) {
  ExitProcess((UINT)status & 0xff);
  for (;;)
    ;
}

_Noreturn void _Exit(int status) {
  _exit(status);
}

pid_t getpid(void) {
  return (pid_t)GetCurrentProcessId();
}
