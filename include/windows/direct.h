/* direct.h - directory functions over ucrt's _mkdir, _rmdir, _chdir, _getcwd. */
#ifndef _ANDOC_WIN_DIRECT_H
#define _ANDOC_WIN_DIRECT_H

#include "_mscrt.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int _mkdir(const char *dirname);
int _rmdir(const char *dirname);
int _chdir(const char *dirname);
char *_getcwd(char *buffer, int maxlen);
char *_getdcwd(int drive, char *buffer, int maxlen);

int chdir(const char *dirname);
int rmdir(const char *dirname);
char *getcwd(char *buffer, int maxlen);

#ifdef __cplusplus
}
#endif

#endif
