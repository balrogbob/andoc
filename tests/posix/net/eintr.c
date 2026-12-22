/* Signals interrupt blocking socket calls, poll, select and ppoll: a signal
 * sent by another thread (pthread_kill) or by kill(getpid()) runs its
 * handler and the call fails with EINTR (or restarts with SA_RESTART). */
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

static volatile int hits;
static void handler(int sig) {
  (void)sig;
  hits++;
}

static pthread_t main_thread;
static int use_kill;
static volatile int waiting;   /* set just before the call to interrupt */

static void *sender(void *arg) {
  long ms = (long)arg;
  /* kill(getpid()) may be handled by any thread that does not block the
   * signal: keep it away from this one so the main thread's wait is hit */
  sigset_t blk;
  sigemptyset(&blk);
  sigaddset(&blk, SIGUSR1);
  pthread_sigmask(SIG_BLOCK, &blk, NULL);
  struct timespec ts = {0, 1000000L};
  while (!waiting)   /* on a busy machine the main thread may be late */
    nanosleep(&ts, NULL);
  ts = (struct timespec){ms / 1000, (ms % 1000) * 1000000L};
  nanosleep(&ts, NULL);
  if (use_kill)
    kill(getpid(), SIGUSR1);
  else
    pthread_kill(main_thread, SIGUSR1);
  return NULL;
}

static double now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void install(int flags) {
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = handler;
  sa.sa_flags = flags;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGUSR1, &sa, NULL);
}

static void run_round(const char *how) {
  char msg[96];
  main_thread = pthread_self();
  int sv[2];
  socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
  int p[2];
  pipe(p);
  pthread_t th;
  char b[4];

  install(0);
  hits = waiting = 0;
  struct pollfd pf = {p[0], POLLIN, 0};
  pthread_create(&th, NULL, sender, (void *)100);
  double t0 = now();
  waiting = 1;
  int r = poll(&pf, 1, 5000);
  snprintf(msg, sizeof msg, "%s: poll is interrupted (r=%d errno=%d)", how, r, errno);
  CHECK(r < 0 && errno == EINTR && hits == 1, msg);
  CHECK(now() - t0 < 2.0, "poll returned promptly");
  pthread_join(th, NULL);

  hits = waiting = 0;
  fd_set rd;
  FD_ZERO(&rd);
  FD_SET(sv[0], &rd);
  pthread_create(&th, NULL, sender, (void *)100);
  struct timeval tv = {5, 0};
  waiting = 1;
  r = select(sv[0] + 1, &rd, NULL, NULL, &tv);
  snprintf(msg, sizeof msg, "%s: select is interrupted (r=%d errno=%d)", how, r, errno);
  CHECK(r < 0 && errno == EINTR && hits == 1, msg);
  pthread_join(th, NULL);

  hits = waiting = 0;
  pthread_create(&th, NULL, sender, (void *)100);
  waiting = 1;
  r = (int)recv(sv[0], b, 1, 0);
  snprintf(msg, sizeof msg, "%s: recv is interrupted (r=%d errno=%d)", how, r, errno);
  CHECK(r < 0 && errno == EINTR && hits == 1, msg);
  pthread_join(th, NULL);

  int e = eventfd(0, 0);
  hits = waiting = 0;
  pthread_create(&th, NULL, sender, (void *)100);
  uint64_t v;
  waiting = 1;
  r = (int)read(e, &v, 8);
  snprintf(msg, sizeof msg, "%s: eventfd read is interrupted (r=%d errno=%d)", how, r, errno);
  CHECK(r < 0 && errno == EINTR && hits == 1, msg);
  pthread_join(th, NULL);
  close(e);

  /* SA_RESTART: recv restarts and gets the data written later */
  install(SA_RESTART);
  hits = waiting = 0;
  pthread_create(&th, NULL, sender, (void *)100);
  pthread_t th2;
  struct timespec dummy;
  (void)dummy;
  /* a second thread writes after 400 ms */
  extern void *late_writer(void *);
  pthread_create(&th2, NULL, late_writer, &sv[1]);
  waiting = 1;
  r = (int)recv(sv[0], b, 1, 0);
  snprintf(msg, sizeof msg, "%s: SA_RESTART recv restarts (r=%d errno=%d hits=%d)", how, r, errno, hits);
  CHECK(r == 1 && hits == 1, msg);
  pthread_join(th, NULL);
  pthread_join(th2, NULL);

  /* poll ignores SA_RESTART: still EINTR */
  hits = waiting = 0;
  pthread_create(&th, NULL, sender, (void *)100);
  pf.revents = 0;
  waiting = 1;
  r = poll(&pf, 1, 5000);
  snprintf(msg, sizeof msg, "%s: poll with SA_RESTART still EINTR (r=%d errno=%d)", how, r, errno);
  CHECK(r < 0 && errno == EINTR, msg);
  pthread_join(th, NULL);

  /* ppoll with the signal blocked is not interrupted; the signal arrives after */
  install(0);
  hits = waiting = 0;
  sigset_t block, none;
  sigemptyset(&block);
  sigaddset(&block, SIGUSR1);
  sigemptyset(&none);
  pthread_sigmask(SIG_BLOCK, &block, NULL);
  pthread_create(&th, NULL, sender, (void *)50);
  struct timespec ts = {0, 300 * 1000000L};
  t0 = now();
  waiting = 1;
  r = ppoll(&pf, 1, &ts, NULL);
  snprintf(msg, sizeof msg, "%s: blocked signal does not interrupt ppoll (r=%d)", how, r);
  CHECK(r == 0 && hits == 0 && now() - t0 >= 0.25, msg);
  pthread_join(th, NULL);
  /* ppoll with an empty mask: the pending signal is delivered at once */
  r = ppoll(&pf, 1, &ts, &none);
  snprintf(msg, sizeof msg, "%s: ppoll with an open mask delivers the pending signal (r=%d errno=%d)", how, r, errno);
  CHECK(r < 0 && errno == EINTR && hits == 1, msg);
  pthread_sigmask(SIG_UNBLOCK, &block, NULL);
  close(sv[0]);
  close(sv[1]);
  close(p[0]);
  close(p[1]);
}

int main(void) {
  use_kill = 0;
  run_round("pthread_kill");
  use_kill = 1;
  run_round("kill");
  DONE();
}

void *late_writer(void *arg) {
  int fd = *(int *)arg;
  struct timespec ts = {0, 400 * 1000000L};
  nanosleep(&ts, NULL);
  write(fd, "z", 1);
  return NULL;
}
