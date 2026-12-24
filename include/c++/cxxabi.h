// The part of the Itanium C++ ABI's interface that programs call. The
// functions are the ABI runtime's.
#ifndef _AC_CXXABI_H
#define _AC_CXXABI_H

#include <typeinfo>

namespace __cxxabiv1 {
extern "C" {
char* __cxa_demangle(const char* mangled, char* buf, __SIZE_TYPE__* size, int* status);
std::type_info* __cxa_current_exception_type() noexcept;
}
}
namespace abi = __cxxabiv1;

#endif
