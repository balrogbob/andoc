// std::exception and relatives, exception_ptr, nested_exception.
#include <__ac/exception_ptr.h>
#include <new>
#include <typeinfo>

#include "abi.h"

namespace std {

// Weak: an ABI library linked with this one may bring its own definitions.
#define WEAK __attribute__((weak))
WEAK exception::~exception() noexcept {}
WEAK const char* exception::what() const noexcept { return "std::exception"; }
WEAK bad_exception::~bad_exception() noexcept {}
WEAK const char* bad_exception::what() const noexcept { return "std::bad_exception"; }
WEAK bad_alloc::~bad_alloc() noexcept {}
WEAK const char* bad_alloc::what() const noexcept { return "std::bad_alloc"; }
WEAK bad_array_new_length::~bad_array_new_length() noexcept {}
WEAK const char* bad_array_new_length::what() const noexcept { return "std::bad_array_new_length"; }
WEAK bad_cast::~bad_cast() noexcept {}
WEAK const char* bad_cast::what() const noexcept { return "std::bad_cast"; }
WEAK bad_typeid::~bad_typeid() noexcept {}
WEAK const char* bad_typeid::what() const noexcept { return "std::bad_typeid"; }

inline namespace __ac {

exception_ptr::exception_ptr(const exception_ptr& o) noexcept : __obj(o.__obj) {
  __cxa_increment_exception_refcount(__obj);
}
exception_ptr& exception_ptr::operator=(const exception_ptr& o) noexcept {
  __cxa_increment_exception_refcount(o.__obj);
  __cxa_decrement_exception_refcount(__obj);
  __obj = o.__obj;
  return *this;
}
exception_ptr::~exception_ptr() noexcept { __cxa_decrement_exception_refcount(__obj); }

exception_ptr current_exception() noexcept {
  exception_ptr p;
  p.__obj = __cxa_current_primary_exception();
  return p;
}
void rethrow_exception(exception_ptr p) {
  __cxa_rethrow_primary_exception(p.__obj);
  terminate();
}

nested_exception::~nested_exception() noexcept {}
void nested_exception::rethrow_nested() const {
  if (!__nested)
    terminate();
  rethrow_exception(__nested);
}

}
}
