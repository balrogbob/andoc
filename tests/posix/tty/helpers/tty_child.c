/* Run on the slave of a pty by pty_roundtrip: reports what it sees. */
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(void) {
  struct termios t;
  struct winsize ws;
  int tty = isatty(0) && isatty(1) && isatty(2);
  int ok = tcgetattr(0, &t) == 0;
  int sz = ioctl(1, TIOCGWINSZ, &ws) == 0;
  printf("ready tty=%d termios=%d size=%d %dx%d\n", tty, ok, sz, sz ? ws.ws_col : 0, sz ? ws.ws_row : 0);
  fflush(stdout);
  char line[256];
  if (!fgets(line, sizeof line, stdin))
    return 3;
  line[strcspn(line, "\r\n")] = 0;
  printf("got:%s\n", line);
  fflush(stdout);
  return 7;
}
