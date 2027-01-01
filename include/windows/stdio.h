/* stdio.h - standard I/O (C99 7.19) over ucrt.
 *
 * ucrtbase exports the stream functions (fopen, fread, fgets, ...) under their
 * standard names, but not the formatted ones: printf and friends are real
 * functions in runtime/windows/stdio.c built on __stdio_common_v*. The
 * standard streams are reached through __acrt_iob_func, so no data is
 * imported. */
#ifndef _ANDOC_WIN_STDIO_H
#define _ANDOC_WIN_STDIO_H

#include "_mscrt.h"
#include <stdarg.h>
#include <stddef.h>

typedef long long fpos_t;

typedef struct _iobuf FILE;

#define _IOFBF 0x0000
#define _IOLBF 0x0040
#define _IONBF 0x0004
#define BUFSIZ 512
#define EOF (-1)
#define FOPEN_MAX 20
#define FILENAME_MAX 260
#define L_tmpnam 16
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define TMP_MAX 32767

/* The standard streams: ucrt's accessor returns FILE * for index 0/1/2. */
#define stdin (__acrt_iob_func(0))
#define stdout (__acrt_iob_func(1))
#define stderr (__acrt_iob_func(2))

#ifdef __cplusplus
extern "C" {
#endif

FILE *__acrt_iob_func(unsigned index);

/* Operations on files */
int remove(const char *filename);
int rename(const char *old, const char *new_);
FILE *tmpfile(void);
char *tmpnam(char *s);
int fclose(FILE *stream);
int fflush(FILE *stream);
FILE *fopen(const char *filename, const char *mode);
FILE *freopen(const char *filename, const char *mode, FILE *stream);
int fopen_s(FILE **streamptr, const char *filename, const char *mode);
void setbuf(FILE *stream, char *buf);
int setvbuf(FILE *stream, char *buf, int mode, size_t size);

/* Formatted output (runtime/windows/stdio.c) */
int fprintf(FILE *stream, const char *format, ...);
int printf(const char *format, ...);
int sprintf(char *s, const char *format, ...);
int snprintf(char *s, size_t n, const char *format, ...);
int vfprintf(FILE *stream, const char *format, va_list arg);
int vprintf(const char *format, va_list arg);
int vsprintf(char *s, const char *format, va_list arg);
int vsnprintf(char *s, size_t n, const char *format, va_list arg);

/* Formatted input (runtime/windows/stdio.c) */
int fscanf(FILE *stream, const char *format, ...);
int scanf(const char *format, ...);
int sscanf(const char *s, const char *format, ...);
int vfscanf(FILE *stream, const char *format, va_list arg);
int vscanf(const char *format, va_list arg);
int vsscanf(const char *s, const char *format, va_list arg);

/* Character input and output */
int fgetc(FILE *stream);
char *fgets(char *s, int n, FILE *stream);
int fputc(int c, FILE *stream);
int fputs(const char *s, FILE *stream);
int getc(FILE *stream);
int getchar(void);
int putc(int c, FILE *stream);
int putchar(int c);
int puts(const char *s);
int ungetc(int c, FILE *stream);

/* Direct input and output */
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);

/* File positioning */
int fgetpos(FILE *stream, fpos_t *pos);
int fseek(FILE *stream, long offset, int whence);
int fsetpos(FILE *stream, const fpos_t *pos);
long ftell(FILE *stream);
void rewind(FILE *stream);

/* Error handling */
void clearerr(FILE *stream);
int feof(FILE *stream);
int ferror(FILE *stream);
void perror(const char *s);

/* Wide-character streams are in wchar.h */

/* POSIX-style names for stream helpers ucrt spells with a leading underscore */
int fileno(FILE *stream);
FILE *fdopen(int fd, const char *mode);
FILE *popen(const char *command, const char *mode);
int pclose(FILE *stream);

#ifdef __cplusplus
}
#endif

#endif
