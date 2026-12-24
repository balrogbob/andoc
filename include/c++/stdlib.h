// <stdlib.h> for C++: the C header, plus the overloads of abs.
#ifndef _AC_STDLIB_H
#define _AC_STDLIB_H

#include_next <stdlib.h>
#ifdef __cplusplus
#include <__ac/abs.h>
using std::abs;
#endif

#endif
