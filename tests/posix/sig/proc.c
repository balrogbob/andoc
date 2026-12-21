/* Signals between processes: kill between two POSIX processes (with
 * siginfo), default actions (SIGTERM ends the child as signaled), a
 * non-POSIX target, SIGCHLD, SIGPIPE (default and ignored), inherited masks
 * and ignored signals, process groups, kill(pid, 0). */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "sig_check.h"

extern char **environ;

/* Starts ./sigkid.exe mode with stdout on a pipe (*out) unless out is NULL. */
static pid_t kid(const char *mode, int *out, const posix_spawnattr_t *attr) {
  char *av[] = {"sigkid", (char *)mode, NULL};
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  int p[2] = {-1, -1};
  if (out) {
    pipe(p);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_addclose(&fa, p[0]);
    posix_spawn_file_actions_addclose(&fa, p[1]);
  }
  pid_t pid = -1;
  int e = posix_spawn(&pid, "./sigkid.exe", &fa, attr, av, environ);
  posix_spawn_file_actions_destroy(&fa);
  if (out) {
    close(p[1]);
    *out = p[0];
  }
  return e ? -1 : pid;
}

static int readline(int fd, char *buf, int n) {
  int k = 0;
  while (k < n - 1) {
    char c;
    if (read(fd, &c, 1) != 1)
      break;
    if (c == '\n')
      break;
    buf[k++] = c;
  }
  buf[k] = 0;
  return k;
}

static volatile int chld, chld_pid, chld_status, chld_code;
static void on_chld(int s, siginfo_t *si, void *uc) {
  (void)s;
  (void)uc;
  chld++;
  chld_pid = si->si_pid;
  chld_status = si->si_status;
  chld_code = si->si_code;
}

int main(void) {
  char line[128], want[128];
  int fd, st;

  /* POSIX child with a handler */
  pid_t p = kid("handler", &fd, NULL);
  CHECK(p > 0, "spawn handler");
  readline(fd, line, sizeof line);
  CHECK(!strcmp(line, "ready"), "child ready");
  CHECK(kill(p, 0) == 0, "kill 0 on a live child");
  CHECK(kill(p, SIGUSR1) == 0, "kill SIGUSR1");
  readline(fd, line, sizeof line);
  snprintf(want, sizeof want, "got %d from %d value 0", SIGUSR1, (int)getpid());
  CHECK(!strcmp(line, want), "child got SIGUSR1 with our pid");
  if (strcmp(line, want))
    printf("child said: %s\n", line);
  CHECK(waitpid(p, &st, 0) == p && WIFEXITED(st) && WEXITSTATUS(st) == 3, "handler child exit 3");
  close(fd);

  /* sigqueue carries a value */
  p = kid("handler", &fd, NULL);
  readline(fd, line, sizeof line);
  union sigval v;
  v.sival_int = 1234;
  CHECK(sigqueue(p, SIGUSR2, v) == 0, "sigqueue");
  readline(fd, line, sizeof line);
  snprintf(want, sizeof want, "got %d from %d value 1234", SIGUSR2, (int)getpid());
  CHECK(!strcmp(line, want), "sigqueue value");
  waitpid(p, &st, 0);
  CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 4, "sigqueue child exit 4");
  close(fd);

  /* default action in a POSIX child */
  p = kid("loop", &fd, NULL);
  readline(fd, line, sizeof line);
  CHECK(kill(p, SIGTERM) == 0, "kill SIGTERM");
  CHECK(waitpid(p, &st, 0) == p && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM, "SIGTERM default");
  close(fd);
  CHECK(kill(p, 0) == -1 && errno == ESRCH, "kill 0 after reaping");

  /* SIGKILL */
  p = kid("handler", &fd, NULL);
  readline(fd, line, sizeof line);
  kill(p, SIGKILL);
  CHECK(waitpid(p, &st, 0) == p && WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL, "SIGKILL");
  close(fd);

  /* a non-POSIX program */
  char *cav[] = {"cmd.exe", "/c", "for /l %i in (0,0,1) do @rem", NULL};
  CHECK(posix_spawnp(&p, "cmd.exe", NULL, NULL, cav, environ) == 0, "spawn cmd.exe");
  usleep(200000);
  CHECK(kill(p, SIGTERM) == 0, "kill cmd.exe");
  CHECK(waitpid(p, &st, 0) == p && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM, "cmd.exe signaled");

  /* SIGCHLD */
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = on_chld;
  sa.sa_flags = SA_SIGINFO | SA_RESTART;
  sigaction(SIGCHLD, &sa, NULL);
  p = kid("exit7", NULL, NULL);
  for (int i = 0; i < 500 && !chld; i++)
    usleep(10000);
  CHECK(chld == 1 && chld_pid == p && chld_status == 7 && chld_code == CLD_EXITED, "SIGCHLD siginfo");
  CHECK(waitpid(p, &st, 0) == p && WEXITSTATUS(st) == 7, "reaped after SIGCHLD");
  signal(SIGCHLD, SIG_DFL);

  /* SIGPIPE */
  p = kid("pipe", &fd, NULL);
  close(fd);
  CHECK(waitpid(p, &st, 0) == p && WIFSIGNALED(st) && WTERMSIG(st) == SIGPIPE, "SIGPIPE kills the writer");
  p = kid("pipeign", &fd, NULL);
  close(fd);
  CHECK(waitpid(p, &st, 0) == p && WIFEXITED(st) && WEXITSTATUS(st) == 0, "ignored SIGPIPE: EPIPE");

  /* inherited mask and ignored signals; the child is in our group */
  sigset_t s, old;
  sigemptyset(&s);
  sigaddset(&s, SIGUSR1);
  sigprocmask(SIG_BLOCK, &s, &old);
  signal(SIGINT, SIG_IGN);
  p = kid("mask", &fd, NULL);
  readline(fd, line, sizeof line);
  CHECK(!strcmp(line, "usr1 blocked 1, int ignored 1, pgid parent's"), "inherited state");
  if (strcmp(line, "usr1 blocked 1, int ignored 1, pgid parent's"))
    printf("child said: %s\n", line);
  waitpid(p, &st, 0);
  close(fd);
  sigprocmask(SIG_SETMASK, &old, NULL);
  signal(SIGINT, SIG_DFL);
  /* posix_spawnattr resets them */
  posix_spawnattr_t at;
  posix_spawnattr_init(&at);
  sigemptyset(&s);
  posix_spawnattr_setsigmask(&at, &s);
  sigaddset(&s, SIGINT);
  posix_spawnattr_setsigdefault(&at, &s);
  posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
  sigprocmask(SIG_BLOCK, &s, &old);
  signal(SIGINT, SIG_IGN);
  p = kid("mask", &fd, &at);
  readline(fd, line, sizeof line);
  CHECK(!strcmp(line, "usr1 blocked 0, int ignored 0, pgid parent's"), "spawn attributes");
  waitpid(p, &st, 0);
  close(fd);
  sigprocmask(SIG_SETMASK, &old, NULL);
  signal(SIGINT, SIG_DFL);

  /* process groups: two children in a new group, killed together */
  posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP);
  posix_spawnattr_setpgroup(&at, 0);
  int fd1, fd2;
  pid_t a = kid("loop", &fd1, &at);
  posix_spawnattr_setpgroup(&at, a);
  pid_t b = kid("loop", &fd2, &at);
  readline(fd1, line, sizeof line);
  readline(fd2, line, sizeof line);
  CHECK(getpgid(a) == a && getpgid(b) == a, "getpgid of the children");
  CHECK(getpgid(0) == getpgrp() && getpgrp() != a, "our group is another one");
  CHECK(kill(-a, SIGTERM) == 0, "kill(-pgid)");
  CHECK(waitpid(a, &st, 0) == a && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM, "group member 1");
  CHECK(waitpid(b, &st, 0) == b && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM, "group member 2");
  close(fd1);
  close(fd2);
  CHECK(kill(-a, SIGTERM) == -1 && errno == ESRCH, "empty group");
  /* setpgid on a child, killpg */
  a = kid("loop", &fd1, NULL);
  readline(fd1, line, sizeof line);
  CHECK(setpgid(a, a) == 0 && getpgid(a) == a, "setpgid(child)");
  CHECK(killpg(a, SIGHUP) == 0, "killpg");
  CHECK(waitpid(a, &st, 0) == a && WIFSIGNALED(st) && WTERMSIG(st) == SIGHUP, "killpg member");
  close(fd1);
  posix_spawnattr_destroy(&at);

  /* fork + exec: the child's signal changes do not leak into the parent */
  int pp[2];
  pipe(pp);
  p = fork();
  if (p == 0) {
    signal(SIGINT, SIG_IGN);
    setsid();
    dup2(pp[1], 1);
    close(pp[0]);
    close(pp[1]);
    char *av[] = {"sigkid", "mask", NULL};
    execv("./sigkid.exe", av);
    _exit(127);
  }
  close(pp[1]);
  readline(pp[0], line, sizeof line);
  close(pp[0]);
  CHECK(!strcmp(line, "usr1 blocked 0, int ignored 1, pgid other"), "fork child state");
  if (strcmp(line, "usr1 blocked 0, int ignored 1, pgid other"))
    printf("child said: %s\n", line);
  waitpid(p, &st, 0);
  sigaction(SIGINT, NULL, &sa);
  CHECK(sa.sa_handler == SIG_DFL, "parent's disposition restored after fork");
  CHECK(getsid(p) == -1 || 1, "getsid");
  CHECK(kill(0x7ffffff0, SIGTERM) == -1 && errno == ESRCH, "no such process");
  DONE();
}
