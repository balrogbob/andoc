/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_shm.c - System V shared memory (shmget, shmat, shmdt, shmctl) and
 * ftok, on named file mapping objects backed by the page file.
 *
 * Segment ID is the object "Local\andoc-shm-ID": one 64 KiB block with a
 * header (the shmid_ds data and a table of attached processes), then the
 * memory. A key's current id is in the small object "Local\andoc-shmkey-KEY".
 * One named mutex serialises every call of every process. A process keeps
 * the handles of each segment it has used, until the segment is removed and
 * no longer attached here, or the process ends.
 *
 * The difference from Linux: a segment lives as long as some process that
 * created, looked up or attached it is running (Windows deletes a mapping
 * object with its last handle), so nothing can be left behind, but nothing
 * outlasts its users either. Attachments of a process that died are not
 * counted in shm_nattch. */
#include <stdlib.h>
#include <string.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "px_internal.h"

HANDLE CreateMutexW(LPSECURITY_ATTRIBUTES a, BOOL owner, LPCWSTR name);
BOOL ReleaseMutex(HANDLE h);
HANDLE OpenFileMappingW(DWORD access, BOOL inherit, LPCWSTR name);
LPVOID MapViewOfFileEx(HANDLE m, DWORD access, DWORD offhi, DWORD offlo, SIZE_T n, LPVOID at);

#define HDR 65536u
#define NPROC 2048
#define MAGIC 0x4d535842u

typedef struct shm_hdr {
  uint32_t magic;
  int removed;
  struct shmid_ds ds;      /* shm_nattch is computed from at[] */
  struct {
    int32_t pid, n;
  } at[NPROC];
} shm_hdr;

typedef struct seg {
  struct seg *next;
  int id;
  HANDLE map, keymap;
  shm_hdr *h;
  int attached;            /* by this process */
} seg;

typedef struct att {
  struct att *next;
  void *addr;
  seg *s;
} att;

static seg *segs;
static att *atts;
static SRWLOCK lk;
static HANDLE mutex;

static int enter(void) {
  AcquireSRWLockExclusive(&lk);
  if (!mutex)
    mutex = CreateMutexW(NULL, FALSE, u"Local\\andoc-shm-lock");
  if (!mutex) {
    ReleaseSRWLockExclusive(&lk);
    errno = ENOSPC;
    return -1;
  }
  WaitForSingleObject(mutex, INFINITE);   /* an abandoned mutex is ours too */
  return 0;
}

static void leave(void) {
  ReleaseMutex(mutex);
  ReleaseSRWLockExclusive(&lk);
}

static void obj_name(px_wchar *out, const char *kind, uint32_t v) {
  static const char pre[] = "Local\\andoc-";
  for (const char *p = pre; *p; p++)
    *out++ = (px_wchar)*p;
  for (; *kind; kind++)
    *out++ = (px_wchar)*kind;
  for (int i = 28; i >= 0; i -= 4)
    *out++ = (px_wchar)"0123456789abcdef"[v >> i & 15];
  *out = 0;
}

/* ---- key -> id ---- */

static int key_get(key_t key, HANDLE *hold) {
  px_wchar nm[64];
  obj_name(nm, "shmkey-", (uint32_t)key);
  HANDLE m = OpenFileMappingW(FILE_MAP_WRITE, FALSE, nm);
  if (!m)
    return -1;
  int *v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
  int id = -1;
  if (v) {
    id = *v - 1;
    UnmapViewOfFile(v);
  }
  if (hold)
    *hold = m;
  else
    CloseHandle(m);
  return id;
}

static HANDLE key_set(key_t key, int id) {
  px_wchar nm[64];
  obj_name(nm, "shmkey-", (uint32_t)key);
  HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, nm);
  if (!m)
    return NULL;
  int *v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
  if (!v) {
    CloseHandle(m);
    return NULL;
  }
  *v = id + 1;
  UnmapViewOfFile(v);
  return m;
}

/* ---- segments ---- */

static seg *seg_find(int id) {
  for (seg *s = segs; s; s = s->next)
    if (s->id == id)
      return s;
  return NULL;
}

static void seg_drop(seg *s) {
  for (seg **pp = &segs; *pp; pp = &(*pp)->next)
    if (*pp == s) {
      *pp = s->next;
      break;
    }
  UnmapViewOfFile(s->h);
  CloseHandle(s->map);
  if (s->keymap)
    CloseHandle(s->keymap);
  free(s);
}

static seg *seg_new(int id, HANDLE m) {
  seg *s = calloc(1, sizeof *s);
  shm_hdr *h = s ? MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, HDR) : NULL;
  if (!h) {
    free(s);
    CloseHandle(m);
    errno = ENOMEM;
    return NULL;
  }
  s->id = id;
  s->map = m;
  s->h = h;
  s->next = segs;
  segs = s;
  return s;
}

/* the segment with this id, opened on first use; NULL with errno EINVAL */
static seg *seg_open(int id) {
  if (id < 0) {
    errno = EINVAL;
    return NULL;
  }
  seg *s = seg_find(id);
  if (s)
    return s;
  px_wchar nm[64];
  obj_name(nm, "shm-", (uint32_t)id);
  HANDLE m = OpenFileMappingW(FILE_MAP_WRITE, FALSE, nm);
  if (!m) {
    errno = EINVAL;
    return NULL;
  }
  s = seg_new(id, m);
  if (s && s->h->magic != MAGIC) {
    seg_drop(s);
    errno = EINVAL;
    return NULL;
  }
  if (s && s->h->ds.shm_perm.__key && !s->h->removed)
    key_get(s->h->ds.shm_perm.__key, &s->keymap);   /* keep the key alive with the segment */
  return s;
}

static int alive(int pid) {
  if (pid == (int)GetCurrentProcessId())
    return 1;
  HANDLE p = OpenProcess(0x00100000 /* SYNCHRONIZE */, FALSE, (DWORD)pid);
  if (!p)
    return GetLastError() == 5;   /* access denied: it exists */
  int a = WaitForSingleObject(p, 0) != WAIT_OBJECT_0;
  CloseHandle(p);
  return a;
}

static unsigned long nattch(shm_hdr *h) {
  unsigned long n = 0;
  for (int i = 0; i < NPROC; i++)
    if (h->at[i].n) {
      if (alive(h->at[i].pid))
        n += (unsigned long)h->at[i].n;
      else
        h->at[i].n = h->at[i].pid = 0;
    }
  return n;
}

static int count_attach(shm_hdr *h, int d) {
  int pid = (int)GetCurrentProcessId(), slot = -1;
  for (int i = 0; i < NPROC; i++) {
    if (h->at[i].n && h->at[i].pid == pid) {
      slot = i;
      break;
    }
    if (!h->at[i].n && slot < 0)
      slot = i;
  }
  if (slot < 0)
    return -1;
  if (d > 0 || h->at[slot].n > 0) {
    h->at[slot].pid = pid;
    h->at[slot].n += d;
  }
  return 0;
}

int shmget(key_t key, size_t size, int flags) {
  if (enter() < 0)
    return -1;
  int ret = -1;
  if (key != IPC_PRIVATE) {
    int id = key_get(key, NULL);
    seg *s = id >= 0 ? seg_open(id) : NULL;
    if (s && !s->h->removed && s->h->ds.shm_perm.__key == key) {
      if ((flags & (IPC_CREAT | IPC_EXCL)) == (IPC_CREAT | IPC_EXCL))
        errno = EEXIST;
      else if (size > s->h->ds.shm_segsz)
        errno = EINVAL;
      else
        ret = id;
      leave();
      return ret;
    }
    if (!(flags & IPC_CREAT)) {
      leave();
      errno = ENOENT;
      return -1;
    }
  }
  if (size == 0 || size > ((size_t)1 << 46)) {
    leave();
    errno = EINVAL;
    return -1;
  }
  /* a free id: the name must not exist yet */
  static uint32_t counter;
  HANDLE m = NULL;
  int id = -1;
  size_t total = HDR + size;
  for (int tries = 0; tries < 1000; tries++) {
    uint32_t v = (GetCurrentProcessId() * 0x9e3779b1u ^ (uint32_t)GetTickCount64() << 12) + counter++;
    id = (int)(v & 0x7fffffff);
    px_wchar nm[64];
    obj_name(nm, "shm-", (uint32_t)id);
    SetLastError(0);
    m = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, (DWORD)(total >> 32), (DWORD)total, nm);
    if (!m || GetLastError() != ERROR_ALREADY_EXISTS)
      break;
    CloseHandle(m);
    m = NULL;
  }
  if (!m) {
    leave();
    errno = ENOMEM;
    return -1;
  }
  seg *s = seg_new(id, m);
  if (s) {
    struct shmid_ds *d = &s->h->ds;
    s->h->magic = MAGIC;
    d->shm_perm.__key = key;
    d->shm_perm.uid = d->shm_perm.cuid = getuid();
    d->shm_perm.gid = d->shm_perm.cgid = getgid();
    d->shm_perm.mode = (mode_t)(flags & 0777);
    d->shm_segsz = size;
    d->shm_cpid = getpid();
    d->shm_ctime = time(NULL);
    if (key != IPC_PRIVATE) {
      s->keymap = key_set(key, id);
      if (!s->keymap) {
        seg_drop(s);
        leave();
        errno = ENOMEM;
        return -1;
      }
    }
    ret = id;
  }
  leave();
  return ret;
}

void *shmat(int id, const void *addr, int flags) {
  void *fail = (void *)-1;
  uintptr_t at = (uintptr_t)addr;
  if (at & (SHMLBA - 1)) {
    if (!(flags & SHM_RND)) {
      errno = EINVAL;
      return fail;
    }
    at &= ~(uintptr_t)(SHMLBA - 1);
  }
  if (flags & SHM_EXEC) {
    errno = EACCES;
    return fail;
  }
  att *a = malloc(sizeof *a);
  if (!a) {
    errno = ENOMEM;
    return fail;
  }
  if (enter() < 0) {
    free(a);
    return fail;
  }
  seg *s = seg_open(id);
  if (!s) {
    leave();
    free(a);
    return fail;
  }
  int err = 0;
  void *p = NULL;
  if (count_attach(s->h, 1) < 0) {
    err = ENOMEM;
  } else {
    p = MapViewOfFileEx(s->map, flags & SHM_RDONLY ? FILE_MAP_READ : FILE_MAP_WRITE, 0, HDR, s->h->ds.shm_segsz,
                        (void *)at);
    if (!p) {
      err = at ? EINVAL : ENOMEM;
      count_attach(s->h, -1);
    }
  }
  if (p) {
    s->attached++;
    s->h->ds.shm_lpid = getpid();
    s->h->ds.shm_atime = time(NULL);
    a->addr = p;
    a->s = s;
    a->next = atts;
    atts = a;
  } else {
    free(a);
    if (s->h->removed && !s->attached)
      seg_drop(s);
  }
  leave();
  if (err)
    errno = err;
  return p ? p : fail;
}

int shmdt(const void *addr) {
  if (enter() < 0)
    return -1;
  att **pp = &atts;
  while (*pp && (*pp)->addr != addr)
    pp = &(*pp)->next;
  att *a = *pp;
  if (!a) {
    leave();
    errno = EINVAL;
    return -1;
  }
  *pp = a->next;
  seg *s = a->s;
  UnmapViewOfFile(a->addr);
  free(a);
  count_attach(s->h, -1);
  s->attached--;
  s->h->ds.shm_lpid = getpid();
  s->h->ds.shm_dtime = time(NULL);
  if (s->h->removed && !s->attached)
    seg_drop(s);
  leave();
  return 0;
}

int shmctl(int id, int cmd, struct shmid_ds *buf) {
  if (cmd == IPC_INFO && buf) {
    struct shminfo *si = (struct shminfo *)buf;
    memset(si, 0, sizeof *si);
    si->shmmax = (unsigned long)1 << 46;
    si->shmmin = 1;
    si->shmmni = si->shmseg = 4096;
    si->shmall = si->shmmax / 4096;
    return 0;
  }
  if (enter() < 0)
    return -1;
  seg *s = seg_open(id);
  if (!s) {
    leave();
    return -1;
  }
  int ret = 0;
  switch (cmd) {
  case IPC_STAT:
    if (!buf) {
      errno = EFAULT;
      ret = -1;
      break;
    }
    *buf = s->h->ds;
    buf->shm_nattch = nattch(s->h);
    if (s->h->removed)
      buf->shm_perm.mode |= SHM_DEST;
    break;
  case IPC_SET:
    if (!buf) {
      errno = EFAULT;
      ret = -1;
      break;
    }
    s->h->ds.shm_perm.uid = buf->shm_perm.uid;
    s->h->ds.shm_perm.gid = buf->shm_perm.gid;
    s->h->ds.shm_perm.mode = buf->shm_perm.mode & 0777;
    s->h->ds.shm_ctime = time(NULL);
    break;
  case IPC_RMID:
    if (!s->h->removed) {
      s->h->removed = 1;
      if (s->h->ds.shm_perm.__key) {
        HANDLE k = NULL;
        if (key_get(s->h->ds.shm_perm.__key, &k) == id) {
          HANDLE k2 = key_set(s->h->ds.shm_perm.__key, -1);
          if (k2)
            CloseHandle(k2);
        }
        if (k)
          CloseHandle(k);
        s->h->ds.shm_perm.__key = 0;
      }
    }
    if (!s->attached)
      seg_drop(s);
    break;
  case SHM_LOCK:
  case SHM_UNLOCK:
    break;
  default:
    errno = EINVAL;
    ret = -1;
  }
  leave();
  return ret;
}

key_t ftok(const char *path, int id) {
  struct stat st;
  if (stat(path, &st) < 0)
    return -1;
  return (key_t)((uint32_t)(id & 0xff) << 24 | ((uint32_t)st.st_dev & 0xff) << 16 | ((uint32_t)st.st_ino & 0xffff));
}
