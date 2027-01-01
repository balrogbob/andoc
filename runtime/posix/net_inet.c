/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* net_inet.c - Internet address text conversion and byte order, written
 * without Winsock: inet_pton, inet_ntop, inet_aton, inet_addr, inet_ntoa,
 * inet_network, inet_makeaddr/netof/lnaof, htons & co, in6addr_*. The output
 * formats follow glibc's. */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <errno.h>
#include "net_win.h"

#undef htonl
#undef htons
#undef ntohl
#undef ntohs
uint32_t htonl(uint32_t x) { return (x >> 24) | ((x >> 8) & 0xff00u) | ((x << 8) & 0xff0000u) | (x << 24); }
uint32_t ntohl(uint32_t x) { return htonl(x); }
uint16_t htons(uint16_t x) { return (uint16_t)((x >> 8) | (x << 8)); }
uint16_t ntohs(uint16_t x) { return htons(x); }

const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

/* ---- dotted quad ---- */

/* Strict a.b.c.d: decimal, each 0..255, no leading zeros, nothing after. */
int __px_inet_pton4(const char *s, unsigned char *out) {
  unsigned char tmp[4];
  int octets = 0, digits = 0, val = 0;
  for (const char *p = s;; p++) {
    char c = *p;
    if (c >= '0' && c <= '9') {
      if (digits > 0 && val == 0)
        return 0;   /* leading zero */
      val = val * 10 + (c - '0');
      if (val > 255)
        return 0;
      digits++;
    } else if (c == '.' && digits > 0 && octets < 3) {
      tmp[octets++] = (unsigned char)val;
      val = digits = 0;
    } else if (c == 0 && digits > 0 && octets == 3) {
      tmp[octets] = (unsigned char)val;
      memcpy(out, tmp, 4);
      return 1;
    } else {
      return 0;
    }
  }
}

const char *__px_inet_ntop4(const unsigned char *a, char *buf, unsigned size) {
  char tmp[16];
  int o = 0;
  for (int i = 0; i < 4; i++) {
    int v = a[i];
    if (v >= 100)
      tmp[o++] = (char)('0' + v / 100);
    if (v >= 10)
      tmp[o++] = (char)('0' + v / 10 % 10);
    tmp[o++] = (char)('0' + v % 10);
    if (i < 3)
      tmp[o++] = '.';
  }
  tmp[o] = 0;
  if ((unsigned)o + 1 > size) {
    errno = ENOSPC;
    return NULL;
  }
  memcpy(buf, tmp, (size_t)o + 1);
  return buf;
}

static int hexval(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

int __px_inet_pton6(const char *s, unsigned char *out) {
  unsigned char tmp[16];
  memset(tmp, 0, sizeof tmp);
  int o = 0;          /* bytes written */
  int gap = -1;       /* byte offset where "::" was seen */
  const char *p = s;
  if (*p == ':') {
    if (p[1] != ':')
      return 0;
    p++;
  }
  const char *group = p;
  int val = 0, digits = 0, saw_hex = 0;
  for (;; p++) {
    char c = *p;
    int h = hexval(c);
    if (h >= 0) {
      if (++digits > 4)
        return 0;
      val = val * 16 + h;
      saw_hex = 1;
      continue;
    }
    if (c == ':') {
      group = p + 1;
      if (!saw_hex) {
        if (gap >= 0)
          return 0;   /* second "::" */
        gap = o;
        continue;
      }
      if (p[1] == 0)
        return 0;     /* trailing single colon */
      if (o + 2 > 16)
        return 0;
      tmp[o++] = (unsigned char)(val >> 8);
      tmp[o++] = (unsigned char)val;
      saw_hex = 0;
      digits = val = 0;
      continue;
    }
    if (c == '.' && o + 4 <= 16) {
      /* an IPv4 tail begins at the current group */
      if (!__px_inet_pton4(group, tmp + o))
        return 0;
      o += 4;
      saw_hex = 0;
      break;
    }
    if (c == 0)
      break;
    return 0;
  }
  if (saw_hex) {
    if (o + 2 > 16)
      return 0;
    tmp[o++] = (unsigned char)(val >> 8);
    tmp[o++] = (unsigned char)val;
  }
  if (gap >= 0) {
    if (o == 16)
      return 0;   /* "::" must stand for at least one group */
    int tail = o - gap;
    memmove(tmp + 16 - tail, tmp + gap, (size_t)tail);
    memset(tmp + gap, 0, (size_t)(16 - tail - gap));
  } else if (o != 16) {
    return 0;
  }
  memcpy(out, tmp, 16);
  return 1;
}

const char *__px_inet_ntop6(const unsigned char *a, char *buf, unsigned size) {
  unsigned words[8];
  for (int i = 0; i < 8; i++)
    words[i] = ((unsigned)a[2 * i] << 8) | a[2 * i + 1];
  int best_base = -1, best_len = 0, cur_base = -1, cur_len = 0;
  for (int i = 0; i < 8; i++) {
    if (words[i] == 0) {
      if (cur_base == -1) {
        cur_base = i;
        cur_len = 1;
      } else {
        cur_len++;
      }
    } else if (cur_base != -1) {
      if (best_base == -1 || cur_len > best_len) {
        best_base = cur_base;
        best_len = cur_len;
      }
      cur_base = -1;
    }
  }
  if (cur_base != -1 && (best_base == -1 || cur_len > best_len)) {
    best_base = cur_base;
    best_len = cur_len;
  }
  if (best_base != -1 && best_len < 2)
    best_base = -1;
  char tmp[48];
  int o = 0;
  static const char hexd[] = "0123456789abcdef";
  for (int i = 0; i < 8; i++) {
    if (best_base != -1 && i >= best_base && i < best_base + best_len) {
      if (i == best_base)
        tmp[o++] = ':';
      continue;
    }
    if (i != 0)
      tmp[o++] = ':';
    if (i == 6 && best_base == 0 && (best_len == 6 || (best_len == 5 && words[5] == 0xffff))) {
      __px_inet_ntop4(a + 12, tmp + o, (unsigned)(sizeof tmp - (size_t)o));
      o += (int)strlen(tmp + o);
      goto done;
    }
    int started = 0;
    for (int sh = 12; sh >= 0; sh -= 4) {
      unsigned d = (words[i] >> sh) & 15;
      if (d || started || sh == 0) {
        tmp[o++] = hexd[d];
        started = 1;
      }
    }
  }
  if (best_base != -1 && best_base + best_len == 8)
    tmp[o++] = ':';
done:
  tmp[o] = 0;
  if ((unsigned)o + 1 > size) {
    errno = ENOSPC;
    return NULL;
  }
  memcpy(buf, tmp, (size_t)o + 1);
  return buf;
}

int inet_pton(int af, const char *restrict src, void *restrict dst) {
  if (af == AF_INET)
    return __px_inet_pton4(src, dst);
  if (af == AF_INET6)
    return __px_inet_pton6(src, dst);
  errno = EAFNOSUPPORT;
  return -1;
}

const char *inet_ntop(int af, const void *restrict src, char *restrict dst, socklen_t size) {
  if (af == AF_INET)
    return __px_inet_ntop4(src, dst, size);
  if (af == AF_INET6)
    return __px_inet_ntop6(src, dst, size);
  errno = EAFNOSUPPORT;
  return NULL;
}

static int is_space(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int is_digit(int c) { return c >= '0' && c <= '9'; }

/* Classic BSD parsing: 1 to 4 numbers (decimal, 0octal, 0xhex), the last one
 * filling the remaining bytes; anything may follow after whitespace. */
int inet_aton(const char *cp, struct in_addr *inp) {
  uint32_t parts[3];
  uint64_t val;
  int np = 0;
  unsigned char c = (unsigned char)*cp;
  for (;;) {
    int base = 10;
    if (!is_digit(c))
      return 0;
    val = 0;
    if (c == '0') {
      c = (unsigned char)*++cp;
      if (c == 'x' || c == 'X') {
        base = 16;
        c = (unsigned char)*++cp;
        if (hexval((char)c) < 0)
          return 0;   /* "0x" needs digits */
      } else {
        base = 8;
      }
    }
    for (;;) {
      if (is_digit(c)) {
        if (base == 8 && (c == '8' || c == '9'))
          return 0;
        val = val * (uint64_t)base + (uint64_t)(c - '0');
        c = (unsigned char)*++cp;
        if (val > 0xffffffffu)
          return 0;
      } else if (base == 16 && hexval((char)c) >= 0) {
        val = (val << 4) | (uint64_t)hexval((char)c);
        c = (unsigned char)*++cp;
        if (val > 0xffffffffu)
          return 0;
      } else {
        break;
      }
    }
    if (c == '.') {
      if (np >= 3)
        return 0;
      parts[np++] = (uint32_t)val;
      c = (unsigned char)*++cp;
    } else {
      break;
    }
  }
  if (c != 0 && !is_space(c))
    return 0;
  switch (np + 1) {
  case 1:
    break;
  case 2:
    if (parts[0] > 0xff || val > 0xffffff)
      return 0;
    val |= (uint64_t)parts[0] << 24;
    break;
  case 3:
    if (parts[0] > 0xff || parts[1] > 0xff || val > 0xffff)
      return 0;
    val |= ((uint64_t)parts[0] << 24) | ((uint64_t)parts[1] << 16);
    break;
  case 4:
    if (parts[0] > 0xff || parts[1] > 0xff || parts[2] > 0xff || val > 0xff)
      return 0;
    val |= ((uint64_t)parts[0] << 24) | ((uint64_t)parts[1] << 16) | ((uint64_t)parts[2] << 8);
    break;
  }
  if (inp)
    inp->s_addr = htonl((uint32_t)val);
  return 1;
}

in_addr_t inet_addr(const char *cp) {
  struct in_addr a;
  return inet_aton(cp, &a) ? a.s_addr : INADDR_NONE;
}

in_addr_t inet_network(const char *cp) {
  uint32_t parts[4], val = 0;   /* 32-bit, wrapping, as in glibc */
  int np = 0;
  unsigned char c = (unsigned char)*cp;
  for (;;) {
    int base = 10;
    if (!is_digit(c))
      return INADDR_NONE;
    val = 0;
    if (c == '0') {
      c = (unsigned char)*++cp;
      if (c == 'x' || c == 'X') {
        base = 16;
        c = (unsigned char)*++cp;
        if (hexval((char)c) < 0)
          return INADDR_NONE;
      } else {
        base = 8;
      }
    }
    for (;;) {
      if (is_digit(c)) {
        if (base == 8 && (c == '8' || c == '9'))
          return INADDR_NONE;
        val = val * (uint32_t)base + (uint32_t)(c - '0');
        c = (unsigned char)*++cp;
      } else if (base == 16 && hexval((char)c) >= 0) {
        val = (val << 4) | (uint32_t)hexval((char)c);
        c = (unsigned char)*++cp;
      } else {
        break;
      }
    }
    if (val > 0xff)
      return INADDR_NONE;
    parts[np++] = val;
    if (c == '.') {
      if (np >= 4)
        return INADDR_NONE;
      c = (unsigned char)*++cp;
    } else {
      break;
    }
  }
  while (is_space(c))
    c = (unsigned char)*++cp;
  if (c != 0)
    return INADDR_NONE;
  uint32_t r = 0;
  for (int i = 0; i < np; i++)
    r = (r << 8) | parts[i];
  return r;
}

char *inet_ntoa(struct in_addr in) {
  static _Thread_local char buf[16];
  __px_inet_ntop4((const unsigned char *)&in, buf, sizeof buf);
  return buf;
}

in_addr_t inet_netof(struct in_addr in) {
  uint32_t i = ntohl(in.s_addr);
  if (IN_CLASSA(i))
    return (i & 0xff000000u) >> 24;
  if (IN_CLASSB(i))
    return (i & 0xffff0000u) >> 16;
  return (i & 0xffffff00u) >> 8;
}

in_addr_t inet_lnaof(struct in_addr in) {
  uint32_t i = ntohl(in.s_addr);
  if (IN_CLASSA(i))
    return i & 0xffffffu;
  if (IN_CLASSB(i))
    return i & 0xffffu;
  return i & 0xffu;
}

struct in_addr inet_makeaddr(in_addr_t net, in_addr_t host) {
  uint32_t a;
  if (net < 128)
    a = (net << 24) | (host & 0xffffffu);
  else if (net < 65536)
    a = (net << 16) | (host & 0xffffu);
  else if (net < 16777216u)
    a = (net << 8) | (host & 0xffu);
  else
    a = net | host;
  struct in_addr r;
  r.s_addr = htonl(a);
  return r;
}
