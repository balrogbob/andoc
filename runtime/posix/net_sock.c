/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* net_sock.c - BSD sockets over Winsock, and the emulated AF_UNIX stream
 * sockets.
 *
 * socket, socketpair, bind, listen, accept, accept4, connect, send, recv,
 * sendto, recvfrom, sendmsg, recvmsg, shutdown, getsockopt, setsockopt,
 * getsockname, getpeername.
 *
 * A socket fd is a px_file of kind PX_FD_SOCKET whose h is the SOCKET and
 * whose priv is an `nsock`. The Winsock socket is *always* non-blocking and
 * has a WSAEventSelect event; blocking calls are emulated by waiting for that
 * event together with the signal event (so signals interrupt them) and
 * retrying. O_NONBLOCK / MSG_DONTWAIT then simply mean "don't wait".
 *
 * AF_UNIX (SOCK_STREAM only): a loopback TCP socket plus a file. bind(path)
 * binds the real socket to 127.0.0.1:0 and creates `path` (hidden attribute
 * SYSTEM) holding a magic line, the port and a random secret; connect(path)
 * reads that file, connects to the port and sends the secret and its pid as
 * the first 20 bytes; accept() checks them and drops connections with a wrong
 * secret. Abstract names live as files under %TEMP%\andoc-abstract\, removed
 * when the socket is closed. */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include "net_priv.h"

BOOLEAN SystemFunction036(void *buf, ULONG len);   /* RtlGenRandom, advapi32 */

/* ---- Winsock start, errors, time ---- */

static INIT_ONCE ws_once;
static int ws_ok;

static BOOL ws_init_cb(PINIT_ONCE o, PVOID p, PVOID *ctx) {
  (void)o;
  (void)p;
  (void)ctx;
  char wsadata[512];
  ws_ok = ws_WSAStartup(0x0202, wsadata) == 0;
  return TRUE;
}

int __px_ws_init(void) {
  InitOnceExecuteOnce(&ws_once, ws_init_cb, NULL, NULL);
  if (!ws_ok) {
    errno = ENETDOWN;
    return -1;
  }
  return 0;
}

int __px_errno_from_wsa(int e) {
  switch (e) {
  case 0: return 0;
  case 10004: return EINTR;
  case 10009: return EBADF;
  case 10013: return EACCES;
  case 10014: return EFAULT;
  case 10022: return EINVAL;
  case 10024: return EMFILE;
  case 10035: return EAGAIN;
  case 10036: return EINPROGRESS;
  case 10037: return EALREADY;
  case 10038: return ENOTSOCK;
  case 10039: return EDESTADDRREQ;
  case 10040: return EMSGSIZE;
  case 10041: return EPROTOTYPE;
  case 10042: return ENOPROTOOPT;
  case 10043: return EPROTONOSUPPORT;
  case 10044: return ESOCKTNOSUPPORT;
  case 10045: return EOPNOTSUPP;
  case 10046: return EPFNOSUPPORT;
  case 10047: return EAFNOSUPPORT;
  case 10048: return EADDRINUSE;
  case 10049: return EADDRNOTAVAIL;
  case 10050: return ENETDOWN;
  case 10051: return ENETUNREACH;
  case 10052: return ENETRESET;
  case 10053: return ECONNABORTED;
  case 10054: return ECONNRESET;
  case 10055: return ENOBUFS;
  case 10056: return EISCONN;
  case 10057: return ENOTCONN;
  case 10058: return ESHUTDOWN;
  case 10060: return ETIMEDOUT;
  case 10061: return ECONNREFUSED;
  case 10062: return ELOOP;
  case 10063: return ENAMETOOLONG;
  case 10064: return EHOSTDOWN;
  case 10065: return EHOSTUNREACH;
  case 10066: return ENOTEMPTY;
  case 10093: return ENETDOWN;
  case 10101: return ESHUTDOWN;
  case 11001: case 11004: return ENOENT;
  case 11002: return EAGAIN;
  default:
    return e < 10000 ? __px_errno_from_win32((unsigned long)e) : EIO;
  }
}

static int wsa_fail(void) {
  /* (a temporary: `errno = f(ptr_call())` loses the store in this compiler) */
  int e = __px_errno_from_wsa(ws_WSAGetLastError());
  errno = e;
  return -1;
}

unsigned long long __px_now_ms(void) {
  static LARGE_INTEGER freq;
  LARGE_INTEGER c;
  if (!freq.QuadPart)
    QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&c);
  return (unsigned long long)(c.QuadPart / freq.QuadPart) * 1000ull +
         (unsigned long long)(c.QuadPart % freq.QuadPart) * 1000ull / (unsigned long long)freq.QuadPart;
}

int __px_wait_sig(const HANDLE *h, int n, long ms, int restart_ok) {
  HANDLE hs[64];
  if (n > 63)
    n = 63;
  for (int i = 0; i < n; i++)
    hs[i] = h[i];
  hs[n] = __px_sig_event();
  DWORD r = WaitForMultipleObjects((DWORD)n + 1, hs, FALSE, ms < 0 ? INFINITE : (DWORD)ms);
  if (r == WAIT_TIMEOUT)
    return -1;
  if (r == WAIT_FAILED) {
    __px_set_errno_win32(GetLastError());
    return -2;
  }
  int idx = (int)(r - WAIT_OBJECT_0);
  if (idx < n)
    return idx;
  /* the signal event */
  int c = __px_sig_check();
  if (c == 2 || (c == 1 && !restart_ok)) {
    errno = EINTR;
    return -2;
  }
  if (c == 0)
    Sleep(1);   /* signalled but nothing deliverable to run: don't spin */
  return -3;
}

/* ---- addresses ---- */

int __px_sa_to_win(const void *sa, unsigned len, struct ws_sockaddr_storage *w) {
  if (len < 2) {
    errno = EINVAL;
    return -1;
  }
  unsigned short fam;
  memcpy(&fam, sa, 2);
  memset(w, 0, sizeof *w);
  if (fam == AF_INET) {
    if (len < sizeof(struct sockaddr_in)) {
      errno = EINVAL;
      return -1;
    }
    memcpy(w, sa, sizeof(struct sockaddr_in));
    w->family = WS_AF_INET;
    return (int)sizeof(struct sockaddr_in);
  }
  if (fam == AF_INET6) {
    if (len < sizeof(struct sockaddr_in6)) {
      errno = EINVAL;
      return -1;
    }
    memcpy(w, sa, sizeof(struct sockaddr_in6));
    w->family = WS_AF_INET6;
    return (int)sizeof(struct sockaddr_in6);
  }
  errno = EAFNOSUPPORT;
  return -1;
}

void __px_sa_from_win(const void *w, int wlen, void *out, unsigned *outlen) {
  unsigned char tmp[128];
  if (wlen > (int)sizeof tmp)
    wlen = (int)sizeof tmp;
  memcpy(tmp, w, (size_t)wlen);
  unsigned short fam = *(unsigned short *)tmp;
  if (fam == WS_AF_INET)
    fam = AF_INET;
  else if (fam == WS_AF_INET6)
    fam = AF_INET6;
  memcpy(tmp, &fam, 2);
  unsigned cap = outlen ? *outlen : 0;
  if (out && cap)
    memcpy(out, tmp, cap < (unsigned)wlen ? cap : (unsigned)wlen);
  if (outlen)
    *outlen = (unsigned)wlen;
}

/* ---- the socket object ---- */

static long sock_read(px_file *f, void *buf, size_t n);
static long sock_write(px_file *f, const void *buf, size_t n);
static int sock_close(px_file *f);
static int sock_poll(px_file *f, int events, HANDLE *wh);
static int sock_ioctl(px_file *f, unsigned long req, void *arg);

const px_fdops __px_sock_ops = {
  .read = sock_read,
  .write = sock_write,
  .close = sock_close,
  .poll = sock_poll,
  .ioctl = sock_ioctl,
};

#define EVMASK (WS_FD_READ | WS_FD_WRITE | WS_FD_OOB | WS_FD_ACCEPT | WS_FD_CONNECT | WS_FD_CLOSE)

/* Wraps an existing Winsock socket in a new description (not yet in the fd
 * table). Takes over s. NULL with errno on failure (s is closed). */
static px_file *sock_wrap(WSOCKET s, int domain, int type, int protocol, int flags) {
  nsock *ns = calloc(1, sizeof *ns);
  px_file *f = NULL;
  if (ns) {
    ns->ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    f = ns->ev ? __px_fdesc_new(PX_FD_SOCKET, (HANDLE)s, O_RDWR | (flags & O_NONBLOCK)) : NULL;
  }
  if (!f) {
    if (ns && ns->ev)
      CloseHandle(ns->ev);
    free(ns);
    ws_closesocket(s);
    errno = ENOMEM;
    return NULL;
  }
  SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
  ns->s = s;
  ns->domain = domain;
  ns->type = type;
  ns->protocol = protocol;
  unsigned long one = 1;
  ws_WSAEventSelect(s, ns->ev, EVMASK);   /* also makes the socket non-blocking */
  ws_ioctlsocket(s, (long)WS_FIONBIO, &one);
  f->ops = &__px_sock_ops;
  f->priv = ns;
  return f;
}

static int sock_close(px_file *f) {
  nsock *ns = f->priv;
  if (!ns)
    return 0;
  if (ns->s != WS_INVALID_SOCKET) {
    ws_WSAEventSelect(ns->s, NULL, 0);
    ws_closesocket(ns->s);
  }
  if (ns->ev)
    CloseHandle(ns->ev);
  if (ns->upath_w) {
    if (ns->abstract_ns)
      DeleteFileW(ns->upath_w);
    free(ns->upath_w);
  }
  free(ns);
  f->priv = NULL;
  f->h = INVALID_HANDLE_VALUE;
  return 0;
}

/* The socket behind fd (reference held in *fp), or NULL with errno. */
static nsock *get_sock(int fd, px_file **fp) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return NULL;
  if (f->kind != PX_FD_SOCKET || f->ops != &__px_sock_ops || !f->priv) {
    __px_fdesc_unref(f);
    errno = ENOTSOCK;
    return NULL;
  }
  *fp = f;
  return f->priv;
}

/* A socket-like description that is not a Winsock socket (BX connections):
 * kind PX_FD_SOCKET with its own ops supplying send/recv. Reference held. */
static px_file *get_osock(int fd) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return NULL;
  if (f->kind == PX_FD_SOCKET && f->ops != &__px_sock_ops && f->ops && f->ops->send && f->ops->recv)
    return f;
  __px_fdesc_unref(f);
  return NULL;
}

/* sendmsg/recvmsg on such a description, through one buffer */
static long osock_msg(px_file *f, const struct msghdr *msg, int flags, int out) {
  size_t total = 0;
  for (size_t i = 0; i < msg->msg_iovlen; i++)
    total += msg->msg_iov[i].iov_len;
  char *tmp = malloc(total ? total : 1);
  if (!tmp) {
    errno = ENOMEM;
    return -1;
  }
  long r;
  size_t o = 0;
  if (out) {
    for (size_t i = 0; i < msg->msg_iovlen; i++) {
      memcpy(tmp + o, msg->msg_iov[i].iov_base, msg->msg_iov[i].iov_len);
      o += msg->msg_iov[i].iov_len;
    }
    r = f->ops->send(f, tmp, total, flags);
  } else {
    r = f->ops->recv(f, tmp, total, flags);
    for (size_t i = 0; r > 0 && i < msg->msg_iovlen && o < (size_t)r; i++) {
      size_t k = msg->msg_iov[i].iov_len;
      if (k > (size_t)r - o)
        k = (size_t)r - o;
      memcpy(msg->msg_iov[i].iov_base, tmp + o, k);
      o += k;
    }
  }
  free(tmp);
  return r;
}

/* The built-in X server (bx_chan.c) registers the AF_UNIX connect hook from
 * a constructor; this reference links it into programs that use sockets. */
extern char __bx_link_anchor;
char *const __px_bx_anchor_ref = &__bx_link_anchor;

/* Waits for the socket's event, a signal, or the deadline (absolute ms, 0 =
 * none). Returns 0: try again; -1: errno set (EINTR); 1: the deadline passed. */
static int ns_wait(nsock *ns, unsigned long long deadline) {
  long ms = 100;   /* never wait long on an edge-triggered event alone */
  if (deadline) {
    unsigned long long now = __px_now_ms();
    if (now >= deadline)
      return 1;
    if (deadline - now < (unsigned long long)ms)
      ms = (long)(deadline - now);
  }
  HANDLE h = ns->ev;
  int r = __px_wait_sig(&h, 1, ms, 1);
  if (r == -2)
    return -1;
  return 0;
}

/* ---- non-blocking connect bookkeeping ---- */

/* 1 connected, 0 still in progress, -1 failed (ns->so_err set). */
static int update_connect(nsock *ns) {
  if (!ns->connecting)
    return ns->connected ? 1 : 0;
  ws_fd_set w, e;
  ws_timeval tv = {0, 0};
  w.fd_count = e.fd_count = 1;
  w.fd_array[0] = e.fd_array[0] = ns->s;
  ws_select(0, NULL, &w, &e, &tv);
  if (e.fd_count) {
    int werr = 0, len = sizeof werr;
    ws_getsockopt(ns->s, (int)WS_SOL_SOCKET, 0x1007, &werr, &len);
    ns->so_err = werr ? __px_errno_from_wsa(werr) : ECONNREFUSED;
    ns->connecting = 0;
    return -1;
  }
  if (w.fd_count) {
    ns->connecting = 0;
    ns->connected = 1;
    return 1;
  }
  return 0;
}

/* ---- socket(), socketpair() ---- */

static int sock_create_raw(int domain, int type, int protocol, int *wfam_out, WSOCKET *out) {
  int wfam = domain == AF_INET ? WS_AF_INET : domain == AF_INET6 ? WS_AF_INET6 : 0;
  if (!wfam) {
    errno = EAFNOSUPPORT;
    return -1;
  }
  int wtype = type;   /* SOCK_STREAM 1, SOCK_DGRAM 2, SOCK_RAW 3, SOCK_SEQPACKET 5 match */
  if (type != SOCK_STREAM && type != SOCK_DGRAM && type != SOCK_RAW && type != SOCK_SEQPACKET) {
    errno = EINVAL;
    return -1;
  }
  WSOCKET s = ws_WSASocketW(wfam, wtype, protocol, NULL, 0, 0x01 /*OVERLAPPED*/ | 0x80 /*NO_HANDLE_INHERIT*/);
  if (s == WS_INVALID_SOCKET)
    s = ws_WSASocketW(wfam, wtype, protocol, NULL, 0, 0x01);
  if (s == WS_INVALID_SOCKET)
    return wsa_fail();
  if (domain == AF_INET6) {
    int off = 0;   /* Linux default: dual stack */
    ws_setsockopt(s, 41, 27, &off, sizeof off);
  }
  *wfam_out = wfam;
  *out = s;
  return 0;
}

static int install(px_file *f, int type) {
  int fd = __px_fd_install(f, 0, (type & SOCK_CLOEXEC) != 0);
  if (fd < 0)
    __px_fdesc_unref(f);
  return fd;
}

int socket(int domain, int type, int protocol) {
  if (__px_ws_init() < 0)
    return -1;
  int flags = type & (SOCK_CLOEXEC | SOCK_NONBLOCK);
  int base = type & ~(SOCK_CLOEXEC | SOCK_NONBLOCK);
  int unx = 0;
  if (domain == AF_UNIX) {
    if (base != SOCK_STREAM) {
      errno = base == SOCK_DGRAM || base == SOCK_SEQPACKET ? ENOTSUP : EINVAL;
      return -1;
    }
    if (protocol != 0) {
      errno = EPROTONOSUPPORT;
      return -1;
    }
    unx = 1;
  }
  int wf;
  WSOCKET s;
  if (sock_create_raw(unx ? AF_INET : domain, base, unx ? 0 : protocol, &wf, &s) < 0)
    return -1;
  px_file *f = sock_wrap(s, domain, base, protocol, flags & SOCK_NONBLOCK ? O_NONBLOCK : 0);
  if (!f)
    return -1;
  ((nsock *)f->priv)->is_unix = unx;
  return install(f, flags);
}

/* A connected loopback TCP pair (for socketpair); 0 or -1 with errno. */
static int tcp_pair(WSOCKET out[2]) {
  int wf;
  WSOCKET l, c;
  if (sock_create_raw(AF_INET, SOCK_STREAM, 0, &wf, &l) < 0)
    return -1;
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = WS_AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int alen = sizeof a;
  if (ws_bind(l, &a, sizeof a) < 0 || ws_listen(l, 1) < 0 || ws_getsockname(l, &a, &alen) < 0) {
    wsa_fail();
    ws_closesocket(l);
    return -1;
  }
  if (sock_create_raw(AF_INET, SOCK_STREAM, 0, &wf, &c) < 0) {
    ws_closesocket(l);
    return -1;
  }
  unsigned long one = 1;
  ws_ioctlsocket(c, (long)WS_FIONBIO, &one);
  ws_ioctlsocket(l, (long)WS_FIONBIO, &one);
  ws_connect(c, &a, sizeof a);   /* WOULDBLOCK; completes via the listen queue */
  struct sockaddr_in me;
  int melen = sizeof me;
  unsigned long long deadline = __px_now_ms() + 5000;
  WSOCKET srv = WS_INVALID_SOCKET;
  for (;;) {
    /* wait for c's local address to exist: it is bound by connect */
    if (ws_getsockname(c, &me, &melen) == 0 && me.sin_port != 0)
      break;
    if (__px_now_ms() > deadline)
      break;
    Sleep(1);
  }
  while (__px_now_ms() < deadline) {
    struct sockaddr_in peer;
    int plen = sizeof peer;
    WSOCKET s = ws_accept(l, &peer, &plen);
    if (s == WS_INVALID_SOCKET) {
      if (ws_WSAGetLastError() == WSAEWOULDBLOCK_) {
        Sleep(1);
        continue;
      }
      break;
    }
    if (peer.sin_port == me.sin_port && peer.sin_addr.s_addr == me.sin_addr.s_addr) {
      srv = s;
      break;
    }
    ws_closesocket(s);   /* somebody else connected: not ours */
  }
  ws_closesocket(l);
  if (srv == WS_INVALID_SOCKET) {
    ws_closesocket(c);
    errno = ECONNABORTED;
    return -1;
  }
  out[0] = c;
  out[1] = srv;
  return 0;
}

int socketpair(int domain, int type, int protocol, int sv[2]) {
  if (__px_ws_init() < 0)
    return -1;
  int flags = type & (SOCK_CLOEXEC | SOCK_NONBLOCK);
  int base = type & ~(SOCK_CLOEXEC | SOCK_NONBLOCK);
  if (domain != AF_UNIX) {
    errno = EOPNOTSUPP;
    return -1;
  }
  if (base != SOCK_STREAM) {
    errno = base == SOCK_DGRAM || base == SOCK_SEQPACKET ? ENOTSUP : EINVAL;
    return -1;
  }
  if (protocol != 0) {
    errno = EPROTONOSUPPORT;
    return -1;
  }
  WSOCKET p[2];
  if (tcp_pair(p) < 0)
    return -1;
  px_file *f0 = sock_wrap(p[0], AF_UNIX, SOCK_STREAM, 0, flags & SOCK_NONBLOCK ? O_NONBLOCK : 0);
  if (!f0) {
    ws_closesocket(p[1]);
    return -1;
  }
  px_file *f1 = sock_wrap(p[1], AF_UNIX, SOCK_STREAM, 0, flags & SOCK_NONBLOCK ? O_NONBLOCK : 0);
  if (!f1) {
    __px_fdesc_unref(f0);
    return -1;
  }
  nsock *a = f0->priv, *b = f1->priv;
  a->is_unix = b->is_unix = 1;
  a->connected = b->connected = 1;
  a->peer_pid = b->peer_pid = (int)GetCurrentProcessId();
  int fd0 = install(f0, flags);
  if (fd0 < 0) {
    __px_fdesc_unref(f1);
    return -1;
  }
  int fd1 = install(f1, flags);
  if (fd1 < 0) {
    close(fd0);
    return -1;
  }
  sv[0] = fd0;
  sv[1] = fd1;
  return 0;
}

/* ---- AF_UNIX emulation ---- */

#define HANDSHAKE_LEN 20

static void hex16(const unsigned char *s, char *out) {
  static const char d[] = "0123456789abcdef";
  for (int i = 0; i < 16; i++) {
    out[2 * i] = d[s[i] >> 4];
    out[2 * i + 1] = d[s[i] & 15];
  }
  out[32] = 0;
}

static int unhex16(const char *s, unsigned char *out) {
  for (int i = 0; i < 16; i++) {
    int v = 0;
    for (int j = 0; j < 2; j++) {
      char c = s[2 * i + j];
      int x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
      if (x < 0)
        return -1;
      v = v * 16 + x;
    }
    out[i] = (unsigned char)v;
  }
  return 0;
}

/* The Windows path of a sockaddr_un: pathname (via __px_path_w) or abstract
 * (a file named by a hash under %TEMP%\andoc-abstract). *abstract is set. */
static px_wchar *unix_wpath(const struct sockaddr_un *su, unsigned len, int *abstract, int create_dir) {
  if (len < 2 || len > sizeof *su) {
    errno = EINVAL;
    return NULL;
  }
  unsigned plen = len - 2;
  if (plen == 0) {
    errno = EINVAL;
    return NULL;
  }
  if (su->sun_path[0] == 0) {
    *abstract = 1;
    unsigned long long h1 = 1469598103934665603ull, h2 = 0x9e3779b97f4a7c15ull;
    for (unsigned i = 1; i < plen; i++) {
      unsigned char c = (unsigned char)su->sun_path[i];
      h1 = (h1 ^ c) * 1099511628211ull;
      h2 = (h2 + c + 0x7f4a7c15u) * 0xff51afd7ed558ccdull;
      h2 ^= h2 >> 29;
    }
    px_wchar tmp[300];
    DWORD n = GetTempPathW(260, tmp);
    if (n == 0 || n > 260) {
      errno = ENAMETOOLONG;
      return NULL;
    }
    static const px_wchar sub[] = u"andoc-abstract";
    size_t o = n;
    if (tmp[o - 1] != '\\' && tmp[o - 1] != '/')
      tmp[o++] = '\\';
    for (const px_wchar *p = sub; *p; p++)
      tmp[o++] = *p;
    tmp[o] = 0;
    if (create_dir)
      CreateDirectoryW(tmp, NULL);
    tmp[o++] = '\\';
    static const char dg[] = "0123456789abcdef";
    for (int i = 15; i >= 0; i--)
      tmp[o++] = (px_wchar)dg[(h1 >> (4 * i)) & 15];
    for (int i = 15; i >= 0; i--)
      tmp[o++] = (px_wchar)dg[(h2 >> (4 * i)) & 15];
    tmp[o++] = '-';
    tmp[o++] = (px_wchar)dg[(plen >> 4) & 15];
    tmp[o++] = (px_wchar)dg[plen & 15];
    tmp[o] = 0;
    return __px_wdup(tmp);
  }
  *abstract = 0;
  char path[sizeof su->sun_path + 1];
  size_t l = 0;
  while (l < plen && su->sun_path[l])
    l++;
  memcpy(path, su->sun_path, l);
  path[l] = 0;
  return __px_path_w(path);
}

static void unix_name(struct sockaddr_un *out, unsigned *outlen, const struct sockaddr_un *su, unsigned len) {
  memset(out, 0, sizeof *out);
  memcpy(out, su, len > sizeof *out ? sizeof *out : len);
  *outlen = len > sizeof *out ? (unsigned)sizeof *out : len;
  if (*outlen > 2 && out->sun_path[0] != 0) {
    /* a pathname: as Linux reports it, up to and including the NUL */
    unsigned pl = (unsigned)strnlen(out->sun_path, *outlen - 2);
    *outlen = 2 + pl + (2 + pl < sizeof *out ? 1 : 0);
  }
}

/* Reads the socket file: port and secret. 0 ok; -1 with errno. */
static int unix_read_file(const px_wchar *w, int *port, unsigned char secret[16], int *pid) {
  HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) {
    __px_fail_win32();
    return -1;
  }
  char buf[128];
  DWORD n = 0;
  BOOL ok = ReadFile(h, buf, sizeof buf - 1, &n, NULL);
  CloseHandle(h);
  if (!ok || n < sizeof UNIX_MAGIC - 1 || memcmp(buf, UNIX_MAGIC, sizeof UNIX_MAGIC - 1) != 0) {
    errno = ECONNREFUSED;   /* a regular file */
    return -1;
  }
  buf[n] = 0;
  char *p = buf + sizeof UNIX_MAGIC - 1;
  int pt = 0;
  while (*p >= '0' && *p <= '9')
    pt = pt * 10 + (*p++ - '0');
  if (*p != '\n' || pt <= 0 || pt > 65535 || strlen(p + 1) < 32 || unhex16(p + 1, secret) < 0) {
    errno = ECONNREFUSED;
    return -1;
  }
  *port = pt;
  if (pid) {
    char *q = p + 1 + 32;
    int v = 0;
    if (*q == '\n')
      q++;
    while (*q >= '0' && *q <= '9')
      v = v * 10 + (*q++ - '0');
    *pid = v;
  }
  return 0;
}

/* Creates the socket file for ns (bound to loopback port). */
static int unix_create_file(nsock *ns, const px_wchar *w, int port, int stale_ok) {
  SystemFunction036(ns->secret, 16);
  char content[128];
  char hx[33];
  hex16(ns->secret, hx);
  int len = 0;
  memcpy(content, UNIX_MAGIC, sizeof UNIX_MAGIC - 1);
  len = (int)sizeof UNIX_MAGIC - 1;
  char num[16];
  int nl = 0;
  int v = port;
  while (v) {
    num[nl++] = (char)('0' + v % 10);
    v /= 10;
  }
  while (nl)
    content[len++] = num[--nl];
  content[len++] = '\n';
  memcpy(content + len, hx, 32);
  len += 32;
  content[len++] = '\n';
  {
    char pn[16];
    int pl = 0;
    unsigned pidv = (unsigned)GetCurrentProcessId();
    while (pidv) {
      pn[pl++] = (char)('0' + pidv % 10);
      pidv /= 10;
    }
    while (pl)
      content[len++] = pn[--pl];
    content[len++] = '\n';
  }
  for (int attempt = 0; attempt < 2; attempt++) {
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_SYSTEM, NULL);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD wr;
      BOOL ok = WriteFile(h, content, (DWORD)len, &wr, NULL);
      CloseHandle(h);
      if (!ok) {
        DeleteFileW(w);
        return __px_fail_win32();
      }
      return 0;
    }
    DWORD e = GetLastError();
    if (e == 80 /*FILE_EXISTS*/ || e == 183 /*ALREADY_EXISTS*/) {
      if (attempt == 0 && stale_ok) {
        /* an abstract name left behind: stale unless something listens */
        int p2;
        unsigned char s2[16];
        int alive = 0;
        if (unix_read_file(w, &p2, s2, NULL) == 0) {
          int wf;
          WSOCKET t;
          if (sock_create_raw(AF_INET, SOCK_STREAM, 0, &wf, &t) == 0) {
            struct sockaddr_in a;
            memset(&a, 0, sizeof a);
            a.sin_family = WS_AF_INET;
            a.sin_port = htons((unsigned short)p2);
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            unsigned long blocking = 0;
            ws_ioctlsocket(t, (long)WS_FIONBIO, &blocking);
            alive = ws_connect(t, &a, sizeof a) == 0;
            ws_closesocket(t);
          }
        }
        if (!alive) {
          DeleteFileW(w);
          continue;
        }
      }
      errno = EADDRINUSE;
      return -1;
    }
    __px_set_errno_win32(e);
    return -1;
  }
  errno = EADDRINUSE;
  return -1;
}

/* Reads exactly n bytes from a fresh accepted/connected socket for at most
 * ms milliseconds; 0 ok, -1 on timeout/error/EOF. */
static int read_exact(nsock *ns, void *buf, int n, long ms) {
  unsigned long long dl = __px_now_ms() + (unsigned long long)ms;
  int got = 0;
  while (got < n) {
    ResetEvent(ns->ev);
    int r = ws_recv(ns->s, (char *)buf + got, n - got, 0);
    if (r > 0) {
      got += r;
      continue;
    }
    if (r == 0)
      return -1;
    if (ws_WSAGetLastError() != WSAEWOULDBLOCK_)
      return -1;
    if (__px_now_ms() >= dl)
      return -1;
    HANDLE h = ns->ev;
    unsigned long long now = __px_now_ms();
    long wait = (long)(dl > now ? dl - now : 0);
    if (wait > 50)
      wait = 50;
    WaitForMultipleObjects(1, &h, FALSE, (DWORD)wait);
  }
  return 0;
}

static int send_exact(nsock *ns, const void *buf, int n, long ms) {
  unsigned long long dl = __px_now_ms() + (unsigned long long)ms;
  int done = 0;
  while (done < n) {
    ResetEvent(ns->ev);
    int r = ws_send(ns->s, (const char *)buf + done, n - done, 0);
    if (r > 0) {
      done += r;
      continue;
    }
    if (r < 0 && ws_WSAGetLastError() != WSAEWOULDBLOCK_)
      return -1;
    if (__px_now_ms() >= dl)
      return -1;
    HANDLE h = ns->ev;
    WaitForMultipleObjects(1, &h, FALSE, 20);
  }
  return 0;
}

/* ---- bind / listen ---- */

int bind(int fd, const struct sockaddr *addr, socklen_t len) {
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int r = -1;
  if (!addr) {
    errno = EFAULT;
    goto out;
  }
  if (ns->bound) {
    errno = EINVAL;
    goto out;
  }
  if (ns->is_unix) {
    if (len < 2 || ((const struct sockaddr_un *)addr)->sun_family != AF_UNIX) {
      errno = EINVAL;
      goto out;
    }
    int abstract = 0;
    px_wchar *w = unix_wpath((const struct sockaddr_un *)addr, len, &abstract, 1);
    if (!w)
      goto out;
    if (!abstract && GetFileAttributesW(w) != 0xFFFFFFFFu) {
      free(w);
      errno = EADDRINUSE;
      goto out;
    }
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = WS_AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int alen = sizeof a;
    if (ws_bind(ns->s, &a, sizeof a) < 0 || ws_getsockname(ns->s, &a, &alen) < 0) {
      free(w);
      wsa_fail();
      goto out;
    }
    if (unix_create_file(ns, w, ntohs(a.sin_port), abstract) < 0) {
      free(w);
      goto out;
    }
    ns->upath_w = w;
    ns->abstract_ns = abstract;
    unix_name(&ns->sname, &ns->snamelen, (const struct sockaddr_un *)addr, len);
    ns->bound = 1;
    r = 0;
    goto out;
  }
  struct ws_sockaddr_storage w;
  int wl = __px_sa_to_win(addr, len, &w);
  if (wl < 0)
    goto out;
  if ((int)w.family != (ns->domain == AF_INET ? WS_AF_INET : WS_AF_INET6)) {
    errno = EAFNOSUPPORT;
    goto out;
  }
  if (ws_bind(ns->s, &w, wl) < 0) {
    wsa_fail();
    goto out;
  }
  ns->bound = 1;
  r = 0;
out:
  __px_fdesc_unref(f);
  return r;
}

int listen(int fd, int backlog) {
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int r = -1;
  if (ns->type != SOCK_STREAM && ns->type != SOCK_SEQPACKET) {
    errno = EOPNOTSUPP;
    goto out;
  }
  if (ns->is_unix && !ns->bound) {
    errno = EINVAL;
    goto out;
  }
  if (!ns->bound) {
    struct ws_sockaddr_storage w;
    memset(&w, 0, sizeof w);
    w.family = ns->domain == AF_INET ? WS_AF_INET : WS_AF_INET6;
    if (ws_bind(ns->s, &w, ns->domain == AF_INET ? 16 : 28) < 0) {
      wsa_fail();
      goto out;
    }
    ns->bound = 1;
  }
  if (backlog < 0 || backlog > 0x7fffffff)
    backlog = 128;
  if (ws_listen(ns->s, backlog) < 0) {
    wsa_fail();
    goto out;
  }
  ns->listening = 1;
  r = 0;
out:
  __px_fdesc_unref(f);
  return r;
}

/* ---- accept ---- */

static int do_accept(int fd, struct sockaddr *addr, socklen_t *alen, int flags) {
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int result = -1;
  if (!ns->listening) {
    errno = EINVAL;
    goto out;
  }
  unsigned long long deadline = ns->rcvtimeo ? __px_now_ms() + ns->rcvtimeo : 0;
  for (;;) {
    ResetEvent(ns->ev);
    struct ws_sockaddr_storage wa;
    int wl = sizeof wa;
    WSOCKET s = ws_accept(ns->s, &wa, &wl);
    if (s != WS_INVALID_SOCKET) {
      px_file *nf = sock_wrap(s, ns->domain, ns->type, ns->protocol, flags & SOCK_NONBLOCK ? O_NONBLOCK : 0);
      if (!nf)
        goto out;
      nsock *nn = nf->priv;
      nn->connected = 1;
      nn->is_unix = ns->is_unix;
      if (ns->is_unix) {
        unsigned char hs[HANDSHAKE_LEN];
        if (read_exact(nn, hs, HANDSHAKE_LEN, 2000) < 0 || memcmp(hs, ns->secret, 16) != 0) {
          __px_fdesc_unref(nf);   /* not a client of ours: drop it */
          continue;
        }
        memcpy(&nn->peer_pid, hs + 16, 4);
        nn->sname = ns->sname;
        nn->snamelen = ns->snamelen;
        nn->pnamelen = 2;
        nn->pname.sun_family = AF_UNIX;
        if (addr && alen) {
          unsigned cap = *alen;
          struct sockaddr_un un;
          memset(&un, 0, sizeof un);
          un.sun_family = AF_UNIX;
          if (cap)
            memcpy(addr, &un, cap < 2 ? cap : 2);
          *alen = 2;
        }
      } else if (addr && alen) {
        __px_sa_from_win(&wa, wl, addr, alen);
      }
      int nfd = install(nf, flags);
      result = nfd;
      goto out;
    }
    int e = ws_WSAGetLastError();
    if (e != WSAEWOULDBLOCK_) {
      errno = __px_errno_from_wsa(e);
      if (errno == ECONNRESET)
        errno = ECONNABORTED;
      goto out;
    }
    if (f->flags & O_NONBLOCK) {
      errno = EAGAIN;
      goto out;
    }
    int w = ns_wait(ns, deadline);
    if (w < 0)
      goto out;
    if (w == 1) {
      errno = EAGAIN;
      goto out;
    }
  }
out:
  __px_fdesc_unref(f);
  return result;
}

int accept(int fd, struct sockaddr *restrict addr, socklen_t *restrict len) {
  return do_accept(fd, addr, len, 0);
}

int accept4(int fd, struct sockaddr *restrict addr, socklen_t *restrict len, int flags) {
  if (flags & ~(SOCK_NONBLOCK | SOCK_CLOEXEC)) {
    errno = EINVAL;
    return -1;
  }
  return do_accept(fd, addr, len, flags);
}

/* ---- connect ---- */

static px_unix_connect_hook unix_hook;
void __px_unix_set_connect_hook(px_unix_connect_hook h) { unix_hook = h; }

/* Replaces the contents of description f with those of g (the connect hook's
 * result), keeping f's flags. */
static void replace_description(px_file *f, px_file *g) {
  nsock *old = f->priv;
  const px_fdops *oldops = f->ops;
  HANDLE oldh = f->h;
  px_file tmp = *f;
  tmp.ops = oldops;
  tmp.priv = old;
  tmp.h = oldh;
  f->kind = g->kind;
  f->h = g->h;
  f->ops = g->ops;
  f->priv = g->priv;
  f->console_out = g->console_out;
  f->std_handle = g->std_handle;
  g->h = INVALID_HANDLE_VALUE;
  g->ops = NULL;
  g->priv = NULL;
  g->std_handle = 1;
  /* release the replaced socket */
  if (oldops && oldops->close)
    oldops->close(&tmp);
}

static int connect_hook(px_file *f, const struct sockaddr_un *su, unsigned len) {
  if (!unix_hook)
    return 1;
  int abstract = len > 2 && su->sun_path[0] == 0;
  char path[sizeof su->sun_path + 1];
  unsigned plen = len > 2 ? len - 2 : 0;
  if (plen > sizeof su->sun_path)
    plen = sizeof su->sun_path;
  if (abstract) {
    memcpy(path, su->sun_path + 1, plen - 1);
    path[plen - 1] = 0;
  } else {
    memcpy(path, su->sun_path, plen);
    path[plen] = 0;
    path[strnlen(path, plen)] = 0;
  }
  errno = 0;
  int hfd = unix_hook(path, abstract);
  if (hfd < 0) {
    if (errno == ENOENT || errno == 0)
      return 1;   /* not mine: go on */
    return -1;
  }
  px_file *g = __px_fd_get(hfd);
  if (!g)
    return -1;
  replace_description(f, g);
  __px_fdesc_unref(g);
  close(hfd);
  return 0;
}

/* Starts (and, for a blocking socket, completes) a connect to the Winsock
 * address w. */
static int inet_connect(px_file *f, nsock *ns, const void *w, int wl, int sync) {
  ResetEvent(ns->ev);
  if (ws_connect(ns->s, w, wl) == 0) {
    ns->connected = 1;
    return 0;
  }
  int e = ws_WSAGetLastError();
  if (e != WSAEWOULDBLOCK_ && e != 10036) {
    errno = __px_errno_from_wsa(e);
    return -1;
  }
  ns->connecting = 1;
  ns->so_err = 0;
  if (!sync && (f->flags & O_NONBLOCK)) {
    errno = EINPROGRESS;
    return -1;
  }
  unsigned long long deadline = ns->sndtimeo ? __px_now_ms() + ns->sndtimeo : 0;
  for (;;) {
    ResetEvent(ns->ev);
    int u = update_connect(ns);
    if (u > 0)
      return 0;
    if (u < 0) {
      errno = ns->so_err;
      ns->so_err = 0;
      return -1;
    }
    int w2 = ns_wait(ns, deadline);
    if (w2 < 0)
      return -1;   /* EINTR: the connection continues in the background */
    if (w2 == 1) {
      errno = EINPROGRESS;
      return -1;
    }
  }
}

int connect(int fd, const struct sockaddr *addr, socklen_t len) {
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int r = -1;
  if (!addr) {
    errno = EFAULT;
    goto out;
  }
  if (len < 2) {
    errno = EINVAL;
    goto out;
  }
  if (ns->is_unix) {
    const struct sockaddr_un *su = (const struct sockaddr_un *)addr;
    if (su->sun_family != AF_UNIX) {
      errno = EAFNOSUPPORT;
      goto out;
    }
    if (ns->connected) {
      errno = EISCONN;
      goto out;
    }
    int h = connect_hook(f, su, len);
    if (h <= 0) {
      r = h;   /* 0: replaced; -1: failed */
      goto out;
    }
    int abstract = 0;
    px_wchar *w = unix_wpath(su, len, &abstract, 0);
    if (!w)
      goto out;
    int port, spid = 0;
    unsigned char secret[16];
    int rf = unix_read_file(w, &port, secret, &spid);
    free(w);
    if (rf < 0)
      goto out;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = WS_AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (inet_connect(f, ns, &a, sizeof a, 1) < 0) {
      if (errno == ECONNREFUSED || errno == ETIMEDOUT)
        errno = ECONNREFUSED;
      goto out;
    }
    unsigned char hs[HANDSHAKE_LEN];
    memcpy(hs, secret, 16);
    int pid = (int)GetCurrentProcessId();
    memcpy(hs + 16, &pid, 4);
    if (send_exact(ns, hs, HANDSHAKE_LEN, 5000) < 0) {
      errno = ECONNREFUSED;
      goto out;
    }
    ns->peer_pid = spid;
    unix_name(&ns->pname, &ns->pnamelen, su, len);
    ns->sname.sun_family = AF_UNIX;
    ns->snamelen = 2;
    r = 0;
    goto out;
  }
  if (ns->connecting) {
    int u = update_connect(ns);
    if (u == 0) {
      errno = EALREADY;
      goto out;
    }
    if (u < 0) {
      errno = ns->so_err;
      ns->so_err = 0;
      goto out;
    }
    errno = EISCONN;
    goto out;
  }
  if (ns->connected && ns->type == SOCK_STREAM) {
    errno = EISCONN;
    goto out;
  }
  struct ws_sockaddr_storage w;
  int wl;
  if (((const struct sockaddr *)addr)->sa_family == AF_UNSPEC) {
    memset(&w, 0, sizeof w);   /* dissolve a datagram association */
    wl = sizeof w;
  } else {
    wl = __px_sa_to_win(addr, len, &w);
    if (wl < 0)
      goto out;
    if ((int)w.family != (ns->domain == AF_INET ? WS_AF_INET : WS_AF_INET6)) {
      errno = EAFNOSUPPORT;
      goto out;
    }
  }
  r = inet_connect(f, ns, &w, wl, 0);
out:
  __px_fdesc_unref(f);
  return r;
}

/* ---- data transfer ---- */

static int win_msg_flags(int flags) {
  return (flags & MSG_OOB ? 1 : 0) | (flags & MSG_PEEK ? 2 : 0) | (flags & MSG_DONTROUTE ? 4 : 0);
}

/* recv core. from/fromlen: Linux sockaddr out (may be NULL). *trunc is set
 * when a datagram was cut. */
long __px_sock_recv(px_file *f, nsock *ns, void *buf, size_t n, int flags, void *from, unsigned *fromlen,
                    int *trunc) {
  if (n > 0x7fffffff)
    n = 0x7fffffff;
  int nb = (f->flags & O_NONBLOCK) || (flags & MSG_DONTWAIT);
  unsigned long long deadline = ns->rcvtimeo ? __px_now_ms() + ns->rcvtimeo : 0;
  size_t total = 0;
  if (trunc)
    *trunc = 0;
  if (ns->connecting)
    update_connect(ns);
  for (;;) {
    ResetEvent(ns->ev);
    struct ws_sockaddr_storage wa;
    int wl = sizeof wa;
    int r;
    if (from && ns->type != SOCK_STREAM)
      r = ws_recvfrom(ns->s, (char *)buf + total, (int)(n - total), win_msg_flags(flags), &wa, &wl);
    else
      r = ws_recv(ns->s, (char *)buf + total, (int)(n - total), win_msg_flags(flags));
    if (r >= 0 || ws_WSAGetLastError() == 10040 /*MSGSIZE*/) {
      if (r < 0) {
        r = (int)(n - total);
        if (trunc)
          *trunc = 1;
      }
      if (from && fromlen && ns->type != SOCK_STREAM)
        __px_sa_from_win(&wa, wl, from, fromlen);
      else if (from && fromlen)
        *fromlen = 0;
      total += (size_t)r;
      if (r == 0 || !(flags & MSG_WAITALL) || total >= n || ns->type != SOCK_STREAM || (flags & MSG_PEEK))
        return (long)total;
      continue;
    }
    int e = ws_WSAGetLastError();
    if (e == WSAEWOULDBLOCK_) {
      if (nb) {
        if (total)
          return (long)total;
        errno = EAGAIN;
        return -1;
      }
      int w = ns_wait(ns, deadline);
      if (w < 0) {
        if (total)
          return (long)total;
        return -1;
      }
      if (w == 1) {
        if (total)
          return (long)total;
        errno = EAGAIN;
        return -1;
      }
      continue;
    }
    if (e == 10058 /*SHUTDOWN*/)
      return (long)total;
    if (total)
      return (long)total;
    if (e == 10057 && ns->is_unix && !ns->connected && !ns->listening)
      errno = ENOTCONN;
    else
      errno = __px_errno_from_wsa(e);
    return -1;
  }
}

long __px_sock_send(px_file *f, nsock *ns, const void *buf, size_t n, int flags, const void *to,
                    unsigned tolen) {
  int nb = (f->flags & O_NONBLOCK) || (flags & MSG_DONTWAIT);
  unsigned long long deadline = ns->sndtimeo ? __px_now_ms() + ns->sndtimeo : 0;
  struct ws_sockaddr_storage wa;
  int wl = 0;
  if (to) {
    if (ns->is_unix) {
      errno = EISCONN;
      return -1;
    }
    wl = __px_sa_to_win(to, tolen, &wa);
    if (wl < 0)
      return -1;
  }
  if (ns->connecting)
    update_connect(ns);
  if (n > 0x7fffffff)
    n = 0x7fffffff;
  size_t done = 0;
  long ret = -1;
  for (;;) {
    ResetEvent(ns->ev);
    size_t chunk = n - done;
    if (chunk > (1u << 20) && ns->type == SOCK_STREAM)
      chunk = 1u << 20;
    int r;
    if (to)
      r = ws_sendto(ns->s, (const char *)buf + done, (int)chunk, win_msg_flags(flags), &wa, wl);
    else
      r = ws_send(ns->s, (const char *)buf + done, (int)chunk, win_msg_flags(flags));
    if (r >= 0) {
      done += (size_t)r;
      if (done >= n || ns->type != SOCK_STREAM)
        return (long)done;
      continue;
    }
    int e = ws_WSAGetLastError();
    if (e == WSAEWOULDBLOCK_) {
      if (nb) {
        if (done)
          return (long)done;
        errno = EAGAIN;
        return -1;
      }
      int w = ns_wait(ns, deadline);
      if (w < 0) {
        if (done)
          return (long)done;
        return -1;
      }
      if (w == 1) {
        if (done)
          return (long)done;
        errno = EAGAIN;
        return -1;
      }
      continue;
    }
    if (done)
      return (long)done;
    if (e == 10054 || e == 10058 || e == 10053) {
      errno = EPIPE;
      if (!(flags & MSG_NOSIGNAL))
        __px_sigpipe();
      return -1;
    }
    if (e == 10057 && ns->is_unix)
      errno = ENOTCONN;
    else
      errno = __px_errno_from_wsa(e);
    return ret;
  }
}

static long sock_read(px_file *f, void *buf, size_t n) {
  nsock *ns = f->priv;
  if (n == 0)
    return 0;
  return __px_sock_recv(f, ns, buf, n, 0, NULL, NULL, NULL);
}

static long sock_write(px_file *f, const void *buf, size_t n) {
  nsock *ns = f->priv;
  if (n == 0)
    return 0;
  return __px_sock_send(f, ns, buf, n, 0, NULL, 0);
}

ssize_t send(int fd, const void *buf, size_t n, int flags) {
  px_file *of = get_osock(fd);
  if (of) {
    long r = of->ops->send(of, buf, n, flags);
    __px_fdesc_unref(of);
    return r;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  long r = __px_sock_send(f, ns, buf, n, flags, NULL, 0);
  __px_fdesc_unref(f);
  return r;
}

ssize_t recv(int fd, void *buf, size_t n, int flags) {
  px_file *of = get_osock(fd);
  if (of) {
    long r = of->ops->recv(of, buf, n, flags);
    __px_fdesc_unref(of);
    return r;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  long r = __px_sock_recv(f, ns, buf, n, flags, NULL, NULL, NULL);
  __px_fdesc_unref(f);
  return r;
}

ssize_t sendto(int fd, const void *buf, size_t n, int flags, const struct sockaddr *addr, socklen_t alen) {
  px_file *of = get_osock(fd);
  if (of) {
    long r = addr ? (errno = EISCONN, -1) : of->ops->send(of, buf, n, flags);
    __px_fdesc_unref(of);
    return r;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  long r = __px_sock_send(f, ns, buf, n, flags, addr, addr ? alen : 0);
  __px_fdesc_unref(f);
  return r;
}

ssize_t recvfrom(int fd, void *restrict buf, size_t n, int flags, struct sockaddr *restrict addr,
                 socklen_t *restrict alen) {
  px_file *of = get_osock(fd);
  if (of) {
    long r = of->ops->recv(of, buf, n, flags);
    if (r >= 0 && addr && alen)
      *alen = 0;
    __px_fdesc_unref(of);
    return r;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  long r = __px_sock_recv(f, ns, buf, n, flags, addr, alen, NULL);
  __px_fdesc_unref(f);
  return r;
}

ssize_t sendmsg(int fd, const struct msghdr *msg, int flags) {
  px_file *of = get_osock(fd);
  if (of) {
    long r = msg->msg_controllen > 0 && msg->msg_control ? (errno = ENOTSUP, -1) : osock_msg(of, msg, flags, 1);
    __px_fdesc_unref(of);
    return r;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  long r = -1;
  if (msg->msg_controllen > 0 && msg->msg_control) {
    errno = ENOTSUP;   /* no ancillary data (SCM_RIGHTS...) yet */
    goto out;
  }
  size_t total = 0;
  for (size_t i = 0; i < msg->msg_iovlen; i++)
    total += msg->msg_iov[i].iov_len;
  if (msg->msg_iovlen == 1) {
    r = __px_sock_send(f, ns, msg->msg_iov[0].iov_base, msg->msg_iov[0].iov_len, flags, msg->msg_name,
                       msg->msg_name ? msg->msg_namelen : 0);
    goto out;
  }
  char *tmp = malloc(total ? total : 1);
  if (!tmp) {
    errno = ENOMEM;
    goto out;
  }
  size_t o = 0;
  for (size_t i = 0; i < msg->msg_iovlen; i++) {
    memcpy(tmp + o, msg->msg_iov[i].iov_base, msg->msg_iov[i].iov_len);
    o += msg->msg_iov[i].iov_len;
  }
  r = __px_sock_send(f, ns, tmp, total, flags, msg->msg_name, msg->msg_name ? msg->msg_namelen : 0);
  free(tmp);
out:
  __px_fdesc_unref(f);
  return r;
}

ssize_t recvmsg(int fd, struct msghdr *msg, int flags) {
  px_file *of = get_osock(fd);
  if (of) {
    long r = osock_msg(of, msg, flags, 0);
    if (r >= 0) {
      msg->msg_flags = 0;
      msg->msg_controllen = 0;
      msg->msg_namelen = 0;
    }
    __px_fdesc_unref(of);
    return r;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  long r = -1;
  size_t total = 0;
  for (size_t i = 0; i < msg->msg_iovlen; i++)
    total += msg->msg_iov[i].iov_len;
  char *tmp = NULL;
  void *dst;
  if (msg->msg_iovlen == 1) {
    dst = msg->msg_iov[0].iov_base;
  } else {
    tmp = malloc(total ? total : 1);
    if (!tmp) {
      errno = ENOMEM;
      goto out;
    }
    dst = tmp;
  }
  int trunc = 0;
  unsigned alen = msg->msg_name ? msg->msg_namelen : 0;
  r = __px_sock_recv(f, ns, dst, total, flags, msg->msg_name, msg->msg_name ? &alen : NULL, &trunc);
  if (r >= 0) {
    if (msg->msg_name)
      msg->msg_namelen = alen;
    if (tmp) {
      size_t o = 0;
      for (size_t i = 0; i < msg->msg_iovlen && o < (size_t)r; i++) {
        size_t k = msg->msg_iov[i].iov_len;
        if (k > (size_t)r - o)
          k = (size_t)r - o;
        memcpy(msg->msg_iov[i].iov_base, tmp + o, k);
        o += k;
      }
    }
    msg->msg_flags = trunc ? MSG_TRUNC : 0;
    msg->msg_controllen = 0;
  }
  free(tmp);
out:
  __px_fdesc_unref(f);
  return r;
}

int sendmmsg(int fd, struct mmsghdr *vec, unsigned vlen, int flags) {
  unsigned i;
  for (i = 0; i < vlen; i++) {
    ssize_t r = sendmsg(fd, &vec[i].msg_hdr, flags);
    if (r < 0)
      return i ? (int)i : -1;
    vec[i].msg_len = (unsigned)r;
  }
  return (int)i;
}

int recvmmsg(int fd, struct mmsghdr *vec, unsigned vlen, int flags, struct timespec *timeout) {
  (void)timeout;
  unsigned i;
  for (i = 0; i < vlen; i++) {
    ssize_t r = recvmsg(fd, &vec[i].msg_hdr, i ? flags | MSG_DONTWAIT : flags);
    if (r < 0)
      return i ? (int)i : -1;
    vec[i].msg_len = (unsigned)r;
  }
  return (int)i;
}

int shutdown(int fd, int how) {
  px_file *of = get_osock(fd);
  if (of) {
    __px_fdesc_unref(of);
    if (how < 0 || how > 2) {
      errno = EINVAL;
      return -1;
    }
    return 0;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int r = -1;
  if (how < 0 || how > 2) {
    errno = EINVAL;
    goto out;
  }
  if (!ns->connected && !ns->connecting && ns->type == SOCK_STREAM) {
    errno = ENOTCONN;
    goto out;
  }
  if (ws_shutdown(ns->s, how) < 0) {
    int e = ws_WSAGetLastError();
    if (e == 10057 || e == 10058) {
      errno = e == 10057 ? ENOTCONN : 0;
      if (e == 10058)
        r = 0;
      goto out;
    }
    wsa_fail();
    goto out;
  }
  if (how == SHUT_WR || how == SHUT_RDWR)
    ns->shut_wr = 1;
  if (how == SHUT_RD || how == SHUT_RDWR)
    ns->shut_rd = 1;
  r = 0;
out:
  __px_fdesc_unref(f);
  return r;
}

int sockatmark(int fd) {
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  unsigned long v = 0;
  int r;
  if (ws_ioctlsocket(ns->s, (long)WS_SIOCATMARK, &v) < 0)
    r = wsa_fail();
  else
    r = v ? 1 : 0;
  __px_fdesc_unref(f);
  return r;
}

int isfdtype(int fd, int fdtype) {
  struct stat st;
  if (fstat(fd, &st) < 0)
    return -1;
  return (st.st_mode & S_IFMT) == (mode_t)fdtype;
}

/* ---- names ---- */

int getsockname(int fd, struct sockaddr *restrict addr, socklen_t *restrict len) {
  px_file *of = get_osock(fd);
  if (of) {
    __px_fdesc_unref(of);
    if (!addr || !len) {
      errno = EFAULT;
      return -1;
    }
    struct sockaddr_un un;
    memset(&un, 0, sizeof un);
    un.sun_family = AF_UNIX;
    memcpy(addr, &un, *len < 2 ? *len : 2);
    *len = 2;
    return 0;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int r = -1;
  if (!addr || !len) {
    errno = EFAULT;
    goto out;
  }
  if (ns->is_unix) {
    struct sockaddr_un un;
    memset(&un, 0, sizeof un);
    unsigned ul = 2;
    un.sun_family = AF_UNIX;
    if (ns->snamelen >= 2) {
      un = ns->sname;
      ul = ns->snamelen;
    }
    unsigned cap = *len;
    memcpy(addr, &un, cap < ul ? cap : ul);
    *len = ul;
    r = 0;
    goto out;
  }
  struct ws_sockaddr_storage wa;
  int wl = sizeof wa;
  if (ws_getsockname(ns->s, &wa, &wl) < 0) {
    wsa_fail();
    goto out;
  }
  __px_sa_from_win(&wa, wl, addr, len);
  r = 0;
out:
  __px_fdesc_unref(f);
  return r;
}

int getpeername(int fd, struct sockaddr *restrict addr, socklen_t *restrict len) {
  px_file *of = get_osock(fd);
  if (of) {
    __px_fdesc_unref(of);
    if (!addr || !len) {
      errno = EFAULT;
      return -1;
    }
    struct sockaddr_un un;
    memset(&un, 0, sizeof un);
    un.sun_family = AF_UNIX;
    memcpy(addr, &un, *len < 2 ? *len : 2);
    *len = 2;
    return 0;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int r = -1;
  if (!addr || !len) {
    errno = EFAULT;
    goto out;
  }
  if (ns->connecting)
    update_connect(ns);
  if (ns->is_unix) {
    if (!ns->connected) {
      errno = ENOTCONN;
      goto out;
    }
    struct sockaddr_un un;
    memset(&un, 0, sizeof un);
    unsigned ul = 2;
    un.sun_family = AF_UNIX;
    if (ns->pnamelen >= 2) {
      un = ns->pname;
      ul = ns->pnamelen;
    }
    unsigned cap = *len;
    memcpy(addr, &un, cap < ul ? cap : ul);
    *len = ul;
    r = 0;
    goto out;
  }
  struct ws_sockaddr_storage wa;
  int wl = sizeof wa;
  if (ws_getpeername(ns->s, &wa, &wl) < 0) {
    wsa_fail();
    goto out;
  }
  __px_sa_from_win(&wa, wl, addr, len);
  r = 0;
out:
  __px_fdesc_unref(f);
  return r;
}

/* ---- options ---- */

/* Linux SOL_SOCKET option -> Winsock's, or -1 */
static int so_to_win(int opt) {
  switch (opt) {
  case SO_DEBUG: return 1;
  case SO_BROADCAST: return 0x20;
  case SO_DONTROUTE: return 0x10;
  case SO_KEEPALIVE: return 8;
  case SO_OOBINLINE: return 0x100;
  case SO_SNDBUF: return 0x1001;
  case SO_RCVBUF: return 0x1002;
  case SO_SNDLOWAT: return 0x1003;
  case SO_RCVLOWAT: return 0x1004;
  }
  return -1;
}

static int ip_to_win(int opt) {
  switch (opt) {
  case IP_TOS: return 3;
  case IP_TTL: return 4;
  case IP_HDRINCL: return 2;
  case IP_OPTIONS: return 1;
  case IP_MULTICAST_IF: return 9;
  case IP_MULTICAST_TTL: return 10;
  case IP_MULTICAST_LOOP: return 11;
  case IP_ADD_MEMBERSHIP: return 12;
  case IP_DROP_MEMBERSHIP: return 13;
  case IP_PKTINFO: return 19;
  }
  return -1;
}

static int ip6_to_win(int opt) {
  switch (opt) {
  case IPV6_UNICAST_HOPS: return 4;
  case IPV6_MULTICAST_IF: return 9;
  case IPV6_MULTICAST_HOPS: return 10;
  case IPV6_MULTICAST_LOOP: return 11;
  case IPV6_JOIN_GROUP: return 12;
  case IPV6_LEAVE_GROUP: return 13;
  case IPV6_V6ONLY: return 27;
  case IPV6_RECVPKTINFO: return 19;
  case IPV6_PKTINFO: return 19;
  }
  return -1;
}

static int tcp_to_win(int opt) {
  switch (opt) {
  case TCP_NODELAY: return 1;
  case TCP_KEEPIDLE: return 3;
  case TCP_KEEPINTVL: return 17;
  case TCP_KEEPCNT: return 16;
  }
  return -1;
}

static void put_int(void *optval, socklen_t *optlen, int v) {
  socklen_t cap = *optlen;
  if (cap >= 4) {
    memcpy(optval, &v, 4);
    *optlen = 4;
  } else {
    memcpy(optval, &v, cap);
  }
}

int getsockopt(int fd, int level, int opt, void *restrict optval, socklen_t *restrict optlen) {
  px_file *of = get_osock(fd);
  if (of) {
    __px_fdesc_unref(of);
    if (!optval || !optlen) {
      errno = EFAULT;
      return -1;
    }
    int v;
    if (level != SOL_SOCKET) {
      errno = ENOPROTOOPT;
      return -1;
    }
    switch (opt) {
    case SO_ERROR: v = 0; break;
    case SO_TYPE: v = SOCK_STREAM; break;
    case SO_DOMAIN: v = AF_UNIX; break;
    case SO_PROTOCOL: v = 0; break;
    case SO_ACCEPTCONN: v = 0; break;
    case SO_RCVBUF: case SO_SNDBUF: v = 4 << 20; break;
    default: errno = ENOPROTOOPT; return -1;
    }
    put_int(optval, optlen, v);
    return 0;
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int r = -1;
  if (!optval || !optlen) {
    errno = EFAULT;
    goto out;
  }
  if (level == SOL_SOCKET) {
    switch (opt) {
    case SO_ERROR: {
      int err = 0;
      if (ns->connecting)
        update_connect(ns);
      if (ns->so_err) {
        err = ns->so_err;
        ns->so_err = 0;
      }
      put_int(optval, optlen, err);
      r = 0;
      goto out;
    }
    case SO_TYPE: put_int(optval, optlen, ns->type); r = 0; goto out;
    case SO_DOMAIN: put_int(optval, optlen, ns->domain); r = 0; goto out;
    case SO_PROTOCOL: put_int(optval, optlen, ns->protocol); r = 0; goto out;
    case SO_ACCEPTCONN: put_int(optval, optlen, ns->listening); r = 0; goto out;
    case SO_REUSEADDR: put_int(optval, optlen, ns->reuseaddr); r = 0; goto out;
    case SO_REUSEPORT: put_int(optval, optlen, ns->reuseport); r = 0; goto out;
    case SO_PASSCRED: put_int(optval, optlen, ns->passcred); r = 0; goto out;
    case SO_RCVTIMEO:
    case SO_SNDTIMEO: {
      unsigned long ms = opt == SO_RCVTIMEO ? ns->rcvtimeo : ns->sndtimeo;
      struct timeval tv;
      tv.tv_sec = (long)(ms / 1000);
      tv.tv_usec = (long)(ms % 1000) * 1000;
      socklen_t cap = *optlen;
      memcpy(optval, &tv, cap < sizeof tv ? cap : sizeof tv);
      *optlen = sizeof tv;
      r = 0;
      goto out;
    }
    case SO_LINGER: {
      ws_linger l;
      int wl = sizeof l;
      if (ws_getsockopt(ns->s, (int)WS_SOL_SOCKET, 0x80, &l, &wl) < 0) {
        wsa_fail();
        goto out;
      }
      struct linger ll = {l.l_onoff, l.l_linger};
      socklen_t cap = *optlen;
      memcpy(optval, &ll, cap < sizeof ll ? cap : sizeof ll);
      *optlen = sizeof ll;
      r = 0;
      goto out;
    }
    case SO_PEERCRED: {
      if (!ns->is_unix || !ns->connected) {
        errno = ENOPROTOOPT;
        goto out;
      }
      struct ucred uc = {ns->peer_pid, getuid(), getgid()};
      socklen_t cap = *optlen;
      memcpy(optval, &uc, cap < sizeof uc ? cap : sizeof uc);
      *optlen = sizeof uc;
      r = 0;
      goto out;
    }
    case SO_PRIORITY:
    case SO_NO_CHECK:
    case SO_BSDCOMPAT:
      put_int(optval, optlen, 0);
      r = 0;
      goto out;
    }
    int w = so_to_win(opt);
    if (w < 0) {
      errno = ENOPROTOOPT;
      goto out;
    }
    int v = 0, vl = sizeof v;
    if (ws_getsockopt(ns->s, (int)WS_SOL_SOCKET, w, &v, &vl) < 0) {
      wsa_fail();
      goto out;
    }
    put_int(optval, optlen, v);
    r = 0;
    goto out;
  }
  int wl, wo;
  if (level == IPPROTO_TCP) {
    wl = 6;
    wo = tcp_to_win(opt);
    if (opt == TCP_CORK || opt == TCP_QUICKACK) {
      put_int(optval, optlen, 0);
      r = 0;
      goto out;
    }
  } else if (level == IPPROTO_IP) {
    wl = 0;
    wo = ip_to_win(opt);
  } else if (level == IPPROTO_IPV6) {
    wl = 41;
    wo = ip6_to_win(opt);
  } else {
    errno = ENOPROTOOPT;
    goto out;
  }
  if (wo < 0) {
    errno = ENOPROTOOPT;
    goto out;
  }
  {
    unsigned char tmp[64];
    int tl = sizeof tmp;
    memset(tmp, 0, sizeof tmp);
    if (ws_getsockopt(ns->s, wl, wo, tmp, &tl) < 0) {
      wsa_fail();
      goto out;
    }
    if (tl <= 4 && *optlen >= 4) {
      int v = 0;
      memcpy(&v, tmp, (size_t)tl);
      put_int(optval, optlen, v);
    } else {
      socklen_t cap = *optlen;
      memcpy(optval, tmp, cap < (socklen_t)tl ? cap : (socklen_t)tl);
      *optlen = (socklen_t)tl;
    }
    r = 0;
  }
out:
  __px_fdesc_unref(f);
  return r;
}

static int get_int_opt(const void *optval, socklen_t optlen, int *v) {
  if (!optval) {
    errno = EFAULT;
    return -1;
  }
  if (optlen >= 4) {
    memcpy(v, optval, 4);
    return 0;
  }
  if (optlen >= 1) {
    *v = *(const unsigned char *)optval;
    return 0;
  }
  errno = EINVAL;
  return -1;
}

int setsockopt(int fd, int level, int opt, const void *optval, socklen_t optlen) {
  px_file *of = get_osock(fd);
  if (of) {
    __px_fdesc_unref(of);
    return 0;   /* accepted and ignored */
  }
  px_file *f;
  nsock *ns = get_sock(fd, &f);
  if (!ns)
    return -1;
  int r = -1;
  int v = 0;
  if (level == SOL_SOCKET) {
    switch (opt) {
    case SO_RCVTIMEO:
    case SO_SNDTIMEO: {
      if (!optval || optlen < sizeof(struct timeval)) {
        errno = EINVAL;
        goto out;
      }
      struct timeval tv;
      memcpy(&tv, optval, sizeof tv);
      if (tv.tv_sec < 0 || tv.tv_usec < 0 || tv.tv_usec >= 1000000) {
        errno = EDOM;
        goto out;
      }
      unsigned long ms = (unsigned long)tv.tv_sec * 1000 + (unsigned long)(tv.tv_usec + 999) / 1000;
      if (opt == SO_RCVTIMEO)
        ns->rcvtimeo = ms;
      else
        ns->sndtimeo = ms;
      r = 0;
      goto out;
    }
    case SO_LINGER: {
      if (!optval || optlen < sizeof(struct linger)) {
        errno = EINVAL;
        goto out;
      }
      struct linger ll;
      memcpy(&ll, optval, sizeof ll);
      ws_linger l = {(unsigned short)(ll.l_onoff != 0), (unsigned short)ll.l_linger};
      if (ws_setsockopt(ns->s, (int)WS_SOL_SOCKET, 0x80, &l, sizeof l) < 0) {
        wsa_fail();
        goto out;
      }
      r = 0;
      goto out;
    }
    case SO_REUSEADDR:
      /* Linux SO_REUSEADDR (rebind with TIME_WAIT around, no two live
       * listeners) is what Windows does by default; Winsock's option would
       * allow port stealing, so it is recorded and not forwarded. */
      if (get_int_opt(optval, optlen, &v) < 0)
        goto out;
      ns->reuseaddr = v != 0;
      r = 0;
      goto out;
    case SO_REUSEPORT:
      if (get_int_opt(optval, optlen, &v) < 0)
        goto out;
      ns->reuseport = v != 0;
      if (ws_setsockopt(ns->s, (int)WS_SOL_SOCKET, 4, &v, sizeof v) < 0) {
        wsa_fail();
        goto out;
      }
      r = 0;
      goto out;
    case SO_PASSCRED:
      if (get_int_opt(optval, optlen, &v) < 0)
        goto out;
      ns->passcred = v != 0;
      r = 0;
      goto out;
    case SO_PRIORITY:
    case SO_NO_CHECK:
    case SO_BSDCOMPAT:
    case SO_TIMESTAMP:
    case SO_SNDBUFFORCE:
    case SO_RCVBUFFORCE:
    case SO_BINDTODEVICE:
      r = 0;   /* accepted, no effect */
      goto out;
    case SO_ERROR:
    case SO_TYPE:
    case SO_DOMAIN:
    case SO_PROTOCOL:
    case SO_ACCEPTCONN:
      errno = ENOPROTOOPT;
      goto out;
    }
    int w = so_to_win(opt);
    if (w < 0) {
      errno = ENOPROTOOPT;
      goto out;
    }
    if (get_int_opt(optval, optlen, &v) < 0)
      goto out;
    if (opt == SO_SNDBUF || opt == SO_RCVBUF)
      ; /* Linux doubles the request for bookkeeping; Windows takes it as is */
    if (ws_setsockopt(ns->s, (int)WS_SOL_SOCKET, w, &v, sizeof v) < 0) {
      wsa_fail();
      goto out;
    }
    r = 0;
    goto out;
  }
  int wl, wo;
  if (level == IPPROTO_TCP) {
    wl = 6;
    if (opt == TCP_CORK || opt == TCP_QUICKACK || opt == TCP_USER_TIMEOUT || opt == TCP_DEFER_ACCEPT ||
        opt == TCP_FASTOPEN || opt == TCP_CONGESTION) {
      r = 0;   /* accepted, no effect */
      goto out;
    }
    wo = tcp_to_win(opt);
  } else if (level == IPPROTO_IP) {
    wl = 0;
    wo = ip_to_win(opt);
    if (opt == IP_ADD_MEMBERSHIP || opt == IP_DROP_MEMBERSHIP || opt == IP_PKTINFO) {
      if (!optval) {
        errno = EFAULT;
        goto out;
      }
      if (ws_setsockopt(ns->s, wl, wo, optval, (int)optlen) < 0) {
        wsa_fail();
        goto out;
      }
      r = 0;
      goto out;
    }
  } else if (level == IPPROTO_IPV6) {
    wl = 41;
    wo = ip6_to_win(opt);
    if (opt == IPV6_JOIN_GROUP || opt == IPV6_LEAVE_GROUP) {
      if (!optval) {
        errno = EFAULT;
        goto out;
      }
      if (ws_setsockopt(ns->s, wl, wo, optval, (int)optlen) < 0) {
        wsa_fail();
        goto out;
      }
      r = 0;
      goto out;
    }
  } else {
    errno = ENOPROTOOPT;
    goto out;
  }
  if (wo < 0) {
    errno = ENOPROTOOPT;
    goto out;
  }
  if (get_int_opt(optval, optlen, &v) < 0)
    goto out;
  if (ws_setsockopt(ns->s, wl, wo, &v, sizeof v) < 0) {
    wsa_fail();
    goto out;
  }
  r = 0;
out:
  __px_fdesc_unref(f);
  return r;
}

/* ---- ioctl, poll ---- */

static int sock_ioctl(px_file *f, unsigned long req, void *arg) {
  nsock *ns = f->priv;
  switch (req) {
  case 0x541B: {   /* FIONREAD */
    unsigned long n = 0;
    if (ws_ioctlsocket(ns->s, (long)WS_FIONREAD, &n) < 0)
      return wsa_fail();
    *(int *)arg = (int)n;
    return 0;
  }
  case 0x5421:   /* FIONBIO */
    if (*(int *)arg)
      f->flags |= O_NONBLOCK;
    else
      f->flags &= ~O_NONBLOCK;
    return 0;
  case 0x8905: {   /* SIOCATMARK */
    unsigned long v = 0;
    if (ws_ioctlsocket(ns->s, (long)WS_SIOCATMARK, &v) < 0)
      return wsa_fail();
    *(int *)arg = v != 0;
    return 0;
  }
  }
  errno = ENOSYS;   /* not mine: the generic ioctl handles the rest */
  return -1;
}

static int sock_poll(px_file *f, int events, HANDLE *wh) {
  nsock *ns = f->priv;
  int rev = 0;
  ResetEvent(ns->ev);
  if (ns->connecting) {
    int u = update_connect(ns);
    if (u < 0) {
      *wh = ns->ev;
      return (events & (POLLOUT | POLLWRNORM)) ? (POLLOUT | POLLERR | POLLHUP) : (POLLERR | POLLHUP);
    }
  }
  ws_fd_set r, w, e;
  ws_timeval tv = {0, 0};
  r.fd_count = w.fd_count = e.fd_count = 1;
  r.fd_array[0] = w.fd_array[0] = e.fd_array[0] = ns->s;
  ws_select(0, &r, &w, &e, &tv);
  int writable = w.fd_count != 0;
  if (r.fd_count) {
    if (ns->listening) {
      rev |= POLLIN;
    } else {
      char c;
      int n = ws_recv(ns->s, &c, 1, 2 /*PEEK*/);
      if (n > 0 || ns->type != SOCK_STREAM) {
        rev |= POLLIN;
      } else if (n == 0) {
        rev |= POLLIN | POLLRDHUP;
        if (ns->shut_wr)
          rev |= POLLHUP;
      } else {
        int err = ws_WSAGetLastError();
        if (err == 10040)
          rev |= POLLIN;
        else if (err != WSAEWOULDBLOCK_) {
          rev |= POLLIN | POLLERR | POLLHUP;
          if (err == 10058)
            rev &= ~POLLERR;
        }
      }
    }
  }
  if (e.fd_count && ns->connected)
    rev |= POLLPRI;
  if (writable || (ns->type != SOCK_STREAM && !ns->connecting))
    rev |= POLLOUT;
  else if (!ns->connected && !ns->connecting && !ns->listening && ns->type == SOCK_STREAM)
    rev |= POLLOUT | POLLHUP;
  if (ns->shut_wr && (events & POLLOUT))
    rev |= POLLERR | POLLOUT;
  rev &= events | POLLERR | POLLHUP | POLLRDHUP;
  if (!(events & POLLRDHUP))
    rev &= ~POLLRDHUP;
  if ((events & POLLOUT) && !(rev & POLLOUT) && !ns->connecting)
    *wh = NULL;   /* FD_WRITE is only signalled after a failed send: poll in slices */
  else
    *wh = ns->ev;
  return rev;
}
