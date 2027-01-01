/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* net_netdb.c - name resolution: getaddrinfo, getnameinfo, gethostby*,
 * getservby*, getprotoby*, interface names.
 *
 * Numeric hosts and service numbers are handled here; names go to Winsock's
 * GetAddrInfoW / GetNameInfoW (UTF-8 <-> UTF-16). The results are glibc-layout
 * structures. The service and protocol "databases" are small built-in tables
 * (no /etc/services on Windows). */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <netdb.h>
#include <net/if.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <errno.h>
#include <unistd.h>
#include "net_priv.h"

/* ---- h_errno ---- */

int *__h_errno_location(void) {
  static _Thread_local int herr;
  return &herr;
}

const char *hstrerror(int err) {
  switch (err) {
  case 0: return "Resolver Error 0 (no error)";
  case HOST_NOT_FOUND: return "Unknown host";
  case TRY_AGAIN: return "Host name lookup failure";
  case NO_RECOVERY: return "Unknown server error";
  case NO_DATA: return "No address associated with name";
  }
  return "Unknown resolver error";
}

void herror(const char *s) {
  char buf[256];
  snprintf(buf, sizeof buf, "%s%s%s\n", s ? s : "", s && *s ? ": " : "", hstrerror(h_errno));
  write(2, buf, strlen(buf));
}

/* ---- tables ---- */

#define PT 1   /* tcp */
#define PU 2   /* udp */

static const struct svc {
  const char *name;
  int port;
  int protos;
  const char *alias;
} svctab[] = {
  {"echo", 7, PT | PU, 0}, {"discard", 9, PT | PU, "sink"}, {"daytime", 13, PT | PU, 0},
  {"ftp-data", 20, PT | PU, 0}, {"ftp", 21, PT | PU, 0}, {"ssh", 22, PT | PU, 0},
  {"telnet", 23, PT | PU, 0}, {"smtp", 25, PT | PU, "mail"}, {"time", 37, PT | PU, "timserver"},
  {"whois", 43, PT | PU, "nicname"}, {"domain", 53, PT | PU, "nameserver"}, {"bootps", 67, PU, 0},
  {"bootpc", 68, PU, 0}, {"tftp", 69, PU, 0}, {"gopher", 70, PT | PU, 0}, {"finger", 79, PT | PU, 0},
  {"http", 80, PT | PU, "www"}, {"kerberos", 88, PT | PU, "kerberos5"}, {"pop3", 110, PT | PU, "pop-3"},
  {"sunrpc", 111, PT | PU, "portmapper"}, {"auth", 113, PT | PU, "ident"}, {"nntp", 119, PT | PU, "readnews"},
  {"ntp", 123, PT | PU, 0}, {"netbios-ns", 137, PT | PU, 0}, {"netbios-dgm", 138, PT | PU, 0},
  {"netbios-ssn", 139, PT | PU, 0}, {"imap2", 143, PT | PU, "imap"}, {"snmp", 161, PT | PU, 0},
  {"snmp-trap", 162, PT | PU, "snmptrap"}, {"bgp", 179, PT | PU, 0}, {"irc", 194, PT | PU, 0},
  {"ldap", 389, PT | PU, 0}, {"https", 443, PT | PU, 0}, {"microsoft-ds", 445, PT | PU, 0},
  {"isakmp", 500, PU, 0}, {"syslog", 514, PU, 0}, {"printer", 515, PT | PU, "spooler"},
  {"submission", 587, PT | PU, 0}, {"ldaps", 636, PT | PU, 0}, {"rsync", 873, PT | PU, 0},
  {"imaps", 993, PT | PU, 0}, {"pop3s", 995, PT | PU, 0}, {"socks", 1080, PT | PU, 0},
  {"mysql", 3306, PT | PU, 0}, {"postgresql", 5432, PT | PU, "postgres"},
  {0, 0, 0, 0}};

static const struct prt {
  const char *name;
  int num;
  const char *alias;
} prottab[] = {
  {"ip", 0, "IP"}, {"icmp", 1, "ICMP"}, {"igmp", 2, "IGMP"}, {"tcp", 6, "TCP"}, {"udp", 17, "UDP"},
  {"ipv6", 41, "IPv6"}, {"gre", 47, "GRE"}, {"esp", 50, "IPSEC-ESP"}, {"ah", 51, "IPSEC-AH"},
  {"ipv6-icmp", 58, "IPv6-ICMP"}, {"sctp", 132, "SCTP"}, {"udplite", 136, "UDPLite"}, {"raw", 255, "RAW"},
  {0, 0, 0}};

static int proto_bit(const char *proto) {
  if (!proto)
    return PT | PU;
  if (!strcmp(proto, "tcp"))
    return PT;
  if (!strcmp(proto, "udp"))
    return PU;
  return 0;
}

static const char *const no_aliases[1] = {0};

static const struct svc *svc_by_name(const char *name, int bits) {
  for (const struct svc *s = svctab; s->name; s++)
    if ((s->protos & bits) && (!strcmp(s->name, name) || (s->alias && !strcmp(s->alias, name))))
      return s;
  return NULL;
}

struct servent *getservbyname(const char *name, const char *proto) {
  static _Thread_local struct servent se;
  static _Thread_local char *aliases[2];
  int bits = proto_bit(proto);
  if (!bits)
    return NULL;
  const struct svc *s = svc_by_name(name, bits);
  if (!s)
    return NULL;
  se.s_name = (char *)s->name;
  aliases[0] = (char *)s->alias;
  aliases[1] = NULL;
  se.s_aliases = aliases;
  se.s_port = (int)htons((uint16_t)s->port);
  se.s_proto = (char *)(proto ? proto : (s->protos & PT) ? "tcp" : "udp");
  return &se;
}

struct servent *getservbyport(int port, const char *proto) {
  static _Thread_local struct servent se;
  static _Thread_local char *aliases[2];
  int bits = proto_bit(proto);
  if (!bits)
    return NULL;
  int host = (int)ntohs((uint16_t)port);
  for (const struct svc *s = svctab; s->name; s++) {
    if (s->port == host && (s->protos & bits)) {
      se.s_name = (char *)s->name;
      aliases[0] = (char *)s->alias;
      aliases[1] = NULL;
      se.s_aliases = aliases;
      se.s_port = port;
      se.s_proto = (char *)(proto ? proto : (s->protos & PT) ? "tcp" : "udp");
      return &se;
    }
  }
  return NULL;
}

static _Thread_local int svc_idx, prot_idx;

void setservent(int stayopen) {
  (void)stayopen;
  svc_idx = 0;
}
void endservent(void) { svc_idx = 0; }
void sethostent(int stayopen) { (void)stayopen; }
void endhostent(void) {}
void setprotoent(int stayopen) {
  (void)stayopen;
  prot_idx = 0;
}
void endprotoent(void) { prot_idx = 0; }

struct servent *getservent(void) {
  static _Thread_local struct servent se;
  static _Thread_local char *aliases[2];
  /* each table row stands for its tcp and udp entries */
  int row = svc_idx / 2, which = svc_idx % 2;
  for (;; row++, which = 0) {
    if (!svctab[row].name)
      return NULL;
    for (; which < 2; which++)
      if (svctab[row].protos & (which ? PU : PT))
        goto found;
  }
found:
  svc_idx = row * 2 + which + 1;
  se.s_name = (char *)svctab[row].name;
  aliases[0] = (char *)svctab[row].alias;
  aliases[1] = NULL;
  se.s_aliases = aliases;
  se.s_port = (int)htons((uint16_t)svctab[row].port);
  se.s_proto = (char *)(which ? "udp" : "tcp");
  return &se;
}

static struct protoent *fill_proto(const struct prt *p) {
  static _Thread_local struct protoent pe;
  static _Thread_local char *aliases[2];
  pe.p_name = (char *)p->name;
  aliases[0] = (char *)p->alias;
  aliases[1] = NULL;
  pe.p_aliases = aliases;
  pe.p_proto = p->num;
  return &pe;
}

struct protoent *getprotobyname(const char *name) {
  for (const struct prt *p = prottab; p->name; p++)
    if (!strcmp(p->name, name) || (p->alias && !strcmp(p->alias, name)))
      return fill_proto(p);
  return NULL;
}

struct protoent *getprotobynumber(int num) {
  for (const struct prt *p = prottab; p->name; p++)
    if (p->num == num)
      return fill_proto(p);
  return NULL;
}

struct protoent *getprotoent(void) {
  if (!prottab[prot_idx].name)
    return NULL;
  return fill_proto(&prottab[prot_idx++]);
}

/* ---- getaddrinfo ---- */

const char *gai_strerror(int e) {
  switch (e) {
  case 0: return "Success";
  case EAI_BADFLAGS: return "Bad value for ai_flags";
  case EAI_NONAME: return "Name or service not known";
  case EAI_AGAIN: return "Temporary failure in name resolution";
  case EAI_FAIL: return "Non-recoverable failure in name resolution";
  case EAI_NODATA: return "No address associated with hostname";
  case EAI_FAMILY: return "ai_family not supported";
  case EAI_SOCKTYPE: return "ai_socktype not supported";
  case EAI_SERVICE: return "Servname not supported for ai_socktype";
  case EAI_ADDRFAMILY: return "Address family for hostname not supported";
  case EAI_MEMORY: return "Memory allocation failure";
  case EAI_SYSTEM: return "System error";
  case EAI_OVERFLOW: return "Argument buffer overflow";
  }
  return "Unknown error";
}

void freeaddrinfo(struct addrinfo *ai) {
  while (ai) {
    struct addrinfo *next = ai->ai_next;
    free(ai->ai_canonname);
    free(ai);
    ai = next;
  }
}

/* One resolved address. */
struct raddr {
  int family;            /* AF_INET / AF_INET6 */
  unsigned char a[16];
  unsigned scope;
};

typedef struct {
  struct addrinfo *head, *tail;
} alist;

static int alist_add(alist *l, const struct raddr *ra, int socktype, int protocol, int port, int flags) {
  size_t sz = ra->family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);
  struct addrinfo *ai = calloc(1, sizeof *ai + sizeof(struct sockaddr_in6));
  if (!ai)
    return -1;
  struct sockaddr *sa = (struct sockaddr *)(ai + 1);
  if (ra->family == AF_INET) {
    struct sockaddr_in *s4 = (struct sockaddr_in *)sa;
    s4->sin_family = AF_INET;
    s4->sin_port = htons((uint16_t)port);
    memcpy(&s4->sin_addr, ra->a, 4);
  } else {
    struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)sa;
    s6->sin6_family = AF_INET6;
    s6->sin6_port = htons((uint16_t)port);
    memcpy(&s6->sin6_addr, ra->a, 16);
    s6->sin6_scope_id = ra->scope;
  }
  ai->ai_flags = flags;
  ai->ai_family = ra->family;
  ai->ai_socktype = socktype;
  ai->ai_protocol = protocol;
  ai->ai_addrlen = (socklen_t)sz;
  ai->ai_addr = sa;
  if (l->tail)
    l->tail->ai_next = ai;
  else
    l->head = ai;
  l->tail = ai;
  return 0;
}

static int wsa_to_eai(int e) {
  switch (e) {
  case 11001: case 11004: return EAI_NONAME;
  case 11002: return EAI_AGAIN;
  case 11003: return EAI_FAIL;
  case 10047: return EAI_FAMILY;
  case 10044: return EAI_SOCKTYPE;
  case 8: case 10055: return EAI_MEMORY;
  case 10109: return EAI_SERVICE;   /* WSATYPE_NOT_FOUND */
  }
  return EAI_FAIL;
}

#define ALL_AI_FLAGS (AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_V4MAPPED | AI_ALL | AI_ADDRCONFIG | AI_NUMERICSERV)

/* Resolves a host name through Winsock; fills out[] (up to max). Returns the
 * count, or a negative EAI_ code. *canon gets the canonical name (malloc'd)
 * if known. */
static int resolve_name(const char *name, int family, struct raddr *out, int max, char **canon) {
  if (__px_ws_init() < 0)
    return EAI_FAIL;
  px_wchar *w = __px_utf8_to_w(name);
  if (!w)
    return EAI_MEMORY;
  ws_addrinfoW hints, *res = NULL;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = family == AF_INET ? WS_AF_INET : family == AF_INET6 ? WS_AF_INET6 : 0;
  hints.ai_flags = 2;   /* AI_CANONNAME */
  int e = ws_GetAddrInfoW(w, NULL, &hints, &res);
  free(w);
  if (e != 0)
    return wsa_to_eai(e);
  int n = 0;
  for (ws_addrinfoW *p = res; p && n < max; p = p->ai_next) {
    if (!p->ai_addr)
      continue;
    struct raddr *r = &out[n];
    memset(r, 0, sizeof *r);
    if (p->ai_addr->family == WS_AF_INET && p->ai_addrlen >= 8) {
      r->family = AF_INET;
      memcpy(r->a, p->ai_addr->data + 2, 4);
    } else if (p->ai_addr->family == WS_AF_INET6 && p->ai_addrlen >= 28) {
      r->family = AF_INET6;
      memcpy(r->a, p->ai_addr->data + 6, 16);
      memcpy(&r->scope, p->ai_addr->data + 22, 4);
    } else {
      continue;
    }
    /* skip duplicates (Winsock repeats addresses per socktype) */
    int dup = 0;
    for (int i = 0; i < n; i++)
      if (out[i].family == r->family && !memcmp(out[i].a, r->a, 16))
        dup = 1;
    if (dup)
      continue;
    n++;
  }
  if (res && res->ai_canonname && canon)
    *canon = __px_w_to_utf8(res->ai_canonname);
  ws_FreeAddrInfoW(res);
  if (n == 0)
    return EAI_NONAME;
  return n;
}

static int is_localhost(const char *n) {
  return !strcasecmp(n, "localhost") || !strcasecmp(n, "localhost.localdomain") ||
         !strcasecmp(n, "ip6-localhost") || !strcasecmp(n, "ip6-loopback");
}

int getaddrinfo(const char *restrict node, const char *restrict service, const struct addrinfo *restrict hints,
                struct addrinfo **restrict res) {
  int flags = 0, family = AF_UNSPEC, socktype = 0, protocol = 0;
  if (hints) {
    flags = hints->ai_flags;
    family = hints->ai_family;
    socktype = hints->ai_socktype;
    protocol = hints->ai_protocol;
  }
  if (flags & ~ALL_AI_FLAGS)
    return EAI_BADFLAGS;
  if ((flags & AI_CANONNAME) && !node)
    return EAI_BADFLAGS;
  if (family != AF_UNSPEC && family != AF_INET && family != AF_INET6)
    return EAI_FAMILY;
  if (socktype != 0 && socktype != SOCK_STREAM && socktype != SOCK_DGRAM && socktype != SOCK_RAW)
    return EAI_SOCKTYPE;
  if (node && !*node)
    node = NULL;
  if (service && !*service)
    service = NULL;
  if (!node && !service)
    return EAI_NONAME;

  /* the socket types and protocols to produce */
  struct {
    int type, proto;
  } kinds[3];
  int nk = 0;
  if (socktype == 0) {
    if (protocol == 0) {
      kinds[nk].type = SOCK_STREAM, kinds[nk++].proto = IPPROTO_TCP;
      kinds[nk].type = SOCK_DGRAM, kinds[nk++].proto = IPPROTO_UDP;
      kinds[nk].type = SOCK_RAW, kinds[nk++].proto = 0;
    } else if (protocol == IPPROTO_TCP) {
      kinds[nk].type = SOCK_STREAM, kinds[nk++].proto = IPPROTO_TCP;
    } else if (protocol == IPPROTO_UDP) {
      kinds[nk].type = SOCK_DGRAM, kinds[nk++].proto = IPPROTO_UDP;
    } else {
      kinds[nk].type = SOCK_RAW, kinds[nk++].proto = protocol;
    }
  } else {
    kinds[nk].type = socktype;
    kinds[nk++].proto = protocol ? protocol : socktype == SOCK_STREAM ? IPPROTO_TCP : socktype == SOCK_DGRAM ? IPPROTO_UDP : 0;
  }

  /* the service */
  int port = 0;
  int numeric_service = 0;
  if (service) {
    char *end;
    long v = strtol(service, &end, 10);
    if (*service && !*end && v >= 0) {
      if (v > 65535)
        return EAI_SERVICE;
      port = (int)v;
      numeric_service = 1;
    } else {
      if (flags & AI_NUMERICSERV)
        return EAI_NONAME;
      int bits = 0;
      for (int i = 0; i < nk; i++)
        bits |= kinds[i].type == SOCK_STREAM ? PT : kinds[i].type == SOCK_DGRAM ? PU : 0;
      const struct svc *s = svc_by_name(service, bits ? bits : (PT | PU));
      if (!s)
        return EAI_SERVICE;
      port = s->port;
      /* keep only the socket types the service exists for */
      int j = 0;
      for (int i = 0; i < nk; i++) {
        int b = kinds[i].type == SOCK_STREAM ? PT : kinds[i].type == SOCK_DGRAM ? PU : 0;
        if (b & s->protos)
          kinds[j++] = kinds[i];
      }
      nk = j;
      if (nk == 0)
        return EAI_SERVICE;
    }
  }
  (void)numeric_service;

  /* the addresses */
  struct raddr addrs[32];
  int na = 0;
  char *canon = NULL;
  if (!node) {
    struct raddr a4, a6;
    memset(&a4, 0, sizeof a4);
    memset(&a6, 0, sizeof a6);
    a4.family = AF_INET;
    a6.family = AF_INET6;
    if (!(flags & AI_PASSIVE)) {
      a4.a[0] = 127, a4.a[3] = 1;
      a6.a[15] = 1;
    }
    if (family != AF_INET6)
      addrs[na++] = a4;
    if (family != AF_INET)
      addrs[na++] = a6;
  } else {
    struct raddr r;
    memset(&r, 0, sizeof r);
    int numeric = 0;
    struct in_addr a4;
    if (inet_aton(node, &a4)) {
      r.family = AF_INET;
      memcpy(r.a, &a4, 4);
      numeric = 1;
    } else if (strchr(node, ':')) {
      char tmp[64];
      const char *pct = strchr(node, '%');
      size_t l = pct ? (size_t)(pct - node) : strlen(node);
      if (l < sizeof tmp) {
        memcpy(tmp, node, l);
        tmp[l] = 0;
        if (__px_inet_pton6(tmp, r.a)) {
          r.family = AF_INET6;
          numeric = 1;
          if (pct) {
            char *end;
            long sc = strtol(pct + 1, &end, 10);
            r.scope = *end || end == pct + 1 ? 0 : (unsigned)sc;
          }
        }
      }
    }
    if (numeric) {
      if (family == AF_INET && r.family == AF_INET6)
        return EAI_ADDRFAMILY;
      if (family == AF_INET6 && r.family == AF_INET) {
        if (!(flags & AI_V4MAPPED))
          return EAI_ADDRFAMILY;
        unsigned char m[16] = {0};
        m[10] = m[11] = 0xff;
        memcpy(m + 12, r.a, 4);
        memcpy(r.a, m, 16);
        r.family = AF_INET6;
      }
      addrs[na++] = r;
      if (flags & AI_CANONNAME)
        canon = strdup(node);
    } else if (flags & AI_NUMERICHOST) {
      return EAI_NONAME;
    } else if (is_localhost(node)) {
      struct raddr l4, l6;
      memset(&l4, 0, sizeof l4);
      memset(&l6, 0, sizeof l6);
      l4.family = AF_INET;
      l4.a[0] = 127, l4.a[3] = 1;
      l6.family = AF_INET6;
      l6.a[15] = 1;
      if (family != AF_INET6)
        addrs[na++] = l4;
      if (family != AF_INET)
        addrs[na++] = l6;
      if (flags & AI_CANONNAME)
        canon = strdup(node);
    } else {
      int n = resolve_name(node, family, addrs, 32, &canon);
      if (n < 0 && family == AF_INET6 && (flags & AI_V4MAPPED)) {
        n = resolve_name(node, AF_INET, addrs, 32, &canon);
        for (int i = 0; n > 0 && i < n; i++) {
          unsigned char m[16] = {0};
          m[10] = m[11] = 0xff;
          memcpy(m + 12, addrs[i].a, 4);
          memcpy(addrs[i].a, m, 16);
          addrs[i].family = AF_INET6;
        }
      }
      if (n < 0)
        return n;
      na = n;
      if (!(flags & AI_CANONNAME)) {
        free(canon);
        canon = NULL;
      } else if (!canon) {
        canon = strdup(node);
      }
    }
  }

  alist l = {0, 0};
  for (int i = 0; i < na; i++) {
    for (int k = 0; k < nk; k++) {
      if (alist_add(&l, &addrs[i], kinds[k].type, kinds[k].proto, port, 0) < 0) {
        freeaddrinfo(l.head);
        free(canon);
        return EAI_MEMORY;
      }
    }
  }
  if (!l.head) {
    free(canon);
    return EAI_NONAME;
  }
  if (flags & AI_CANONNAME)
    l.head->ai_canonname = canon;
  else
    free(canon);
  *res = l.head;
  return 0;
}

/* ---- getnameinfo ---- */

int getnameinfo(const struct sockaddr *restrict sa, socklen_t salen, char *restrict host, socklen_t hostlen,
                char *restrict serv, socklen_t servlen, int flags) {
  if (!sa || salen < 2)
    return EAI_FAMILY;
  struct raddr r;
  memset(&r, 0, sizeof r);
  int port;
  if (sa->sa_family == AF_INET) {
    if (salen < sizeof(struct sockaddr_in))
      return EAI_FAMILY;
    const struct sockaddr_in *s4 = (const struct sockaddr_in *)sa;
    r.family = AF_INET;
    memcpy(r.a, &s4->sin_addr, 4);
    port = ntohs(s4->sin_port);
  } else if (sa->sa_family == AF_INET6) {
    if (salen < sizeof(struct sockaddr_in6))
      return EAI_FAMILY;
    const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)sa;
    r.family = AF_INET6;
    memcpy(r.a, &s6->sin6_addr, 16);
    r.scope = s6->sin6_scope_id;
    port = ntohs(s6->sin6_port);
  } else {
    return EAI_FAMILY;
  }
  if (!host && !serv)
    return EAI_NONAME;
  if (host && hostlen) {
    char tmp[NI_MAXHOST];
    int have = 0;
    int loop = r.family == AF_INET ? r.a[0] == 127
                                   : (r.a[15] == 1 && !memcmp(r.a, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 15));
    if (!(flags & NI_NUMERICHOST)) {
      if (loop) {
        strcpy(tmp, "localhost");
        have = 1;
      } else if (__px_ws_init() == 0) {
        struct ws_sockaddr_storage w;
        memset(&w, 0, sizeof w);
        int wl;
        if (r.family == AF_INET) {
          w.family = WS_AF_INET;
          memcpy(w.data + 2, r.a, 4);
          memcpy(w.data, &(unsigned short){htons((uint16_t)port)}, 2);
          wl = 16;
        } else {
          w.family = WS_AF_INET6;
          memcpy(w.data, &(unsigned short){htons((uint16_t)port)}, 2);
          memcpy(w.data + 6, r.a, 16);
          memcpy(w.data + 22, &r.scope, 4);
          wl = 28;
        }
        px_wchar wh[NI_MAXHOST];
        if (ws_GetNameInfoW(&w, wl, wh, NI_MAXHOST, NULL, 0, (flags & NI_NAMEREQD) ? 0x04 : 0) == 0) {
          char *u = __px_w_to_utf8(wh);
          if (u) {
            const char *want_numeric = NULL;
            (void)want_numeric;
            if (strlen(u) < sizeof tmp) {
              strcpy(tmp, u);
              have = 1;
            }
            free(u);
          }
        }
      }
      if (have && (flags & NI_NOFQDN)) {
        char *dot = strchr(tmp, '.');
        if (dot)
          *dot = 0;
      }
      if (!have && (flags & NI_NAMEREQD))
        return EAI_NONAME;
    }
    if (!have) {
      if (r.family == AF_INET) {
        __px_inet_ntop4(r.a, tmp, sizeof tmp);
      } else {
        __px_inet_ntop6(r.a, tmp, sizeof tmp);
        if (r.scope) {
          size_t l = strlen(tmp);
          snprintf(tmp + l, sizeof tmp - l, "%%%u", r.scope);
        }
      }
    }
    if (strlen(tmp) + 1 > hostlen)
      return EAI_OVERFLOW;
    strcpy(host, tmp);
  }
  if (serv && servlen) {
    char tmp[NI_MAXSERV];
    const char *name = NULL;
    if (!(flags & NI_NUMERICSERV)) {
      const struct svc *s = NULL;
      for (const struct svc *q = svctab; q->name; q++)
        if (q->port == port && (q->protos & ((flags & NI_DGRAM) ? PU : PT))) {
          s = q;
          break;
        }
      if (s)
        name = s->name;
    }
    if (name)
      snprintf(tmp, sizeof tmp, "%s", name);
    else
      snprintf(tmp, sizeof tmp, "%d", port);
    if (strlen(tmp) + 1 > servlen)
      return EAI_OVERFLOW;
    strcpy(serv, tmp);
  }
  return 0;
}

/* ---- gethostby* ---- */

static int eai_to_herrno(int e) {
  switch (e) {
  case EAI_AGAIN: return TRY_AGAIN;
  case EAI_NONAME: return HOST_NOT_FOUND;
  case EAI_NODATA: return NO_DATA;
  default: return NO_RECOVERY;
  }
}

/* Builds a hostent inside buf from a name and an address list. */
static int build_hostent(struct hostent *h, char *buf, size_t buflen, const char *name, int af,
                         const unsigned char *addrs, int n) {
  int len = af == AF_INET ? 4 : 16;
  size_t need = sizeof(char *) * (size_t)(n + 1) + sizeof(char *) + (size_t)n * (size_t)len + strlen(name) + 1 + 16;
  if (buflen < need)
    return ERANGE;
  uintptr_t p = ((uintptr_t)buf + 7) & ~(uintptr_t)7;
  if (p + need > (uintptr_t)buf + buflen)
    return ERANGE;
  char **list = (char **)p;
  p += sizeof(char *) * (size_t)(n + 1);
  char **aliases = (char **)p;
  p += sizeof(char *);
  aliases[0] = NULL;
  char *data = (char *)p;
  for (int i = 0; i < n; i++) {
    memcpy(data + (size_t)i * (size_t)len, addrs + (size_t)i * 16, (size_t)len);
    list[i] = data + (size_t)i * (size_t)len;
  }
  list[n] = NULL;
  char *nm = data + (size_t)n * (size_t)len;
  strcpy(nm, name);
  h->h_name = nm;
  h->h_aliases = aliases;
  h->h_addrtype = af;
  h->h_length = len;
  h->h_addr_list = list;
  return 0;
}

int gethostbyname2_r(const char *name, int af, struct hostent *ret, char *buf, size_t buflen,
                     struct hostent **result, int *h_errnop) {
  *result = NULL;
  if (af != AF_INET && af != AF_INET6) {
    *h_errnop = NO_RECOVERY;
    return EAFNOSUPPORT;
  }
  struct addrinfo hints, *ai = NULL;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = af;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_CANONNAME;
  int e = getaddrinfo(name, NULL, &hints, &ai);
  if (e != 0) {
    *h_errnop = eai_to_herrno(e);
    return e == EAI_AGAIN ? EAGAIN : 0;
  }
  unsigned char addrs[32 * 16];
  int n = 0;
  for (struct addrinfo *p = ai; p && n < 32; p = p->ai_next) {
    if (af == AF_INET)
      memcpy(addrs + n * 16, &((struct sockaddr_in *)p->ai_addr)->sin_addr, 4);
    else
      memcpy(addrs + n * 16, &((struct sockaddr_in6 *)p->ai_addr)->sin6_addr, 16);
    n++;
  }
  const char *cn = ai->ai_canonname ? ai->ai_canonname : name;
  int rc = build_hostent(ret, buf, buflen, cn, af, addrs, n);
  freeaddrinfo(ai);
  if (rc) {
    *h_errnop = NETDB_INTERNAL;
    return rc;
  }
  *result = ret;
  return 0;
}

int gethostbyname_r(const char *name, struct hostent *ret, char *buf, size_t buflen, struct hostent **result,
                    int *h_errnop) {
  return gethostbyname2_r(name, AF_INET, ret, buf, buflen, result, h_errnop);
}

int gethostbyaddr_r(const void *addr, socklen_t len, int type, struct hostent *ret, char *buf, size_t buflen,
                    struct hostent **result, int *h_errnop) {
  *result = NULL;
  if ((type == AF_INET && len != 4) || (type == AF_INET6 && len != 16) || (type != AF_INET && type != AF_INET6)) {
    *h_errnop = NO_RECOVERY;
    return EAFNOSUPPORT;
  }
  union {
    struct sockaddr_in a4;
    struct sockaddr_in6 a6;
  } sa;
  memset(&sa, 0, sizeof sa);
  socklen_t sl;
  if (type == AF_INET) {
    sa.a4.sin_family = AF_INET;
    memcpy(&sa.a4.sin_addr, addr, 4);
    sl = sizeof sa.a4;
  } else {
    sa.a6.sin6_family = AF_INET6;
    memcpy(&sa.a6.sin6_addr, addr, 16);
    sl = sizeof sa.a6;
  }
  char name[NI_MAXHOST];
  int e = getnameinfo((struct sockaddr *)&sa, sl, name, sizeof name, NULL, 0, NI_NAMEREQD);
  if (e != 0) {
    *h_errnop = eai_to_herrno(e);
    return 0;
  }
  unsigned char a[16];
  memset(a, 0, sizeof a);
  memcpy(a, addr, len);
  int rc = build_hostent(ret, buf, buflen, name, type, a, 1);
  if (rc) {
    *h_errnop = NETDB_INTERNAL;
    return rc;
  }
  *result = ret;
  return 0;
}

#define HBUF 1024

struct hostent *gethostbyname2(const char *name, int af) {
  static _Thread_local struct hostent h;
  static _Thread_local char buf[HBUF];
  struct hostent *res;
  int herr = 0;
  int rc = gethostbyname2_r(name, af, &h, buf, sizeof buf, &res, &herr);
  if (rc || !res) {
    h_errno = herr ? herr : HOST_NOT_FOUND;
    return NULL;
  }
  return res;
}

struct hostent *gethostbyname(const char *name) { return gethostbyname2(name, AF_INET); }

struct hostent *gethostbyaddr(const void *addr, socklen_t len, int type) {
  static _Thread_local struct hostent h;
  static _Thread_local char buf[HBUF];
  struct hostent *res;
  int herr = 0;
  int rc = gethostbyaddr_r(addr, len, type, &h, buf, sizeof buf, &res, &herr);
  if (rc || !res) {
    h_errno = herr ? herr : HOST_NOT_FOUND;
    return NULL;
  }
  return res;
}

/* ---- interfaces ---- */

/* Only the loopback interface is described (Windows interface names are
 * GUIDs; there is no stable Linux-style name for the others). */
unsigned int if_nametoindex(const char *ifname) {
  if (ifname && !strcmp(ifname, "lo"))
    return 1;
  errno = ENODEV;
  return 0;
}

char *if_indextoname(unsigned int ifindex, char *ifname) {
  if (ifindex == 1) {
    strcpy(ifname, "lo");
    return ifname;
  }
  errno = ENXIO;
  return NULL;
}

struct if_nameindex *if_nameindex(void) {
  struct if_nameindex *r = calloc(2, sizeof *r);
  if (!r) {
    errno = ENOBUFS;
    return NULL;
  }
  r[0].if_index = 1;
  r[0].if_name = strdup("lo");
  return r;
}

void if_freenameindex(struct if_nameindex *p) {
  if (!p)
    return;
  for (struct if_nameindex *q = p; q->if_index; q++)
    free(q->if_name);
  free(p);
}
