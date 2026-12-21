/* Asynchronous delivery under load: four threads allocate, format, write to
 * a pipe and compute, while a sender floods them with process- and
 * thread-directed signals whose handler writes to another pipe. Nothing may
 * deadlock, every computation must stay exact, and every handler's write
 * must arrive. */
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sig_check.h"

#define NW 4
static int datap[2], hp[2];
static volatile int stop, bad, handled;
static pthread_t workers[NW];

static void handler(int s) {
  (void)s;
  double x = 1.0;
  for (int i = 0; i < 10; i++)
    x = x * 1.5 + 0.25;
  char c = (char)(x > 0);
  write(hp[1], &c, 1);
  __atomic_add_fetch(&handled, 1, __ATOMIC_SEQ_CST);
}

static double work(int n) {
  double a = 0.5;
  for (int i = 0; i < n; i++)
    a = a * 1.0000003 + 1.0 / (i + 3);
  return a;
}

static void *worker(void *arg) {
  long id = (long)arg;
  double ref = work(5000);
  unsigned seed = (unsigned)id * 7919u + 1;
  while (!stop) {
    seed = seed * 1103515245u + 12345u;
    size_t n = 16 + seed % 4000;
    char *p = malloc(n);
    if (!p) {
      bad++;
      break;
    }
    memset(p, (int)id, n);
    char line[64];
    int k = snprintf(line, sizeof line, "w%ld %zu\n", id, n);
    if (write(datap[1], line, (size_t)k) != k)
      bad++;
    free(p);
    if (work(5000) != ref)
      bad++;
  }
  return NULL;
}

static volatile long drained, hbytes;
static void *drain(void *arg) {
  int fd = *(int *)arg;
  char buf[4096];
  for (;;) {
    long r = read(fd, buf, sizeof buf);
    if (r <= 0)
      break;
    if (fd == hp[0])
      hbytes += r;
    else
      drained += r;
  }
  return NULL;
}

int main(void) {
  pipe(datap);
  pipe(hp);
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = handler;
  sa.sa_flags = SA_RESTART;
  sigaction(SIGUSR1, &sa, NULL);
  sigaction(SIGUSR2, &sa, NULL);
  /* the main thread only sends */
  sigset_t s;
  sigemptyset(&s);
  sigaddset(&s, SIGUSR1);
  sigaddset(&s, SIGUSR2);
  pthread_t d1, d2;
  pthread_sigmask(SIG_BLOCK, &s, NULL);
  pthread_create(&d1, NULL, drain, &datap[0]);
  pthread_create(&d2, NULL, drain, &hp[0]);
  pthread_sigmask(SIG_UNBLOCK, &s, NULL);
  for (long i = 0; i < NW; i++)
    pthread_create(&workers[i], NULL, worker, (void *)i);
  pthread_sigmask(SIG_BLOCK, &s, NULL);
  int sent = 0;
  for (int i = 0; i < 20000; i++) {
    if (i % 3 == 0)
      kill(getpid(), SIGUSR1);
    else
      pthread_kill(workers[i % NW], SIGUSR2);
    sent++;
    if (i % 64 == 0)
      usleep(500);
  }
  usleep(300000);
  stop = 1;
  for (int i = 0; i < NW; i++)
    pthread_join(workers[i], NULL);
  close(datap[1]);
  close(hp[1]);
  pthread_join(d1, NULL);
  pthread_join(d2, NULL);
  CHECK(bad == 0, "workers' results");
  CHECK(handled > 100, "handlers ran");
  CHECK(hbytes == handled, "every handler write arrived");
  CHECK(drained > 0, "workers wrote");
  printf("sent %d, handled %d (signals coalesce), %ld handler bytes\n", sent, handled, hbytes);
  DONE();
}
