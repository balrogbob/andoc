/* strtol.c - strtol, strtoll, strtoul and strtoull of C23. */
#include "c23.h"

C23_EXTERN int isspace(int);
#define CH char
#define IS_SPACE(c) isspace((unsigned char)(c))
#define NAME(narrow, wide) narrow
#include "strtol_t.h"
