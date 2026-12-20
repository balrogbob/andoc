/* posix.c - the POSIX-named and C-standard functions that ucrtbase.dll exports
 * under another name, or not at all. Each one is a thin forward to the ucrt
 * function, except where noted. The full POSIX layer is a separate project;
 * this file only covers what the headers in include/windows declare. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>
#include <fcntl.h>
#include <io.h>
#include <direct.h>
#include <sys/stat.h>
#include <sys/types.h>

/* ucrt exports used here */
int _crt_atexit(void (*fn)(void));
char *_strdup(const char *s);
int _stricmp(const char *a, const char *b);
int _strnicmp(const char *a, const char *b, size_t n);
char *strtok_s(char *s, const char *delim, char **ctx);
wchar_t *_wcsdup(const wchar_t *s);
FILE *_fdopen(int fd, const char *mode);
int _fileno(FILE *stream);
FILE *_popen(const char *command, const char *mode);
int _pclose(FILE *stream);
int _mkdir(const char *dirname);
int _stat64(const char *path, struct _stat64 *buffer);
int _fstat64(int fd, struct _stat64 *buffer);

/* ---- atexit: ucrt's internal registration, which exit() runs ---- */

int atexit(void (*func)(void)) { return _crt_atexit(func); }

/* ---- time: the 64-bit ucrt functions ---- */

time_t time(time_t *timer) { return _time64(timer); }

double difftime(time_t time1, time_t time0) { return _difftime64(time1, time0); }

time_t mktime(struct tm *timeptr) { return _mktime64(timeptr); }

struct tm *gmtime(const time_t *timer) { return _gmtime64(timer); }

struct tm *localtime(const time_t *timer) { return _localtime64(timer); }

char *ctime(const time_t *timer) { return _ctime64(timer); }

/* The _s forms return an error number and fill the caller's struct. */
struct tm *gmtime_r(const time_t *timer, struct tm *result) {
  return _gmtime64_s(result, timer) == 0 ? result : NULL;
}

struct tm *localtime_r(const time_t *timer, struct tm *result) {
  return _localtime64_s(result, timer) == 0 ? result : NULL;
}

int timespec_get(struct timespec *ts, int base) { return _timespec64_get(ts, base); }

/* ---- strings ---- */

char *strdup(const char *s) { return _strdup(s); }

int strcasecmp(const char *s1, const char *s2) { return _stricmp(s1, s2); }

int strncasecmp(const char *s1, const char *s2, size_t n) { return _strnicmp(s1, s2, n); }

char *strtok_r(char *s, const char *delim, char **saveptr) {
  return strtok_s(s, delim, saveptr);
}

/* ---- wide strings and memory ---- */

wchar_t *wcsdup(const wchar_t *s) { return _wcsdup(s); }

/* ucrt has no wmem* exports: plain loops. wmemmove copies in the direction
 * that is safe for overlapping ranges. */
wchar_t *wmemcpy(wchar_t *s1, const wchar_t *s2, size_t n) {
  for (size_t i = 0; i < n; i++)
    s1[i] = s2[i];
  return s1;
}

wchar_t *wmemmove(wchar_t *s1, const wchar_t *s2, size_t n) {
  if (s1 < s2) {
    for (size_t i = 0; i < n; i++)
      s1[i] = s2[i];
  } else if (s1 > s2) {
    for (size_t i = n; i > 0; i--)
      s1[i - 1] = s2[i - 1];
  }
  return s1;
}

int wmemcmp(const wchar_t *s1, const wchar_t *s2, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (s1[i] != s2[i])
      return s1[i] < s2[i] ? -1 : 1;
  }
  return 0;
}

wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (s[i] == c)
      return (wchar_t *)&s[i];
  }
  return NULL;
}

wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n) {
  for (size_t i = 0; i < n; i++)
    s[i] = c;
  return s;
}

/* A NULL state, or one that is in the initial (zero) state, is the start of
 * a sequence. This runtime's conversions are stateless, so that is always. */
int mbsinit(const mbstate_t *ps) {
  return ps == NULL || (ps->_Wchar == 0 && ps->_Byte == 0 && ps->_State == 0);
}

/* ---- the integer and character helpers ---- */

/* imaxabs and imaxdiv are in ucrt under those names; nothing to add here. */

/* ---- stdio names ---- */

int fileno(FILE *stream) { return _fileno(stream); }
FILE *fdopen(int fd, const char *mode) { return _fdopen(fd, mode); }
FILE *popen(const char *command, const char *mode) { return _popen(command, mode); }
int pclose(FILE *stream) { return _pclose(stream); }

/* ---- file descriptors: io.h and fcntl.h ---- */

/* open takes a mode only when O_CREAT is given; the ucrt form is variadic. */
int open(const char *filename, int oflag, ...) {
  int mode = 0;
  if (oflag & _O_CREAT) {
    va_list ap;
    va_start(ap, oflag);
    mode = va_arg(ap, int);
    va_end(ap);
  }
  return _open(filename, oflag, mode);
}

int close(int fd) { return _close(fd); }
int read(int fd, void *buffer, unsigned int count) { return _read(fd, buffer, count); }
int write(int fd, const void *buffer, unsigned int count) {
  return _write(fd, buffer, count);
}
long lseek(int fd, long offset, int origin) { return _lseek(fd, offset, origin); }
int access(const char *path, int mode) { return _access(path, mode); }
int chmod(const char *filename, int pmode) { return _chmod(filename, pmode); }
int creat(const char *filename, int pmode) { return _creat(filename, pmode); }
int unlink(const char *filename) { return _unlink(filename); }
int isatty(int fd) { return _isatty(fd); }
int dup(int fd) { return _dup(fd); }
int dup2(int fd1, int fd2) { return _dup2(fd1, fd2); }
int umask(int pmode) { return _umask(pmode); }
int pipe(int *pfds) { return _pipe(pfds, 4096, _O_BINARY); }

/* ---- directories and files: direct.h, sys/stat.h ---- */

int chdir(const char *dirname) { return _chdir(dirname); }
int rmdir(const char *dirname) { return _rmdir(dirname); }
char *getcwd(char *buffer, int maxlen) { return _getcwd(buffer, maxlen); }

/* mkdir's mode is ignored: Windows directories have no POSIX permissions. */
int mkdir(const char *path, mode_t mode) {
  (void)mode;
  return _mkdir(path);
}

int stat(const char *path, struct stat *buffer) {
  return _stat64(path, (struct _stat64 *)buffer);
}

int fstat(int fd, struct stat *buffer) {
  return _fstat64(fd, (struct _stat64 *)buffer);
}
