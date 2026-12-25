// The __throw_* functions of the headers.
#include <__ac/throw.h>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <typeinfo>

namespace std { inline namespace __ac {

#if defined(__cpp_exceptions)
#define THROW(e) throw e
#else
#define THROW(e) abort()
#endif

#define THROWER(name) \
  void __throw_##name(const char* what) { (void)what; THROW(name(what)); }
THROWER(logic_error)
THROWER(invalid_argument)
THROWER(domain_error)
THROWER(length_error)
THROWER(out_of_range)
THROWER(runtime_error)
THROWER(range_error)
THROWER(overflow_error)
THROWER(underflow_error)

void __throw_bad_alloc() { THROW(bad_alloc()); }
void __throw_bad_array_new_length() { THROW(bad_array_new_length()); }
void __throw_bad_cast() { THROW(bad_cast()); }

}}
