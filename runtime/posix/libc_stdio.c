/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_stdio.c - FILE streams over the POSIX fd calls: buffering, line/char/block
 * I/O, positioning, memory streams, cookies, temporary files. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio_ext.h>
#include "libc_internal.h"

/* ---- fd, memory and cookie backends ---- */

static ssize_t fd_read(FILE *f, unsigned char *b, size_t n) { return read(f->fd, b, n); }
static ssize_t fd_write(FILE *f, const unsigned char *b, size_t n) {
  size_t done = 0;
  while (done < n) {
    ssize_t w = write(f->fd, b + done, n - done);
    if (w < 0) return done ? (ssize_t)done : -1;
    done += (size_t)w;
  }
  return (ssize_t)done;
}
static off64_t fd_seek(FILE *f, off64_t off, int wh) { return lseek(f->fd, off, wh); }
static int fd_close(FILE *f) { return close(f->fd); }
static const struct px_ops fd_ops = {fd_read, fd_write, fd_seek, fd_close};

/* open_memstream: growing buffer published through *bufp / *sizep */
static ssize_t ms_write(FILE *f, const unsigned char *b, size_t n) {
  size_t need = f->mem_pos + n + 1;
  if (need > f->mem_cap) {
    size_t nc = f->mem_cap ? f->mem_cap : 64;
    while (nc < need) nc *= 2;
    unsigned char *nb = realloc(f->mem_buf, nc);
    if (!nb) {
      errno = ENOMEM;
      return -1;
    }
    if (nc > f->mem_cap) memset(nb + f->mem_cap, 0, nc - f->mem_cap);
    f->mem_buf = nb;
    f->mem_cap = nc;
  }
  memcpy(f->mem_buf + f->mem_pos, b, n);
  f->mem_pos += n;
  if (f->mem_pos > f->mem_len) f->mem_len = f->mem_pos;
  f->mem_buf[f->mem_len] = 0;
  *f->mem_bufp = (char *)f->mem_buf;
  *f->mem_sizep = f->mem_pos < f->mem_len ? f->mem_pos : f->mem_len;
  return (ssize_t)n;
}
static off64_t ms_seek(FILE *f, off64_t off, int wh) {
  long long base = wh == SEEK_SET ? 0 : wh == SEEK_CUR ? (long long)f->mem_pos : (long long)f->mem_len;
  long long np = base + off;
  if (np < 0) {
    errno = EINVAL;
    return -1;
  }
  f->mem_pos = (size_t)np;
  if (f->mem_pos > f->mem_len) {
    /* seeking past the end then writing zero-fills */
    size_t need = f->mem_pos + 1;
    if (need > f->mem_cap) {
      size_t nc = f->mem_cap ? f->mem_cap : 64;
      while (nc < need) nc *= 2;
      unsigned char *nb = realloc(f->mem_buf, nc);
      if (!nb) {
        errno = ENOMEM;
        return -1;
      }
      memset(nb + f->mem_cap, 0, nc - f->mem_cap);
      f->mem_buf = nb;
      f->mem_cap = nc;
    }
    f->mem_len = f->mem_pos;
    f->mem_buf[f->mem_len] = 0;
    *f->mem_bufp = (char *)f->mem_buf;
  }
  *f->mem_sizep = f->mem_pos < f->mem_len ? f->mem_pos : f->mem_len;
  return (off64_t)f->mem_pos;
}
static int ms_close(FILE *f) {
  *f->mem_bufp = (char *)f->mem_buf; /* ownership passes to the caller */
  *f->mem_sizep = f->mem_pos < f->mem_len ? f->mem_pos : f->mem_len;
  return 0;
}
static const struct px_ops ms_ops = {0, ms_write, ms_seek, ms_close};

/* fmemopen: fixed buffer */
static ssize_t fm_read(FILE *f, unsigned char *b, size_t n) {
  if (f->mem_pos >= f->mem_len) return 0;
  size_t k = f->mem_len - f->mem_pos;
  if (k > n) k = n;
  memcpy(b, f->mem_buf + f->mem_pos, k);
  f->mem_pos += k;
  return (ssize_t)k;
}
static ssize_t fm_write(FILE *f, const unsigned char *b, size_t n) {
  if (f->flags & F_APPEND) f->mem_pos = f->mem_len;
  size_t room = f->mem_cap > f->mem_pos ? f->mem_cap - f->mem_pos : 0;
  /* keep one byte for the terminating NUL unless binary mode */
  size_t k = n;
  if (k > room) k = room;
  memcpy(f->mem_buf + f->mem_pos, b, k);
  f->mem_pos += k;
  if (f->mem_pos > f->mem_len) f->mem_len = f->mem_pos;
  if (!f->mem_kind && f->mem_pos < f->mem_cap) f->mem_buf[f->mem_pos] = 0;
  if (k < n) {
    errno = ENOSPC;
    return k ? (ssize_t)k : -1;
  }
  return (ssize_t)k;
}
static off64_t fm_seek(FILE *f, off64_t off, int wh) {
  long long base = wh == SEEK_SET ? 0 : wh == SEEK_CUR ? (long long)f->mem_pos : (long long)f->mem_len;
  long long np = base + off;
  if (np < 0 || (size_t)np > f->mem_cap) {
    errno = EINVAL;
    return -1;
  }
  f->mem_pos = (size_t)np;
  return (off64_t)np;
}
static int fm_close(FILE *f) {
  if (f->mem_kind == 2) free(f->mem_buf);
  return 0;
}
static const struct px_ops fm_ops = {fm_read, fm_write, fm_seek, fm_close};

/* fopencookie */
static ssize_t ck_read(FILE *f, unsigned char *b, size_t n) {
  if (!f->ck.read) return 0;
  return f->ck.read(f->cookie, (char *)b, n);
}
static ssize_t ck_write(FILE *f, const unsigned char *b, size_t n) {
  if (!f->ck.write) return (ssize_t)n;
  size_t done = 0;
  while (done < n) {
    ssize_t w = f->ck.write(f->cookie, (const char *)b + done, n - done);
    if (w <= 0) return done ? (ssize_t)done : -1;
    done += (size_t)w;
  }
  return (ssize_t)done;
}
static off64_t ck_seek(FILE *f, off64_t off, int wh) {
  if (!f->ck.seek) {
    errno = ESPIPE;
    return -1;
  }
  off64_t o = off;
  if (f->ck.seek(f->cookie, &o, wh) < 0) return -1;
  return o;
}
static int ck_close(FILE *f) { return f->ck.close ? f->ck.close(f->cookie) : 0; }
static const struct px_ops ck_ops = {ck_read, ck_write, ck_seek, ck_close};

/* ---- the stream list and the standard streams ---- */

FILE __lc_stdin_file = {.flags = F_READ | F_STATIC | F_PERM_R, .fd = 0, .ops = &fd_ops};
FILE __lc_stdout_file = {.flags = F_WRITE | F_STATIC | F_PERM_W, .fd = 1, .ops = &fd_ops};
FILE __lc_stderr_file = {.flags = F_WRITE | F_STATIC | F_PERM_W | F_NBF | F_BUFSET, .fd = 2, .ops = &fd_ops};
FILE *stdin = &__lc_stdin_file;
FILE *stdout = &__lc_stdout_file;
FILE *stderr = &__lc_stderr_file;

static px_lock list_lock;
static FILE *file_list;

void __lc_file_link(FILE *f) {
  __lc_lock(&list_lock);
  f->prev = NULL;
  f->next = file_list;
  if (file_list) file_list->prev = f;
  file_list = f;
  __lc_unlock(&list_lock);
}
void __lc_file_unlink(FILE *f) {
  __lc_lock(&list_lock);
  if (f->prev) f->prev->next = f->next;
  else if (file_list == f) file_list = f->next;
  if (f->next) f->next->prev = f->prev;
  f->prev = f->next = NULL;
  __lc_unlock(&list_lock);
}

static int std_linked;
static void ensure_std_linked(void) {
  if (std_linked) return;
  std_linked = 1;
  /* the three standard streams are flushed by __lc_stdio_flush_all directly */
}

FILE *__lc_file_new(void) {
  FILE *f = calloc(1, sizeof(FILE));
  if (!f) return NULL;
  f->flags = F_FREEF;
  f->fd = -1;
  return f;
}

/* ---- buffer management ---- */

static int ensure_buf(FILE *f) {
  if (f->buf) return 0;
  if (f->flags & F_NBF) {
    f->base = f->small;
    f->buf = f->small + PX_UNGET;
    f->bufsize = 1;
    return 0;
  }
  if (!(f->flags & F_BUFSET) && f->fd >= 0 && f->ops == &fd_ops && isatty(f->fd) &&
      (f->flags & F_WRITE))
    f->flags |= F_LBF;
  unsigned char *b = malloc(BUFSIZ + PX_UNGET);
  if (!b) {
    f->base = f->small;
    f->buf = f->small + PX_UNGET;
    f->bufsize = 1;
    f->flags |= F_NBF;
    return 0;
  }
  f->base = b;
  f->buf = b + PX_UNGET;
  f->bufsize = BUFSIZ;
  f->flags |= F_OWNBUF;
  return 0;
}

/* write out pending data; for a read stream, discard the buffered input and
 * reposition the descriptor (so the descriptor's offset matches the stream's) */
int __lc_flush(FILE *f) {
  if ((f->flags & F_WSTATE) && f->wpos > f->wbase) {
    size_t n = (size_t)(f->wpos - f->wbase);
    f->wpos = f->wbase;
    ssize_t w = f->ops->write(f, f->wbase, n);
    if (w != (ssize_t)n) {
      f->flags |= F_ERR;
      return EOF;
    }
  }
  if ((f->flags & F_RSTATE) && f->rend > f->rpos) {
    off64_t back = (off64_t)(f->rend - f->rpos);
    f->rpos = f->rend = f->buf;
    if (f->ops->seek) f->ops->seek(f, -back, SEEK_CUR);
  }
  return 0;
}

int __lc_setup_write(FILE *f) {
  if (!(f->flags & F_WRITE)) {
    f->flags |= F_ERR;
    errno = EBADF;
    return -1;
  }
  if (f->flags & F_RSTATE) {
    if (f->rend > f->rpos && f->ops->seek) {
      off64_t back = (off64_t)(f->rend - f->rpos);
      f->ops->seek(f, -back, SEEK_CUR);
    }
    f->rpos = f->rend = NULL;
    f->flags &= ~F_RSTATE;
  }
  ensure_buf(f);
  f->wbase = f->wpos = f->buf;
  f->wend = (f->flags & F_NBF) ? f->buf : f->buf + f->bufsize;
  f->flags |= F_WSTATE;
  return 0;
}

int __lc_setup_read(FILE *f) {
  if (!(f->flags & F_READ)) {
    f->flags |= F_ERR;
    errno = EBADF;
    return -1;
  }
  if (f->flags & F_WSTATE) {
    if (__lc_flush(f)) return -1;
    f->wbase = f->wpos = f->wend = NULL;
    f->flags &= ~F_WSTATE;
  }
  ensure_buf(f);
  if (!(f->flags & F_RSTATE)) {
    f->rpos = f->rend = f->buf;
    f->flags |= F_RSTATE;
  }
  return 0;
}

int __lc_fill(FILE *f) {
  if (f->flags & F_EOF) return -1;
  if (f == &__lc_stdin_file && (__lc_stdout_file.flags & F_WSTATE) && (__lc_stdout_file.flags & F_LBF)) {
    __lc_lock(&__lc_stdout_file.lock);
    __lc_flush(&__lc_stdout_file);
    __lc_unlock(&__lc_stdout_file.lock);
  }
  if (!f->ops->read) {
    f->flags |= F_EOF;
    return -1;
  }
  ssize_t n = f->ops->read(f, f->buf, f->bufsize);
  if (n <= 0) {
    f->flags |= n == 0 ? F_EOF : F_ERR;
    f->rpos = f->rend = f->buf;
    return -1;
  }
  f->rpos = f->buf;
  f->rend = f->buf + n;
  return 0;
}

int __lc_fputc_u(int c, FILE *f) {
  if (!(f->flags & F_WSTATE) && __lc_setup_write(f)) return EOF;
  unsigned char ch = (unsigned char)c;
  if (f->flags & F_NBF) {
    if (f->ops->write(f, &ch, 1) != 1) {
      f->flags |= F_ERR;
      return EOF;
    }
    return ch;
  }
  if (f->wpos == f->wend && __lc_flush(f)) return EOF;
  *f->wpos++ = ch;
  if (ch == '\n' && (f->flags & F_LBF) && __lc_flush(f)) return EOF;
  return ch;
}

int __lc_fgetc_u(FILE *f) {
  if (!(f->flags & F_RSTATE) && __lc_setup_read(f)) return EOF;
  if (f->rpos == f->rend && __lc_fill(f)) return EOF;
  return *f->rpos++;
}

size_t __lc_fwrite_u(const void *vp, size_t n, FILE *f) {
  const unsigned char *p = vp;
  if (!n) return 0;
  if (!(f->flags & F_WSTATE) && __lc_setup_write(f)) return 0;
  if (f->flags & F_NBF) {
    ssize_t w = f->ops->write(f, p, n);
    if (w != (ssize_t)n) f->flags |= F_ERR;
    return w < 0 ? 0 : (size_t)w;
  }
  size_t left = n;
  int has_nl = (f->flags & F_LBF) && memchr(p, '\n', n) != NULL;
  while (left) {
    size_t room = (size_t)(f->wend - f->wpos);
    if (room == 0) {
      if (__lc_flush(f)) return n - left;
      room = (size_t)(f->wend - f->wpos);
    }
    if (f->wpos == f->wbase && left >= f->bufsize) {
      /* big write: skip the buffer */
      size_t chunk = left - left % f->bufsize;
      ssize_t w = f->ops->write(f, p, chunk);
      if (w != (ssize_t)chunk) {
        f->flags |= F_ERR;
        return n - left + (w > 0 ? (size_t)w : 0);
      }
      p += chunk;
      left -= chunk;
      continue;
    }
    size_t k = left < room ? left : room;
    memcpy(f->wpos, p, k);
    f->wpos += k;
    p += k;
    left -= k;
  }
  if (has_nl && __lc_flush(f)) return n - left;
  return n;
}

size_t __lc_fread_u(void *vp, size_t n, FILE *f) {
  unsigned char *p = vp;
  size_t got = 0;
  if (!n) return 0;
  if (!(f->flags & F_RSTATE) && __lc_setup_read(f)) return 0;
  while (got < n) {
    size_t avail = (size_t)(f->rend - f->rpos);
    if (avail) {
      size_t k = n - got < avail ? n - got : avail;
      memcpy(p + got, f->rpos, k);
      f->rpos += k;
      got += k;
      continue;
    }
    if (f->flags & F_EOF) break;
    if (n - got >= f->bufsize && f->bufsize > 1 && f->ops->read) {
      /* read straight into the destination */
      ssize_t r = f->ops->read(f, p + got, n - got);
      if (r <= 0) {
        f->flags |= r == 0 ? F_EOF : F_ERR;
        break;
      }
      got += (size_t)r;
      continue;
    }
    if (__lc_fill(f)) break;
  }
  return got;
}

/* ---- flags and locking ---- */

void flockfile(FILE *f) { __lc_lock(&f->lock); }
int ftrylockfile(FILE *f) { return __lc_trylock(&f->lock); }
void funlockfile(FILE *f) { __lc_unlock(&f->lock); }

#define LOCK(f) __lc_lock(&(f)->lock)
#define UNLOCK(f) __lc_unlock(&(f)->lock)

int fflush(FILE *f) {
  if (!f) {
    __lc_stdio_flush_all();
    return 0;
  }
  LOCK(f);
  int r = 0;
  if ((f->flags & (F_WSTATE | F_RSTATE))) r = __lc_flush(f);
  UNLOCK(f);
  return r;
}
int fflush_unlocked(FILE *f) { return fflush(f); }

void __lc_stdio_flush_all(void) {
  FILE *std[3] = {&__lc_stdout_file, &__lc_stderr_file, &__lc_stdin_file};
  for (int i = 0; i < 2; i++) {
    LOCK(std[i]);
    if (std[i]->flags & F_WSTATE) __lc_flush(std[i]);
    UNLOCK(std[i]);
  }
  __lc_lock(&list_lock);
  for (FILE *f = file_list; f; f = f->next) {
    LOCK(f);
    if (f->flags & F_WSTATE) __lc_flush(f);
    UNLOCK(f);
  }
  __lc_unlock(&list_lock);
}

int feof(FILE *f) {
  LOCK(f);
  int r = (f->flags & F_EOF) != 0;
  UNLOCK(f);
  return r;
}
int ferror(FILE *f) {
  LOCK(f);
  int r = (f->flags & F_ERR) != 0;
  UNLOCK(f);
  return r;
}
void clearerr(FILE *f) {
  LOCK(f);
  f->flags &= ~(F_EOF | F_ERR);
  UNLOCK(f);
}
int feof_unlocked(FILE *f) { return (f->flags & F_EOF) != 0; }
int ferror_unlocked(FILE *f) { return (f->flags & F_ERR) != 0; }
void clearerr_unlocked(FILE *f) { f->flags &= ~(F_EOF | F_ERR); }
int fileno(FILE *f) {
  if (f->fd < 0) {
    errno = EBADF;
    return -1;
  }
  return f->fd;
}
int fileno_unlocked(FILE *f) { return fileno(f); }

/* ---- opening and closing ---- */

int __lc_parse_mode(const char *mode, int *oflags) {
  unsigned fl = 0;
  int of;
  switch (*mode) {
    case 'r': of = PX_O_RDONLY; fl = F_READ; break;
    case 'w': of = PX_O_WRONLY | PX_O_CREAT | PX_O_TRUNC; fl = F_WRITE; break;
    case 'a': of = PX_O_WRONLY | PX_O_CREAT | PX_O_APPEND; fl = F_WRITE | F_APPEND; break;
    default:
      errno = EINVAL;
      return -1;
  }
  for (const char *m = mode + 1; *m; m++) {
    if (*m == '+') {
      of = (of & ~3) | PX_O_RDWR;
      fl |= F_READ | F_WRITE;
    } else if (*m == 'x') of |= PX_O_EXCL;
    else if (*m == 'e') of |= PX_O_CLOEXEC;
  }
  *oflags = of;
  return (int)fl;
}

FILE *__lc_fopen_fd(int fd, unsigned flags) {
  FILE *f = __lc_file_new();
  if (!f) return NULL;
  f->fd = fd;
  f->flags |= flags & (F_READ | F_WRITE | F_APPEND);
  f->ops = &fd_ops;
  __lc_file_link(f);
  return f;
}

FILE *fopen(const char *path, const char *mode) {
  int of;
  int fl = __lc_parse_mode(mode, &of);
  if (fl < 0) return NULL;
  int fd = open(path, of, 0666);
  if (fd < 0) return NULL;
  FILE *f = __lc_fopen_fd(fd, (unsigned)fl);
  if (!f) {
    close(fd);
    return NULL;
  }
  if (fl & F_APPEND) lseek(fd, 0, SEEK_END);
  return f;
}
FILE *fopen64(const char *p, const char *m) { return fopen(p, m); }

FILE *fdopen(int fd, const char *mode) {
  int of;
  int fl = __lc_parse_mode(mode, &of);
  if (fl < 0) return NULL;
  if (fd < 0) {
    errno = EBADF;
    return NULL;
  }
  FILE *f = __lc_fopen_fd(fd, (unsigned)fl);
  if (!f) return NULL;
  if (fl & F_APPEND) lseek(fd, 0, SEEK_END);
  return f;
}

int dup2(int, int);

FILE *freopen(const char *path, const char *mode, FILE *f) {
  int of;
  int fl = __lc_parse_mode(mode, &of);
  LOCK(f);
  if (fl < 0) {
    UNLOCK(f);
    fclose(f);
    return NULL;
  }
  __lc_flush(f);
  if (!path) {
    /* change mode only: keep the descriptor */
    f->flags = (f->flags & ~(F_READ | F_WRITE | F_APPEND | F_EOF | F_ERR | F_RSTATE | F_WSTATE)) | (unsigned)fl;
    f->rpos = f->rend = f->wbase = f->wpos = f->wend = NULL;
    UNLOCK(f);
    return f;
  }
  int fd = open(path, of, 0666);
  if (fd < 0) {
    UNLOCK(f);
    fclose(f);
    return NULL;
  }
  if (f->fd >= 0 && f->ops == &fd_ops) {
    if (f->fd <= 2) {
      dup2(fd, f->fd);
      close(fd);
      fd = f->fd;
    } else {
      close(f->fd);
    }
  } else if (f->ops && f->ops->close) {
    f->ops->close(f);
    f->ops = &fd_ops;
  }
  f->fd = fd;
  f->ops = &fd_ops;
  f->flags = (f->flags & (F_STATIC | F_FREEF | F_OWNBUF | F_LBF | F_NBF | F_BUFSET | F_PERM_R | F_PERM_W)) | (unsigned)fl;
  f->rpos = f->rend = f->wbase = f->wpos = f->wend = NULL;
  if (fl & F_APPEND) lseek(fd, 0, SEEK_END);
  UNLOCK(f);
  return f;
}

int fclose(FILE *f) {
  LOCK(f);
  int r = 0;
  if ((f->flags & (F_WSTATE | F_RSTATE)) && __lc_flush(f)) r = EOF;
  if (f->ops && f->ops->close && !(f->flags & F_NOCLOSE) && f->ops->close(f) < 0) r = EOF;
  if (f->flags & F_STATIC) {
    f->flags &= (F_STATIC | F_PERM_R | F_PERM_W);
    f->flags |= F_ERR;
    f->fd = -1;
    f->rpos = f->rend = f->wbase = f->wpos = f->wend = NULL;
    UNLOCK(f);
    return r;
  }
  __lc_file_unlink(f);
  if (f->flags & F_OWNBUF) free(f->base);
  if (f->mem_kind == 1 && f->mem_buf && f->ops != &ms_ops) free(f->mem_buf);
  UNLOCK(f);
  free(f);
  return r;
}

int fcloseall(void) {
  __lc_lock(&list_lock);
  FILE *f = file_list;
  while (f) {
    FILE *n = f->next;
    __lc_unlock(&list_lock);
    fclose(f);
    __lc_lock(&list_lock);
    f = n;
  }
  __lc_unlock(&list_lock);
  return 0;
}

/* ---- buffering control ---- */

int setvbuf(FILE *f, char *buf, int mode, size_t size) {
  LOCK(f);
  if (mode != _IOFBF && mode != _IOLBF && mode != _IONBF) {
    UNLOCK(f);
    return -1;
  }
  __lc_flush(f);
  if (f->flags & F_OWNBUF) free(f->base);
  f->flags &= ~(F_OWNBUF | F_LBF | F_NBF | F_WSTATE | F_RSTATE);
  f->base = f->buf = NULL;
  f->rpos = f->rend = f->wbase = f->wpos = f->wend = NULL;
  f->flags |= F_BUFSET;
  if (mode == _IONBF) f->flags |= F_NBF;
  else {
    if (mode == _IOLBF) f->flags |= F_LBF;
    if (buf && size > PX_UNGET) {
      /* use the caller's buffer, leaving room for pushback in front */
      f->base = (unsigned char *)buf;
      f->buf = (unsigned char *)buf + PX_UNGET;
      f->bufsize = size - PX_UNGET;
    } else if (size > 0 && size != BUFSIZ) {
      unsigned char *b = malloc(size + PX_UNGET);
      if (b) {
        f->base = b;
        f->buf = b + PX_UNGET;
        f->bufsize = size;
        f->flags |= F_OWNBUF;
      }
    }
  }
  UNLOCK(f);
  return 0;
}
void setbuf(FILE *f, char *buf) { setvbuf(f, buf, buf ? _IOFBF : _IONBF, BUFSIZ); }
void setbuffer(FILE *f, char *buf, size_t size) { setvbuf(f, buf, buf ? _IOFBF : _IONBF, size); }
void setlinebuf(FILE *f) { setvbuf(f, NULL, _IOLBF, 0); }

/* ---- character and string I/O ---- */

int fgetc(FILE *f) {
  LOCK(f);
  int c = __lc_fgetc_u(f);
  UNLOCK(f);
  return c;
}
int getc(FILE *f) { return fgetc(f); }
int getchar(void) { return fgetc(stdin); }
int fgetc_unlocked(FILE *f) { return __lc_fgetc_u(f); }
int getc_unlocked(FILE *f) { return __lc_fgetc_u(f); }
int getchar_unlocked(void) { return __lc_fgetc_u(stdin); }

int fputc(int c, FILE *f) {
  LOCK(f);
  int r = __lc_fputc_u(c, f);
  UNLOCK(f);
  return r;
}
int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }
int fputc_unlocked(int c, FILE *f) { return __lc_fputc_u(c, f); }
int putc_unlocked(int c, FILE *f) { return __lc_fputc_u(c, f); }
int putchar_unlocked(int c) { return __lc_fputc_u(c, stdout); }

int ungetc(int c, FILE *f) {
  if (c == EOF) return EOF;
  LOCK(f);
  if (!(f->flags & F_RSTATE) && __lc_setup_read(f)) {
    UNLOCK(f);
    return EOF;
  }
  if (f->rpos <= f->buf - PX_UNGET) {
    UNLOCK(f);
    return EOF;
  }
  *--f->rpos = (unsigned char)c;
  f->flags &= ~F_EOF;
  UNLOCK(f);
  return (unsigned char)c;
}

char *fgets(char *restrict s, int n, FILE *restrict f) {
  if (n <= 0) return NULL;
  LOCK(f);
  if (!(f->flags & F_RSTATE) && __lc_setup_read(f)) {
    UNLOCK(f);
    return NULL;
  }
  int i = 0;
  while (i < n - 1) {
    if (f->rpos == f->rend && __lc_fill(f)) break;
    size_t avail = (size_t)(f->rend - f->rpos);
    size_t want = (size_t)(n - 1 - i);
    if (avail > want) avail = want;
    unsigned char *nl = memchr(f->rpos, '\n', avail);
    size_t k = nl ? (size_t)(nl - f->rpos) + 1 : avail;
    memcpy(s + i, f->rpos, k);
    f->rpos += k;
    i += (int)k;
    if (nl) break;
  }
  UNLOCK(f);
  if (i == 0) return NULL;
  if ((f->flags & F_ERR) && i == 0) return NULL;
  s[i] = 0;
  return s;
}
char *fgets_unlocked(char *restrict s, int n, FILE *restrict f) { return fgets(s, n, f); }
char *gets(char *s) {
  int c, i = 0;
  while ((c = getchar()) != EOF && c != '\n') s[i++] = (char)c;
  if (c == EOF && i == 0) return NULL;
  s[i] = 0;
  return s;
}

int fputs(const char *restrict s, FILE *restrict f) {
  size_t n = strlen(s);
  LOCK(f);
  size_t w = __lc_fwrite_u(s, n, f);
  UNLOCK(f);
  return w == n ? 1 : EOF;
}
int fputs_unlocked(const char *restrict s, FILE *restrict f) { return fputs(s, f); }
int puts(const char *s) {
  LOCK(stdout);
  size_t n = strlen(s);
  int ok = __lc_fwrite_u(s, n, stdout) == n && __lc_fputc_u('\n', stdout) != EOF;
  UNLOCK(stdout);
  return ok ? (int)(n + 1) : EOF;
}

size_t fread(void *restrict p, size_t sz, size_t n, FILE *restrict f) {
  if (!sz || !n) return 0;
  size_t total;
  if (__builtin_mul_overflow(sz, n, &total)) {
    errno = EOVERFLOW;
    return 0;
  }
  LOCK(f);
  size_t got = __lc_fread_u(p, total, f);
  UNLOCK(f);
  return got / sz;
}
size_t fread_unlocked(void *restrict p, size_t sz, size_t n, FILE *restrict f) { return fread(p, sz, n, f); }
size_t fwrite(const void *restrict p, size_t sz, size_t n, FILE *restrict f) {
  if (!sz || !n) return 0;
  size_t total;
  if (__builtin_mul_overflow(sz, n, &total)) {
    errno = EOVERFLOW;
    return 0;
  }
  LOCK(f);
  size_t w = __lc_fwrite_u(p, total, f);
  UNLOCK(f);
  return w / sz;
}
size_t fwrite_unlocked(const void *restrict p, size_t sz, size_t n, FILE *restrict f) { return fwrite(p, sz, n, f); }

ssize_t getdelim(char **restrict lp, size_t *restrict np, int delim, FILE *restrict f) {
  if (!lp || !np) {
    errno = EINVAL;
    return -1;
  }
  LOCK(f);
  if (!(f->flags & F_RSTATE) && __lc_setup_read(f)) {
    UNLOCK(f);
    return -1;
  }
  if (!*lp || *np == 0) {
    *np = 120;
    *lp = realloc(*lp, *np);
    if (!*lp) {
      UNLOCK(f);
      errno = ENOMEM;
      return -1;
    }
  }
  size_t len = 0;
  int done = 0;
  while (!done) {
    if (f->rpos == f->rend && __lc_fill(f)) break;
    size_t avail = (size_t)(f->rend - f->rpos);
    unsigned char *d = memchr(f->rpos, delim, avail);
    size_t k = d ? (size_t)(d - f->rpos) + 1 : avail;
    if (len + k + 1 > *np) {
      size_t nn = *np * 2;
      while (nn < len + k + 1) nn *= 2;
      char *nb = realloc(*lp, nn);
      if (!nb) {
        UNLOCK(f);
        errno = ENOMEM;
        return -1;
      }
      *lp = nb;
      *np = nn;
    }
    memcpy(*lp + len, f->rpos, k);
    f->rpos += k;
    len += k;
    if (d) done = 1;
  }
  UNLOCK(f);
  if (len == 0) return -1;
  (*lp)[len] = 0;
  return (ssize_t)len;
}
ssize_t getline(char **restrict lp, size_t *restrict np, FILE *restrict f) { return getdelim(lp, np, '\n', f); }

int getw(FILE *f) {
  int v;
  return fread(&v, sizeof v, 1, f) == 1 ? v : EOF;
}
int putw(int v, FILE *f) { return fwrite(&v, sizeof v, 1, f) == 1 ? 0 : EOF; }

/* ---- positioning ---- */

static off64_t tell_u(FILE *f) {
  if (!f->ops->seek) {
    errno = ESPIPE;
    return -1;
  }
  off64_t pos = f->ops->seek(f, 0, SEEK_CUR);
  if (pos < 0) return -1;
  if (f->flags & F_WSTATE) pos += (off64_t)(f->wpos - f->wbase);
  else if (f->flags & F_RSTATE) pos -= (off64_t)(f->rend - f->rpos);
  return pos;
}

int fseeko(FILE *f, off_t off, int whence) {
  if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) {
    errno = EINVAL;
    return -1;
  }
  LOCK(f);
  if (!f->ops->seek) {
    UNLOCK(f);
    errno = ESPIPE;
    return -1;
  }
  if (f->flags & F_WSTATE) {
    if (__lc_flush(f)) {
      UNLOCK(f);
      return -1;
    }
  }
  if (whence == SEEK_CUR && (f->flags & F_RSTATE)) off -= (off_t)(f->rend - f->rpos);
  f->rpos = f->rend = f->buf;
  f->wbase = f->wpos = f->wend = NULL;
  f->flags &= ~(F_RSTATE | F_WSTATE);
  off64_t r = f->ops->seek(f, off, whence);
  if (r >= 0) f->flags &= ~F_EOF;
  UNLOCK(f);
  return r < 0 ? -1 : 0;
}
int fseeko64(FILE *f, off_t off, int wh) { return fseeko(f, off, wh); }
int fseek(FILE *f, long off, int wh) { return fseeko(f, off, wh); }
off_t ftello(FILE *f) {
  LOCK(f);
  off64_t p = tell_u(f);
  UNLOCK(f);
  return p;
}
off_t ftello64(FILE *f) { return ftello(f); }
long ftell(FILE *f) { return ftello(f); }
void rewind(FILE *f) {
  fseeko(f, 0, SEEK_SET);
  clearerr(f);
}
int fgetpos(FILE *restrict f, fpos_t *restrict pos) {
  off_t p = ftello(f);
  if (p < 0) return -1;
  pos->__pos = p;
  return 0;
}
int fsetpos(FILE *f, const fpos_t *pos) { return fseeko(f, pos->__pos, SEEK_SET); }

/* ---- stdio_ext ---- */
size_t __fbufsize(FILE *f) { return f->bufsize; }
size_t __fpending(FILE *f) { return (f->flags & F_WSTATE) ? (size_t)(f->wpos - f->wbase) : 0; }
int __flbf(FILE *f) { return (f->flags & F_LBF) != 0; }
int __freadable(FILE *f) { return (f->flags & F_READ) != 0; }
int __fwritable(FILE *f) { return (f->flags & F_WRITE) != 0; }
int __freading(FILE *f) { return (f->flags & F_RSTATE) != 0 || ((f->flags & F_READ) && !(f->flags & F_WRITE)); }
int __fwriting(FILE *f) { return (f->flags & F_WSTATE) != 0 || ((f->flags & F_WRITE) && !(f->flags & F_READ)); }
int __fsetlocking(FILE *f, int type) {
  (void)f;
  (void)type;
  return FSETLOCKING_INTERNAL;
}
void __fpurge(FILE *f) {
  f->rpos = f->rend = f->buf;
  f->wpos = f->wbase;
}
void _flushlbf(void) { fflush(NULL); }

/* ---- printf over FILE ---- */

static int put_file(struct px_out *o, const char *s, size_t n) {
  return __lc_fwrite_u(s, n, (FILE *)o->ctx) == n ? 0 : -1;
}

int vfprintf(FILE *restrict f, const char *restrict fmt, va_list ap) {
  struct px_out o = {put_file, f, 0, 0};
  LOCK(f);
  int r;
  if (f->flags & F_NBF) {
    /* unbuffered: format into a local buffer so one write() carries the output */
    unsigned char tmp[PX_UNGET + 1024];
    unsigned saved = f->flags;
    unsigned char *sbase = f->base, *sbuf = f->buf;
    size_t sbs = f->bufsize;
    if (f->flags & F_WSTATE) __lc_flush(f);
    f->flags = (f->flags & ~(F_NBF | F_RSTATE)) | F_WSTATE | F_WRITE;
    f->base = tmp;
    f->buf = tmp + PX_UNGET;
    f->bufsize = 1024;
    f->wbase = f->wpos = f->buf;
    f->wend = f->buf + 1024;
    r = __lc_vformat(&o, fmt, ap);
    if (__lc_flush(f)) r = -1;
    f->flags = saved;
    f->base = sbase;
    f->buf = sbuf;
    f->bufsize = sbs;
    f->wbase = f->wpos = f->wend = NULL;
    f->flags &= ~F_WSTATE;
  } else {
    if (!(f->flags & F_WSTATE) && __lc_setup_write(f)) {
      UNLOCK(f);
      return -1;
    }
    r = __lc_vformat(&o, fmt, ap);
  }
  UNLOCK(f);
  return r;
}
int fprintf(FILE *restrict f, const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vfprintf(f, fmt, ap);
  va_end(ap);
  return r;
}
int vprintf(const char *restrict fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }
int printf(const char *restrict fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vfprintf(stdout, fmt, ap);
  va_end(ap);
  return r;
}

void perror(const char *s) {
  int e = errno;
  if (s && *s) fprintf(stderr, "%s: %s\n", s, strerror(e));
  else fprintf(stderr, "%s\n", strerror(e));
}

int rmdir(const char *);
int remove(const char *path) {
  if (unlink(path) == 0) return 0;
  int e = errno;
  if (e == EISDIR || e == EPERM || e == EACCES) {
    if (rmdir(path) == 0) return 0;
    if (errno == ENOTDIR) errno = e;
  }
  return -1;
}

/* ---- memory streams and cookies ---- */

FILE *open_memstream(char **bufp, size_t *sizep) {
  if (!bufp || !sizep) {
    errno = EINVAL;
    return NULL;
  }
  FILE *f = __lc_file_new();
  if (!f) return NULL;
  f->flags |= F_WRITE | F_BUFSET;
  f->ops = &ms_ops;
  f->mem_bufp = bufp;
  f->mem_sizep = sizep;
  f->mem_cap = 64;
  f->mem_buf = calloc(1, f->mem_cap);
  if (!f->mem_buf) {
    free(f);
    errno = ENOMEM;
    return NULL;
  }
  *bufp = (char *)f->mem_buf;
  *sizep = 0;
  __lc_file_link(f);
  return f;
}

FILE *fmemopen(void *buf, size_t size, const char *mode) {
  int of;
  int fl = __lc_parse_mode(mode, &of);
  if (fl < 0) return NULL;
  FILE *f = __lc_file_new();
  if (!f) return NULL;
  f->flags |= (unsigned)fl;
  f->ops = &fm_ops;
  f->mem_cap = size;
  f->mem_kind = strchr(mode, 'b') ? 3 : 0;
  if (!buf) {
    if (!size) {
      free(f);
      errno = EINVAL;
      return NULL;
    }
    buf = calloc(1, size);
    if (!buf) {
      free(f);
      errno = ENOMEM;
      return NULL;
    }
    f->mem_kind = f->mem_kind ? 2 : 2;
  }
  f->mem_buf = buf;
  if (mode[0] == 'r') f->mem_len = size;
  else if (mode[0] == 'w') {
    f->mem_len = 0;
    if (size) f->mem_buf[0] = 0;
  } else {
    size_t l = 0;
    while (l < size && f->mem_buf[l]) l++;
    f->mem_len = l;
    f->mem_pos = l;
  }
  if (f->mem_kind == 2) f->mem_kind = 2; /* owned buffer */
  f->flags |= F_BUFSET;
  __lc_file_link(f);
  return f;
}

FILE *fopencookie(void *cookie, const char *mode, cookie_io_functions_t io) {
  int of;
  int fl = __lc_parse_mode(mode, &of);
  if (fl < 0) return NULL;
  FILE *f = __lc_file_new();
  if (!f) return NULL;
  f->flags |= (unsigned)fl;
  f->ops = &ck_ops;
  f->cookie = cookie;
  f->ck = io;
  __lc_file_link(f);
  return f;
}

/* ---- temporary files ---- */

static unsigned long long tmp_state;
static void tmp_name(char *tail) {
  static const char cs[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  if (!tmp_state) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    tmp_state = (unsigned long long)ts.tv_nsec * 6364136223846793005ull ^ (unsigned long long)ts.tv_sec ^
                (unsigned long long)(uintptr_t)&ts ^ __lc_sys_tid();
    if (!tmp_state) tmp_state = 88172645463325252ull;
  }
  for (int i = 0; i < 6; i++) {
    tmp_state ^= tmp_state << 13;
    tmp_state ^= tmp_state >> 7;
    tmp_state ^= tmp_state << 17;
    tail[i] = cs[tmp_state % 62];
  }
}

static int mkstemps_flags(char *tmpl, int suffix, int extra) {
  size_t len = strlen(tmpl);
  if (len < 6 + (size_t)suffix || memcmp(tmpl + len - 6 - suffix, "XXXXXX", 6) != 0) {
    errno = EINVAL;
    return -1;
  }
  char *x = tmpl + len - 6 - suffix;
  for (int tries = 0; tries < 10000; tries++) {
    tmp_name(x);
    int fd = open(tmpl, PX_O_RDWR | PX_O_CREAT | PX_O_EXCL | extra, 0600);
    if (fd >= 0) return fd;
    if (errno != EEXIST) return -1;
  }
  errno = EEXIST;
  return -1;
}
int mkstemp(char *t) { return mkstemps_flags(t, 0, 0); }
int mkstemps(char *t, int s) { return mkstemps_flags(t, s, 0); }
int mkostemp(char *t, int fl) { return mkstemps_flags(t, 0, fl & ~3); }
int mkostemps(char *t, int s, int fl) { return mkstemps_flags(t, s, fl & ~3); }

int mkdir(const char *, mode_t);
char *mkdtemp(char *tmpl) {
  size_t len = strlen(tmpl);
  if (len < 6 || memcmp(tmpl + len - 6, "XXXXXX", 6) != 0) {
    errno = EINVAL;
    return NULL;
  }
  for (int tries = 0; tries < 10000; tries++) {
    tmp_name(tmpl + len - 6);
    if (mkdir(tmpl, 0700) == 0) return tmpl;
    if (errno != EEXIST) return NULL;
  }
  errno = EEXIST;
  return NULL;
}
char *mktemp(char *tmpl) {
  size_t len = strlen(tmpl);
  if (len < 6 || memcmp(tmpl + len - 6, "XXXXXX", 6) != 0) {
    errno = EINVAL;
    tmpl[0] = 0;
    return tmpl;
  }
  tmp_name(tmpl + len - 6);
  return tmpl;
}

FILE *tmpfile(void) {
  char name[] = P_tmpdir "/tmpfXXXXXX";
  int fd = mkstemp(name);
  if (fd < 0) return NULL;
  int unlinked = unlink(name) == 0;
  FILE *f = __lc_fopen_fd(fd, F_READ | F_WRITE);
  if (!f) {
    close(fd);
    if (!unlinked) unlink(name);
    return NULL;
  }
  (void)unlinked;
  return f;
}

char *tmpnam(char *s) {
  static char buf[L_tmpnam];
  char *p = s ? s : buf;
  for (int i = 0; i < 100; i++) {
    strcpy(p, P_tmpdir "/file");
    tmp_name(p + 9);
    p[15] = 0;
    return p;
  }
  return NULL;
}
char *tmpnam_r(char *s) { return s ? tmpnam(s) : NULL; }
char *tempnam(const char *dir, const char *pfx) {
  if (!dir) dir = P_tmpdir;
  if (!pfx) pfx = "file";
  size_t n = strlen(dir) + strlen(pfx) + 16;
  char *p = malloc(n);
  if (!p) return NULL;
  strcpy(p, dir);
  strcat(p, "/");
  strncat(p, pfx, 5);
  size_t k = strlen(p);
  tmp_name(p + k);
  p[k + 6] = 0;
  return p;
}
char *ctermid(char *s) {
  static char buf[L_ctermid];
  if (!s) s = buf;
  strcpy(s, "/dev/tty");
  return s;
}
