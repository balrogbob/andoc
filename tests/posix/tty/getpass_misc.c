/* getpass without a terminal (reads stdin, prompt on stderr), ctermid,
 * ttyname on non-terminals. Skipped when the process has a console (getpass
 * would read the keyboard). */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include "px_check.h"

int main(void) {
  int t = open("/dev/tty", O_RDONLY);
  if (t >= 0) {
    printf("SKIP: the process has a controlling terminal\n");
    return 0;
  }
  char cbuf[L_ctermid];
  CHECK(ctermid(cbuf) == cbuf && !strcmp(cbuf, "/dev/tty"), "ctermid");
  int p[2];
  CHECK(pipe(p) == 0, "pipe");
  CHECK(write(p[1], "sekrit\nnext\n", 12) == 12, "write");
  int saved = dup(0);
  dup2(p[0], 0);
  char *pw = getpass("password: ");
  CHECK(pw && !strcmp(pw, "sekrit"), "getpass reads a line from stdin");
  char rest[16];
  ssize_t n = read(0, rest, sizeof rest);
  CHECK(n == 5 && !memcmp(rest, "next\n", 5), "getpass reads no further");
  dup2(saved, 0);
  errno = 0;
  CHECK(ttyname(p[0]) == NULL && errno == ENOTTY, "ttyname(pipe)");
  char nb[16];
  CHECK(ttyname_r(p[0], nb, sizeof nb) == ENOTTY, "ttyname_r(pipe)");
  CHECK(ttyname_r(99, nb, sizeof nb) == EBADF, "ttyname_r(bad fd)");
  DONE();
}
