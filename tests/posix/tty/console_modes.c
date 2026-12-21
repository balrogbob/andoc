/* The console as a terminal: tcgetattr/tcsetattr round trip, raw mode with
 * VMIN=0/VTIME=0 (a read returns at once), O_NONBLOCK, FIONREAD, window size.
 * Needs no key presses, but needs a console on stdin and stdout: skipped
 * otherwise (the harness redirects stdin, so run the program by hand in a
 * console window to exercise it). */
#define _GNU_SOURCE
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

int main(void) {
  if (!isatty(0) || !isatty(1)) {
    printf("SKIP: stdin and stdout are not a console\n");
    return 0;
  }
  struct termios orig, t, back;
  CHECK(tcgetattr(0, &orig) == 0, "tcgetattr");
  CHECK(tcgetattr(1, &back) == 0 && !memcmp(&orig, &back, sizeof orig), "same state through stdout");
  t = orig;
  cfmakeraw(&t);
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 0;
  CHECK(tcsetattr(0, TCSAFLUSH, &t) == 0, "tcsetattr raw");
  CHECK(tcgetattr(0, &back) == 0 && !(back.c_lflag & (ICANON | ECHO | ISIG)), "raw read back");
  char c;
  time_t t0 = time(NULL);
  ssize_t r = read(0, &c, 1);
  CHECK(r == 0 || (r == 1), "VMIN=0 VTIME=0 read returns");
  CHECK(time(NULL) - t0 < 2, "and does not wait");
  int fl = fcntl(0, F_GETFL);
  t.c_cc[VMIN] = 1;
  CHECK(tcsetattr(0, TCSANOW, &t) == 0, "VMIN=1");
  fcntl(0, F_SETFL, fl | O_NONBLOCK);
  r = read(0, &c, 1);
  CHECK(r == 1 || (r < 0 && errno == EAGAIN), "O_NONBLOCK read");
  fcntl(0, F_SETFL, fl);
  int avail = -1;
  CHECK(ioctl(0, FIONREAD, &avail) == 0 && avail >= 0, "FIONREAD");
  struct winsize ws;
  CHECK(ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0, "TIOCGWINSZ");
  CHECK(tcsetattr(0, TCSAFLUSH, &orig) == 0, "restore");
  CHECK(tcgetattr(0, &back) == 0 && back.c_lflag == orig.c_lflag, "restored");
  DONE();
}
