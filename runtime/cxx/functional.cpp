// bad_function_call.
#include <__ac/function.h>

namespace std { inline namespace __ac {

bad_function_call::~bad_function_call() noexcept {}
const char* bad_function_call::what() const noexcept { return "bad_function_call"; }

namespace __detail {
void __throw_bad_function_call() {
#if defined(__cpp_exceptions)
  throw bad_function_call();
#else
  __builtin_abort();
#endif
}
}

}}
