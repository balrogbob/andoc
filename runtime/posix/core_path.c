/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_path.c - UTF-8/UTF-16 conversion, POSIX <-> Windows path mapping and
 * the Win32 error -> errno table. */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include "px_internal.h"

size_t __px_wlen(const px_wchar *w) {
  size_t n = 0;
  while (w[n])
    n++;
  return n;
}

px_wchar *__px_wdup(const px_wchar *w) {
  size_t n = __px_wlen(w);
  px_wchar *r = malloc((n + 1) * sizeof(px_wchar));
  if (!r) {
    errno = ENOMEM;
    return NULL;
  }
  memcpy(r, w, (n + 1) * sizeof(px_wchar));
  return r;
}

/* Decodes one UTF-8 sequence at s (n bytes left); returns the code point and
 * sets *len, or U+FFFD with *len = 1 on an invalid sequence. */
static unsigned decode_utf8(const unsigned char *s, size_t n, size_t *len) {
  unsigned c = s[0];
  if (c < 0x80) {
    *len = 1;
    return c;
  }
  int k;
  unsigned min;
  if ((c & 0xE0) == 0xC0) { k = 1; c &= 0x1F; min = 0x80; }
  else if ((c & 0xF0) == 0xE0) { k = 2; c &= 0x0F; min = 0x800; }
  else if ((c & 0xF8) == 0xF0) { k = 3; c &= 0x07; min = 0x10000; }
  else { *len = 1; return 0xFFFD; }
  if ((size_t)k >= n) { *len = 1; return 0xFFFD; }
  for (int i = 1; i <= k; i++) {
    if ((s[i] & 0xC0) != 0x80) { *len = 1; return 0xFFFD; }
    c = (c << 6) | (s[i] & 0x3F);
  }
  if (c < min || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) { *len = 1; return 0xFFFD; }
  *len = (size_t)k + 1;
  return c;
}

px_wchar *__px_utf8n_to_w(const char *s, size_t n, size_t *outlen) {
  const unsigned char *p = (const unsigned char *)s;
  px_wchar *w = malloc((n + 1) * sizeof(px_wchar));  /* never more units than bytes */
  if (!w) {
    errno = ENOMEM;
    return NULL;
  }
  size_t o = 0, i = 0;
  while (i < n) {
    size_t len;
    unsigned c = decode_utf8(p + i, n - i, &len);
    i += len;
    if (c >= 0x10000) {
      c -= 0x10000;
      w[o++] = (px_wchar)(0xD800 | (c >> 10));
      w[o++] = (px_wchar)(0xDC00 | (c & 0x3FF));
    } else {
      w[o++] = (px_wchar)c;
    }
  }
  w[o] = 0;
  if (outlen)
    *outlen = o;
  return w;
}

px_wchar *__px_utf8_to_w(const char *s) {
  return __px_utf8n_to_w(s, strlen(s), NULL);
}

char *__px_wn_to_utf8(const px_wchar *w, size_t n, size_t *outlen) {
  char *s = malloc(n * 3 + 1);
  if (!s) {
    errno = ENOMEM;
    return NULL;
  }
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned c = w[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
      c = 0x10000 + ((c - 0xD800) << 10) + (w[i + 1] - 0xDC00);
      i++;
    } else if (c >= 0xD800 && c <= 0xDFFF) {
      c = 0xFFFD;
    }
    if (c < 0x80) {
      s[o++] = (char)c;
    } else if (c < 0x800) {
      s[o++] = (char)(0xC0 | (c >> 6));
      s[o++] = (char)(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      s[o++] = (char)(0xE0 | (c >> 12));
      s[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
      s[o++] = (char)(0x80 | (c & 0x3F));
    } else {
      s[o++] = (char)(0xF0 | (c >> 18));
      s[o++] = (char)(0x80 | ((c >> 12) & 0x3F));
      s[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
      s[o++] = (char)(0x80 | (c & 0x3F));
    }
  }
  s[o] = 0;
  if (outlen)
    *outlen = o;
  return s;
}

char *__px_w_to_utf8(const px_wchar *w) {
  return __px_wn_to_utf8(w, __px_wlen(w), NULL);
}

/* ---- paths ---- */

static int is_sep(int c) { return c == '/' || c == '\\'; }
static int is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

/* Joins a Windows prefix (UTF-16, may end in a separator) and a UTF-8 rest
 * (separators converted), into a malloc'd UTF-16 path. */
static px_wchar *join_w(const px_wchar *prefix, size_t plen, const char *rest) {
  px_wchar *r = __px_utf8_to_w(rest);
  if (!r)
    return NULL;
  size_t rlen = __px_wlen(r);
  while (plen > 0 && is_sep(prefix[plen - 1]) && !(plen == 3 && prefix[1] == ':'))
    plen--;
  px_wchar *out = malloc((plen + rlen + 2) * sizeof(px_wchar));
  if (!out) {
    free(r);
    errno = ENOMEM;
    return NULL;
  }
  memcpy(out, prefix, plen * sizeof(px_wchar));
  size_t o = plen;
  size_t i = 0;
  while (i < rlen && is_sep(r[i]))
    i++;
  if (i < rlen && o > 0 && !is_sep(out[o - 1]))
    out[o++] = '\\';
  for (; i < rlen; i++)
    out[o++] = r[i] == '/' ? '\\' : r[i];
  out[o] = 0;
  free(r);
  return out;
}

static px_wchar *dup_ascii_w(const char *s) {
  size_t n = strlen(s);
  px_wchar *w = malloc((n + 1) * sizeof(px_wchar));
  if (!w) {
    errno = ENOMEM;
    return NULL;
  }
  for (size_t i = 0; i <= n; i++)
    w[i] = (unsigned char)s[i];
  return w;
}

/* Does path start with component `comp` (followed by '/' or the end)?
 * Returns the rest (after the component) or NULL. */
static const char *prefix_comp(const char *path, const char *comp) {
  size_t n = strlen(comp);
  if (strncmp(path, comp, n))
    return NULL;
  if (path[n] && !is_sep(path[n]))
    return NULL;
  return path + n;
}

static px_wchar *module_path_w(void) {
  px_wchar buf[32768];
  DWORD n = GetModuleFileNameW(NULL, buf, 32768);
  if (!n)
    return NULL;
  buf[n] = 0;
  return __px_wdup(buf);
}

px_wchar *__px_path_w_mode(const char *p, int for_write) {
  if (!p) {
    errno = EFAULT;
    return NULL;
  }
  if (!*p) {
    errno = ENOENT;
    return NULL;
  }
  /* C:\x, C:/x, C: */
  if (is_alpha(p[0]) && p[1] == ':')
    return join_w((px_wchar[]){(px_wchar)p[0], ':', '\\', 0}, is_sep(p[2]) || !p[2] ? 3 : 2,
                  p + 2);
  /* \\server\share or //server/share (also \\?\ and \\.\) */
  if (is_sep(p[0]) && is_sep(p[1])) {
    px_wchar *w = __px_utf8_to_w(p);
    if (w)
      for (px_wchar *q = w; *q; q++)
        if (*q == '/')
          *q = '\\';
    return w;
  }
  if (p[0] == '/') {
    const char *rest;
    if ((rest = prefix_comp(p, "/dev/null")) && !*rest)
      return dup_ascii_w("NUL");
    if (((rest = prefix_comp(p, "/dev/urandom")) || (rest = prefix_comp(p, "/dev/random"))) && !*rest)
      return dup_ascii_w("NUL");   /* open() makes its reads random */
    if ((rest = prefix_comp(p, "/dev/tty")) && !*rest)
      return dup_ascii_w(for_write ? "CONOUT$" : "CONIN$");
    if ((rest = prefix_comp(p, "/proc/self/exe")) && !*rest)
      return module_path_w();
    if ((rest = prefix_comp(p, "/tmp"))) {
      px_wchar tmp[MAX_PATH + 2];
      DWORD n = GetTempPathW(MAX_PATH + 1, tmp);
      if (n == 0 || n > MAX_PATH)
        return dup_ascii_w("C:\\Windows\\Temp");
      return join_w(tmp, n, rest);
    }
    const char *q = p;
    if ((rest = prefix_comp(p, "/cygdrive")))
      q = rest;
    if (q[0] == '/' && is_alpha(q[1]) && (!q[2] || is_sep(q[2]))) {
      px_wchar drv[3] = {(px_wchar)(q[1] >= 'a' ? q[1] - 32 : q[1]), ':', '\\'};
      return join_w(drv, 3, q + 2);
    }
    /* other absolute paths: the current drive's root */
    px_wchar cwd[MAX_PATH + 1];
    DWORD n = GetCurrentDirectoryW(MAX_PATH + 1, cwd);
    px_wchar drv[3] = {'C', ':', '\\'};
    if (n >= 2 && cwd[1] == ':')
      drv[0] = cwd[0];
    return join_w(drv, 3, p);
  }
  /* relative */
  px_wchar *w = __px_utf8_to_w(p);
  if (w)
    for (px_wchar *q = w; *q; q++)
      if (*q == '/')
        *q = '\\';
  return w;
}

px_wchar *__px_path_w(const char *p) {
  return __px_path_w_mode(p, 0);
}

char *__px_path_from_w(const px_wchar *w) {
  if (w[0] == '\\' && w[1] == '\\' && (w[2] == '?' || w[2] == '.') && w[3] == '\\') {
    if ((w[4] == 'U' || w[4] == 'u') && (w[5] == 'N' || w[5] == 'n') && (w[6] == 'C' || w[6] == 'c') &&
        w[7] == '\\') {
      /* \\?\UNC\server\share -> //server/share */
      char *s = __px_w_to_utf8(w + 6);
      if (s) {
        s[0] = '/';
        for (char *q = s; *q; q++)
          if (*q == '\\')
            *q = '/';
        /* s is "/server/share" after the first char; make it "//server..." */
        size_t n = strlen(s);
        char *t = malloc(n + 2);
        if (!t) {
          free(s);
          return NULL;
        }
        t[0] = '/';
        memcpy(t + 1, s, n + 1);
        free(s);
        return t;
      }
      return NULL;
    }
    w += 4;
  }
  char *s = __px_w_to_utf8(w);
  if (!s)
    return NULL;
  for (char *q = s; *q; q++)
    if (*q == '\\')
      *q = '/';
  if (is_alpha(s[0]) && s[1] == ':' && s[0] >= 'a')
    s[0] -= 32;
  return s;
}

/* "C:\x;D:\y" -> "/c/x:/d/y" */
char *__px_pathlist_to_posix(const char *win) {
  size_t n = strlen(win);
  char *out = malloc(n * 2 + 2);
  if (!out)
    return NULL;
  size_t o = 0;
  const char *p = win;
  int first = 1;
  while (1) {
    const char *e = strchr(p, ';');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    if (len) {
      if (!first)
        out[o++] = ':';
      first = 0;
      size_t start = o;
      if (len >= 2 && is_alpha(p[0]) && p[1] == ':') {
        out[o++] = '/';
        out[o++] = (char)(p[0] >= 'A' && p[0] <= 'Z' ? p[0] + 32 : p[0]);
        p += 2;
        len -= 2;
        if (len && !is_sep(*p))
          out[o++] = '/';   /* "C:foo" (drive-relative): treat as root */
      }
      for (size_t i = 0; i < len; i++)
        out[o++] = p[i] == '\\' ? '/' : p[i];
      /* drop trailing slashes ("C:\" becomes "/c") */
      while (o > start + 1 && out[o - 1] == '/')
        o--;
    }
    if (!e)
      break;
    p = e + 1;
  }
  out[o] = 0;
  return out;
}

/* "/c/x:/d/y" -> "C:\x;D:\y" (entries that are not absolute POSIX paths are
 * converted with __px_path_w as well, which keeps relative ones). */
char *__px_pathlist_to_win(const char *posix) {
  size_t cap = strlen(posix) * 3 + 64, o = 0;
  char *out = malloc(cap);
  if (!out)
    return NULL;
  const char *p = posix;
  int first = 1;
  while (1) {
    const char *e = strchr(p, ':');
    /* "C:\..." inside a POSIX list (already Windows style): keep the drive colon */
    if (e && e == p + 1 && is_alpha(p[0]) && (is_sep(e[1]) || !e[1]))
      e = strchr(e + 1, ':');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    if (len) {
      char *ent = malloc(len + 1);
      if (!ent) {
        free(out);
        return NULL;
      }
      memcpy(ent, p, len);
      ent[len] = 0;
      px_wchar *w = __px_path_w(ent);
      free(ent);
      char *u = w ? __px_w_to_utf8(w) : NULL;
      free(w);
      if (u) {
        size_t ul = strlen(u);
        if (o + ul + 2 >= cap) {
          cap = (o + ul + 2) * 2;
          char *t = realloc(out, cap);
          if (!t) {
            free(u);
            free(out);
            return NULL;
          }
          out = t;
        }
        if (!first)
          out[o++] = ';';
        first = 0;
        memcpy(out + o, u, ul);
        o += ul;
        free(u);
      }
    }
    if (!e)
      break;
    p = e + 1;
  }
  out[o] = 0;
  return out;
}

/* ---- Win32 error -> errno ---- */

int __px_errno_from_win32(unsigned long e) {
  switch (e) {
  case 0: return 0;
  case 1: return ENOSYS;          /* ERROR_INVALID_FUNCTION */
  case 2: case 3: case 15: case 53: case 67: case 123: case 161: case 1231:
    return ENOENT;                /* FILE/PATH_NOT_FOUND, INVALID_DRIVE, BAD_NETPATH, BAD_NET_NAME, INVALID_NAME, BAD_PATHNAME */
  case 4: return EMFILE;          /* TOO_MANY_OPEN_FILES */
  case 5: return EACCES;          /* ACCESS_DENIED */
  case 6: return EBADF;           /* INVALID_HANDLE */
  case 8: case 14: return ENOMEM; /* NOT_ENOUGH_MEMORY, OUTOFMEMORY */
  case 12: case 13: case 87: case 1004: return EINVAL; /* INVALID_ACCESS, INVALID_DATA, INVALID_PARAMETER, INVALID_FLAGS */
  case 16: return EBUSY;          /* CURRENT_DIRECTORY */
  case 17: return EXDEV;          /* NOT_SAME_DEVICE */
  case 18: return ENOENT;         /* NO_MORE_FILES */
  case 19: return EROFS;          /* WRITE_PROTECT */
  case 21: return EAGAIN;         /* NOT_READY */
  case 32: return EBUSY;          /* SHARING_VIOLATION */
  case 33: return EAGAIN;         /* LOCK_VIOLATION */
  case 38: return EIO;            /* HANDLE_EOF */
  case 39: case 112: return ENOSPC; /* HANDLE_DISK_FULL, DISK_FULL */
  case 50: return ENOTSUP;        /* NOT_SUPPORTED */
  case 80: case 183: return EEXIST; /* FILE_EXISTS, ALREADY_EXISTS */
  case 82: return EACCES;         /* CANNOT_MAKE */
  case 109: return EPIPE;         /* BROKEN_PIPE */
  case 111: case 206: return ENAMETOOLONG; /* BUFFER_OVERFLOW, FILENAME_EXCED_RANGE */
  case 120: return ENOSYS;        /* CALL_NOT_IMPLEMENTED */
  case 122: return ERANGE;        /* INSUFFICIENT_BUFFER */
  case 126: case 127: return ENOENT; /* MOD_NOT_FOUND, PROC_NOT_FOUND */
  case 129: case 193: case 216: return ENOEXEC; /* CHILD_NOT_COMPLETE, BAD_EXE_FORMAT, EXE_MACHINE_TYPE_MISMATCH */
  case 145: return ENOTEMPTY;     /* DIR_NOT_EMPTY */
  case 158: return EINVAL;        /* NOT_LOCKED */
  case 167: return EAGAIN;        /* LOCK_FAILED */
  case 170: return EBUSY;         /* BUSY */
  case 231: return EBUSY;         /* PIPE_BUSY */
  case 232: return EPIPE;         /* NO_DATA (pipe being closed) */
  case 233: return EPIPE;         /* PIPE_NOT_CONNECTED */
  case 267: return ENOTDIR;       /* DIRECTORY */
  case 282: return EOPNOTSUPP;    /* EAS_NOT_SUPPORTED */
  case 995: return EINTR;         /* OPERATION_ABORTED */
  case 997: return EINPROGRESS;   /* IO_PENDING */
  case 1113: return EILSEQ;       /* NO_UNICODE_TRANSLATION */
  case 1314: return EPERM;        /* PRIVILEGE_NOT_HELD */
  case 1460: return ETIMEDOUT;    /* TIMEOUT */
  case 1921: return ELOOP;        /* CANT_RESOLVE_FILENAME */
  case 4390: return EINVAL;       /* NOT_A_REPARSE_POINT */
  default: return EIO;
  }
}

void __px_set_errno_win32(unsigned long werr) {
  errno = __px_errno_from_win32(werr);
}

/* GetLastError is read before errno is touched: errno is thread-local
 * (emulated TLS), and FlsGetValue resets the last error. */
int __px_fail_win32(void) {
  DWORD e = GetLastError();
  errno = __px_errno_from_win32(e);
  return -1;
}
