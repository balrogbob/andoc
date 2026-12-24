// exception_ptr and nested_exception. std::exception and the other classes that
// the ABI names are in stdexcept.c.
#include <__ac/exception_ptr.h>

#include "abi.h"

namespace std {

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
