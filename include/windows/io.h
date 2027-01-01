/* io.h - low-level file I/O over ucrt's file descriptors. The POSIX names
 * (open, close, read, write, lseek, access, unlink, ...) are real functions in
 * runtime/windows/posix.c that forward to the underscore exports. */
#ifndef _ANDOC_WIN_IO_H
#define _ANDOC_WIN_IO_H

#include "_mscrt.h"
#include <stddef.h>
#include <fcntl.h>
#include <sys/types.h>
#include <stdint.h>

#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_SUBDIR 0x10
#define _A_ARCH 0x20

#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4

#ifdef __cplusplus
extern "C" {
#endif

int _access(const char *path, int mode);
int _chmod(const char *filename, int pmode);
int _chsize(int fd, long size);
int _close(int fd);
int _commit(int fd);
int _creat(const char *filename, int pmode);
int _dup(int fd);
int _dup2(int fd1, int fd2);
int _eof(int fd);
long _filelength(int fd);
long long _filelengthi64(int fd);
intptr_t _get_osfhandle(int fd);
int _isatty(int fd);
int _locking(int fd, int mode, long nbytes);
long _lseek(int fd, long offset, int origin);
int _wopen(const wchar_t *filename, int oflag, ...);
long long _lseeki64(int fd, long long offset, int origin);
char *_mktemp(char *template_);
int _open_osfhandle(intptr_t osfhandle, int flags);
int _pipe(int *pfds, unsigned int psize, int textmode);
int _read(int fd, void *buffer, unsigned int count);
int _setmode(int fd, int mode);
int _sopen(const char *filename, int oflag, int shflag, ...);
int _tell(int fd);
long long _telli64(int fd);
int _umask(int pmode);
int _unlink(const char *filename);
int _write(int fd, const void *buffer, unsigned int count);

int access(const char *path, int mode);
int chmod(const char *filename, int pmode);
int close(int fd);
int creat(const char *filename, int pmode);
int dup(int fd);
int dup2(int fd1, int fd2);
int isatty(int fd);
long lseek(int fd, long offset, int origin);
int pipe(int *pfds);
int read(int fd, void *buffer, unsigned int count);
int unlink(const char *filename);
int write(int fd, const void *buffer, unsigned int count);
int umask(int pmode);

#ifdef __cplusplus
}
#endif

#endif
