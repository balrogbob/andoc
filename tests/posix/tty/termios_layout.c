/* posix-test: compare-host */
/* termios: struct layout, every constant, cfmakeraw / speed functions and the
 * errors on a non-terminal, compared with the host's glibc. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/ttydefaults.h>
#include <unistd.h>
#include <fcntl.h>

#define C(x) printf(#x " = %#lo\n", (unsigned long)(x))
#define ERR(e) do { errno = 0; int r_ = (int)(e); int e_ = errno; printf(#e " = %d errno=%d\n", r_, e_); } while (0)
#define V(x) printf(#x " = %d\n", (int)(x))

static void dump(const char *tag, const struct termios *t) {
  printf("%s: i=%#o o=%#o c=%#o l=%#o line=%d vmin=%d vtime=%d vintr=%d veof=%d\n", tag, t->c_iflag,
         t->c_oflag, t->c_cflag, t->c_lflag, t->c_line, t->c_cc[VMIN], t->c_cc[VTIME],
         t->c_cc[VINTR], t->c_cc[VEOF]);
  printf("  ispeed=%u ospeed=%u\n", cfgetispeed(t), cfgetospeed(t));
}

int main(void) {
  printf("sizeof termios=%zu winsize=%zu\n", sizeof(struct termios), sizeof(struct winsize));
  printf("offsets: iflag=%zu oflag=%zu cflag=%zu lflag=%zu line=%zu cc=%zu ispeed=%zu ospeed=%zu\n",
         offsetof(struct termios, c_iflag), offsetof(struct termios, c_oflag),
         offsetof(struct termios, c_cflag), offsetof(struct termios, c_lflag),
         offsetof(struct termios, c_line), offsetof(struct termios, c_cc),
         offsetof(struct termios, c_ispeed), offsetof(struct termios, c_ospeed));
  printf("sizes: tcflag_t=%zu cc_t=%zu speed_t=%zu NCCS=%d\n", sizeof(tcflag_t), sizeof(cc_t),
         sizeof(speed_t), NCCS);
  V(VINTR); V(VQUIT); V(VERASE); V(VKILL); V(VEOF); V(VTIME); V(VMIN); V(VSWTC); V(VSTART);
  V(VSTOP); V(VSUSP); V(VEOL); V(VREPRINT); V(VDISCARD); V(VWERASE); V(VLNEXT); V(VEOL2);
  C(IGNBRK); C(BRKINT); C(IGNPAR); C(PARMRK); C(INPCK); C(ISTRIP); C(INLCR); C(IGNCR); C(ICRNL);
  C(IUCLC); C(IXON); C(IXANY); C(IXOFF); C(IMAXBEL); C(IUTF8);
  C(OPOST); C(OLCUC); C(ONLCR); C(OCRNL); C(ONOCR); C(ONLRET); C(OFILL); C(OFDEL); C(NLDLY);
  C(NL1); C(CRDLY); C(CR1); C(CR2); C(CR3); C(TABDLY); C(TAB1); C(TAB2); C(TAB3); C(BSDLY);
  C(BS1); C(VTDLY); C(VT1); C(FFDLY); C(FF1); C(XTABS);
  C(CBAUD); C(B0); C(B50); C(B75); C(B110); C(B134); C(B150); C(B200); C(B300); C(B600);
  C(B1200); C(B1800); C(B2400); C(B4800); C(B9600); C(B19200); C(B38400); C(EXTA); C(EXTB);
  C(CSIZE); C(CS5); C(CS6); C(CS7); C(CS8); C(CSTOPB); C(CREAD); C(PARENB); C(PARODD); C(HUPCL);
  C(CLOCAL); C(CBAUDEX); C(B57600); C(B115200); C(B230400); C(B460800); C(B500000); C(B576000);
  C(B921600); C(B1000000); C(B1152000); C(B1500000); C(B2000000); C(B2500000); C(B3000000);
  C(B3500000); C(B4000000); C(CIBAUD); C(CMSPAR); C(CRTSCTS);
  C(ISIG); C(ICANON); C(XCASE); C(ECHO); C(ECHOE); C(ECHOK); C(ECHONL); C(NOFLSH); C(TOSTOP);
  C(ECHOCTL); C(ECHOPRT); C(ECHOKE); C(FLUSHO); C(PENDIN); C(IEXTEN); C(EXTPROC);
  V(TCSANOW); V(TCSADRAIN); V(TCSAFLUSH); V(TCIFLUSH); V(TCOFLUSH); V(TCIOFLUSH); V(TCOOFF);
  V(TCOON); V(TCIOFF); V(TCION);
  C(TCGETS); C(TCSETS); C(TCSETSW); C(TCSETSF); C(TCFLSH); C(TIOCSCTTY); C(TIOCGPGRP);
  C(TIOCSPGRP); C(TIOCOUTQ); C(TIOCGWINSZ); C(TIOCSWINSZ); C(FIONREAD); C(FIONBIO);
  C(TIOCNOTTY); C(TIOCGSID); C(TIOCGPTN); C(TIOCSPTLCK); C(FIOCLEX); C(FIONCLEX);
  C(TTYDEF_IFLAG); C(TTYDEF_OFLAG); C(TTYDEF_LFLAG); C(TTYDEF_CFLAG); C(TTYDEF_SPEED);
  V(CEOF); V(CINTR); V(CERASE); V(CKILL); V(CQUIT); V(CSUSP); V(CSTART); V(CSTOP); V(CLNEXT);
  V(CDISCARD); V(CWERASE); V(CREPRINT); V(CMIN); V(CTIME); V(CDSUSP); V(CEOL); V(CSTATUS);

  struct termios t;
  memset(&t, 0, sizeof t);
  t.c_iflag = TTYDEF_IFLAG;
  t.c_oflag = TTYDEF_OFLAG;
  t.c_lflag = TTYDEF_LFLAG;
  t.c_cflag = TTYDEF_CFLAG;
  t.c_cc[VMIN] = 4;
  t.c_cc[VTIME] = 9;
  dump("default", &t);
  cfmakeraw(&t);
  dump("raw", &t);
  printf("cfsetspeed(B115200)=%d\n", cfsetspeed(&t, B115200));
  dump("115200", &t);
  printf("cfsetospeed(B9600)=%d\n", cfsetospeed(&t, B9600));
  dump("o9600", &t);
  printf("cfsetispeed(B19200)=%d\n", cfsetispeed(&t, B19200));
  dump("i19200", &t);
  printf("cfsetispeed(0)=%d\n", cfsetispeed(&t, 0));
  dump("i0", &t);
  ERR(cfsetospeed(&t, 12345));
  /* a file is not a terminal */
  int fd = open("/dev/null", O_RDONLY);
  ERR(tcgetattr(fd, &t));
  ERR(tcsetattr(fd, TCSANOW, &t));
  ERR(tcdrain(fd));
  ERR(tcflush(fd, TCIFLUSH));
  ERR(tcflow(fd, TCOON));
  ERR(tcsendbreak(fd, 0));
  ERR(tcgetpgrp(fd));
  ERR(tcgetsid(fd));
  struct winsize ws;
  ERR(ioctl(fd, TIOCGWINSZ, &ws));
  ERR(isatty(fd));
  ERR(tcgetattr(-1, &t));
  int pfd[2];
  if (pipe(pfd) == 0) {
    ERR(tcgetattr(pfd[0], &t));
  }
  ERR(ttyname(fd) != NULL);
  printf("done\n");
  return 0;
}
