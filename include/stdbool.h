/* stdbool.h - the bool, true and false macros (C11 7.18). They are keywords in
 * C23, so the macros are not defined there. */
#ifndef _ANDOC_STDBOOL_H
#define _ANDOC_STDBOOL_H

#if !defined(__cplusplus) && !(defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L)
#define bool _Bool
#define true 1
#define false 0
#endif

#define __bool_true_false_are_defined 1

#endif
