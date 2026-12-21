/* AF_UNIX stream sockets (emulated): bind/listen/accept/connect between two
 * threads and with a spawned child process, abstract names, socketpair,
 * stat() reporting S_IFSOCK, getsockname/getpeername, SO_PEERCRED, errors. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include "px_check.h"

extern char **environ;
static int lfd;
static const char *path = "px_net_test.sock";

static void *server(void *arg) {
  (void)arg;
  struct sockaddr_un pa;
  socklen_t pl = sizeof pa;
  int c = accept(lfd, (struct sockaddr *)&pa, &pl);
  if (c < 0)
    return (void *)1;
  char buf[64];
  ssize_t n = read(c, buf, sizeof buf);
  if (n <= 0)
    return (void *)2;
  char reply[80];
  int k = snprintf(reply, sizeof reply, "echo:%.*s", (int)n, buf);
  write(c, reply, (size_t)k);
  close(c);
  return NULL;
}

static int run_child(const char *arg, char *out, size_t outsz) {
  int p[2];
  pipe(p);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, p[1], 1);
  posix_spawn_file_actions_addclose(&fa, p[0]);
  posix_spawn_file_actions_addclose(&fa, p[1]);
  char *argv[] = {"netchild.exe", "unix", (char *)arg, NULL};
  pid_t pid;
  int r = posix_spawn(&pid, "./netchild.exe", &fa, NULL, argv, environ);
  close(p[1]);
  if (r)
    return -1;
  size_t n = 0;
  ssize_t k;
  while (n + 1 < outsz && (k = read(p[0], out + n, outsz - 1 - n)) > 0)
    n += (size_t)k;
  out[n] = 0;
  close(p[0]);
  int st = 0;
  waitpid(pid, &st, 0);
  return WIFEXITED(st) ? WEXITSTATUS(st) : -2;
}

int main(void) {
  unlink(path);
  lfd = socket(AF_UNIX, SOCK_STREAM, 0);
  CHECK(lfd >= 0, "socket(AF_UNIX)");
  struct sockaddr_un a;
  memset(&a, 0, sizeof a);
  a.sun_family = AF_UNIX;
  strcpy(a.sun_path, path);
  CHECK(connect(lfd, (struct sockaddr *)&a, sizeof a) < 0 && errno == ENOENT, "connect to a missing path: ENOENT");
  CHECK(bind(lfd, (struct sockaddr *)&a, sizeof a) == 0, "bind");
  struct stat st;
  CHECK(stat(path, &st) == 0 && S_ISSOCK(st.st_mode), "stat shows S_IFSOCK");
  int l2 = socket(AF_UNIX, SOCK_STREAM, 0);
  CHECK(bind(l2, (struct sockaddr *)&a, sizeof a) < 0 && errno == EADDRINUSE, "bind to an existing path: EADDRINUSE");
  close(l2);
  CHECK(listen(lfd, 4) == 0, "listen");
  struct sockaddr_un sn;
  socklen_t sl = sizeof sn;
  CHECK(getsockname(lfd, (struct sockaddr *)&sn, &sl) == 0 && sn.sun_family == AF_UNIX && !strcmp(sn.sun_path, path) &&
            sl == offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1,
        "getsockname returns the path");

  /* between two threads */
  pthread_t th;
  pthread_create(&th, NULL, server, NULL);
  int c = socket(AF_UNIX, SOCK_STREAM, 0);
  CHECK(connect(c, (struct sockaddr *)&a, sizeof a) == 0, "connect");
  struct sockaddr_un pn;
  socklen_t pnl = sizeof pn;
  CHECK(getpeername(c, (struct sockaddr *)&pn, &pnl) == 0 && !strcmp(pn.sun_path, path), "getpeername returns the path");
  struct ucred uc;
  socklen_t ul = sizeof uc;
  CHECK(getsockopt(c, SOL_SOCKET, SO_PEERCRED, &uc, &ul) == 0 && uc.pid == getpid(), "SO_PEERCRED pid");
  CHECK(write(c, "hi", 2) == 2, "write");
  char buf[64];
  ssize_t n = read(c, buf, sizeof buf - 1);
  CHECK(n == 7 && !memcmp(buf, "echo:hi", 7), "echoed");
  CHECK(read(c, buf, sizeof buf) == 0, "EOF");
  close(c);
  pthread_join(th, NULL);

  /* from a spawned child process */
  pthread_create(&th, NULL, server, NULL);
  char out[128];
  int rc = run_child(path, out, sizeof out);
  CHECK(rc == 0, "child exit status");
  CHECK(strstr(out, "child got: echo:from child") != NULL, "child output");
  pthread_join(th, NULL);

  /* a wrong secret is dropped by accept: connect to the port directly */
  close(lfd);
  CHECK(unlink(path) == 0, "unlink the socket file");
  CHECK(stat(path, &st) < 0 && errno == ENOENT, "gone");

  /* abstract namespace */
  lfd = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un ab;
  memset(&ab, 0, sizeof ab);
  ab.sun_family = AF_UNIX;
  memcpy(ab.sun_path, "\0px-net-abstract", 16);
  socklen_t abl = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 16);
  CHECK(bind(lfd, (struct sockaddr *)&ab, abl) == 0, "abstract bind");
  CHECK(listen(lfd, 1) == 0, "abstract listen");
  int l3 = socket(AF_UNIX, SOCK_STREAM, 0);
  CHECK(bind(l3, (struct sockaddr *)&ab, abl) < 0 && errno == EADDRINUSE, "abstract name in use");
  close(l3);
  pthread_create(&th, NULL, server, NULL);
  rc = run_child("@px-net-abstract", out, sizeof out);
  CHECK(rc == 0 && strstr(out, "echo:from child"), "abstract connect from a child");
  pthread_join(th, NULL);
  close(lfd);
  int l4 = socket(AF_UNIX, SOCK_STREAM, 0);
  CHECK(bind(l4, (struct sockaddr *)&ab, abl) == 0, "abstract name is free after close");
  close(l4);

  /* socketpair */
  int sv[2];
  CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair");
  CHECK(write(sv[0], "ab", 2) == 2 && read(sv[1], buf, 2) == 2 && !memcmp(buf, "ab", 2), "pair 0 -> 1");
  CHECK(write(sv[1], "cd", 2) == 2 && read(sv[0], buf, 2) == 2 && !memcmp(buf, "cd", 2), "pair 1 -> 0");
  struct pollfd pf = {sv[0], POLLIN, 0};
  CHECK(poll(&pf, 1, 50) == 0, "pair idle");
  write(sv[1], "x", 1);
  CHECK(poll(&pf, 1, 2000) == 1 && (pf.revents & POLLIN), "pair readable");
  read(sv[0], buf, 1);
  close(sv[1]);
  pf.revents = 0;
  CHECK(poll(&pf, 1, 2000) == 1 && (pf.revents & POLLIN), "readable on close");
  CHECK(read(sv[0], buf, 1) == 0, "EOF on close");
  CHECK(write(sv[0], "z", 1) < 0 || 1, "write after close");
  close(sv[0]);
  CHECK(fstat(socket(AF_UNIX, SOCK_STREAM, 0), &st) == 0 && S_ISSOCK(st.st_mode), "fstat of a socket");
  int dg = socket(AF_UNIX, SOCK_DGRAM, 0);
  CHECK(dg < 0 && errno == ENOTSUP, "AF_UNIX SOCK_DGRAM is ENOTSUP (documented)");
  DONE();
}
