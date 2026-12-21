/* posix-test: compare-host */
/* inet_pton / inet_ntop / inet_aton / inet_addr / inet_network / inet_ntoa
 * edge cases and a pseudo-random corpus; output is compared with glibc's. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <stdint.h>

static void p4(const char *s) {
  unsigned char a[4];
  int r = inet_pton(AF_INET, s, a);
  printf("pton4 [%s] -> %d", s, r);
  if (r == 1)
    printf(" %u.%u.%u.%u", a[0], a[1], a[2], a[3]);
  printf("\n");
}

static void p6(const char *s) {
  unsigned char a[16];
  int r = inet_pton(AF_INET6, s, a);
  printf("pton6 [%s] -> %d", s, r);
  if (r == 1) {
    char b[64];
    printf(" %s", inet_ntop(AF_INET6, a, b, sizeof b));
  }
  printf("\n");
}

static void aton(const char *s) {
  struct in_addr a;
  int r = inet_aton(s, &a);
  printf("aton [%s] -> %d", s, r);
  if (r)
    printf(" %08x", (unsigned)ntohl(a.s_addr));
  printf(" addr=%08x network=%08x\n", (unsigned)ntohl(inet_addr(s)), (unsigned)inet_network(s));
}

static uint32_t rng = 12345;
static uint32_t rnd(void) {
  rng = rng * 1664525u + 1013904223u;
  return rng >> 8;
}

int main(void) {
  const char *v4[] = {"1.2.3.4", "0.0.0.0", "255.255.255.255", "256.1.1.1", "1.2.3", "1.2.3.4.5", "01.2.3.4",
                      "1.2.3.04", "1.2.3.4 ", " 1.2.3.4", "", ".", "1..2.3", "1.2.3.", "a.b.c.d", "1.2.3.-4",
                      "00.0.0.0", "0.0.0.00", "127.0.0.1", "999.0.0.0", "1.2.3.4x", "1.2.3.256"};
  for (unsigned i = 0; i < sizeof v4 / sizeof *v4; i++)
    p4(v4[i]);
  const char *v6[] = {"::", "::1", "1::", "1:2:3:4:5:6:7:8", "1:2:3:4:5:6:7::", "::2:3:4:5:6:7:8", "1::8",
                      "::ffff:1.2.3.4", "::1.2.3.4", "64:ff9b::1.2.3.4", "::ffff:0:1.2.3.4", "1:2:3:4:5:6:1.2.3.4",
                      "1:2:3:4:5:6:7:8:9", "1:2:3:4:5:6:7", ":1", "1:", "::1::", ":::", "1::2::3", "12345::",
                      "g::", "1:2:3:4:5:6:7:8::", "::0", "0:0:0:0:0:0:0:0", "0:0:0:0:0:0:0:1", "0:0:0:0:0:ffff:1.2.3.4",
                      "FE80::1", "fe80:0:0:0:0:0:0:1", "2001:db8::", "2001:0db8:0000:0000:0000:0000:0000:0001",
                      "2001:db8:0:0:1:0:0:1", "1:0:0:2:0:0:0:3", "::ffff:255.255.255.255", "::1.2.3", "::01.2.3.4",
                      "1.2.3.4", "", "::%1", "fe80::1%eth0", "1:2:3:4:5:6::8", "::7:8", "1::7:8"};
  for (unsigned i = 0; i < sizeof v6 / sizeof *v6; i++)
    p6(v6[i]);
  const char *aton_in[] = {"1.2.3.4", "1.2.3", "1.2", "1", "0x7f.1", "0x7f000001", "0177.0.0.1", "0x", "08", "1.2.3.4 x",
                           "1.2.3.4x", "0x1.2.3.4", "256", "4294967295", "4294967296", "1.256", "1.2.65536", "1.2.3.256",
                           "12345678901", "0.0.0.0", "-1", "", " 1", "1.", "1..2", "0X7F.0.0.1", "00", "0x0.0x0.0x0.0x0"};
  for (unsigned i = 0; i < sizeof aton_in / sizeof *aton_in; i++)
    aton(aton_in[i]);

  /* ntop: sizes and the truncation error */
  unsigned char a4[4] = {192, 168, 1, 255};
  char b[64];
  printf("ntop4 %s\n", inet_ntop(AF_INET, a4, b, sizeof b));
  printf("ntop4 small %s\n", inet_ntop(AF_INET, a4, b, 12) ? "ok" : "NULL");
  printf("ntop4 exact %s\n", inet_ntop(AF_INET, a4, b, 14) ? "ok" : "NULL");
  unsigned char lo[16] = {0};
  lo[15] = 1;
  printf("ntop6 small %s\n", inet_ntop(AF_INET6, lo, b, 3) ? "ok" : "NULL");
  printf("ntop6 exact %s\n", inet_ntop(AF_INET6, lo, b, 4) ? "ok" : "NULL");
  struct in_addr ia;
  ia.s_addr = htonl(0x01020304);
  printf("ntoa %s\n", inet_ntoa(ia));
  ia = inet_makeaddr(10, 5);
  printf("makeaddr %08x netof %u lnaof %u\n", (unsigned)ntohl(ia.s_addr), (unsigned)inet_netof(ia), (unsigned)inet_lnaof(ia));
  ia = inet_makeaddr(0x8001, 7);
  printf("makeaddr %08x netof %u lnaof %u\n", (unsigned)ntohl(ia.s_addr), (unsigned)inet_netof(ia), (unsigned)inet_lnaof(ia));
  ia = inet_makeaddr(0xc00001, 9);
  printf("makeaddr %08x netof %u lnaof %u\n", (unsigned)ntohl(ia.s_addr), (unsigned)inet_netof(ia), (unsigned)inet_lnaof(ia));
  printf("bswap %04x %08x\n", (unsigned)htons(0x1234), (unsigned)htonl(0x12345678));

  /* random v6 addresses with runs of zeros: round trip through ntop and pton */
  for (int i = 0; i < 400; i++) {
    unsigned char a[16];
    for (int k = 0; k < 16; k += 2) {
      uint32_t r = rnd();
      unsigned w = (r & 3) == 0 ? 0 : (r >> 4) & 0xffff;
      if ((r & 12) == 0)
        w &= 0xff;
      a[k] = (unsigned char)(w >> 8);
      a[k + 1] = (unsigned char)w;
    }
    if (i % 5 == 0)
      memset(a, 0, 10 + (size_t)(rnd() % 7));
    if (i % 7 == 0) {
      memset(a, 0, 10);
      a[10] = a[11] = 0xff;
    }
    char t[64];
    inet_ntop(AF_INET6, a, t, sizeof t);
    unsigned char back[16];
    int ok = inet_pton(AF_INET6, t, back) == 1 && !memcmp(a, back, 16);
    printf("%s %d\n", t, ok);
  }
  /* random strings: all must agree on accept/reject and value */
  const char alphabet[] = "0123456789abcdefABCDEF:.x ";
  for (int i = 0; i < 3000; i++) {
    char s[24];
    int n = (int)(rnd() % 16);
    for (int k = 0; k < n; k++)
      s[k] = alphabet[rnd() % (sizeof alphabet - 1)];
    s[n] = 0;
    unsigned char o4[4], o6[16];
    int r4 = inet_pton(AF_INET, s, o4), r6 = inet_pton(AF_INET6, s, o6);
    struct in_addr ai;
    int ra = inet_aton(s, &ai);
    if (r4 || r6 || ra) {
      printf("rnd [%s] %d %d %d", s, r4, r6, ra);
      if (r4)
        printf(" %02x%02x%02x%02x", o4[0], o4[1], o4[2], o4[3]);
      if (r6) {
        char t[64];
        printf(" %s", inet_ntop(AF_INET6, o6, t, sizeof t));
      }
      if (ra)
        printf(" %08x", (unsigned)ntohl(ai.s_addr));
      printf("\n");
    }
  }
  return 0;
}
