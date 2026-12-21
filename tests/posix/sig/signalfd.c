/* signalfd: read gives signalfd_siginfo records of blocked pending signals,
 * O_NONBLOCK gives EAGAIN, poll wakes up when one arrives from another
 * thread, SIGCHLD through a signalfd carries the exit status. */
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <unistd.h>
#include "sig_check.h"

extern char **environ;

static void *later(void *arg) {
  (void)arg;
  usleep(100000);
  union sigval v;
  v.sival_int = 99;
  sigqueue(getpid(), SIGRTMIN, v);
  return NULL;
}

int main(void) {
  printf("size %zu\n", sizeof(struct signalfd_siginfo));
  CHECK(sizeof(struct signalfd_siginfo) == 128, "struct size");
  sigset_t m;
  sigemptyset(&m);
  sigaddset(&m, SIGUSR1);
  sigaddset(&m, SIGRTMIN);
  sigaddset(&m, SIGCHLD);
  sigprocmask(SIG_BLOCK, &m, NULL);
  int fd = signalfd(-1, &m, SFD_NONBLOCK | SFD_CLOEXEC);
  CHECK(fd >= 0, "signalfd");
  struct signalfd_siginfo si[4];
  CHECK(read(fd, si, sizeof si) == -1 && errno == EAGAIN, "EAGAIN when nothing is pending");
  CHECK(read(fd, si, 10) == -1 && errno == EINVAL, "short buffer");
  struct pollfd p = {fd, POLLIN, 0};
  CHECK(poll(&p, 1, 0) == 0, "not ready");
  raise(SIGUSR1);
  CHECK(poll(&p, 1, 0) == 1 && (p.revents & POLLIN), "ready after raise");
  long n = read(fd, si, sizeof si);
  CHECK(n == 128 && si[0].ssi_signo == SIGUSR1 && si[0].ssi_pid == (unsigned)getpid() &&
        si[0].ssi_code == SI_TKILL, "read SIGUSR1");
  CHECK(poll(&p, 1, 0) == 0, "consumed");

  pthread_t th;
  pthread_create(&th, NULL, later, NULL);
  p.revents = 0;
  int r = poll(&p, 1, 5000);
  CHECK(r == 1 && (p.revents & POLLIN), "poll woken by a signal from another thread");
  n = read(fd, si, sizeof si);
  CHECK(n == 128 && si[0].ssi_signo == (unsigned)SIGRTMIN && si[0].ssi_int == 99 && si[0].ssi_code == SI_QUEUE,
        "sigqueue value through signalfd");
  pthread_join(th, NULL);

  /* blocking read, SIGCHLD */
  char *av[] = {"sigkid", "exit7", NULL};
  pid_t pid;
  posix_spawn(&pid, "./sigkid.exe", NULL, NULL, av, environ);
  int fd2 = signalfd(-1, &m, 0);
  n = read(fd2, si, sizeof si);
  CHECK(n == 128 && si[0].ssi_signo == SIGCHLD && si[0].ssi_pid == (unsigned)pid && si[0].ssi_status == 7 &&
        si[0].ssi_code == CLD_EXITED, "SIGCHLD through a blocking signalfd read");
  int st;
  CHECK(waitpid(pid, &st, 0) == pid && WEXITSTATUS(st) == 7, "waitpid");
  /* changing the mask of an existing signalfd */
  sigset_t only;
  sigemptyset(&only);
  sigaddset(&only, SIGUSR1);
  CHECK(signalfd(fd, &only, 0) == fd, "signalfd update");
  raise(SIGRTMIN);
  CHECK(read(fd, si, sizeof si) == -1 && errno == EAGAIN, "outside the new mask");
  close(fd);
  close(fd2);
  DONE();
}
