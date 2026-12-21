/* core_ident.c - identity and system information: getuid & co (fixed ids),
 * the setuid family (success for the same id, EPERM otherwise), getlogin,
 * getpwnam/getpwuid(_r), getpwent, getgrnam/getgrgid(_r), getgrent,
 * getgroups, uname, gethostname, getdomainname, sysconf, confstr,
 * getpagesize, getrlimit/setrlimit/prlimit, getrusage, getpriority/
 * setpriority/nice, ioctl (TIOCGWINSZ, FIONREAD, FIONBIO, FIOCLEX),
 * getentropy, gethostid, process groups/sessions (one per process). */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <pwd.h>
#include <grp.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include "px_internal.h"

#define PX_UID 1000
#define PX_GID 1000

uid_t getuid(void) { return PX_UID; }
uid_t geteuid(void) { return PX_UID; }
gid_t getgid(void) { return PX_GID; }
gid_t getegid(void) { return PX_GID; }

int getresuid(uid_t *r, uid_t *e, uid_t *s) {
  *r = *e = *s = PX_UID;
  return 0;
}

int getresgid(gid_t *r, gid_t *e, gid_t *s) {
  *r = *e = *s = PX_GID;
  return 0;
}

static int same_id(unsigned id, unsigned mine) {
  if (id == mine || id == (unsigned)-1)
    return 0;
  errno = EPERM;
  return -1;
}

int setuid(uid_t u) { return same_id(u, PX_UID); }
int seteuid(uid_t u) { return same_id(u, PX_UID); }
int setgid(gid_t g) { return same_id(g, PX_GID); }
int setegid(gid_t g) { return same_id(g, PX_GID); }
int setreuid(uid_t r, uid_t e) { return same_id(r, PX_UID) ? -1 : same_id(e, PX_UID); }
int setregid(gid_t r, gid_t e) { return same_id(r, PX_GID) ? -1 : same_id(e, PX_GID); }

int setgroups(size_t n, const gid_t *list) {
  (void)n;
  (void)list;
  errno = EPERM;
  return -1;
}

int getgroups(int size, gid_t list[]) {
  if (size == 0)
    return 1;
  if (size < 1) {
    errno = EINVAL;
    return -1;
  }
  list[0] = PX_GID;
  return 1;
}

pid_t getpgrp(void) { return getpid(); }
pid_t getpgid(pid_t pid) { return pid ? pid : getpid(); }
pid_t getsid(pid_t pid) { return pid ? pid : getpid(); }
int setpgid(pid_t pid, pid_t pgid) {
  (void)pid;
  (void)pgid;
  return 0;
}
pid_t setpgrp(void) { return getpid(); }
pid_t setsid(void) { return getpid(); }
pid_t tcgetpgrp(int fd) {
  if (!isatty(fd))
    return -1;
  return getpid();
}
int tcsetpgrp(int fd, pid_t pgrp) {
  (void)pgrp;
  return isatty(fd) ? 0 : -1;
}

pid_t gettid(void) {
  return (pid_t)GetCurrentThreadId();
}

/* ---- user and group database ---- */

static char user_name[257];
static char user_home[1024];
static SRWLOCK id_lock;
static int id_done;

static void id_init(void) {
  AcquireSRWLockExclusive(&id_lock);
  if (!id_done) {
    px_wchar w[257];
    DWORD n = 257;
    char *s = NULL;
    if (GetUserNameW(w, &n))
      s = __px_w_to_utf8(w);
    if (!s) {
      n = GetEnvironmentVariableW(u"USERNAME", w, 257);
      if (n > 0 && n < 257)
        s = __px_w_to_utf8(w);
    }
    strncpy(user_name, s ? s : "user", sizeof user_name - 1);
    free(s);
    const char *home = getenv("HOME");
    char *prof = NULL;
    if (!home || !*home) {
      px_wchar pw[MAX_PATH + 1];
      n = GetEnvironmentVariableW(u"USERPROFILE", pw, MAX_PATH + 1);
      if (n > 0 && n <= MAX_PATH)
        prof = __px_path_from_w(pw);
      home = prof ? prof : "/";
    }
    strncpy(user_home, home, sizeof user_home - 1);
    free(prof);
    id_done = 1;
  }
  ReleaseSRWLockExclusive(&id_lock);
}

char *getlogin(void) {
  id_init();
  return user_name;
}

int getlogin_r(char *buf, size_t size) {
  id_init();
  size_t n = strlen(user_name);
  if (n + 1 > size)
    return ERANGE;
  memcpy(buf, user_name, n + 1);
  return 0;
}

/* Copies the entry for uid into pwd/buf. */
static int fill_pw(uid_t uid, struct passwd *pwd, char *buf, size_t len) {
  id_init();
  const char *name = uid == 0 ? "root" : user_name;
  const char *fields[4] = {name, "x", name, user_home};
  size_t need = 0;
  for (int i = 0; i < 4; i++)
    need += strlen(fields[i]) + 1;
  need += sizeof "/bin/sh";
  if (need > len)
    return ERANGE;
  char *p = buf;
  char *out[5];
  for (int i = 0; i < 4; i++) {
    out[i] = p;
    strcpy(p, fields[i]);
    p += strlen(p) + 1;
  }
  out[4] = p;
  strcpy(p, "/bin/sh");
  pwd->pw_name = out[0];
  pwd->pw_passwd = out[1];
  pwd->pw_gecos = out[2];
  pwd->pw_dir = out[3];
  pwd->pw_shell = out[4];
  pwd->pw_uid = uid;
  pwd->pw_gid = uid == 0 ? 0 : PX_GID;
  return 0;
}

int getpwuid_r(uid_t uid, struct passwd *pwd, char *buf, size_t len, struct passwd **result) {
  *result = NULL;
  if (uid != PX_UID && uid != 0)
    return 0;
  int e = fill_pw(uid, pwd, buf, len);
  if (!e)
    *result = pwd;
  return e;
}

int getpwnam_r(const char *name, struct passwd *pwd, char *buf, size_t len, struct passwd **result) {
  id_init();
  *result = NULL;
  uid_t uid;
  if (!strcmp(name, user_name))   /* first: the Windows user may be called root */
    uid = PX_UID;
  else if (!strcmp(name, "root"))
    uid = 0;
  else
    return 0;
  int e = fill_pw(uid, pwd, buf, len);
  if (!e)
    *result = pwd;
  return e;
}

static struct passwd pw_static;
static char pw_buf[2048];

struct passwd *getpwuid(uid_t uid) {
  struct passwd *r;
  int e = getpwuid_r(uid, &pw_static, pw_buf, sizeof pw_buf, &r);
  if (e)
    errno = e;
  return r;
}

struct passwd *getpwnam(const char *name) {
  struct passwd *r;
  int e = getpwnam_r(name, &pw_static, pw_buf, sizeof pw_buf, &r);
  if (e)
    errno = e;
  return r;
}

static int pwent_pos;
struct passwd *getpwent(void) {
  if (pwent_pos >= 2)
    return NULL;
  return getpwuid(pwent_pos++ == 0 ? 0 : PX_UID);
}
void setpwent(void) { pwent_pos = 0; }
void endpwent(void) { pwent_pos = 0; }

static int fill_gr(gid_t gid, struct group *g, char *buf, size_t len) {
  id_init();
  const char *name = gid == 0 ? "root" : user_name;
  size_t nl = strlen(name);
  size_t need = 2 * sizeof(char *) + nl + 1 + 2 + nl + 1;
  if (need + 16 > len)
    return ERANGE;
  /* member list first (aligned), then the strings */
  char **mem = (char **)(((uintptr_t)buf + 7) & ~(uintptr_t)7);
  char *p = (char *)(mem + 2);
  g->gr_name = p;
  memcpy(p, name, nl + 1);
  p += nl + 1;
  g->gr_passwd = p;
  memcpy(p, "x", 2);
  p += 2;
  mem[0] = p;
  memcpy(p, name, nl + 1);
  mem[1] = NULL;
  g->gr_mem = mem;
  g->gr_gid = gid;
  return 0;
}

int getgrgid_r(gid_t gid, struct group *g, char *buf, size_t len, struct group **result) {
  *result = NULL;
  if (gid != PX_GID && gid != 0)
    return 0;
  int e = fill_gr(gid, g, buf, len);
  if (!e)
    *result = g;
  return e;
}

int getgrnam_r(const char *name, struct group *g, char *buf, size_t len, struct group **result) {
  id_init();
  *result = NULL;
  gid_t gid;
  if (!strcmp(name, user_name))
    gid = PX_GID;
  else if (!strcmp(name, "root"))
    gid = 0;
  else
    return 0;
  int e = fill_gr(gid, g, buf, len);
  if (!e)
    *result = g;
  return e;
}

static struct group gr_static;
static char gr_buf[1024];

struct group *getgrgid(gid_t gid) {
  struct group *r;
  int e = getgrgid_r(gid, &gr_static, gr_buf, sizeof gr_buf, &r);
  if (e)
    errno = e;
  return r;
}

struct group *getgrnam(const char *name) {
  struct group *r;
  int e = getgrnam_r(name, &gr_static, gr_buf, sizeof gr_buf, &r);
  if (e)
    errno = e;
  return r;
}

static int grent_pos;
struct group *getgrent(void) {
  if (grent_pos >= 2)
    return NULL;
  return getgrgid(grent_pos++ == 0 ? 0 : PX_GID);
}
void setgrent(void) { grent_pos = 0; }
void endgrent(void) { grent_pos = 0; }

int getgrouplist(const char *user, gid_t group, gid_t *groups, int *ngroups) {
  (void)user;
  int n = group == PX_GID ? 1 : 2;
  if (*ngroups < n) {
    *ngroups = n;
    return -1;
  }
  groups[0] = group;
  if (n == 2)
    groups[1] = PX_GID;
  *ngroups = n;
  return n;
}

int initgroups(const char *user, gid_t group) {
  (void)user;
  (void)group;
  return 0;
}

/* ---- system names ---- */

int gethostname(char *name, size_t len) {
  px_wchar w[256];
  DWORD n = 256;
  char *s = NULL;
  if (GetComputerNameW(w, &n))
    s = __px_w_to_utf8(w);
  const char *h = s ? s : "localhost";
  size_t hl = strlen(h);
  if (hl + 1 > len) {
    free(s);
    errno = ENAMETOOLONG;
    return -1;
  }
  memcpy(name, h, hl + 1);
  free(s);
  return 0;
}

int sethostname(const char *name, size_t len) {
  (void)name;
  (void)len;
  errno = EPERM;
  return -1;
}

int getdomainname(char *name, size_t len) {
  if (len < 7) {
    errno = EINVAL;
    return -1;
  }
  strcpy(name, "(none)");
  return 0;
}

long gethostid(void) {
  return 0x7f0101;
}

static void put_uint(char *p, unsigned v) {
  char t[12];
  int k = 0;
  do {
    t[k++] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  while (*p)
    p++;
  while (k)
    *p++ = t[--k];
  *p = 0;
}

int uname(struct utsname *u) {
  memset(u, 0, sizeof *u);
  strcpy(u->sysname, "Windows");
  if (gethostname(u->nodename, sizeof u->nodename) < 0)
    strcpy(u->nodename, "localhost");
  /* RtlGetVersion tells the truth (GetVersionEx is capped by manifests) */
  PX_OSVERSIONINFOW vi;
  memset(&vi, 0, sizeof vi);
  vi.dwOSVersionInfoSize = sizeof vi;
  HMODULE nt = GetModuleHandleW(u"ntdll.dll");
  int (*rtl)(PX_OSVERSIONINFOW *) = nt ? (int (*)(PX_OSVERSIONINFOW *))GetProcAddress(nt, "RtlGetVersion") : NULL;
  if (rtl && rtl(&vi) == 0) {
    put_uint(u->release, vi.dwMajorVersion);
    strcat(u->release, ".");
    put_uint(u->release, vi.dwMinorVersion);
    strcat(u->release, ".");
    put_uint(u->release, vi.dwBuildNumber);
  } else {
    strcpy(u->release, "10.0");
  }
  strcpy(u->version, "andoc-posix");
  strcpy(u->machine, "x86_64");
  strcpy(u->domainname, "(none)");
  return 0;
}

/* ---- sysconf ---- */

static long nprocs(void) {
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  return si.dwNumberOfProcessors ? si.dwNumberOfProcessors : 1;
}

typedef struct {
  DWORD dwLength;
  DWORD dwMemoryLoad;
  unsigned long long ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile, ullTotalVirtual,
      ullAvailVirtual, ullAvailExtendedVirtual;
} px_memstatus;
BOOL GlobalMemoryStatusEx(px_memstatus *m);

long sysconf(int name) {
  switch (name) {
  case _SC_ARG_MAX: return 32767;
  case _SC_CHILD_MAX: return 4096;
  case _SC_CLK_TCK: return 100;
  case _SC_NGROUPS_MAX: return 65536;
  case _SC_OPEN_MAX: return PX_OPEN_MAX;
  case _SC_STREAM_MAX: return 16;
  case _SC_TZNAME_MAX: return 6;
  case _SC_JOB_CONTROL: return -1;
  case _SC_SAVED_IDS: return 1;
  case _SC_VERSION: return 200809L;
  case _SC_PAGESIZE: return getpagesize();
  case _SC_LINE_MAX: return 2048;
  case _SC_IOV_MAX: return 1024;
  case _SC_GETPW_R_SIZE_MAX:
  case _SC_GETGR_R_SIZE_MAX: return 2048;
  case _SC_LOGIN_NAME_MAX: return 256;
  case _SC_TTY_NAME_MAX: return 32;
  case _SC_HOST_NAME_MAX: return 64;
  case _SC_THREAD_STACK_MIN: return 16384;
  case _SC_THREAD_KEYS_MAX: return 1024;
  case _SC_THREAD_DESTRUCTOR_ITERATIONS: return 4;
  case _SC_THREAD_THREADS_MAX: return -1;
  case _SC_NPROCESSORS_CONF:
  case _SC_NPROCESSORS_ONLN: return nprocs();
  case _SC_PHYS_PAGES:
  case _SC_AVPHYS_PAGES: {
    px_memstatus m;
    memset(&m, 0, sizeof m);
    m.dwLength = sizeof m;
    if (!GlobalMemoryStatusEx(&m))
      return -1;
    return (long)((name == _SC_PHYS_PAGES ? m.ullTotalPhys : m.ullAvailPhys) / (unsigned long long)getpagesize());
  }
  case _SC_ATEXIT_MAX: return 2147483647;
  case _SC_NZERO: return 20;
  case _SC_SEM_NSEMS_MAX: return -1;
  case _SC_SEM_VALUE_MAX: return 2147483647;
  case _SC_SYMLOOP_MAX: return 40;
  case _SC_LEVEL1_DCACHE_LINESIZE: return 64;
  case _SC_TIMERS:
  case _SC_FSYNC:
  case _SC_MAPPED_FILES:
  case _SC_SEMAPHORES:
  case _SC_THREADS:
  case _SC_THREAD_SAFE_FUNCTIONS:
  case _SC_MONOTONIC_CLOCK:
  case _SC_SPAWN: return 200809L;
  case _SC_REALTIME_SIGNALS: return -1;
  case _SC_RTSIG_MAX: return 32;
  }
  errno = EINVAL;
  return -1;
}

size_t confstr(int name, char *buf, size_t len) {
  const char *v;
  if (name == _CS_PATH)
    v = "/usr/bin:/bin";
  else {
    errno = EINVAL;
    return 0;
  }
  size_t n = strlen(v) + 1;
  if (buf && len) {
    size_t k = n < len ? n : len;
    memcpy(buf, v, k - 1);
    buf[k - 1] = 0;
  }
  return n;
}

int getpagesize(void) {
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  return si.dwPageSize ? (int)si.dwPageSize : 4096;
}

/* ---- resource limits ---- */

static struct rlimit limits[RLIMIT_NLIMITS];
static int limits_set;

static void limits_init(void) {
  if (limits_set)
    return;
  for (int i = 0; i < RLIMIT_NLIMITS; i++)
    limits[i].rlim_cur = limits[i].rlim_max = RLIM_INFINITY;
  limits[RLIMIT_STACK].rlim_cur = 8ul << 20;   /* the PE stack reserve andoc links with */
  limits[RLIMIT_NOFILE].rlim_cur = limits[RLIMIT_NOFILE].rlim_max = PX_OPEN_MAX;
  limits[RLIMIT_CORE].rlim_cur = 0;
  limits[RLIMIT_NPROC].rlim_cur = limits[RLIMIT_NPROC].rlim_max = 4096;
  limits[RLIMIT_MEMLOCK].rlim_cur = limits[RLIMIT_MEMLOCK].rlim_max = 64ul << 10;
  limits[RLIMIT_SIGPENDING].rlim_cur = limits[RLIMIT_SIGPENDING].rlim_max = 1024;
  limits[RLIMIT_MSGQUEUE].rlim_cur = limits[RLIMIT_MSGQUEUE].rlim_max = 819200;
  limits[RLIMIT_NICE].rlim_cur = limits[RLIMIT_NICE].rlim_max = 0;
  limits[RLIMIT_RTPRIO].rlim_cur = limits[RLIMIT_RTPRIO].rlim_max = 0;
  limits_set = 1;
}

int getrlimit(int res, struct rlimit *r) {
  if (res < 0 || res >= RLIMIT_NLIMITS) {
    errno = EINVAL;
    return -1;
  }
  limits_init();
  *r = limits[res];
  return 0;
}

int setrlimit(int res, const struct rlimit *r) {
  if (res < 0 || res >= RLIMIT_NLIMITS || r->rlim_cur > r->rlim_max) {
    errno = EINVAL;
    return -1;
  }
  limits_init();
  if (r->rlim_max > limits[res].rlim_max) {
    errno = EPERM;
    return -1;
  }
  limits[res] = *r;
  return 0;
}

int prlimit(pid_t pid, int res, const struct rlimit *nl, struct rlimit *ol) {
  if (pid && pid != getpid()) {
    errno = EPERM;
    return -1;
  }
  if (ol && getrlimit(res, ol) < 0)
    return -1;
  if (nl)
    return setrlimit(res, nl);
  return 0;
}

extern unsigned long long __px_child_utime100, __px_child_stime100;

typedef struct {
  DWORD cb, PageFaultCount;
  SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
      QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage;
} px_memcounters;
BOOL K32GetProcessMemoryInfo(HANDLE p, px_memcounters *c, DWORD cb);

static void to_tv(unsigned long long t100, struct timeval *tv) {
  tv->tv_sec = (time_t)(t100 / 10000000ull);
  tv->tv_usec = (suseconds_t)((t100 % 10000000ull) / 10);
}

int getrusage(int who, struct rusage *ru) {
  memset(ru, 0, sizeof *ru);
  FILETIME a, b, k, u;
  if (who == RUSAGE_SELF || who == RUSAGE_THREAD) {
    BOOL ok = who == RUSAGE_SELF ? GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)
                                 : GetThreadTimes(GetCurrentThread(), &a, &b, &k, &u);
    if (ok) {
      to_tv(((unsigned long long)u.dwHighDateTime << 32) | u.dwLowDateTime, &ru->ru_utime);
      to_tv(((unsigned long long)k.dwHighDateTime << 32) | k.dwLowDateTime, &ru->ru_stime);
    }
    px_memcounters mc;
    memset(&mc, 0, sizeof mc);
    mc.cb = sizeof mc;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &mc, sizeof mc)) {
      ru->ru_maxrss = (long)(mc.PeakWorkingSetSize / 1024);
      ru->ru_minflt = mc.PageFaultCount;
    }
    return 0;
  }
  if (who == RUSAGE_CHILDREN) {
    to_tv(__px_child_utime100, &ru->ru_utime);
    to_tv(__px_child_stime100, &ru->ru_stime);
    return 0;
  }
  errno = EINVAL;
  return -1;
}

static int cur_nice;
int getpriority(int which, id_t who) {
  (void)which;
  (void)who;
  return cur_nice;
}
int setpriority(int which, id_t who, int prio) {
  (void)which;
  (void)who;
  cur_nice = prio;
  return 0;
}
int nice(int inc) {
  cur_nice += inc;
  return cur_nice;
}

/* ---- ioctl ---- */

int ioctl(int fd, unsigned long req, ...) {
  va_list ap;
  va_start(ap, req);
  void *arg = va_arg(ap, void *);
  va_end(ap);
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r = -1;
  if (f->ops && f->ops->ioctl) {
    /* the fd kind's own handler first; ENOSYS means "not mine" */
    errno = 0;
    r = f->ops->ioctl(f, req, arg);
    if (!(r < 0 && errno == ENOSYS)) {
      __px_fdesc_unref(f);
      return r;
    }
    r = -1;
  }
  switch (req) {
  case TIOCGWINSZ: {
    CONSOLE_SCREEN_BUFFER_INFO ci;
    HANDLE h = f->h;
    if (f->kind == PX_FD_CONSOLE && !f->console_out)
      h = CreateFileW(u"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                      OPEN_EXISTING, 0, NULL);
    if (f->kind == PX_FD_CONSOLE && GetConsoleScreenBufferInfo(h, &ci)) {
      struct winsize *ws = arg;
      ws->ws_col = (unsigned short)(ci.srWindow.Right - ci.srWindow.Left + 1);
      ws->ws_row = (unsigned short)(ci.srWindow.Bottom - ci.srWindow.Top + 1);
      ws->ws_xpixel = ws->ws_ypixel = 0;
      r = 0;
    } else {
      errno = ENOTTY;
    }
    if (h != f->h && h != INVALID_HANDLE_VALUE)
      CloseHandle(h);
    break;
  }
  case TIOCSWINSZ:
    errno = f->kind == PX_FD_CONSOLE ? EINVAL : ENOTTY;
    break;
  case FIONREAD: {
    DWORD avail = 0;
    if (f->kind == PX_FD_PIPE && PeekNamedPipe(f->h, NULL, 0, NULL, &avail, NULL)) {
      *(int *)arg = (int)avail;
      r = 0;
    } else if (f->kind == PX_FD_FILE) {
      LARGE_INTEGER size, zero, pos;
      zero.QuadPart = 0;
      GetFileSizeEx(f->h, &size);
      SetFilePointerEx(f->h, zero, &pos, FILE_CURRENT);
      *(int *)arg = (int)(size.QuadPart > pos.QuadPart ? size.QuadPart - pos.QuadPart : 0);
      r = 0;
    } else if (f->kind == PX_FD_CONSOLE) {
      *(int *)arg = (int)(f->inlen - f->inpos);
      r = 0;
    } else {
      errno = ENOTTY;
    }
    break;
  }
  case FIONBIO:
    if (*(int *)arg)
      f->flags |= O_NONBLOCK;
    else
      f->flags &= ~O_NONBLOCK;
    r = 0;
    break;
  case FIOCLEX:
  case FIONCLEX:
    __px_fdesc_unref(f);
    return fcntl(fd, F_SETFD, req == FIOCLEX ? FD_CLOEXEC : 0);
  default:
    errno = ENOTTY;
  }
  __px_fdesc_unref(f);
  return r;
}

/* ---- randomness ---- */

BOOLEAN SystemFunction036(void *buf, ULONG len);   /* RtlGenRandom, advapi32 */

int getentropy(void *buf, size_t len) {
  if (len > 256) {
    errno = EIO;
    return -1;
  }
  if (!SystemFunction036(buf, (ULONG)len)) {
    errno = EIO;
    return -1;
  }
  return 0;
}
