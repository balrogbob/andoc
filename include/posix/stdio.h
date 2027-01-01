/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* stdio.h - standard input/output. */
#ifndef _STDIO_H
#define _STDIO_H 1
#include <features.h>
#define __need_size_t
#define __need_NULL
#include <stddef.h>
#define __need___va_list
#include <stdarg.h>
#include <bits/ptypes.h>

typedef struct _IO_FILE FILE;
typedef struct _IO_FILE __FILE;
typedef struct { long __pos; int __mbs_count; unsigned int __mbs_value; } fpos_t;
typedef fpos_t fpos64_t;

#define EOF (-1)
#define BUFSIZ 8192
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
#define L_tmpnam 20
#define TMP_MAX 238328
#define FILENAME_MAX 4096
#define FOPEN_MAX 16
#define L_ctermid 9
#define P_tmpdir "/tmp"

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;
#define stdin stdin
#define stdout stdout
#define stderr stderr

__BEGIN_DECLS
FILE *fopen(const char *__restrict, const char *__restrict);
FILE *fopen64(const char *__restrict, const char *__restrict);
FILE *freopen(const char *__restrict, const char *__restrict, FILE *__restrict);
FILE *fdopen(int, const char *);
FILE *tmpfile(void);
FILE *popen(const char *, const char *);
int pclose(FILE *);
int fclose(FILE *);
int fflush(FILE *);
int fflush_unlocked(FILE *);
void setbuf(FILE *__restrict, char *__restrict);
int setvbuf(FILE *__restrict, char *__restrict, int, size_t);
void setbuffer(FILE *__restrict, char *__restrict, size_t);
void setlinebuf(FILE *);
int fprintf(FILE *__restrict, const char *__restrict, ...);
int printf(const char *__restrict, ...);
int sprintf(char *__restrict, const char *__restrict, ...);
int snprintf(char *__restrict, size_t, const char *__restrict, ...);
int dprintf(int, const char *__restrict, ...);
int asprintf(char **__restrict, const char *__restrict, ...);
int vfprintf(FILE *__restrict, const char *__restrict, __gnuc_va_list);
int vprintf(const char *__restrict, __gnuc_va_list);
int vsprintf(char *__restrict, const char *__restrict, __gnuc_va_list);
int vsnprintf(char *__restrict, size_t, const char *__restrict, __gnuc_va_list);
int vdprintf(int, const char *__restrict, __gnuc_va_list);
int vasprintf(char **__restrict, const char *__restrict, __gnuc_va_list);
int fscanf(FILE *__restrict, const char *__restrict, ...);
int scanf(const char *__restrict, ...);
int sscanf(const char *__restrict, const char *__restrict, ...);
int vfscanf(FILE *__restrict, const char *__restrict, __gnuc_va_list);
int vscanf(const char *__restrict, __gnuc_va_list);
int vsscanf(const char *__restrict, const char *__restrict, __gnuc_va_list);
int fgetc(FILE *);
int getc(FILE *);
int getchar(void);
int fgetc_unlocked(FILE *);
int getc_unlocked(FILE *);
int getchar_unlocked(void);
int fputc(int, FILE *);
int putc(int, FILE *);
int putchar(int);
int fputc_unlocked(int, FILE *);
int putc_unlocked(int, FILE *);
int putchar_unlocked(int);
char *fgets(char *__restrict, int, FILE *__restrict);
char *fgets_unlocked(char *__restrict, int, FILE *__restrict);
char *gets(char *);
int fputs(const char *__restrict, FILE *__restrict);
int fputs_unlocked(const char *__restrict, FILE *__restrict);
int puts(const char *);
int ungetc(int, FILE *);
size_t fread(void *__restrict, size_t, size_t, FILE *__restrict);
size_t fread_unlocked(void *__restrict, size_t, size_t, FILE *__restrict);
size_t fwrite(const void *__restrict, size_t, size_t, FILE *__restrict);
size_t fwrite_unlocked(const void *__restrict, size_t, size_t, FILE *__restrict);
ssize_t getline(char **__restrict, size_t *__restrict, FILE *__restrict);
ssize_t getdelim(char **__restrict, size_t *__restrict, int, FILE *__restrict);
int fseek(FILE *, long, int);
int fseeko(FILE *, off_t, int);
int fseeko64(FILE *, off_t, int);
long ftell(FILE *);
off_t ftello(FILE *);
off_t ftello64(FILE *);
void rewind(FILE *);
int fgetpos(FILE *__restrict, fpos_t *__restrict);
int fsetpos(FILE *, const fpos_t *);
void clearerr(FILE *);
void clearerr_unlocked(FILE *);
int feof(FILE *);
int feof_unlocked(FILE *);
int ferror(FILE *);
int ferror_unlocked(FILE *);
int fileno(FILE *);
int fileno_unlocked(FILE *);
void perror(const char *);
int remove(const char *);
int rename(const char *, const char *);
int renameat(int, const char *, int, const char *);
char *tmpnam(char *);
char *tmpnam_r(char *);
char *tempnam(const char *, const char *);
char *ctermid(char *);
FILE *open_memstream(char **, size_t *);
FILE *fmemopen(void *, size_t, const char *);
void flockfile(FILE *);
int ftrylockfile(FILE *);
void funlockfile(FILE *);
typedef struct {
  ssize_t (*read)(void *, char *, size_t);
  ssize_t (*write)(void *, const char *, size_t);
  int (*seek)(void *, off64_t *, int);
  int (*close)(void *);
} cookie_io_functions_t;
FILE *fopencookie(void *, const char *, cookie_io_functions_t);
int fcloseall(void);
int getw(FILE *);
int putw(int, FILE *);
__END_DECLS
#endif
