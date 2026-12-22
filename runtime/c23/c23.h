/* c23.h - shared by the C23 library functions of runtime/c23.
 *
 * These are linked only when the C library does not have them (the archive is
 * searched like any other; a shared libc or libm that defines the name wins).
 * They are hidden, so a shared object that contains one does not export it.
 * The sources declare what they use themselves: they are also compiled for
 * targets whose C library headers are not installed. */
#ifndef ANDOC_RT_C23_H
#define ANDOC_RT_C23_H

#include <stddef.h>
#include <stdint.h>

#if !defined(_WIN32) && !defined(__ANDOC_POSIX__)
#pragma GCC visibility push(hidden)
#define C23_EXTERN __attribute__((visibility("default"))) extern
#else
#define C23_EXTERN extern
#endif

/* errno */
#if defined(_WIN32)
C23_EXTERN int *_errno(void);
#define RT_ERRNO (*_errno())
#define RT_EINVAL 22
#define RT_EDOM 33
#define RT_ERANGE 34
#define RT_EILSEQ 42
#elif defined(__ANDROID__)
C23_EXTERN int *__errno(void);
#define RT_ERRNO (*__errno())
#else
C23_EXTERN int *__errno_location(void);
#define RT_ERRNO (*__errno_location())
#endif
#ifndef RT_EINVAL
#define RT_EINVAL 22
#define RT_EDOM 33
#define RT_ERANGE 34
#define RT_EILSEQ 84
#endif

#endif
