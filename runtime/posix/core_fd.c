/* core_fd.c - the process-wide file descriptor table and the basic I/O calls:
 * open/openat/creat/close/read/write/pread/pwrite/lseek/dup/dup2/dup3/pipe/
 * pipe2/fcntl/isatty/ttyname/readv/writev/fsync/fdatasync/ftruncate/flock/
 * lockf.
 *
 * An fd refers to a px_file (an "open file description") holding the Win32
 * handle; dup'ed fds share it (and so its file position and status flags),
 * with a reference count. Handles are created non-inheritable; the spawn code
 * passes children exactly the handles of their fd table. All I/O is binary.
 * A console handle is written as UTF-8 converted to UTF-16 (WriteConsoleW)
 * and read as UTF-16 converted to UTF-8, so UTF-8 text shows correctly. */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/file.h>
#include "px_internal.h"

static px_file **fdtab;
static unsigned char *fdcloexec;
static int fdcap;
static SRWLOCK fdlock;          /* SRWLOCK_INIT is all zeros */
static INIT_ONCE fd_once;

int __px_handle_kind(HANDLE h, int *console_out) {
  if (console_out)
    *console_out = 0;
  if (h == NULL || h == INVALID_HANDLE_VALUE)
    return 0;
  DWORD t = GetFileType(h);
  switch (t & 0x7fff) {
  case FILE_TYPE_DISK:
    return PX_FD_FILE;
  case FILE_TYPE_PIPE:
    return PX_FD_PIPE;
  case FILE_TYPE_CHAR: {
    DWORD mode;
    if (GetConsoleMode(h, &mode)) {
      /* a screen buffer accepts GetConsoleScreenBufferInfo, input does not */
      CONSOLE_SCREEN_BUFFER_INFO csbi;
      if (console_out)
        *console_out = GetConsoleScreenBufferInfo(h, &csbi) != 0;
      return PX_FD_CONSOLE;
    }
    return PX_FD_NULL;
  }
  default:
    return PX_FD_NULL;
  }
}

px_file *__px_fdesc_new(int kind, HANDLE h, int flags) {
  px_file *f = calloc(1, sizeof(px_file));
  if (!f) {
    errno = ENOMEM;
    return NULL;
  }
  f->refs = 1;
  f->kind = kind;
  f->h = h;
  f->flags = flags;
  return f;
}

static void file_free(px_file *f) {
  if (f->ops && f->ops->close)
    f->ops->close(f);
  else if (f->h && f->h != INVALID_HANDLE_VALUE && !f->std_handle)
    CloseHandle(f->h);
  free(f->wpath);
  free(f->inbuf);
  free(f);
}

void __px_fdesc_unref(px_file *f) {
  if (f && InterlockedDecrement64((volatile LONG64 *)&f->refs) == 0)
    file_free(f);
}

static void file_ref(px_file *f) {
  InterlockedIncrement64((volatile LONG64 *)&f->refs);
}

/* Grows the table to hold fd n; called with fdlock held. */
static int grow(int n) {
  if (n < fdcap)
    return 0;
  if (n >= PX_OPEN_MAX) {
    errno = EMFILE;
    return -1;
  }
  int cap = fdcap ? fdcap : 32;
  while (cap <= n)
    cap *= 2;
  if (cap > PX_OPEN_MAX)
    cap = PX_OPEN_MAX;
  px_file **t = realloc(fdtab, cap * sizeof(px_file *));
  if (!t)
    goto nomem;
  fdtab = t;
  unsigned char *c = realloc(fdcloexec, cap);
  if (!c)
    goto nomem;
  fdcloexec = c;
  for (int i = fdcap; i < cap; i++) {
    fdtab[i] = NULL;
    fdcloexec[i] = 0;
  }
  fdcap = cap;
  return 0;
nomem:
  errno = ENOMEM;
  return -1;
}

/* Inherited fds: the msvcrt/ucrt protocol in STARTUPINFO.lpReserved2 (an int
 * count, count flag bytes, then count handles), which the spawn code writes
 * for children and the C runtimes of other programs understand as well. */
#define PX_FOPEN 0x01
#define PX_FPIPE 0x08
#define PX_FDEV 0x40

static void add_std(int fd, HANDLE h, int is_std) {
  (void)is_std;
  /* the same handle for two fds (stdout and stderr often are): share it */
  for (int i = 0; i < fdcap; i++) {
    if (fdtab[i] && fdtab[i]->h == h) {
      if (grow(fd) == 0) {
        file_ref(fdtab[i]);
        fdtab[fd] = fdtab[i];
      }
      return;
    }
  }
  int cout;
  int kind = __px_handle_kind(h, &cout);
  if (!kind)
    return;
  /* inherited: the access is whatever the handle allows */
  px_file *f = __px_fdesc_new(kind, h, O_RDWR);
  if (!f)
    return;
  f->console_out = cout;
  if (grow(fd) == 0)
    fdtab[fd] = f;
  else
    free(f);
}

static BOOL fd_init_once(PINIT_ONCE o, PVOID p, PVOID *ctx) {
  (void)o;
  (void)p;
  (void)ctx;
  AcquireSRWLockExclusive(&fdlock);
  grow(31);
  STARTUPINFOW si;
  memset(&si, 0, sizeof si);
  si.cb = sizeof si;
  GetStartupInfoW(&si);
  if (si.cbReserved2 >= 4 && si.lpReserved2) {
    unsigned char *p8 = si.lpReserved2;
    int count;
    memcpy(&count, p8, 4);
    if (count > 0 && count <= PX_OPEN_MAX &&
        (size_t)si.cbReserved2 >= 4 + (size_t)count * (1 + sizeof(HANDLE))) {
      unsigned char *flags = p8 + 4;
      unsigned char *handles = flags + count;
      for (int i = 0; i < count; i++) {
        HANDLE h;
        memcpy(&h, handles + i * sizeof(HANDLE), sizeof h);
        if ((flags[i] & PX_FOPEN) && h != INVALID_HANDLE_VALUE && h != NULL &&
            (i >= fdcap || !fdtab[i]))
          add_std(i, h, 0);
      }
    }
  }
  static const DWORD std[3] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
  for (int i = 0; i < 3; i++)
    if (!fdtab[i])
      add_std(i, GetStdHandle(std[i]), 1);
  ReleaseSRWLockExclusive(&fdlock);
  return TRUE;
}

void __px_fd_init(void) {
  InitOnceExecuteOnce(&fd_once, fd_init_once, NULL, NULL);
}

px_file *__px_fd_get(int fd) {
  __px_fd_init();
  px_file *f = NULL;
  AcquireSRWLockShared(&fdlock);
  if (fd >= 0 && fd < fdcap && fdtab[fd]) {
    f = fdtab[fd];
    file_ref(f);
  }
  ReleaseSRWLockShared(&fdlock);
  if (!f)
    errno = EBADF;
  return f;
}

HANDLE __px_fd_handle(int fd) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return INVALID_HANDLE_VALUE;
  HANDLE h = f->h;
  __px_fdesc_unref(f);
  return h;
}

int __px_fd_install(px_file *f, int minfd, int cloexec) {
  __px_fd_init();
  if (minfd < 0) {
    errno = EINVAL;
    return -1;
  }
  AcquireSRWLockExclusive(&fdlock);
  int fd = minfd;
  for (;; fd++) {
    if (fd >= fdcap && grow(fd) < 0) {
      ReleaseSRWLockExclusive(&fdlock);
      return -1;
    }
    if (!fdtab[fd])
      break;
  }
  fdtab[fd] = f;
  fdcloexec[fd] = cloexec ? 1 : 0;
  ReleaseSRWLockExclusive(&fdlock);
  return fd;
}

/* ---- fd views (fork, spawn) ---- */

int __px_fdview_take(px_fdview *v) {
  __px_fd_init();
  AcquireSRWLockShared(&fdlock);
  v->n = fdcap;
  v->files = calloc(fdcap ? fdcap : 1, sizeof(px_file *));
  v->cloexec = calloc(fdcap ? fdcap : 1, 1);
  if (!v->files || !v->cloexec) {
    ReleaseSRWLockShared(&fdlock);
    free(v->files);
    free(v->cloexec);
    errno = ENOMEM;
    return -1;
  }
  for (int i = 0; i < fdcap; i++) {
    if (fdtab[i]) {
      v->files[i] = fdtab[i];
      file_ref(fdtab[i]);
      v->cloexec[i] = fdcloexec[i];
    }
  }
  ReleaseSRWLockShared(&fdlock);
  return 0;
}

void __px_fdview_release(px_fdview *v) {
  for (int i = 0; i < v->n; i++)
    if (v->files[i])
      __px_fdesc_unref(v->files[i]);
  free(v->files);
  free(v->cloexec);
  v->files = NULL;
  v->cloexec = NULL;
  v->n = 0;
}

void __px_fdview_swap(px_fdview *v, px_fdview *old) {
  __px_fd_init();
  AcquireSRWLockExclusive(&fdlock);
  old->n = fdcap;
  old->files = fdtab;
  old->cloexec = fdcloexec;
  fdtab = v->files;
  fdcloexec = v->cloexec;
  fdcap = v->n;
  ReleaseSRWLockExclusive(&fdlock);
  v->files = NULL;
  v->cloexec = NULL;
  v->n = 0;
}

/* ---- open ---- */

static mode_t cur_umask = 022;

mode_t umask(mode_t mask) {
  mode_t old = cur_umask;
  cur_umask = mask & 0777;
  return old;
}

/* Opens the Windows path w; returns a new px_file or NULL with errno. */
static px_file *open_w(px_wchar *w, int flags, mode_t mode, int tmp) {
  int acc = flags & O_ACCMODE;
  DWORD access = 0;
  if (flags & O_PATH)
    access = FILE_READ_ATTRIBUTES;
  else if (acc == O_RDONLY)
    access = GENERIC_READ;
  else if (acc == O_WRONLY)
    access = GENERIC_WRITE;
  else
    access = GENERIC_READ | GENERIC_WRITE;
  DWORD disp;
  if ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL))
    disp = CREATE_NEW;
  else if ((flags & (O_CREAT | O_TRUNC)) == (O_CREAT | O_TRUNC))
    disp = CREATE_ALWAYS;
  else if (flags & O_CREAT)
    disp = OPEN_ALWAYS;
  else if (flags & O_TRUNC)
    disp = TRUNCATE_EXISTING;
  else
    disp = OPEN_EXISTING;
  if ((flags & O_TRUNC) && acc == O_RDONLY && !(flags & O_PATH))
    access |= GENERIC_WRITE;   /* Linux truncates even for O_RDONLY */
  DWORD attrs = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS;
  if ((flags & O_CREAT) && !((mode & ~cur_umask) & 0222))
    attrs |= FILE_ATTRIBUTE_READONLY;
  if (flags & O_NOFOLLOW)
    attrs |= FILE_FLAG_OPEN_REPARSE_POINT;
  if (tmp)
    attrs |= FILE_FLAG_DELETE_ON_CLOSE | FILE_ATTRIBUTE_TEMPORARY;
  DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  HANDLE h = CreateFileW(w, access, share, NULL, disp, attrs, NULL);
  if (h == INVALID_HANDLE_VALUE) {
    DWORD e = GetLastError();
    /* Writing to a directory: EISDIR; ERROR_ACCESS_DENIED on a directory too. */
    DWORD a = GetFileAttributesW(w);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && acc != O_RDONLY)
      errno = EISDIR;
    else if (e == 80 /* FILE_EXISTS */ || e == 183)
      errno = EEXIST;
    else if (e == 3 /* PATH_NOT_FOUND */ && (flags & O_CREAT)) {
      errno = ENOENT;
    } else
      __px_set_errno_win32(e);
    return NULL;
  }
  int cout;
  int kind = __px_handle_kind(h, &cout);
  BY_HANDLE_FILE_INFORMATION bhi;
  int isdir = 0;
  if (kind == PX_FD_FILE && GetFileInformationByHandle(h, &bhi) &&
      (bhi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
    isdir = 1;
    kind = PX_FD_DIR;
  }
  if ((flags & O_DIRECTORY) && !isdir) {
    CloseHandle(h);
    errno = ENOTDIR;
    return NULL;
  }
  if (isdir && acc != O_RDONLY) {
    CloseHandle(h);
    errno = EISDIR;
    return NULL;
  }
  px_file *f = __px_fdesc_new(kind, h, flags & (O_ACCMODE | O_APPEND | O_NONBLOCK | O_PATH));
  if (!f) {
    CloseHandle(h);
    return NULL;
  }
  f->console_out = cout;
  if (kind == PX_FD_FILE || kind == PX_FD_DIR) {
    px_wchar full[32768];
    DWORD n = GetFullPathNameW(w, 32768, full, NULL);
    if (n > 0 && n < 32768)
      f->wpath = __px_wdup(full);
  }
  return f;
}

static int do_open(int dirfd, const char *path, int flags, mode_t mode) {
  __px_fd_init();
  if (!path) {
    errno = EFAULT;
    return -1;
  }
  /* /dev/stdin, /dev/stdout, /dev/stderr, /dev/fd/N: dup of that fd */
  if (!strncmp(path, "/dev/", 5)) {
    int which = -1;
    if (!strcmp(path + 5, "stdin")) which = 0;
    else if (!strcmp(path + 5, "stdout")) which = 1;
    else if (!strcmp(path + 5, "stderr")) which = 2;
    else if (!strncmp(path + 5, "fd/", 3) && path[8] >= '0' && path[8] <= '9')
      which = atoi(path + 8);
    if (which >= 0) {
      px_file *f = __px_fd_get(which);
      if (!f)
        return -1;
      int fd = __px_fd_install(f, 0, flags & O_CLOEXEC);
      if (fd < 0)
        __px_fdesc_unref(f);
      return fd;
    }
  }
  int acc = flags & O_ACCMODE;
  px_wchar *w = __px_path_w_at(dirfd, path, acc != O_RDONLY);
  if (!w)
    return -1;
  px_file *f;
  if ((flags & O_TMPFILE) == O_TMPFILE) {
    /* An unnamed file in directory w: a uniquely named delete-on-close file. */
    static volatile long tmp_seq;
    size_t n = __px_wlen(w);
    px_wchar *t = malloc((n + 48) * sizeof(px_wchar));
    if (!t) {
      free(w);
      errno = ENOMEM;
      return -1;
    }
    f = NULL;
    for (int tries = 0; tries < 100 && !f; tries++) {
      unsigned long long v = ((unsigned long long)GetCurrentProcessId() << 32) ^
                             ((unsigned long long)InterlockedIncrement(&tmp_seq) << 16) ^
                             GetTickCount();
      memcpy(t, w, n * sizeof(px_wchar));
      size_t k = n;
      if (k && t[k - 1] == '\\')
        k--;
      static const char pre[] = "\\.px_tmp_";
      for (const char *c = pre; *c; c++)
        t[k++] = (px_wchar)*c;
      for (int d = 0; d < 16; d++, v >>= 4)
        t[k++] = (px_wchar)"0123456789abcdef"[v & 15];
      t[k] = 0;
      int fl = (flags & ~O_TMPFILE) | O_CREAT | O_EXCL;
      if ((fl & O_ACCMODE) == O_RDONLY)
        fl |= O_RDWR;
      f = open_w(t, fl, mode, 1);
      if (!f && errno != EEXIST)
        break;
    }
    free(t);
  } else {
    f = open_w(w, flags, mode, 0);
  }
  free(w);
  if (!f)
    return -1;
  int fd = __px_fd_install(f, 0, flags & O_CLOEXEC);
  if (fd < 0)
    __px_fdesc_unref(f);
  return fd;
}

int open(const char *path, int flags, ...) {
  mode_t mode = 0;
  if ((flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE) {
    va_list ap;
    va_start(ap, flags);
    mode = va_arg(ap, unsigned int);
    va_end(ap);
  }
  return do_open(AT_FDCWD, path, flags, mode);
}

int openat(int dirfd, const char *path, int flags, ...) {
  mode_t mode = 0;
  if ((flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE) {
    va_list ap;
    va_start(ap, flags);
    mode = va_arg(ap, unsigned int);
    va_end(ap);
  }
  return do_open(dirfd, path, flags, mode);
}

int creat(const char *path, mode_t mode) {
  return do_open(AT_FDCWD, path, O_WRONLY | O_CREAT | O_TRUNC, mode);
}

/* Path relative to the directory open on dirfd. */
px_wchar *__px_path_w_at(int dirfd, const char *path, int for_write) {
  if (dirfd == AT_FDCWD || !path || path[0] == '/' || path[0] == '\\' ||
      (path[0] && path[1] == ':'))
    return __px_path_w_mode(path, for_write);
  px_file *f = __px_fd_get(dirfd);
  if (!f)
    return NULL;
  if (f->kind != PX_FD_DIR || !f->wpath) {
    __px_fdesc_unref(f);
    errno = ENOTDIR;
    return NULL;
  }
  px_wchar *rel = __px_path_w_mode(path, for_write);
  if (!rel) {
    __px_fdesc_unref(f);
    return NULL;
  }
  size_t a = __px_wlen(f->wpath), b = __px_wlen(rel);
  px_wchar *out = malloc((a + b + 2) * sizeof(px_wchar));
  if (out) {
    memcpy(out, f->wpath, a * sizeof(px_wchar));
    if (a && out[a - 1] != '\\')
      out[a++] = '\\';
    memcpy(out + a, rel, (b + 1) * sizeof(px_wchar));
  } else {
    errno = ENOMEM;
  }
  free(rel);
  __px_fdesc_unref(f);
  return out;
}

/* ---- close ---- */

int close(int fd) {
  __px_fd_init();
  AcquireSRWLockExclusive(&fdlock);
  if (fd < 0 || fd >= fdcap || !fdtab[fd]) {
    ReleaseSRWLockExclusive(&fdlock);
    errno = EBADF;
    return -1;
  }
  px_file *f = fdtab[fd];
  fdtab[fd] = NULL;
  fdcloexec[fd] = 0;
  ReleaseSRWLockExclusive(&fdlock);
  __px_fdesc_unref(f);
  return 0;
}

/* ---- read / write ---- */

static long console_write(px_file *f, const unsigned char *buf, size_t n) {
  AcquireSRWLockExclusive(&f->lock);
  /* prepend pending partial UTF-8 bytes; keep a new incomplete tail */
  size_t total = f->npend + n;
  unsigned char *tmp = malloc(total ? total : 1);
  if (!tmp) {
    ReleaseSRWLockExclusive(&f->lock);
    errno = ENOMEM;
    return -1;
  }
  memcpy(tmp, f->pend, f->npend);
  memcpy(tmp + f->npend, buf, n);
  size_t use = total;
  /* find an incomplete sequence at the end */
  size_t k = 0;
  while (k < 3 && k < use && (tmp[use - 1 - k] & 0xC0) == 0x80)
    k++;
  if (k < use) {
    unsigned char lead = tmp[use - 1 - k];
    size_t need = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : 0;
    if (lead >= 0xC0 && need > k)
      use = use - 1 - k;
  }
  f->npend = (int)(total - use);
  memcpy(f->pend, tmp + use, f->npend);
  size_t wl;
  px_wchar *w = __px_utf8n_to_w((const char *)tmp, use, &wl);
  free(tmp);
  if (!w) {
    ReleaseSRWLockExclusive(&f->lock);
    return -1;
  }
  size_t off = 0;
  while (off < wl) {
    DWORD chunk = wl - off > 8192 ? 8192 : (DWORD)(wl - off), done = 0;
    if (!WriteConsoleW(f->h, w + off, chunk, &done, NULL)) {
      /* not a console after all (redirected): write the bytes */
      free(w);
      ReleaseSRWLockExclusive(&f->lock);
      DWORD wr;
      if (!WriteFile(f->h, buf, (DWORD)n, &wr, NULL))
        return __px_fail_win32();
      return (long)wr;
    }
    if (!done)
      break;
    off += done;
  }
  free(w);
  ReleaseSRWLockExclusive(&f->lock);
  return (long)n;
}

static long console_read(px_file *f, unsigned char *buf, size_t n) {
  AcquireSRWLockExclusive(&f->lock);
  while (f->inpos >= f->inlen) {
    free(f->inbuf);
    f->inbuf = NULL;
    f->inlen = f->inpos = 0;
    px_wchar w[1024];
    DWORD got = 0;
    if (!ReadConsoleW(f->h, w, 1024, &got, NULL)) {
      ReleaseSRWLockExclusive(&f->lock);
      /* not a console: plain read */
      DWORD rd;
      if (!ReadFile(f->h, buf, (DWORD)(n > 0x7fffffff ? 0x7fffffff : n), &rd, NULL)) {
        if (GetLastError() == 109)
          return 0;
        return __px_fail_win32();
      }
      return (long)rd;
    }
    if (got == 0) {
      ReleaseSRWLockExclusive(&f->lock);
      return 0;
    }
    /* Ctrl-Z at the start of a line is end of file; \r\n becomes \n */
    if (w[0] == 26) {
      ReleaseSRWLockExclusive(&f->lock);
      return 0;
    }
    size_t o = 0;
    for (DWORD i = 0; i < got; i++) {
      if (w[i] == '\r' && i + 1 < got && w[i + 1] == '\n')
        continue;
      if (w[i] == 26)
        break;
      w[o++] = w[i];
    }
    f->inbuf = __px_wn_to_utf8(w, o, &f->inlen);
    if (!f->inbuf) {
      ReleaseSRWLockExclusive(&f->lock);
      return -1;
    }
  }
  size_t take = f->inlen - f->inpos;
  if (take > n)
    take = n;
  memcpy(buf, f->inbuf + f->inpos, take);
  f->inpos += take;
  ReleaseSRWLockExclusive(&f->lock);
  return (long)take;
}

static long file_read(px_file *f, void *buf, size_t n) {
  if (f->ops && f->ops->read)
    return f->ops->read(f, buf, n);
  if ((f->flags & O_ACCMODE) == O_WRONLY || (f->flags & O_PATH)) {
    errno = EBADF;
    return -1;
  }
  if (f->kind == PX_FD_DIR) {
    errno = EISDIR;
    return -1;
  }
  if (n == 0)
    return 0;
  if (f->kind == PX_FD_CONSOLE)
    return console_read(f, buf, n);
  if (f->kind == PX_FD_PIPE && (f->flags & O_NONBLOCK)) {
    DWORD avail = 0;
    if (!PeekNamedPipe(f->h, NULL, 0, NULL, &avail, NULL)) {
      if (GetLastError() == 109)
        return 0;
      return __px_fail_win32();
    }
    if (avail == 0) {
      errno = EAGAIN;
      return -1;
    }
    if (n > avail)
      n = avail;
  } else if (f->kind == PX_FD_PIPE && __px_sig_handlers_installed()) {
    /* W2b sig: a blocking pipe read that signal handlers can interrupt */
    long r = __px_sig_pipe_wait(f->h);
    if (r <= 0)
      return r;
    if (n > (size_t)r)
      n = (size_t)r;
  }
  DWORD rd = 0;
  if (n > 0x7ffff000)
    n = 0x7ffff000;
  if (!ReadFile(f->h, buf, (DWORD)n, &rd, NULL)) {
    DWORD e = GetLastError();
    if (e == 109 /* BROKEN_PIPE */ || e == 38 /* HANDLE_EOF */)
      return 0;
    __px_set_errno_win32(e);
    return -1;
  }
  return (long)rd;
}

static long file_write(px_file *f, const void *buf, size_t n) {
  if (f->ops && f->ops->write)
    return f->ops->write(f, buf, n);
  if ((f->flags & O_ACCMODE) == O_RDONLY && f->kind != PX_FD_CONSOLE && f->kind != PX_FD_NULL &&
      !f->std_handle) {
    errno = EBADF;
    return -1;
  }
  if (f->kind == PX_FD_DIR) {
    errno = EISDIR;
    return -1;
  }
  if (n == 0)
    return 0;
  if (f->kind == PX_FD_CONSOLE && f->console_out)
    return console_write(f, buf, n);
  if (n > 0x7ffff000)
    n = 0x7ffff000;
  DWORD wr = 0;
  BOOL ok;
  if ((f->flags & O_APPEND) && f->kind == PX_FD_FILE) {
    AcquireSRWLockExclusive(&f->lock);
    LARGE_INTEGER zero, pos;
    zero.QuadPart = 0;
    SetFilePointerEx(f->h, zero, &pos, FILE_END);
    ok = WriteFile(f->h, buf, (DWORD)n, &wr, NULL);
    ReleaseSRWLockExclusive(&f->lock);
  } else {
    ok = WriteFile(f->h, buf, (DWORD)n, &wr, NULL);
  }
  if (!ok) {
    DWORD e = GetLastError();
    if (e == 109 || e == 232 || e == 233) {
      __px_sigpipe();   /* W2b sig: default action ends the process */
      errno = EPIPE;
      return -1;
    }
    __px_set_errno_win32(e);
    return -1;
  }
  return (long)wr;
}

ssize_t read(int fd, void *buf, size_t n) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  long r = file_read(f, buf, n);
  __px_fdesc_unref(f);
  return r;
}

ssize_t write(int fd, const void *buf, size_t n) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  long r = file_write(f, buf, n);
  __px_fdesc_unref(f);
  return r;
}

static int positional(px_file *f) {
  if (f->kind == PX_FD_PIPE) {
    errno = ESPIPE;
    return 0;
  }
  if (f->kind != PX_FD_FILE) {
    errno = f->kind == PX_FD_DIR ? EISDIR : ESPIPE;
    return 0;
  }
  return 1;
}

/* pread/pwrite keep the file position, as POSIX says: Windows moves it with
 * an OVERLAPPED offset, so it is restored afterwards (under the lock). */
ssize_t pread(int fd, void *buf, size_t n, off_t off) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  long r = -1;
  if (off < 0)
    errno = EINVAL;
  else if (positional(f)) {
    AcquireSRWLockExclusive(&f->lock);
    LARGE_INTEGER zero, cur;
    zero.QuadPart = 0;
    SetFilePointerEx(f->h, zero, &cur, FILE_CURRENT);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.Offset = (DWORD)off;
    ov.OffsetHigh = (DWORD)((unsigned long)off >> 32);
    DWORD rd = 0;
    if (n > 0x7ffff000)
      n = 0x7ffff000;
    if (ReadFile(f->h, buf, (DWORD)n, &rd, &ov) || GetLastError() == 38)
      r = (long)rd;
    else
      __px_fail_win32();
    SetFilePointerEx(f->h, cur, NULL, FILE_BEGIN);
    ReleaseSRWLockExclusive(&f->lock);
  }
  __px_fdesc_unref(f);
  return r;
}

ssize_t pwrite(int fd, const void *buf, size_t n, off_t off) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  long r = -1;
  if (off < 0)
    errno = EINVAL;
  else if (positional(f)) {
    AcquireSRWLockExclusive(&f->lock);
    LARGE_INTEGER zero, cur;
    zero.QuadPart = 0;
    SetFilePointerEx(f->h, zero, &cur, FILE_CURRENT);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.Offset = (DWORD)off;
    ov.OffsetHigh = (DWORD)((unsigned long)off >> 32);
    DWORD wr = 0;
    if (n > 0x7ffff000)
      n = 0x7ffff000;
    if (WriteFile(f->h, buf, (DWORD)n, &wr, &ov))
      r = (long)wr;
    else
      __px_fail_win32();
    SetFilePointerEx(f->h, cur, NULL, FILE_BEGIN);
    ReleaseSRWLockExclusive(&f->lock);
  }
  __px_fdesc_unref(f);
  return r;
}

ssize_t readv(int fd, const struct iovec *iov, int cnt) {
  if (cnt < 0 || cnt > 1024) {
    errno = EINVAL;
    return -1;
  }
  size_t total = 0;
  for (int i = 0; i < cnt; i++)
    total += iov[i].iov_len;
  char *tmp = malloc(total ? total : 1);
  if (!tmp) {
    errno = ENOMEM;
    return -1;
  }
  ssize_t r = read(fd, tmp, total);
  if (r > 0) {
    size_t off = 0;
    for (int i = 0; i < cnt && off < (size_t)r; i++) {
      size_t k = iov[i].iov_len;
      if (k > (size_t)r - off)
        k = (size_t)r - off;
      memcpy(iov[i].iov_base, tmp + off, k);
      off += k;
    }
  }
  free(tmp);
  return r;
}

ssize_t writev(int fd, const struct iovec *iov, int cnt) {
  if (cnt < 0 || cnt > 1024) {
    errno = EINVAL;
    return -1;
  }
  size_t total = 0;
  for (int i = 0; i < cnt; i++)
    total += iov[i].iov_len;
  char *tmp = malloc(total ? total : 1);
  if (!tmp) {
    errno = ENOMEM;
    return -1;
  }
  size_t off = 0;
  for (int i = 0; i < cnt; i++) {
    memcpy(tmp + off, iov[i].iov_base, iov[i].iov_len);
    off += iov[i].iov_len;
  }
  ssize_t r = write(fd, tmp, total);
  free(tmp);
  return r;
}

ssize_t preadv(int fd, const struct iovec *iov, int cnt, off_t off) {
  size_t total = 0;
  for (int i = 0; i < cnt; i++)
    total += iov[i].iov_len;
  char *tmp = malloc(total ? total : 1);
  if (!tmp) {
    errno = ENOMEM;
    return -1;
  }
  ssize_t r = pread(fd, tmp, total, off);
  size_t o = 0;
  for (int i = 0; r > 0 && i < cnt && o < (size_t)r; i++) {
    size_t k = iov[i].iov_len < (size_t)r - o ? iov[i].iov_len : (size_t)r - o;
    memcpy(iov[i].iov_base, tmp + o, k);
    o += k;
  }
  free(tmp);
  return r;
}

ssize_t pwritev(int fd, const struct iovec *iov, int cnt, off_t off) {
  size_t total = 0;
  for (int i = 0; i < cnt; i++)
    total += iov[i].iov_len;
  char *tmp = malloc(total ? total : 1);
  if (!tmp) {
    errno = ENOMEM;
    return -1;
  }
  size_t o = 0;
  for (int i = 0; i < cnt; i++) {
    memcpy(tmp + o, iov[i].iov_base, iov[i].iov_len);
    o += iov[i].iov_len;
  }
  ssize_t r = pwrite(fd, tmp, total, off);
  free(tmp);
  return r;
}

off_t lseek(int fd, off_t off, int whence) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  off_t r = -1;
  if (f->kind == PX_FD_PIPE || f->kind == PX_FD_CONSOLE || f->kind == PX_FD_SOCKET) {
    errno = ESPIPE;
  } else if (f->kind == PX_FD_NULL) {
    r = 0;
  } else if (f->kind == PX_FD_DIR) {
    r = 0;   /* rewinddir-style seeks on a directory fd are accepted */
  } else if (whence < 0 || whence > 2) {
    errno = EINVAL;
  } else {
    LARGE_INTEGER d, np;
    d.QuadPart = off;
    if (!SetFilePointerEx(f->h, d, &np, whence == 0 ? FILE_BEGIN : whence == 1 ? FILE_CURRENT : FILE_END))
      __px_fail_win32();
    else
      r = np.QuadPart;
  }
  __px_fdesc_unref(f);
  return r;
}

/* ---- dup ---- */

int dup(int fd) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r = __px_fd_install(f, 0, 0);
  if (r < 0)
    __px_fdesc_unref(f);
  return r;
}

int dup3(int oldfd, int newfd, int flags) {
  if (oldfd == newfd) {
    errno = EINVAL;
    return -1;
  }
  if (newfd < 0 || newfd >= PX_OPEN_MAX || (flags & ~O_CLOEXEC)) {
    errno = EBADF;
    return -1;
  }
  px_file *f = __px_fd_get(oldfd);
  if (!f)
    return -1;
  AcquireSRWLockExclusive(&fdlock);
  if (grow(newfd) < 0) {
    ReleaseSRWLockExclusive(&fdlock);
    __px_fdesc_unref(f);
    return -1;
  }
  px_file *old = fdtab[newfd];
  fdtab[newfd] = f;
  fdcloexec[newfd] = (flags & O_CLOEXEC) ? 1 : 0;
  ReleaseSRWLockExclusive(&fdlock);
  if (old)
    __px_fdesc_unref(old);
  return newfd;
}

int dup2(int oldfd, int newfd) {
  if (oldfd == newfd) {
    px_file *f = __px_fd_get(oldfd);
    if (!f)
      return -1;
    __px_fdesc_unref(f);
    return newfd;
  }
  return dup3(oldfd, newfd, 0);
}

/* ---- pipe ---- */

int pipe2(int fds[2], int flags) {
  if (flags & ~(O_CLOEXEC | O_NONBLOCK | O_DIRECT)) {
    errno = EINVAL;
    return -1;
  }
  __px_fd_init();
  HANDLE r, w;
  if (!CreatePipe(&r, &w, NULL, 65536))
    return __px_fail_win32();
  int nb = flags & O_NONBLOCK;
  px_file *fr = __px_fdesc_new(PX_FD_PIPE, r, O_RDONLY | nb);
  px_file *fw = __px_fdesc_new(PX_FD_PIPE, w, O_WRONLY | nb);
  if (!fr || !fw) {
    free(fr);
    free(fw);
    CloseHandle(r);
    CloseHandle(w);
    return -1;
  }
  int a = __px_fd_install(fr, 0, flags & O_CLOEXEC);
  if (a < 0) {
    __px_fdesc_unref(fr);
    __px_fdesc_unref(fw);
    return -1;
  }
  int b = __px_fd_install(fw, 0, flags & O_CLOEXEC);
  if (b < 0) {
    close(a);
    __px_fdesc_unref(fw);
    return -1;
  }
  fds[0] = a;
  fds[1] = b;
  return 0;
}

int pipe(int fds[2]) {
  return pipe2(fds, 0);
}

/* ---- fcntl ---- */

static int do_lock(px_file *f, int cmd, struct flock *fl) {
  if (f->kind != PX_FD_FILE) {
    errno = EINVAL;
    return -1;
  }
  LARGE_INTEGER zero, base;
  zero.QuadPart = 0;
  base.QuadPart = 0;
  if (fl->l_whence == SEEK_CUR)
    SetFilePointerEx(f->h, zero, &base, FILE_CURRENT);
  else if (fl->l_whence == SEEK_END)
    GetFileSizeEx(f->h, &base);
  long start = base.QuadPart + fl->l_start;
  long len = fl->l_len;
  if (len < 0) {
    start += len;
    len = -len;
  }
  if (start < 0) {
    errno = EINVAL;
    return -1;
  }
  unsigned long ulen = len == 0 ? ~0ul - (unsigned long)start : (unsigned long)len;
  OVERLAPPED ov;
  memset(&ov, 0, sizeof ov);
  ov.Offset = (DWORD)start;
  ov.OffsetHigh = (DWORD)((unsigned long)start >> 32);
  if (cmd == F_GETLK || cmd == F_OFD_GETLK) {
    /* probe: try to take the lock and release it */
    DWORD fl2 = LOCKFILE_FAIL_IMMEDIATELY | (fl->l_type == F_WRLCK ? LOCKFILE_EXCLUSIVE_LOCK : 0);
    if (LockFileEx(f->h, fl2, 0, (DWORD)ulen, (DWORD)(ulen >> 32), &ov)) {
      UnlockFileEx(f->h, 0, (DWORD)ulen, (DWORD)(ulen >> 32), &ov);
      fl->l_type = F_UNLCK;
    } else {
      fl->l_pid = -1;
    }
    return 0;
  }
  if (fl->l_type == F_UNLCK) {
    if (!UnlockFileEx(f->h, 0, (DWORD)ulen, (DWORD)(ulen >> 32), &ov) && GetLastError() != 158)
      return __px_fail_win32();
    return 0;
  }
  DWORD lf = fl->l_type == F_WRLCK ? LOCKFILE_EXCLUSIVE_LOCK : 0;
  if (cmd == F_SETLK || cmd == F_OFD_SETLK)
    lf |= LOCKFILE_FAIL_IMMEDIATELY;
  if (!LockFileEx(f->h, lf, 0, (DWORD)ulen, (DWORD)(ulen >> 32), &ov)) {
    DWORD e = GetLastError();
    errno = (e == 33 || e == 167) ? EAGAIN : __px_errno_from_win32(e);
    return -1;
  }
  return 0;
}

int fcntl(int fd, int cmd, ...) {
  va_list ap;
  va_start(ap, cmd);
  long arg = va_arg(ap, long);
  va_end(ap);
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r = -1;
  switch (cmd) {
  case F_DUPFD:
  case F_DUPFD_CLOEXEC:
    r = __px_fd_install(f, (int)arg, cmd == F_DUPFD_CLOEXEC);
    if (r >= 0)
      return r;   /* the reference moved to the new fd */
    break;
  case F_GETFD:
    AcquireSRWLockShared(&fdlock);
    r = fd < fdcap && fdcloexec[fd] ? FD_CLOEXEC : 0;
    ReleaseSRWLockShared(&fdlock);
    break;
  case F_SETFD:
    AcquireSRWLockExclusive(&fdlock);
    if (fd < fdcap)
      fdcloexec[fd] = (arg & FD_CLOEXEC) ? 1 : 0;
    ReleaseSRWLockExclusive(&fdlock);
    r = 0;
    break;
  case F_GETFL:
    r = f->flags;
    break;
  case F_SETFL: {
    int keep = f->flags & ~(O_APPEND | O_NONBLOCK);
    f->flags = keep | ((int)arg & (O_APPEND | O_NONBLOCK));
    r = 0;
    break;
  }
  case F_GETLK:
  case F_SETLK:
  case F_SETLKW:
  case F_OFD_GETLK:
  case F_OFD_SETLK:
  case F_OFD_SETLKW:
    r = do_lock(f, cmd, (struct flock *)arg);
    break;
  case F_GETPIPE_SZ:
    r = 65536;
    break;
  case F_SETPIPE_SZ:
    r = (int)arg;
    break;
  case F_GETOWN:
  case F_SETOWN:
    r = 0;
    break;
  default:
    errno = EINVAL;
  }
  __px_fdesc_unref(f);
  return r;
}

int flock(int fd, int op) {
  struct flock fl;
  memset(&fl, 0, sizeof fl);
  fl.l_whence = SEEK_SET;
  if (op & LOCK_UN)
    fl.l_type = F_UNLCK;
  else if (op & LOCK_EX)
    fl.l_type = F_WRLCK;
  else if (op & LOCK_SH)
    fl.l_type = F_RDLCK;
  else {
    errno = EINVAL;
    return -1;
  }
  int r = fcntl(fd, (op & LOCK_NB) || fl.l_type == F_UNLCK ? F_SETLK : F_SETLKW, &fl);
  if (r < 0 && errno == EAGAIN)
    errno = EWOULDBLOCK;
  return r;
}

int lockf(int fd, int cmd, off_t len) {
  struct flock fl;
  memset(&fl, 0, sizeof fl);
  fl.l_whence = SEEK_CUR;
  fl.l_len = len;
  switch (cmd) {
  case F_ULOCK: fl.l_type = F_UNLCK; return fcntl(fd, F_SETLK, &fl);
  case F_LOCK: fl.l_type = F_WRLCK; return fcntl(fd, F_SETLKW, &fl);
  case F_TLOCK: fl.l_type = F_WRLCK; return fcntl(fd, F_SETLK, &fl);
  case F_TEST:
    fl.l_type = F_WRLCK;
    if (fcntl(fd, F_GETLK, &fl) < 0)
      return -1;
    if (fl.l_type == F_UNLCK)
      return 0;
    errno = EACCES;
    return -1;
  }
  errno = EINVAL;
  return -1;
}

/* ---- terminals ---- */

int isatty(int fd) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return 0;
  int r = f->kind == PX_FD_CONSOLE;
  __px_fdesc_unref(f);
  if (!r)
    errno = ENOTTY;
  return r;
}

int ttyname_r(int fd, char *buf, size_t len) {
  if (!isatty(fd))
    return errno == EBADF ? EBADF : ENOTTY;
  if (len < 9)
    return ERANGE;
  memcpy(buf, "/dev/tty", 9);
  return 0;
}

char *ttyname(int fd) {
  static char name[16];
  int e = ttyname_r(fd, name, sizeof name);
  if (e) {
    errno = e;
    return NULL;
  }
  return name;
}

/* ---- sync / truncate ---- */

int fsync(int fd) {
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r = 0;
  if (f->kind == PX_FD_FILE && !FlushFileBuffers(f->h)) {
    if (GetLastError() != 5)   /* read-only handles cannot be flushed: fine */
      r = __px_fail_win32();
  }
  __px_fdesc_unref(f);
  return r;
}

int fdatasync(int fd) {
  return fsync(fd);
}

int syncfs(int fd) {
  return fsync(fd) < 0 && errno != EINVAL ? -1 : 0;
}

void sync(void) {
}

int ftruncate(int fd, off_t len) {
  if (len < 0) {
    errno = EINVAL;
    return -1;
  }
  px_file *f = __px_fd_get(fd);
  if (!f)
    return -1;
  int r = -1;
  if (f->kind != PX_FD_FILE || (f->flags & O_ACCMODE) == O_RDONLY) {
    errno = f->kind == PX_FD_FILE ? EBADF : EINVAL;
  } else {
    AcquireSRWLockExclusive(&f->lock);
    LARGE_INTEGER zero, cur, to;
    zero.QuadPart = 0;
    to.QuadPart = len;
    SetFilePointerEx(f->h, zero, &cur, FILE_CURRENT);
    if (SetFilePointerEx(f->h, to, NULL, FILE_BEGIN) && SetEndOfFile(f->h))
      r = 0;
    else
      __px_fail_win32();
    SetFilePointerEx(f->h, cur, NULL, FILE_BEGIN);
    ReleaseSRWLockExclusive(&f->lock);
  }
  __px_fdesc_unref(f);
  return r;
}

int truncate(const char *path, off_t len) {
  int fd = open(path, O_WRONLY);
  if (fd < 0)
    return -1;
  int r = ftruncate(fd, len);
  int e = errno;
  close(fd);
  errno = e;
  return r;
}

int posix_fallocate(int fd, off_t off, off_t len) {
  struct stat st;
  if (off < 0 || len <= 0)
    return EINVAL;
  if (fstat(fd, &st) < 0)
    return errno;
  if (!S_ISREG(st.st_mode))
    return ENODEV;
  if (st.st_size < off + len && ftruncate(fd, off + len) < 0)
    return errno;
  return 0;
}

int posix_fadvise(int fd, off_t off, off_t len, int advice) {
  (void)off;
  (void)len;
  (void)advice;
  px_file *f = __px_fd_get(fd);
  if (!f)
    return EBADF;
  int r = f->kind == PX_FD_PIPE ? ESPIPE : 0;
  __px_fdesc_unref(f);
  return r;
}
