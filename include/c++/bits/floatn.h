// bits/floatn.h - glibc's, but without __float128, which andoc++ does not have
// though it says that it is a GCC that does.
#if defined(__x86_64__) || defined(__i386__)
#ifndef _BITS_FLOATN_H
#define _BITS_FLOATN_H
#include <features.h>
#define __HAVE_FLOAT128 0
#define __HAVE_DISTINCT_FLOAT128 0
#define __HAVE_FLOAT64X 1
#define __HAVE_FLOAT64X_LONG_DOUBLE 1
#include <bits/floatn-common.h>
#endif
#else
#include_next <bits/floatn.h>
#endif
