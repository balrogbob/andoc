/* A program is started with the slave as its standard fds (the pseudoconsole
 * is attached to it); when it has exited and the slave is closed here, the
 * master hangs up: reads fail with EIO. Needs no terminal output from the
 * child, so it also runs under Wine. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pty.h>
#if __has_include(<poll.h>)
#include <poll.h>
#define HAVE_POLL 1
#endif
#include <spawn.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

extern char **environ;

int main(void) {
  int m, s;
  if (openpty(&m, &s, NULL, NULL, NULL) < 0) {
    printf("SKIP: no pseudoconsole support (errno %d)\n", errno);
    return 0;
  }
  fcntl(m, F_SETFL, fcntl(m, F_GETFL) | O_NONBLOCK);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  for (int i = 0; i < 3; i++)
    posix_spawn_file_actions_adddup2(&fa, s, i);
  char *argv[] = {"tty_exit", "5", NULL};
  pid_t pid;
  CHECK(posix_spawn(&pid, "./tty_exit.exe", &fa, NULL, argv, environ) == 0, "spawn");
  int st = 0;
  CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 5, "exit status");
  /* the slave is still open here: no hang-up yet */
  char buf[1024];
  for (int i = 0; i < 20; i++) {
    ssize_t k = read(m, buf, sizeof buf);
    if (k < 0 && errno != EAGAIN)
      break;
    usleep(10000);
  }
  errno = 0;
  ssize_t k = read(m, buf, sizeof buf);
  CHECK(k >= 0 || errno == EAGAIN, "no hang-up while the slave is open");
  close(s);
  int hup = 0;
  for (int i = 0; i < 200 && !hup; i++) {
    k = read(m, buf, sizeof buf);
    if (k < 0 && errno == EIO)
      hup = 1;
    else
      usleep(10000);
  }
  CHECK(hup, "EIO after the slave closed and the child exited");
#ifdef HAVE_POLL
  struct pollfd pf = {m, POLLIN | POLLOUT, 0};
  CHECK(poll(&pf, 1, 1000) == 1 && (pf.revents & POLLHUP) && (pf.revents & POLLOUT), "poll: POLLHUP|POLLOUT");
#endif
  close(m);
  DONE();
}
