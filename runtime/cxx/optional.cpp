// The exceptions of <optional>, <variant> and <any>.
#include <cstdlib>
#include <any>
#include <optional>
#include <variant>

namespace std { inline namespace __ac {

#if defined(__cpp_exceptions)
#define THROW(e) throw e
#else
#define THROW(e) abort()
#endif

bad_optional_access::~bad_optional_access() noexcept {}
const char* bad_optional_access::what() const noexcept { return "bad optional access"; }
bad_variant_access::~bad_variant_access() noexcept {}
const char* bad_variant_access::what() const noexcept { return __msg; }
bad_any_cast::~bad_any_cast() noexcept {}
const char* bad_any_cast::what() const noexcept { return "bad any_cast"; }

namespace __detail {
void __throw_bad_optional_access() { THROW(bad_optional_access()); }
void __throw_bad_variant_access(const char* what) {
  (void)what;
  THROW(bad_variant_access(what));
}
void __throw_bad_any_cast() { THROW(bad_any_cast()); }
}

}}
