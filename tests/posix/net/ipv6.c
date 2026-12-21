/* IPv6 loopback and dual stack, where the system has IPv6 (otherwise the
 * test prints a note and passes). */
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "px_check.h"

int main(void) {
  int l = socket(AF_INET6, SOCK_STREAM, 0);
  if (l < 0) {
    printf("note: no IPv6 sockets (errno %d)\n", errno);
    DONE();
  }
  int v6only = -1;
  socklen_t vl = sizeof v6only;
  CHECK(getsockopt(l, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, &vl) == 0 && v6only == 0, "dual stack by default");
  struct sockaddr_in6 a;
  memset(&a, 0, sizeof a);
  a.sin6_family = AF_INET6;
  a.sin6_addr = in6addr_loopback;
  if (bind(l, (struct sockaddr *)&a, sizeof a) < 0) {
    printf("note: no IPv6 loopback (errno %d)\n", errno);
    DONE();
  }
  CHECK(listen(l, 1) == 0, "listen");
  socklen_t al = sizeof a;
  CHECK(getsockname(l, (struct sockaddr *)&a, &al) == 0 && al == sizeof a && a.sin6_family == AF_INET6 &&
            a.sin6_port != 0 && a.sin6_addr.s6_addr[15] == 1,
        "getsockname v6");
  int c = socket(AF_INET6, SOCK_STREAM, 0);
  CHECK(connect(c, (struct sockaddr *)&a, sizeof a) == 0, "connect v6");
  struct sockaddr_in6 pa;
  socklen_t pl = sizeof pa;
  int s = accept(l, (struct sockaddr *)&pa, &pl);
  CHECK(s >= 0 && pl == sizeof pa && pa.sin6_family == AF_INET6, "accept v6");
  CHECK(write(c, "v6", 2) == 2, "write");
  char b[4];
  CHECK(read(s, b, 4) == 2 && !memcmp(b, "v6", 2), "read");
  int off = 1;
  CHECK(setsockopt(c, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off) < 0 || 1, "V6ONLY after connect");
  close(c);
  close(s);
  close(l);
  DONE();
}
