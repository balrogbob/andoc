/* string.h - string and memory functions (C11 7.24) over ucrt.
 * strdup, strcasecmp, strncasecmp and strtok_r are POSIX names: they are
 * real functions in runtime/windows/posix.c, forwarding to ucrt's _strdup,
 * _stricmp, _strnicmp and strtok_s. */
#ifndef _ANDOC_WIN_STRING_H
#define _ANDOC_WIN_STRING_H

#include "_mscrt.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *memcpy(void *s1, const void *s2, size_t n);
void *memmove(void *s1, const void *s2, size_t n);
char *strcpy(char *s1, const char *s2);
char *strncpy(char *s1, const char *s2, size_t n);
char *strcat(char *s1, const char *s2);
char *strncat(char *s1, const char *s2, size_t n);
int memcmp(const void *s1, const void *s2, size_t n);
int strcmp(const char *s1, const char *s2);
int strcoll(const char *s1, const char *s2);
int strncmp(const char *s1, const char *s2, size_t n);
size_t strxfrm(char *s1, const char *s2, size_t n);
void *memchr(const void *s, int c, size_t n);
char *strchr(const char *s, int c);
size_t strcspn(const char *s1, const char *s2);
char *strpbrk(const char *s1, const char *s2);
char *strrchr(const char *s, int c);
size_t strspn(const char *s1, const char *s2);
char *strstr(const char *s1, const char *s2);
char *strtok(char *s1, const char *s2);
void *memset(void *s, int c, size_t n);
int strerror_s(char *buf, size_t size, int errnum);
char *strerror(int errnum);
size_t strlen(const char *s);

char *strdup(const char *s);
int strcasecmp(const char *s1, const char *s2);
int strncasecmp(const char *s1, const char *s2, size_t n);
char *strtok_r(char *s, const char *delim, char **saveptr);

#ifdef __cplusplus
}
#endif

#endif
