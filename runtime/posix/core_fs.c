/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_fs.c - names in the file system: unlink, unlinkat, rename, renameat,
 * renameat2, mkdir, mkdirat, rmdir, chdir, fchdir, getcwd, get_current_dir_name,
 * getwd, link, linkat, symlink, symlinkat, readlink, readlinkat, realpath,
 * canonicalize_file_name, statvfs, fstatvfs, pathconf, fpathconf, chroot.
 *
 * unlink removes read-only files too (POSIX only needs write access to the
 * directory). An open file can be unlinked (files are opened with
 * FILE_SHARE_DELETE); the name may stay visible until the last handle is
 * closed on Windows versions without POSIX delete semantics.
 * getcwd returns "C:/x/y". symlink uses CreateSymbolicLinkW with the
 * unprivileged flag (needs developer mode on Windows; EPERM otherwise). */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include "px_internal.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static int unlink_w(const px_wchar *w) {
  DWORD a = GetFileAttributesW(w);
  if (a == INVALID_FILE_ATTRIBUTES)
    return __px_fail_win32();
  if ((a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT)) {
    errno = EISDIR;
    return -1;
  }
  if (a & FILE_ATTRIBUTE_DIRECTORY) {
    /* a directory symlink or junction is removed with RemoveDirectoryW */
    if (!RemoveDirectoryW(w))
      return __px_fail_win32();
    return 0;
  }
  /* POSIX delete semantics where available: the name goes away at once */
  HANDLE h = CreateFileW(w, DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                         OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    PX_FILE_DISPOSITION_INFO_EX di;
    di.Flags = PX_FILE_DISPOSITION_FLAG_DELETE | PX_FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
               PX_FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE;
    BOOL ok = SetFileInformationByHandle(h, PX_FileDispositionInfoEx, &di, sizeof di);
    CloseHandle(h);
    if (ok)
      return 0;
  }
  if (DeleteFileW(w))
    return 0;
  DWORD e = GetLastError();
  if (e == 5 && (a & FILE_ATTRIBUTE_READONLY)) {
    SetFileAttributesW(w, a & ~FILE_ATTRIBUTE_READONLY);
    if (DeleteFileW(w))
      return 0;
    e = GetLastError();
    SetFileAttributesW(w, a);
  }
  __px_set_errno_win32(e);
  return -1;
}

static int rmdir_w(const px_wchar *w) {
  DWORD a = GetFileAttributesW(w);
  if (a == INVALID_FILE_ATTRIBUTES)
    return __px_fail_win32();
  if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
    errno = ENOTDIR;
    return -1;
  }
  if (!RemoveDirectoryW(w)) {
    DWORD e = GetLastError();
    errno = e == 145 ? ENOTEMPTY : e == 32 ? EBUSY : __px_errno_from_win32(e);
    return -1;
  }
  return 0;
}

int unlinkat(int dirfd, const char *path, int flags) {
  px_wchar *w = __px_path_w_at(dirfd, path, 0);
  if (!w)
    return -1;
  int r = (flags & AT_REMOVEDIR) ? rmdir_w(w) : unlink_w(w);
  free(w);
  return r;
}

int unlink(const char *path) {
  return unlinkat(AT_FDCWD, path, 0);
}

int rmdir(const char *path) {
  return unlinkat(AT_FDCWD, path, AT_REMOVEDIR);
}

int renameat2(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned flags) {
  px_wchar *a = __px_path_w_at(olddirfd, oldpath, 0);
  if (!a)
    return -1;
  px_wchar *b = __px_path_w_at(newdirfd, newpath, 0);
  if (!b) {
    free(a);
    return -1;
  }
  int r = 0;
  DWORD sa = GetFileAttributesW(a), sb = GetFileAttributesW(b);
  if (sa == INVALID_FILE_ATTRIBUTES) {
    r = __px_fail_win32();
  } else if ((flags & 1 /* RENAME_NOREPLACE */) && sb != INVALID_FILE_ATTRIBUTES) {
    errno = EEXIST;
    r = -1;
  } else {
    if (sb != INVALID_FILE_ATTRIBUTES && (sb & FILE_ATTRIBUTE_DIRECTORY)) {
      if (!(sa & FILE_ATTRIBUTE_DIRECTORY)) {
        errno = EISDIR;
        r = -1;
      } else if (!RemoveDirectoryW(b)) {
        /* replacing a directory needs it empty (POSIX); same file is fine */
        DWORD e = GetLastError();
        errno = e == 145 ? ENOTEMPTY : __px_errno_from_win32(e);
        r = -1;
      }
    } else if (sb != INVALID_FILE_ATTRIBUTES && (sa & FILE_ATTRIBUTE_DIRECTORY)) {
      errno = ENOTDIR;
      r = -1;
    }
    if (r == 0 && !MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
      DWORD e = GetLastError();
      if (e == 5 && sb != INVALID_FILE_ATTRIBUTES && (sb & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(b, sb & ~FILE_ATTRIBUTE_READONLY);
        if (MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
          goto done;
        e = GetLastError();
      }
      __px_set_errno_win32(e);
      r = -1;
    }
  }
done:
  free(a);
  free(b);
  return r;
}

int renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath) {
  return renameat2(olddirfd, oldpath, newdirfd, newpath, 0);
}

int rename(const char *oldpath, const char *newpath) {
  return renameat2(AT_FDCWD, oldpath, AT_FDCWD, newpath, 0);
}

int mkdirat(int dirfd, const char *path, mode_t mode) {
  (void)mode;
  px_wchar *w = __px_path_w_at(dirfd, path, 0);
  if (!w)
    return -1;
  int r = 0;
  if (!CreateDirectoryW(w, NULL)) {
    DWORD e = GetLastError();
    errno = e == 183 || e == 80 ? EEXIST : __px_errno_from_win32(e);
    r = -1;
  }
  free(w);
  return r;
}

int mkdir(const char *path, mode_t mode) {
  return mkdirat(AT_FDCWD, path, mode);
}

/* ---- current directory ---- */

static int chdir_w(const px_wchar *w) {
  DWORD a = GetFileAttributesW(w);
  if (a == INVALID_FILE_ATTRIBUTES)
    return __px_fail_win32();
  if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
    errno = ENOTDIR;
    return -1;
  }
  if (!SetCurrentDirectoryW(w))
    return __px_fail_win32();
  return 0;
}

int chdir(const char *path) {
  px_wchar *w = __px_path_w(path);
  if (!w)
    return -1;
  int r = chdir_w(w);
  free(w);
  return r;
}

int fchdir(int fd) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r;
  if (f->kind != PX_FD_DIR || !f->wpath) {
    errno = ENOTDIR;
    r = -1;
  } else {
    r = chdir_w(f->wpath);
  }
  __px_fdesc_unref(f);
  return r;
}

char *getcwd(char *buf, size_t size) {
  px_wchar w[32768];
  DWORD n = GetCurrentDirectoryW(32768, w);
  if (!n || n >= 32768) {
    __px_fail_win32();
    return NULL;
  }
  /* "C:\" stays "C:/"; other trailing separators are dropped */
  char *s = __px_path_from_w(w);
  if (!s)
    return NULL;
  size_t len = strlen(s);
  if (len > 3 && s[len - 1] == '/')
    s[--len] = 0;
  if (!buf) {
    if (size && size <= len) {
      free(s);
      errno = ERANGE;
      return NULL;
    }
    return s;
  }
  if (size == 0) {
    free(s);
    errno = EINVAL;
    return NULL;
  }
  if (len + 1 > size) {
    free(s);
    errno = ERANGE;
    return NULL;
  }
  memcpy(buf, s, len + 1);
  free(s);
  return buf;
}

char *get_current_dir_name(void) {
  return getcwd(NULL, 0);
}

char *getwd(char *buf) {
  return getcwd(buf, PATH_MAX);
}

int chroot(const char *path) {
  (void)path;
  errno = EPERM;
  return -1;
}

/* ---- links ---- */

int linkat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags) {
  (void)flags;
  px_wchar *a = __px_path_w_at(olddirfd, oldpath, 0);
  if (!a)
    return -1;
  px_wchar *b = __px_path_w_at(newdirfd, newpath, 0);
  if (!b) {
    free(a);
    return -1;
  }
  int r = 0;
  if (!CreateHardLinkW(b, a, NULL)) {
    DWORD e = GetLastError();
    errno = e == 183 || e == 80 ? EEXIST : e == 1 || e == 50 ? EPERM : __px_errno_from_win32(e);
    r = -1;
  }
  free(a);
  free(b);
  return r;
}

int link(const char *oldpath, const char *newpath) {
  return linkat(AT_FDCWD, oldpath, AT_FDCWD, newpath, 0);
}

int symlinkat(const char *target, int newdirfd, const char *linkpath) {
  px_wchar *l = __px_path_w_at(newdirfd, linkpath, 0);
  if (!l)
    return -1;
  /* a relative target stays relative (to the link's directory) */
  px_wchar *t;
  if (target[0] == '/' || (target[0] && target[1] == ':'))
    t = __px_path_w(target);
  else {
    t = __px_utf8_to_w(target);
    if (t)
      for (px_wchar *q = t; *q; q++)
        if (*q == '/')
          *q = '\\';
  }
  if (!t) {
    free(l);
    return -1;
  }
  if (GetFileAttributesW(l) != INVALID_FILE_ATTRIBUTES) {
    free(l);
    free(t);
    errno = EEXIST;
    return -1;
  }
  /* is the target a directory? (resolve relative to the link's directory) */
  DWORD flags = SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
  {
    px_wchar *probe = t;
    px_wchar *joined = NULL;
    if (!(t[0] == '\\' || (t[0] && t[1] == ':'))) {
      size_t ln = __px_wlen(l), tn = __px_wlen(t);
      joined = malloc((ln + tn + 2) * sizeof(px_wchar));
      if (joined) {
        memcpy(joined, l, ln * sizeof(px_wchar));
        size_t k = ln;
        while (k > 0 && joined[k - 1] != '\\')
          k--;
        memcpy(joined + k, t, (tn + 1) * sizeof(px_wchar));
        probe = joined;
      }
    }
    DWORD a = GetFileAttributesW(probe);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY))
      flags |= SYMBOLIC_LINK_FLAG_DIRECTORY;
    free(joined);
  }
  int r = 0;
  if (!CreateSymbolicLinkW(l, t, flags)) {
    DWORD e = GetLastError();
    if (e == 87 /* old Windows: no unprivileged flag */ &&
        CreateSymbolicLinkW(l, t, flags & ~SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE))
      goto ok;
    e = GetLastError();
    errno = e == 1314 || e == 1 || e == 50 || e == 120 ? EPERM : __px_errno_from_win32(e);
    r = -1;
  }
ok:
  /* Some implementations (Wine) report success without creating anything. */
  if (r == 0 && GetFileAttributesW(l) == INVALID_FILE_ATTRIBUTES) {
    errno = EPERM;
    r = -1;
  }
  free(l);
  free(t);
  return r;
}

int symlink(const char *target, const char *linkpath) {
  return symlinkat(target, AT_FDCWD, linkpath);
}

/* REPARSE_DATA_BUFFER for symbolic links and mount points */
typedef struct {
  DWORD ReparseTag;
  WORD ReparseDataLength;
  WORD Reserved;
  WORD SubstituteNameOffset;
  WORD SubstituteNameLength;
  WORD PrintNameOffset;
  WORD PrintNameLength;
  /* symlinks have a DWORD Flags here, mount points do not */
  unsigned char rest[1];
} px_reparse;

/* The target of the symlink at w as POSIX UTF-8 (malloc'd), or NULL. */
static char *read_link_w(const px_wchar *w) {
  HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
  if (h == INVALID_HANDLE_VALUE) {
    __px_fail_win32();
    return NULL;
  }
  static const int bufsz = 16384 + 64;
  unsigned char *buf = malloc(bufsz);
  DWORD got = 0;
  if (!buf) {
    CloseHandle(h);
    errno = ENOMEM;
    return NULL;
  }
  if (!DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, NULL, 0, buf, bufsz, &got, NULL)) {
    DWORD e = GetLastError();
    CloseHandle(h);
    free(buf);
    errno = (e == 4390 || e == 1 || e == 50) ? EINVAL : __px_errno_from_win32(e);
    return NULL;
  }
  CloseHandle(h);
  px_reparse *rp = (px_reparse *)buf;
  const unsigned char *pathbuf;
  if (rp->ReparseTag == IO_REPARSE_TAG_SYMLINK)
    pathbuf = rp->rest + 4;
  else if (rp->ReparseTag == IO_REPARSE_TAG_MOUNT_POINT)
    pathbuf = rp->rest;
  else {
    free(buf);
    errno = EINVAL;
    return NULL;
  }
  /* prefer the print name; fall back to the substitute name */
  WORD off = rp->PrintNameOffset, len = rp->PrintNameLength;
  if (!len) {
    off = rp->SubstituteNameOffset;
    len = rp->SubstituteNameLength;
  }
  const px_wchar *name = (const px_wchar *)(pathbuf + off);
  size_t n = len / 2;
  px_wchar *tmp = malloc((n + 1) * sizeof(px_wchar));
  char *res = NULL;
  if (tmp) {
    memcpy(tmp, name, n * sizeof(px_wchar));
    tmp[n] = 0;
    /* \??\C:\x -> C:\x */
    px_wchar *t = tmp;
    if (t[0] == '\\' && t[1] == '?' && t[2] == '?' && t[3] == '\\')
      t += 4;
    int absolute = (t[0] && t[1] == ':') || (t[0] == '\\' && t[1] == '\\');
    if (absolute)
      res = __px_path_from_w(t);
    else {
      res = __px_w_to_utf8(t);
      if (res)
        for (char *q = res; *q; q++)
          if (*q == '\\')
            *q = '/';
    }
    free(tmp);
  }
  free(buf);
  return res;
}

ssize_t readlinkat(int dirfd, const char *path, char *buf, size_t size) {
  char *target = NULL;
  if (path && !strcmp(path, "/proc/self/exe")) {
    px_wchar m[32768];
    DWORD n = GetModuleFileNameW(NULL, m, 32768);
    if (!n || n >= 32768) {
      __px_fail_win32();
      return -1;
    }
    m[n] = 0;
    target = __px_path_from_w(m);
  } else if (path && !strcmp(path, "/proc/self/cwd")) {
    target = getcwd(NULL, 0);
  } else if (path && !strncmp(path, "/proc/self/fd/", 14)) {
    px_file *f = __px_fd_get(atoi(path + 14));
    if (!f)
      return -1;
    if (f->wpath)
      target = __px_path_from_w(f->wpath);
    else {
      target = malloc(32);
      if (target)
        strcpy(target, f->kind == PX_FD_PIPE ? "pipe:[0]" : "/dev/tty");
    }
    __px_fdesc_unref(f);
  } else {
    px_wchar *w = __px_path_w_at(dirfd, path, 0);
    if (!w)
      return -1;
    target = read_link_w(w);
    free(w);
  }
  if (!target)
    return -1;
  size_t n = strlen(target);
  if (n > size)
    n = size;
  memcpy(buf, target, n);
  free(target);
  return (ssize_t)n;
}

ssize_t readlink(const char *path, char *buf, size_t size) {
  return readlinkat(AT_FDCWD, path, buf, size);
}

/* realpath: the absolute path with symlinks resolved (via the handle's
 * final path), as "C:/x/y". The file must exist (POSIX). */
char *realpath(const char *path, char *resolved) {
  if (!path) {
    errno = EINVAL;
    return NULL;
  }
  px_wchar *w = __px_path_w(path);
  if (!w)
    return NULL;
  HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
  char *s = NULL;
  if (h != INVALID_HANDLE_VALUE) {
    px_wchar fin[32768];
    DWORD n = GetFinalPathNameByHandleW(h, fin, 32768, VOLUME_NAME_DOS | FILE_NAME_NORMALIZED);
    CloseHandle(h);
    if (n > 0 && n < 32768)
      s = __px_path_from_w(fin);
    if (!s) {
      px_wchar full[32768];
      n = GetFullPathNameW(w, 32768, full, NULL);
      if (n > 0 && n < 32768)
        s = __px_path_from_w(full);
    }
  } else {
    __px_fail_win32();
  }
  free(w);
  if (!s)
    return NULL;
  size_t len = strlen(s);
  if (len > 3 && s[len - 1] == '/')
    s[--len] = 0;
  if (!resolved)
    return s;
  if (len >= PATH_MAX) {
    free(s);
    errno = ENAMETOOLONG;
    return NULL;
  }
  memcpy(resolved, s, len + 1);
  free(s);
  return resolved;
}

char *canonicalize_file_name(const char *path) {
  return realpath(path, NULL);
}

/* ---- file system information ---- */

static int statvfs_w(const px_wchar *w, struct statvfs *sv) {
  px_wchar root[MAX_PATH + 1];
  if (!GetVolumePathNameW(w, root, MAX_PATH + 1))
    return __px_fail_win32();
  ULARGE_INTEGER avail, total, freeb;
  if (!GetDiskFreeSpaceExW(root, &avail, &total, &freeb))
    return __px_fail_win32();
  DWORD serial = 0, maxlen = 255, fsflags = 0;
  GetVolumeInformationW(root, NULL, 0, &serial, &maxlen, &fsflags, NULL, 0);
  memset(sv, 0, sizeof *sv);
  sv->f_bsize = 4096;
  sv->f_frsize = 4096;
  sv->f_blocks = total.QuadPart / 4096;
  sv->f_bfree = freeb.QuadPart / 4096;
  sv->f_bavail = avail.QuadPart / 4096;
  sv->f_files = 1u << 24;
  sv->f_ffree = 1u << 23;
  sv->f_favail = 1u << 23;
  sv->f_fsid = serial;
  sv->f_flag = (fsflags & 0x00080000 /* FILE_READ_ONLY_VOLUME */) ? ST_RDONLY : 0;
  sv->f_namemax = maxlen;
  return 0;
}

int statvfs(const char *path, struct statvfs *sv) {
  px_wchar *w = __px_path_w(path);
  if (!w)
    return -1;
  px_wchar full[32768];
  DWORD n = GetFullPathNameW(w, 32768, full, NULL);
  free(w);
  if (!n || n >= 32768)
    return __px_fail_win32();
  if (GetFileAttributesW(full) == INVALID_FILE_ATTRIBUTES)
    return __px_fail_win32();
  return statvfs_w(full, sv);
}

int fstatvfs(int fd, struct statvfs *sv) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r;
  if (f->wpath) {
    r = statvfs_w(f->wpath, sv);
  } else {
    px_wchar cwd[MAX_PATH + 1];
    GetCurrentDirectoryW(MAX_PATH + 1, cwd);
    r = statvfs_w(cwd, sv);
  }
  __px_fdesc_unref(f);
  return r;
}

static long pathconf_value(int name) {
  switch (name) {
  case _PC_LINK_MAX: return 1024;
  case _PC_MAX_CANON: return 255;
  case _PC_MAX_INPUT: return 255;
  case _PC_NAME_MAX: return 255;
  case _PC_PATH_MAX: return PATH_MAX;
  case _PC_PIPE_BUF: return 4096;
  case _PC_CHOWN_RESTRICTED: return 1;
  case _PC_NO_TRUNC: return 1;
  case _PC_VDISABLE: return 0;
  case _PC_SYMLINK_MAX: return PATH_MAX;
  }
  errno = EINVAL;
  return -1;
}

long pathconf(const char *path, int name) {
  struct stat st;
  if (stat(path, &st) < 0)
    return -1;
  return pathconf_value(name);
}

long fpathconf(int fd, int name) {
  struct stat st;
  if (fstat(fd, &st) < 0)
    return -1;
  return pathconf_value(name);
}
