/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_dir.c - directory streams: opendir, fdopendir, readdir, readdir_r,
 * closedir, rewinddir, telldir, seekdir, dirfd, scandir, scandirat,
 * alphasort, versionsort.
 *
 * A DIR lists with FindFirstFileW/FindNextFileW and returns "." and ".."
 * first (Windows lists them for every directory but a drive root; they are
 * added where missing). d_ino is a hash of the name (nonzero), d_type comes
 * from the attributes (DT_LNK for symlinks and junctions). */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include "px_internal.h"

struct __px_dir {
  px_wchar *pattern;      /* "<dir>\*" */
  px_wchar *wdir;         /* the directory (absolute) */
  HANDLE find;
  WIN32_FIND_DATAW fd;
  int have;               /* fd holds an entry not yet returned */
  int done;
  int dots;               /* 0: "." next, 1: ".." next, 2: from FindNextFile */
  int saw_dot, saw_dotdot;
  long pos;
  int fdnum;              /* fd from fdopendir/dirfd, or -1 */
  SRWLOCK lock;
  /* the entry returned by readdir, with room for long UTF-8 names */
  union {
    struct dirent ent;
    char space[sizeof(struct dirent) + 1024];
  } u;
};

static unsigned long hash_name(const char *s) {
  unsigned long h = 1469598103934665603ul;
  for (; *s; s++)
    h = (h ^ (unsigned char)*s) * 1099511628211ul;
  return h ? h : 1;
}

static int dir_start(DIR *d) {
  d->find = FindFirstFileW(d->pattern, &d->fd);
  d->dots = 0;
  d->saw_dot = d->saw_dotdot = 0;
  d->pos = 0;
  if (d->find == INVALID_HANDLE_VALUE) {
    DWORD e = GetLastError();
    if (e == 2 || e == 18) {   /* empty listing */
      d->have = 0;
      d->done = 1;
      return 0;
    }
    __px_set_errno_win32(e);
    return -1;
  }
  d->have = 1;
  d->done = 0;
  return 0;
}

static DIR *dir_open_w(const px_wchar *w) {
  DWORD a = GetFileAttributesW(w);
  if (a == INVALID_FILE_ATTRIBUTES) {
    __px_fail_win32();
    return NULL;
  }
  if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
    errno = ENOTDIR;
    return NULL;
  }
  DIR *d = calloc(1, sizeof(DIR));
  if (!d) {
    errno = ENOMEM;
    return NULL;
  }
  px_wchar full[32768];
  DWORD n = GetFullPathNameW(w, 32768, full, NULL);
  if (!n || n >= 32760) {
    free(d);
    __px_fail_win32();
    return NULL;
  }
  d->wdir = __px_wdup(full);
  d->pattern = malloc((n + 3) * sizeof(px_wchar));
  if (!d->wdir || !d->pattern) {
    free(d->wdir);
    free(d->pattern);
    free(d);
    errno = ENOMEM;
    return NULL;
  }
  memcpy(d->pattern, full, n * sizeof(px_wchar));
  if (n && full[n - 1] != '\\')
    d->pattern[n++] = '\\';
  d->pattern[n++] = '*';
  d->pattern[n] = 0;
  d->fdnum = -1;
  if (dir_start(d) < 0) {
    free(d->wdir);
    free(d->pattern);
    free(d);
    return NULL;
  }
  return d;
}

DIR *opendir(const char *name) {
  px_wchar *w = __px_path_w(name);
  if (!w)
    return NULL;
  DIR *d = dir_open_w(w);
  free(w);
  return d;
}

DIR *fdopendir(int fd) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return NULL;
  DIR *d = NULL;
  if (f->kind != PX_FD_DIR || !f->wpath)
    errno = ENOTDIR;
  else if ((d = dir_open_w(f->wpath)))
    d->fdnum = fd;   /* owned by the DIR from now on (closedir closes it) */
  __px_fdesc_unref(f);
  return d;
}

static int is_dot(const px_wchar *n) { return n[0] == '.' && !n[1]; }
static int is_dotdot(const px_wchar *n) { return n[0] == '.' && n[1] == '.' && !n[2]; }

static struct dirent *fill(DIR *d, const px_wchar *name, DWORD attrs, DWORD reparse_tag) {
  char *u = __px_w_to_utf8(name);
  if (!u)
    return NULL;
  size_t n = strlen(u);
  if (n > 1023 + 256 - 1)
    n = 1023 + 256 - 1;
  memcpy(d->u.ent.d_name, u, n);
  d->u.ent.d_name[n] = 0;
  d->u.ent.d_ino = hash_name(u);
  free(u);
  d->u.ent.d_off = ++d->pos;
  d->u.ent.d_reclen = (unsigned short)(offsetof(struct dirent, d_name) + n + 1);
  if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) &&
      (reparse_tag == IO_REPARSE_TAG_SYMLINK || reparse_tag == IO_REPARSE_TAG_MOUNT_POINT))
    d->u.ent.d_type = DT_LNK;
  else if (attrs & FILE_ATTRIBUTE_DIRECTORY)
    d->u.ent.d_type = DT_DIR;
  else if (attrs & FILE_ATTRIBUTE_DEVICE)
    d->u.ent.d_type = DT_CHR;
  else
    d->u.ent.d_type = DT_REG;
  return &d->u.ent;
}

static struct dirent *next_entry(DIR *d) {
  /* "." and ".." first */
  if (d->dots < 2) {
    int which = d->dots++;
    return fill(d, which == 0 ? u"." : u"..", FILE_ATTRIBUTE_DIRECTORY, 0);
  }
  for (;;) {
    if (!d->have) {
      if (d->done || d->find == INVALID_HANDLE_VALUE)
        return NULL;
      if (!FindNextFileW(d->find, &d->fd)) {
        d->done = 1;
        return NULL;
      }
    }
    d->have = 0;
    if (is_dot(d->fd.cFileName) || is_dotdot(d->fd.cFileName))
      continue;
    /* dwReserved0 holds the reparse tag for reparse points */
    return fill(d, d->fd.cFileName, d->fd.dwFileAttributes, d->fd.dwReserved0);
  }
}

struct dirent *readdir(DIR *d) {
  if (!d) {
    errno = EBADF;
    return NULL;
  }
  AcquireSRWLockExclusive(&d->lock);
  struct dirent *e = next_entry(d);
  ReleaseSRWLockExclusive(&d->lock);
  return e;
}

int readdir_r(DIR *d, struct dirent *entry, struct dirent **result) {
  int saved = errno;
  errno = 0;
  struct dirent *e = readdir(d);
  if (!e) {
    *result = NULL;
    int err = errno;
    errno = saved;
    return err;
  }
  size_t n = strlen(e->d_name);
  if (n > 255)
    n = 255;
  memcpy(entry, e, offsetof(struct dirent, d_name));
  memcpy(entry->d_name, e->d_name, n);
  entry->d_name[n] = 0;
  *result = entry;
  errno = saved;
  return 0;
}

int closedir(DIR *d) {
  if (!d) {
    errno = EBADF;
    return -1;
  }
  if (d->find != INVALID_HANDLE_VALUE && d->find)
    FindClose(d->find);
  if (d->fdnum >= 0)
    close(d->fdnum);
  free(d->pattern);
  free(d->wdir);
  free(d);
  return 0;
}

void rewinddir(DIR *d) {
  AcquireSRWLockExclusive(&d->lock);
  if (d->find != INVALID_HANDLE_VALUE && d->find)
    FindClose(d->find);
  d->find = INVALID_HANDLE_VALUE;
  dir_start(d);
  ReleaseSRWLockExclusive(&d->lock);
}

long telldir(DIR *d) {
  return d->pos;
}

void seekdir(DIR *d, long loc) {
  rewinddir(d);
  while (d->pos < loc && readdir(d))
    ;
}

int dirfd(DIR *d) {
  if (d->fdnum >= 0)
    return d->fdnum;
  HANDLE h = CreateFileW(d->wdir, FILE_READ_ATTRIBUTES | FILE_READ_DATA,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS, NULL);
  if (h == INVALID_HANDLE_VALUE)
    return __px_fail_win32();
  px_file *f = __px_fdesc_new(PX_FD_DIR, h, O_RDONLY);
  if (!f) {
    CloseHandle(h);
    return -1;
  }
  f->wpath = __px_wdup(d->wdir);
  int fd = __px_fd_install(f, 0, 1);
  if (fd < 0) {
    __px_fdesc_unref(f);
    return -1;
  }
  d->fdnum = fd;
  return fd;
}

int alphasort(const struct dirent **a, const struct dirent **b) {
  return strcmp((*a)->d_name, (*b)->d_name);
}

/* natural order: runs of digits compare by value */
int versionsort(const struct dirent **a, const struct dirent **b) {
  const unsigned char *p = (const unsigned char *)(*a)->d_name, *q = (const unsigned char *)(*b)->d_name;
  while (*p && *q) {
    if (*p >= '0' && *p <= '9' && *q >= '0' && *q <= '9') {
      while (*p == '0')
        p++;
      while (*q == '0')
        q++;
      const unsigned char *ps = p, *qs = q;
      while (*p >= '0' && *p <= '9')
        p++;
      while (*q >= '0' && *q <= '9')
        q++;
      if (p - ps != q - qs)
        return (int)(p - ps) - (int)(q - qs);
      int c = memcmp(ps, qs, (size_t)(p - ps));
      if (c)
        return c;
      continue;
    }
    if (*p != *q)
      return *p - *q;
    p++;
    q++;
  }
  return *p - *q;
}

static int scan(DIR *d, struct dirent ***namelist, int (*filter)(const struct dirent *),
                int (*compar)(const struct dirent **, const struct dirent **)) {
  struct dirent **list = NULL;
  size_t n = 0, cap = 0;
  struct dirent *e;
  while ((e = readdir(d))) {
    if (filter && !filter(e))
      continue;
    if (n == cap) {
      cap = cap ? cap * 2 : 32;
      struct dirent **t = realloc(list, cap * sizeof(*list));
      if (!t)
        goto nomem;
      list = t;
    }
    size_t sz = offsetof(struct dirent, d_name) + strlen(e->d_name) + 1;
    if (sz < sizeof(struct dirent))
      sz = sizeof(struct dirent);
    struct dirent *c = malloc(sz);
    if (!c)
      goto nomem;
    memcpy(c, e, offsetof(struct dirent, d_name));
    strcpy(c->d_name, e->d_name);
    list[n++] = c;
  }
  closedir(d);
  if (compar && n > 1)
    qsort(list, n, sizeof(*list), (int (*)(const void *, const void *))compar);
  *namelist = list;
  return (int)n;
nomem:
  for (size_t i = 0; i < n; i++)
    free(list[i]);
  free(list);
  closedir(d);
  errno = ENOMEM;
  return -1;
}

int scandir(const char *dir, struct dirent ***namelist, int (*filter)(const struct dirent *),
            int (*compar)(const struct dirent **, const struct dirent **)) {
  DIR *d = opendir(dir);
  if (!d)
    return -1;
  return scan(d, namelist, filter, compar);
}

int scandirat(int dirfd, const char *dir, struct dirent ***namelist, int (*filter)(const struct dirent *),
              int (*compar)(const struct dirent **, const struct dirent **)) {
  px_wchar *w = __px_path_w_at(dirfd, dir, 0);
  if (!w)
    return -1;
  DIR *d = dir_open_w(w);
  free(w);
  if (!d)
    return -1;
  return scan(d, namelist, filter, compar);
}
