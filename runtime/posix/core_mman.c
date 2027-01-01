/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_mman.c - mmap, munmap, mprotect, msync, madvise, posix_madvise,
 * mlock family, mremap, shm_open/shm_unlink.
 *
 * Anonymous mappings are VirtualAlloc regions. File mappings are views of a
 * file mapping object: MAP_SHARED writes reach the file, MAP_PRIVATE is a
 * copy-on-write view (FILE_MAP_COPY) whose writes never reach the file.
 * Windows maps views at 64 KiB-aligned file offsets; a page-aligned offset
 * that is not is handled by mapping from the aligned offset below it and
 * returning a pointer into the view. A mapping of a file is limited to the
 * file's size (Windows would grow the file). munmap of part of an anonymous
 * region decommits those pages; part of a file view is kept until the rest is
 * unmapped. shm_open uses files in /tmp/.px_shm/ (see docs/POSIX.md). */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "px_internal.h"

typedef struct region {
  struct region *next;
  char *base;          /* allocation base (VirtualAlloc / MapViewOfFile result) */
  char *user;          /* pointer returned to the caller */
  size_t len;          /* user length, rounded to pages */
  size_t mapped;       /* bytes of the user range still mapped */
  int file;            /* 1: a file view */
} region;

static region *regions;
static SRWLOCK mlock_;

static size_t page_size(void) {
  static size_t ps;
  if (!ps) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    ps = si.dwPageSize ? si.dwPageSize : 4096;
  }
  return ps;
}

static size_t alloc_gran(void) {
  static size_t g;
  if (!g) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    g = si.dwAllocationGranularity ? si.dwAllocationGranularity : 65536;
  }
  return g;
}

static DWORD page_prot(int prot, int copy) {
  if (prot & PROT_EXEC) {
    if (prot & PROT_WRITE)
      return copy ? PAGE_EXECUTE_WRITECOPY : PAGE_EXECUTE_READWRITE;
    return (prot & PROT_READ) ? PAGE_EXECUTE_READ : PAGE_EXECUTE;
  }
  if (prot & PROT_WRITE)
    return copy ? PAGE_WRITECOPY : PAGE_READWRITE;
  if (prot & PROT_READ)
    return PAGE_READONLY;
  return PAGE_NOACCESS;
}

static void add_region(char *base, char *user, size_t len, int file) {
  region *r = malloc(sizeof *r);
  if (!r)
    return;   /* still mapped; munmap will find it through VirtualQuery */
  r->base = base;
  r->user = user;
  r->len = len;
  r->mapped = len;
  r->file = file;
  AcquireSRWLockExclusive(&mlock_);
  r->next = regions;
  regions = r;
  ReleaseSRWLockExclusive(&mlock_);
}

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
  size_t ps = page_size();
  if (!len || (off & (off_t)(ps - 1)) || off < 0) {
    errno = EINVAL;
    return MAP_FAILED;
  }
  size_t rlen = (len + ps - 1) & ~(ps - 1);
  int type = flags & MAP_TYPE;
  if (type != MAP_SHARED && type != MAP_PRIVATE && type != MAP_SHARED_VALIDATE) {
    errno = EINVAL;
    return MAP_FAILED;
  }
  if (flags & MAP_ANONYMOUS) {
    char *want = (flags & (MAP_FIXED | MAP_FIXED_NOREPLACE)) ? addr : NULL;
    if (flags & MAP_FIXED) {
      /* MAP_FIXED inside a region we own: recommit and zero those pages */
      MEMORY_BASIC_INFORMATION mbi;
      if (VirtualQuery(addr, &mbi, sizeof mbi) && mbi.State != MEM_FREE && mbi.Type != MEM_MAPPED &&
          mbi.Type != MEM_IMAGE) {
        if (!VirtualAlloc(addr, rlen, MEM_COMMIT, page_prot(prot, 0))) {
          __px_fail_win32();
          return MAP_FAILED;
        }
        DWORD old;
        if (prot & PROT_WRITE)
          memset(addr, 0, rlen);
        else {
          VirtualProtect(addr, rlen, PAGE_READWRITE, &old);
          memset(addr, 0, rlen);
          VirtualProtect(addr, rlen, page_prot(prot, 0), &old);
        }
        return addr;
      }
    }
    char *p = VirtualAlloc(want, rlen, MEM_RESERVE | MEM_COMMIT, page_prot(prot, 0));
    if (!p && want && !(flags & (MAP_FIXED | MAP_FIXED_NOREPLACE)))
      p = VirtualAlloc(NULL, rlen, MEM_RESERVE | MEM_COMMIT, page_prot(prot, 0));
    if (!p) {
      if (flags & MAP_FIXED_NOREPLACE)
        errno = EEXIST;
      else
        __px_fail_win32();
      if (errno == EINVAL || errno == EACCES)
        errno = ENOMEM;
      return MAP_FAILED;
    }
    add_region(p, p, rlen, 0);
    return p;
  }
  px_file *f = __px_fd_get(fd);
  if (!f)
    return MAP_FAILED;
  if (f->kind != PX_FD_FILE) {
    __px_fdesc_unref(f);
    errno = ENODEV;
    return MAP_FAILED;
  }
  if ((f->flags & O_ACCMODE) == O_WRONLY || ((prot & PROT_WRITE) && type != MAP_PRIVATE &&
                                             (f->flags & O_ACCMODE) == O_RDONLY)) {
    __px_fdesc_unref(f);
    errno = EACCES;
    return MAP_FAILED;
  }
  LARGE_INTEGER fsz;
  if (!GetFileSizeEx(f->h, &fsz)) {
    __px_fdesc_unref(f);
    __px_fail_win32();
    return MAP_FAILED;
  }
  size_t g = alloc_gran();
  off_t aoff = off & ~(off_t)(g - 1);
  size_t delta = (size_t)(off - aoff);
  /* the view cannot extend past the end of the file */
  long long avail = fsz.QuadPart - aoff;
  size_t vlen = delta + len;
  if (avail <= (long long)delta) {
    __px_fdesc_unref(f);
    errno = avail < 0 ? ENXIO : EINVAL;   /* nothing of the file to map */
    if (fsz.QuadPart == 0)
      errno = EINVAL;
    return MAP_FAILED;
  }
  if ((long long)vlen > avail)
    vlen = (size_t)avail;
  int copy = type == MAP_PRIVATE;
  int writable_file = (f->flags & O_ACCMODE) != O_RDONLY;
  DWORD mprot;
  if (copy)
    mprot = (prot & PROT_EXEC) ? PAGE_EXECUTE_WRITECOPY : PAGE_WRITECOPY;
  else if (writable_file)
    mprot = (prot & PROT_EXEC) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
  else
    mprot = (prot & PROT_EXEC) ? PAGE_EXECUTE_READ : PAGE_READONLY;
  HANDLE m = CreateFileMappingW(f->h, NULL, mprot, 0, 0, NULL);
  if (!m && (prot & PROT_EXEC)) {
    mprot = copy ? PAGE_WRITECOPY : writable_file ? PAGE_READWRITE : PAGE_READONLY;
    m = CreateFileMappingW(f->h, NULL, mprot, 0, 0, NULL);
  }
  __px_fdesc_unref(f);
  if (!m) {
    __px_fail_win32();
    return MAP_FAILED;
  }
  DWORD access;
  if (copy)
    access = FILE_MAP_COPY;
  else if (prot & PROT_WRITE)
    access = FILE_MAP_WRITE;
  else
    access = FILE_MAP_READ;
  char *base = MapViewOfFile(m, access, (DWORD)((unsigned long)aoff >> 32), (DWORD)aoff, vlen);
  CloseHandle(m);   /* the view keeps the mapping object alive */
  if (!base) {
    __px_fail_win32();
    return MAP_FAILED;
  }
  if (!(prot & PROT_WRITE) || (prot & PROT_EXEC)) {
    DWORD old;
    VirtualProtect(base, vlen, page_prot(prot, copy), &old);
  }
  add_region(base, base + delta, rlen, 1);
  return base + delta;
}

int munmap(void *addr, size_t len) {
  size_t ps = page_size();
  if (((uintptr_t)addr & (ps - 1)) || !len) {
    errno = EINVAL;
    return -1;
  }
  size_t rlen = (len + ps - 1) & ~(ps - 1);
  char *a = addr, *e = a + rlen;
  AcquireSRWLockExclusive(&mlock_);
  region **pp = &regions;
  while (*pp) {
    region *r = *pp;
    char *rs = r->user, *re = r->user + r->len;
    if (e <= rs || a >= re) {
      pp = &r->next;
      continue;
    }
    char *cs = a > rs ? a : rs, *ce = e < re ? e : re;
    size_t cut = (size_t)(ce - cs);
    if (cut >= r->mapped || (cs == rs && ce == re)) {
      if (r->file)
        UnmapViewOfFile(r->base);
      else
        VirtualFree(r->base, 0, MEM_RELEASE);
      *pp = r->next;
      free(r);
      continue;
    }
    if (!r->file)
      VirtualFree(cs, cut, MEM_DECOMMIT);
    r->mapped -= cut;
    pp = &r->next;
  }
  ReleaseSRWLockExclusive(&mlock_);
  return 0;   /* unmapping a range with no mapping is not an error */
}

int mprotect(void *addr, size_t len, int prot) {
  size_t ps = page_size();
  if ((uintptr_t)addr & (ps - 1)) {
    errno = EINVAL;
    return -1;
  }
  size_t rlen = (len + ps - 1) & ~(ps - 1);
  if (!rlen)
    return 0;
  MEMORY_BASIC_INFORMATION mbi;
  int copy = 0;
  if (VirtualQuery(addr, &mbi, sizeof mbi) && mbi.Type == MEM_MAPPED &&
      (mbi.AllocationProtect == PAGE_WRITECOPY || mbi.AllocationProtect == PAGE_EXECUTE_WRITECOPY))
    copy = 1;
  DWORD old;
  if (!VirtualProtect(addr, rlen, page_prot(prot, copy), &old)) {
    __px_fail_win32();
    if (errno == EINVAL || errno == EACCES)
      errno = ENOMEM;
    return -1;
  }
  return 0;
}

int msync(void *addr, size_t len, int flags) {
  if ((flags & MS_ASYNC) && (flags & MS_SYNC)) {
    errno = EINVAL;
    return -1;
  }
  MEMORY_BASIC_INFORMATION mbi;
  if (!VirtualQuery(addr, &mbi, sizeof mbi) || mbi.State == MEM_FREE) {
    errno = ENOMEM;
    return -1;
  }
  if (mbi.Type == MEM_MAPPED && !FlushViewOfFile(addr, len))
    return __px_fail_win32();
  return 0;
}

int madvise(void *addr, size_t len, int advice) {
  if (advice == MADV_DONTNEED || advice == MADV_FREE || advice == MADV_REMOVE) {
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(addr, &mbi, sizeof mbi) && mbi.Type == MEM_PRIVATE_PX && mbi.State == MEM_COMMIT) {
      /* Linux gives zero pages on the next touch of a private anonymous mapping */
      DWORD prot = mbi.Protect;
      if (VirtualFree(addr, len, MEM_DECOMMIT))
        VirtualAlloc(addr, len, MEM_COMMIT, prot);
    }
  }
  return 0;
}

int posix_madvise(void *addr, size_t len, int advice) {
  (void)addr;
  (void)len;
  (void)advice;
  return 0;
}

int mlock(const void *addr, size_t len) {
  (void)addr;
  (void)len;
  return 0;
}

int munlock(const void *addr, size_t len) {
  (void)addr;
  (void)len;
  return 0;
}

int mlockall(int flags) {
  (void)flags;
  return 0;
}

int munlockall(void) {
  return 0;
}

void *mremap(void *old, size_t oldlen, size_t newlen, int flags, ...) {
  size_t ps = page_size();
  oldlen = (oldlen + ps - 1) & ~(ps - 1);
  size_t nl = (newlen + ps - 1) & ~(ps - 1);
  if (nl <= oldlen) {
    if (nl < oldlen)
      munmap((char *)old + nl, oldlen - nl);
    return old;
  }
  if (!(flags & MREMAP_MAYMOVE)) {
    errno = ENOMEM;
    return MAP_FAILED;
  }
  /* anonymous memory only: allocate, copy, free */
  MEMORY_BASIC_INFORMATION mbi;
  if (!VirtualQuery(old, &mbi, sizeof mbi) || mbi.Type != MEM_PRIVATE_PX) {
    errno = EINVAL;
    return MAP_FAILED;
  }
  void *n = mmap(NULL, nl, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (n == MAP_FAILED)
    return n;
  memcpy(n, old, oldlen);
  munmap(old, oldlen);
  return n;
}

/* POSIX shared memory objects as files in %TEMP%\.px_shm (they are real
 * files: they survive until shm_unlink, as on Linux until reboot). */
static char *shm_path(const char *name) {
  while (*name == '/')
    name++;
  if (!*name || strchr(name, '/')) {
    errno = EINVAL;
    return NULL;
  }
  size_t n = strlen(name);
  char *p = malloc(n + 20);
  if (!p) {
    errno = ENOMEM;
    return NULL;
  }
  memcpy(p, "/tmp/.px_shm/", 13);
  memcpy(p + 13, name, n + 1);
  return p;
}

int shm_open(const char *name, int oflag, mode_t mode) {
  char *p = shm_path(name);
  if (!p)
    return -1;
  mkdir("/tmp/.px_shm", 0700);
  int fd = open(p, oflag | O_CLOEXEC, mode);
  free(p);
  return fd;
}

int shm_unlink(const char *name) {
  char *p = shm_path(name);
  if (!p)
    return -1;
  int r = unlink(p);
  free(p);
  return r;
}
