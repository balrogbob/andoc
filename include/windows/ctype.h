/* ctype.h - character classification. ucrt exports these as functions. */
#ifndef _ANDOC_WIN_CTYPE_H
#define _ANDOC_WIN_CTYPE_H

#include "_mscrt.h"

#ifdef __cplusplus
extern "C" {
#endif

int isalpha(int c);
int isdigit(int c);
int isspace(int c);
int isblank(int c);
int isupper(int c);
int islower(int c);
int isalnum(int c);
int isxdigit(int c);
int iscntrl(int c);
int isgraph(int c);
int isprint(int c);
int ispunct(int c);
int tolower(int c);
int toupper(int c);
int __isascii(int c);
int __toascii(int c);

#ifdef __cplusplus
}
#endif

#define isascii(c) __isascii(c)
#define toascii(c) __toascii(c)

#endif
