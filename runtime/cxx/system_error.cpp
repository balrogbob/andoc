// The error categories and system_error.
#include <cstdlib>
#include <cstring>
#include <new>
#include <system_error>

namespace std { inline namespace __ac {

error_category::~error_category() {}
error_condition error_category::default_error_condition(int ev) const noexcept {
  return error_condition(ev, *this);
}
bool error_category::equivalent(int ev, const error_condition& c) const noexcept {
  return default_error_condition(ev) == c;
}
bool error_category::equivalent(const error_code& code, int cond) const noexcept {
  return code.category() == *this && code.value() == cond;
}

namespace {

// strerror_r is either XSI's (returns int) or GNU's (returns the string).
[[maybe_unused]] const char* pick(int failed, const char* buf) { return failed ? "Unknown error" : buf; }
[[maybe_unused]] const char* pick(const char* s, const char*) { return s; }

string describe(int ev) {
  char buf[128];
  return pick(strerror_r(ev, buf, sizeof buf), buf);
}

struct generic_cat : error_category {
  constexpr generic_cat() noexcept = default;
  const char* name() const noexcept override { return "generic"; }
  string message(int ev) const override { return describe(ev); }
};
struct system_cat : error_category {
  constexpr system_cat() noexcept = default;
  const char* name() const noexcept override { return "system"; }
  string message(int ev) const override { return describe(ev); }
  // errno values are the generic ones.
  error_condition default_error_condition(int ev) const noexcept override {
    if (ev >= 0 && ev < 134)
      return error_condition(ev, generic_category());
    return error_condition(ev, *this);
  }
};

// Never destroyed: error codes may be used during exit.
template<class T>
union immortal {
  T object;
  constexpr immortal() : object() {}
  ~immortal() {}
};
immortal<generic_cat> generic_object;
immortal<system_cat> system_object;

string joined(const char* what, const error_code& ec) {
  string s(what);
  if (!s.empty())
    s += ": ";
  s += ec.message();
  return s;
}

}

const error_category& generic_category() noexcept { return generic_object.object; }
const error_category& system_category() noexcept { return system_object.object; }

system_error::system_error(error_code ec) : runtime_error(ec.message()), __code(ec) {}
system_error::system_error(error_code ec, const string& what)
    : runtime_error(joined(what.c_str(), ec)), __code(ec) {}
system_error::system_error(error_code ec, const char* what)
    : runtime_error(joined(what, ec)), __code(ec) {}
system_error::system_error(int ev, const error_category& cat)
    : system_error(error_code(ev, cat)) {}
system_error::system_error(int ev, const error_category& cat, const string& what)
    : system_error(error_code(ev, cat), what) {}
system_error::system_error(int ev, const error_category& cat, const char* what)
    : system_error(error_code(ev, cat), what) {}
system_error::~system_error() noexcept {}

void __throw_system_error(int ev) {
#if defined(__cpp_exceptions)
  throw system_error(error_code(ev, generic_category()));
#else
  (void)ev;
  abort();
#endif
}
void __throw_system_error(int ev, const char* what) {
#if defined(__cpp_exceptions)
  throw system_error(error_code(ev, generic_category()), what);
#else
  (void)ev;
  (void)what;
  abort();
#endif
}

}}
