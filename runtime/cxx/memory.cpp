// The compiled part of shared_ptr.
#include <__ac/shared_ptr.h>

namespace std { inline namespace __ac {

bad_weak_ptr::~bad_weak_ptr() noexcept {}
const char* bad_weak_ptr::what() const noexcept { return "bad_weak_ptr"; }

namespace __detail {

__ref_count::~__ref_count() {}
void* __ref_count::__deleter(const type_info&) noexcept { return nullptr; }

void __throw_bad_weak_ptr() {
#if defined(__cpp_exceptions)
  throw bad_weak_ptr();
#else
  __builtin_abort();
#endif
}

}
}}
