/* sys/stat.h - file status. struct stat has the layout of ucrt's _stat64 (the
 * 64-bit form), so stat() and fstat() forward to _stat64 and _fstat64 with no
 * copying. The S_IS* macros are the POSIX ones. */
#ifndef _ANDOC_WIN_SYS_STAT_H
#define _ANDOC_WIN_SYS_STAT_H

#include "../_mscrt.h"
#include <stddef.h>
#include <sys/types.h>

struct _stat64 {
  unsigned int st_dev;
  unsigned short st_ino;
  unsigned short st_mode;
  short st_nlink;
  short st_uid;
  short st_gid;
  unsigned int st_rdev;
  long long st_size;
  long long st_atime;
  long long st_mtime;
  long long st_ctime;
};

struct stat {
  unsigned int st_dev;
  unsigned short st_ino;
  unsigned short st_mode;
  short st_nlink;
  short st_uid;
  short st_gid;
  unsigned int st_rdev;
  long long st_size;
  long long st_atime;
  long long st_mtime;
  long long st_ctime;
};

#define S_IFMT 0xF000
#define S_IFDIR 0x4000
#define S_IFCHR 0x2000
#define S_IFIFO 0x1000
#define S_IFREG 0x8000
#define S_IREAD 0x0100
#define S_IWRITE 0x0080
#define S_IEXEC 0x0040
#define S_IRUSR S_IREAD
#define S_IWUSR S_IWRITE
#define S_IXUSR S_IEXEC

#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)

#ifdef __cplusplus
extern "C" {
#endif

int _stat64(const char *path, struct _stat64 *buffer);
int _fstat64(int fd, struct _stat64 *buffer);
int _wstat64(const wchar_t *path, struct _stat64 *buffer);

int stat(const char *path, struct stat *buffer);
int fstat(int fd, struct stat *buffer);
int mkdir(const char *path, mode_t mode);

#ifdef __cplusplus
}
#endif

#endif
