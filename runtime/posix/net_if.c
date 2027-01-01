/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* net_if.c - getifaddrs / freeifaddrs. Only the loopback interface is
 * reported (see docs/POSIX.md). */
#include <stdlib.h>
#include <string.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <errno.h>

struct lo_ent {
  struct ifaddrs ifa;
  struct sockaddr_in6 addr, mask;
  char name[8];
};

int getifaddrs(struct ifaddrs **ifap) {
  struct lo_ent *e4 = calloc(2, sizeof *e4);
  if (!e4) {
    errno = ENOMEM;
    return -1;
  }
  /* entry 0: IPv4 127.0.0.1/8; entry 1: IPv6 ::1/128 (sockaddr_in6 storage
   * is big enough for both families) */
  for (int i = 0; i < 2; i++) {
    strcpy(e4[i].name, "lo");
    e4[i].ifa.ifa_name = e4[i].name;
    e4[i].ifa.ifa_flags = IFF_UP | IFF_LOOPBACK | IFF_RUNNING;
    e4[i].ifa.ifa_addr = (struct sockaddr *)&e4[i].addr;
    e4[i].ifa.ifa_netmask = (struct sockaddr *)&e4[i].mask;
  }
  struct sockaddr_in *a = (struct sockaddr_in *)&e4[0].addr, *m = (struct sockaddr_in *)&e4[0].mask;
  a->sin_family = m->sin_family = AF_INET;
  a->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  m->sin_addr.s_addr = htonl(0xff000000u);
  e4[0].ifa.ifa_next = &e4[1].ifa;
  e4[1].addr.sin6_family = e4[1].mask.sin6_family = AF_INET6;
  e4[1].addr.sin6_addr.s6_addr[15] = 1;
  memset(&e4[1].mask.sin6_addr, 0xff, 16);
  *ifap = &e4[0].ifa;
  return 0;
}

void freeifaddrs(struct ifaddrs *ifa) {
  free(ifa);   /* the entries are one block, starting at the first */
}
