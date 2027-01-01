/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* bx_share.c - one display for several processes (ANDOC_BX=shared).
 *
 * By default every process has its own BX. With ANDOC_BX=shared the first
 * process that connects to display n also serves the emulated AF_UNIX socket
 * /tmp/.X11-unix/X<n>; the ones after it find the socket and connect to it, so
 * all their windows, selections and properties are on the one server. That
 * server lives in the first process: when it exits, the others lose their
 * connection, as when an X server ends.
 *
 * Each accepted connection is joined to an in-process one (bx_chan.c) by two
 * threads that copy bytes, one for each direction, so the server itself does
 * not know the difference. Who may connect is decided by the emulated socket:
 * only who can read the user's own socket file. */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include "bx_internal.h"

static _Thread_local int nested;   /* this thread's own connect() is under way */
static int served = -1;            /* the display this process serves */
static char served_path[64];

typedef struct share_link {
  int sock, chan;       /* the other process, the server */
  bx_chan *ch;
  volatile LONG refs;
} share_link;

static void link_done(share_link *l) {
  if (InterlockedDecrement(&l->refs) == 0) {
    close(l->sock);
    close(l->chan);
    free(l);
  }
}

/* 0, or -1 when the other end is gone */
static int copy_out(int fd, const char *p, long n, int sock) {
  while (n > 0) {
    long k = sock ? send(fd, p, (size_t)n, MSG_NOSIGNAL) : write(fd, p, (size_t)n);
    if (k <= 0) {
      if (k < 0 && errno == EINTR)
        continue;
      return -1;
    }
    p += k;
    n -= k;
  }
  return 0;
}

#define COPY_BUF (256 * 1024)

static void copy_loop(int from, int to, int to_sock) {
  char *buf = malloc(COPY_BUF);
  while (buf) {
    long n = read(from, buf, COPY_BUF);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0 || copy_out(to, buf, n, to_sock) < 0)
      break;
  }
  free(buf);
}

static void *to_server(void *arg) {
  share_link *l = arg;
  copy_loop(l->sock, l->chan, 0);
  __bx_chan_hangup(l->ch);   /* the server drops the client; to_client sees the end */
  link_done(l);
  return NULL;
}

static void *to_client(void *arg) {
  share_link *l = arg;
  copy_loop(l->chan, l->sock, 1);
  shutdown(l->sock, SHUT_RDWR);
  link_done(l);
  return NULL;
}

static int start_thread(void *(*fn)(void *), void *arg) {
  pthread_t t;
  sigset_t all, old;
  sigfillset(&all);   /* the program's handlers run on its own threads */
  pthread_sigmask(SIG_SETMASK, &all, &old);
  int r = pthread_create(&t, NULL, fn, arg);
  pthread_sigmask(SIG_SETMASK, &old, NULL);
  if (!r)
    pthread_detach(t);
  return r ? -1 : 0;
}

static void *listener(void *arg) {
  int ls = (int)(intptr_t)arg;
  for (;;) {
    int s = accept4(ls, NULL, NULL, SOCK_CLOEXEC);
    if (s < 0) {
      if (errno == EBADF || errno == EINVAL || errno == ENOTSOCK)
        return NULL;   /* the program closed descriptors that are not its own */
      Sleep(errno == EINTR || errno == ECONNABORTED ? 0 : 50);
      continue;
    }
    share_link *l = calloc(1, sizeof *l);
    int fd = -1;
    bx_chan *ch = l ? __bx_chan_new(&fd) : NULL;
    if (!ch) {
      free(l);
      close(s);
      continue;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    l->sock = s;
    l->chan = fd;
    l->ch = ch;
    l->refs = 2;
    __bx_server_connect(ch);
    if (start_thread(to_client, l) < 0) {
      shutdown(s, SHUT_RDWR);
      link_done(l);
    }
    if (start_thread(to_server, l) < 0) {
      __bx_chan_hangup(ch);
      link_done(l);
    }
  }
}

static void unserve(void) { unlink(served_path); }

static int address(struct sockaddr_un *a, const char *path) {
  memset(a, 0, sizeof *a);
  a->sun_family = AF_UNIX;
  if (strlen(path) >= sizeof a->sun_path || strlen(path) >= sizeof served_path)
    return -1;
  strcpy(a->sun_path, path);
  return 0;
}

/* a socket connected to the server listening at path, or -1; -2 when
 * the call came from here */
int __bx_share_join(const char *path) {
  struct sockaddr_un a;
  if (nested)
    return -2;
  int s = address(&a, path) < 0 ? -1 : socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (s < 0)
    return -1;
  nested = 1;
  int r = connect(s, (struct sockaddr *)&a, sizeof a);
  nested = 0;
  if (r < 0) {
    close(s);
    return -1;
  }
  return s;
}

static void serve(const char *path, int display) {
  struct sockaddr_un a;
  if (address(&a, path) < 0)
    return;
  mkdir("/tmp/.X11-unix", 0700);
  unlink(path);   /* left behind by a process that crashed: nobody answered */
  int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (s < 0)
    return;
  if (bind(s, (struct sockaddr *)&a, sizeof a) < 0 || listen(s, 32) < 0) {
    close(s);
    return;
  }
  strcpy(served_path, path);
  served = display;
  atexit(unserve);
  if (start_thread(listener, (void *)(intptr_t)s) < 0) {
    close(s);
    unlink(path);
  }
}

/* Called for a connect() to display `display` at `path` in shared mode.
 * Returns a connected socket to the process that serves it, or -1: use this
 * process's server (which serves the others from now on, if it can). -2: the
 * call came from here; go the normal way. */
int __bx_share_connect(const char *path, int display) {
  if (nested)
    return -2;
  WCHAR name[40] = u"Local\\andoc-bx-share-";   /* who comes first is decided one at a time */
  int n = 21, div = 100000;
  for (; div; div /= 10)
    name[n++] = (WCHAR)('0' + display / div % 10);
  name[n] = 0;
  HANDLE m = CreateMutexW(NULL, FALSE, name);
  if (m)
    WaitForSingleObject(m, 10000);
  int fd = -1;
  if (served != display) {
    fd = __bx_share_join(path);
    if (fd < 0 && served < 0)
      serve(path, display);
  }
  if (m) {
    ReleaseMutex(m);
    CloseHandle(m);
  }
  return fd;
}
