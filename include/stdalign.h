/* stdalign.h - alignas and alignof (C11 7.15). They are keywords in C23, where
 * this header defines nothing. */
#ifndef _ANDOC_STDALIGN_H
#define _ANDOC_STDALIGN_H

#if !(defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L)
#define alignas _Alignas
#define alignof _Alignof
#define __alignas_is_defined 1
#define __alignof_is_defined 1
#endif

#endif
