/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* net_win.h - internal to net_*.c: Winsock declarations and the translation
 * helpers shared by the sockets, poll and name-resolution files.
 *
 * Winsock is reached through the import slots (__imp_NAME) rather than by
 * name: this layer defines socket, bind, connect... itself, and the names
 * would collide with ws2_32's exports. */
#ifndef _ANDOC_NET_WIN_H
#define _ANDOC_NET_WIN_H

#include <stdint.h>
#include "px_internal.h"

typedef uintptr_t WSOCKET;
#define WS_INVALID_SOCKET ((WSOCKET)~(uintptr_t)0)
#define WS_SOCKET_ERROR (-1)

/* Winsock address families / types / constants (Windows numbering) */
#define WS_AF_INET 2
#define WS_AF_INET6 23
#define WS_SOL_SOCKET 0xffff
#define WS_FIONREAD 0x4004667f
#define WS_FIONBIO 0x8004667e
#define WS_SIOCATMARK 0x40047307

#define WS_FD_READ 0x01
#define WS_FD_WRITE 0x02
#define WS_FD_OOB 0x04
#define WS_FD_ACCEPT 0x08
#define WS_FD_CONNECT 0x10
#define WS_FD_CLOSE 0x20

#define WSAEWOULDBLOCK_ 10035
#define WSAEINTR_ 10004

struct ws_sockaddr_storage {
  unsigned short family;
  char data[126];
};
typedef struct {
  unsigned int fd_count;
  WSOCKET fd_array[64];
} ws_fd_set;
typedef struct {
  int tv_sec;
  int tv_usec;
} ws_timeval;
typedef struct {
  unsigned short l_onoff;
  unsigned short l_linger;
} ws_linger;

typedef struct ws_addrinfoW {
  int ai_flags;
  int ai_family;
  int ai_socktype;
  int ai_protocol;
  size_t ai_addrlen;
  px_wchar *ai_canonname;
  struct ws_sockaddr_storage *ai_addr;
  struct ws_addrinfoW *ai_next;
} ws_addrinfoW;

extern void *__imp_WSAStartup, *__imp_WSAGetLastError, *__imp_WSASetLastError, *__imp_WSASocketW,
    *__imp_closesocket, *__imp_ioctlsocket, *__imp_bind, *__imp_listen, *__imp_accept, *__imp_connect,
    *__imp_send, *__imp_recv, *__imp_sendto, *__imp_recvfrom, *__imp_shutdown, *__imp_getsockopt,
    *__imp_setsockopt, *__imp_getsockname, *__imp_getpeername, *__imp_select, *__imp_WSAEventSelect,
    *__imp_GetAddrInfoW, *__imp_FreeAddrInfoW, *__imp_GetNameInfoW;

#define ws_WSAStartup ((int (*)(unsigned short, void *))__imp_WSAStartup)
#define ws_WSAGetLastError ((int (*)(void))__imp_WSAGetLastError)
#define ws_WSASetLastError ((void (*)(int))__imp_WSASetLastError)
#define ws_WSASocketW ((WSOCKET (*)(int, int, int, void *, unsigned, unsigned))__imp_WSASocketW)
#define ws_closesocket ((int (*)(WSOCKET))__imp_closesocket)
#define ws_ioctlsocket ((int (*)(WSOCKET, long, unsigned long *))__imp_ioctlsocket)
#define ws_bind ((int (*)(WSOCKET, const void *, int))__imp_bind)
#define ws_listen ((int (*)(WSOCKET, int))__imp_listen)
#define ws_accept ((WSOCKET (*)(WSOCKET, void *, int *))__imp_accept)
#define ws_connect ((int (*)(WSOCKET, const void *, int))__imp_connect)
#define ws_send ((int (*)(WSOCKET, const void *, int, int))__imp_send)
#define ws_recv ((int (*)(WSOCKET, void *, int, int))__imp_recv)
#define ws_sendto ((int (*)(WSOCKET, const void *, int, int, const void *, int))__imp_sendto)
#define ws_recvfrom ((int (*)(WSOCKET, void *, int, int, void *, int *))__imp_recvfrom)
#define ws_shutdown ((int (*)(WSOCKET, int))__imp_shutdown)
#define ws_getsockopt ((int (*)(WSOCKET, int, int, void *, int *))__imp_getsockopt)
#define ws_setsockopt ((int (*)(WSOCKET, int, int, const void *, int))__imp_setsockopt)
#define ws_getsockname ((int (*)(WSOCKET, void *, int *))__imp_getsockname)
#define ws_getpeername ((int (*)(WSOCKET, void *, int *))__imp_getpeername)
#define ws_select ((int (*)(int, ws_fd_set *, ws_fd_set *, ws_fd_set *, const ws_timeval *))__imp_select)
#define ws_WSAEventSelect ((int (*)(WSOCKET, HANDLE, long))__imp_WSAEventSelect)
#define ws_GetAddrInfoW \
  ((int (*)(const px_wchar *, const px_wchar *, const ws_addrinfoW *, ws_addrinfoW **))__imp_GetAddrInfoW)
#define ws_FreeAddrInfoW ((void (*)(ws_addrinfoW *))__imp_FreeAddrInfoW)
#define ws_GetNameInfoW \
  ((int (*)(const void *, int, px_wchar *, unsigned, px_wchar *, unsigned, int))__imp_GetNameInfoW)

/* net_sock.c */
int __px_ws_init(void);                        /* WSAStartup once; 0 or -1 with errno */
int __px_errno_from_wsa(int wsaerr);           /* Winsock error -> Linux errno */
/* Linux sockaddr (AF_INET/AF_INET6) <-> Winsock; the first returns the
 * Winsock length or -1 with errno set. */
int __px_sa_to_win(const void *sa, unsigned len, struct ws_sockaddr_storage *w);
void __px_sa_from_win(const void *w, int wlen, void *out, unsigned *outlen);
/* Monotonic milliseconds. */
unsigned long long __px_now_ms(void);
/* Waits for one of h[0..n) or a signal; returns the index signalled, -1 on
 * timeout (ms < 0 waits forever), or -2 with errno = EINTR when a handler ran
 * (poll semantics) / -3 when only SA_RESTART handlers ran (caller restarts). */
int __px_wait_sig(const HANDLE *h, int n, long ms, int restart_ok);

/* net_inet.c */
int __px_inet_pton4(const char *s, unsigned char *out);
int __px_inet_pton6(const char *s, unsigned char *out);
const char *__px_inet_ntop4(const unsigned char *a, char *buf, unsigned size);
const char *__px_inet_ntop6(const unsigned char *a, char *buf, unsigned size);

#endif
