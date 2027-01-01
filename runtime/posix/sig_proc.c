/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/*
 * sig_proc.c - signals between processes: the mailbox, kill/sigqueue/killpg,
 * process groups and sessions, inheritance by children, SIGCHLD.
 *
 * Every POSIX-layer process has a mailbox: a named shared-memory block
 * "Local\andoc-sig-<pid>" plus a named auto-reset event
 * "Local\andoc-sigev-<pid>". The block holds the process group and session
 * ids, the set of signals the process ignores, whether its signal thread
 * runs, and a ring of queued signals (signal, si_code, sender pid and uid,
 * sigval). kill() appends to the ring and sets the event; the receiver's
 * signal thread drains the ring into its process pending set.
 *
 * A receiver whose signal thread does not run (no handler installed, nothing
 * blocked) takes the default action, so the sender does it: ignore, or
 * TerminateProcess with PX_SIGNAL_EXIT_CODE(sig). Processes without a mailbox
 * (non-POSIX programs) are treated the same way.
 *
 * The parent creates the child's mailbox while the child is still suspended
 * (spawn_core starts children with CREATE_SUSPENDED and calls
 * __px_sig_spawned): process group, session, the inherited signal mask and
 * ignored signals (exec keeps both on Linux), with posix_spawnattr_t's
 * SETPGROUP/SETSID/SETSIGMASK/SETSIGDEF applied. A duplicate of the mapping
 * handle is left in the child so the block lives as long as the child, which
 * also gives non-POSIX children a process group.
 */
#include <signal.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
#include "sig_internal.h"

#define MBOX_MAGIC 0x47495341u   /* "ASIG" */
#define RING 128

typedef struct {
  uint32_t magic, version;
  volatile LONG pgid, sid;
  volatile LONG running;     /* the signal thread runs */
  volatile LONG lock;        /* spin lock for the ring */
  volatile LONG inited;      /* the parent filled init_mask / init_ign */
  uint32_t pad;
  volatile unsigned long long ign;   /* signals the process ignores */
  unsigned long long init_mask, init_ign;
  volatile LONG head, tail;
  struct {
    int sig, code, pid;
    unsigned int uid;
    unsigned long long value;
  } ring[RING];
  /* creation time (FILETIME) of the process the block belongs to: a block
   * still open somewhere after its process ended can be found again under a
   * reused pid, and must not be taken for the new process's */
  volatile unsigned long long birth;
} px_mbox;

static px_mbox *self_mbox;
static HANDLE self_map, self_ev;
static px_mbox local_mbox;   /* used when the shared one cannot be made */
/* the vfork-style child made a new group / session: it gets the pid of the
 * process it starts */
static int vf_newgrp, vf_newsid;
static LONG vf_pgid, vf_sid;
static px_sigbits vf_mask;
static struct sigaction vf_acts[65];

static void mbox_name(px_wchar *out, const char *prefix, DWORD pid) {
  int n = 0;
  const char *p = "Local\\andoc-";
  while (*p)
    out[n++] = (px_wchar)*p++;
  while (*prefix)
    out[n++] = (px_wchar)*prefix++;
  char d[16];
  int k = 0;
  do {
    d[k++] = (char)('0' + pid % 10);
    pid /= 10;
  } while (pid);
  while (k)
    out[n++] = (px_wchar)d[--k];
  out[n] = 0;
}

/* Creation time of process hp; 0 when unknown. */
static unsigned long long proc_birth(HANDLE hp) {
  FILETIME c, e, k, u;
  if (!GetProcessTimes(hp, &c, &e, &k, &u))
    return 0;
  return ((unsigned long long)c.dwHighDateTime << 32) | c.dwLowDateTime;
}

static px_mbox *mbox_map(HANDLE m) {
  return m ? (px_mbox *)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(px_mbox)) : NULL;
}

/* Opens another process's mailbox; NULL when it has none. */
static px_mbox *mbox_open(DWORD pid, HANDLE *hmap) {
  px_wchar name[64];
  mbox_name(name, "sig-", pid);
  HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
  px_mbox *b = mbox_map(m);
  if (!b || b->magic != MBOX_MAGIC) {
    if (b)
      UnmapViewOfFile(b);
    if (m)
      CloseHandle(m);
    return NULL;
  }
  *hmap = m;
  return b;
}

static void mbox_close(px_mbox *b, HANDLE m) {
  UnmapViewOfFile(b);
  CloseHandle(m);
}

static px_sigbits ignored_set(void) {
  px_sigbits s = 0;
  for (int sig = 1; sig <= 64; sig++) {
    __sighandler_t h = __px_sig_acts[sig].sa_handler;
    if (h == SIG_IGN || (h == SIG_DFL && __px_sig_default_ignored(sig)))
      s |= PX_BIT(sig);
  }
  return s;
}

void __px_sig_mbox_init(void) {
  DWORD pid = GetCurrentProcessId();
  px_wchar name[64];
  mbox_name(name, "sig-", pid);
  HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(px_mbox), name);
  int existed = m && GetLastError() == ERROR_ALREADY_EXISTS_PX;
  px_mbox *b = mbox_map(m);
  if (!b) {
    if (m)
      CloseHandle(m);
    b = &local_mbox;
    m = NULL;
  }
  unsigned long long birth = proc_birth(GetCurrentProcess());
  if (existed && b->birth != birth)
    memset(b, 0, sizeof *b);   /* left over from an ended process with this pid */
  b->birth = birth;
  mbox_name(name, "sigev-", pid);
  self_ev = CreateEventW(NULL, FALSE, FALSE, name);
  /* published before the signal thread can start, so that it (and
   * __px_sig_start_thread) can mark the block running */
  self_map = m;
  self_mbox = b;
  if (b->inited) {
    /* inherited from a POSIX parent: mask and ignored signals */
    px_sigthr *t = __px_sig_self();
    __px_sig_L();
    if (t)
      t->mask = b->init_mask & ~PX_UNBLOCKABLE;
    for (int sig = 1; sig <= 64; sig++)
      if ((b->init_ign & PX_BIT(sig)) && sig != SIGKILL && sig != SIGSTOP)
        __px_sig_acts[sig].sa_handler = SIG_IGN;
    __px_sig_update_events();
    __px_sig_U();
    if (b->init_mask)
      __px_sig_start_thread();
  } else {
    b->pgid = (LONG)pid;
    b->sid = (LONG)pid;
  }
  b->ign = ignored_set();
  b->version = 1;
  __atomic_store_n(&b->magic, MBOX_MAGIC, __ATOMIC_RELEASE);
}

static px_mbox *me(void) {
  if (!self_mbox)
    __px_init();
  return self_mbox ? self_mbox : &local_mbox;
}

void __px_sig_mbox_publish(void) {
  if (self_mbox)
    self_mbox->ign = ignored_set();
}

void __px_sig_mbox_set_running(void) {
  if (self_mbox)
    __atomic_store_n(&self_mbox->running, 1, __ATOMIC_RELEASE);
}

HANDLE __px_sig_mbox_event(void) { return self_ev; }

static int ring_lock(px_mbox *b) {
  for (int i = 0; i < 20000; i++) {
    if (InterlockedCompareExchange(&b->lock, 1, 0) == 0)
      return 1;
    if (i > 50)
      SwitchToThread();
  }
  return 0;
}

static void ring_unlock(px_mbox *b) { __atomic_store_n(&b->lock, 0, __ATOMIC_RELEASE); }

void __px_sig_mbox_drain(void) {
  px_mbox *b = self_mbox;
  if (!b || b == &local_mbox)
    return;
  while (__atomic_load_n(&b->head, __ATOMIC_ACQUIRE) != __atomic_load_n(&b->tail, __ATOMIC_ACQUIRE)) {
    if (!ring_lock(b))
      return;
    if (b->head == b->tail) {
      ring_unlock(b);
      return;
    }
    int i = (int)((unsigned)b->head % RING);
    siginfo_t si;
    memset(&si, 0, sizeof si);
    si.si_signo = b->ring[i].sig;
    si.si_code = b->ring[i].code;
    si.si_pid = b->ring[i].pid;
    si.si_uid = b->ring[i].uid;
    si.si_value.sival_ptr = (void *)(uintptr_t)b->ring[i].value;
    b->head++;
    ring_unlock(b);
    if (PX_VALID(si.si_signo))
      __px_sig_post_local(NULL, &si);
  }
}

/* ---- kill ---- */

/* core_proc.c */
int __px_child_kind(int pid);   /* 0 not a child, 1 live child, 2 exited (fork + _exit) */
void __px_child_mark_killed(int pid, int sig);
int __px_child_pids(int *pids, int max);

static int terminate(HANDLE hp, int pid, int sig) {
  __px_child_mark_killed(pid, sig);
  if (!TerminateProcess(hp, PX_SIGNAL_EXIT_CODE(sig)))
    return __px_errno_from_win32(GetLastError());
  WaitForSingleObject(hp, 5000);
  return 0;
}

static int post_self(int sig, int code, union sigval val) {
  if (sig == 0)
    return 0;
  siginfo_t si;
  __px_sig_fill_si(&si, sig, code);
  si.si_value = val;
  int e = __px_sig_post_local(NULL, &si);
  if (!e)
    __px_sig_check();
  return e;
}

/* One process: 0 or an errno value. */
static int post_one(int pid, int sig, int code, union sigval val) {
  if (pid == (int)GetCurrentProcessId())
    return post_self(sig, code, val);
  int kind = __px_child_kind(pid);
  if (kind == 2)
    return 0;   /* a zombie: signals are ignored */
  HANDLE hp = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid);
  if (!hp)
    hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid);
  if (!hp)
    return GetLastError() == 5 ? EPERM : ESRCH;
  DWORD ec = 0;
  if (GetExitCodeProcess(hp, &ec) && ec != STILL_ACTIVE) {
    CloseHandle(hp);
    return kind == 1 ? 0 : ESRCH;
  }
  int r = 0;
  if (sig == 0)
    goto done;
  if (sig == SIGKILL) {
    r = terminate(hp, pid, sig);
    goto done;
  }
  HANDLE hm;
  px_mbox *b = mbox_open((DWORD)pid, &hm);
  if (b && b->birth && b->birth != proc_birth(hp)) {
    mbox_close(b, hm);   /* an ended process's block under a reused pid */
    b = NULL;
  }
  if (b) {
    if (__atomic_load_n(&b->running, __ATOMIC_ACQUIRE)) {
      if (!ring_lock(b)) {
        r = EAGAIN;
      } else if ((unsigned)(b->tail - b->head) >= RING) {
        ring_unlock(b);
        r = EAGAIN;
      } else {
        int i = (int)((unsigned)b->tail % RING);
        b->ring[i].sig = sig;
        b->ring[i].code = code;
        b->ring[i].pid = (int)GetCurrentProcessId();
        b->ring[i].uid = 1000;
        b->ring[i].value = (unsigned long long)(uintptr_t)val.sival_ptr;
        __atomic_store_n(&b->tail, b->tail + 1, __ATOMIC_RELEASE);
        ring_unlock(b);
        px_wchar name[64];
        mbox_name(name, "sigev-", (DWORD)pid);
        HANDLE ev = OpenEventW(PX_EVENT_MODIFY_STATE, FALSE, name);
        if (ev) {
          SetEvent(ev);
          CloseHandle(ev);
        }
      }
      mbox_close(b, hm);
      goto done;
    }
    int ign = (b->ign & PX_BIT(sig)) != 0;
    mbox_close(b, hm);
    if (ign)
      goto done;
  }
  if (__px_sig_default_ignored(sig))
    goto done;
  r = terminate(hp, pid, sig);
done:
  CloseHandle(hp);
  return r;
}

/* Every process (pgid > 0: of that group; pgid == 0: of this session but
 * this process, for kill(-1)). */
static int post_many(int pgid, int sig, int code, union sigval val) {
  DWORD self = GetCurrentProcessId();
  int found = 0, self_in = 0, err = 0;
  int sid = me()->sid;
  if (pgid > 0 && me()->pgid == pgid)
    self_in = 1;
  HANDLE snap = CreateToolhelp32Snapshot(PX_TH32CS_SNAPPROCESS, 0);
  if (snap != INVALID_HANDLE_VALUE) {
    PX_PROCESSENTRY32W pe;
    memset(&pe, 0, sizeof pe);
    pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
      DWORD pid = pe.th32ProcessID;
      if (pid == self || pid == 0)
        continue;
      HANDLE hm;
      px_mbox *b = mbox_open(pid, &hm);
      if (!b)
        continue;
      int match = pgid > 0 ? b->pgid == pgid : b->sid == sid;
      mbox_close(b, hm);
      if (!match)
        continue;
      found = 1;
      int e = post_one((int)pid, sig, code, val);
      if (e && e != ESRCH)
        err = e;
    }
    CloseHandle(snap);
  }
  if (self_in) {
    found = 1;
    int e = post_self(sig, code, val);
    if (e)
      err = e;
  }
  if (!found)
    return ESRCH;
  return err;
}

static int post_ex(int pid, int sig, int code, union sigval val) {
  if (sig < 0 || sig > 64)
    return EINVAL;
  if (pid > 0)
    return post_one(pid, sig, code, val);
  if (pid == 0)
    return post_many(me()->pgid, sig, code, val);
  if (pid == -1)
    return post_many(0, sig, code, val);
  return post_many(-pid, sig, code, val);
}

int __px_sig_post(int pid, int sig) {
  union sigval v;
  v.sival_ptr = NULL;
  int e = post_ex(pid, sig, SI_USER, v);
  if (e) {
    errno = e;
    return -1;
  }
  return 0;
}

int sigqueue(pid_t pid, int sig, const union sigval val) {
  if (pid <= 0) {
    errno = EINVAL;
    return -1;
  }
  int e = post_ex(pid, sig, SI_QUEUE, val);
  if (e) {
    errno = e;
    return -1;
  }
  return 0;
}

/* ---- process groups and sessions ---- */

pid_t getpgrp(void) { return (pid_t)me()->pgid; }

pid_t getpgid(pid_t pid) {
  if (pid == 0 || pid == (pid_t)GetCurrentProcessId())
    return getpgrp();
  if (pid < 0) {
    errno = EINVAL;
    return -1;
  }
  HANDLE hm;
  px_mbox *b = mbox_open((DWORD)pid, &hm);
  if (b) {
    pid_t g = (pid_t)b->pgid;
    mbox_close(b, hm);
    return g;
  }
  HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
  if (!hp) {
    errno = ESRCH;
    return -1;
  }
  CloseHandle(hp);
  return pid;   /* a non-POSIX process: its own group */
}

pid_t getsid(pid_t pid) {
  if (pid == 0 || pid == (pid_t)GetCurrentProcessId())
    return (pid_t)me()->sid;
  if (pid < 0) {
    errno = EINVAL;
    return -1;
  }
  HANDLE hm;
  px_mbox *b = mbox_open((DWORD)pid, &hm);
  if (b) {
    pid_t s = (pid_t)b->sid;
    mbox_close(b, hm);
    return s;
  }
  HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
  if (!hp) {
    errno = ESRCH;
    return -1;
  }
  CloseHandle(hp);
  return pid;
}

int setpgid(pid_t pid, pid_t pgid) {
  pid_t self = (pid_t)GetCurrentProcessId();
  if (pid < 0 || pgid < 0) {
    errno = EINVAL;
    return -1;
  }
  if (pid == 0)
    pid = self;
  if (pgid == 0)
    pgid = pid;
  if (pid == self && __px_in_vfork_child()) {
    vf_newgrp = pgid == self;   /* the child's own group */
    if (!vf_newgrp)
      me()->pgid = pgid;
    return 0;
  }
  if (pid == self) {
    px_mbox *b = me();
    if (b->sid == self && pgid != self) {
      errno = EPERM;   /* a session leader cannot change its group */
      return -1;
    }
    b->pgid = pgid;
    return 0;
  }
  if (__px_child_kind(pid) != 1) {
    errno = ESRCH;
    return -1;
  }
  HANDLE hm;
  px_mbox *b = mbox_open((DWORD)pid, &hm);
  if (!b) {
    errno = ESRCH;
    return -1;
  }
  if (b->sid != me()->sid) {
    mbox_close(b, hm);
    errno = EPERM;
    return -1;
  }
  b->pgid = pgid;
  mbox_close(b, hm);
  return 0;
}

pid_t setpgrp(void) { return setpgid(0, 0) == 0 ? 0 : -1; }

pid_t setsid(void) {
  px_mbox *b = me();
  pid_t self = (pid_t)GetCurrentProcessId();
  if (__px_in_vfork_child()) {
    vf_newsid = 1;   /* the started program leads a new session */
    return self;
  }
  if (b->pgid == self) {
    errno = EPERM;   /* already a process group leader */
    return -1;
  }
  b->sid = self;
  b->pgid = self;
  return self;
}

/* ---- children: inheritance (spawn) and SIGCHLD ---- */

/* spawn_core: the child (pid, process handle hp) was created suspended. attr
 * may be NULL. */
void __px_sig_spawned(int pid, HANDLE hp, const void *attrp) {
  const posix_spawnattr_t *attr = attrp;
  px_wchar name[64];
  mbox_name(name, "sig-", (DWORD)pid);
  HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(px_mbox), name);
  px_mbox *b = mbox_map(m);
  if (!b) {
    if (m)
      CloseHandle(m);
    return;
  }
  /* the pid is the suspended child's now: a block that already exists was
   * left by an ended process and is stale (running flag, ring) */
  memset(b, 0, sizeof *b);
  b->birth = proc_birth(hp);
  px_mbox *mine = me();
  short fl = attr ? attr->__flags : 0;
  LONG sid = mine->sid, pgid = mine->pgid;
  if (vf_newsid)
    sid = pgid = pid;
  else if (vf_newgrp)
    pgid = pid;
  if (fl & POSIX_SPAWN_SETSID)
    sid = pgid = pid;
  else if (fl & POSIX_SPAWN_SETPGROUP)
    pgid = attr->__pgrp ? attr->__pgrp : pid;
  px_sigthr *t = __px_sig_self();
  px_sigbits mask = t ? t->mask : 0;
  if (fl & POSIX_SPAWN_SETSIGMASK)
    mask = attr->__ss.__val[0];
  __px_sig_L();
  px_sigbits ign = 0;
  for (int sig = 1; sig <= 64; sig++)
    if (__px_sig_acts[sig].sa_handler == SIG_IGN)
      ign |= PX_BIT(sig);
  __px_sig_U();
  if (fl & POSIX_SPAWN_SETSIGDEF)
    ign &= ~attr->__sd.__val[0];
  b->pgid = pgid;
  b->sid = sid;
  b->init_mask = mask & ~PX_UNBLOCKABLE;
  b->init_ign = ign;
  b->ign = ign;
  for (int sig = 1; sig <= 64; sig++)
    if (__px_sig_default_ignored(sig))
      b->ign |= PX_BIT(sig);
  b->inited = 1;
  b->version = 1;
  __atomic_store_n(&b->magic, MBOX_MAGIC, __ATOMIC_RELEASE);
  UnmapViewOfFile(b);
  HANDLE dup = NULL;
  DuplicateHandle(GetCurrentProcess(), m, hp, &dup, 0, FALSE, DUPLICATE_SAME_ACCESS);
  CloseHandle(m);
}

/* core_proc.c */
int __px_child_watch_list(HANDLE *hs, int max);
int __px_child_exited(HANDLE h, int *pid, int *status, int reap);

int __px_sig_child_watch(HANDLE *hs, int max) { return __px_child_watch_list(hs, max); }

void __px_sig_child_event(HANDLE h) {
  struct sigaction sa = __px_sig_acts[SIGCHLD];
  int reap = sa.sa_handler == SIG_IGN || (sa.sa_flags & SA_NOCLDWAIT);
  int pid, st;
  if (!__px_child_exited(h, &pid, &st, reap))
    return;
  siginfo_t si;
  __px_sig_fill_si(&si, SIGCHLD, WIFSIGNALED(st) ? CLD_KILLED : CLD_EXITED);
  si.si_pid = pid;
  si.si_status = WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st);
  __px_sig_post_local(NULL, &si);
}

/* ---- vfork-style fork: the child runs in this process ---- */

void __px_sig_vfork(int enter) {
  px_mbox *b = me();
  px_sigthr *t = __px_sig_self();
  __px_sig_L();
  if (enter) {
    memcpy(vf_acts, __px_sig_acts, sizeof vf_acts);
    vf_mask = t ? t->mask : 0;
    vf_pgid = b->pgid;
    vf_sid = b->sid;
  } else {
    memcpy(__px_sig_acts, vf_acts, sizeof vf_acts);
    if (t)
      t->mask = vf_mask;
    b->pgid = vf_pgid;
    b->sid = vf_sid;
    __px_sig_update_events();
    __px_sig_mbox_publish();
  }
  vf_newgrp = vf_newsid = 0;
  __px_sig_U();
}
