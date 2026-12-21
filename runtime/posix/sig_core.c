/*
 * sig_core.c - signal delivery interface for the rest of the POSIX layer.
 *
 * Placeholder for layer W2b: no asynchronous or cross-process delivery yet.
 * __px_sig_event returns an event that is never signalled, __px_sig_check
 * runs nothing, __px_sigpipe raises SIGPIPE in-process and __px_sig_post
 * handles the own process with raise() and other processes as kill() did.
 */
#include <signal.h>
#include <errno.h>
#include "px_internal.h"

static HANDLE sig_event;

HANDLE __px_sig_event(void) {
  if (!sig_event) {
    HANDLE h = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE none = NULL;
    if (!__atomic_compare_exchange_n(&sig_event, &none, h, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      CloseHandle(h);
  }
  return sig_event;
}

int __px_sig_check(void) { return 0; }

void __px_sigpipe(void) { raise(SIGPIPE); }

int __px_sig_post(int pid, int sig) {
  if (pid == (int)GetCurrentProcessId())
    return sig ? raise(sig) : 0;
  return kill(pid, sig);
}

/* Placeholders owned by the net and tty parts; they move to net_*.c and
 * tty_*.c when those exist. */
const px_fdops __px_pty_slave_ops;
static px_unix_connect_hook unix_hook;
void __px_unix_set_connect_hook(px_unix_connect_hook h) { unix_hook = h; }
