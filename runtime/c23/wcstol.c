/* wcstol.c - wcstol, wcstoll, wcstoul and wcstoull of C23. */
#include "c23.h"

C23_EXTERN int iswspace(__WINT_TYPE__);
#define CH wchar_t
#define IS_SPACE(c) iswspace((__WINT_TYPE__)(c))
#define NAME(narrow, wide) wide
#include "strtol_t.h"
