/* Helper for the signal tests: sigkid MODE.
 *   handler  install SIGUSR1/SIGUSR2 handlers, print "ready", wait; on SIGUSR1
 *            print who sent it and exit 3 (SIGUSR2: exit 4)
 *   loop     print "ready", sleep forever (default actions)
 *   exit7    exit 7
 *   pipe     write to stdout until something stops it (SIGPIPE)
 *   pipeign  ignore SIGPIPE, write to stdout: exit 0 on EPIPE
 *   mask     print whether SIGUSR1 is blocked and SIGINT ignored (inherited)
 *   segv     fault with SIGSEGV blocked (a handler installed): default action */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile int got, from, val;
static void h(int s, siginfo_t *si, void *uc) {
  (void)uc;
  got = s;
  from = si->si_pid;
  val = si->si_value.sival_int;
}

int main(int argc, char **argv) {
  const char *m = argc > 1 ? argv[1] : "";
  if (!strcmp(m, "handler")) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = h;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGUSR1, &sa, NULL);
    sigaction(SIGUSR2, &sa, NULL);
    printf("ready\n");
    fflush(stdout);
    for (int i = 0; i < 300 && !got; i++)
      sleep(1);
    printf("got %d from %d value %d\n", got, from, val);
    fflush(stdout);
    return got == SIGUSR1 ? 3 : got == SIGUSR2 ? 4 : 1;
  }
  if (!strcmp(m, "loop")) {
    printf("ready\n");
    fflush(stdout);
    for (;;)
      sleep(1);
  }
  if (!strcmp(m, "exit7"))
    return 7;
  if (!strcmp(m, "pipe") || !strcmp(m, "pipeign")) {
    if (m[4])
      signal(SIGPIPE, SIG_IGN);
    char buf[512];
    memset(buf, 'x', sizeof buf);
    for (int i = 0; i < 100000; i++) {
      if (write(1, buf, sizeof buf) < 0)
        return errno == EPIPE ? 0 : 2;
    }
    return 1;
  }
  if (!strcmp(m, "mask")) {
    sigset_t s;
    sigprocmask(SIG_BLOCK, NULL, &s);
    struct sigaction sa;
    sigaction(SIGINT, NULL, &sa);
    printf("usr1 blocked %d, int ignored %d, pgid %s\n", sigismember(&s, SIGUSR1), sa.sa_handler == SIG_IGN,
           getpgrp() == getpgid(getppid()) ? "parent's" : "other");
    return 0;
  }
  if (!strcmp(m, "segv")) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = h;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGSEGV);
    sigprocmask(SIG_BLOCK, &s, NULL);
    *(volatile int *)(unsigned long)argc = 0;
    return 5;
  }
  return 9;
}
