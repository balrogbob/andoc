/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_stat.c - stat, lstat, fstat, fstatat, access, faccessat, chmod,
 * fchmod, fchmodat, chown family (successful no-ops), utime, utimes,
 * utimensat, futimens, futimes, lutimes, mkfifo/mknod (ENOSYS-ish).
 *
 * st_mode: directories 0755, regular files 0644 (0444 when read-only), plus
 * the execute bits for .exe/.com/.bat/.cmd/.sh files and for files that
 * start with "#!" or "MZ". Symbolic links (lstat) are S_IFLNK 0777. st_ino
 * is the NTFS file index, st_dev the volume serial number, st_uid/st_gid the
 * fixed ids of getuid/getgid. A name that does not exist but "name.exe" does
 * is stat'ed as that file (as on Cygwin), so PATH searches for programs work. */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/time.h>
#include "px_internal.h"

#define PX_UID 1000
#define PX_GID 1000
#define EPOCH_DIFF 116444736000000000ull

void __px_filetime_to_ts(const FILETIME *ft, long *sec, long *nsec) {
  unsigned long long t = ((unsigned long long)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
  long long u = (long long)(t - EPOCH_DIFF);
  long long s = u / 10000000;
  long long r = u % 10000000;
  if (r < 0) {
    r += 10000000;
    s--;
  }
  *sec = s;
  *nsec = (long)(r * 100);
}

void __px_ts_to_filetime(long sec, long nsec, FILETIME *ft) {
  unsigned long long t = (unsigned long long)(sec * 10000000ll + nsec / 100) + EPOCH_DIFF;
  ft->dwLowDateTime = (DWORD)t;
  ft->dwHighDateTime = (DWORD)(t >> 32);
}

static int has_exec_ext(const px_wchar *w) {
  size_t n = __px_wlen(w);
  const px_wchar *dot = NULL;
  for (size_t i = n; i > 0; i--) {
    if (w[i - 1] == '.') {
      dot = w + i - 1;
      break;
    }
    if (w[i - 1] == '\\' || w[i - 1] == '/')
      break;
  }
  if (!dot)
    return 0;
  char e[5] = {0};
  for (int i = 0; i < 4 && dot[i + 1]; i++) {
    px_wchar c = dot[i + 1];
    if (c >= 'A' && c <= 'Z')
      c += 32;
    if (c > 127)
      return 0;
    e[i] = (char)c;
  }
  if (dot[1] && dot[2] && dot[3] && dot[4] && dot[5])
    return 0;
  return !strcmp(e, "exe") || !strcmp(e, "com") || !strcmp(e, "bat") || !strcmp(e, "cmd") ||
         !strcmp(e, "sh");
}

static int starts_exec_magic(HANDLE h) {
  char b[2];
  DWORD rd = 0;
  OVERLAPPED ov;
  memset(&ov, 0, sizeof ov);
  if (!ReadFile(h, b, 2, &rd, &ov) || rd != 2)
    return 0;
  return (b[0] == '#' && b[1] == '!') || (b[0] == 'M' && b[1] == 'Z');
}

static void fill_from_info(struct stat *st, const BY_HANDLE_FILE_INFORMATION *bi, int is_link) {
  memset(st, 0, sizeof *st);
  st->st_dev = bi->dwVolumeSerialNumber;
  st->st_ino = ((unsigned long)bi->nFileIndexHigh << 32) | bi->nFileIndexLow;
  st->st_nlink = bi->nNumberOfLinks ? bi->nNumberOfLinks : 1;
  st->st_uid = PX_UID;
  st->st_gid = PX_GID;
  st->st_size = (long)(((unsigned long)bi->nFileSizeHigh << 32) | bi->nFileSizeLow);
  st->st_blksize = 4096;
  st->st_blocks = (st->st_size + 511) / 512;
  __px_filetime_to_ts(&bi->ftLastAccessTime, &st->st_atim.tv_sec, &st->st_atim.tv_nsec);
  __px_filetime_to_ts(&bi->ftLastWriteTime, &st->st_mtim.tv_sec, &st->st_mtim.tv_nsec);
  /* change time: the later of write and creation time */
  const FILETIME *c = &bi->ftLastWriteTime;
  if (((unsigned long long)bi->ftCreationTime.dwHighDateTime << 32 | bi->ftCreationTime.dwLowDateTime) >
      ((unsigned long long)c->dwHighDateTime << 32 | c->dwLowDateTime))
    c = &bi->ftCreationTime;
  __px_filetime_to_ts(c, &st->st_ctim.tv_sec, &st->st_ctim.tv_nsec);
  DWORD a = bi->dwFileAttributes;
  if (is_link) {
    st->st_mode = S_IFLNK | 0777;
  } else if (a & FILE_ATTRIBUTE_DIRECTORY) {
    st->st_mode = S_IFDIR | 0755;
    st->st_nlink = st->st_nlink < 2 ? 2 : st->st_nlink;
  } else {
    st->st_mode = S_IFREG | ((a & FILE_ATTRIBUTE_READONLY) ? 0444 : 0644);
  }
}

/* stat of a Windows path; follow = 0 for lstat. Returns 0 or -1 (errno). */
static int stat_w(const px_wchar *w, struct stat *st, int follow) {
  DWORD flags = FILE_FLAG_BACKUP_SEMANTICS | (follow ? 0 : FILE_FLAG_OPEN_REPARSE_POINT);
  HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES | (follow ? 0 : 0), FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL, OPEN_EXISTING, flags, NULL);
  if (h == INVALID_HANDLE_VALUE) {
    DWORD e = GetLastError();
    /* devices like NUL and locked system files: fall back to attributes */
    PX_WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(w, 0, &fad)) {
      BY_HANDLE_FILE_INFORMATION bi;
      memset(&bi, 0, sizeof bi);
      bi.dwFileAttributes = fad.dwFileAttributes;
      bi.ftCreationTime = fad.ftCreationTime;
      bi.ftLastAccessTime = fad.ftLastAccessTime;
      bi.ftLastWriteTime = fad.ftLastWriteTime;
      bi.nFileSizeHigh = fad.nFileSizeHigh;
      bi.nFileSizeLow = fad.nFileSizeLow;
      bi.nNumberOfLinks = 1;
      fill_from_info(st, &bi, 0);
      return 0;
    }
    __px_set_errno_win32(e);
    return -1;
  }
  int kind = __px_handle_kind(h, NULL);
  if (kind != PX_FD_FILE) {
    CloseHandle(h);
    memset(st, 0, sizeof *st);
    st->st_mode = (kind == PX_FD_PIPE ? S_IFIFO : S_IFCHR) | 0666;
    st->st_nlink = 1;
    st->st_uid = PX_UID;
    st->st_gid = PX_GID;
    st->st_blksize = 4096;
    st->st_rdev = 0x103;
    return 0;
  }
  BY_HANDLE_FILE_INFORMATION bi;
  if (!GetFileInformationByHandle(h, &bi)) {
    int r = __px_fail_win32();
    CloseHandle(h);
    return r;
  }
  int is_link = 0;
  if (!follow && (bi.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
    PX_FILE_ATTRIBUTE_TAG_INFO ti;
    if (GetFileInformationByHandleEx(h, PX_FileAttributeTagInfo, &ti, sizeof ti) &&
        (ti.ReparseTag == IO_REPARSE_TAG_SYMLINK || ti.ReparseTag == IO_REPARSE_TAG_MOUNT_POINT))
      is_link = 1;
  }
  fill_from_info(st, &bi, is_link);
  if (S_ISREG(st->st_mode) && (bi.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) && __px_is_unix_socket_file(w)) {
    /* the file behind an emulated AF_UNIX socket (net_sock.c) */
    st->st_mode = S_IFSOCK | 0777;
    CloseHandle(h);
    return 0;
  }
  if (S_ISREG(st->st_mode)) {
    int x = has_exec_ext(w);
    if (!x) {
      HANDLE h2 = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, 0, NULL);
      if (h2 != INVALID_HANDLE_VALUE) {
        x = starts_exec_magic(h2);
        CloseHandle(h2);
      }
    }
    if (x)
      st->st_mode |= 0111;
  }
  if (is_link) {
    /* the size of a symlink is the length of its target */
    st->st_size = 0;
  }
  CloseHandle(h);
  return 0;
}

/* Appends ".exe" to w (malloc'd). */
static px_wchar *with_exe(const px_wchar *w) {
  size_t n = __px_wlen(w);
  px_wchar *r = malloc((n + 5) * sizeof(px_wchar));
  if (!r)
    return NULL;
  memcpy(r, w, n * sizeof(px_wchar));
  memcpy(r + n, u".exe", 5 * sizeof(px_wchar));
  return r;
}

static int stat_path(int dirfd, const char *path, struct stat *st, int follow) {
  if (!path || !st) {
    errno = EFAULT;
    return -1;
  }
  if (!strcmp(path, "/dev/stdin") || !strcmp(path, "/dev/stdout") || !strcmp(path, "/dev/stderr"))
    return fstat(path[5] == 'i' ? 0 : path[8] == 'o' ? 1 : 2, st);
  px_wchar *w = __px_path_w_at(dirfd, path, 0);
  if (!w)
    return -1;
  int r = stat_w(w, st, follow);
  if (r < 0 && errno == ENOENT && !has_exec_ext(w)) {
    px_wchar *x = with_exe(w);
    if (x && stat_w(x, st, follow) == 0)
      r = 0;
    else
      errno = ENOENT;
    free(x);
  }
  free(w);
  return r;
}

int stat(const char *path, struct stat *st) {
  return stat_path(AT_FDCWD, path, st, 1);
}

int lstat(const char *path, struct stat *st) {
  return stat_path(AT_FDCWD, path, st, 0);
}

int fstatat(int dirfd, const char *path, struct stat *st, int flags) {
  if ((flags & AT_EMPTY_PATH) && path && !*path)
    return fstat(dirfd, st);
  return stat_path(dirfd, path, st, !(flags & AT_SYMLINK_NOFOLLOW));
}

int fstat(int fd, struct stat *st) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r = 0;
  if (f->ops && f->ops->fstat) {
    r = f->ops->fstat(f, st);
  } else if (f->kind == PX_FD_FILE || f->kind == PX_FD_DIR) {
    BY_HANDLE_FILE_INFORMATION bi;
    if (GetFileInformationByHandle(f->h, &bi)) {
      fill_from_info(st, &bi, 0);
      if (S_ISREG(st->st_mode) && f->wpath && has_exec_ext(f->wpath))
        st->st_mode |= 0111;
    } else {
      /* a handle without FILE_READ_ATTRIBUTES access (a redirected standard
       * handle, for one): still a regular file */
      memset(st, 0, sizeof *st);
      st->st_mode = f->kind == PX_FD_DIR ? S_IFDIR | 0755 : S_IFREG | 0644;
      st->st_nlink = 1;
      st->st_uid = PX_UID;
      st->st_gid = PX_GID;
      st->st_blksize = 4096;
      LARGE_INTEGER sz;
      if (GetFileSizeEx(f->h, &sz))
        st->st_size = sz.QuadPart;
      st->st_blocks = (st->st_size + 511) / 512;
    }
  } else {
    memset(st, 0, sizeof *st);
    st->st_nlink = 1;
    st->st_uid = PX_UID;
    st->st_gid = PX_GID;
    st->st_blksize = 4096;
    if (f->kind == PX_FD_PIPE) {
      st->st_mode = S_IFIFO | 0600;
      DWORD avail = 0;
      if (PeekNamedPipe(f->h, NULL, 0, NULL, &avail, NULL))
        st->st_size = avail;
    } else if (f->kind == PX_FD_SOCKET) {
      st->st_mode = S_IFSOCK | 0777;
    } else {
      st->st_mode = S_IFCHR | 0620;
      st->st_rdev = f->kind == PX_FD_CONSOLE ? 0x8800 : 0x103;
    }
  }
  __px_fdesc_unref(f);
  return r;
}

/* ---- access ---- */

static int access_at(int dirfd, const char *path, int mode) {
  if (mode & ~7) {
    errno = EINVAL;
    return -1;
  }
  struct stat st;
  if (stat_path(dirfd, path, &st, 1) < 0)
    return -1;
  if ((mode & W_OK) && !(st.st_mode & S_IWUSR)) {
    errno = EACCES;
    return -1;
  }
  if ((mode & X_OK) && !(st.st_mode & S_IXUSR)) {
    errno = EACCES;
    return -1;
  }
  return 0;
}

int access(const char *path, int mode) {
  return access_at(AT_FDCWD, path, mode);
}

int faccessat(int dirfd, const char *path, int mode, int flags) {
  (void)flags;
  return access_at(dirfd, path, mode);
}

int euidaccess(const char *path, int mode) {
  return access(path, mode);
}

int eaccess(const char *path, int mode) {
  return access(path, mode);
}

/* ---- chmod: only the write bit maps (to FILE_ATTRIBUTE_READONLY) ---- */

static int chmod_w(const px_wchar *w, mode_t mode) {
  DWORD a = GetFileAttributesW(w);
  if (a == INVALID_FILE_ATTRIBUTES)
    return __px_fail_win32();
  if (a & FILE_ATTRIBUTE_DIRECTORY)
    return 0;
  DWORD na = (mode & S_IWUSR) ? (a & ~FILE_ATTRIBUTE_READONLY) : (a | FILE_ATTRIBUTE_READONLY);
  if (!na)
    na = FILE_ATTRIBUTE_NORMAL;
  if (na != a && !SetFileAttributesW(w, na))
    return __px_fail_win32();
  return 0;
}

int fchmodat(int dirfd, const char *path, mode_t mode, int flags) {
  (void)flags;
  px_wchar *w = __px_path_w_at(dirfd, path, 0);
  if (!w)
    return -1;
  int r = chmod_w(w, mode);
  free(w);
  return r;
}

int chmod(const char *path, mode_t mode) {
  return fchmodat(AT_FDCWD, path, mode, 0);
}

int fchmod(int fd, mode_t mode) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r = 0;
  if (f->wpath)
    r = chmod_w(f->wpath, mode);
  __px_fdesc_unref(f);
  return r;
}

int chown(const char *path, uid_t u, gid_t g) {
  (void)u;
  (void)g;
  struct stat st;
  return stat(path, &st);
}

int lchown(const char *path, uid_t u, gid_t g) {
  (void)u;
  (void)g;
  struct stat st;
  return lstat(path, &st);
}

int fchown(int fd, uid_t u, gid_t g) {
  (void)u;
  (void)g;
  struct stat st;
  return fstat(fd, &st);
}

int fchownat(int dirfd, const char *path, uid_t u, gid_t g, int flags) {
  (void)u;
  (void)g;
  struct stat st;
  return fstatat(dirfd, path, &st, flags);
}

/* ---- times ---- */

static int set_times_h(HANDLE h, const struct timespec ts[2]) {
  FILETIME at, mt, now;
  const FILETIME *pa = &at, *pm = &mt;
  GetSystemTimeAsFileTime(&now);
  if (!ts) {
    at = mt = now;
  } else {
    if (ts[0].tv_nsec == UTIME_OMIT)
      pa = NULL;
    else if (ts[0].tv_nsec == UTIME_NOW)
      at = now;
    else
      __px_ts_to_filetime(ts[0].tv_sec, ts[0].tv_nsec, &at);
    if (ts[1].tv_nsec == UTIME_OMIT)
      pm = NULL;
    else if (ts[1].tv_nsec == UTIME_NOW)
      mt = now;
    else
      __px_ts_to_filetime(ts[1].tv_sec, ts[1].tv_nsec, &mt);
  }
  if (!SetFileTime(h, NULL, pa, pm))
    return __px_fail_win32();
  return 0;
}

int utimensat(int dirfd, const char *path, const struct timespec ts[2], int flags) {
  if (!path)
    return futimens(dirfd, ts);
  px_wchar *w = __px_path_w_at(dirfd, path, 1);
  if (!w)
    return -1;
  DWORD fl = FILE_FLAG_BACKUP_SEMANTICS | ((flags & AT_SYMLINK_NOFOLLOW) ? FILE_FLAG_OPEN_REPARSE_POINT : 0);
  HANDLE h = CreateFileW(w, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL, OPEN_EXISTING, fl, NULL);
  free(w);
  if (h == INVALID_HANDLE_VALUE)
    return __px_fail_win32();
  int r = set_times_h(h, ts);
  CloseHandle(h);
  return r;
}

int futimens(int fd, const struct timespec ts[2]) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r = set_times_h(f->h, ts);
  __px_fdesc_unref(f);
  return r;
}

static int tv_to_ts(const struct timeval *tv, struct timespec ts[2]) {
  if (!tv)
    return 0;
  for (int i = 0; i < 2; i++) {
    ts[i].tv_sec = tv[i].tv_sec;
    ts[i].tv_nsec = tv[i].tv_usec * 1000;
  }
  return 1;
}

int utimes(const char *path, const struct timeval tv[2]) {
  struct timespec ts[2];
  return utimensat(AT_FDCWD, path, tv_to_ts(tv, ts) ? ts : NULL, 0);
}

int lutimes(const char *path, const struct timeval tv[2]) {
  struct timespec ts[2];
  return utimensat(AT_FDCWD, path, tv_to_ts(tv, ts) ? ts : NULL, AT_SYMLINK_NOFOLLOW);
}

int futimes(int fd, const struct timeval tv[2]) {
  struct timespec ts[2];
  return futimens(fd, tv_to_ts(tv, ts) ? ts : NULL);
}

int utime(const char *path, const struct utimbuf *ub) {
  struct timespec ts[2];
  if (ub) {
    ts[0].tv_sec = ub->actime;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = ub->modtime;
    ts[1].tv_nsec = 0;
  }
  return utimensat(AT_FDCWD, path, ub ? ts : NULL, 0);
}

/* ---- special files Windows has no equivalent for ---- */

int mkfifo(const char *path, mode_t mode) {
  (void)path;
  (void)mode;
  errno = ENOSYS;
  return -1;
}

int mkfifoat(int dirfd, const char *path, mode_t mode) {
  (void)dirfd;
  return mkfifo(path, mode);
}

int mknod(const char *path, mode_t mode, dev_t dev) {
  (void)dev;
  if (S_ISREG(mode) || !(mode & S_IFMT)) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, mode & 0777);
    if (fd < 0)
      return -1;
    close(fd);
    return 0;
  }
  errno = EPERM;
  return -1;
}

int mknodat(int dirfd, const char *path, mode_t mode, dev_t dev) {
  (void)dirfd;
  return mknod(path, mode, dev);
}
