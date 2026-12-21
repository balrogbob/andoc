/* forkpty (a macro over the vfork-style fork) and login_tty: the child
 * starts with the slave as stdio, execs a program, and the parent gets its
 * exit status and the master. Runs under Wine too (no output is needed). */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pty.h>
#include <sys/wait.h>
#include <unistd.h>
#include "px_check.h"

int main(void) {
  int m = -1;
  char name[64];
  struct winsize ws = {20, 70, 0, 0};
  pid_t pid = forkpty(&m, name, NULL, &ws);
  if (pid == 0) {
    /* the child: stdio is the slave */
    int tty = isatty(0) && isatty(1) && isatty(2);
    execl("./tty_exit.exe", "tty_exit", tty ? "6" : "9", (char *)NULL);
    _exit(127);
  }
  if (pid < 0 && (errno == ENOSYS || errno == ENOENT)) {
    printf("SKIP: no pseudoconsole support (errno %d)\n", errno);
    return 0;
  }
  CHECK(pid > 0, "forkpty");
  CHECK(m >= 0 && !strncmp(name, "/dev/pts/", 9), "master and name");
  struct winsize w2;
  CHECK(ioctl(m, TIOCGWINSZ, &w2) == 0 && w2.ws_col == 70 && w2.ws_row == 20, "window size");
  int st = 0;
  CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 6, "child saw a tty on 0,1,2");
  CHECK(fcntl(m, F_GETFD) >= 0, "master still open in the parent");
  /* the slave fd of forkpty is closed in the parent: only the master is left */
  int fds_open = 0;
  for (int fd = 3; fd < 20; fd++)
    if (fcntl(fd, F_GETFD) >= 0)
      fds_open++;
  CHECK(fds_open == 1, "no stray fds");
  close(m);

  /* login_tty on a non-terminal fails */
  int p[2];
  CHECK(pipe(p) == 0, "pipe");
  errno = 0;
  CHECK(login_tty(p[0]) < 0 && errno == ENOTTY, "login_tty(pipe)");
  DONE();
}
