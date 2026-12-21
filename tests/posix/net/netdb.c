/* getaddrinfo / getnameinfo / gethostbyname / getservbyname / getprotobyname
 * / gai_strerror with numeric hosts, "localhost" and built-in services. */
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include "px_check.h"

int main(void) {
  /* struct layouts as glibc x86_64 */
  CHECK(sizeof(struct addrinfo) == 48, "sizeof addrinfo");
  CHECK(offsetof(struct addrinfo, ai_addr) == 24 && offsetof(struct addrinfo, ai_canonname) == 32, "addrinfo order");
  CHECK(sizeof(struct sockaddr_in) == 16 && sizeof(struct sockaddr_in6) == 28 && sizeof(struct sockaddr_storage) == 128,
        "sockaddr sizes");
  CHECK(sizeof(struct hostent) == 32 && sizeof(struct servent) == 32 && sizeof(struct msghdr) == 56 &&
            sizeof(struct cmsghdr) == 16,
        "other sizes");
  CHECK(AF_INET6 == 10 && SOL_SOCKET == 1 && SO_REUSEADDR == 2 && MSG_NOSIGNAL == 0x4000 && EAI_NONAME == -2, "values");

  struct addrinfo hints, *res = NULL, *p;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  int r = getaddrinfo("127.0.0.1", "8080", &hints, &res);
  CHECK(r == 0 && res, "getaddrinfo numeric v4");
  if (res) {
    struct sockaddr_in *s4 = (struct sockaddr_in *)res->ai_addr;
    CHECK(res->ai_family == AF_INET && res->ai_socktype == SOCK_STREAM && res->ai_protocol == IPPROTO_TCP &&
              res->ai_addrlen == 16 && s4->sin_port == htons(8080) && s4->sin_addr.s_addr == htonl(0x7f000001) &&
              res->ai_next == NULL,
          "numeric v4 result");
    freeaddrinfo(res);
  }
  hints.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV;
  CHECK(getaddrinfo("example.invalid", "80", &hints, &res) == EAI_NONAME, "AI_NUMERICHOST with a name");
  CHECK(getaddrinfo("127.0.0.1", "http", &hints, &res) == EAI_NONAME, "AI_NUMERICSERV with a name");
  CHECK(getaddrinfo("127.0.0.1", "99999", &hints, &res) == EAI_SERVICE, "port out of range");
  hints.ai_flags = 0;
  CHECK(getaddrinfo(NULL, NULL, &hints, &res) == EAI_NONAME, "no node, no service");
  hints.ai_flags = 0x4000;
  CHECK(getaddrinfo("127.0.0.1", NULL, &hints, &res) == EAI_BADFLAGS, "bad flags");
  hints.ai_flags = 0;
  hints.ai_family = 99;
  CHECK(getaddrinfo("127.0.0.1", NULL, &hints, &res) == EAI_FAMILY, "bad family");
  hints.ai_family = AF_INET;
  hints.ai_socktype = 77;
  CHECK(getaddrinfo("127.0.0.1", NULL, &hints, &res) == EAI_SOCKTYPE, "bad socktype");

  /* v6 numeric, with scope */
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_INET6;
  hints.ai_flags = AI_NUMERICHOST;
  r = getaddrinfo("::1", "443", &hints, &res);
  CHECK(r == 0 && res, "numeric v6");
  if (res) {
    struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)res->ai_addr;
    CHECK(res->ai_addrlen == 28 && s6->sin6_family == AF_INET6 && s6->sin6_port == htons(443) &&
              s6->sin6_addr.s6_addr[15] == 1,
          "v6 result");
    /* with no socktype: stream, dgram, raw */
    int n = 0, types[3] = {0};
    for (p = res; p; p = p->ai_next)
      if (n < 3)
        types[n++] = p->ai_socktype;
    CHECK(n == 3 && types[0] == SOCK_STREAM && types[1] == SOCK_DGRAM && types[2] == SOCK_RAW, "three socket types");
    freeaddrinfo(res);
  }
  hints.ai_family = AF_INET;
  CHECK(getaddrinfo("::1", NULL, &hints, &res) == EAI_ADDRFAMILY, "v6 literal with AF_INET");

  /* passive and loopback defaults */
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;
  CHECK(getaddrinfo(NULL, "9000", &hints, &res) == 0 && ((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr == 0, "passive any");
  freeaddrinfo(res);
  hints.ai_flags = 0;
  CHECK(getaddrinfo(NULL, "9000", &hints, &res) == 0 &&
            ((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr == htonl(INADDR_LOOPBACK),
        "no node: loopback");
  freeaddrinfo(res);

  /* localhost, with canonical name */
  hints.ai_flags = AI_CANONNAME;
  r = getaddrinfo("localhost", "http", &hints, &res);
  CHECK(r == 0 && res, "localhost");
  if (res) {
    CHECK(((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr == htonl(INADDR_LOOPBACK) &&
              ((struct sockaddr_in *)res->ai_addr)->sin_port == htons(80),
          "localhost / http = 127.0.0.1:80");
    CHECK(res->ai_canonname && !strcasecmp(res->ai_canonname, "localhost"), "canonical name");
    freeaddrinfo(res);
  }
  memset(&hints, 0, sizeof hints);
  r = getaddrinfo("localhost", NULL, &hints, &res);
  CHECK(r == 0 && res, "localhost, any family");
  int saw4 = 0;
  for (p = res; p; p = p->ai_next)
    if (p->ai_family == AF_INET && ((struct sockaddr_in *)p->ai_addr)->sin_addr.s_addr == htonl(INADDR_LOOPBACK))
      saw4 = 1;
  CHECK(saw4, "localhost includes 127.0.0.1");
  freeaddrinfo(res);

  CHECK(!strcmp(gai_strerror(EAI_NONAME), "Name or service not known"), "gai_strerror");

  /* getnameinfo */
  struct sockaddr_in sa;
  memset(&sa, 0, sizeof sa);
  sa.sin_family = AF_INET;
  sa.sin_port = htons(22);
  sa.sin_addr.s_addr = htonl(0x0a000102);
  char host[64], serv[32];
  CHECK(getnameinfo((struct sockaddr *)&sa, sizeof sa, host, sizeof host, serv, sizeof serv,
                    NI_NUMERICHOST | NI_NUMERICSERV) == 0 &&
            !strcmp(host, "10.0.1.2") && !strcmp(serv, "22"),
        "getnameinfo numeric");
  CHECK(getnameinfo((struct sockaddr *)&sa, sizeof sa, host, sizeof host, serv, sizeof serv, NI_NUMERICHOST) == 0 &&
            !strcmp(serv, "ssh"),
        "service name for port 22");
  CHECK(getnameinfo((struct sockaddr *)&sa, sizeof sa, host, 5, NULL, 0, NI_NUMERICHOST) == EAI_OVERFLOW, "overflow");
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  CHECK(getnameinfo((struct sockaddr *)&sa, sizeof sa, host, sizeof host, NULL, 0, 0) == 0 && !strcmp(host, "localhost"),
        "127.0.0.1 is localhost");
  struct sockaddr_in6 s6;
  memset(&s6, 0, sizeof s6);
  s6.sin6_family = AF_INET6;
  s6.sin6_addr.s6_addr[15] = 1;
  CHECK(getnameinfo((struct sockaddr *)&s6, sizeof s6, host, sizeof host, NULL, 0, NI_NUMERICHOST) == 0 &&
            !strcmp(host, "::1"),
        "v6 numeric");

  /* gethostbyname and friends */
  struct hostent *he = gethostbyname("127.0.0.1");
  CHECK(he && he->h_addrtype == AF_INET && he->h_length == 4 && he->h_addr_list[0] &&
            !memcmp(he->h_addr_list[0], "\x7f\0\0\x01", 4) && he->h_addr_list[1] == NULL,
        "gethostbyname numeric");
  he = gethostbyname("localhost");
  CHECK(he && !memcmp(he->h_addr_list[0], "\x7f\0\0\x01", 4), "gethostbyname localhost");
  struct hostent hb, *hr = NULL;
  char buf[512];
  int herr = 0;
  CHECK(gethostbyname_r("localhost", &hb, buf, sizeof buf, &hr, &herr) == 0 && hr == &hb, "gethostbyname_r");
  CHECK(gethostbyname_r("localhost", &hb, buf, 8, &hr, &herr) == ERANGE, "gethostbyname_r ERANGE");
  CHECK(gethostbyname("no-such-host.invalid") == NULL && h_errno == HOST_NOT_FOUND, "unknown host: h_errno");
  unsigned char lo[4] = {127, 0, 0, 1};
  he = gethostbyaddr(lo, 4, AF_INET);
  CHECK(he && !strcmp(he->h_name, "localhost"), "gethostbyaddr loopback");

  struct servent *se = getservbyname("http", "tcp");
  CHECK(se && se->s_port == htons(80) && !strcmp(se->s_proto, "tcp"), "getservbyname");
  CHECK(getservbyname("http", "sctp") == NULL, "unknown protocol");
  se = getservbyport(htons(443), NULL);
  CHECK(se && !strcmp(se->s_name, "https"), "getservbyport");
  CHECK(getservbyname("no-such-service", NULL) == NULL, "unknown service");
  struct protoent *pe = getprotobyname("tcp");
  CHECK(pe && pe->p_proto == 6, "getprotobyname");
  pe = getprotobynumber(17);
  CHECK(pe && !strcmp(pe->p_name, "udp"), "getprotobynumber");
  DONE();
}
