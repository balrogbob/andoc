/* sys/ioctl.h - device control (POSIX layer). Only the terminal size
 * (TIOCGWINSZ, from the console screen buffer) and FIONREAD (bytes waiting
 * in a pipe) are supported; other requests fail with ENOTTY/EINVAL. */
#ifndef _SYS_IOCTL_H
#define _SYS_IOCTL_H 1

struct winsize {
  unsigned short ws_row;
  unsigned short ws_col;
  unsigned short ws_xpixel;
  unsigned short ws_ypixel;
};

#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414
#define FIONREAD 0x541B
#define TIOCINQ FIONREAD
#define FIONBIO 0x5421
#define FIOCLEX 0x5451
#define FIONCLEX 0x5450

#ifdef __cplusplus
extern "C" {
#endif
int ioctl(int fd, unsigned long request, ...);
#ifdef __cplusplus
}
#endif
#endif
