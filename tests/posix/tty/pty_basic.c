/* Pseudo-terminals: names, ioctls, termios state and window size of a pty,
 * without running a program on it (that is pty_roundtrip). */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pty.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "px_check.h"

int main(void) {
  int m = posix_openpt(O_RDWR | O_NOCTTY);
  if (m < 0 && (errno == ENOSYS || errno == ENOENT)) {
    printf("SKIP: no pseudoconsole support here (errno %d)\n", errno);
    return 0;
  }
  CHECK(m >= 0, "posix_openpt");
  CHECK(grantpt(m) == 0, "grantpt");
  char *name = ptsname(m);
  CHECK(name && !strncmp(name, "/dev/pts/", 9), "ptsname");
  char nbuf[64];
  CHECK(ptsname_r(m, nbuf, sizeof nbuf) == 0 && !strcmp(nbuf, name), "ptsname_r");
  CHECK(ptsname_r(m, nbuf, 3) == ERANGE, "ptsname_r ERANGE");
  /* locked until unlockpt */
  errno = 0;
  CHECK(open(name, O_RDWR) < 0 && errno == EIO, "slave locked");
  CHECK(unlockpt(m) == 0, "unlockpt");
  int s = open(name, O_RDWR | O_NOCTTY);
  CHECK(s >= 0, "open slave");
  CHECK(isatty(m) == 1 && isatty(s) == 1, "isatty");
  CHECK(ttyname(s) && !strcmp(ttyname(s), name), "ttyname(slave)");
  CHECK(ttyname(m) && !strcmp(ttyname(m), "/dev/ptmx"), "ttyname(master)");
  unsigned n = 99;
  CHECK(ioctl(m, TIOCGPTN, &n) == 0 && n == (unsigned)atoi(name + 9), "TIOCGPTN");
  errno = 0;
  CHECK(grantpt(s) < 0 && errno == EINVAL, "grantpt on a slave");

  struct stat st;
  CHECK(fstat(s, &st) == 0 && S_ISCHR(st.st_mode), "fstat slave");
  CHECK(fstat(m, &st) == 0 && S_ISCHR(st.st_mode), "fstat master");

  /* window size: 80x24 at first; set through the master, seen from both */
  struct winsize ws;
  CHECK(ioctl(s, TIOCGWINSZ, &ws) == 0 && ws.ws_col == 80 && ws.ws_row == 24, "default size");
  ws.ws_col = 100;
  ws.ws_row = 31;
  ws.ws_xpixel = ws.ws_ypixel = 0;
  CHECK(ioctl(m, TIOCSWINSZ, &ws) == 0, "TIOCSWINSZ master");
  struct winsize w2;
  CHECK(ioctl(s, TIOCGWINSZ, &w2) == 0 && w2.ws_col == 100 && w2.ws_row == 31, "size on slave");
  CHECK(ioctl(m, TIOCGWINSZ, &w2) == 0 && w2.ws_col == 100 && w2.ws_row == 31, "size on master");

  /* termios: recorded; shared by master and slave */
  struct termios t, t2;
  CHECK(tcgetattr(s, &t) == 0, "tcgetattr slave");
  CHECK((t.c_lflag & (ICANON | ECHO | ISIG)) == (ICANON | ECHO | ISIG), "default lflag");
  CHECK((t.c_iflag & ICRNL) && (t.c_oflag & (OPOST | ONLCR)) == (OPOST | ONLCR), "default i/oflag");
  CHECK(t.c_cc[VINTR] == 3 && t.c_cc[VEOF] == 4 && t.c_cc[VERASE] == 127, "default cc");
  CHECK(cfgetospeed(&t) == B38400, "default speed");
  cfmakeraw(&t);
  CHECK(tcsetattr(s, TCSANOW, &t) == 0, "tcsetattr");
  CHECK(tcgetattr(m, &t2) == 0 && !memcmp(&t, &t2, sizeof t), "raw state seen by the master");
  CHECK(tcsetattr(s, 77, &t) < 0 && errno == EINVAL, "bad action");
  CHECK(tcflush(s, TCIOFLUSH) == 0 && tcdrain(s) == 0 && tcflow(s, TCOON) == 0, "tcflush/tcdrain/tcflow");
  CHECK(tcflush(s, 9) < 0 && errno == EINVAL, "bad queue");
  /* TCGETS/TCSETS (the kernel's struct termios, 36 bytes) */
  unsigned char k[60];
  memset(k, 0xAA, sizeof k);
  CHECK(ioctl(s, TCGETS, k) == 0 && !memcmp(k, &t, 36) && k[36] == 0xAA, "TCGETS");
  /* process group */
  CHECK(tcgetpgrp(s) > 0, "tcgetpgrp");
  CHECK(tcsetpgrp(s, 4242) == 0 && tcgetpgrp(s) == 4242, "tcsetpgrp");
  CHECK(tcgetsid(s) > 0, "tcgetsid");

  /* the slave cannot be read or written in this process */
  char c = 'x';
  errno = 0;
  CHECK(write(s, &c, 1) < 0 && errno == EIO, "write slave");
  errno = 0;
  CHECK(read(s, &c, 1) < 0 && errno == EIO, "read slave");
  /* nothing was written by a program: the master has no data of ours; a
   * non-blocking read returns EAGAIN, or the VT sequences Windows adds */
  int fl = fcntl(m, F_GETFL);
  fcntl(m, F_SETFL, fl | O_NONBLOCK);
  char buf[4096];
  ssize_t r = read(m, buf, sizeof buf);
  CHECK(r >= 0 || errno == EAGAIN, "master non-blocking read");

  /* a second slave open and openpty */
  int s2 = open(name, O_RDWR | O_NOCTTY);
  CHECK(s2 >= 0, "second slave open");
  close(s2);
  close(s);
  close(m);

  int m2, s3;
  char nm[64];
  struct termios req;
  cfmakeraw(&req);
  struct winsize rw = {40, 120, 0, 0};
  CHECK(openpty(&m2, &s3, nm, &req, &rw) == 0, "openpty");
  CHECK(!strncmp(nm, "/dev/pts/", 9), "openpty name");
  CHECK(tcgetattr(s3, &t) == 0 && !(t.c_lflag & ICANON), "openpty applies termios");
  CHECK(ioctl(s3, TIOCGWINSZ, &w2) == 0 && w2.ws_col == 120 && w2.ws_row == 40, "openpty applies size");
  /* closing the master closes the pty: the name is gone */
  close(s3);
  close(m2);
  errno = 0;
  CHECK(open(nm, O_RDWR) < 0 && errno == ENOENT, "pty gone");
  DONE();
}
