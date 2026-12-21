/* Helper for the net tests. Modes:
 *   netchild unix PATH      connect to the AF_UNIX socket PATH, send "from child", read the reply
 *   netchild writer N MS    write N lines to stdout, MS ms apart, then exit
 *   netchild slow           print "x" after 300 ms */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv) {
  if (argc >= 3 && !strcmp(argv[1], "unix")) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    socklen_t len;
    if (argv[2][0] == '@') {
      strcpy(a.sun_path + 1, argv[2] + 1);
      len = (socklen_t)(2 + 1 + strlen(argv[2] + 1));
    } else {
      strcpy(a.sun_path, argv[2]);
      len = sizeof a;
    }
    if (connect(fd, (struct sockaddr *)&a, len) < 0) {
      printf("connect failed: %d\n", errno);
      return 2;
    }
    write(fd, "from child", 10);
    char buf[64];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    if (n < 0)
      return 3;
    buf[n] = 0;
    printf("child got: %s\n", buf);
    return 0;
  }
  if (argc >= 4 && !strcmp(argv[1], "writer")) {
    int n = atoi(argv[2]), ms = atoi(argv[3]);
    for (int i = 0; i < n; i++) {
      struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
      nanosleep(&ts, NULL);
      printf("line %d\n", i);
      fflush(stdout);
    }
    return 0;
  }
  return 1;
}
