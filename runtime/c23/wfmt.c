/* wfmt.c - wprintf and wscanf of C23, see fmt_t.h. */
#include "c23.h"
#define CH wchar_t
#define W(narrow, wide) wide
#define L_(s) L##s
#define L(s) L_(s)
#include "fmt_t.h"
