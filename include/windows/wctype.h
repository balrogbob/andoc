/* wctype.h - wide character classification (C11 7.30.5), over ucrt. */
#ifndef _ANDOC_WIN_WCTYPE_H
#define _ANDOC_WIN_WCTYPE_H

#include "_mscrt.h"
#include <stddef.h>

typedef unsigned short wctype_t;
typedef const unsigned short *wctrans_t;

#ifndef WEOF
#define WEOF ((wint_t)0xFFFF)
#endif

#ifdef __cplusplus
extern "C" {
#endif

int iswalnum(wint_t c);
int iswalpha(wint_t c);
int iswblank(wint_t c);
int iswcntrl(wint_t c);
int iswdigit(wint_t c);
int iswgraph(wint_t c);
int iswlower(wint_t c);
int iswprint(wint_t c);
int iswpunct(wint_t c);
int iswspace(wint_t c);
int iswupper(wint_t c);
int iswxdigit(wint_t c);
int iswctype(wint_t c, wctype_t desc);
wint_t towlower(wint_t c);
wint_t towupper(wint_t c);
wctype_t wctype(const char *property);
wint_t towctrans(wint_t c, wctrans_t desc);
wctrans_t wctrans(const char *property);

#ifdef __cplusplus
}
#endif

#endif
