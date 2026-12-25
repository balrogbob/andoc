// glibc's file for arm64 needs GCC's vector types when __GNUC__ is 9 or more.
#ifdef __aarch64__
#include <bits/libm-simd-decl-stubs.h>
#else
#include_next <bits/math-vector.h>
#endif
