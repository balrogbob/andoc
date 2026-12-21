/* A program started on the slave of a pty: it sees a terminal, prints a line,
 * reads one, and the master gets the output and, after the exit, EIO.
 * Skipped under Wine, which accepts CreatePseudoConsole but ignores it when
 * starting a process (the child writes to Wine's own stdout instead). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#if __has_include(<poll.h>)
#include <poll.h>
#define HAVE_POLL 1
#endif
#include <pty.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

extern char **environ;

/* Appends to buf what the master yields until `want` appears (VT sequences
 * stripped); 0 on success, -1 on timeout or error. */
static int strip_append(char *buf, size_t *n, size_t cap, const unsigned char *raw, ssize_t k) {
  static int state;   /* 0 text, 1 after ESC, 2 CSI, 3 OSC, 4 OSC after ESC */
  for (ssize_t i = 0; i < k; i++) {
    unsigned char c = raw[i];
    switch (state) {
    case 0:
      if (c == 0x1b)
        state = 1;
      else if (c != '\r' && *n + 1 < cap)
        buf[(*n)++] = (char)c;
      break;
    case 1:
      state = c == '[' ? 2 : c == ']' ? 3 : 0;
      break;
    case 2:
      if (c >= 0x40 && c <= 0x7e)
        state = 0;
      break;
    case 3:
      if (c == 7)
        state = 0;
      else if (c == 0x1b)
        state = 4;
      break;
    case 4:
      state = 0;
      break;
    }
  }
  buf[*n] = 0;
  return 0;
}

static int read_until(int m, char *buf, size_t *n, size_t cap, const char *want, int ms) {
  time_t end = time(NULL) + ms / 1000;
  while (!strstr(buf, want)) {
    if (time(NULL) > end)
      return -1;
    unsigned char raw[512];
    ssize_t k = read(m, raw, sizeof raw);
    if (k > 0)
      strip_append(buf, n, cap, raw, k);
    else if (k < 0 && errno == EAGAIN)
      usleep(20000);
    else
      return -1;
  }
  return 0;
}

int main(void) {
  void *nt = dlopen("ntdll.dll", RTLD_NOW);
  if (nt && dlsym(nt, "wine_get_version")) {
    printf("SKIP: Wine does not attach a process to a pseudoconsole\n");
    return 0;
  }
  int m, s;
  struct winsize ws = {30, 100, 0, 0};
  if (openpty(&m, &s, NULL, NULL, &ws) < 0) {
    printf("SKIP: no pseudoconsole support (errno %d)\n", errno);
    return 0;
  }
  fcntl(m, F_SETFL, fcntl(m, F_GETFL) | O_NONBLOCK);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  for (int i = 0; i < 3; i++)
    posix_spawn_file_actions_adddup2(&fa, s, i);
  posix_spawn_file_actions_addclose(&fa, s);
  posix_spawn_file_actions_addclose(&fa, m);
  char *argv[] = {"tty_child", NULL};
  pid_t pid;
  int r = posix_spawn(&pid, "./tty_child.exe", &fa, NULL, argv, environ);
  CHECK(r == 0, "spawn");
  close(s);
  char buf[2048];
  size_t n = 0;
  buf[0] = 0;
  CHECK(read_until(m, buf, &n, sizeof buf, "ready tty=", 10000) == 0, "child output");
  CHECK(read_until(m, buf, &n, sizeof buf, "\n", 10000) == 0, "ready line");
  CHECK(strstr(buf, "ready tty=1 termios=1 size=1 100x30"), "child sees a terminal of 100x30");
  CHECK(write(m, "hello pty\r", 10) == 10, "write master");
  CHECK(read_until(m, buf, &n, sizeof buf, "got:hello pty", 10000) == 0, "the line came back");
  int st = 0;
  CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 7, "exit status");
  /* after the exit and a pause the master hangs up: drain, then EIO */
  int hup = 0;
  for (int i = 0; i < 100 && !hup; i++) {
    unsigned char raw[512];
    ssize_t k = read(m, raw, sizeof raw);
    if (k < 0 && errno == EIO)
      hup = 1;
    else if (k < 0)
      usleep(20000);
  }
  CHECK(hup, "master read fails with EIO after the child exited");
#ifdef HAVE_POLL
  struct pollfd pf = {m, POLLIN, 0};
  CHECK(poll(&pf, 1, 0) == 1 && (pf.revents & POLLHUP), "POLLHUP");
#endif
  close(m);
  DONE();
}
