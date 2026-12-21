/* poll/select/ppoll/pselect on pipes, files, sockets and eventfds: timeouts,
 * readiness, POLLHUP, POLLNVAL, a pipe fed by a spawned child. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

extern char **environ;

static double now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void *delayed_write(void *arg) {
  int fd = *(int *)arg;
  struct timespec ts = {0, 200 * 1000000L};
  nanosleep(&ts, NULL);
  write(fd, "go", 2);
  return NULL;
}

int main(void) {
  int p[2];
  CHECK(pipe(p) == 0, "pipe");
  struct pollfd pf[2] = {{p[0], POLLIN, 0}, {p[1], POLLOUT, 0}};
  double t0 = now();
  CHECK(poll(pf, 2, 100) == 1, "write end is ready, read end is not");
  CHECK(pf[0].revents == 0 && pf[1].revents == POLLOUT, "revents");
  CHECK(now() - t0 < 0.1, "returns at once when something is ready");
  pf[1].events = 0;
  t0 = now();
  CHECK(poll(pf, 2, 120) == 0, "idle poll times out");
  double dt = now() - t0;
  CHECK(dt >= 0.1 && dt < 0.4, "timeout duration");

  /* a thread writes after 200 ms: poll wakes up */
  pthread_t th;
  pthread_create(&th, NULL, delayed_write, &p[1]);
  t0 = now();
  pf[1].events = 0;
  CHECK(poll(pf, 2, 3000) == 1 && (pf[0].revents & POLLIN), "poll wakes for pipe data");
  dt = now() - t0;
  CHECK(dt >= 0.15 && dt < 1.0, "wake-up latency");
  pthread_join(th, NULL);

  /* select: the same */
  fd_set rd, wr, ex;
  char b[8];
  CHECK(read(p[0], b, sizeof b) == 2, "drain");
  FD_ZERO(&rd);
  FD_SET(p[0], &rd);
  struct timeval tv = {0, 100000};
  t0 = now();
  CHECK(select(p[0] + 1, &rd, NULL, NULL, &tv) == 0 && !FD_ISSET(p[0], &rd), "select times out");
  CHECK(now() - t0 >= 0.08, "select waited");
  write(p[1], "x", 1);
  FD_ZERO(&rd);
  FD_ZERO(&wr);
  FD_SET(p[0], &rd);
  FD_SET(p[1], &wr);
  tv.tv_sec = 2;
  tv.tv_usec = 0;
  CHECK(select(p[1] + 1, &rd, &wr, NULL, &tv) == 2 && FD_ISSET(p[0], &rd) && FD_ISSET(p[1], &wr), "select ready");
  read(p[0], b, 1);

  /* pselect with a timespec */
  FD_ZERO(&rd);
  FD_SET(p[0], &rd);
  struct timespec ts = {0, 50 * 1000000L};
  CHECK(pselect(p[0] + 1, &rd, NULL, NULL, &ts, NULL) == 0, "pselect times out");
  FD_ZERO(&ex);
  CHECK(select(0, NULL, NULL, NULL, &(struct timeval){0, 30000}) == 0, "select as a sleep");

  /* writer closed: POLLHUP and EOF */
  close(p[1]);
  pf[0].revents = 0;
  CHECK(poll(pf, 1, 1000) == 1 && (pf[0].revents & POLLHUP), "POLLHUP after the writer closed");
  CHECK(read(p[0], b, 1) == 0, "EOF");
  close(p[0]);

  /* bad fds */
  struct pollfd bad[2] = {{-1, POLLIN, 7}, {999, POLLIN, 0}};
  CHECK(poll(bad, 2, 0) == 1 && bad[0].revents == 0 && bad[1].revents == POLLNVAL, "POLLNVAL, negative fd ignored");
  FD_ZERO(&rd);
  FD_SET(999, &rd);
  CHECK(select(1000, &rd, NULL, NULL, &(struct timeval){0, 0}) < 0 && errno == EBADF, "select EBADF");

  /* regular files are always ready */
  int f = open("px_poll_file.tmp", O_RDWR | O_CREAT | O_TRUNC, 0644);
  struct pollfd ff = {f, POLLIN | POLLOUT, 0};
  CHECK(poll(&ff, 1, 0) == 1 && ff.revents == (POLLIN | POLLOUT), "file readiness");
  close(f);
  unlink("px_poll_file.tmp");

  /* eventfd */
  int e = eventfd(0, EFD_NONBLOCK);
  CHECK(e >= 0, "eventfd");
  uint64_t v = 5;
  CHECK(read(e, &v, 8) < 0 && errno == EAGAIN, "empty eventfd: EAGAIN");
  struct pollfd ef = {e, POLLIN | POLLOUT, 0};
  CHECK(poll(&ef, 1, 0) == 1 && ef.revents == POLLOUT, "eventfd writable only");
  v = 3;
  CHECK(write(e, &v, 8) == 8, "eventfd write");
  v = 4;
  CHECK(write(e, &v, 8) == 8, "eventfd write 2");
  ef.revents = 0;
  CHECK(poll(&ef, 1, 0) == 1 && (ef.revents & POLLIN), "eventfd readable");
  v = 0;
  CHECK(read(e, &v, 8) == 8 && v == 7, "counter sums");
  CHECK(read(e, &v, 8) < 0 && errno == EAGAIN, "reset by read");
  close(e);
  int s = eventfd(2, EFD_SEMAPHORE);
  CHECK(read(s, &v, 8) == 8 && v == 1 && read(s, &v, 8) == 8 && v == 1, "semaphore mode");
  struct pollfd sf = {s, POLLIN, 0};
  CHECK(poll(&sf, 1, 30) == 0, "semaphore drained");
  close(s);
  int blk = eventfd(0, 0);
  struct { int fd; } arg = {blk};
  uint64_t one = 1;
  /* a blocking read woken by a write from another thread */
  extern void *efd_writer(void *);
  pthread_create(&th, NULL, efd_writer, &arg);
  t0 = now();
  CHECK(read(blk, &v, 8) == 8 && v == 1, "blocking eventfd read");
  CHECK(now() - t0 >= 0.1, "it blocked");
  pthread_join(th, NULL);
  (void)one;

  /* sockets and pipes in one poll set; a spawned writer feeds the pipe */
  int pp[2];
  pipe(pp);
  int sv[2];
  socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, pp[1], 1);
  posix_spawn_file_actions_addclose(&fa, pp[0]);
  posix_spawn_file_actions_addclose(&fa, pp[1]);
  char *argv[] = {"netchild.exe", "writer", "3", "150", NULL};
  pid_t pid;
  CHECK(posix_spawn(&pid, "./netchild.exe", &fa, NULL, argv, environ) == 0, "spawn writer");
  close(pp[1]);
  struct pollfd mix[2] = {{pp[0], POLLIN, 0}, {sv[0], POLLIN, 0}};
  int lines = 0, hup = 0;
  t0 = now();
  while (!hup && now() - t0 < 10) {
    mix[0].revents = mix[1].revents = 0;
    int r = poll(mix, 2, 5000);
    if (r <= 0)
      break;
    if (mix[0].revents & POLLIN) {
      char buf[64];
      ssize_t n = read(pp[0], buf, sizeof buf);
      if (n == 0)
        hup = 1;
      else
        for (ssize_t i = 0; i < n; i++)
          lines += buf[i] == '\n';
    } else if (mix[0].revents & POLLHUP) {
      hup = 1;
    }
  }
  CHECK(lines == 3 && hup, "three lines from the child, then HUP");
  int st = 0;
  waitpid(pid, &st, 0);
  CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "writer exit status");
  DONE();
}

void *efd_writer(void *arg) {
  int fd = *(int *)arg;
  struct timespec ts = {0, 150 * 1000000L};
  nanosleep(&ts, NULL);
  uint64_t one = 1;
  write(fd, &one, 8);
  return NULL;
}
