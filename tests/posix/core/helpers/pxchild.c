/* Helper program for the core tests (built as pxchild.exe):
 *   pxchild both N        write "out-line" to stdout and "err-line" to stderr, exit N
 *   pxchild env NAME      print the value of NAME (or "(unset)"), exit 0
 *   pxchild exit N        exit N
 *   pxchild sleep MS      sleep MS milliseconds, exit 0
 *   pxchild upper         copy stdin to stdout in upper case, exit 0
 *   pxchild upperto FILE  copy stdin to FILE in upper case, exit 0
 *   pxchild cwd           print the current directory's last component
 *   pxchild fds           print "fd N open" for fds 3..9 that are open
 *   pxchild args ...      print each argument in brackets
 *   pxchild abort         call abort()
 *   pxchild raise N       raise signal N with its default action */
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void put(int fd, const char *s) { write(fd, s, strlen(s)); }

int main(int argc, char **argv) {
  if (argc < 2)
    return 100;
  const char *m = argv[1];
  if (!strcmp(m, "both")) {
    put(1, "out-line\n");
    put(2, "err-line\n");
    return argc > 2 ? atoi(argv[2]) : 3;
  }
  if (!strcmp(m, "env")) {
    const char *v = getenv(argv[2]);
    put(1, v ? v : "(unset)");
    put(1, "\n");
    return 0;
  }
  if (!strcmp(m, "exit"))
    return atoi(argv[2]);
  if (!strcmp(m, "sleep")) {
    struct timespec ts = {atoi(argv[2]) / 1000, (atoi(argv[2]) % 1000) * 1000000L};
    nanosleep(&ts, NULL);
    return 0;
  }
  if (!strcmp(m, "upper") || !strcmp(m, "upperto")) {
    int out = 1;
    if (argv[1][5] == 't') {
      out = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if (out < 0)
        return 101;
    }
    char b[256];
    ssize_t n;
    while ((n = read(0, b, sizeof b)) > 0) {
      for (ssize_t i = 0; i < n; i++)
        if (b[i] >= 'a' && b[i] <= 'z')
          b[i] -= 32;
      write(out, b, (size_t)n);
    }
    return n < 0 ? 102 : 0;
  }
  if (!strcmp(m, "cwd")) {
    char c[1024];
    if (!getcwd(c, sizeof c))
      return 103;
    char *s = strrchr(c, '/');
    put(1, s ? s + 1 : c);
    put(1, "\n");
    return 0;
  }
  if (!strcmp(m, "fds")) {
    for (int fd = 3; fd < 10; fd++) {
      struct stat st;
      if (fstat(fd, &st) == 0) {
        char line[32] = "fd N open\n";
        line[3] = (char)('0' + fd);
        put(1, line);
      }
    }
    return 0;
  }
  if (!strcmp(m, "abort"))
    abort();
  if (!strcmp(m, "raise")) {
    raise(atoi(argv[2]));
    return 104;
  }
  if (!strcmp(m, "args")) {
    for (int i = 2; i < argc; i++) {
      put(1, "[");
      put(1, argv[i]);
      put(1, "]");
    }
    put(1, "\n");
    return 0;
  }
  return 100;
}
