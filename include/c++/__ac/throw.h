// Where the library throws. These live in the compiled part, so that the
// callers stay small; without exceptions they abort.
#ifndef _AC_THROW_H
#define _AC_THROW_H

#include <__ac/config.h>

__AC_BEGIN

[[noreturn]] void __throw_logic_error(const char* what);
[[noreturn]] void __throw_invalid_argument(const char* what);
[[noreturn]] void __throw_domain_error(const char* what);
[[noreturn]] void __throw_length_error(const char* what);
[[noreturn]] void __throw_out_of_range(const char* what);
[[noreturn]] void __throw_runtime_error(const char* what);
[[noreturn]] void __throw_range_error(const char* what);
[[noreturn]] void __throw_overflow_error(const char* what);
[[noreturn]] void __throw_underflow_error(const char* what);
[[noreturn]] void __throw_bad_alloc();
[[noreturn]] void __throw_bad_array_new_length();
[[noreturn]] void __throw_bad_cast();
[[noreturn]] void __throw_system_error(int ev);
[[noreturn]] void __throw_system_error(int ev, const char* what);

__AC_END

#endif
