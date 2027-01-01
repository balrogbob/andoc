/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* libc_internal.h - shared internals of the C library (libc_*.c).
 *
 * The library is plain C99 plus a few kernel32 calls (heap, thread id, time
 * zone, console events). Those calls are wrapped in the __lc_sys_* functions at
 * the bottom of libc_sys.c so the rest compiles and runs on a Linux host for
 * testing (tests/posix/libc/dev.sh). */
#ifndef _ANDOC_LIBC_INTERNAL_H
#define _ANDOC_LIBC_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <limits.h>
#include <errno.h>
#include <sys/types.h>
#include <stdio.h>
#include <wchar.h>
#include <time.h>
#include <locale.h>

#define PX_HIDDEN

/* ---- platform layer (libc_sys.c) ---- */
void *__lc_sys_alloc(size_t n);
void *__lc_sys_realloc(void *p, size_t n);
void __lc_sys_free(void *p);
size_t __lc_sys_size(void *p);
unsigned long __lc_sys_tid(void);
void __lc_sys_yield(void);
void __lc_sys_exit(int status) __attribute__((noreturn));

/* Fixed-up POSIX fd calls used by stdio. P-CORE provides them. */
int open(const char *, int, ...);
int close(int);
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
off_t lseek(int, off_t, int);
int isatty(int);
int unlink(const char *);
int dup(int);
int fcntl(int, int, ...);
void _exit(int) __attribute__((noreturn));

/* ---- recursive spin lock (FILE locks, stdio list lock) ---- */
typedef struct {
  volatile unsigned long owner;
  volatile int count;
} px_lock;
void __lc_lock(px_lock *l);
int __lc_trylock(px_lock *l);
void __lc_unlock(px_lock *l);

/* ---- stdio ---- */
#define F_READ 0x0001u
#define F_WRITE 0x0002u
#define F_APPEND 0x0004u
#define F_EOF 0x0008u
#define F_ERR 0x0010u
#define F_LBF 0x0020u
#define F_NBF 0x0040u
#define F_OWNBUF 0x0080u
#define F_STATIC 0x0100u
#define F_RSTATE 0x0200u /* buffer holds read data */
#define F_WSTATE 0x0400u /* buffer holds pending write data */
#define F_WIDE 0x0800u
#define F_BYTE 0x1000u
#define F_NOCLOSE 0x2000u
#define F_PIPE 0x4000u
#define F_FREEF 0x8000u /* FILE itself malloc'd */
#define F_PERM_R 0x10000u
#define F_PERM_W 0x20000u
#define F_BUFSET 0x40000u
#define F_UNBUFWRITE 0x80000u

#define PX_UNGET 16

struct _IO_FILE;
struct px_ops {
  ssize_t (*read)(struct _IO_FILE *, unsigned char *, size_t);
  ssize_t (*write)(struct _IO_FILE *, const unsigned char *, size_t);
  off64_t (*seek)(struct _IO_FILE *, off64_t, int);
  int (*close)(struct _IO_FILE *);
};

struct _IO_FILE {
  unsigned flags;
  int fd;
  unsigned char *base; /* allocation start (includes unget area) */
  unsigned char *buf;  /* start of the data area */
  size_t bufsize;
  unsigned char *rpos, *rend;
  unsigned char *wbase, *wpos, *wend;
  const struct px_ops *ops;
  void *cookie;
  px_lock lock;
  struct _IO_FILE *prev, *next;
  int pid;       /* popen */
  int lbf_char;
  mbstate_t mbs;
  int orient;
  unsigned char small[PX_UNGET + 8];
  /* memory streams */
  char **mem_bufp;
  size_t *mem_sizep;
  unsigned char *mem_buf;
  size_t mem_size, mem_pos, mem_len, mem_cap;
  int mem_kind;
  cookie_io_functions_t ck;
};

extern FILE __lc_stdin_file, __lc_stdout_file, __lc_stderr_file;
FILE *__lc_file_new(void);
void __lc_file_link(FILE *f);
void __lc_file_unlink(FILE *f);
void __lc_stdio_flush_all(void);
int __lc_flush(FILE *f);
int __lc_fill(FILE *f);
int __lc_fputc_u(int c, FILE *f);
int __lc_fgetc_u(FILE *f);
size_t __lc_fwrite_u(const void *p, size_t n, FILE *f);
size_t __lc_fread_u(void *p, size_t n, FILE *f);
int __lc_setup_write(FILE *f);
int __lc_setup_read(FILE *f);
FILE *__lc_fopen_fd(int fd, unsigned flags);
int __lc_parse_mode(const char *mode, int *oflags);

/* ---- formatted output ---- */
struct px_out {
  int (*put)(struct px_out *, const char *, size_t);
  void *ctx;
  size_t count;   /* characters produced so far (may exceed buffer) */
  int err;
};
int __lc_vformat(struct px_out *out, const char *fmt, va_list ap);
int __lc_width_modifier(const char **pp);  /* 0 none, 1 hh, 2 h, 4 ll: wN and wfN */
int __lc_vwformat(struct px_out *out, const wchar_t *fmt, va_list ap);
/* exact decimal conversions: see libc_dtoa.c */
int __lc_fmt_double(char *buf, size_t cap, double v, char conv, int prec, int alt);
int __lc_dtoa_digits(double v, int mode, int ndigits, char *digits, int *decpt);

/* ---- number parsing ---- */
double __lc_strtod(const char *s, char **end);
float __lc_strtof(const char *s, char **end);
unsigned long long __lc_strtoull_core(const char *s, char **end, int base, int *neg, int *ovf);

/* ---- locale / time ---- */
extern int __lc_utf8_locale;
void __lc_tz_init(void);
long __lc_tz_offset_utc(time_t t, int *isdst, const char **name);

/* ---- exit ---- */
extern void (*__libc_fini_hook)(void);
void __lc_run_atexit(void);

int __lc_utf8_decode(const char *s, size_t n, unsigned *cp); /* >0 length, 0 NUL, -1 bad, -2 incomplete */
int __lc_utf8_encode(unsigned cp, char *out); /* length or -1 */

/* Linux open(2) flag values (the POSIX layer's <fcntl.h> uses the same) */
#define PX_O_RDONLY 0
#define PX_O_WRONLY 1
#define PX_O_RDWR 2
#define PX_O_CREAT 0100
#define PX_O_EXCL 0200
#define PX_O_TRUNC 01000
#define PX_O_APPEND 02000
#define PX_O_CLOEXEC 02000000

#define PX_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#endif
