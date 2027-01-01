/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* net_priv.h - internal to net_*.c: the socket object and shared helpers. */
#ifndef _ANDOC_NET_PRIV_H
#define _ANDOC_NET_PRIV_H

#include <sys/un.h>
#include "net_win.h"

/* The private data (px_file.priv) of a socket description. */
#define UNIX_MAGIC "ANDOC-UNIX-SOCKET 1\n"

typedef struct nsock {
  WSOCKET s;
  HANDLE ev;                       /* WSAEventSelect event (manual reset) */
  int domain, type, protocol;      /* as the program sees them (Linux values) */
  int bound, listening, connecting, connected;
  int so_err;                      /* pending error (errno) for SO_ERROR */
  unsigned long rcvtimeo, sndtimeo;   /* milliseconds, 0 = none */
  int reuseaddr, reuseport, passcred;
  int shut_rd, shut_wr;
  /* AF_UNIX emulation */
  int is_unix, abstract_ns;
  px_wchar *upath_w;               /* socket file of a bound unix socket */
  struct sockaddr_un sname, pname; /* own / peer name */
  unsigned snamelen, pnamelen;
  unsigned char secret[16];
  int peer_pid;
} nsock;

extern const px_fdops __px_sock_ops;

/* net_sock.c: transfers on an open socket description. */
long __px_sock_recv(px_file *f, nsock *ns, void *buf, size_t n, int flags, void *from, unsigned *fromlen,
                    int *trunc);
long __px_sock_send(px_file *f, nsock *ns, const void *buf, size_t n, int flags, const void *to,
                    unsigned tolen);

#endif
