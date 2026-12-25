// <stdlib.h> for C++: the C header, plus the overloads of abs.
#ifdef __AC_C_STDLIB   // see <__ac/abs.h>
#include_next <stdlib.h>
#elif !defined(_AC_STDLIB_H)
#define _AC_STDLIB_H

#include_next <stdlib.h>
#ifdef __cplusplus
#include <__ac/abs.h>
using std::abs;
#endif

#endif
